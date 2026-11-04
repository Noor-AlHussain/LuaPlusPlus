/*
** src/transpiler2/emitters/emit_stmt.h
** Lua++ Professional Transpiler v2 — Statement Emitter
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
*/

#ifndef LUAPP_EMIT_STMT_H
#define LUAPP_EMIT_STMT_H

#include "../core/transpiler_core.h"

/* Main dispatch: emit any statement node */
void emit_stmt(TranspilerCtx *ctx, ASTNode *node);

/* Individual statement emitters */
void emit_var_decl(TranspilerCtx *ctx, ASTNode *node);
void emit_assign_stmt(TranspilerCtx *ctx, ASTNode *node);
void emit_if_stmt(TranspilerCtx *ctx, ASTNode *node);
void emit_while_stmt(TranspilerCtx *ctx, ASTNode *node);
void emit_for_num(TranspilerCtx *ctx, ASTNode *node);
void emit_for_in(TranspilerCtx *ctx, ASTNode *node);
void emit_repeat_stmt(TranspilerCtx *ctx, ASTNode *node);
void emit_return_stmt(TranspilerCtx *ctx, ASTNode *node);
void emit_break_stmt(TranspilerCtx *ctx, ASTNode *node);
void emit_continue_stmt(TranspilerCtx *ctx, ASTNode *node);
void emit_print_stmt(TranspilerCtx *ctx, ASTNode *node);
void emit_match_stmt(TranspilerCtx *ctx, ASTNode *node);
void emit_do_block(TranspilerCtx *ctx, ASTNode *node);
void emit_emit_stmt(TranspilerCtx *ctx, ASTNode *node);
void emit_on_stmt(TranspilerCtx *ctx, ASTNode *node);
void emit_block(TranspilerCtx *ctx, ASTNode *node);

#endif /* LUAPP_EMIT_STMT_H */
