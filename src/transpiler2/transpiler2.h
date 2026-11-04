/*
** src/transpiler2/transpiler2.h
** Lua++ Professional Transpiler v2 — Public API
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** This is the ONLY header external code needs to include.
** Everything else is internal to transpiler2/.
**
** Usage:
**
**   #include "transpiler2/transpiler2.h"
**
**   // Simple: get Lua code string
**   TranspileOpts opts = transpile_opts_default();
**   opts.source_name   = "game.lpp";
**   char *lua_code     = transpiler2_run(ast, opts);
**   // ... run lua_code with LuaJIT ...
**   free(lua_code);
**
**   // Advanced: get errors + source map
**   TranspileResult r  = transpiler2_compile(ast, opts);
**   if (error_list_has_errors(r.errors)) {
**       error_list_print(r.errors, opts.source_name);  // driver side: #include "transpiler2/errlist_stdio.h"
**   } else {
**       // use r.code
**   }
**   transpile_result_destroy(r);
*/

#ifndef LUAPP_TRANSPILER2_H
#define LUAPP_TRANSPILER2_H

/* Pull in everything via core header */
#include "core/transpiler_core.h"

/*
** The three functions below are the complete public API.
** All other headers are implementation details.
*/

/* 1. Get default options */
TranspileOpts   transpile_opts_default(void);

/* 2. Compile AST → Lua code string.
**    Returns heap-allocated string; caller must free.
**    Returns NULL on fatal error.                     */
char           *transpiler2_run(ASTNode *ast, TranspileOpts opts);

/* 3. Compile AST → result with errors + source map. */
TranspileResult transpiler2_compile(ASTNode *ast, TranspileOpts opts);
void            transpile_result_destroy(TranspileResult r);

#endif /* LUAPP_TRANSPILER2_H */
