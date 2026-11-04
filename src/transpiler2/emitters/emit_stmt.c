/*
** src/transpiler2/emitters/emit_stmt.c
** Lua++ Professional Transpiler v2 — Statement Emitter
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** Converts every Lua++ statement AST node into clean Lua.
** Handles: var, if/elseif/else, while, for, match, return,
**          break/continue, print, on/emit events, do blocks.
*/

#include "emit_stmt.h"
#include "emit_expr.h"
#include "../core/emit.h"
#include "../core/scope.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Forward declarations: the loop-label stack helpers are defined near
** emit_continue_stmt() further down, but every loop emitter
** (emit_while_stmt / emit_for_num / emit_for_in, all above that point
** in this file) needs to push/pop a label around its body so
** `continue` has somewhere valid to jump to. See the BREAK / CONTINUE
** section below for the full rationale. */
static int  loop_label_push(TranspilerCtx *ctx, ASTNode *node);
static void loop_label_pop_and_emit(TranspilerCtx *ctx);

/* ============================================================
   MAIN DISPATCH
   ============================================================ */

void emit_stmt(TranspilerCtx *ctx, ASTNode *node) {
    if (!node) return;

    /* record source position */
    if (node->line > 0 && ctx->opts.emit_sourcemap)
        srcmap_record(ctx->srcmap,
                      emit_buf_line(ctx->buf),
                      node->line, node->col);

    switch (node->type) {
        case NODE_VAR_DECL:
        case NODE_CONST_DECL:
            emit_var_decl(ctx, node);   break;

        case NODE_ASSIGN:
            emit_assign_stmt(ctx, node); break;

        case NODE_COMPOUND_ASSIGN:
            emit_compound_assign(ctx, node); break;

        case NODE_IF:
            emit_if_stmt(ctx, node);    break;

        case NODE_WHILE:
            emit_while_stmt(ctx, node); break;

        case NODE_FOR_NUM:
            emit_for_num(ctx, node);    break;

        case NODE_FOR_IN:
            emit_for_in(ctx, node);     break;

        case NODE_REPEAT:
            emit_repeat_stmt(ctx, node); break;

        case NODE_RETURN:
            emit_return_stmt(ctx, node); break;

        case NODE_BREAK:
            emit_break_stmt(ctx, node);  break;

        case NODE_CONTINUE:
            emit_continue_stmt(ctx, node); break;

        case NODE_GOTO:
            emit_indent(ctx->buf);
            emit_fmt(ctx->buf, "goto %s", node->sval[0] ? node->sval : "_");
            emit_newline(ctx->buf);
            break;

        case NODE_LABEL:
            emit_indent(ctx->buf);
            emit_fmt(ctx->buf, "::%s::", node->sval[0] ? node->sval : "_");
            emit_newline(ctx->buf);
            break;

        case NODE_PRINT:
            emit_print_stmt(ctx, node);  break;

        case NODE_MATCH:
            emit_match_stmt(ctx, node);  break;

        case NODE_DO_BLOCK:
            emit_do_block(ctx, node);    break;

        case NODE_ON:
        case NODE_ONCE:
            emit_on_stmt(ctx, node);     break;

        case NODE_EMIT:
            emit_emit_stmt(ctx, node);   break;

        case NODE_BLOCK:
            emit_block(ctx, node);       break;

        /* Standalone expressions used as statements */
        case NODE_CALL:
        case NODE_METHOD_CALL:
        case NODE_NEW:
        case NODE_SUPER_CALL:
        case NODE_AWAIT:
            emit_indent(ctx->buf);
            emit_expr(ctx, node);
            emit_newline(ctx->buf);
            break;

        /* Function / class definitions — handled in emit_func / emit_class */
        case NODE_FUNC_DEF:
        case NODE_STATIC_DEF:
        case NODE_METHOD_DEF:
            { extern void emit_func_def(TranspilerCtx*, ASTNode*);
              emit_func_def(ctx, node); }
            break;

        case NODE_CLASS:
            { extern void emit_class_def(TranspilerCtx*, ASTNode*);
              emit_class_def(ctx, node); }
            break;

        case NODE_ENUM:
            { extern void emit_enum_def(TranspilerCtx*, ASTNode*);
              emit_enum_def(ctx, node); }
            break;

        case NODE_IMPORT:
        case NODE_REQUIRE:
            { extern void emit_import(TranspilerCtx*, ASTNode*);
              emit_import(ctx, node); }
            break;

        default:
            /* Unlike emit_expr()'s default (a genuinely unknown
            ** expression kind, hardened to a hard error below), this
            ** default is reached by ANY expression used as a bare
            ** statement that isn't a call/new (NODE_CALL and friends,
            ** and now NODE_AWAIT, above) -- e.g. a parenthesized
            ** literal like `("x")` on its own line (see golden test
            ** 42_await... 's neighbor, 41_postfix_print_same_line,
            ** which relies on exactly this staying a no-op). Lua has
            ** no valid statement form for a bare discarded value, so
            ** dropping it is the only correct compilation strategy --
            ** but it's still worth a visible warning, since a
            ** *side-effecting* non-call expression (e.g. a ternary or
            ** pipeline whose branches call functions) used this way
            ** would have its side effects silently dropped too. Not
            ** fixed here -- see CHANGELOG.md Part 24 checkpoint 3. */
            ctx_warn(ctx, node, "unhandled statement kind '%s' -- expression discarded, no code generated for it",
                     node_type_name(node->type));
            break;
    }
}

/* ============================================================
   VAR / CONST DECLARATION
   var x = expr   →   local x = expr
   var x          →   local x = nil
   ============================================================ */

void emit_var_decl(TranspilerCtx *ctx, ASTNode *node) {
    const char *name    = node->sval[0] ? node->sval  : "_";
    const char *lua_name = scope_mangle(name);

    /* declare in current scope */
    scope_declare(ctx->scopes, name, VAR_LOCAL);
    sym_define(ctx->symbols, name, SYM_VARIABLE);

    /* REPL mode: a top-level `var` (not inside any function, method,
    ** or class body) becomes a Lua *global* instead of a *local*.
    **
    ** Why: the REPL compiles and runs each top-level command as its
    ** own independent Lua chunk via loadbuffer()+pcall() against a
    ** persistent lua_State — so a Lua *local* declared in one chunk
    ** is gone by the time the next chunk runs (that's just how Lua
    ** scoping works; locals don't leak between separately-loaded
    ** chunks even in the same state). Without this, `var x = 10` on
    ** one REPL line followed by `PRINT x` on the next would always
    ** fail with "x is nil" — a REPL that can't remember a variable
    ** you just defined is barely usable for interactive exploration.
    **
    ** This must NOT apply inside a function/method/class body even in
    ** REPL mode (a local declared inside a function the user just
    ** typed must stay a genuine Lua local, or its scoping semantics
    ** would be silently wrong), and must NOT apply at all outside
    ** REPL mode (every other entry point — file execution, --dump,
    ** --bench — needs standard Lua scoping; making every top-level
    ** script variable a global would pollute the global namespace and
    ** risk behavior differences from what's already tested). */
    bool as_global = ctx->opts.repl_mode &&
                      ctx->func_depth  == 0 &&
                      ctx->class_depth == 0 &&
                      !scope_in_func(ctx->scopes);

    emit_indent(ctx->buf);
    if (as_global) emit_fmt(ctx->buf, "%s", lua_name);
    else           emit_fmt(ctx->buf, "local %s", lua_name);

    if (node->left) {
        emit_raw(ctx->buf, " = ");
        emit_expr(ctx, node->left);
    } else if (as_global) {
        /* `var x` with no initializer still needs *some* RHS in
        ** global-assignment form (`x` alone is a statement error in
        ** Lua, unlike `local x` which is valid on its own). */
        emit_raw(ctx->buf, " = nil");
    }
    emit_newline(ctx->buf);
}

/* ============================================================
   ASSIGNMENT   a = expr  /  a.b = expr  /  a[k] = expr
   ============================================================ */

void emit_assign_stmt(TranspilerCtx *ctx, ASTNode *node) {
    emit_indent(ctx->buf);
    emit_expr(ctx, node->left);
    emit_raw(ctx->buf, " = ");
    emit_expr(ctx, node->right);
    emit_newline(ctx->buf);
}

/* ============================================================
   IF / ELSEIF / ELSE
   ============================================================ */

void emit_if_stmt(TranspilerCtx *ctx, ASTNode *node) {
    /*
    ** Parser stores:
    **   node->cond      = condition expression
    **   node->body      = NODE_BLOCK (then branch)
    **   node->elsebody  = NODE_IF (elseif) | NODE_BLOCK (else) | NULL
    */
    emit_indent(ctx->buf);
    emit_raw(ctx->buf, "if ");
    emit_expr(ctx, node->cond);
    emit_raw(ctx->buf, " then");
    emit_newline(ctx->buf);
    emit_indent_push(ctx->buf);
    emit_stmt(ctx, node->body);     /* NODE_BLOCK → emit_block */
    emit_indent_pop(ctx->buf);

    /* elseif / else chain in node->elsebody */
    ASTNode *chain = node->elsebody;
    while (chain) {
        if (chain->type == NODE_IF) {
            /* elseif: another if-node */
            emit_indent(ctx->buf);
            emit_raw(ctx->buf, "elseif ");
            emit_expr(ctx, chain->cond);
            emit_raw(ctx->buf, " then");
            emit_newline(ctx->buf);
            emit_indent_push(ctx->buf);
            emit_stmt(ctx, chain->body);
            emit_indent_pop(ctx->buf);
            chain = chain->elsebody;
        } else {
            /* else: NODE_BLOCK */
            emit_indent(ctx->buf);
            emit_raw(ctx->buf, "else");
            emit_newline(ctx->buf);
            emit_indent_push(ctx->buf);
            emit_stmt(ctx, chain);
            emit_indent_pop(ctx->buf);
            break;
        }
    }

    emit_line(ctx->buf, "end");
}

/* ============================================================
   WHILE
   ============================================================ */

void emit_while_stmt(TranspilerCtx *ctx, ASTNode *node) {
    /* node->cond = condition, node->body = NODE_BLOCK */
    emit_indent(ctx->buf);
    emit_raw(ctx->buf, "while ");
    emit_expr(ctx, node->cond);
    emit_raw(ctx->buf, " do");
    emit_newline(ctx->buf);
    emit_indent_push(ctx->buf);

    loop_label_push(ctx, node);
    scope_push(ctx->scopes, SCOPE_BLOCK);
    emit_stmt(ctx, node->body);   /* NODE_BLOCK */
    scope_pop(ctx->scopes);
    loop_label_pop_and_emit(ctx); /* emits ::__continue_N:: before 'end' */

    emit_indent_pop(ctx->buf);
    emit_line(ctx->buf, "end");
}

/* ============================================================
   FOR NUMERIC   FOR i = a, b [, step] DO
   ============================================================ */

void emit_for_num(TranspilerCtx *ctx, ASTNode *node) {
    /*
    ** node->sval  = loop variable
    ** node->init  = start expr
    ** node->cond  = limit expr
    ** node->step  = step expr (optional)
    ** node->body  = body block
    */
    const char *var  = node->sval[0] ? node->sval : "i";
    const char *lvar = scope_mangle(var);

    emit_indent(ctx->buf);
    emit_fmt(ctx->buf, "for %s = ", lvar);
    emit_expr(ctx, node->init);
    emit_raw(ctx->buf, ", ");
    emit_expr(ctx, node->cond);

    /* optional step */
    if (node->step) {
        emit_raw(ctx->buf, ", ");
        emit_expr(ctx, node->step);
    }
    emit_raw(ctx->buf, " do");
    emit_newline(ctx->buf);
    emit_indent_push(ctx->buf);

    loop_label_push(ctx, node);
    scope_push(ctx->scopes, SCOPE_BLOCK);
    scope_declare(ctx->scopes, var, VAR_LOCAL);
    ASTNode *b = node->body;
    while (b) { emit_stmt(ctx, b); b = b->next; }
    scope_pop(ctx->scopes);
    loop_label_pop_and_emit(ctx); /* emits ::__continue_N:: before 'end' */

    emit_indent_pop(ctx->buf);
    emit_line(ctx->buf, "end");
}

/* ============================================================
   FOR IN   FOR v IN expr DO
   ============================================================ */

void emit_for_in(TranspilerCtx *ctx, ASTNode *node) {
    /*
    ** node->sval   = first loop variable name
    ** node->params = all loop variable names (linked list of NODE_NAME)
    ** node->init   = iterable expression
    ** node->body   = body block
    */
    const char *var = node->sval[0] ? node->sval : "_v";

    /* Build variable name list from node->params */
    char varlist[256] = "";
    if (node->params) {
        ASTNode *vn = node->params;
        bool first = true;
        while (vn) {
            if (!first) strncat(varlist, ", ", sizeof(varlist)-strlen(varlist)-1);
            strncat(varlist, vn->sval[0] ? vn->sval : "_", sizeof(varlist)-strlen(varlist)-1);
            first = false;
            vn = vn->next;
        }
    } else {
        strncat(varlist, var, sizeof(varlist)-strlen(varlist)-1);
    }

    emit_indent(ctx->buf);
    /* Use ipairs for indexed arrays, pairs for key-value */
    emit_fmt(ctx->buf, "for %s in pairs(", varlist);
    emit_expr(ctx, node->init);
    emit_raw(ctx->buf, ") do");
    emit_newline(ctx->buf);
    emit_indent_push(ctx->buf);

    loop_label_push(ctx, node);
    scope_push(ctx->scopes, SCOPE_BLOCK);
    scope_declare(ctx->scopes, var, VAR_LOCAL);
    ASTNode *b = node->body;
    while (b) { emit_stmt(ctx, b); b = b->next; }
    scope_pop(ctx->scopes);
    loop_label_pop_and_emit(ctx); /* emits ::__continue_N:: before 'end' */

    emit_indent_pop(ctx->buf);
    emit_line(ctx->buf, "end");
}

/* ============================================================
   REPEAT ... UNTIL
   ============================================================ */

void emit_repeat_stmt(TranspilerCtx *ctx, ASTNode *node) {
    emit_line(ctx->buf, "repeat");
    emit_indent_push(ctx->buf);

    loop_label_push(ctx, node);
    scope_push(ctx->scopes, SCOPE_BLOCK);
    ASTNode *b = node->body;
    while (b) { emit_stmt(ctx, b); b = b->next; }
    scope_pop(ctx->scopes);
    /* The ::__continue_N:: label must land here, *before* `until`,
    ** while still inside the loop body — Lua's scoping rules allow a
    ** goto to jump forward to a label in the same or an enclosing
    ** block, and `until`'s condition can still see locals declared
    ** in the body, so this is valid whether or not `continue` was
    ** actually used. */
    loop_label_pop_and_emit(ctx);

    emit_indent_pop(ctx->buf);
    emit_indent(ctx->buf);
    emit_raw(ctx->buf, "until ");
    /* Parser stores the until-condition in node->cond (see
    ** p_stmt_repeat in parser.c), not node->left — this mirrors the
    ** same field the IF/WHILE emitters use for their conditions. */
    emit_expr(ctx, node->cond);
    emit_newline(ctx->buf);
}

/* ============================================================
   RETURN
   ============================================================ */

void emit_return_stmt(TranspilerCtx *ctx, ASTNode *node) {
    emit_indent(ctx->buf);
    emit_raw(ctx->buf, "return");
    if (node->left) {
        emit_char(ctx->buf, ' ');
        /* handle multiple return values (comma-separated) */
        ASTNode *val = node->left;
        bool first = true;
        while (val) {
            if (!first) emit_raw(ctx->buf, ", ");
            emit_expr(ctx, val);
            first = false;
            val   = val->next;
        }
    }
    emit_newline(ctx->buf);
}

/* ============================================================
   BREAK / CONTINUE
   continue is emulated via goto in LuaJIT
   ============================================================ */

void emit_break_stmt(TranspilerCtx *ctx, ASTNode *node) {
    (void)node;
    emit_line(ctx->buf, "break");
}

/*
** Loop-label stack helpers.
**
** `continue` must jump to a label scoped to the *innermost* enclosing
** loop, not a single process-global counter — the previous
** implementation used one `static int continue_id` that was never
** incremented and whose matching `::__continue_N::` label was never
** emitted anywhere, so every `continue` compiled to a `goto` targeting
** a label that did not exist, and LuaJIT rejected the generated code
** at load time.
**
** Each loop emitter (emit_while_stmt / emit_for_num / emit_for_in)
** now calls loop_label_push() right after opening the loop and
** loop_label_pop_and_emit() right before closing it; the pop function
** emits the label itself so a loop with no `continue` inside still
** gets a syntactically valid (if unused) label — cheaper and simpler
** than tracking whether a `continue` was actually seen.
*/
static int loop_label_push(TranspilerCtx *ctx, ASTNode *node) {
    if (ctx->loop_label_depth >= LUAPP_MAX_LOOP_DEPTH) {
        ctx_error(ctx, node,
                  "loop nesting exceeds maximum supported depth (%d)",
                  LUAPP_MAX_LOOP_DEPTH);
        return -1;
    }
    int id = ctx->loop_label_counter++;
    ctx->loop_label_stack[ctx->loop_label_depth++] = id;
    return id;
}

static void loop_label_pop_and_emit(TranspilerCtx *ctx) {
    if (ctx->loop_label_depth <= 0) return; /* push already reported the error */
    int id = ctx->loop_label_stack[--ctx->loop_label_depth];
    emit_line(ctx->buf, "::__continue_%d::", id);
}

void emit_continue_stmt(TranspilerCtx *ctx, ASTNode *node) {
    if (ctx->loop_label_depth <= 0) {
        ctx_error(ctx, node, "'continue' used outside of a loop");
        return;
    }
    int id = ctx->loop_label_stack[ctx->loop_label_depth - 1];
    emit_line(ctx->buf, "goto __continue_%d", id);
}

/* ============================================================
   PRINT  PRINT expr
   ============================================================ */

void emit_print_stmt(TranspilerCtx *ctx, ASTNode *node) {
    emit_indent(ctx->buf);
    emit_raw(ctx->buf, "print(");
    if (node->left) {
        emit_expr(ctx, node->left);
    }
    emit_raw(ctx->buf, ")");
    emit_newline(ctx->buf);
}

/* ============================================================
   MATCH  (pattern matching → if/elseif chain)
   match val
     case "x" -> ...
     case _   -> ...
   end
   ============================================================ */

void emit_match_stmt(TranspilerCtx *ctx, ASTNode *node) {
    /*
    ** Parser (p_stmt_match in parser.c) stores:
    **   node->cond      = subject expression
    **   node->cases     = linked list of NODE_CASE / NODE_CASE_DEFAULT
    **   case->cond      = case pattern expression (NODE_CASE only)
    **   case->body      = case body, wrapped in a NODE_BLOCK by
    **                     p_block() — same convention as IF/WHILE/
    **                     class bodies elsewhere in this file, so it
    **                     must go through emit_stmt() to unwrap,
    **                     not be walked as a raw ->next chain.
    */

    /* Store subject in a temp variable to avoid re-evaluation */
    char tmp[32];
    ctx_tmp_name(ctx, tmp, sizeof tmp);

    emit_indent(ctx->buf);
    emit_fmt(ctx->buf, "local %s = ", tmp);
    emit_expr(ctx, node->cond);
    emit_newline(ctx->buf);

    ASTNode *cas = node->cases;
    bool first = true;
    while (cas) {
        if (cas->type == NODE_CASE_DEFAULT) {
            /* else branch */
            if (!first) {
                emit_indent(ctx->buf);
                emit_raw(ctx->buf, "else");
                emit_newline(ctx->buf);
                emit_indent_push(ctx->buf);
                emit_stmt(ctx, cas->body);
                emit_indent_pop(ctx->buf);
            } else {
                /* MATCH with only a default case: still needs to be
                ** valid Lua — wrap in a bare `do ... end` block. */
                emit_line(ctx->buf, "do");
                emit_indent_push(ctx->buf);
                emit_stmt(ctx, cas->body);
                emit_indent_pop(ctx->buf);
            }
        } else {
            /* case pattern -> body */
            emit_indent(ctx->buf);
            if (first) emit_raw(ctx->buf, "if ");
            else        emit_raw(ctx->buf, "elseif ");

            emit_fmt(ctx->buf, "%s == ", tmp);
            emit_expr(ctx, cas->cond);
            emit_raw(ctx->buf, " then");
            emit_newline(ctx->buf);
            emit_indent_push(ctx->buf);
            emit_stmt(ctx, cas->body);
            emit_indent_pop(ctx->buf);
        }
        first = false;
        cas   = cas->next;
    }

    emit_line(ctx->buf, "end");
}

/* ============================================================
   DO BLOCK
   ============================================================ */

void emit_do_block(TranspilerCtx *ctx, ASTNode *node) {
    emit_line(ctx->buf, "do");
    emit_indent_push(ctx->buf);
    scope_push(ctx->scopes, SCOPE_BLOCK);

    ASTNode *b = node->body;
    while (b) { emit_stmt(ctx, b); b = b->next; }

    scope_pop(ctx->scopes);
    emit_indent_pop(ctx->buf);
    emit_line(ctx->buf, "end");
}

/* ============================================================
   EVENTS:  on "name" do ... end
            emit "name" [, data]
   ============================================================ */

void emit_on_stmt(TranspilerCtx *ctx, ASTNode *node) {
    ctx->needs_events = true;
    bool once = (node->type == NODE_ONCE);
    /*
    ** node->sval = event name string
    ** node->body = handler body
    */
    emit_indent(ctx->buf);
    emit_fmt(ctx->buf, "_luapp_events.%s(", once ? "once" : "on");
    emit_string_literal(ctx->buf, node->sval[0] ? node->sval : "");
    emit_raw(ctx->buf, ", function()");
    emit_newline(ctx->buf);
    emit_indent_push(ctx->buf);

    scope_push_func(ctx->scopes, NULL);
    ASTNode *b = node->body;
    while (b) { emit_stmt(ctx, b); b = b->next; }
    scope_pop(ctx->scopes);

    emit_indent_pop(ctx->buf);
    emit_line(ctx->buf, "end)");
}

void emit_emit_stmt(TranspilerCtx *ctx, ASTNode *node) {
    ctx->needs_events = true;
    emit_indent(ctx->buf);
    emit_raw(ctx->buf, "_luapp_events.emit(");
    emit_string_literal(ctx->buf, node->sval[0] ? node->sval : "");
    if (node->left) {
        emit_raw(ctx->buf, ", ");
        emit_expr(ctx, node->left);
    }
    emit_raw(ctx->buf, ")");
    emit_newline(ctx->buf);
}

/* ============================================================
   BLOCK (bare sequence of statements)
   ============================================================ */

void emit_block(TranspilerCtx *ctx, ASTNode *node) {
    ASTNode *b = node->body;
    while (b) { emit_stmt(ctx, b); b = b->next; }
}
