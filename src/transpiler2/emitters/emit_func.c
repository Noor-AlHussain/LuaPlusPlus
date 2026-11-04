/*
** src/transpiler2/emitters/emit_func.c
** Lua++ Professional Transpiler v2 — Function Emitter
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
*/

#include "emit_stmt.h"
#include "emit_expr.h"
#include "../core/emit.h"
#include "../core/scope.h"
#include <string.h>
#include <stdlib.h>

/* ============================================================
   FUNCTION DEFINITION
   func foo(a, b)  →  local function foo(a, b)
   or at module level:  function foo(a, b)
   ============================================================ */

void emit_func_def(TranspilerCtx *ctx, ASTNode *node) {
    if (!node) return;

    const char *fname = node->sval[0] ? node->sval : "_func";
    bool is_local = (ctx->func_depth > 0 || scope_in_func(ctx->scopes));

    /* Build param string */
    char params[512] = "";
    if (node->params) {
        ASTNode *p = node->params;
        bool first  = true;
        while (p) {
            if (!first) strncat(params, ", ",
                                sizeof(params) - strlen(params) - 1);
            if (p->type == NODE_VARARG)
                strncat(params, "...",
                        sizeof(params) - strlen(params) - 1);
            else
                strncat(params, p->sval[0] ? p->sval : "_",
                        sizeof(params) - strlen(params) - 1);
            first = false;
            p = p->next;
        }
    }

    /* Declare function name in current scope */
    scope_declare(ctx->scopes, fname,
                  is_local ? VAR_LOCAL : VAR_GLOBAL);
    sym_define(ctx->symbols, fname, SYM_FUNCTION);

    emit_indent(ctx->buf);
    if (is_local)
        emit_fmt(ctx->buf, "local function %s(%s)", fname, params);
    else
        emit_fmt(ctx->buf, "function %s(%s)", fname, params);
    emit_newline(ctx->buf);
    emit_indent_push(ctx->buf);

    scope_push_func(ctx->scopes, fname);
    ctx->func_depth++;
    ctx->current_func = fname;

    /* Declare params in scope */
    if (node->params) {
        ASTNode *p = node->params;
        while (p) {
            if (p->type != NODE_VARARG)
                scope_declare(ctx->scopes,
                              p->sval[0] ? p->sval : "_",
                              VAR_PARAM);
            p = p->next;
        }
    }

    /* Body */
    ASTNode *stmt = node->body;
    while (stmt) {
        emit_stmt(ctx, stmt);
        stmt = stmt->next;
    }

    ctx->func_depth--;
    ctx->current_func = NULL;
    scope_pop(ctx->scopes);

    emit_indent_pop(ctx->buf);
    emit_line(ctx->buf, "end");
    emit_blank(ctx->buf);
}

/* ============================================================
   emit_func_body (used by class emitter internally)
   ============================================================ */

void emit_func_body(TranspilerCtx *ctx, ASTNode *node,
                     bool is_method, bool is_static) {
    (void)is_method;
    (void)is_static;
    ASTNode *stmt = node->body;
    while (stmt) {
        emit_stmt(ctx, stmt);
        stmt = stmt->next;
    }
}

/* ============================================================
   IMPORT / REQUIRE
   import "module"  →  local module = require("module")
   ============================================================ */

/* The local that `import "<modname>"` binds: the LAST component of the
** module path (split on '.', '/' and '\\'), turned into a valid Lua
** identifier -- so import "sub/mod" and import "sub.mod" both bind `mod`.
**
** Any character that can't appear in an identifier becomes '_'
** (import "my-lib" -> my_lib), and a leading digit gets a '_' prefix.
** Bytes >= 0x80 are kept as they are: LuaJIT accepts UTF-8 in
** identifiers, so a non-ASCII module name stays readable.
**
** Before Part 23 the derivation below was computed and then thrown
** away: an unconditional `if (node->sval[0]) localname = node->sval;`
** (commented "explicit alias" -- but the parser has no alias syntax,
** sval IS the module string) overwrote it, so any name containing a
** '/' or '.' produced `local sub/mod = require(...)`, which is not
** Lua. */
static void import_local_name(const char *modname, char *out, size_t out_sz) {
    const char *last = modname;
    for (const char *p = modname; *p; p++) {
        if (*p == '.' || *p == '/' || *p == '\\')
            last = p + 1;
    }

    size_t n = 0;
    for (const char *p = last; *p && n + 2 < out_sz; p++) {
        unsigned char c = (unsigned char)*p;
        int ident = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_' || c >= 0x80;
        out[n++] = ident ? (char)c : '_';
    }
    out[n] = '\0';

    if (n == 0) {                                /* import "" or "a/"      */
        out[0] = '_';
        out[1] = '\0';
    } else if (out[0] >= '0' && out[0] <= '9') { /* identifiers can't start */
        memmove(out + 1, out, n + 1);            /* with a digit           */
        out[0] = '_';
    }
}

void emit_import(TranspilerCtx *ctx, ASTNode *node) {
    const char *modname = node->sval[0] ? node->sval : "";

    char localname[256];
    import_local_name(modname, localname, sizeof(localname));

    scope_declare(ctx->scopes, localname, VAR_LOCAL);
    sym_define(ctx->symbols, localname, SYM_IMPORT);

    emit_line(ctx->buf,
              "local %s = require(%s)",
              scope_mangle(localname),
              lua_escape_string(modname));
}
