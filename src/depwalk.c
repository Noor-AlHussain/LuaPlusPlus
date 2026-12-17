#include "depwalk.h"
#include "diag/diag.h"
#include "transpiler2/transpiler2.h"
#include "transpiler2/errlist_stdio.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define LUAPP_DEPWALK_MAX_DEPS 512
#define LUAPP_DEPWALK_MAX_PATH 1024

typedef struct {
    char *processed[LUAPP_DEPWALK_MAX_DEPS]; /* relpaths already built  */
    int   processed_count;
    char *queue[LUAPP_DEPWALK_MAX_DEPS];      /* relpaths still to build */
    int   queue_count;
    char  base_dir[LUAPP_DEPWALK_MAX_PATH];   /* entry file's directory  */
    char  build_dir[LUAPP_DEPWALK_MAX_PATH];  /* base_dir/.luapp-build   */
    const char *cur_file;                     /* file being scanned (for
                                              ** diagnostics only)       */
    int   built_count;                        /* modules actually written */
    int   had_error;
} DepWalkState;

/* ============================================================
   PATH HELPERS
   ============================================================ */

static void depwalk_dirname(const char *path, char *out, size_t out_sz) {
    const char *slash = strrchr(path, '/');
    if (!slash) { snprintf(out, out_sz, "."); return; }
    size_t len = (size_t)(slash - path);
    if (len >= out_sz) len = out_sz - 1;
    memcpy(out, path, len);
    out[len] = '\0';
}

/* Like `mkdir -p`: creates every missing directory level in path. */
static void depwalk_mkdir_p(const char *path) {
    char tmp[LUAPP_DEPWALK_MAX_PATH];
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t len = strlen(tmp);
    if (len == 0) return;
    if (tmp[len - 1] == '/') tmp[len - 1] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755); /* ignore EEXIST/errors: best-effort */
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static char *depwalk_read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long len = ftell(f);
    if (len < 0) { fclose(f); return NULL; }
    rewind(f);
    char *buf = (char *)malloc((size_t)len + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)len, f);
    buf[rd] = '\0';
    fclose(f);
    {
        LppDiag bd;
        if (lexer_check_bytes_diag(buf, rd, &bd) != 0) {
            LppReportCtx ctx = { path, buf, rd, 0, NULL };
            char *text = lpp_render_human_alloc(&bd, &ctx);
            fprintf(stderr, "Module Error: cannot use %s\n", path);
            if (text) { fputs(text, stderr); free(text); }
            else      fprintf(stderr, "%s\n", bd.msg);
            free(buf);
            return NULL;
        }
    }
    return buf;
}

/* Turns a module name into the project-relative path (no extension)
** that both the source (<base>/<relpath>.lpp) and the compiled output
** (<build>/<relpath>.lua) live at, or returns 0 if the name is not
** acceptable.
**
** Module names follow Lua's own require() convention: '.' and '/' both
** separate path segments, so "sub.mod" and "sub/mod" are the same
** module (sub/mod.lpp) -- which is also what plain require() looks for
** under package.path, so no custom searcher is needed.
**
** Every segment must be non-empty and free of '\\'. That single rule
** rejects ".." (it maps to empty segments), absolute paths ("/x"),
** and "a//b" / "a." / ".a" -- everything that could resolve a source
** OUTSIDE the project root, or, worse, make depwalk WRITE outside
** .luapp-build: before this check, `import "../x"` compiled
** <entry-dir>/../x.lpp and wrote <entry-dir>/.luapp-build/../x.lua,
** i.e. <entry-dir>/x.lua -- silently overwriting a hand-written file. */
static int depwalk_modname_to_relpath(const char *modname,
                                       char *out, size_t out_sz) {
    size_t n = strlen(modname);
    if (n == 0 || n >= out_sz) return 0;

    size_t seg_len = 0;
    for (size_t i = 0; i < n; i++) {
        char c = modname[i];
        if (c == '\\') return 0;
        if (c == '.' || c == '/') {
            if (seg_len == 0) return 0;           /* empty segment */
            out[i] = '/';
            seg_len = 0;
        } else {
            out[i] = c;
            seg_len++;
        }
    }
    if (seg_len == 0) return 0;                   /* trailing separator */
    out[n] = '\0';
    return 1;
}

/* Searches for <relpath>.lpp: first under the entry file's own
** directory (base_dir -- the single project root; see depwalk.h's
** header comment on why resolution isn't per-file), then, if not
** found there, under each directory listed in the LUAPP_PATH
** environment variable (colon-separated, checked in the order given,
** first match wins, so the 53 shipped
** src/libraries/ files, and any other shared modules, can be
** `import`ed from a project that isn't sitting right next to them).
** Fills out_path and returns 1 on the first match; returns 0 if
** <relpath>.lpp isn't found anywhere, which -- same as before
** LUAPP_PATH existed -- is not itself an error (see the header
** comment: the name may still resolve at run time via Lua's own
** require()). */
static int depwalk_join(char *out, size_t sz, const char *dir,
                        const char *rel, const char *ext) {
    /* "<dir>/<rel><ext>" into out. Returns 0, leaving out empty, when
    ** it does not fit, so a path that is too long is never half-used. */
    int n = snprintf(out, sz, "%s/%s%s", dir, rel, ext);
    if (n < 0 || (size_t)n >= sz) {
        if (sz) out[0] = '\0';
        return 0;
    }
    return 1;
}

static int depwalk_find_source(const char *base_dir, const char *relpath,
                                char *out_path, size_t out_sz) {
    struct stat sb;

    if (depwalk_join(out_path, out_sz, base_dir, relpath, ".lpp") &&
        stat(out_path, &sb) == 0 && S_ISREG(sb.st_mode)) return 1;

    const char *luapp_path = getenv("LUAPP_PATH");
    if (!luapp_path || !luapp_path[0]) return 0;

    char search[LUAPP_DEPWALK_MAX_PATH];
    size_t n = strlen(luapp_path);
    if (n >= sizeof(search)) n = sizeof(search) - 1;
    memcpy(search, luapp_path, n);
    search[n] = '\0';

    char *save = NULL;
    for (char *dir = strtok_r(search, ":", &save); dir;
         dir = strtok_r(NULL, ":", &save)) {
        if (!dir[0]) continue;              /* skip empty entries, e.g. "::" */
        if (!depwalk_join(out_path, out_sz, dir, relpath, ".lpp")) continue;
        if (stat(out_path, &sb) == 0 && S_ISREG(sb.st_mode)) return 1;
    }
    return 0;
}

/* ============================================================
   IMPORT COLLECTION -- generic recursive AST walk
   ============================================================ */

static int depwalk_already_known(DepWalkState *st, const char *relpath) {
    for (int i = 0; i < st->processed_count; i++)
        if (strcmp(st->processed[i], relpath) == 0) return 1;
    for (int i = 0; i < st->queue_count; i++)
        if (strcmp(st->queue[i], relpath) == 0) return 1;
    return 0;
}

static void depwalk_collect_imports(Node *n, DepWalkState *st) {
    if (!n) return;
    if ((n->type == NODE_IMPORT || n->type == NODE_REQUIRE) && n->sval[0]) {
        char rel[LUAPP_DEPWALK_MAX_PATH];
        if (!depwalk_modname_to_relpath(n->sval, rel, sizeof(rel))) {
            fprintf(stderr,
                    "Module Error: %s:%d: invalid module name '%s' "
                    "(names are relative to the project root: no '..', "
                    "no leading '/', no empty path segments)\n",
                    st->cur_file ? st->cur_file : "?", n->line, n->sval);
            st->had_error = 1;
        } else if (!depwalk_already_known(st, rel) &&
                   st->queue_count < LUAPP_DEPWALK_MAX_DEPS) {
            st->queue[st->queue_count++] = strdup(rel);
        }
    }
    depwalk_collect_imports(n->left,     st);
    depwalk_collect_imports(n->right,    st);
    depwalk_collect_imports(n->cond,     st);
    depwalk_collect_imports(n->body,     st);
    depwalk_collect_imports(n->elsebody, st);
    depwalk_collect_imports(n->args,     st);
    depwalk_collect_imports(n->params,   st);
    depwalk_collect_imports(n->cases,    st);
    depwalk_collect_imports(n->init,     st);
    depwalk_collect_imports(n->step,     st);
    depwalk_collect_imports(n->next,     st);
}

/* ============================================================
   PUBLIC ENTRY POINT
   ============================================================ */

char *luapp_resolve_dependencies(const char *entry_file, Node *entry_ast,
                                  int *out_ok) {
    *out_ok = 1;

    DepWalkState st;
    memset(&st, 0, sizeof(st));
    depwalk_dirname(entry_file, st.base_dir, sizeof(st.base_dir));
    int bn = snprintf(st.build_dir, sizeof(st.build_dir), "%s/.luapp-build",
                      st.base_dir);
    if (bn < 0 || (size_t)bn >= sizeof(st.build_dir)) {
        fprintf(stderr, "Module Error: project path too long: %s\n",
                st.base_dir);
        *out_ok = 0;
        return NULL;
    }

    st.cur_file = entry_file;
    depwalk_collect_imports(entry_ast, &st);
    if (st.had_error) {
        for (int i = 0; i < st.queue_count; i++) free(st.queue[i]);
        *out_ok = 0;
        return NULL;
    }
    if (st.queue_count == 0) return NULL; /* nothing to build */

    while (st.queue_count > 0 && !st.had_error) {
        char *relpath = st.queue[--st.queue_count];

        int already_built = 0;
        for (int i = 0; i < st.processed_count; i++) {
            if (strcmp(st.processed[i], relpath) == 0) { already_built = 1; break; }
        }
        if (already_built) { free(relpath); continue; }

        char src_path[LUAPP_DEPWALK_MAX_PATH];

        /* No <name>.lpp under the project root or anywhere on
        ** LUAPP_PATH: NOT an error. The name may be a LuaJIT built-in
        ** (ffi, bit, jit, string.buffer), a plain .lua file, or a C
        ** module -- all of which Lua's own require() finds at run
        ** time. (Treating this as fatal, as the first version did, made
        ** `require("ffi")` and `import "bit"` unusable.) A name that
        ** genuinely resolves to nothing fails at run time with Lua's
        ** standard "module 'x' not found" error, which lists every
        ** place that was searched. */
        if (!depwalk_find_source(st.base_dir, relpath, src_path, sizeof(src_path))) {
            free(relpath);
            continue;
        }

        char *src = depwalk_read_file(src_path);
        if (!src) {
            fprintf(stderr, "Module Error: cannot read %s\n", src_path);
            st.had_error = 1;
            free(relpath);
            break;
        }

        Parser *p   = parser_new(src);
        Node   *ast = parser_parse(p);
        if (parser_has_error(p)) {
            fprintf(stderr, "Module Error: syntax error in %s\n", src_path);
            {
                const LppSink *sk = parser_diags(p);
                const LppDiag *dg = NULL;
                for (size_t k = 0; sk && k < lpp_sink_count(sk); k++)
                    if (lpp_sink_at(sk, k)->severity == LPP_SEV_ERROR) { dg = lpp_sink_at(sk, k); break; }
                char *text = NULL;
                if (dg) {
                    size_t n = strlen(src);
                    int bom = (n >= 3 && (unsigned char)src[0] == 0xEF && (unsigned char)src[1] == 0xBB &&
                               (unsigned char)src[2] == 0xBF) ? 3 : 0;
                    LppReportCtx ctx = { src_path, src + bom, n - (size_t)bom, bom, NULL };
                    text = lpp_render_human_alloc(dg, &ctx);
                }
                if (text) { fputs(text, stderr); free(text); }
                else      fprintf(stderr, "%s\n", parser_get_error(p));
            }
            st.had_error = 1;
            node_free(ast); parser_free(p); free(src); free(relpath);
            break;
        }

        TranspileOpts opts = transpile_opts_default();
        opts.source_name  = relpath;
        opts.module_mode  = true;
        opts.optimize     = 1;

        TranspileResult r = transpiler2_compile((ASTNode *)ast, opts);
        if (error_list_has_errors(r.errors)) {
            error_list_print(r.errors, relpath);
            st.had_error = 1;
            transpile_result_destroy(r);
            node_free(ast); parser_free(p); free(src); free(relpath);
            break;
        }

        char out_path[LUAPP_DEPWALK_MAX_PATH];
        if (!depwalk_join(out_path, sizeof(out_path), st.build_dir, relpath,
                          ".lua")) {
            fprintf(stderr, "Module Error: path too long for module %s\n",
                    relpath);
            st.had_error = 1;
            transpile_result_destroy(r);
            node_free(ast); parser_free(p); free(src); free(relpath);
            break;
        }
        char out_dir[LUAPP_DEPWALK_MAX_PATH];
        depwalk_dirname(out_path, out_dir, sizeof(out_dir));
        depwalk_mkdir_p(out_dir);  /* also creates .luapp-build itself,
                                   ** lazily -- a project that only
                                   ** requires built-ins gets no
                                   ** stray empty directory */

        FILE *outf = fopen(out_path, "wb");
        if (outf) {
            fwrite(r.code, 1, strlen(r.code), outf);
            fclose(outf);
            st.built_count++;
        } else {
            fprintf(stderr, "Module Error: cannot write %s\n", out_path);
            st.had_error = 1;
        }

        /* This dependency's own imports resolve against the SAME
        ** base_dir (the entry file's directory) -- see the header
        ** comment on why resolution is single-root, not per-file. */
        st.cur_file = src_path;
        depwalk_collect_imports(ast, &st);

        if (st.processed_count < LUAPP_DEPWALK_MAX_DEPS) {
            st.processed[st.processed_count++] = relpath;
        } else {
            free(relpath);
        }

        transpile_result_destroy(r);
        node_free(ast);
        parser_free(p);
        free(src);
    }

    for (int i = 0; i < st.queue_count; i++) free(st.queue[i]);

    char *result = NULL;
    if (st.had_error) {
        *out_ok = 0;
    } else if (st.built_count > 0) {
        result = strdup(st.build_dir);
    }
    for (int i = 0; i < st.processed_count; i++) free(st.processed[i]);
    return result;
}
