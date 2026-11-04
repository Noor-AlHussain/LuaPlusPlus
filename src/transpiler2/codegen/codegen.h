/*
** src/transpiler2/codegen/codegen.h
** Lua++ Professional Transpiler v2 — Code Generator
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** The codegen layer sits between the emitters and the output:
**   - Assembles the final Lua string
**   - Optionally minifies (strips whitespace/comments)
**   - Injects line directives for debugging
**   - Validates output (balanced do/end, etc.)
*/

#ifndef LUAPP_CODEGEN_H
#define LUAPP_CODEGEN_H

#include "../core/transpiler_core.h"

/* ============================================================
   CODE GENERATION OPTIONS
   ============================================================ */

typedef struct CodegenOpts {
    bool minify;          /* strip whitespace and comments         */
    bool add_line_hints;  /* add --[[@line N]] hints for debuggers */
    bool validate;        /* run basic syntax validation           */
} CodegenOpts;

/* ============================================================
   OUTPUT RESULT
   ============================================================ */

typedef struct CodegenResult {
    char  *code;          /* final Lua source string (heap-alloc)  */
    int    line_count;    /* number of lines in output             */
    bool   valid;         /* passed validation?                    */
    char   error[256];    /* validation error message if !valid    */
} CodegenResult;

/* ============================================================
   API
   ============================================================ */

/* Finalize output from emit buffer into a CodegenResult.
** Takes ownership of buf_code (the emit buffer's output).  */
CodegenResult codegen_finalize(char *buf_code, CodegenOpts opts);

/* Free a CodegenResult */
void codegen_result_destroy(CodegenResult r);

/* Minify Lua source: strip comments and excess whitespace.
** Returns heap-allocated string.                           */
char *codegen_minify(const char *lua_source);

/* Count lines in a string */
int codegen_count_lines(const char *src);

/* Basic validation: check for balanced keywords */
bool codegen_validate(const char *lua_source, char *err_out,
                      size_t err_size);

#endif /* LUAPP_CODEGEN_H */
