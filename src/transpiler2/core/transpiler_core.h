/*
** src/transpiler2/core/transpiler_core.h
** Lua++ transpiler2 — Core Types & Context
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** The TranspilerCtx is the central object passed to every
** emitter. It owns: output buffer, scope stack, symbol table,
** source map, error list, and all options.
*/

#ifndef LUAPP_TRANSPILER_CORE_H
#define LUAPP_TRANSPILER_CORE_H

#include "ast_compat.h"                /* Node → ASTNode, field macros */
#include "emit.h"                      /* EmitBuffer           */
#include "scope.h"                     /* ScopeStack           */
#include "symbol_table.h"              /* SymbolTable          */
#include "../codegen/sourcemap.h"      /* SourceMap            */

#include <stdbool.h>
#include <stdint.h>

/* ============================================================
   VERSION
   ============================================================ */

#include "version.h"
#define LUAPP_TRANSPILER_VERSION  LUAPP_VERSION   /* the product version: one number */

/* ============================================================
   TARGET RUNTIME
   ============================================================ */

typedef enum {
    TARGET_LUAJIT  = 0,   /* LuaJIT 2.1 (Lua 5.1 compatible) — default */
    TARGET_LUA54   = 1,   /* Lua 5.4                                    */
    TARGET_LUA51   = 2    /* Lua 5.1 vanilla                            */
} TargetRuntime;

/* ============================================================
   TRANSPILE OPTIONS
   ============================================================ */

typedef struct TranspileOpts {
    TargetRuntime target;          /* which Lua runtime to target          */
    bool          emit_comments;   /* emit source-line comments in output  */
    bool          emit_sourcemap;  /* build source map for error reporting  */
    bool          optimize;        /* run optimizer passes before emit      */
    bool          minify;          /* strip whitespace / shorten names      */
    bool          strict;          /* treat warnings as errors              */
    bool          inline_runtime;  /* embed runtime helpers inline          */
    bool          module_mode;     /* wrap output in local module table     */
    bool          debug_info;      /* add line number annotations           */
    bool          repl_mode;       /* top-level `var` becomes a Lua global
                                    ** instead of a local, so it survives
                                    ** past this one compiled chunk — see
                                    ** emit_var_decl() in emit_stmt.c. Only
                                    ** meaningful for interactive REPL use;
                                    ** false for every other entry point
                                    ** (file execution, --dump, --bench),
                                    ** which must keep normal Lua scoping. */
    const char   *source_name;     /* filename shown in error messages      */
    int           indent_size;     /* spaces per indent level (default 4)  */
} TranspileOpts;

TranspileOpts transpile_opts_default(void);

/* ============================================================
   ERROR HANDLING
   ============================================================ */

typedef enum {
    TERR_NONE    = 0,
    TERR_WARNING = 1,
    TERR_ERROR   = 2,
    TERR_FATAL   = 3
} TErrorLevel;

typedef struct TError {
    TErrorLevel  level;
    int          line;
    int          col;
    char         msg[256];
    struct TError *next;
} TError;

typedef struct ErrorList {
    TError  *head;
    TError  *tail;
    int      error_count;
    int      warning_count;
} ErrorList;

ErrorList *error_list_create(void);
void       error_list_add(ErrorList *el, TErrorLevel level,
                          int line, int col, const char *fmt, ...);
/* Printing an ErrorList is the DRIVER's job: see errlist_stdio.h. This stage does no I/O. */
bool       error_list_has_errors(ErrorList *el);
void       error_list_destroy(ErrorList *el);

/* ============================================================
   TRANSPILER CONTEXT
   The single object threaded through every emitter function.
   ============================================================ */

typedef struct TranspilerCtx {
    /* --- output ----------------------------------------- */
    EmitBuffer    *buf;           /* output code buffer              */

    /* --- semantic state --------------------------------- */
    ScopeStack    *scopes;        /* current scope chain             */
    SymbolTable   *symbols;       /* all known symbols               */

    /* --- debug / diagnostics ---------------------------- */
    SourceMap     *srcmap;        /* lpp line → lua line mapping     */
    ErrorList     *errors;        /* accumulated errors/warnings     */

    /* --- config ----------------------------------------- */
    TranspileOpts  opts;          /* compile-time options            */

    /* --- runtime state (used by emitters) --------------- */
    int            tmp_counter;   /* auto-increment for __t1, __t2…  */
    int            class_depth;   /* nesting depth of class bodies   */
    int            func_depth;    /* nesting depth of functions      */
    bool           in_method;     /* are we inside a class method?   */
    bool           in_constructor;/* inside a constructor?           */
    bool           in_static;     /* inside a static method?        */
    const char    *current_class; /* name of innermost class        */
    const char    *current_func;  /* name of current function       */

    /* --- loop-label stack (for `continue`) -------------- */
    /* `continue` compiles to `goto __continue_N`, where N identifies
    ** the *innermost* enclosing loop — each loop emitter pushes a
    ** fresh id on entry and pops it on exit, and places the matching
    ** `::__continue_N::` label just before the loop's closing `end`.
    ** LUAPP_MAX_LOOP_DEPTH bounds nesting; real Lua++ code has never
    ** approached this, and exceeding it is treated as a hard error
    ** rather than silently truncating scope (see emit_stmt.c). */
#define LUAPP_MAX_LOOP_DEPTH 64
    int            loop_label_stack[LUAPP_MAX_LOOP_DEPTH];
    int            loop_label_depth;   /* current nesting depth           */
    int            loop_label_counter; /* next id to hand out (monotonic) */

    /* --- runtime injection flags -----------------------
    ** needs_coalesce and needs_safenav are set by scan_helper_use() and
    ** read by emit_runtime_header(). Nothing reads the others yet: the
    ** rest of the preamble is emitted whatever they say. */
    bool           needs_coalesce;/* emit _luapp_coalesce helper?   */
    bool           needs_safenav; /* emit _luapp_nav helper?        */
    bool           needs_events;  /* emit event system helpers?     */
    bool           needs_array;   /* emit Array class?              */
    bool           needs_instanceof; /* emit instanceof helper?     */
    bool           needs_typeof;  /* emit typeof helper?            */
    bool           needs_pipeline;/* emit pipeline helper?          */
} TranspilerCtx;

/* ============================================================
   PUBLIC API
   ============================================================ */

/* Create a transpiler context with the given options */
TranspilerCtx *transpiler_ctx_create(TranspileOpts opts);

/* Destroy a transpiler context and free all resources */
void           transpiler_ctx_destroy(TranspilerCtx *ctx);

/* Generate a unique temporary name: __t1, __t2, … */
void           ctx_tmp_name(TranspilerCtx *ctx, char *out, size_t cap);

/* Emit an error/warning attached to a source node */
void           ctx_error(TranspilerCtx *ctx, ASTNode *node,
                          const char *fmt, ...);
void           ctx_warn(TranspilerCtx *ctx, ASTNode *node,
                         const char *fmt, ...);

/* Main entry point: transpile AST → Lua source string.
** Caller must free the returned string.
** Returns NULL on fatal error.                              */
char          *transpiler2_run(ASTNode *ast, TranspileOpts opts);

/* Convenience: transpile and return both code + errors     */
typedef struct TranspileResult {
    char      *code;        /* generated Lua code (heap-allocated) */
    ErrorList *errors;      /* errors/warnings                     */
    SourceMap *srcmap;      /* source map                         */
} TranspileResult;

TranspileResult transpiler2_compile(ASTNode *ast, TranspileOpts opts);
void            transpile_result_destroy(TranspileResult r);

#endif /* LUAPP_TRANSPILER_CORE_H */
