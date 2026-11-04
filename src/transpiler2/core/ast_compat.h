/*
** src/transpiler2/core/ast_compat.h
** Lua++ Professional Transpiler v2 — AST Compatibility Layer
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** The parser uses `Node` with `node->type`, `node->sval`, etc.
** The transpiler2 internally uses the same Node struct but
** provides convenience macros that make the code readable.
**
** MAPPING:
**   ASTNode  →  Node          (typedef alias)
**   node->kind    →  node->type
**   node->name    →  node->sval      (identifier names)
**   node->sval    →  node->sval      (same)
**   node->parent  →  node->sval2     (parent class name)
**   node->nval    →  node->nval
**   node->ival    →  node->ival
**   node->is_static → node->is_static
**
** This file must be included BEFORE parser.h in transpiler2.
*/

#ifndef LUAPP_AST_COMPAT_H
#define LUAPP_AST_COMPAT_H

/* Include the real parser header first */
#include "../../parser/parser.h"

/* ---- Type alias ---- */
typedef Node ASTNode;

/* ---- Field aliases via macros ---- */

#endif /* LUAPP_AST_COMPAT_H */
