/*
** src/transpiler2/optimizer/optimizer.c
** Lua++ transpiler2 — AST Optimizer
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** Optimization passes applied before code generation:
**   1. Constant folding:  2 + 3  →  5
**   2. Boolean simplify:  true and x  →  x
**   3. Dead code removal: if false then ... end  →  (removed)
**   4. String concat opt: "a" .. "b"  →  "ab"
**   5. Null coal simplify: nil ?? x  →  x
*/

#include "../core/transpiler_core.h"
#include "lpp_str.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdio.h>

/* ============================================================
   HELPERS
   ============================================================ */

static bool is_number(ASTNode *n) {
    return n && n->type == NODE_NUMBER;
}

static bool is_string(ASTNode *n) {
    return n && n->type == NODE_STRING && n->sval[0];
}

static bool is_true(ASTNode *n) {
    return n && n->type == NODE_BOOL && n->ival;
}

static bool is_false(ASTNode *n) {
    return n && n->type == NODE_BOOL && !n->ival;
}

static bool is_nil(ASTNode *n) {
    return n && n->type == NODE_NIL;
}

/* Make a number literal node */
static ASTNode *make_number(double v, int line) {
    ASTNode *n = calloc(1, sizeof(ASTNode));
    n->type = NODE_NUMBER;
    n->nval = v;
    n->line = line;
    return n;
}

/* Make a string literal node */
static ASTNode *make_string(const char *s, int line) {
    ASTNode *n  = calloc(1, sizeof(ASTNode));
    n->type     = NODE_STRING;
    lpp_copy(n->sval, sizeof(n->sval), s ? s : "");
    n->line     = line;
    return n;
}

/* Make a bool node */
static ASTNode *make_bool(bool v, int line) {
    ASTNode *n  = calloc(1, sizeof(ASTNode));
    n->type     = NODE_BOOL;
    n->ival     = v ? 1 : 0;
    n->line     = line;
    return n;
}

/* ============================================================
   CONSTANT FOLDING: binary operations
   ============================================================ */

static ASTNode *fold_binary(ASTNode *node) {
    ASTNode *L = node->left;
    ASTNode *R = node->right;
    const char *op = node->sval[0] ? node->sval : "";
    int line = node->line;

    /* Number op Number */
    if (is_number(L) && is_number(R)) {
        double a = L->nval, b = R->nval, result = 0;
        bool   folded = true;
        if      (strcmp(op, "+")  == 0) result = a + b;
        else if (strcmp(op, "-")  == 0) result = a - b;
        else if (strcmp(op, "*")  == 0) result = a * b;
        else if (strcmp(op, "/")  == 0 && b != 0) result = a / b;
        else if (strcmp(op, "%")  == 0 && b != 0)
            result = a - floor(a / b) * b;
        else if (strcmp(op, "^")  == 0) result = pow(a, b);
        else if (strcmp(op, "**") == 0) result = pow(a, b);
        else { folded = false; }

        if (folded) return make_number(result, line);

        /* Comparison → bool */
        bool bres = false;
        bool bcmp = true;
        if      (strcmp(op, "<")  == 0) bres = a <  b;
        else if (strcmp(op, "<=") == 0) bres = a <= b;
        else if (strcmp(op, ">")  == 0) bres = a >  b;
        else if (strcmp(op, ">=") == 0) bres = a >= b;
        else if (strcmp(op, "==") == 0) bres = a == b;
        else if (strcmp(op, "!=") == 0 ||
                 strcmp(op, "~=") == 0) bres = a != b;
        else bcmp = false;

        if (bcmp) return make_bool(bres, line);
    }

    /* String .. String */
    if (is_string(L) && is_string(R) && strcmp(op, "..") == 0) {
        size_t la = strlen(L->sval), lb = strlen(R->sval);
        char  *cat = malloc(la + lb + 1);
        memcpy(cat,      L->sval, la);
        memcpy(cat + la, R->sval, lb);
        cat[la + lb] = '\0';
        ASTNode *result = make_string(cat, line);
        free(cat);
        return result;
    }

    /* Boolean shortcuts */
    if (strcmp(op, "and") == 0 || strcmp(op, "&&") == 0) {
        if (is_false(L) || is_nil(L)) return make_bool(false, line);
        if (is_true(L))               return R;  /* true and x = x */
    }
    if (strcmp(op, "or") == 0 || strcmp(op, "||") == 0) {
        if (is_true(L))              return L;   /* true or x = true */
        if (is_false(L) || is_nil(L)) return R;  /* false or x = x */
    }

    /* x + 0, x * 1, x - 0 identity */
    if (is_number(R) && R->nval == 0 &&
        (strcmp(op, "+") == 0 || strcmp(op, "-") == 0)) return L;
    if (is_number(R) && R->nval == 1 &&
        (strcmp(op, "*") == 0 || strcmp(op, "/") == 0)) return L;
    if (is_number(L) && L->nval == 0 && strcmp(op, "+") == 0) return R;

    return node;  /* no fold possible */
}

/* ============================================================
   CONSTANT FOLDING: unary
   ============================================================ */

static ASTNode *fold_unary(ASTNode *node) {
    ASTNode    *operand = node->left;
    const char *op      = node->sval[0] ? node->sval : "-";
    int         line    = node->line;

    if (strcmp(op, "-") == 0 && is_number(operand))
        return make_number(-operand->nval, line);

    if ((strcmp(op, "not") == 0 || strcmp(op, "!") == 0)) {
        if (is_true(operand))               return make_bool(false, line);
        if (is_false(operand) || is_nil(operand))
                                            return make_bool(true, line);
    }

    return node;
}

/* ============================================================
   NULL COAL SIMPLIFICATION
   nil ?? x  →  x
   x   ?? x  →  x  (when x is identical literal — rare)
   ============================================================ */

static ASTNode *fold_null_coal(ASTNode *node) {
    if (is_nil(node->left)) return node->right;
    return node;
}

/* ============================================================
   DEAD CODE REMOVAL
   if false/nil then ... end  →  removed
   if true      then body else ... end  →  body only
   ============================================================ */

static bool is_dead_if(ASTNode *node) {
    return node->type == NODE_IF &&
           (is_false(node->left) || is_nil(node->left));
}

static bool is_always_true_if(ASTNode *node) {
    return node->type == NODE_IF && is_true(node->left);
}

/* ============================================================
   MAIN RECURSIVE OPTIMIZER
   ============================================================ */

static ASTNode *optimize_node(ASTNode *node) {
    if (!node) return NULL;

    /* Recurse into children first (bottom-up) */
    node->left  = optimize_node(node->left);
    node->right = optimize_node(node->right);
    node->body  = optimize_node(node->body);
    node->args  = optimize_node(node->args);
    /* Note: don't recurse node->next here — handled at list level */

    switch (node->type) {
        case NODE_BINARY:
            node = fold_binary(node);
            break;

        case NODE_UNARY:
            node = fold_unary(node);
            break;

        case NODE_NULL_COAL:
            node = fold_null_coal(node);
            break;

        case NODE_IF:
            if (is_dead_if(node)) {
                /* if false → drop entirely, keep else branch */
                return node->right;  /* may be NULL */
            }
            if (is_always_true_if(node)) {
                /* if true → keep only then-branch */
                return node->body;
            }
            break;

        default:
            break;
    }

    return node;
}

/* Optimize a linked statement list */
static ASTNode *optimize_list(ASTNode *head) {
    ASTNode  dummy;
    ASTNode *tail = &dummy;
    dummy.next    = NULL;

    ASTNode *cur = head;
    while (cur) {
        ASTNode *next = cur->next;
        cur->next     = NULL;
        ASTNode *opt  = optimize_node(cur);
        if (opt) {
            tail->next = opt;
            /* find the new tail */
            while (tail->next) tail = tail->next;
        }
        cur = next;
    }
    return dummy.next;
}

/* ============================================================
   PUBLIC ENTRY POINT
   ============================================================ */

ASTNode *optimizer_run(ASTNode *root, TranspileOpts *opts) {
    if (!root || !opts || !opts->optimize) return root;
    return optimize_list(root);
}
