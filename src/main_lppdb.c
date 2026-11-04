/*
** lppdb -- the Lua++ checker and debugger (command-line driver)
** Copyright (c) 2025-2026 Noor AlHussain -- MIT License
**
** Part 25 checkpoint 4 / L0.3. lppdb is its own binary (decision 10), NOT a
** subcommand of lua++: lua++ stays the product (compile + run on LuaJIT) and
** lppdb is the tool you point at a program to find out what is wrong with it.
** The tree-walk interpreter moved here from lua++ (decision 1): it is the
** test and debug oracle, not a user-facing runtime.
**
**   lppdb check [--format=human|json|sarif] [--max-errors=N] <file.lpp>
**   lppdb interp [<file.lpp> | -e <code>]
**   lppdb help [command]
**   lppdb version
**
** Build (no VM: lppdb does not link LuaJIT):
**   gcc -O2 -o lppdb src/main_lppdb.c src/diag/diag.c src/diag/diag_report.c \
**       src/lexer/lexer.c src/parser/parser.c src/interpreter/interpreter.c \
**       -I src -lm
**
** This file is the DRIVER: it reads files and prints. Everything it calls for
** `check` (lexer, parser, diag, diag_report) is pure -- see
** tests/integration/run_purity.sh. `check` is the recipe tests/integration/
** diag_dump.c has always been (byte-level findings first, then the parser's
** sink), and tests/integration/run_lppdb.sh holds the two byte-identical.
**
** Messages: usage errors are "lppdb <command>: ..." (like lua++); a file that cannot be
** read is "Error: ..." (the text lua++ has always printed, and the old --interp).
**
** Exit codes
**   check   0 no errors   1 errors found   2 usage error or unreadable file
**   interp  0 ran fine    1 any failure (parse error, runtime error, bad file)
**   any     2 for a usage error
*/

#include "diag/diag.h"
#include "lexer/lexer.h"
#include "parser/parser.h"
#include "interpreter/interpreter.h"
#include "version.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define PROG "lppdb"

typedef enum { FMT_HUMAN, FMT_JSON, FMT_SARIF } Format;

/* ============================================================
   small helpers
   ============================================================ */

static int usage_error(const char *where, const char *fmt, const char *arg) {
    fprintf(stderr, PROG "%s%s: ", where[0] ? " " : "", where);
    fprintf(stderr, fmt, arg);
    fprintf(stderr, "\nTry: " PROG " help%s%s\n", where[0] ? " " : "", where);
    return 2;
}

/* The whole file into a NUL-terminated buffer, or NULL after saying why.
** Only regular files: a directory or a FIFO has no honest size. */
static char *read_source(const char *path, size_t *out_len) {
    struct stat st;
    if (stat(path, &st) != 0) {
        fprintf(stderr, "Error: cannot open '%s'\n", path);
        return NULL;
    }
    if (!S_ISREG(st.st_mode)) {
        fprintf(stderr, "Error: '%s' is not a regular file\n", path);
        return NULL;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "Error: cannot open '%s'\n", path);
        return NULL;
    }
    size_t n = (size_t)st.st_size;
    char *buf = (char *)malloc(n + 1);
    if (!buf) {
        fclose(f);
        fprintf(stderr, "Error: out of memory reading '%s'\n", path);
        return NULL;
    }
    size_t got = fread(buf, 1, n, f);
    fclose(f);
    if (got != n) {
        free(buf);
        fprintf(stderr, "Error: could not read all of '%s'\n", path);
        return NULL;
    }
    buf[n] = '\0';
    *out_len = n;
    return buf;
}

/* ============================================================
   check
   ============================================================ */

/* Write the whole sink in the requested format to stdout.
** Returns 0, or -1 if memory ran out (nothing half-written is flushed). */
static int print_report(Format fmt, const LppSink *s, const LppReportCtx *c) {
    if (fmt == FMT_HUMAN) {
        for (size_t i = 0; i < lpp_sink_count(s); i++) {
            const LppDiag *d = lpp_sink_at(s, i);
            size_t need = lpp_render_human(d, c, NULL, 0);
            char *b = (char *)malloc(need + 1);
            if (!b) return -1;
            lpp_render_human(d, c, b, need + 1);
            fwrite(b, 1, need, stdout);
            free(b);
        }
        return 0;
    }
    size_t need = (fmt == FMT_JSON) ? lpp_render_json(s, c, NULL, 0)
                                    : lpp_render_sarif(s, c, NULL, 0);
    char *b = (char *)malloc(need + 1);
    if (!b) return -1;
    if (fmt == FMT_JSON) lpp_render_json(s, c, b, need + 1);
    else                 lpp_render_sarif(s, c, b, need + 1);
    fwrite(b, 1, need, stdout);
    free(b);
    return 0;
}

static void print_help_check(FILE *out) {
    fprintf(out,
        "Usage: " PROG " check [--format=human|json|sarif] [--max-errors=N] <file.lpp>\n"
        "\n"
        "Reports every diagnostic the front end finds in one file: after an error the\n"
        "parser skips to the next statement and goes on, so one run shows all of them.\n"
        "  --max-errors=N   show at most N (default 50); 1 stops at the first error\n"
        "                   and does not try to recover\n"
        "  --format=human   rustc-style text on stdout (default);\n"
        "                   a one-line summary on stderr\n"
        "  --format=json    one lppdiag/1 JSON document on stdout\n"
        "  --format=sarif   one SARIF 2.1.0 document on stdout\n"
        "\n"
        "json and sarif are experimental until 1.0: a change that breaks a reader raises\n"
        "the number in lppdiag/N and is listed in the CHANGELOG.\n"
        "\n"
        "Exit: 0 no errors, 1 errors found, 2 usage error or unreadable file.\n");
}

static int cmd_check(int argc, char **argv) {
    Format      fmt  = FMT_HUMAN;
    const char *file = NULL;
    int         no_more_opts = 0;
    int         max_errors = 50;

    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];
        if (!no_more_opts && strcmp(a, "--") == 0) {
            no_more_opts = 1;
        } else if (!no_more_opts && (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0)) {
            print_help_check(stdout);
            return 0;
        } else if (!no_more_opts &&
                   (strncmp(a, "--format=", 9) == 0 || strcmp(a, "--format") == 0)) {
            const char *v;
            if (a[8] == '=') v = a + 9;
            else if (i + 1 < argc) v = argv[++i];
            else return usage_error("check", "--format needs a value%s", "");
            if      (strcmp(v, "human") == 0) fmt = FMT_HUMAN;
            else if (strcmp(v, "json")  == 0) fmt = FMT_JSON;
            else if (strcmp(v, "sarif") == 0) fmt = FMT_SARIF;
            else return usage_error("check", "unknown format '%s' (human, json or sarif)", v);
        } else if (!no_more_opts &&
                   (strncmp(a, "--max-errors=", 13) == 0 || strcmp(a, "--max-errors") == 0)) {
            const char *v;
            if (a[12] == '=') v = a + 13;
            else if (i + 1 < argc) v = argv[++i];
            else return usage_error("check", "--max-errors needs a value%s", "");
            char *end = NULL;
            long  n   = strtol(v, &end, 10);
            if (v[0] == '\0' || *end != '\0' || n < 1 || n > 1000)
                return usage_error("check", "--max-errors wants a number from 1 to 1000, not '%s'", v);
            max_errors = (int)n;
        } else if (!no_more_opts && a[0] == '-' && a[1] != '\0') {
            return usage_error("check", "unknown option '%s'", a);
        } else if (file) {
            return usage_error("check", "one file at a time (got a second: '%s')", a);
        } else {
            file = a;
        }
    }
    if (!file) return usage_error("check", "missing <file.lpp>%s", "");

    size_t n = 0;
    char  *buf = read_source(file, &n);
    if (!buf) return 2;

    LppDiag     bd;
    LppSink    *own   = NULL;     /* the sink we made (byte-level findings or empty) */
    LppSink    *capped = NULL;    /* the first --max-errors of the parser's diagnostics */
    Parser     *p     = NULL;
    Node       *ast   = NULL;
    const LppSink *s  = NULL;
    LppReportCtx ctx;
    int         rc;

    if (lexer_check_bytes_diag(buf, n, &bd) != 0) {
        /* A NUL byte or a UTF-16 file: reported before parsing, the way the
        ** file readers behave. Offsets are into the whole file (no BOM skip). */
        own = lpp_sink_new(4);
        if (!own) { free(buf); fprintf(stderr, PROG ": out of memory\n"); return 2; }
        lpp_sink_emit(own, &bd);
        s   = own;
        ctx = (LppReportCtx){ file, buf, n, 0, LUAPP_VERSION };
    } else {
        p   = parser_new(buf);
        if (max_errors > 1) parser_set_recovery(p, 1);   /* report every error, not only the first */
        ast = parser_parse(p);
        s   = parser_diags(p);
        if (s && lpp_sink_count(s) > (size_t)max_errors) {
            capped = lpp_sink_new((size_t)max_errors);   /* counts what it could not hold as dropped */
            if (capped) {
                for (size_t i = 0; i < lpp_sink_count(s); i++) lpp_sink_emit(capped, lpp_sink_at(s, i));
                s = capped;
            }
        }
        if (!s) {
            own = lpp_sink_new(1);
            if (!own) {
                node_free(ast); parser_free(p); free(buf);
                fprintf(stderr, PROG ": out of memory\n");
                return 2;
            }
            s = own;
        }
        int bom = (n >= 3 && (unsigned char)buf[0] == 0xEF &&
                   (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF) ? 3 : 0;
        ctx = (LppReportCtx){ file, buf + bom, n - (size_t)bom, bom, LUAPP_VERSION };
    }

    size_t errors  = lpp_sink_errors(s);
    size_t dropped = lpp_sink_dropped(s);
    rc = errors > 0 ? 1 : 0;

    if (print_report(fmt, s, &ctx) != 0) {
        fprintf(stderr, PROG ": out of memory while writing the report\n");
        rc = 2;
    } else if (fflush(stdout) != 0 || ferror(stdout)) {
        fprintf(stderr, PROG ": could not write the report\n");
        rc = 2;
    } else if (fmt == FMT_HUMAN) {
        if (errors == 0) {
            fprintf(stderr, "%s: no errors\n", file);
        } else if (dropped > 0) {
            fprintf(stderr, "%s: %zu error%s (%zu not shown)\n", file, errors,
                    errors == 1 ? "" : "s", dropped);
        } else {
            fprintf(stderr, "%s: %zu error%s\n", file, errors, errors == 1 ? "" : "s");
        }
    }

    if (own)    lpp_sink_free(own);
    if (capped) lpp_sink_free(capped);
    if (p)   { node_free(ast); parser_free(p); }
    free(buf);
    return rc;
}

/* ============================================================
   interp -- the tree-walk interpreter, kept as the test oracle
   ============================================================ */

/* Print the first error of a failed parse the way `check` does (see the same function in
** main_luajit.c): the reporter's text on stderr. */
static void print_front_end_error(const char *file, const char *src, Parser *p) {
    const LppSink *s = parser_diags(p);
    const LppDiag *d = NULL;
    for (size_t i = 0; s && i < lpp_sink_count(s); i++) {
        if (lpp_sink_at(s, i)->severity == LPP_SEV_ERROR) { d = lpp_sink_at(s, i); break; }
    }
    if (d) {
        size_t n   = strlen(src);
        int    bom = (n >= 3 && (unsigned char)src[0] == 0xEF && (unsigned char)src[1] == 0xBB &&
                      (unsigned char)src[2] == 0xBF) ? 3 : 0;
        LppReportCtx ctx = { file, src + bom, n - (size_t)bom, bom, LUAPP_VERSION };
        char *text = lpp_render_human_alloc(d, &ctx);
        if (text) { fputs(text, stderr); free(text); return; }
    }
    fprintf(stderr, "%s\n", parser_get_error(p));
}

/* Run one chunk (`name` is what the reports call it). 0 = fine, 1 = parse error or
** runtime error (printed). */
static int interp_run_source(Interp *it, const char *src, const char *name) {
    Parser *p   = parser_new(src);
    Node   *ast = parser_parse(p);

    if (parser_has_error(p)) {
        print_front_end_error(name, src, p);
        node_free(ast);
        parser_free(p);
        return 1;
    }

    interp_exec(it, ast);
    int had_err = interp_has_error(it);
    if (had_err) {
        fprintf(stderr, "%s\n", interp_get_error(it));
        interp_clear_error(it);
    }

    node_free(ast);
    parser_free(p);
    return had_err ? 1 : 0;
}

static int interp_repl(Interp *it) {
    printf(PROG " " LUAPP_VERSION " -- tree-walk interpreter (the test oracle)\n");
    char line[4096];
    while (1) {
        printf("> ");
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) { printf("\n"); break; }
        size_t len = strlen(line);
        if (len > 0 && line[len - 1] == '\n') line[--len] = '\0';
        if (len == 0) continue;
        if (strcmp(line, "exit") == 0 || strcmp(line, "quit") == 0) break;
        interp_run_source(it, line, "<stdin>");
    }
    return 0;
}

static void print_help_interp(FILE *out) {
    fprintf(out,
        "Usage: " PROG " interp [<file.lpp> | -e <code>]\n"
        "\n"
        "Runs a program with the tree-walk interpreter: the oracle the JIT\n"
        "backend of lua++ is tested against, not a user-facing runtime.\n"
        "With no argument it starts a one-line-at-a-time prompt.\n"
        "\n"
        "Exit: 0 ran fine, 1 on any failure, 2 usage error.\n");
}

static int cmd_interp(int argc, char **argv) {
    const char *file = NULL, *code = NULL;
    int         no_more_opts = 0;

    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];
        if (!no_more_opts && strcmp(a, "--") == 0) {
            no_more_opts = 1;
        } else if (!no_more_opts && (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0)) {
            print_help_interp(stdout);
            return 0;
        } else if (!no_more_opts && strcmp(a, "-e") == 0) {
            if (i + 1 >= argc) return usage_error("interp", "-e needs a code argument%s", "");
            if (code) return usage_error("interp", "-e given twice%s", "");
            code = argv[++i];
        } else if (!no_more_opts && a[0] == '-' && a[1] != '\0') {
            return usage_error("interp", "unknown option '%s'", a);
        } else if (file) {
            return usage_error("interp", "one file at a time (got a second: '%s')", a);
        } else {
            file = a;
        }
    }
    if (file && code) return usage_error("interp", "give a file or -e <code>, not both%s", "");

    Interp *it = interp_new();
    if (!it) { fprintf(stderr, PROG ": could not create the interpreter\n"); return 1; }

    int rc;
    if (code) {
        rc = interp_run_source(it, code, "<-e>");
    } else if (file) {
        size_t n = 0;
        char  *src = read_source(file, &n);
        if (!src) { interp_free(it); return 1; }
        LppDiag bd;
        if (lexer_check_bytes_diag(src, n, &bd) != 0) {
            LppReportCtx ctx = { file, src, n, 0, LUAPP_VERSION };
            char *text = lpp_render_human_alloc(&bd, &ctx);
            if (text) { fputs(text, stderr); free(text); }
            else      fprintf(stderr, "Error: %s: %s\n", file, bd.msg);
            free(src);
            interp_free(it);
            return 1;
        }
        rc = interp_run_source(it, src, file);
        free(src);
    } else {
        rc = interp_repl(it);
    }
    interp_free(it);
    return rc;
}

/* ============================================================
   help / version / main
   ============================================================ */

static void print_help(FILE *out) {
    fprintf(out,
        PROG " " LUAPP_VERSION " -- the Lua++ checker and debugger\n"
        "\n"
        "Usage: " PROG " <command> [options]\n"
        "\n"
        "Commands:\n"
        "  check <file>      report every diagnostic of a file\n"
        "  interp [file]     run with the tree-walk interpreter (the test oracle)\n"
        "  version           print the version\n"
        "  help [command]    help for a command\n"
        "\n"
        "lua++ runs programs; " PROG " finds out what is wrong with them.\n");
}

static int cmd_help(int argc, char **argv) {
    if (argc == 0) { print_help(stdout); return 0; }
    if (argc > 1)  return usage_error("help", "one command at a time%s", "");
    if (strcmp(argv[0], "-h") == 0 || strcmp(argv[0], "--help") == 0) argv[0] = (char *)"help";
    if      (strcmp(argv[0], "check")   == 0) print_help_check(stdout);
    else if (strcmp(argv[0], "interp")  == 0) print_help_interp(stdout);
    else if (strcmp(argv[0], "version") == 0) printf("Usage: " PROG " version\n\nPrints the version.\n");
    else if (strcmp(argv[0], "help")    == 0) printf("Usage: " PROG " help [command]\n\nShows the command list or one command's help.\n");
    else return usage_error("help", "unknown command '%s'", argv[0]);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) { print_help(stderr); return 2; }

    const char *cmd = argv[1];
    int         n   = argc - 2;
    char      **rest = argv + 2;

    if (strcmp(cmd, "check")  == 0) return cmd_check(n, rest);
    if (strcmp(cmd, "interp") == 0) return cmd_interp(n, rest);
    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0)
        return cmd_help(strcmp(cmd, "help") == 0 ? n : 0, rest);
    if (strcmp(cmd, "version") == 0 || strcmp(cmd, "--version") == 0) {
        if (n == 1 && (strcmp(rest[0], "-h") == 0 || strcmp(rest[0], "--help") == 0))
            return cmd_help(1, (char *[]){ (char *)"version" });
        if (n > 0) return usage_error("version", "takes no arguments%s", "");
        printf(PROG " " LUAPP_VERSION "\n");
        return 0;
    }
    return usage_error("", "unknown command '%s'", cmd);
}
