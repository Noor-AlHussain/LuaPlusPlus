/*
** src/transpiler2/emitters/emit_module.c
** Lua++ transpiler2 — Module / File Emitter
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** Emits the complete Lua file:
**   1. File header comment
**   2. Runtime helpers (inline or require)
**   3. All top-level statements
*/

#include "emit_stmt.h"
#include "emit_expr.h"
#include "emit_class.h"
#include "../core/emit.h"
#include "../core/scope.h"
#include <string.h>
#include <stdlib.h>
#include <time.h>

/* ============================================================
   RUNTIME HELPERS (emitted once at top of file)
   ============================================================ */

/* Emit the _luapp_array helper (wraps table as array) */
static void emit_array_helper(EmitBuffer *buf) {
    emit_line(buf, "local function _luapp_array(t)");
    emit_line(buf, "    return setmetatable(t or {}, {");
    emit_line(buf, "        __index = {");
    emit_line(buf, "            push = function(self, v)");
    emit_line(buf, "                self[#self + 1] = v");
    emit_line(buf, "            end,");
    emit_line(buf, "            pop = function(self)");
    emit_line(buf, "                if #self == 0 then return nil end");
    emit_line(buf, "                local v = self[#self]");
    emit_line(buf, "                self[#self] = nil");
    emit_line(buf, "                return v");
    emit_line(buf, "            end,");
    emit_line(buf, "            len = function(self) return #self end,");
    emit_line(buf, "            contains = function(self, v)");
    emit_line(buf, "                for _, x in ipairs(self) do");
    emit_line(buf, "                    if x == v then return true end");
    emit_line(buf, "                end");
    emit_line(buf, "                return false");
    emit_line(buf, "            end,");
    emit_line(buf, "            get = function(self, i) return self[i] end,");
    emit_line(buf, "            set = function(self, i, v) self[i] = v end,");
    emit_line(buf, "            clear = function(self)");
    emit_line(buf, "                for i = #self, 1, -1 do self[i] = nil end");
    emit_line(buf, "            end,");
    emit_line(buf, "            sum = function(self)");
    emit_line(buf, "                local s = 0");
    emit_line(buf, "                for _, v in ipairs(self) do s = s + v end");
    emit_line(buf, "                return s");
    emit_line(buf, "            end,");
    emit_line(buf, "            forEach = function(self, fn)");
    emit_line(buf, "                for i, v in ipairs(self) do fn(v, i) end");
    emit_line(buf, "            end,");
    emit_line(buf, "            map = function(self, fn)");
    emit_line(buf, "                local r = {}");
    emit_line(buf, "                for i, v in ipairs(self) do r[i] = fn(v, i) end");
    emit_line(buf, "                return _luapp_array(r)");
    emit_line(buf, "            end,");
    emit_line(buf, "            filter = function(self, fn)");
    emit_line(buf, "                local r = {}");
    emit_line(buf, "                for _, v in ipairs(self) do");
    emit_line(buf, "                    if fn(v) then r[#r+1] = v end");
    emit_line(buf, "                end");
    emit_line(buf, "                return _luapp_array(r)");
    emit_line(buf, "            end,");
    emit_line(buf, "            indexOf = function(self, v)");
    emit_line(buf, "                for i, x in ipairs(self) do");
    emit_line(buf, "                    if x == v then return i end");
    emit_line(buf, "                end");
    emit_line(buf, "                return -1");
    emit_line(buf, "            end,");
    emit_line(buf, "            remove = function(self, i)");
    emit_line(buf, "                table.remove(self, i)");
    emit_line(buf, "            end,");
    emit_line(buf, "            first = function(self) return self[1] end,");
    emit_line(buf, "            last = function(self) return self[#self] end,");
    emit_line(buf, "            sort = function(self, cmp) table.sort(self, cmp) return self end,");
    emit_line(buf, "            size = 0,");
    emit_line(buf, "        },");
    emit_line(buf, "        __len = function(self) return #self end,");
    emit_line(buf, "    })");
    emit_line(buf, "end");
    emit_blank(buf);
}

/* Emit global builtins that mirror the interpreter's builtins */
static void emit_builtins(EmitBuffer *buf) {
    /* Array() and ArrayList() globals */
    emit_line(buf, "local function Array(...)");
    emit_line(buf, "    return _luapp_array({...})");
    emit_line(buf, "end");
    emit_blank(buf);
    emit_line(buf, "ArrayList = nil");
    emit_line(buf, "do");
    emit_line(buf, "    ArrayList = {}");
    emit_line(buf, "    ArrayList.__index = {");
    emit_line(buf, "        push     = function(self, v) self._data[#self._data+1] = v; self.size = #self._data end,");
    emit_line(buf, "        pop      = function(self) local v = self._data[#self._data]; self._data[#self._data] = nil; self.size = #self._data; return v end,");
    emit_line(buf, "        get      = function(self, i) return self._data[i] end,");
    emit_line(buf, "        set      = function(self, i, v) self._data[i] = v end,");
    emit_line(buf, "        clear    = function(self) self._data = {}; self.size = 0 end,");
    emit_line(buf, "        contains = function(self, v) for _, x in ipairs(self._data) do if x == v then return true end end return false end,");
    emit_line(buf, "        sum      = function(self) local s = 0; for _, v in ipairs(self._data) do s = s + v end; return s end,");
    emit_line(buf, "        forEach  = function(self, fn) for i, v in ipairs(self._data) do fn(v, i) end end,");
    emit_line(buf, "        map      = function(self, fn) local r = ArrayList.new(); for i, v in ipairs(self._data) do r:push(fn(v, i)) end; return r end,");
    emit_line(buf, "        filter   = function(self, fn) local r = ArrayList.new(); for _, v in ipairs(self._data) do if fn(v) then r:push(v) end end; return r end,");
    emit_line(buf, "        indexOf  = function(self, v) for i, x in ipairs(self._data) do if x == v then return i end end return -1 end,");
    emit_line(buf, "        remove   = function(self, i) table.remove(self._data, i); self.size = #self._data end,");
    emit_line(buf, "        first    = function(self) return self._data[1] end,");
    emit_line(buf, "        last     = function(self) return self._data[#self._data] end,");
    emit_line(buf, "        sort     = function(self, cmp) table.sort(self._data, cmp) return self end,");
    emit_line(buf, "        toArray  = function(self) return self._data end,");
    emit_line(buf, "    }");
    emit_line(buf, "    ArrayList.__index.size = 0");
    emit_line(buf, "    function ArrayList.new()");
    emit_line(buf, "        local obj = setmetatable({_data = {}, size = 0}, ArrayList)");
    emit_line(buf, "        return obj");
    emit_line(buf, "    end");
    emit_line(buf, "    setmetatable(ArrayList, {__call = function(_, ...) return ArrayList.new(...) end})");
    emit_line(buf, "end");
    emit_blank(buf);

    /* push / pop / len globals */
    emit_line(buf, "local function push(t, v) t[#t + 1] = v end");
    emit_line(buf, "local function pop(t)");
    emit_line(buf, "    if #t == 0 then return nil end");
    emit_line(buf, "    local v = t[#t]; t[#t] = nil; return v");
    emit_line(buf, "end");
    emit_line(buf, "local function len(t) return #t end");
    emit_blank(buf);

    /* Math builtins */
    emit_line(buf, "local floor   = math.floor");
    emit_line(buf, "local ceil    = math.ceil");
    emit_line(buf, "local abs     = math.abs");
    emit_line(buf, "local sqrt    = math.sqrt");
    emit_line(buf, "local sin     = math.sin");
    emit_line(buf, "local cos     = math.cos");
    emit_line(buf, "local max     = math.max");
    emit_line(buf, "local min     = math.min");
    emit_line(buf, "local random  = math.random");
    emit_line(buf, "local pow     = math.pow or function(b,e) return b^e end");
    emit_line(buf, "local atan    = math.atan or math.atan2");
    emit_line(buf, "local log     = math.log");
    emit_line(buf, "local exp     = math.exp");
    emit_line(buf, "local tan     = math.tan");
    emit_blank(buf);

    /* String builtins */
    emit_line(buf, "local function strlen(s) return #s end");
    emit_line(buf, "local function strsub(s,i,j) return string.sub(s,i,j) end");
    emit_line(buf, "local function strupper(s) return string.upper(s) end");
    emit_line(buf, "local function strlower(s) return string.lower(s) end");
    emit_line(buf, "local function strfind(s,p) return string.find(s,p) end");
    emit_line(buf, "local function strformat(f,...) return string.format(f,...) end");
    emit_blank(buf);

    /* Type system */
    emit_line(buf, "local function typeof(v)");
    emit_line(buf, "    if type(v) == \"table\" and v.__type then");
    emit_line(buf, "        return v.__type");
    emit_line(buf, "    end");
    emit_line(buf, "    return type(v)");
    emit_line(buf, "end");
    emit_blank(buf);

    /* instanceof */
    emit_line(buf, "local function instanceof(obj, cls)");
    emit_line(buf, "    if type(obj) ~= \"table\" then return false end");
    emit_line(buf, "    local mt = getmetatable(obj)");
    emit_line(buf, "    while mt do");
    emit_line(buf, "        if mt == cls then return true end");
    emit_line(buf, "        local parent_mt = getmetatable(mt)");
    emit_line(buf, "        mt = parent_mt and parent_mt.__index");
    emit_line(buf, "    end");
    emit_line(buf, "    return false");
    emit_line(buf, "end");
    emit_blank(buf);
}

/* Emit the event system */
static void emit_event_system(EmitBuffer *buf) {
    emit_line(buf, "local _luapp_events = (function()");
    emit_line(buf, "    local handlers = {}");
    emit_line(buf, "    local function on(name, fn)");
    emit_line(buf, "        handlers[name] = handlers[name] or {}");
    emit_line(buf, "        table.insert(handlers[name], {fn=fn, once=false})");
    emit_line(buf, "    end");
    emit_line(buf, "    local function once(name, fn)");
    emit_line(buf, "        handlers[name] = handlers[name] or {}");
    emit_line(buf, "        table.insert(handlers[name], {fn=fn, once=true})");
    emit_line(buf, "    end");
    emit_line(buf, "    local function emit(name, data)");
    emit_line(buf, "        local hs = handlers[name]");
    emit_line(buf, "        if not hs then return end");
    emit_line(buf, "        local alive = {}");
    emit_line(buf, "        for _, h in ipairs(hs) do");
    emit_line(buf, "            h.fn(data)");
    emit_line(buf, "            if not h.once then");
    emit_line(buf, "                alive[#alive+1] = h");
    emit_line(buf, "            end");
    emit_line(buf, "        end");
    emit_line(buf, "        handlers[name] = alive");
    emit_line(buf, "    end");
    emit_line(buf, "    local function off(name, fn)");
    emit_line(buf, "        local hs = handlers[name]");
    emit_line(buf, "        if not hs then return end");
    emit_line(buf, "        for i = #hs, 1, -1 do");
    emit_line(buf, "            if hs[i].fn == fn then");
    emit_line(buf, "                table.remove(hs, i)");
    emit_line(buf, "            end");
    emit_line(buf, "        end");
    emit_line(buf, "    end");
    emit_line(buf, "    return {on=on, once=once, emit=emit, off=off}");
    emit_line(buf, "end)()");
    emit_blank(buf);
}

/* ============================================================
   FILE HEADER
   ============================================================ */

static void emit_file_header(TranspilerCtx *ctx) {
    if (!ctx->opts.emit_comments) return;

    emit_line(ctx->buf,
              "-- Generated by Lua++ Transpiler v%s",
              LUAPP_TRANSPILER_VERSION);
    if (ctx->opts.source_name && ctx->opts.source_name[0])
        emit_line(ctx->buf,
                  "-- Source: %s", ctx->opts.source_name);

    const char *target_str = "LuaJIT 2.1";
    if (ctx->opts.target == TARGET_LUA54) target_str = "Lua 5.4";
    if (ctx->opts.target == TARGET_LUA51) target_str = "Lua 5.1";
    emit_line(ctx->buf, "-- Target: %s", target_str);
    emit_line(ctx->buf,
              "-- DO NOT EDIT — edit the .lpp source instead");
    emit_blank(ctx->buf);
}

/* ============================================================
   RUNTIME HEADER (called before any user code)
   ============================================================ */

void emit_runtime_header(TranspilerCtx *ctx) {
    emit_file_header(ctx);

    if (!ctx->opts.inline_runtime) return;

    /* Always emit array helper (nearly all code uses it) */
    emit_array_helper(ctx->buf);
    emit_builtins(ctx->buf);

    /* Event system emitted conditionally (filled in after scan) */
    /* We always emit it — minor overhead but keeps code simple */
    emit_event_system(ctx->buf);

    /* The helpers behind `??` and `?.`, one line each so they cost one
    ** line of generated Lua apiece, and only when the program uses the
    ** operator (needs_* is set by scan_helper_use() in transpiler_core.c,
    ** which looks at every node). _luapp_coalesce has the meaning of the
    ** global of the same name in the VM prelude in main_luajit.c. */
    if (ctx->needs_coalesce)
        emit_line(ctx->buf, "local function _luapp_coalesce(a, b) if a ~= nil then return a end return b end");
    if (ctx->needs_safenav)
        emit_line(ctx->buf, "local _luapp_nav; do local e = {}; function _luapp_nav(a) if a == nil then return e end return a end end");
    if (ctx->needs_coalesce || ctx->needs_safenav)
        emit_blank(ctx->buf);
}

/* ============================================================
   EMIT RUNTIME HELPERS NEEDED
   Called after scan pass to emit only what's required.
   (Currently a no-op: emit_runtime_header() writes the whole preamble,
   except the `??` and `?.` helpers, which it writes only when the
   program uses them -- see needs_coalesce and needs_safenav.)
   ============================================================ */

void emit_runtime_needed(TranspilerCtx *ctx) {
    (void)ctx;
    /* Future: the same for the other ctx->needs_* flags */
}

/* ============================================================
   MODULE ISOLATION

   Every top-level declaration in a module is isolated from every
   other module and from the process's real global table: two modules
   may freely reuse the same private `func`/`Enum` name (see
   docs/language-spec.md, "Module isolation"; the options considered,
   their measurements, and why this design won are in CHANGELOG.md).

   Two mechanisms, layered:
     1. emit_setfenv_builtins() — EVERY module runs under its own
        environment table (falling through to the real _G via
        __index), with the common built-ins pre-copied in so they
        don't cost an extra lookup. This alone isolates everything:
        stray globals, a `func` declared inside a nested block, and
        the two `func`/`Enum` collisions below.
     2. Hoisting — ON TOP of (1), a module's top-level `func`/`Enum`
        names ALSO become true Lua locals whenever that's safe (see
        module_isolation_is_safe_to_hoist() below). A Lua local
        always resolves before the environment is consulted, so this
        never fights with (1) — it just makes ordinary
        module-internal calls as fast as a local-variable read
        instead of a table lookup, with zero effect on isolation
        either way (verified, not assumed — see CHANGELOG.md).
   `Class` is already `local` (emit_class_def emits `local Name =
   {}`) and is deliberately NOT part of the hoisted set: hoisting it
   too would make that `local Name = {}` a second, shadowing local.
   ============================================================ */

/* Every top-level `func` / `Enum` name in the module, first-seen
** order, deduplicated. `cap` is the real length of `names`. */
static void collect_hoist_names(ASTNode *root, const char **names, int *out_n, int cap) {
    int n = 0;
    for (ASTNode *s = root->body; s && n < cap; s = s->next) {
        if (!s->sval[0]) continue;
        if (s->type != NODE_FUNC_DEF && s->type != NODE_ENUM) continue;
        bool dup = false;
        for (int i = 0; i < n; i++)
            if (strcmp(names[i], s->sval) == 0) { dup = true; break; }
        if (!dup) names[n++] = s->sval;
    }
    *out_n = n;
}

/* Emit `local a, b, c` (wrapped at PER_LINE per line) for an
** already-collected name list. */
static void emit_hoisted_locals_from(TranspilerCtx *ctx, const char **names, int n) {
    enum { PER_LINE = 8 };
    for (int i = 0; i < n; i += PER_LINE) {
        emit_indent(ctx->buf);
        emit_raw(ctx->buf, "local ");
        for (int j = i; j < n && j < i + PER_LINE; j++) {
            if (j > i) emit_raw(ctx->buf, ", ");
            emit_raw(ctx->buf, names[j]);
        }
        emit_newline(ctx->buf);
    }
    if (n) emit_blank(ctx->buf);
}

/* Every module's own isolated environment, falling through to the
** real _G for anything the module doesn't define itself. The 24
** built-ins below are the ones a measurement (every read
** that missed the environment, across all 53 stdlib files) actually
** observed crossing the __index boundary; pre-copying them avoids
** that extra lookup on every read. Anything not on this list still
** works correctly through the __index fallback — this is a speed
** optimization for common names, not a completeness limit. */
static void emit_setfenv_builtins(TranspilerCtx *ctx) {
    emit_line(ctx->buf, "setfenv(1, setmetatable({math = math, string = string, "
        "table = table, os = os, type = type, tostring = tostring, tonumber = tonumber, "
        "pairs = pairs, ipairs = ipairs, next = next, select = select, unpack = unpack, "
        "setmetatable = setmetatable, getmetatable = getmetatable, rawget = rawget, "
        "rawset = rawset, rawequal = rawequal, pcall = pcall, xpcall = xpcall, "
        "error = error, assert = assert, print = print, require = require, jit = jit}, "
        "{__index = _G}))");
    emit_blank(ctx->buf);
}

/* Function-defining node kinds: each compiles to its own Lua closure,
** so each has its own upvalue budget (LuaJIT: 60 per function). */
static bool is_func_defining(NodeType t) {
    return t == NODE_FUNC_DEF || t == NODE_METHOD_DEF || t == NODE_STATIC_DEF ||
           t == NODE_CONSTRUCTOR || t == NODE_ASYNC_FUNC || t == NODE_INLINE_FUNC;
}

/* Mark, in seen[0..n), every name in names[0..n) referenced by a
** NODE_NAME anywhere in the subtree rooted at `node` — INCLUDING
** inside any nested function bodies. That is intentional, not
** sloppy: if a name is used only by a closure nested inside this
** function, Lua must still thread it down as an upvalue of every
** enclosing function on the way, so it genuinely costs THIS function
** an upvalue slot too — counting through nested boundaries gives the
** exact requirement, not an overcount. Every field walked below is a
** generic child-pointer slot reused across node kinds
** (ast_compat.h), so one generic walk, NULL-checked per field, is
** correct for the whole grammar regardless of `node`'s actual kind. */
static void count_refs(ASTNode *node, const char **names, int n, bool *seen) {
    if (!node) return;
    if (node->type == NODE_NAME && node->sval[0]) {
        for (int i = 0; i < n; i++)
            if (!seen[i] && strcmp(node->sval, names[i]) == 0) { seen[i] = true; break; }
    }
    count_refs(node->left, names, n, seen);
    count_refs(node->right, names, n, seen);
    count_refs(node->cond, names, n, seen);
    count_refs(node->body, names, n, seen);
    count_refs(node->elsebody, names, n, seen);
    count_refs(node->args, names, n, seen);
    count_refs(node->params, names, n, seen);
    count_refs(node->cases, names, n, seen);
    count_refs(node->init, names, n, seen);
    count_refs(node->step, names, n, seen);
    for (FStringSegment *seg = node->fsegs; seg; seg = seg->next)
        count_refs(seg->expr, names, n, seen);
    count_refs(node->next, names, n, seen);
}

static int count_distinct_refs(ASTNode *body, const char **names, int n) {
    if (n <= 0) return 0;
    bool *seen = (bool *)calloc((size_t)n, sizeof(bool));
    if (!seen) return n; /* allocation failed: assume the worst, don't crash */
    count_refs(body, names, n, seen);
    int total = 0;
    for (int i = 0; i < n; i++) if (seen[i]) total++;
    free(seen);
    return total;
}

/* Walk the WHOLE module once; every function-defining node found, at
** any nesting depth (top-level funcs, class methods/statics/
** constructors, async funcs, inline closures), is measured on its
** own. *max_out becomes the worst case over all of them: the most
** upvalue slots hoisting would cost any single function in this
** module. */
static void scan_max_refs(ASTNode *node, const char **names, int n, int *max_out) {
    if (!node) return;
    if (is_func_defining(node->type)) {
        int c = count_distinct_refs(node->body, names, n);
        if (c > *max_out) *max_out = c;
    }
    scan_max_refs(node->left, names, n, max_out);
    scan_max_refs(node->right, names, n, max_out);
    scan_max_refs(node->cond, names, n, max_out);
    scan_max_refs(node->body, names, n, max_out);
    scan_max_refs(node->elsebody, names, n, max_out);
    scan_max_refs(node->args, names, n, max_out);
    scan_max_refs(node->params, names, n, max_out);
    scan_max_refs(node->cases, names, n, max_out);
    scan_max_refs(node->init, names, n, max_out);
    scan_max_refs(node->step, names, n, max_out);
    for (FStringSegment *seg = node->fsegs; seg; seg = seg->next)
        scan_max_refs(seg->expr, names, n, max_out);
    scan_max_refs(node->next, names, n, max_out);
}

/* Is it safe to hoist ALL of `names` as chunk-level locals? LuaJIT
** caps a function at 200 locals / 60 upvalues; the prelude above
** already spends 29 locals, and 31 when a program uses both `??` and
** `?.`. The two limits below (150 names, 50 upvalues) sit with real
** margin under the true cliffs (171 names, or 169 when both helpers are
** emitted; 60 upvalues — see CHANGELOG.md for how those were measured)
** so ordinary growth in the prelude or a module never silently erodes
** the margin. NOTE: max_refs is exact for the upvalues hoisting
** ITSELF introduces (see count_refs() above); it does not model
** interaction with upvalues from closures already in a function for
** unrelated reasons. Every real module in this codebase is far below
** both limits today (largest: 13 names, 1 max ref); past the margin,
** isolation is unaffected — only this speed optimization is
** skipped for that one module. */
static bool module_isolation_is_safe_to_hoist(int name_count, int max_refs) {
    enum { NAME_LIMIT = 150, UPVAL_LIMIT = 50 };
    return name_count <= NAME_LIMIT && max_refs <= UPVAL_LIMIT;
}

/* ============================================================
   MAIN MODULE EMITTER
   ============================================================ */

void emit_module(TranspilerCtx *ctx, ASTNode *root) {
    if (!root) return;

    /* __MAIN__: true iff this chunk was called with zero varargs.
    ** The CLI runs the entry file via lua_pcall(L, 0, ...) — zero
    ** args — while Lua/LuaJIT's default require() loader always
    ** calls a loaded chunk with at least the module name as the
    ** first vararg. So this is true exactly for the entry file,
    ** independent of whether *this particular* file is compiled in
    ** module_mode — a stdlib file might be the entry file directly
    ** (`lua++ string.lpp`) or a dependency of one; either way its own
    ** `if __MAIN__ then ... end` self-test guard should do the right
    ** thing. Emitted unconditionally, not just under module_mode. */
    emit_line(ctx->buf, "local __MAIN__ = (select('#', ...) == 0)");
    emit_blank(ctx->buf);

    enum { MAX_MODULE_EXPORTS = 512 };
    const char *export_keys[MAX_MODULE_EXPORTS]; /* original source name  */
    const char *export_refs[MAX_MODULE_EXPORTS]; /* actual Lua identifier */
    int export_count = 0;

    /* root is the single top-level NODE_BLOCK wrapper p_block()
    ** returns; the real top-level statements are root->body (chained
    ** via ->next), not root itself. Scan them read-only here, before
    ** emit_block() below does the actual emission. */
    if (ctx->opts.module_mode) {
        for (ASTNode *n = root->body;
             n && export_count < MAX_MODULE_EXPORTS; n = n->next) {
            if (!n->sval[0]) continue;
            switch (n->type) {
                case NODE_FUNC_DEF:
                case NODE_CLASS:
                case NODE_ENUM:
                    /* emit_func_def()/emit_class_def()/emit_enum_def()
                    ** all declare these under the raw, unmangled name. */
                    export_keys[export_count] = n->sval;
                    export_refs[export_count] = n->sval;
                    export_count++;
                    break;
                case NODE_VAR_DECL:
                case NODE_CONST_DECL:
                    /* emit_var_decl() declares these under
                    ** scope_mangle(name), not the raw name. */
                    export_keys[export_count] = n->sval;
                    export_refs[export_count] = scope_mangle(n->sval);
                    export_count++;
                    break;
                default:
                    break;
            }
        }
    }

    if (ctx->opts.module_mode) {
        emit_setfenv_builtins(ctx);
        enum { MAX_HOIST = 4096 };
        static const char *hoist_names[MAX_HOIST];
        int hoist_n = 0;
        collect_hoist_names(root, hoist_names, &hoist_n, MAX_HOIST);
        int max_refs = 0;
        scan_max_refs(root, hoist_names, hoist_n, &max_refs);
        bool safe_to_hoist = module_isolation_is_safe_to_hoist(hoist_n, max_refs);
        if (ctx->opts.emit_comments) {
            emit_line(ctx->buf,
                "-- module isolation: setfenv+builtins always, plus %s (names=%d, max refs/fn=%d)",
                safe_to_hoist ? "hoisted locals" : "NO hoisting -- over safety margin",
                hoist_n, max_refs);
        }
        if (safe_to_hoist) emit_hoisted_locals_from(ctx, hoist_names, hoist_n);
    }

    emit_block(ctx, root);

    if (ctx->opts.module_mode) {
        emit_blank(ctx->buf);
        if (export_count == 0) {
            emit_line(ctx->buf, "return {}");
        } else {
            emit_indent(ctx->buf);
            emit_raw(ctx->buf, "return {");
            for (int i = 0; i < export_count; i++) {
                if (i > 0) emit_raw(ctx->buf, ", ");
                emit_fmt(ctx->buf, "[%s] = %s",
                         lua_escape_string(export_keys[i]),
                         export_refs[i]);
            }
            emit_raw(ctx->buf, "}");
            emit_newline(ctx->buf);
        }
    }
}
