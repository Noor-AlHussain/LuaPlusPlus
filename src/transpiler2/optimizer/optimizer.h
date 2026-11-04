/*
** src/transpiler2/optimizer/optimizer.h
** Lua++ Professional Transpiler v2 — Optimizer
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
*/

#ifndef LUAPP_OPTIMIZER_H
#define LUAPP_OPTIMIZER_H

#include "../core/transpiler_core.h"

/* Run all optimizer passes on the AST.
** Returns the (possibly modified) root node.
** The input AST may be mutated in place.        */
ASTNode *optimizer_run(ASTNode *root, TranspileOpts *opts);

#endif /* LUAPP_OPTIMIZER_H */
