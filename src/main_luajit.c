/*
** Lua++ CLI -- the product binary (LuaJIT backend)
** Copyright (c) 2025-2026 Noor AlHussain -- MIT License
**
** Pipeline:
**   Lua++ source
**     -> Lexer       (src/lexer/lexer.c)
**     -> Parser      (src/parser/parser.c)
**     -> AST
**     -> transpiler2 (src/transpiler2/ -- core/, emitters/, optimizer/, codegen/)
**     -> Lua code string
**     -> LuaJIT (full JIT, FFI, native speed)
**
** Performance target:
**   1M loop: ~3ms  (the tree-walk interpreter needed ~3500ms; it now lives in lppdb)
**
** Build:
**   gcc -O2 -o lua++ src/main_luajit.c src/depwalk.c src/diag/diag.c \
**       src/lexer/lexer.c src/parser/parser.c \
**       src/transpiler2/core/transpiler_core.c \
**       src/transpiler2/core/emit.c src/transpiler2/core/scope.c \
**       src/transpiler2/core/symbol_table.c src/transpiler2/emitters/emit_expr.c \
**       src/transpiler2/emitters/emit_stmt.c src/transpiler2/emitters/emit_class.c \
**       src/transpiler2/emitters/emit_func.c src/transpiler2/emitters/emit_module.c \
**       src/transpiler2/optimizer/optimizer.c src/transpiler2/codegen/codegen.c \
**       src/transpiler2/codegen/sourcemap.c -I luajit/src -I src \
**       luajit/src/libluajit.a -lpthread -lm -ldl
**
** Usage (the commands are at the bottom of this file; `lua++ help` prints them):
**   lua++                      -- interactive session
**   lua++ file.lpp             -- run a file (same as `lua++ run file.lpp`)
**   lua++ eval "code"          -- run a snippet
**   lua++ emit file.lpp        -- print the generated Lua
**   lua++ version | help
**
** The tree-walk interpreter is not linked into this binary: it is part of
** lppdb (src/main_lppdb.c), the checker and debugger.
*/

#include "../luajit/src/luapp_bridge.h"
#include "lpp_str.h"
#include "diag/diag.h"
#include "version.h"
#include "lexer/lexer.h"
#include "parser/parser.h"
#include "transpiler2/transpiler2.h"
#include "transpiler2/errlist_stdio.h"
#include "transpiler2/codegen/sourcemap.h"
#include "depwalk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* ============================================================
   VERSION
   ============================================================ */

#define LUAPP_FULL_VERSION   "Lua++ " LUAPP_VERSION
#define LUAPP_PROMPT         ">> "
#define LUAPP_PROMPT_CONT    ".. "

/* ============================================================
   VM STRUCT
   ============================================================ */

typedef struct {
    lua_State    *L;         /* LuaJIT state (always created)       */
    int           jit;       /* 1 = LuaJIT's compiler on, 0 = off   */
    int           emit_comments; /* 1 = keep source comments in the
                              ** generated Lua (`emit --comments`) */
    const char   *source_name;/* current source file name           */
    int           in_repl;    /* true only while run_repl()'s loop is
                              ** active; makes luapp_transpile() set
                              ** TranspileOpts.repl_mode so top-level
                              ** `var` declarations persist as Lua
                              ** globals across separate REPL inputs
                              ** instead of vanishing as locals when
                              ** each input's chunk finishes running. */
    SourceMap    *srcmap;    /* .lua-line -> .lpp-line map for the
                              ** program currently loaded via
                              ** luapp_transpile(); owned by the VM,
                              ** replaced (old one destroyed) each
                              ** time a new program is transpiled.
                              ** Used to translate LuaJIT load/runtime
                              ** error line numbers back to the
                              ** original .lpp source line, since
                              ** without this a user only ever sees
                              ** the line number inside the *generated*
                              ** Lua (which includes ~170 lines of
                              ** runtime preamble before their code
                              ** even starts) — see docs/architecture.md
                              ** for why this mattered enough to fix. */
} LuappVM;

/* ============================================================
   LUAJIT STANDARD LIBRARY
   ============================================================ */

static const char *LUAPP_STDLIB_LUA =
    "PRINT = print\n"
    "Print = print\n"
    "PI    = math.pi\n"
    "TAU   = math.pi * 2\n"
    "sqrt  = math.sqrt\n"
    "floor = math.floor\n"
    "ceil  = math.ceil\n"
    "abs   = math.abs\n"
    "sin   = math.sin\n"
    "cos   = math.cos\n"
    "tan   = math.tan\n"
    "atan2 = math.atan2 or function(y,x) return math.atan(y,x) end\n"
    "max   = math.max\n"
    "min   = math.min\n"
    "random = math.random\n"
    "rand   = math.random\n"
    "pow    = function(a,b) return a^b end\n"
    "clamp  = function(v,lo,hi) return math.min(math.max(v,lo),hi) end\n"
    "lerp   = function(a,b,t) return a+(b-a)*t end\n"
    "tostr  = tostring\n"
    "tonum  = tonumber\n"
    "strfmt = string.format\n"
    "strlen = string.len\n"
    "strsub = string.sub\n"
    "strupper = string.upper\n"
    "strlower = string.lower\n"
    "strfind  = string.find\n"
    "strrep   = string.rep\n"
    "tinsert = table.insert\n"
    "tremove = table.remove\n"
    "tsort   = table.sort\n"
    "tconcat = table.concat\n"
    "tunpack = table.unpack or unpack\n"
    "time    = os.time\n"
    "clock   = os.clock\n"
    "isnil    = function(v) return v == nil end\n"
    "isnumber = function(v) return type(v) == 'number' end\n"
    "isstring = function(v) return type(v) == 'string' end\n"
    "istable  = function(v) return type(v) == 'table' end\n"
    "isfunc   = function(v) return type(v) == 'function' end\n"
    "function _luapp_instanceof(obj, cls)\n"
    "    if type(obj) ~= 'table' then return false end\n"
    "    local mt = getmetatable(obj)\n"
    "    while mt do\n"
    "        if mt == cls then return true end\n"
    "        mt = mt.__parent\n"
    "    end\n"
    "    return false\n"
    "end\n"
    "function _luapp_typeof(v)\n"
    "    local t = type(v)\n"
    "    if t == 'table' then\n"
    "        local mt = getmetatable(v)\n"
    "        if mt and mt.__name then return mt.__name end\n"
    "    end\n"
    "    return t\n"
    "end\n"
    "function _luapp_coalesce(a, b)\n"
    "    if a ~= nil then return a else return b end\n"
    "end\n"
    "function _luapp_safenav(obj, field)\n"
    "    if obj == nil then return nil end\n"
    "    return obj[field]\n"
    "end\n"
    "function _luapp_safecall(obj, method, ...)\n"
    "    if obj == nil then return nil end\n"
    "    local fn = obj[method]\n"
    "    if fn == nil then return nil end\n"
    "    return fn(obj, ...)\n"
    "end\n"
    "_LUAPP_EVENTS = {}\n"
    "function _luapp_on(event, fn)\n"
    "    if not _LUAPP_EVENTS[event] then _LUAPP_EVENTS[event] = {} end\n"
    "    table.insert(_LUAPP_EVENTS[event], {fn=fn, once=false})\n"
    "end\n"
    "function _luapp_once(event, fn)\n"
    "    if not _LUAPP_EVENTS[event] then _LUAPP_EVENTS[event] = {} end\n"
    "    table.insert(_LUAPP_EVENTS[event], {fn=fn, once=true})\n"
    "end\n"
    "function _luapp_emit(event, ...)\n"
    "    local listeners = _LUAPP_EVENTS[event]\n"
    "    if not listeners then return end\n"
    "    local keep = {}\n"
    "    for _, entry in ipairs(listeners) do\n"
    "        entry.fn(...)\n"
    "        if not entry.once then table.insert(keep, entry) end\n"
    "    end\n"
    "    _LUAPP_EVENTS[event] = keep\n"
    "end\n"
    "Array = {}\n"
    "Array.__index = Array\n"
    "Array.__name  = 'Array'\n"
    "function Array.new(...)\n"
    "    local self = setmetatable({}, Array)\n"
    "    self._data = {...}\n"
    "    self._size = select('#', ...)\n"
    "    return self\n"
    "end\n"
    "function Array:push(v)\n"
    "    self._size = self._size + 1\n"
    "    self._data[self._size] = v\n"
    "end\n"
    "function Array:pop()\n"
    "    if self._size == 0 then return nil end\n"
    "    local v = self._data[self._size]\n"
    "    self._data[self._size] = nil\n"
    "    self._size = self._size - 1\n"
    "    return v\n"
    "end\n"
    "function Array:get(i)   return self._data[i] end\n"
    "function Array:set(i,v) self._data[i] = v end\n"
    "function Array:len()    return self._size end\n"
    "function Array:first()  return self._data[1] end\n"
    "function Array:last()   return self._data[self._size] end\n"
    "function Array:clear()  self._data = {}; self._size = 0 end\n"
    "function Array:contains(v)\n"
    "    for i=1,self._size do\n"
    "        if self._data[i] == v then return true end\n"
    "    end\n"
    "    return false\n"
    "end\n"
    "function Array:indexOf(v)\n"
    "    for i=1,self._size do\n"
    "        if self._data[i] == v then return i end\n"
    "    end\n"
    "    return -1\n"
    "end\n"
    "function Array:remove(i)\n"
    "    table.remove(self._data, i)\n"
    "    self._size = self._size - 1\n"
    "end\n"
    "function Array:forEach(fn)\n"
    "    for i=1,self._size do fn(self._data[i], i) end\n"
    "end\n"
    "function Array:map(fn)\n"
    "    local out = Array.new()\n"
    "    for i=1,self._size do out:push(fn(self._data[i], i)) end\n"
    "    return out\n"
    "end\n"
    "function Array:filter(fn)\n"
    "    local out = Array.new()\n"
    "    for i=1,self._size do\n"
    "        if fn(self._data[i], i) then out:push(self._data[i]) end\n"
    "    end\n"
    "    return out\n"
    "end\n"
    "function Array:reduce(fn, init)\n"
    "    local acc = init\n"
    "    for i=1,self._size do acc = fn(acc, self._data[i], i) end\n"
    "    return acc\n"
    "end\n"
    "function Array:toTable()\n"
    "    local t = {}\n"
    "    for i=1,self._size do t[i] = self._data[i] end\n"
    "    return t\n"
    "end\n"
    "function Array:sort(cmp) table.sort(self._data, cmp) end\n"
    "function Array:__tostring()\n"
    "    local parts = {}\n"
    "    for i=1,self._size do parts[i] = tostring(self._data[i]) end\n"
    "    return 'Array[' .. table.concat(parts, ', ') .. ']'\n"
    "end\n"
    "setmetatable(Array, { __call = function(_, ...) return Array.new(...) end })\n"
    "instanceof = _luapp_instanceof\n"
    "typeof     = _luapp_typeof\n"
    "function luapp_error(msg, level)\n"
    "    error('[Lua++ Error] ' .. tostring(msg), (level or 1) + 1)\n"
    "end\n";

/* ============================================================
   TRANSPILE HELPER
   ============================================================ */

/* Print the first error of a failed parse the way `lppdb check` does: the header, the
** location, the source line with an underline, the "never closed" note, the fix-it.
** The text quotes the file, and the reporter escapes what it quotes (a diagnostic is
** safe to print). `src` is the text the parser scanned. Only if memory ran out does it
** fall back to the parser's own one-line text. */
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
        LppReportCtx ctx = { file ? file : "<stdin>", src + bom, n - (size_t)bom, bom, NULL };
        char *text = lpp_render_human_alloc(d, &ctx);
        if (text) { fputs(text, stderr); free(text); return; }
    }
    fprintf(stderr, "%s\n", parser_get_error(p));
}

static char *luapp_transpile(LuappVM *vm, const char *src, int *out_len) {
    /* --- parse ----------------------------------------- */
    Parser *p   = parser_new(src);
    Node   *ast = parser_parse(p);

    if (parser_has_error(p)) {
        print_front_end_error(vm->source_name, src, p);
        node_free(ast);
        parser_free(p);
        return NULL;
    }

    /* --- transpile via transpiler2 ---------------------- */
    TranspileOpts opts = transpile_opts_default();
    opts.source_name   = vm->source_name ? vm->source_name : "<stdin>";
    opts.emit_comments = vm->emit_comments;
    opts.repl_mode     = vm->in_repl; /* see LuappVM.in_repl for why */
    opts.optimize      = 1;

    TranspileResult r = transpiler2_compile((ASTNode *)ast, opts);

    node_free(ast);
    parser_free(p);

    /* --- report errors ---------------------------------- */
    if (error_list_has_errors(r.errors)) {
        error_list_print(r.errors, opts.source_name);
        transpile_result_destroy(r);
        return NULL;
    }
    if (r.errors->warning_count > 0) {
        error_list_print(r.errors, opts.source_name);
    }

    /* --- take ownership of the source map --------------- *
    ** Replace whatever map (if any) is left over from a previous
    ** luapp_transpile() call in this VM — relevant for the REPL,
    ** where the same LuappVM transpiles a new chunk per input line.
    ** Every LuaJIT load/runtime error against the code we're about
    ** to return is translated through this map (see vm_run_jit), so
    ** it must stay alive for at least as long as that code runs —
    ** which is exactly the VM's lifetime, not this function's. */
    if (vm->srcmap) srcmap_destroy(vm->srcmap);
    vm->srcmap = r.srcmap;
    r.srcmap   = NULL;          /* prevent transpile_result_destroy
                                 ** from freeing what we just took */

    char *code = r.code;
    r.code = NULL;              /* take ownership */
    if (out_len) *out_len = code ? (int)strlen(code) : 0;
    transpile_result_destroy(r);
    return code;                /* caller must free() */
}

/* ============================================================
   ERROR TRANSLATION
   ============================================================ */

/* Print a LuaJIT error message, translating its embedded generated-
** Lua line number back to the original .lpp source line/column when
** a source map is available for the currently-loaded program.
**
** Without this, every runtime or load error reports a line number
** inside the *generated* Lua — which includes ~170 lines of runtime
** preamble (ArrayList, event helpers, etc.) ahead of the user's own
** code — making the reported line number essentially meaningless to
** someone who has never looked at transpiler2's output. `prefix` is
** the existing category label ("LuaJIT Load Error", "Runtime Error")
** kept for continuity with prior output. */
static void report_lua_error(LuappVM *vm, const char *prefix,
                              const char *lua_error) {
    if (vm->srcmap && lua_error) {
        char *translated = srcmap_translate_error(vm->srcmap, lua_error);
        if (translated) {
            fprintf(stderr, "%s: %s\n", prefix, translated);
            free(translated);
            return;
        }
    }
    /* No map available (or translation failed) — fall back to the
    ** raw LuaJIT message rather than hiding the error entirely. */
    fprintf(stderr, "%s: %s\n", prefix, lua_error ? lua_error : "(unknown)");
}

/* ============================================================
   EXECUTE via LuaJIT
   ============================================================ */

static int vm_run(LuappVM *vm, const char *src) {
    int   lua_len = 0;
    char *lua_src = luapp_transpile(vm, src, &lua_len);
    if (!lua_src) return 1;

    int rc = luaL_loadbuffer(vm->L, lua_src, (size_t)lua_len, "@lua++");
    free(lua_src);

    if (rc != 0) {
        report_lua_error(vm, "LuaJIT Load Error", lua_tostring(vm->L, -1));
        lua_pop(vm->L, 1);
        return 1;
    }

    rc = lua_pcall(vm->L, 0, LUA_MULTRET, 0);
    if (rc != 0) {
        report_lua_error(vm, "Runtime Error", lua_tostring(vm->L, -1));
        lua_pop(vm->L, 1);
        return 1;
    }

    luapp_frame_begin(vm->L);
    luapp_frame_end(vm->L);
    return 0;
}

/* ============================================================
   VM LIFECYCLE
   ============================================================ */

static LuappVM *vm_new(int jit) {
    LuappVM *vm = (LuappVM *)calloc(1, sizeof(LuappVM));
    if (!vm) return NULL;

    vm->jit           = jit;
    vm->emit_comments = 0;

    vm->L = luapp_newstate();
    if (!vm->L) {
        fprintf(stderr, "Fatal: failed to create LuaJIT state\n");
        free(vm);
        return NULL;
    }

    if (jit) luapp_jit_on(vm->L);
    else     luapp_jit_off(vm->L);

    if (luaL_dostring(vm->L, LUAPP_STDLIB_LUA) != 0) {
        fprintf(stderr, "Warning: stdlib load error: %s\n",
                lua_tostring(vm->L, -1));
        lua_pop(vm->L, 1);
    }

    return vm;
}

static void vm_free(LuappVM *vm) {
    if (!vm) return;
    if (vm->L)      luapp_closestate(vm->L);
    if (vm->srcmap) srcmap_destroy(vm->srcmap);
    free(vm);
}

/* ============================================================
   FILE READER
   ============================================================ */

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "Error: cannot open '%s'\n", path); return NULL; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return NULL; }
    char *buf = (char *)malloc((size_t)(sz + 2));
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)sz, f);
    buf[got] = '\0';
    fclose(f);
    {
        LppDiag bd;
        if (lexer_check_bytes_diag(buf, got, &bd) != 0) {
            LppReportCtx ctx = { path, buf, got, 0, NULL };   /* offsets are into the whole file */
            char *text = lpp_render_human_alloc(&bd, &ctx);
            if (text) { fputs(text, stderr); free(text); }
            else      fprintf(stderr, "Error: %s: %s\n", path, bd.msg);
            free(buf);
            return NULL;
        }
    }
    return buf;
}

/* ============================================================
   TIMING
   ============================================================ */

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

/* ============================================================
   EMIT -- print the generated Lua
   ============================================================ */

/* 0 on success, 1 when the program does not compile (the error is printed). */
static int emit_source(LuappVM *vm, const char *src) {
    int   lua_len = 0;
    char *lua_src = luapp_transpile(vm, src, &lua_len);
    if (!lua_src) return 1;
    printf("%s", lua_src);
    free(lua_src);
    return 0;
}

/* ============================================================
   REPL -- multi-line block aware
   ============================================================ */

/*
** Count unmatched open blocks to detect incomplete input.
** Returns > 0 if more input is needed, <= 0 when complete.
*/
static int repl_depth(const char *src) {
    int  depth = 0;
    const char *p = src;
    while (*p) {
        /* skip string literals */
        if (*p == '"' || *p == '\'') {
            char q = *p++;
            while (*p && *p != q) {
                if (*p == '\\' && p[1]) p++;
                p++;
            }
            if (*p) p++;
            continue;
        }
        /* skip line comments */
        if (*p == '-' && p[1] == '-') {
            while (*p && *p != '\n') p++;
            continue;
        }

        /* opening keywords (case-insensitive handled by lowercase check) */
        /* we check lower, mixed handled by parser -- for depth only */
        struct { const char *kw; int delta; } rules[] = {
            {"class ",  +1}, {"Class ",  +1}, {"CLASS ",  +1},
            {"if ",     +1}, {"If ",     +1}, {"IF ",     +1},
            {"while ",  +1}, {"While ",  +1}, {"WHILE ",  +1},
            {"for ",    +1}, {"For ",    +1}, {"FOR ",    +1},
            {"do\n",    +1}, {"do ",     +1}, {"DO\n",    +1}, {"DO ",    +1},
            {"func ",   +1}, {"Func ",   +1}, {"FUNC ",   +1},
            {"match ",  +1}, {"Match ",  +1}, {"MATCH ",  +1},
            {"repeat\n",+1}, {"repeat ", +1}, {"REPEAT\n",+1},{"REPEAT ", +1},
            {"on \"",   +1}, {"ON \"",   +1}, {"on '",    +1},
            {"once \"", +1}, {"ONCE \"", +1},
            {"async ",  +1}, {"ASYNC ",  +1},
            {"end\n",   -1}, {"end ",    -1}, {"end\0",   -1},
            {"END\n",   -1}, {"END ",    -1}, {"END\0",   -1},
            {"until ",  -1}, {"UNTIL ",  -1}, {"until\n", -1},
            {NULL, 0}
        };

        for (int i = 0; rules[i].kw; i++) {
            size_t klen = strlen(rules[i].kw);
            if (strncasecmp(p, rules[i].kw, klen) == 0) {
                depth += rules[i].delta;
                break;
            }
        }
        p++;
    }
    return depth;
}

static void print_banner(LuappVM *vm) {
    /* The frame is as wide as its longest line, so no version or backend string can break it. */
    char line[3][96];
    snprintf(line[0], sizeof line[0], "%s  --  Game Language on LuaJIT", LUAPP_FULL_VERSION);
    snprintf(line[1], sizeof line[1], "Copyright (c) 2025-2026 Noor AlHussain");
    snprintf(line[2], sizeof line[2], "Backend: %s  (%s)", LUAJIT_VERSION, vm->jit ? "JIT active" : "JIT off");
    int w = 0;
    for (int i = 0; i < 3; i++) if ((int)strlen(line[i]) > w) w = (int)strlen(line[i]);
    printf("\n  +");
    for (int i = 0; i < w + 4; i++) putchar('-');
    printf("+\n");
    for (int i = 0; i < 3; i++) printf("  |  %-*s  |\n", w, line[i]);
    printf("  +");
    for (int i = 0; i < w + 4; i++) putchar('-');
    printf("+\n\n");
    printf("  Commands: exit, help, jit on/off, mem, gc\n");
    printf("  Type Lua++ code. Multi-line: just keep typing.\n\n");
}

static void print_repl_help(void) {
    printf("  exit / quit        -- exit REPL\n");
    printf("  jit on / jit off   -- turn the LuaJIT compiler on or off\n");
    printf("  mem                -- show LuaJIT memory\n");
    printf("  gc                 -- force garbage collection\n");
    printf("  dump <code>        -- show generated Lua\n");
    printf("  :type <expr>       -- print the runtime type of an expression\n");
    printf("  history            -- list previously entered code, numbered\n");
    printf("  !N                 -- re-run history entry N\n");
    printf("  help               -- this message\n");
}

/* ============================================================
   REPL HISTORY
   ============================================================
** A REPL with no history at all — no way to see or re-run something
** you typed a minute ago — is a real usability gap for anything
** beyond one-line experiments. Real arrow-key history navigation
** needs either GNU readline/libedit (an external dependency this
** project doesn't otherwise have, and whose dev headers aren't even
** guaranteed present — see the comment on LUAPP_HISTORY_CAP below)
** or hand-rolled raw-terminal-mode input handling (POSIX-only,
** genuinely tricky to get right, and not meaningfully testable via
** piped stdin in an automated test). This is the pragmatic middle
** ground: every top-level command that actually got run is recorded,
** `history` lists them, and `!N` re-runs one by number — all of it
** ordinary buffered stdin/stdout, so it works identically whether
** the REPL is driven interactively or by a test piping in commands.
*/
#define LUAPP_HISTORY_CAP        200   /* max remembered entries       */
#define LUAPP_HISTORY_ENTRY_MAX 8192   /* max chars per entry          */

typedef struct {
    char entries[LUAPP_HISTORY_CAP][LUAPP_HISTORY_ENTRY_MAX];
    int  count;      /* number of entries recorded so far (caps at
                      ** LUAPP_HISTORY_CAP; further entries are
                      ** silently dropped with a one-time notice
                      ** rather than wrapping and confusingly
                      ** renumbering everything a user might have
                      ** just seen via `history`) */
    int  cap_warned; /* have we already told the user history is full? */
} ReplHistory;

static void history_record(ReplHistory *h, const char *code) {
    if (h->count >= LUAPP_HISTORY_CAP) {
        if (!h->cap_warned) {
            printf("(history full at %d entries; older entries stay, "
                   "new commands won't be recorded)\n", LUAPP_HISTORY_CAP);
            h->cap_warned = 1;
        }
        return;
    }
    lpp_copy(h->entries[h->count], LUAPP_HISTORY_ENTRY_MAX, code);
    h->entries[h->count][LUAPP_HISTORY_ENTRY_MAX - 1] = '\0';
    h->count++;
}

static void history_list(ReplHistory *h) {
    if (h->count == 0) { printf("(no history yet)\n"); return; }
    for (int i = 0; i < h->count; i++) {
        /* Multi-line entries: show only the first line inline, with
        ** an indicator, to keep the listing scannable. The full text
        ** is still what gets re-run by !N. */
        const char *nl = strchr(h->entries[i], '\n');
        if (nl) {
            printf("  %3d  %.*s ...\n", i + 1,
                   (int)(nl - h->entries[i]), h->entries[i]);
        } else {
            printf("  %3d  %s\n", i + 1, h->entries[i]);
        }
    }
}

/* Returns the entry text for 1-indexed `n`, or NULL if out of range. */
static const char *history_get(ReplHistory *h, int n) {
    if (n < 1 || n > h->count) return NULL;
    return h->entries[n - 1];
}

static void run_repl(LuappVM *vm) {
    print_banner(vm);
    vm->in_repl = 1;

    char  line[4096];
    char  accum[131072]; /* 128KB accumulation buffer */
    int   accum_len = 0;
    int   depth     = 0;

    ReplHistory hist;
    memset(&hist, 0, sizeof(hist));

    accum[0] = '\0';

    while (1) {
        printf("%s", depth > 0 ? LUAPP_PROMPT_CONT : LUAPP_PROMPT);
        fflush(stdout);

        if (!fgets(line, sizeof(line), stdin)) {
            printf("\n");
            break;
        }

        int line_len = (int)strlen(line);
        if (line_len > 0 && line[line_len - 1] == '\n')
            line[--line_len] = '\0';

        /* skip empty lines when not in block */
        if (line_len == 0 && depth == 0) continue;

        /* --- special REPL commands (only at top level) --- */
        if (depth == 0) {
            if (strcmp(line, "exit") == 0 || strcmp(line, "quit") == 0) break;
            if (strcmp(line, "help") == 0 || strcmp(line, "?") == 0) {
                print_repl_help(); continue;
            }
            if (strcmp(line, "jit on") == 0) {
                luapp_jit_on(vm->L);
                vm->jit = 1;
                printf("Backend: JIT enabled\n"); continue;
            }
            if (strcmp(line, "jit off") == 0) {
                luapp_jit_off(vm->L);
                vm->jit = 0;
                printf("Backend: JIT compiler off (LuaJIT interpreter)\n"); continue;
            }
            if (strcmp(line, "mem") == 0) {
                size_t m = luapp_memused(vm->L);
                printf("LuaJIT memory: %zu bytes (%.1f KB)\n",
                       m, (double)m / 1024.0);
                continue;
            }
            if (strcmp(line, "gc") == 0) {
                luapp_gc_full(vm->L);
                printf("GC collected. Memory: %zu bytes\n",
                       luapp_memused(vm->L));
                continue;
            }
            if (strncmp(line, "dump ", 5) == 0) {
                emit_source(vm, line + 5); continue;
            }
            if (strcmp(line, "history") == 0) {
                history_list(&hist); continue;
            }
            if (line[0] == '!' && line_len > 1) {
                /* !N -- re-run history entry N */
                char *endptr = NULL;
                long  n = strtol(line + 1, &endptr, 10);
                if (endptr == line + 1 || *endptr != '\0') {
                    printf("Invalid history reference: %s "
                           "(expected !N, e.g. !3)\n", line);
                    continue;
                }
                const char *entry = history_get(&hist, (int)n);
                if (!entry) {
                    printf("No history entry %ld (have %d)\n", n, hist.count);
                    continue;
                }
                printf("%s\n", entry); /* echo what's being re-run */
                vm_run(vm, entry);
                continue;
            }
            if (strncmp(line, ":type ", 6) == 0 ||
                strncmp(line, ":type(", 6) == 0) {
                /* :type <expr> -- print the runtime type of an
                ** expression, via the existing typeof() builtin. Not
                ** recorded in history itself (it's a REPL convenience
                ** wrapping the user's real expression, not code they'd
                ** want to !N-replay verbatim as typed). */
                char typebuf[4128];   /* "PRINT typeof(" + a full line + ")" */
                snprintf(typebuf, sizeof(typebuf), "PRINT typeof(%s)",
                          line + 6);
                vm_run(vm, typebuf);
                continue;
            }
        }

        /* accumulate */
        if (accum_len + line_len + 2 < (int)sizeof(accum)) {
            memcpy(accum + accum_len, line, (size_t)line_len);
            accum_len += line_len;
            accum[accum_len++] = '\n';
            accum[accum_len]   = '\0';
        }

        depth = repl_depth(accum);

        if (depth <= 0) {
            depth = 0;
            if (accum_len > 0) {
                history_record(&hist, accum);
                vm_run(vm, accum);
            }
            accum_len = 0;
            accum[0]  = '\0';
        }
    }

    vm->in_repl = 0;
    printf("Goodbye!\n");
}

/* ============================================================
   COMMAND LINE
   ============================================================

   lua++                        interactive session (same as `lua++ repl`)
   lua++ <file.lpp>             same as `lua++ run <file.lpp>`
   lua++ run  [--no-jit] [--time] <file.lpp>
   lua++ eval [--no-jit] [--time] <code>
   lua++ repl [--no-jit]
   lua++ emit [--comments] <file.lpp>
   lua++ version
   lua++ help [command]

   Exit codes: 0 ok, 1 a compile or runtime error (or an unreadable file),
   2 a usage error.

   The tree-walk interpreter is not here any more: it is part of lppdb
   (src/main_lppdb.c), together with the checker. The commands above replaced
   the old flag-style options (--dump, -e, --interp, --bench, --jit, --verbose);
   moved_hint() tells anyone who types an old one what to type instead. */

#define PROG "lua++"

static void print_help(FILE *out) {
    fprintf(out,
        "%s\n"
        "\n"
        "Usage: " PROG " <command> [options]\n"
        "       " PROG " <file.lpp>        same as: " PROG " run <file.lpp>\n"
        "       " PROG "                   same as: " PROG " repl\n"
        "\n"
        "Commands:\n"
        "  run <file>       run a program\n"
        "  eval <code>      run a snippet:  " PROG " eval 'PRINT 42'\n"
        "  repl             interactive session\n"
        "  emit <file>      print the generated Lua\n"
        "  version          print the version\n"
        "  help [command]   help for one command\n"
        "\n"
        "Options:\n"
        "  --no-jit     (run, eval, repl)  turn the LuaJIT compiler off\n"
        "  --time       (run, eval)        print the run time to stderr\n"
        "  --comments   (emit)             keep source comments in the Lua\n"
        "\n"
        "Exit codes: 0 ok, 1 compile or runtime error, 2 usage error.\n"
        "Checking and debugging live in lppdb: lppdb check, lppdb interp.\n",
        LUAPP_FULL_VERSION);
}

/* Help for one command. Returns 0 if it knows the command. */
static int print_cmd_help(FILE *out, const char *cmd) {
    if (strcmp(cmd, "run") == 0) {
        fprintf(out,
            "Usage: " PROG " run [--no-jit] [--time] <file.lpp>\n"
            "\n"
            "Runs a program. `" PROG " <file.lpp>` does the same.\n"
            "  --no-jit   turn the LuaJIT compiler off (LuaJIT's interpreter runs it)\n"
            "  --time     print the run time to stderr\n");
    } else if (strcmp(cmd, "eval") == 0) {
        fprintf(out,
            "Usage: " PROG " eval [--no-jit] [--time] <code>\n"
            "\n"
            "Runs a snippet given as one argument:  " PROG " eval 'PRINT 42'\n"
            "Code that starts with '-' goes after `--`:  " PROG " eval -- '-- hi'\n"
            "  --no-jit   turn the LuaJIT compiler off\n"
            "  --time     print the run time to stderr\n");
    } else if (strcmp(cmd, "repl") == 0) {
        fprintf(out,
            "Usage: " PROG " repl [--no-jit]\n"
            "\n"
            "Starts an interactive session (also what `" PROG "` alone does).\n"
            "Type `help` inside it for its own commands.\n");
    } else if (strcmp(cmd, "emit") == 0) {
        fprintf(out,
            "Usage: " PROG " emit [--comments] <file.lpp>\n"
            "\n"
            "Prints the Lua that the file compiles to. Nothing is run.\n"
            "Exits 1 on a compile error, like `run` does.\n"
            "  --comments   keep source comments in the generated Lua\n");
    } else if (strcmp(cmd, "version") == 0) {
        fprintf(out, "Usage: " PROG " version\n\nPrints the Lua++ and LuaJIT versions.\n");
    } else if (strcmp(cmd, "help") == 0) {
        fprintf(out, "Usage: " PROG " help [command]\n\nShows the command list, or one command's help.\n");
    } else {
        return 1;
    }
    return 0;
}

/* What to type instead of an option that was replaced or removed. */
static const char *moved_hint(const char *arg) {
    if (strcmp(arg, "--interp") == 0)
        return "the interpreter moved to lppdb; use: lppdb interp <file.lpp>";
    if (strcmp(arg, "--bench") == 0)
        return "it compared against the interpreter, which moved to lppdb; the benchmark suite is in benchmarks/";
    if (strcmp(arg, "--dump") == 0)
        return "use: " PROG " emit <file.lpp>";
    if (strcmp(arg, "-e") == 0)
        return "use: " PROG " eval <code>";
    if (strcmp(arg, "--jit") == 0)
        return "the LuaJIT backend is the only one now; there is nothing to select";
    if (strcmp(arg, "--verbose") == 0 || strcmp(arg, "-v") == 0)
        return "use --time (run, eval) or --comments (emit)";
    return NULL;
}

static int usage_error(const char *where, const char *msg, const char *arg) {
    fprintf(stderr, PROG "%s%s: ", where[0] ? " " : "", where);
    fprintf(stderr, msg, arg);
    fprintf(stderr, "\nTry: " PROG " help%s%s\n", where[0] ? " " : "", where);
    return 2;
}

static int bad_option(const char *where, const char *arg) {
    const char *hint = moved_hint(arg);
    fprintf(stderr, PROG "%s%s: ", where[0] ? " " : "", where);
    if (hint) fprintf(stderr, "'%s' no longer exists: %s", arg, hint);
    else      fprintf(stderr, "unknown option '%s'", arg);
    fprintf(stderr, "\nTry: " PROG " help%s%s\n", where[0] ? " " : "", where);
    return 2;
}

typedef struct {
    int         no_jit;
    int         time;
    int         comments;
    const char *arg;      /* the one positional argument, or NULL */
} CmdArgs;

/* Parse one command's arguments. `allow` lists the options it takes:
** 'j' --no-jit, 't' --time, 'c' --comments. `npos` is how many positional
** arguments it needs (0 or 1); `extra_hint` explains a surplus one.
** Returns -1 to go on, or the exit code to return right away (help was
** printed, or the arguments were wrong). */
static int parse_cmd_args(const char *cmd, const char *allow, int npos,
                          const char *extra_hint, const char *missing,
                          int argc, char **argv, CmdArgs *out) {
    int no_more = 0;
    memset(out, 0, sizeof *out);
    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];
        if (!no_more && strcmp(a, "--") == 0) { no_more = 1; continue; }
        if (!no_more && (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0)) {
            print_cmd_help(stdout, cmd);
            return 0;
        }
        if (!no_more && strcmp(a, "--no-jit") == 0 && strchr(allow, 'j')) { out->no_jit   = 1; continue; }
        if (!no_more && strcmp(a, "--time") == 0   && strchr(allow, 't')) { out->time     = 1; continue; }
        if (!no_more && strcmp(a, "--comments") == 0 && strchr(allow, 'c')) { out->comments = 1; continue; }
        if (!no_more && a[0] == '-' && a[1] != '\0') return bad_option(cmd, a);
        if (npos == 0 || out->arg) {
            fprintf(stderr, PROG " %s: unexpected argument '%s'%s%s\nTry: " PROG " help %s\n",
                    cmd, a, extra_hint[0] ? " " : "", extra_hint, cmd);
            return 2;
        }
        out->arg = a;
    }
    if (npos == 1 && !out->arg) return usage_error(cmd, "missing %s", missing);
    return -1;
}

/* Read `file`, check its bytes, and resolve its import()/require()
** dependencies, which run and emit both always did before touching the
** program. Returns the source (the caller frees it) or NULL after saying why.
** Parses src a second time here (vm_run/luapp_transpile parses it again) -- a
** real but harmless inefficiency; a parse error is skipped silently here and
** reported once by the real compile below, not twice. */
static char *load_program(LuappVM *vm, const char *file) {
    vm->source_name = file;
    char *src = read_file(file);
    if (!src) return NULL;

    Parser *dep_p   = parser_new(src);
    Node   *dep_ast = parser_parse(dep_p);
    if (!parser_has_error(dep_p)) {
        int dep_ok = 1;
        char *build_dir = luapp_resolve_dependencies(file, dep_ast, &dep_ok);
        if (!dep_ok) {
            node_free(dep_ast); parser_free(dep_p);
            free(src);
            return NULL;
        }
        if (build_dir) {
            char path_expr[2048];
            snprintf(path_expr, sizeof(path_expr),
                     "package.path = package.path .. ';%s/?.lua'",
                     build_dir);
            if (luaL_dostring(vm->L, path_expr) != 0) {
                fprintf(stderr,
                        "Warning: could not set package.path: %s\n",
                        lua_tostring(vm->L, -1));
                lua_pop(vm->L, 1);
            }
            free(build_dir);
        }
    }
    node_free(dep_ast);
    parser_free(dep_p);
    return src;
}

static int cmd_run(int argc, char **argv) {
    CmdArgs ca;
    int r = parse_cmd_args("run", "jt", 1, "(script arguments are not supported yet)",
                           "<file.lpp>", argc, argv, &ca);
    if (r >= 0) return r;

    LuappVM *vm = vm_new(!ca.no_jit);
    if (!vm) return 1;
    char *src = load_program(vm, ca.arg);
    if (!src) { vm_free(vm); return 1; }

    double t0 = now_ms();
    int rc = vm_run(vm, src);
    if (ca.time) fprintf(stderr, "[lua++] %.2f ms\n", now_ms() - t0);
    free(src);
    vm_free(vm);
    return rc;
}

static int cmd_eval(int argc, char **argv) {
    CmdArgs ca;
    int r = parse_cmd_args("eval", "jt", 1, "(quote the code as one argument)",
                           "<code>", argc, argv, &ca);
    if (r >= 0) return r;

    LuappVM *vm = vm_new(!ca.no_jit);
    if (!vm) return 1;
    vm->source_name = "<stdin>";

    double t0 = now_ms();
    int rc = vm_run(vm, ca.arg);
    if (ca.time) fprintf(stderr, "[lua++] %.2f ms\n", now_ms() - t0);
    vm_free(vm);
    return rc;
}

static int cmd_repl(int argc, char **argv) {
    CmdArgs ca;
    int r = parse_cmd_args("repl", "j", 0, "", "", argc, argv, &ca);
    if (r >= 0) return r;

    LuappVM *vm = vm_new(!ca.no_jit);
    if (!vm) return 1;
    vm->source_name = "<repl>";
    run_repl(vm);
    vm_free(vm);
    return 0;
}

static int cmd_emit(int argc, char **argv) {
    CmdArgs ca;
    int r = parse_cmd_args("emit", "c", 1, "", "<file.lpp>", argc, argv, &ca);
    if (r >= 0) return r;

    LuappVM *vm = vm_new(1);
    if (!vm) return 1;
    vm->emit_comments = ca.comments;
    char *src = load_program(vm, ca.arg);
    if (!src) { vm_free(vm); return 1; }

    int rc = emit_source(vm, src);
    free(src);
    vm_free(vm);
    return rc;
}

static int cmd_version(int argc, char **argv) {
    if (argc == 1 && (strcmp(argv[0], "-h") == 0 || strcmp(argv[0], "--help") == 0))
        return print_cmd_help(stdout, "version");
    if (argc > 0) return usage_error("version", "takes no arguments%s", "");
    printf("%s\n%s\n", LUAPP_FULL_VERSION, LUAJIT_VERSION);
    return 0;
}

static int cmd_help(int argc, char **argv) {
    if (argc == 0) { print_help(stdout); return 0; }
    if (argc > 1)  return usage_error("help", "one command at a time%s", "");
    if (strcmp(argv[0], "-h") == 0 || strcmp(argv[0], "--help") == 0)
        return print_cmd_help(stdout, "help");
    if (print_cmd_help(stdout, argv[0]) != 0)
        return usage_error("help", "unknown command '%s'", argv[0]);
    return 0;
}

int main(int argc, char *argv[]) {
    if (argc < 2) return cmd_repl(0, NULL);

    const char *cmd  = argv[1];
    int         n    = argc - 2;
    char      **rest = argv + 2;

    if (strcmp(cmd, "run")  == 0) return cmd_run(n, rest);
    if (strcmp(cmd, "eval") == 0) return cmd_eval(n, rest);
    if (strcmp(cmd, "repl") == 0) return cmd_repl(n, rest);
    if (strcmp(cmd, "emit") == 0) return cmd_emit(n, rest);
    if (strcmp(cmd, "help") == 0) return cmd_help(n, rest);
    if (strcmp(cmd, "version") == 0 || strcmp(cmd, "--version") == 0)
        return cmd_version(strcmp(cmd, "version") == 0 ? n : 0, rest);
    if (strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0) return cmd_help(0, NULL);

    /* a leading option: one that was replaced, or one nobody knows */
    if (cmd[0] == '-' && cmd[1] != '\0') return bad_option("", cmd);

    /* `lua++ <file>` is shorthand for `lua++ run <file>`. A word with no dot
    ** and no slash that is not a file either is a mistyped command, and
    ** "cannot open 'hepl'" would be a poor way to say so. */
    if (!strchr(cmd, '.') && !strchr(cmd, '/') && access(cmd, F_OK) != 0) {
        fprintf(stderr, PROG ": unknown command '%s' (and no file with that name)\n"
                        "Try: " PROG " help\n", cmd);
        return 2;
    }
    return cmd_run(argc - 1, argv + 1);
}
