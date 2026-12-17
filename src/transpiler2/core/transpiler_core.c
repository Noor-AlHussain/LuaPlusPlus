/*
** src/transpiler2/core/transpiler_core.c
** Lua++ transpiler2 — Core Context
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
*/

#include "transpiler_core.h"
#include "emit.h"
#include "scope.h"
#include "symbol_table.h"
#include "../codegen/sourcemap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

/* ============================================================
   DEFAULT OPTIONS
   ============================================================ */

TranspileOpts transpile_opts_default(void) {
    TranspileOpts o;
    memset(&o, 0, sizeof(o));
    o.target         = TARGET_LUAJIT;
    o.emit_comments  = true;
    o.emit_sourcemap = true;
    o.optimize       = true;
    o.minify         = false;
    o.strict         = false;
    o.inline_runtime = true;
    o.module_mode    = false;
    o.debug_info     = false;
    o.repl_mode      = false; /* opt-in per-call by the REPL only */
    o.source_name    = "<input>";
    o.indent_size    = 4;
    return o;
}

/* ============================================================
   ERROR LIST
   ============================================================ */

ErrorList *error_list_create(void) {
    return calloc(1, sizeof(ErrorList));
}

void error_list_add(ErrorList *el, TErrorLevel level,
                    int line, int col, const char *fmt, ...) {
    if (!el) return;
    TError *e = calloc(1, sizeof(TError));
    e->level  = level;
    e->line   = line;
    e->col    = col;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->msg, sizeof(e->msg), fmt, ap);
    va_end(ap);

    if (!el->head) { el->head = el->tail = e; }
    else { el->tail->next = e; el->tail = e; }

    if (level >= TERR_ERROR) el->error_count++;
    else                     el->warning_count++;
}

bool error_list_has_errors(ErrorList *el) {
    return el && el->error_count > 0;
}

void error_list_destroy(ErrorList *el) {
    if (!el) return;
    TError *e = el->head;
    while (e) { TError *n = e->next; free(e); e = n; }
    free(el);
}

/* ============================================================
   CONTEXT LIFECYCLE
   ============================================================ */

TranspilerCtx *transpiler_ctx_create(TranspileOpts opts) {
    TranspilerCtx *ctx = calloc(1, sizeof(TranspilerCtx));
    ctx->buf     = emit_buf_create(opts.indent_size);
    ctx->scopes  = scope_stack_create();
    ctx->symbols = sym_table_create();
    ctx->srcmap  = srcmap_create(opts.source_name);
    ctx->errors  = error_list_create();
    ctx->opts    = opts;
    ctx->tmp_counter = 0;
    ctx->class_depth = 0;
    ctx->func_depth  = 0;
    ctx->in_method       = false;
    ctx->in_constructor  = false;
    ctx->in_static       = false;
    ctx->current_class   = NULL;
    ctx->current_func    = NULL;
    /* loop-label stack for `continue` — calloc already zeroed these,
    ** but set explicitly to make the invariant visible here. */
    ctx->loop_label_depth   = 0;
    ctx->loop_label_counter = 0;
    /* runtime flags - all off by default, set during emit pass */
    ctx->needs_coalesce  = false;
    ctx->needs_safenav   = false;
    ctx->needs_events    = false;
    ctx->needs_array     = false;
    ctx->needs_instanceof = false;
    ctx->needs_typeof    = false;
    ctx->needs_pipeline  = false;
    return ctx;
}

void transpiler_ctx_destroy(TranspilerCtx *ctx) {
    if (!ctx) return;
    emit_buf_destroy(ctx->buf);
    scope_stack_destroy(ctx->scopes);
    sym_table_destroy(ctx->symbols);
    srcmap_destroy(ctx->srcmap);
    error_list_destroy(ctx->errors);
    free(ctx);
}

/* ============================================================
   UTILITIES
   ============================================================ */

/* A fresh temp name, written into the CALLER's buffer. It used to return a pointer to one
** shared static buffer, so a nested expression that asked for its own temp while the outer one
** was still being emitted overwrote the outer name: `a?.b?.c?.d` and `x?.y ?? z` tested a temp
** their function had never declared and returned nil or the fallback (B-043). */
void ctx_tmp_name(TranspilerCtx *ctx, char *out, size_t cap) {
    ctx->tmp_counter++;
    snprintf(out, cap, "__t%d", ctx->tmp_counter);
}

void ctx_error(TranspilerCtx *ctx, ASTNode *node,
               const char *fmt, ...) {
    int line = node ? node->line : 0;
    int col  = node ? node->col  : 0;
    va_list ap;
    va_start(ap, fmt);
    char msg[256];
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    error_list_add(ctx->errors, TERR_ERROR, line, col, "%s", msg);
}

void ctx_warn(TranspilerCtx *ctx, ASTNode *node,
              const char *fmt, ...) {
    int line = node ? node->line : 0;
    int col  = node ? node->col  : 0;
    va_list ap;
    va_start(ap, fmt);
    char msg[256];
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    error_list_add(ctx->errors, TERR_WARNING, line, col, "%s", msg);
}

/* ============================================================
   FORWARD DECLARATIONS (defined in emitters/)
   ============================================================ */

/* emit_module.c */
void emit_module(TranspilerCtx *ctx, ASTNode *root);

/* runtime/luapp_runtime.c */
void emit_runtime_header(TranspilerCtx *ctx);
void emit_runtime_needed(TranspilerCtx *ctx);

/* optimizer/optimizer.c */
ASTNode *optimizer_run(ASTNode *root, TranspileOpts *opts);

/* ============================================================
   FIRST-PASS: scan AST to register classes and detect
   which runtime helpers are needed
   ============================================================ */

static void scan_node(TranspilerCtx *ctx, ASTNode *node) {
    if (!node) return;
    switch (node->type) {
        case NODE_CLASS:
            sym_register_class(ctx->symbols,
                               node->sval[0]  ? node->sval  : "",
                               node->sval2[0] ? node->sval2 : "");
            break;
        case NODE_ON:
        case NODE_EMIT:        ctx->needs_events     = true; break;
        case NODE_ARRAY_NEW:   ctx->needs_array      = true; break;
        case NODE_PIPELINE:    ctx->needs_pipeline   = true; break;
        case NODE_NEW:         ctx->needs_instanceof = true; break;
        default: break;
    }
    scan_node(ctx, node->left);
    scan_node(ctx, node->right);
    scan_node(ctx, node->body);
    scan_node(ctx, node->args);
    scan_node(ctx, node->next);
}

/* Does the program use `??` or `?.` ANYWHERE? The generated file defines
** _luapp_coalesce / _luapp_nav at its top only when it does, and that
** top is written before any expression is emitted, so this has to be
** known up front. It must therefore visit every child slot of every node
** (scan_node above reaches only five of them, and `IF a ?? b THEN`,
** `(a ?? b) ? x : y`, a `FOR` bound, a MATCH case or an f-string
** interpolation all hang off the others): a missed use would leave a call
** to a function the file never defines. Siblings are followed in a loop,
** so a long statement list or table literal costs no stack. */
static void scan_helper_use(TranspilerCtx *ctx, ASTNode *node) {
    for (; node; node = node->next) {
        if (node->type == NODE_NULL_COAL) ctx->needs_coalesce = true;
        if (node->type == NODE_SAFE_NAV)  ctx->needs_safenav  = true;
        scan_helper_use(ctx, node->left);
        scan_helper_use(ctx, node->right);
        scan_helper_use(ctx, node->cond);
        scan_helper_use(ctx, node->body);
        scan_helper_use(ctx, node->elsebody);
        scan_helper_use(ctx, node->args);
        scan_helper_use(ctx, node->params);
        scan_helper_use(ctx, node->cases);
        scan_helper_use(ctx, node->init);
        scan_helper_use(ctx, node->step);
        for (FStringSegment *seg = node->fsegs; seg; seg = seg->next)
            scan_helper_use(ctx, seg->expr);
    }
}

/* ============================================================
   MAIN ENTRY POINT
   ============================================================ */

char *transpiler2_run(ASTNode *ast, TranspileOpts opts) {
    if (!ast) return NULL;

    TranspilerCtx *ctx = transpiler_ctx_create(opts);

    /* Phase 1: scan for classes and runtime needs */
    scan_node(ctx, ast);
    scan_helper_use(ctx, ast);

    /* Phase 2: optional optimizer pass */
    ASTNode *root = ast;
    if (opts.optimize) {
        root = optimizer_run(ast, &opts);
    }

    /* Phase 3: emit runtime header */
    emit_runtime_header(ctx);

    /* Phase 4: emit all nodes */
    emit_module(ctx, root);

    /* Phase 5: append any needed runtime helpers at top */
    /* (already emitted inline by emit_runtime_header) */

    /* No printing here: errors stay in ctx->errors and this simple entry
    ** point reports failure as NULL. transpiler2_compile() returns them. */
    char *result = emit_buf_take(ctx->buf);      /* NULL if the buffer ran out of memory */
    transpiler_ctx_destroy(ctx);
    return result;
}

TranspileResult transpiler2_compile(ASTNode *ast, TranspileOpts opts) {
    TranspileResult r;
    r.code   = NULL;
    r.errors = NULL;
    r.srcmap = NULL;
    if (!ast) return r;

    TranspilerCtx *ctx = transpiler_ctx_create(opts);

    scan_node(ctx, ast);
    scan_helper_use(ctx, ast);

    ASTNode *root = ast;
    if (opts.optimize) {
        root = optimizer_run(ast, &opts);
    }

    emit_runtime_header(ctx);
    emit_module(ctx, root);

    if (emit_buf_oom(ctx->buf))
        error_list_add(ctx->errors, TERR_ERROR, 0, 0, "out of memory while generating code");
    r.code   = emit_buf_take(ctx->buf);
    r.errors = ctx->errors; ctx->errors = NULL;
    r.srcmap = ctx->srcmap; ctx->srcmap = NULL;

    transpiler_ctx_destroy(ctx);
    return r;
}

void transpile_result_destroy(TranspileResult r) {
    free(r.code);
    error_list_destroy(r.errors);
    srcmap_destroy(r.srcmap);
}
