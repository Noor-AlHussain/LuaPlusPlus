/*
** src/transpiler2/emitters/emit_expr.h
** Lua++ transpiler2 — Expression Emitter
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
*/

#ifndef LUAPP_EMIT_EXPR_H
#define LUAPP_EMIT_EXPR_H

#include "../core/transpiler_core.h"

/* ============================================================
   MAIN DISPATCH
   ============================================================ */

/* Emit any expression node (dispatches to specifics below) */
void emit_expr(TranspilerCtx *ctx, ASTNode *node);

/* ============================================================
   LITERALS
   ============================================================ */

void emit_number(TranspilerCtx *ctx, ASTNode *node);
void emit_string(TranspilerCtx *ctx, ASTNode *node);
void emit_bool(TranspilerCtx *ctx, ASTNode *node);
void emit_require_expr(TranspilerCtx *ctx, ASTNode *node);
void emit_await_expr(TranspilerCtx *ctx, ASTNode *node);
void emit_nil(TranspilerCtx *ctx, ASTNode *node);
void emit_vararg(TranspilerCtx *ctx, ASTNode *node);

/* ============================================================
   VARIABLES & NAMES
   ============================================================ */

void emit_name(TranspilerCtx *ctx, ASTNode *node);
void emit_self(TranspilerCtx *ctx, ASTNode *node);
void emit_super(TranspilerCtx *ctx, ASTNode *node);

/* ============================================================
   OPERATORS
   ============================================================ */

void emit_binary(TranspilerCtx *ctx, ASTNode *node);
void emit_unary(TranspilerCtx *ctx, ASTNode *node);
void emit_compound_assign(TranspilerCtx *ctx, ASTNode *node);

/* ============================================================
   LUA++ SPECIAL OPERATORS
   ============================================================ */

/* ?? null coalescing: a ?? b  →  _luapp_coalesce(a, b)
** Only nil counts as missing: false ?? 1 is false. When b could fail
** or run code it is guarded, so that it runs only if a is nil; the
** three shapes are described in emit_expr.c. */
void emit_null_coal(TranspilerCtx *ctx, ASTNode *node);

/* ?. safe navigation: a?.b  →  _luapp_nav(a).b
** _luapp_nav(x) is x, or a table with no fields when x is nil. */
void emit_safe_nav(TranspilerCtx *ctx, ASTNode *node);

/* |> pipeline: a |> f  →  f(a)                             */
void emit_pipeline(TranspilerCtx *ctx, ASTNode *node);

/* f"..." f-string interpolation                             */
void emit_fstring(TranspilerCtx *ctx, ASTNode *node);

/* ternary: cond ? a : b  →  (cond and a or b) when a is never false or
** nil, otherwise a function that is called on the spot. */
void emit_ternary(TranspilerCtx *ctx, ASTNode *node);

/* ============================================================
   ACCESS
   ============================================================ */

void emit_index(TranspilerCtx *ctx, ASTNode *node);
void emit_field_access(TranspilerCtx *ctx, ASTNode *node);

/* ============================================================
   CALLS
   ============================================================ */

void emit_call(TranspilerCtx *ctx, ASTNode *node);
void emit_method_call(TranspilerCtx *ctx, ASTNode *node);
void emit_new(TranspilerCtx *ctx, ASTNode *node);
void emit_super_call(TranspilerCtx *ctx, ASTNode *node);

/* Emit a comma-separated argument list */
void emit_arg_list(TranspilerCtx *ctx, ASTNode *args);

/* ============================================================
   CONSTRUCTORS
   ============================================================ */

void emit_table_literal(TranspilerCtx *ctx, ASTNode *node);
void emit_array_new(TranspilerCtx *ctx, ASTNode *node);
void emit_func_expr(TranspilerCtx *ctx, ASTNode *node);

/* ============================================================
   HELPERS
   ============================================================ */

/* Get the string operator for a binary node */
const char *binary_op_str(TranspilerCtx *ctx, ASTNode *node);

/* Is this expression safe to evaluate twice? (no side-effects) */
bool expr_is_pure(ASTNode *node);

#endif /* LUAPP_EMIT_EXPR_H */
