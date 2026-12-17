/*
** Lua++ Parser Implementation
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** Builds the complete AST from the lexer's tokens.
** Supports: OOP, Pattern Matching, Pipeline,
**           Null Safety, F-strings, Events
*/

#include "parser.h"
#include "lpp_str.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================
   NODE TYPE NAMES
   ============================================================ */
static const char *nd_names[] = {
    "BLOCK","PRINT","VAR_DECL","CONST_DECL","ASSIGN",
    "COMPOUND_ASSIGN","IF","WHILE","REPEAT","FOR_NUM","FOR_IN",
    "RETURN","BREAK","CONTINUE","GOTO","LABEL","DO_BLOCK",
    "CLASS","FUNC_DEF","METHOD_DEF","STATIC_DEF","CONSTRUCTOR",
    "CALL","METHOD_CALL","NEW","SUPER_CALL",
    "BINARY","UNARY","TERNARY","SAFE_NAV","NULL_COAL","PIPELINE",
    "MATCH","CASE","CASE_DEFAULT","ON","EMIT","ONCE",
    "ASYNC_FUNC","AWAIT",
    "NUMBER","STRING","FSTRING","BOOL","NIL","VARARG",
    "NAME","FIELD","INDEX","SELF","SUPER",
    "ARRAY_NEW","TABLE","TABLE_FIELD",
    "REQUIRE","IMPORT","ENUM","INLINE_FUNC"
};

const char *node_type_name(NodeType t) {
    if (t >= 0 && t < NODE_COUNT) return nd_names[t];
    return "UNKNOWN";
}

/* ============================================================
   NODE CREATION
   ============================================================ */
Node *node_new(NodeType type, int line, int col) {
    Node *n    = (Node *)calloc(1, sizeof(Node));
    n->type    = type;
    n->line    = line;
    n->col     = col;
    return n;
}

static Node *nd(NodeType type, Token *tok) {
    Node *n = node_new(type, tok ? tok->line : 0, tok ? tok->col : 0);
    if (tok) n->off = tok->off;       /* a first guess at the span start; see SPAN_WRAP */
    return n;
}

/* ============================================================
   NODE FREE
   ============================================================ */
void node_free(Node *n) {
    if (!n) return;
    node_free(n->left);
    node_free(n->right);
    node_free(n->cond);
    node_free(n->body);
    node_free(n->elsebody);
    node_free(n->args);
    node_free(n->params);
    node_free(n->cases);
    node_free(n->init);
    node_free(n->step);
    /* free fstring segments */
    FStringSegment *seg = n->fsegs;
    while (seg) {
        FStringSegment *nx = seg->next;
        if (seg->expr) node_free(seg->expr);
        free(seg);
        seg = nx;
    }
    node_free(n->next);
    free(n);
}

/* ============================================================
   NODE PRINT (debug)
   ============================================================ */
#ifdef LPP_DEBUG_AST
void node_print(Node *n, int indent) {
    if (!n) return;
    for (int i = 0; i < indent * 2; i++) putchar(' ');
    printf("[%s]", node_type_name(n->type));
    if (n->sval[0])  printf(" \"%s\"", n->sval);
    if (n->op[0])    printf(" op='%s'", n->op);
    if (n->type == NODE_NUMBER) printf(" %g", n->nval);
    if (n->type == NODE_BOOL)   printf(" %s", n->ival ? "true" : "false");
    printf("  (L%d)\n", n->line);
    if (n->cond)     { for(int i=0;i<(indent+1)*2;i++) putchar(' '); printf("cond:\n"); node_print(n->cond, indent+2); }
    if (n->left)     { for(int i=0;i<(indent+1)*2;i++) putchar(' '); printf("left:\n"); node_print(n->left, indent+2); }
    if (n->right)    { for(int i=0;i<(indent+1)*2;i++) putchar(' '); printf("right:\n"); node_print(n->right, indent+2); }
    if (n->args)     { for(int i=0;i<(indent+1)*2;i++) putchar(' '); printf("args:\n"); node_print(n->args, indent+2); }
    if (n->params)   { for(int i=0;i<(indent+1)*2;i++) putchar(' '); printf("params:\n"); node_print(n->params, indent+2); }
    if (n->body)     { for(int i=0;i<(indent+1)*2;i++) putchar(' '); printf("body:\n"); node_print(n->body, indent+2); }
    if (n->elsebody) { for(int i=0;i<(indent+1)*2;i++) putchar(' '); printf("else:\n"); node_print(n->elsebody, indent+2); }
    if (n->cases)    { for(int i=0;i<(indent+1)*2;i++) putchar(' '); printf("cases:\n"); node_print(n->cases, indent+2); }
    if (n->next) node_print(n->next, indent);
}
#endif /* LPP_DEBUG_AST */

/* ============================================================
   PARSER HELPERS
   ============================================================ */

#ifndef P_OPEN_MAX
#define P_OPEN_MAX 32     /* constructs tracked for "never closed" and for recovery */
#endif

/* Record a diagnostic. Every one goes to the bounded sink; the FIRST also
** becomes the text parser_get_error() returns (format unchanged: head
** line, the source line, a caret). The rendering lives in diag.c. */
static void p_emit(Parser *p, const LppDiag *d) {
    if (!p->diags) p->diags = lpp_sink_new(64);
    lpp_sink_emit(p->diags, d);               /* full or out of memory: counted, never fatal */
    p->panic = 1;                             /* unwind to the nearest recovery point, or to the top */
    /* How many constructs this error is inside of. A wrapper records the construct its
    ** first token would open BEFORE it knows the token fits (an expression that meets a
    ** `do` or a `while` pushes it, then fails without consuming it): an entry whose
    ** opener is the very token the error is at never started, so it does not count. */
    {
        int n = p->open_n;
        while (n > 0 && n <= P_OPEN_MAX && p->cur && p->open[n - 1].off == p->cur->off) n--;
        p->err_open_n = n;
    }
    p->last_err_off = (int)d->span.off;
    if (!p->error) {
        p->error = 1;
        lpp_diag_render_legacy(d, p->lexer ? p->lexer->src : NULL,
                               p->errmsg, sizeof p->errmsg);
    }
}

static void p_error_rel(Parser *p, int code, const char *msg, const POpen *rel);
static void p_error(Parser *p, int code, const char *msg) { p_error_rel(p, code, msg, NULL); }

static void p_error_rel(Parser *p, int code, const char *msg, const POpen *rel) {
    if (p->panic) return;                     /* the first error of a stretch is the root cause, later ones are echoes */

    LppDiag d;
    lpp_diag_init(&d, code, LPP_SEV_ERROR, LPP_LVL_AST);
    lpp_diag_set_msg(&d, "%s (got '%s')", msg, p->cur ? p->cur->value : "?");
    if (p->cur) {                             /* the span is the offending token */
        d.span.off      = (unsigned)p->cur->off;
        d.span.end_off  = (unsigned)p->cur->end_off;
        d.span.line     = p->cur->line;
        d.span.col      = p->cur->col;
        d.span.end_line = p->cur->end_line;
        d.span.end_col  = p->cur->end_col;
    }
    if (rel) {                                /* the construct this closer was missing for */
        d.has_related = 1;
        d.related_span.off      = (unsigned)rel->off;
        d.related_span.end_off  = (unsigned)rel->end_off;
        d.related_span.line     = rel->line;
        d.related_span.col      = rel->col;
        d.related_span.end_line = rel->end_line;
        d.related_span.end_col  = rel->end_col;
        snprintf(d.related, sizeof d.related, "this '%s' is never closed",
                 token_name((TokenType)rel->tok));
    }
    /* With recovery, an error at or before the last one is the same mistake seen
    ** again (a closer that was left in place, a token that was not consumed). */
    if (p->recover && p->recoveries > 0 && (int)d.span.off <= p->last_err_off) return;
    p_emit(p, &d);
}

/* Lexer errors (unterminated or over-long literal, stray byte, ...) used
** to be recorded and then never read by anything, so malformed input was
** accepted or mis-lexed without a word. Every token fetch now checks. */
static void p_lex_check(Parser *p) {
    if (p->panic || !p->lexer || !lexer_has_error(p->lexer)) return;
    const LppDiag *ld = lexer_diag(p->lexer);
    int is_string = ld->code == LPP_E_UNTERMINATED_STRING || ld->code == LPP_E_STRING_TOO_LONG;
    if (p->recover && p->quote_error && is_string && ld->span.line <= p->quote_err_end_line) {
        /* One quote too many or too few shifts the pairing of the quotes after it: the
        ** closing quote of the string that was reported becomes the opening quote of the
        ** next, which starts on the very line where the last one ended. That string
        ** error is the same mistake seen again; a string error on a LATER line is its
        ** own and is reported. */
        lexer_clear_error(p->lexer);
        return;
    }
    if (is_string) { p->quote_error = 1; p->quote_err_end_line = ld->span.end_line; }
    p_emit(p, ld);
    if (p->recover) lexer_clear_error(p->lexer);   /* so a later lexer error is recorded too */
}

/* ---- unclosed constructs ------------------------------------------
** "expected 'end'" is noticed at end of file, which is useless to someone
** whose `if` is forty lines up. The parser therefore remembers the token
** that opened each construct and bracket until it closes, and a missing
** closer carries that token as the diagnostic's related span.
**   brackets: tracked from the tokens themselves, in p_advance();
**   `if`/`while`/`for`/`func`/...: tracked by SPAN_WRAP, which already
**   sees the first token of every construct and when it ends.
** Both stacks are fixed-size: past the limit nothing more is recorded
** (and nothing is mis-popped), the error is still reported. */
#ifndef P_OPEN_MAX
#define P_OPEN_MAX 32
#endif
#define P_BR_MAX   64

static void popen_fill(POpen *o, const Token *t) {
    o->tok = (int)t->type;   o->off = t->off;   o->end_off = t->end_off;
    o->line = t->line;       o->col = t->col;
    o->end_line = t->end_line;  o->end_col = t->end_col;
    o->closed = 0;
}

static void br_push(Parser *p, const Token *t) {
    if (p->br_n < P_BR_MAX) popen_fill(&p->br[p->br_n], t);
    p->br_n++;
}

static void br_pop(Parser *p, TokenType closer) {
    if (p->br_n <= 0) return;
    if (p->br_n > P_BR_MAX) { p->br_n--; return; }        /* beyond what is recorded: stay balanced */
    TokenType want = closer == TK_RPAREN ? TK_LPAREN : closer == TK_RBRACKET ? TK_LBRACKET : TK_LBRACE;
    if ((TokenType)p->br[p->br_n - 1].tok == want) p->br_n--;
}

static void p_advance(Parser *p) {
    if (p->cur) {
        if (p->cur->type == TK_LPAREN || p->cur->type == TK_LBRACKET || p->cur->type == TK_LBRACE)
            br_push(p, p->cur);
        else if (p->cur->type == TK_RPAREN || p->cur->type == TK_RBRACKET || p->cur->type == TK_RBRACE)
            br_pop(p, p->cur->type);
        if (!p->skipping && (p->cur->type == TK_END || p->cur->type == TK_UNTIL)) {
            /* a closer consumed by the parse itself ends the innermost construct still
            ** waiting for one (constructs close last-opened first) */
            for (int i = (p->open_n < P_OPEN_MAX ? p->open_n : P_OPEN_MAX) - 1; i >= 0; i--)
                if (!p->open[i].closed) { p->open[i].closed = 1; break; }
        }
        p->last_end_off  = p->cur->end_off;   /* closes the spans of nodes built so far */
        p->last_end_line = p->cur->end_line;
        p->last_end_col  = p->cur->end_col;
        token_free(p->cur);
    }
    p->cur = p->pk;
    p->pk  = lexer_next(p->lexer);
    p_lex_check(p);
}

static int p_check(Parser *p, TokenType t) {
    return p->cur && p->cur->type == t;
}

static int p_peek_is(Parser *p, TokenType t) {
    return p->pk && p->pk->type == t;
}

static int p_match(Parser *p, TokenType t) {
    if (p_check(p, t)) { p_advance(p); return 1; }
    return 0;
}

/* The construct a missing closer belongs to, or NULL when unknown. */
static const POpen *p_unclosed_for(Parser *p, TokenType closer) {
    if (closer == TK_END || closer == TK_UNTIL) {
        if (p->open_n <= 0 || p->open_n > P_OPEN_MAX) return NULL;
        const POpen *o = &p->open[p->open_n - 1];
        return ((closer == TK_UNTIL) == ((TokenType)o->tok == TK_REPEAT)) ? o : NULL;
    }
    TokenType want = closer == TK_RPAREN ? TK_LPAREN : closer == TK_RBRACKET ? TK_LBRACKET
                   : closer == TK_RBRACE ? TK_LBRACE : TK_EOF;
    if (want == TK_EOF || p->br_n <= 0 || p->br_n > P_BR_MAX) return NULL;
    const POpen *o = &p->br[p->br_n - 1];
    return ((TokenType)o->tok == want) ? o : NULL;
}

static int p_expect(Parser *p, TokenType t) {
    if (p_check(p, t)) { p_advance(p); return 1; }
    char msg[128];
    snprintf(msg, 128, "expected '%s'", token_name(t));
    p_error_rel(p, LPP_E_EXPECTED_TOKEN, msg, p_unclosed_for(p, t));
    return 0;
}

static int p_at_end(Parser *p) {
    return !p->cur || p->cur->type == TK_EOF;
}

static int p_is_block_end(Parser *p) {
    if (!p->cur) return 1;
    TokenType t = p->cur->type;
    /* NOTE: TK_DEFAULT is NOT a block terminator here — p_stmt_match()
    ** consumes it directly as the default-case marker (see the CASE
    ** loop below), the same way it consumes TK_CASE. Treating it as a
    ** generic block-end token here would also break 'default' used as
    ** an ordinary identifier (e.g. func getOrDefault(key, default)). */
    return t == TK_EOF   || t == TK_END    || t == TK_ELSE  ||
           t == TK_ELSEIF|| t == TK_UNTIL  || t == TK_CASE;
}

/* forward declarations */
static Node *p_stmt  (Parser *p);
static Node *p_expr  (Parser *p);
static Node *p_block (Parser *p);

/* ---- node spans ---------------------------------------------------
** A node's span runs from the first token of the construct to the last
** token the parser consumed to build it. Closing a span is done in a few
** places only, so no node kind has to remember it:
**   span_end(p, n)   n ends at the last consumed token;
**   SPAN_WRAP(f)     wraps a Node-returning parse function so its result
**                    gets [first token f looked at, last token f consumed].
** A span is closed once. A node an inner construct already closed (the
** contents of a parenthesised expression) keeps its own. Functions that
** return a LIST of nodes (arglist, paramlist, block, ...) are not wrapped:
** each element closes itself, the head must not swallow the whole list. */
static void span_end(Parser *p, Node *n) {
    if (!n || n->end_line) return;
    n->end_off  = p->last_end_off;
    n->end_line = p->last_end_line;
    n->end_col  = p->last_end_col;
}

/* Records the construct a wrapped function starts, when its first token
** is one that is closed by END / UNTIL. Two wrappers that see the same
** token (p_stmt and p_stmt_if) record it once. */
static int p_open_push(Parser *p) {
    Token *t = p->cur;
    if (!t) return 0;
    switch (t->type) {
        case TK_IF: case TK_WHILE: case TK_FOR: case TK_FUNC: case TK_CLASS:
        case TK_ENUM: case TK_MATCH: case TK_ON: case TK_ONCE: case TK_DO:
        case TK_REPEAT: case TK_ASYNC: case TK_INLINE:
            break;
        default:
            return 0;
    }
    if (p->open_n > 0 && p->open_n <= P_OPEN_MAX && p->open[p->open_n - 1].off == t->off)
        return 0;
    if (p->open_n < P_OPEN_MAX) popen_fill(&p->open[p->open_n], t);
    p->open_n++;
    return 1;
}

#define SPAN_WRAP(name)                                                  \
    static Node *name##_raw(Parser *p);                                  \
    static Node *name(Parser *p) {                                       \
        int so     = p->cur ? p->cur->off : 0;                           \
        int pushed = p_open_push(p);                                     \
        Node *n    = name##_raw(p);                                      \
        if (pushed) p->open_n--;                                         \
        if (n && !n->end_line) { n->off = so; span_end(p, n); }          \
        return n;                                                        \
    }                                                                    \
    static Node *name##_raw(Parser *p)

/* A block's span covers its statements; an empty block is an empty span at
** the token that ends it. */
static void span_block(Parser *p, Node *blk, Node *first, Node *last) {
    if (first && last && first->end_line && last->end_line) {
        blk->off      = first->off;
        blk->end_off  = last->end_off;
        blk->end_line = last->end_line;
        blk->end_col  = last->end_col;
    } else if (!first && p->cur) {
        blk->off = blk->end_off = p->cur->off;
        blk->end_line = p->cur->line;
        blk->end_col  = p->cur->col;
    }
}

/* Nodes parsed from a COPY of the text (f-string interpolations) have
** offsets relative to that copy: they mean nothing in the file, so they
** are cleared and report "no span" instead of a wrong one. */
static void span_clear(Node *n) {
    for (; n; n = n->next) {
        n->off = n->end_off = n->end_line = n->end_col = 0;
        span_clear(n->left);   span_clear(n->right);  span_clear(n->cond);
        span_clear(n->body);   span_clear(n->elsebody);
        span_clear(n->args);   span_clear(n->params); span_clear(n->cases);
        span_clear(n->init);   span_clear(n->step);
        for (FStringSegment *sg = n->fsegs; sg; sg = sg->next) span_clear(sg->expr);
    }
}

/* ============================================================
   PARSE ARGUMENT LIST  ( expr, expr, ... )
   ============================================================ */
static Node *p_arglist(Parser *p) {
    p_expect(p, TK_LPAREN);
    Node *first = NULL, *last = NULL;
    while (!p_check(p, TK_RPAREN) && !p_at_end(p)) {
        Node *a = p_expr(p);
        if (!first) first = a; else last->next = a;
        last = a;
        if (!p_match(p, TK_COMMA)) break;
    }
    p_expect(p, TK_RPAREN);
    return first;
}

/* ============================================================
   PARSE PARAMETER LIST  ( name, name, ... )
   ============================================================ */
static void p_mangle_reserved(char *sval) {
    static const char *lua_reserved[] = {
        "repeat","until","goto","then","do","end",
        "local","in","not","and","or",NULL
    };
    for (int i = 0; lua_reserved[i]; i++) {
        if (strcmp(sval, lua_reserved[i]) == 0) {
            char tmp[520];   /* "_lpp_" + up to 511 name bytes + NUL */
            snprintf(tmp, sizeof(tmp), "_lpp_%s", sval);
            lpp_copy(sval, 512, tmp);
            return;
        }
    }
}

static Node *p_paramlist(Parser *p) {
    p_expect(p, TK_LPAREN);
    Node *first = NULL, *last = NULL;
    while (!p_check(p, TK_RPAREN) && !p_at_end(p)) {
        if (p_check(p, TK_DOTS)) {
            Node *va = nd(NODE_VARARG, p->cur);
            p_advance(p);
            span_end(p, va);
            if (!first) first = va; else last->next = va;
            last = va;
            break;
        }
        /* Accept any token as param name — keywords like 'default', 'repeat',
        ** 'in', 'local' etc. can be valid Lua++ parameter identifiers. */
        Node *param = nd(NODE_NAME, p->cur);
        lpp_copy(param->sval, 512, p->cur->value);
        p_mangle_reserved(param->sval);  /* avoid Lua reserved word conflicts */
        p_advance(p);
        span_end(p, param);
        if (!first) first = param; else last->next = param;
        last = param;
        if (!p_match(p, TK_COMMA)) break;
    }
    p_expect(p, TK_RPAREN);
    return first;
}

/* ---- recovery -----------------------------------------------------
** With recovery on (lppdb sets it; lua++ never does) an error no longer
** ends the parse: the statement that failed is abandoned, tokens are
** skipped to the next place a statement can start, and parsing resumes, so
** one run reports every mistake instead of only the first. Errors raised
** while unwinding are echoes of the root cause and stay silent (`panic`).
** With recovery off none of this runs, `panic` never clears, and the
** behavior is what it always was: the first error ends the parse. */
#define P_RECOVER_MAX 49            /* statements abandoned per parse: at most 50 diagnostics */

static int p_starts_statement(TokenType t) {
    switch (t) {
        case TK_PRINT: case TK_VAR: case TK_LOCAL: case TK_CONST: case TK_IF:
        case TK_WHILE: case TK_REPEAT: case TK_FOR: case TK_CLASS: case TK_ENUM:
        case TK_MATCH: case TK_ON: case TK_ONCE: case TK_EMIT: case TK_RETURN:
        case TK_STATIC: case TK_ASYNC: case TK_INLINE: case TK_FUNC: case TK_BREAK:
        case TK_CONTINUE: case TK_GOTO: case TK_DOUBLECOLON: case TK_DO:
        case TK_REQUIRE: case TK_IMPORT: case TK_NAME: case TK_LPAREN:
            return 1;
        default:
            return 0;
    }
}

/* Where a skipped stretch of tokens stops: the end of the file; a token that
** closes the enclosing block (that block consumes it); or a token that can
** start a statement and is the first on its line. */
static int p_closer_is_valid(Parser *p) {
    if (p->open_n <= 0 || p->open_n > P_OPEN_MAX) return p->open_n > 0;   /* deeper than recorded: assume yes */
    TokenType want = (TokenType)p->open[p->open_n - 1].tok, t = p->cur->type;
    if (want == TK_REPEAT) return t == TK_UNTIL;
    if (want == TK_IF)     return t == TK_END || t == TK_ELSE || t == TK_ELSEIF;
    if (want == TK_MATCH)  return t == TK_END || t == TK_CASE;
    return t == TK_END;
}

/* A block-end token that the innermost open construct would not accept (a `case`
** in an expression, any closer at the top level) is junk: the skip goes over it. */
static int p_at_resume_point(Parser *p) {
    if (p_at_end(p)) return 1;
    if (p_is_block_end(p)) return p_closer_is_valid(p);
    return p->cur->line > p->last_end_line && p_starts_statement(p->cur->type);
}

/* Keywords that open a construct closed by END. (`do` is not here: in
** `while ... do` and `for ... do` it belongs to the header; `async` and
** `inline` only precede `func`.) */
static int p_opens_construct(TokenType t) {
    switch (t) {
        case TK_IF: case TK_WHILE: case TK_FOR: case TK_FUNC: case TK_CLASS:
        case TK_ENUM: case TK_MATCH: case TK_ON: case TK_ONCE: case TK_REPEAT:
            return 1;
        default:
            return 0;
    }
}

/* An error inside a construct that is closed by END (its header, a missing
** `then`, a bad parameter list, ...) abandons the whole construct. Skipping
** only to the next statement would leave its END behind as a stray closer,
** an echo of the real mistake, so skip to the closers of the `levels`
** constructs that were open at the error, counting the openers met on the
** way. */
static void p_skip_constructs(Parser *p, int levels) {
    if (levels > 64) levels = 64;
    for (; levels > 0; levels--) {
        int nest = 0;
        for (;;) {
            if (p_at_end(p)) return;
            TokenType t = p->cur->type;
            p_advance(p);
            if (t == TK_END || t == TK_UNTIL) { if (nest == 0) break; nest--; }
            else if (p_opens_construct(t)) nest++;
        }
    }
}

/* The statement that began at byte `off0`, with `d0` constructs open, failed.
** Skip ahead and clear the panic. Returns 1 if parsing goes on, 0 if it must
** end (too many errors already). It consumes at least one token unless the
** file is over, so a loop around it cannot spin. */
static int p_recover(Parser *p, int off0, int br0, int d0) {
    for (;;) {
        if (p->recoveries >= P_RECOVER_MAX) return 0;
        p->recoveries++;
        if (p->br_n > br0) p->br_n = br0;            /* brackets the abandoned statement left open */
        int levels = 0;                              /* constructs the error was inside of that still need their closer */
        for (int i = d0; i < p->err_open_n; i++)
            if (i >= P_OPEN_MAX || !p->open[i].closed) levels++;
        p->skipping = 1;
        if (levels > 0) {
            p_skip_constructs(p, levels);            /* drop the construct(s), up to and including their closers */
        } else {
            /* Skip to a place a statement can start. A construct opened INSIDE
            ** the skipped stretch (`P/RINT IF a THEN b ELSE c END`) takes its own
            ** ELSE and END with it: they are not closers of the enclosing block,
            ** and stopping at them would report them as stray. */
            int nest = 0;
            if (p->cur && p->cur->off == off0 && !p_at_end(p)) {
                if (p_opens_construct(p->cur->type)) nest++;
                p_advance(p);
            }
            while (!p_at_end(p) && (nest > 0 || !p_at_resume_point(p))) {
                TokenType t = p->cur->type;
                p_advance(p);
                if (p_opens_construct(t)) nest++;
                else if ((t == TK_END || t == TK_UNTIL) && nest > 0) nest--;
            }
        }
        p->skipping = 0;
        p->panic = 0;
        p_lex_check(p);                              /* a lexer error found while skipping is reported now */
        if (!p->panic) return 1;
        off0 = -1;                                   /* that report was one more error: recover again */
    }
}

/* ============================================================
   PARSE BLOCK — sequence of statements
   ============================================================ */
static Node *p_block(Parser *p) {
    Node *blk  = node_new(NODE_BLOCK, p->cur ? p->cur->line : 0, 0);
    Node *first = NULL, *last = NULL;
    while (!p_is_block_end(p) && !p->panic) {
        int off0 = p->cur ? p->cur->off : -1;
        int br0  = p->br_n;
        int d0   = p->open_n;
        Node *s = p_stmt(p);
        if (!s) {
            if (p->panic) {
                if (p->recover && p_recover(p, off0, br0, d0)) continue;
                break;
            }
            /* No node and no error: an empty statement (`;`). It used to END
            ** the block, silently dropping everything after it (B-037). Tokens
            ** were consumed, so go on. */
            if (p->cur && p->cur->off != off0) continue;
            break;
        }
        /* Sever any stale ->next pointer before linking into block chain.
        ** p_stmt may leave ->next set from a previous parse pass which
        ** would cause the block chain to bleed into unrelated nodes. */
        s->next = NULL;
        if (!first) first = s; else last->next = s;
        last = s;
        if (p->panic) {
            if (p->recover && p_recover(p, off0, br0, d0)) continue;
            break;
        }
        /* optional semicolon */
        p_match(p, TK_SEMICOLON);
    }
    if (last) last->next = NULL;
    blk->body = first;
    span_block(p, blk, first, last);
    return blk;
}

/* ============================================================
   PARSE F-STRING SEGMENTS
   splits  "hello {name} world"  into text+expr segments
   ============================================================ */
static FStringSegment *p_fstring_segs(Parser *p, Node *fnode) {
    const char *raw = fnode->sval;
    int len = (int)strlen(raw);
    FStringSegment *first = NULL, *last = NULL;
    char buf[1024];
    int  bi = 0;
    int  i  = 0;

    while (i < len) {
        if (raw[i] == '{') {
            /* flush text segment */
            if (bi > 0) {
                buf[bi] = '\0';
                FStringSegment *seg = calloc(1, sizeof(FStringSegment));
                seg->is_expr = 0;
                lpp_copy(seg->text, 512, buf);
                if (!first) first = seg; else last->next = seg;
                last = seg;
                bi = 0;
            }
            /* collect expression string */
            i++;
            char exprbuf[512];
            int  ei = 0;
            int  depth = 1;
            while (i < len && depth > 0) {
                if (raw[i] == '{') depth++;
                else if (raw[i] == '}') { depth--; if (depth == 0) { i++; break; } }
                exprbuf[ei++] = raw[i++];
            }
            exprbuf[ei] = '\0';
            /* parse expression inside {} */
            FStringSegment *seg = calloc(1, sizeof(FStringSegment));
            seg->is_expr = 1;
            lpp_copy(seg->text, 512, exprbuf);
            Parser *sub = parser_new(exprbuf);
            seg->expr   = p_expr(sub);
            span_clear(seg->expr);   /* parsed from a copy: its offsets mean nothing here */
            parser_free(sub);
            if (!first) first = seg; else last->next = seg;
            last = seg;
        } else {
            buf[bi++] = raw[i++];
        }
    }
    /* flush trailing text */
    if (bi > 0) {
        buf[bi] = '\0';
        FStringSegment *seg = calloc(1, sizeof(FStringSegment));
        seg->is_expr = 0;
        lpp_copy(seg->text, 512, buf);
        if (!first) first = seg; else last->next = seg;
    }
    (void)p;
    return first;
}

/* ============================================================
   PRIMARY EXPRESSION
   ============================================================ */
SPAN_WRAP(p_primary) {
    if (!p->cur) return NULL;
    Token *tok = p->cur;

    /* nil */
    if (p_check(p, TK_NIL)) {
        Node *n = nd(NODE_NIL, tok); p_advance(p); return n;
    }
    /* true / false */
    if (p_check(p, TK_TRUE) || p_check(p, TK_FALSE)) {
        Node *n  = nd(NODE_BOOL, tok);
        n->ival  = (tok->type == TK_TRUE) ? 1 : 0;
        p_advance(p); return n;
    }
    /* number */
    if (p_check(p, TK_NUMBER)) {
        Node *n  = nd(NODE_NUMBER, tok);
        n->nval  = atof(tok->value);
        lpp_copy(n->sval, 512, tok->value);
        p_advance(p); return n;
    }
    /* string */
    if (p_check(p, TK_STRING)) {
        Node *n = nd(NODE_STRING, tok);
        lpp_copy(n->sval, 512, tok->value);
        p_advance(p); return n;
    }
    /* f-string */
    if (p_check(p, TK_FSTRING)) {
        Node *n = nd(NODE_FSTRING, tok);
        lpp_copy(n->sval, 512, tok->value);
        p_advance(p);
        n->fsegs = p_fstring_segs(p, n);
        return n;
    }
    /* vararg */
    if (p_check(p, TK_DOTS)) {
        Node *n = nd(NODE_VARARG, tok); p_advance(p); return n;
    }
    /* self */
    if (p_check(p, TK_SELF)) {
        Node *n = nd(NODE_SELF, tok);
        lpp_copy(n->sval, 512, "self");
        p_advance(p); return n;
    }
    /* super */
    if (p_check(p, TK_SUPER)) {
        Node *n = nd(NODE_SUPER, tok);
        lpp_copy(n->sval, 512, "super");
        p_advance(p); return n;
    }
    /* Array(...) */
    if (p_check(p, TK_ARRAY)) {
        Node *n = nd(NODE_ARRAY_NEW, tok);
        p_advance(p);
        if (p_check(p, TK_LPAREN)) {
            n->args = p_arglist(p);
        }
        return n;
    }
    /* require("...") */
    if (p_check(p, TK_REQUIRE)) {
        Node *n = nd(NODE_REQUIRE, tok);
        p_advance(p);
        if (p_check(p, TK_LPAREN)) {
            p_advance(p);
            if (p_check(p, TK_STRING)) {
                lpp_copy(n->sval, 512, p->cur->value);
                p_advance(p);
            }
            p_expect(p, TK_RPAREN);
        }
        return n;
    }
    /* new Class(...) */
    if (p_check(p, TK_NEW)) {
        Node *n = nd(NODE_NEW, tok);
        p_advance(p);
        if (p->cur) { lpp_copy(n->sval, 512, p->cur->value); p_advance(p); }
        if (p_check(p, TK_LPAREN)) n->args = p_arglist(p);
        return n;
    }
    /* await expr */
    if (p_check(p, TK_AWAIT)) {
        Node *n = nd(NODE_AWAIT, tok);
        p_advance(p);
        n->left = p_expr(p);
        return n;
    }
    /* table constructor { } */
    if (p_check(p, TK_LBRACE)) {
        Node *n = nd(NODE_TABLE, tok);
        p_advance(p);
        Node *first = NULL, *last = NULL;
        /* `&& !p->panic` is not decoration: on a token that cannot start an
        ** expression (`{ 1, 2 in(t)`, a `var` where the `}` should be) p_expr()
        ** reports the error WITHOUT consuming anything, and this loop used to
        ** go round forever allocating one field node per turn until the
        ** machine ran out of memory. Found by mutation testing: 16 of
        ** 2500 seeded mutants did exactly that. */
        while (!p_check(p, TK_RBRACE) && !p_at_end(p) && !p->panic) {
            Node *field = nd(NODE_TABLE_FIELD, p->cur);
            /* key = value  OR  value
            ** Accept ANY token as key when next is '=' — handles keywords
            ** like  repeat=false, then=0, do=1  in table literals. */
            if (p_peek_is(p, TK_ASSIGN) && !p_check(p, TK_LBRACKET)) {
                lpp_copy(field->sval, 512, p->cur->value);
                p_advance(p); /* key */
                p_advance(p); /* = */
                field->left = p_expr(p);
            } else if (p_check(p, TK_LBRACKET)) {
                p_advance(p);
                field->left = p_expr(p);
                p_expect(p, TK_RBRACKET);
                p_expect(p, TK_ASSIGN);
                field->right = p_expr(p);
            } else {
                field->left = p_expr(p);
            }
            span_end(p, field);
            if (!first) first = field; else last->next = field;
            last = field;
            if (!p_match(p, TK_COMMA)) p_match(p, TK_SEMICOLON);
        }
        p_expect(p, TK_RBRACE);
        n->body = first;
        return n;
    }
    /* IF used as expression:  IF cond THEN val ELSE val END */
    if (p_check(p, TK_IF)) {
        Token *iftok = p->cur;
        /* nd() must run before p_advance() frees iftok — see p_unary(). */
        Node *tern = nd(NODE_TERNARY, iftok);
        p_advance(p);                    /* consume IF   */
        tern->cond  = p_expr(p);         /* condition    */
        p_expect(p, TK_THEN);            /* THEN         */
        tern->left  = p_expr(p);         /* true value   */
        p_expect(p, TK_ELSE);            /* ELSE         */
        tern->right = p_expr(p);         /* false value  */
        p_expect(p, TK_END);             /* END          */
        return tern;
    }

    /* (expr) — grouped */
    if (p_check(p, TK_LPAREN)) {
        p_advance(p);
        Node *inner = p_expr(p);
        /* ("string")PRINT — flexible postfix-print syntax. Only when PRINT is on
        ** the same line as the ')'. Without that check ANY grouped expression
        ** followed by a PRINT statement on the next line was swallowed:
        **     var h = (a*a + b*b)
        **     PRINT h
        ** compiled to `local h = nil` and dropped the PRINT (it is also why
        ** `c ? (a) : (b)` followed by a PRINT lost that PRINT). */
        if (p_check(p, TK_RPAREN) && p_peek_is(p, TK_PRINT) &&
            p->cur->line == p->pk->line) {
            p_advance(p); /* ) */
            Node *pr = nd(NODE_PRINT, p->cur);
            p_advance(p); /* PRINT */
            pr->left = inner;
            return pr;
        }
        p_expect(p, TK_RPAREN);
        return inner;
    }
    /* func / inline func expression */
    if (p_check(p, TK_FUNC) || p_check(p, TK_INLINE)) {
        int is_inline = p_check(p, TK_INLINE);
        Node *n = nd(NODE_FUNC_DEF, tok);
        n->is_inline = is_inline;
        if (is_inline) p_advance(p);
        p_advance(p); /* func */
        /* anonymous func has no name */
        if (p_check(p, TK_NAME)) {
            lpp_copy(n->sval, 512, p->cur->value);
            p_advance(p);
        }
        n->params = p_paramlist(p);
        p->in_func++;
        n->body = p_block(p);
        p->in_func--;
        p_expect(p, TK_END);
        return n;
    }
    /* name — identifier, field access, call, method call */
    if (p_check(p, TK_NAME) || p_check(p, TK_PRINT)) {
        Node *n = nd(NODE_NAME, tok);
        lpp_copy(n->sval, 512, tok->value);
        p_advance(p);
        return n;
    }

    /*
    ** Keyword used as an ordinary identifier reference — e.g. `return
    ** default` inside `func getOrDefault(key, default)`, or a bare
    ** `on`/`emit`/`once` used as a plain variable rather than an
    ** event-system method call.
    **
    ** This must be an explicit allow-list, NOT a "does the token text
    ** start with a letter" check. A previous version of this fallback
    ** used exactly that broad check and it silently swallowed
    ** statement-starting keywords too — most seriously `var` itself:
    **   var x = 1 +
    **   var y = 2
    ** parsed as `local x = (1 + var)` followed by `y = 2` (no
    ** `local`), because `var` "starts with a letter" and the parser
    ** happily consumed the *second* statement's `var` keyword as a
    ** bare identifier operand of the first statement's `+`. That
    ** produced a plausible-looking but completely wrong program with
    ** no parse error at all — exactly the failure mode this allow-
    ** list exists to prevent.
    **
    ** Only add a token type here after confirming (a) it's not a
    ** token that ever legitimately starts a new statement or a
    ** literal (`true`/`false`/`nil` are handled earlier in this
    ** function, never reach here), and (b) there's a real, tested use
    ** case — see tests/unit/test_parser.c's
    ** parser_reserved_word_default_usable_as_param_name and
    ** tests/golden/cases/10_reserved_words_as_identifiers.lpp.
    */
    if (tok) {
        switch (tok->type) {
            case TK_DEFAULT:
            case TK_ON:
            case TK_EMIT:
            case TK_ONCE:
            case TK_REPEAT:
            case TK_UNTIL:
            case TK_LOCAL:
            case TK_STATIC:
            case TK_TYPE: {
                Node *n = nd(NODE_NAME, tok);
                lpp_copy(n->sval, 512, tok->value);
                p_advance(p);
                return n;
            }
            default:
                break;
        }
    }
    /*
    ** Genuinely unexpected token in expression position — e.g. a
    ** missing right-hand operand (`var x = 1 +` followed by a new
    ** statement), or a statement-starting keyword like `var`/`if`/
    ** `for` appearing where an expression was expected.
    **
    ** This must report a real parse error and must NOT advance past
    ** the token. A previous version of this fallback did
    ** `p_advance(p); return nd(NODE_NIL, tok);` here — which let
    ** parsing continue "successfully" past a missing operand by
    ** silently treating it as `nil`, and in doing so *consumed* the
    ** unexpected token even when it was actually the start of the
    ** next statement. For `var x = 1 +\nvar y = 2`, that meant the
    ** second statement's `var` keyword got silently eaten while
    ** parsing the first statement's broken expression, leaving `y = 2`
    ** to parse as a bare global assignment instead of `local y = 2`
    ** — a second, independent statement corrupted by a error in the
    ** first, with no parse error reported at all.
    **
    ** Not advancing here is safe: p_block() and the MATCH case-list
    ** loop both check `!p->panic` as their loop condition, so setting
    ** p->panic is sufficient to unwind parsing cleanly without an
    ** infinite loop, even though the current token is left unconsumed.
    */
    if (tok && tok->type == TK_COLON)
        p_error(p, LPP_E_UNEXPECTED_COLON, "unexpected ':' (a method call is written obj:name() with no space after the colon; a spaced ':' only separates a ternary's branches: c ? a : b)");
    else
        p_error(p, LPP_E_EXPECTED_EXPR, "expected expression");
    return nd(NODE_NIL, tok);
}

/* ============================================================
   POSTFIX: field access, index, call, method call, null safety
   ============================================================ */
SPAN_WRAP(p_postfix) {
    int start_off = p->cur ? p->cur->off : 0;   /* first token of the whole chain, `(` included */
    Node *base = p_primary(p);
    if (!base) return NULL;

    while (!p_at_end(p)) {

        /* obj.field  or  obj?.field */
        if (p_check(p, TK_DOT) || p_check(p, TK_SAFE_NAV)) {
            int safe = p_check(p, TK_SAFE_NAV);
            p_advance(p);
            if (!p->cur) break;
            Node *acc = nd(safe ? NODE_SAFE_NAV : NODE_FIELD, p->cur);
            lpp_copy(acc->sval, 512, p->cur->value);
            acc->left = base;
            acc->off  = start_off;
            p_advance(p);
            span_end(p, acc);
            /* method call  obj.method(...) -- dot call uses field access semantics */
            if (p_check(p, TK_LPAREN)) {
                Node *call = nd(NODE_METHOD_CALL, p->cur);
                lpp_copy(call->sval, 512, acc->sval);
                call->left = base;
                call->args = p_arglist(p);
                call->ival = 1; /* 1 = dot-call: emit as obj.field(args) */
                call->off  = start_off;
                span_end(p, call);
                base = call;
            } else {
                base = acc;
            }
            continue;
        }

        /* obj:method(...)  — only if next token after ':' looks like an identifier.
        ** We must allow keyword-identifiers like :on :once :emit :off :new etc.
        **
        ** A ':' is a method-call separator only when it TOUCHES the name that
        ** follows it (`obj:name`). A ':' followed by whitespace is the
        ** ternary's else-separator (`c ? a : b`) and is never a method call.
        ** The parser used to read the `a : b` in `c ? a : b` as the
        ** call `a:b(...)`, so `c ? a : b`, `c ? o.x : o.y`, `c ? f(1) : g(2)`
        ** and the chain `c ? 1 : d ? 2 : 3` were all parse errors.
        **
        ** Whitespace BEFORE the ':' is deliberately still allowed, so a fluent
        ** chain with one call per line (`obj\n  :a()\n  :b()`) keeps working
        ** -- requiring the ':' to touch both neighbours would break it. The
        ** one ternary spelling this cannot express is `c ? a :b` (space before
        ** the ':', none after); write `c ? a : b`. */
        if (p_check(p, TK_COLON) && p->pk && !p->pk->space_before && (
               p_peek_is(p, TK_NAME)  ||
               p_peek_is(p, TK_ON)   ||
               p_peek_is(p, TK_ONCE) ||
               p_peek_is(p, TK_EMIT) ||
               p_peek_is(p, TK_NEW)  ||
               p_peek_is(p, TK_END)  ||
               p_peek_is(p, TK_REQUIRE) )) {
            p_advance(p);   /* ':' -- cur is now the method name */
            /* A method name with no '(' after it is an error either way (Lua++
            ** has no `obj:name` without arguments). The likeliest cause is a
            ** ternary written without a space after its ':' (`c ? a:b`), so say
            ** so here, while cur still points at the name -- reported from
            ** p_arglist() it would blame whatever token comes next, often the
            ** first token of the NEXT statement. */
            if (p->cur && !p_peek_is(p, TK_LPAREN))
                p_error(p, LPP_E_METHOD_NEEDS_PAREN, "expected '(' after method name (if this ':' is a ternary else-separator, put a space after it: c ? a : b)");
            Node *call = nd(NODE_METHOD_CALL, p->cur);
            if (p->cur) { lpp_copy(call->sval, 512, p->cur->value); p_advance(p); }
            call->left = base;
            call->args = p_arglist(p);
            call->off  = start_off;
            span_end(p, call);
            base = call;
            continue;
        }

        /* obj[key] */
        if (p_check(p, TK_LBRACKET)) {
            p_advance(p);
            Node *idx = nd(NODE_INDEX, p->cur);
            idx->left  = base;
            idx->right = p_expr(p);
            p_expect(p, TK_RBRACKET);
            idx->off = start_off;
            span_end(p, idx);
            base = idx;
            continue;
        }

        /* func call: name(...) -- but only when the '(' is on the same
        ** line as whatever it's calling. Without that check:
        **     var s = f
        **     (g)
        **     PRINT s
        ** parsed as `local s = f(g)` (Lua 5.1 itself rejects this
        ** exact ambiguity; Lua++ accepted it silently). Same "a newline
        ** ends the expression"
        ** principle as the `)PRINT` fix above, applied to the other
        ** direction: there, a newline stopped a *following* token
        ** from being swallowed into what came before; here, one stops
        ** a *preceding* name from reaching forward across it. When the
        ** line differs, falling through to `break` below returns
        ** `base` as-is, leaving `(g)` for the statement parser to pick
        ** up as its own statement (a bare grouped expression, silently
        ** discarded the same way `("x")` is -- see emit_stmt.c). */
        if (p_check(p, TK_LPAREN) && base->line == p->cur->line) {
            Node *call = nd(NODE_CALL, p->cur);
            lpp_copy(call->sval, 512, base->sval);
            call->left = base;
            call->args = p_arglist(p);
            call->off  = start_off;
            span_end(p, call);
            base = call;
            continue;
        }

        /* func call: name "string"  (no parens) */
        if (p_check(p, TK_STRING) &&
            base->type == NODE_NAME) {
            Node *call = nd(NODE_CALL, p->cur);
            lpp_copy(call->sval, 512, base->sval);
            call->left = base;
            Node *arg  = nd(NODE_STRING, p->cur);
            lpp_copy(arg->sval, 512, p->cur->value);
            p_advance(p);
            span_end(p, arg);
            call->args = arg;
            call->off  = start_off;
            span_end(p, call);
            base = call;
            continue;
        }

        /* null coalescing  expr ?? default */
        if (p_check(p, TK_NULL_COAL)) {
            p_advance(p);
            Node *nc = nd(NODE_NULL_COAL, p->cur);
            nc->left  = base;
            nc->right = p_expr(p);
            nc->off   = start_off;
            span_end(p, nc);
            base = nc;
            continue;
        }

        /* pipeline  expr |> func */
        if (p_check(p, TK_PIPE)) {
            p_advance(p);
            Node *pipe  = nd(NODE_PIPELINE, p->cur);
            pipe->left  = base;
            pipe->right = p_expr(p);
            pipe->off   = start_off;
            span_end(p, pipe);
            base = pipe;
            continue;
        }

        break;
    }
    return base;
}

/* ============================================================
   UNARY
   ============================================================ */
SPAN_WRAP(p_unary) {
    if (p_check(p, TK_MINUS) || p_check(p, TK_NOT) || p_check(p, TK_HASH)) {
        Token *tok = p->cur;
        char op[8];
        lpp_copy(op, 8, tok->value);
        /* nd() must run BEFORE p_advance(): p_advance() frees the
        ** token it moves away from, and nd() reads tok->line/tok->col.
        ** Building the node first was found live by ASAN as a
        ** heap-use-after-free (same class fixed in p_binary and the
        ** ternary in p_expr). */
        Node *n = nd(NODE_UNARY, tok);
        p_advance(p);
        lpp_copy(n->op, 8, op);
        n->left = p_unary(p);
        return n;
    }
    return p_postfix(p);
}

/* ============================================================
   BINARY EXPRESSIONS — precedence levels
   ============================================================ */
static Node *p_binary(Parser *p, int prec);

static int get_prec(TokenType t) {
    switch (t) {
        case TK_OR:          return 1;
        case TK_AND:         return 2;
        case TK_LT: case TK_GT: case TK_LE: case TK_GE:
        case TK_EQ: case TK_NEQ: return 3;
        case TK_CONCAT:      return 4;
        case TK_BLSHIFT: case TK_BRSHIFT: return 5;
        case TK_BOR:         return 6;
        case TK_BAND:        return 7;
        case TK_PLUS: case TK_MINUS: return 8;
        case TK_STAR: case TK_SLASH:
        case TK_DOUBLESLASH:
        case TK_PERCENT:     return 9;
        case TK_CARET:       return 10;
        default:             return 0;
    }
}

static Node *p_binary(Parser *p, int min_prec) {
    int start_off = p->cur ? p->cur->off : 0;   /* first token of the left operand, `(` included */
    Node *left = p_unary(p);
    while (!p_at_end(p)) {
        int prec = get_prec(p->cur->type);
        if (prec <= min_prec) break;
        Token *op_tok = p->cur;
        char   op[8];
        lpp_copy(op, 8, op_tok->value);
        TokenType op_type = op_tok->type;   /* capture before advancing */
        /* nd() must run before p_advance() frees op_tok — see p_unary(). */
        Node *n    = nd(NODE_BINARY, op_tok);
        p_advance(p);
        lpp_copy(n->op, 8, op);
        n->left    = left;
        int right_min_prec = (op_type == TK_CARET || op_type == TK_CONCAT)
                              ? prec - 1
                              : prec;
        n->right   = p_binary(p, right_min_prec);
        n->off = start_off;                    /* starts at the left operand's first token */
        span_end(p, n);
        left       = n;
    }
    return left;
}

/* ============================================================
   FULL EXPRESSION
   ============================================================ */
SPAN_WRAP(p_expr) {
    Node *left = p_binary(p, 0);

    /* ternary  cond ? a : b  (Lua++ extension) */
    if (p_check(p, TK_QUESTION)) {
        p_advance(p);
        Node *tern = nd(NODE_TERNARY, p->cur);
        tern->cond  = left;
        tern->left  = p_expr(p);
        p_expect(p, TK_COLON);
        tern->right = p_expr(p);
        return tern;
    }

    return left;
}

/* public wrapper */
Node *parser_parse_expr(Parser *p) { return p_expr(p); }

/* ============================================================
   PARSE PRINT STATEMENT
   ============================================================ */
SPAN_WRAP(p_stmt_print) {
    Node *n = nd(NODE_PRINT, p->cur);
    p_advance(p); /* skip PRINT */
    if (p_check(p, TK_LPAREN)) {
        p_advance(p);
        n->left = p_expr(p);
        p_expect(p, TK_RPAREN);
    } else {
        n->left = p_expr(p);
    }
    return n;
}

/* ============================================================
   PARSE VAR / CONST DECLARATION
   ============================================================ */
SPAN_WRAP(p_stmt_var) {
    int is_const = p_check(p, TK_CONST);
    Node *n = nd(is_const ? NODE_CONST_DECL : NODE_VAR_DECL, p->cur);
    n->is_const = is_const;
    p_advance(p); /* var / const */
    if (p_at_end(p)) {
        p_error(p, LPP_E_EXPECTED_VAR_NAME, is_const ? "expected constant name" : "expected variable name");
        return n;
    }
    /* The name must look like an identifier. It used to take whatever token
    ** came next, so `var = 5` declared a variable called "=" and emitted
    ** invalid Lua that only LuaJIT rejected. Keywords stay accepted (soft
    ** keywords such as `type` are used as names). */
    if (!(p_check(p, TK_NAME) || token_is_kw(p->cur))) {
        p_error(p, LPP_E_EXPECTED_VAR_NAME, is_const ? "expected constant name" : "expected variable name");
        return n;
    }
    lpp_copy(n->sval, 512, p->cur->value);
    p_advance(p);
    /* optional type hint  var x: number */
    if (p_check(p, TK_COLON)) {
        p_advance(p);
        lpp_copy(n->sval2, 256, p->cur->value);
        p_advance(p);
    }
    if (p_match(p, TK_ASSIGN)) {
        n->left = p_expr(p);
    }
    return n;
}

/* ============================================================
   PARSE IF / ELSEIF / ELSE
   ============================================================ */
SPAN_WRAP(p_stmt_if) {
    Node *n = nd(NODE_IF, p->cur);
    p_advance(p); /* if */
    n->cond = p_expr(p);
    p_expect(p, TK_THEN);
    n->body = p_block(p);
    /* elseif chain */
    if (p_check(p, TK_ELSEIF)) {
        n->elsebody = p_stmt_if(p);  /* recursive */
        /* note: recursive call handles advancing past ELSEIF */
        return n;
    }
    /* else */
    if (p_match(p, TK_ELSE)) {
        n->elsebody = p_block(p);
    }
    p_expect(p, TK_END);
    return n;
}

/* ============================================================
   PARSE WHILE
   ============================================================ */
SPAN_WRAP(p_stmt_while) {
    Node *n = nd(NODE_WHILE, p->cur);
    p_advance(p); /* while */
    n->cond = p_expr(p);
    p_expect(p, TK_DO);
    p->in_loop++;
    n->body = p_block(p);
    p->in_loop--;
    p_expect(p, TK_END);
    return n;
}

/* ============================================================
   PARSE REPEAT ... UNTIL
   ============================================================ */
SPAN_WRAP(p_stmt_repeat) {
    Node *n = nd(NODE_REPEAT, p->cur);
    p_advance(p); /* repeat */
    p->in_loop++;
    n->body = p_block(p);
    p->in_loop--;
    p_expect(p, TK_UNTIL);
    n->cond = p_expr(p);
    return n;
}

/* ============================================================
   PARSE FOR (numeric and generic)
   ============================================================ */
SPAN_WRAP(p_stmt_for) {
    p_advance(p); /* for */
    if (!p->cur) return NULL;
    char first_name[256];
    lpp_copy(first_name, 256, p->cur->value);
    int fn_off = p->cur->off;                 /* span of the first loop variable's name */
    p_advance(p);
    int fn_end_off = p->last_end_off, fn_end_line = p->last_end_line, fn_end_col = p->last_end_col;

    /* for i = start, limit [, step] do */
    if (p_check(p, TK_ASSIGN)) {
        p_advance(p);
        Node *n = nd(NODE_FOR_NUM, p->cur);
        lpp_copy(n->sval, 256, first_name);
        n->init = p_expr(p);
        p_expect(p, TK_COMMA);
        n->cond = p_expr(p);
        if (p_match(p, TK_COMMA)) {
            n->step = p_expr(p);
        }
        p_expect(p, TK_DO);
        p->in_loop++;
        n->body = p_block(p);
        p->in_loop--;
        p_expect(p, TK_END);
        return n;
    }

    /* for k, v in iter do */
    Node *n = nd(NODE_FOR_IN, p->cur);
    lpp_copy(n->sval, 256, first_name);
    /* collect variable names */
    Node *vf = nd(NODE_NAME, p->cur);
    lpp_copy(vf->sval, 256, first_name);
    vf->off = fn_off; vf->end_off = fn_end_off; vf->end_line = fn_end_line; vf->end_col = fn_end_col;
    Node *vlast = vf;
    while (p_match(p, TK_COMMA) && p->cur && p->cur->type == TK_NAME) {
        Node *vn = nd(NODE_NAME, p->cur);
        lpp_copy(vn->sval, 256, p->cur->value);
        p_advance(p);
        span_end(p, vn);
        vlast->next = vn;
        vlast = vn;
    }
    n->params = vf;
    p_expect(p, TK_IN);
    n->init = p_expr(p);
    p_expect(p, TK_DO);
    p->in_loop++;
    n->body = p_block(p);
    p->in_loop--;
    p_expect(p, TK_END);
    return n;
}

/* ============================================================
   PARSE FUNC DEFINITION
   ============================================================ */

/* Mangle Lua reserved words to avoid syntax errors in emitted code */
SPAN_WRAP(p_stmt_func) {
    int is_async  = p_check(p, TK_ASYNC);
    int is_inline = p_check(p, TK_INLINE);
    if (is_async || is_inline) p_advance(p);

    Node *n = nd(NODE_FUNC_DEF, p->cur);
    n->is_async  = is_async;
    n->is_inline = is_inline;
    p_advance(p); /* func */

    if (!p->cur) return n;
    lpp_copy(n->sval, 512, p->cur->value);
    p_mangle_reserved(n->sval);  /* avoid Lua reserved words */
    p_advance(p);

    /* method: name.method or name:method */
    if (p_check(p, TK_DOT) || p_check(p, TK_COLON)) {
        n->type = NODE_METHOD_DEF;
        p_advance(p);
        char full[1600];   /* 511 + '.' + 1023 + NUL: never truncated here */
        snprintf(full, sizeof(full), "%s.%s", n->sval, p->cur->value);
        lpp_copy(n->sval, 512, full);
        lpp_copy(n->sval2, 256, p->cur->value);
        p_advance(p);
    }

    n->params = p_paramlist(p);
    p->in_func++;
    n->body = p_block(p);
    p->in_func--;
    p_expect(p, TK_END);
    return n;
}

/* ============================================================
   PARSE CLASS
   ============================================================ */
/* Parse a class body: all members until a lone TK_END at depth 0.
** Unlike p_block(), this function counts block depth so nested
** func/if/while/for blocks do not prematurely close the class body. */
/* Parse constructor keyword (lexed as TK_NAME "constructor") as a method */
SPAN_WRAP(p_class_constructor) {
    /* current token is TK_NAME "constructor" */
    Node *n = nd(NODE_CONSTRUCTOR, p->cur);
    p_advance(p); /* skip "constructor" name */
    n->params = p_paramlist(p);
    p->in_func++;
    n->body = p_block(p);
    p->in_func--;
    p_expect(p, TK_END);
    return n;
}

static int p_is_constructor(Parser *p) {
    if (!p->cur) return 0;
    if (p->cur->type != TK_NAME) return 0;
    /* case-insensitive check for "constructor" */
    const char *v = p->cur->value;
    char lo[32]; int i;
    for (i=0; v[i] && i<31; i++) lo[i] = (v[i]>='A'&&v[i]<='Z') ? v[i]+32 : v[i];
    lo[i]=0;
    return strcmp(lo, "constructor") == 0;
}

static Node *p_class_body(Parser *p) {
    Node *blk   = node_new(NODE_BLOCK, p->cur ? p->cur->line : 0, 0);
    Node *first = NULL, *last  = NULL;
    while (!p_at_end(p) && !p->panic) {
        if (!p->cur) break;
        TokenType t = p->cur->type;
        /* Bare END closes the class */
        if (t == TK_END) break;
        /* skip semicolons */
        if (t == TK_SEMICOLON) { p_advance(p); continue; }
        /* "constructor" keyword (lexed as TK_NAME) */
        Node *s = NULL;
        if (p_is_constructor(p)) {
            s = p_class_constructor(p);
        } else {
            s = p_stmt(p);
        }
        if (!s) break;
        /* CRITICAL: sever any ->next chain from p_stmt so that
        ** class body nodes are self-contained and do not bleed
        ** into nodes from outer scopes. p_stmt may leave ->next
        ** set from a previous parse pass. */
        s->next = NULL;
        if (!first) first = s; else last->next = s;
        last = s;
    }
    /* Ensure the last node in the class body terminates the chain */
    if (last) last->next = NULL;
    blk->body = first;
    span_block(p, blk, first, last);
    return blk;
}

SPAN_WRAP(p_stmt_class) {
    Node *n = nd(NODE_CLASS, p->cur);
    p_advance(p); /* class */
    if (!p->cur) return n;
    lpp_copy(n->sval, 512, p->cur->value);
    p_advance(p);
    /* extends Parent, or extends mod.Parent (cross-module inheritance --
    ** verified against emit_class.c
    ** before assuming this alone was enough: plain metatable-based
    ** method/static inheritance and the no-own-constructor
    ** delegation path both already work with a dotted parent name
    ** as-is, since both just emit it as a Lua expression; only the
    ** ancestor field-default walk (used when a subclass DOES define
    ** its own constructor) can't resolve a name outside this
    ** module's own symbol table -- see the warning for that case in
    ** emit_new_constructor(). ) */
    if (p_match(p, TK_EXTENDS)) {
        if (p->cur) { lpp_copy(n->sval2, 256, p->cur->value); p_advance(p); }
        while (p_check(p, TK_DOT)) {
            p_advance(p); /* . */
            if (!p->cur) break;
            lpp_append(n->sval2, sizeof(n->sval2), ".");
            lpp_append(n->sval2, sizeof(n->sval2), p->cur->value);
            p_advance(p);
        }
    }
    p->in_class++;
    n->body = p_class_body(p);  /* use class-aware body parser */
    p->in_class--;
    p_expect(p, TK_END);        /* consume the lone END that closes the class */
    return n;
}

/* ============================================================
   ENUM  Name  MEMBER [= expr]  ...  end
   Each member is represented as a NODE_VAR_DECL (sval = member
   name, left = optional explicit-value expression) -- the exact
   same shape emit_class.c already walks for class field defaults,
   so emit_enum_def() can reuse the same "name + optional init
   expression" traversal pattern with no new node-shape logic
   needed on the codegen side.
   ============================================================ */
static Node *p_enum_body(Parser *p) {
    Node *blk   = node_new(NODE_BLOCK, p->cur ? p->cur->line : 0, 0);
    Node *first = NULL, *last = NULL;
    while (!p_at_end(p) && !p->panic) {
        if (!p->cur) break;
        TokenType t = p->cur->type;
        if (t == TK_END) break;
        if (t == TK_SEMICOLON) { p_advance(p); continue; }
        if (t != TK_NAME) {
            p_error(p, LPP_E_EXPECTED_ENUM_NAME, "expected enum member name");
            break;
        }
        Node *m = nd(NODE_VAR_DECL, p->cur);
        lpp_copy(m->sval, 512, p->cur->value);
        p_advance(p);
        if (p_match(p, TK_ASSIGN)) {
            m->left = p_expr(p);   /* explicit value; nil means "auto-increment" */
        }
        span_end(p, m);
        m->next = NULL;
        if (!first) first = m; else last->next = m;
        last = m;
    }
    if (last) last->next = NULL;
    blk->body = first;
    span_block(p, blk, first, last);
    return blk;
}

SPAN_WRAP(p_stmt_enum) {
    Node *n = nd(NODE_ENUM, p->cur);
    p_advance(p); /* enum */
    if (!p->cur) return n;
    lpp_copy(n->sval, 512, p->cur->value);   /* enum name */
    p_advance(p);
    n->body = p_enum_body(p);
    p_expect(p, TK_END);
    return n;
}

/* ============================================================
   PARSE MATCH / CASE
   ============================================================ */

/* Parse a single CASE/DEFAULT body inside a MATCH statement.
**
** This cannot reuse the generic p_block() as-is: p_is_block_end()
** deliberately does NOT treat TK_DEFAULT as a block terminator
** (see the comment on p_is_block_end above) so that `default` stays
** usable as an ordinary identifier everywhere else in the language
** (e.g. `func getOrDefault(key, default)`). But *inside* a MATCH
** statement specifically, a bare CASE body genuinely does need to
** stop when it reaches a following DEFAULT — otherwise (as happened
** before this fix) the DEFAULT case's statements get silently
** absorbed into the previous CASE's body and the DEFAULT branch is
** never separately reachable. So this is a local, MATCH-only
** variant of p_block()'s loop with one extra stop condition, rather
** than a change to the shared p_is_block_end() used by every other
** construct in the parser. */
static Node *p_match_case_body(Parser *p) {
    Node *blk   = node_new(NODE_BLOCK, p->cur ? p->cur->line : 0, 0);
    Node *first = NULL, *last = NULL;
    while (!p_is_block_end(p) && !p_check(p, TK_DEFAULT) && !p->panic) {
        int off0 = p->cur ? p->cur->off : -1;
        int br0  = p->br_n;
        int d0   = p->open_n;
        Node *s = p_stmt(p);
        if (!s) {
            if (p->panic) {
                if (p->recover && p_recover(p, off0, br0, d0)) continue;
                break;
            }
            if (p->cur && p->cur->off != off0) continue;   /* `;`: see p_block() */
            break;
        }
        s->next = NULL; /* see p_block() for why this matters */
        if (!first) first = s; else last->next = s;
        last = s;
        if (p->panic) {
            if (p->recover && p_recover(p, off0, br0, d0)) continue;
            break;
        }
        p_match(p, TK_SEMICOLON);
    }
    if (last) last->next = NULL;
    blk->body = first;
    span_block(p, blk, first, last);
    return blk;
}

SPAN_WRAP(p_stmt_match) {
    Node *n = nd(NODE_MATCH, p->cur);
    p_advance(p); /* match */
    n->cond = p_expr(p);
    /* parse cases */
    Node *first = NULL, *last = NULL;
    while (!p_check(p, TK_END) && !p_at_end(p) && !p->panic) {
        int case_off = p->cur ? p->cur->off : 0;     /* the `case` / `default` keyword */
        if (p_match(p, TK_CASE)) {
            Node *c;
            if (p_check(p, TK_NAME) &&
                strcmp(p->cur->value, "_") == 0) {
                c = nd(NODE_CASE_DEFAULT, p->cur);
                p_advance(p);
            } else {
                c = nd(NODE_CASE, p->cur);
                c->cond = p_expr(p);
            }
            /* -> or => */
            if (p_check(p, TK_ARROW) || p_check(p, TK_FAT_ARROW))
                p_advance(p);
            c->body = p_match_case_body(p);
            c->off  = case_off;
            span_end(p, c);
            if (!first) first = c; else last->next = c;
            last = c;
        } else if (p_match(p, TK_DEFAULT)) {
            /* DEFAULT is a first-class alternative to `CASE _` — both
            ** produce the same NODE_CASE_DEFAULT node. Unlike CASE,
            ** DEFAULT introduces no pattern expression to parse. */
            Node *c = nd(NODE_CASE_DEFAULT, p->cur);
            if (p_check(p, TK_ARROW) || p_check(p, TK_FAT_ARROW))
                p_advance(p);
            c->body = p_match_case_body(p);
            c->off  = case_off;
            span_end(p, c);
            if (!first) first = c; else last->next = c;
            last = c;
        } else {
            p_advance(p);
        }
    }
    p_expect(p, TK_END);
    n->cases = first;
    return n;
}

/* ============================================================
   PARSE ON / ONCE (event system)
   ============================================================ */
SPAN_WRAP(p_stmt_on) {
    int is_once = p_check(p, TK_ONCE);
    Node *n = nd(is_once ? NODE_ONCE : NODE_ON, p->cur);
    p_advance(p); /* on / once */
    if (p_check(p, TK_LPAREN)) {
        p_advance(p);
        if (p->cur) { lpp_copy(n->sval, 512, p->cur->value); p_advance(p); }
        p_expect(p, TK_RPAREN);
    } else if (p_check(p, TK_STRING)) {
        lpp_copy(n->sval, 512, p->cur->value);
        p_advance(p);
    }
    p_expect(p, TK_DO);
    n->body = p_block(p);
    p_expect(p, TK_END);
    return n;
}

/* ============================================================
   PARSE EMIT
   ============================================================ */
SPAN_WRAP(p_stmt_emit) {
    Node *n = nd(NODE_EMIT, p->cur);
    p_advance(p); /* emit */
    if (p_check(p, TK_LPAREN)) {
        p_advance(p);
        if (p->cur) { lpp_copy(n->sval, 512, p->cur->value); p_advance(p); }
        if (p_match(p, TK_COMMA)) n->args = p_expr(p);
        p_expect(p, TK_RPAREN);
    } else if (p_check(p, TK_STRING)) {
        lpp_copy(n->sval, 512, p->cur->value);
        p_advance(p);
        if (p_match(p, TK_COMMA)) n->args = p_expr(p);
    }
    return n;
}

/* ============================================================
   PARSE RETURN
   ============================================================ */
SPAN_WRAP(p_stmt_return) {
    Node *n = nd(NODE_RETURN, p->cur);
    p_advance(p);
    if (!p_is_block_end(p) && !p_check(p, TK_SEMICOLON)) {
        n->left = p_expr(p);
        /* multiple returns */
        if (p_match(p, TK_COMMA)) {
            Node *first = n->left, *last = first;
            while (!p_is_block_end(p)) {
                Node *rv = p_expr(p);
                last->next = rv; last = rv;
                if (!p_match(p, TK_COMMA)) break;
            }
        }
    }
    return n;
}

/* ============================================================
   PARSE ASSIGNMENT OR CALL STATEMENT
   ============================================================ */
SPAN_WRAP(p_stmt_assign_or_call) {
    Node *expr = p_postfix(p);
    if (!expr) return NULL;

    /* assignment operators */
    if (p_check(p, TK_ASSIGN)) {
        p_advance(p);
        Node *n = nd(NODE_ASSIGN, p->cur);
        n->left  = expr;
        n->right = p_expr(p);
        /* multiple assignment a, b = x, y */
        return n;
    }
    if (p_check(p, TK_PLUS_ASSIGN)  || p_check(p, TK_MINUS_ASSIGN) ||
        p_check(p, TK_STAR_ASSIGN)  || p_check(p, TK_SLASH_ASSIGN)) {
        Node *n = nd(NODE_COMPOUND_ASSIGN, p->cur);
        lpp_copy(n->op, 8, p->cur->value);
        p_advance(p);
        n->left  = expr;
        n->right = p_expr(p);
        return n;
    }
    /* ++ / -- */
    if (p_check(p, TK_PLUSPLUS)) {
        Node *n = nd(NODE_COMPOUND_ASSIGN, p->cur);
        strcpy(n->op, "+=");
        p_advance(p);
        n->left  = expr;
        Node *one = nd(NODE_NUMBER, p->cur);
        one->nval = 1; strcpy(one->sval, "1");
        n->right = one;
        return n;
    }
    /* expression used as statement (call, pipeline) */
    return expr;
}

/* ============================================================
   MAIN STATEMENT DISPATCHER
   ============================================================ */
SPAN_WRAP(p_stmt) {
    if (!p->cur || p->panic) return NULL;

    switch (p->cur->type) {

        case TK_PRINT:   return p_stmt_print(p);
        case TK_VAR:
        case TK_LOCAL:   return p_stmt_var(p);
        case TK_CONST:   return p_stmt_var(p);
        case TK_IF:      return p_stmt_if(p);
        case TK_WHILE:   return p_stmt_while(p);
        case TK_REPEAT:  return p_stmt_repeat(p);
        case TK_FOR:     return p_stmt_for(p);
        case TK_CLASS:   return p_stmt_class(p);
        case TK_ENUM:    return p_stmt_enum(p);
        case TK_MATCH:   return p_stmt_match(p);
        case TK_ON:
        case TK_ONCE:    return p_stmt_on(p);
        case TK_EMIT:    return p_stmt_emit(p);
        case TK_RETURN:  return p_stmt_return(p);
        case TK_STATIC: {
            p_advance(p);  /* consume 'static' */
            if (p_check(p, TK_VAR)) {
                /* static var NAME = value → NODE_STATIC_DEF (field) */
                p_advance(p);  /* consume 'var' */
                Node *n = nd(NODE_STATIC_DEF, p->cur);
                n->is_static = 1;
                if (p->cur) { lpp_copy(n->sval, 512, p->cur->value); p_advance(p); }
                if (p_match(p, TK_ASSIGN)) {
                    n->left = p_expr(p);   /* initial value */
                }
                return n;
            }
            /* static func name() → NODE_STATIC_DEF */
            if (!p_check(p, TK_FUNC)) return NULL;
            Node *n = p_stmt_func(p);
            if (n) { n->is_static = 1; n->type = NODE_STATIC_DEF; }
            return n;
        }
        case TK_ASYNC:
        case TK_INLINE:
        case TK_FUNC:    return p_stmt_func(p);

        case TK_BREAK: {
            Node *n = nd(NODE_BREAK, p->cur);
            p_advance(p); return n;
        }
        case TK_CONTINUE: {
            Node *n = nd(NODE_CONTINUE, p->cur);
            p_advance(p); return n;
        }
        case TK_GOTO: {
            Node *n = nd(NODE_GOTO, p->cur);
            p_advance(p);
            if (p->cur) { lpp_copy(n->sval, 512, p->cur->value); p_advance(p); }
            return n;
        }
        case TK_DOUBLECOLON: {
            /* ::label:: */
            p_advance(p);
            Node *n = nd(NODE_LABEL, p->cur);
            if (p->cur) { lpp_copy(n->sval, 512, p->cur->value); p_advance(p); }
            p_expect(p, TK_DOUBLECOLON);
            return n;
        }
        case TK_DO: {
            p_advance(p);
            Node *n = nd(NODE_DO_BLOCK, p->cur);
            n->body = p_block(p);
            p_expect(p, TK_END);
            return n;
        }
        case TK_REQUIRE: {
            Node *n = nd(NODE_REQUIRE, p->cur);
            p_advance(p);
            if (p_check(p, TK_LPAREN)) {
                p_advance(p);
                if (p->cur) { lpp_copy(n->sval, 512, p->cur->value); p_advance(p); }
                p_expect(p, TK_RPAREN);
            }
            return n;
        }
        case TK_IMPORT: {
            Node *n = nd(NODE_IMPORT, p->cur);
            p_advance(p);
            if (p->cur) { lpp_copy(n->sval, 512, p->cur->value); p_advance(p); }
            return n;
        }
        case TK_SEMICOLON: {
            p_advance(p); return NULL;
        }
        case TK_LPAREN: {
            /* could be ("string")PRINT flexible syntax */
            return p_stmt_assign_or_call(p);
        }
        default:
            return p_stmt_assign_or_call(p);
    }
}

/* ============================================================
   PARSER API
   ============================================================ */
Parser *parser_new(const char *source) {
    Parser *p = (Parser *)calloc(1, sizeof(Parser));
    p->lexer  = lexer_new(source);
    p->cur    = lexer_next(p->lexer);
    p->pk     = lexer_next(p->lexer);
    p_lex_check(p);
    return p;
}

void parser_free(Parser *p) {
    if (!p) return;
    if (p->cur)  token_free(p->cur);
    if (p->pk)   token_free(p->pk);
    lexer_free(p->lexer);
    lpp_sink_free(p->diags);
    free(p);
}

Node *parser_parse(Parser *p) {
    Node *r = p_block(p);
    /* p_block stops at a token that closes a block. At the top level nothing
    ** is open, so that token (end, else, elseif, until, case) is a stray one,
    ** and until now everything after it was dropped without a word (B-036).
    ** With recovery the closer is stepped over and the rest is parsed. */
    while (!p->panic && !p_at_end(p)) {
        p_error(p, LPP_E_STRAY_CLOSER, p_is_block_end(p)
                    ? "this closes nothing: no block is open here"
                    : "unexpected token: the parser cannot continue here");
        if (!p->recover || p->recoveries >= P_RECOVER_MAX) break;
        p->recoveries++;
        p_advance(p);                                /* step over the closer */
        p->skipping = 1;
        while (!p_at_resume_point(p)) p_advance(p);  /* and whatever of its line is left */
        p->skipping = 0;
        p->panic = 0;
        p_lex_check(p);
        if (p->panic) {
            if (!p_recover(p, -1, p->br_n, p->open_n)) break;   /* a lexer error was pending */
        }
        Node *rest = p_block(p);
        if (rest->body) {
            Node *t = r->body;
            if (!t) r->body = rest->body;
            else { while (t->next) t = t->next; t->next = rest->body; }
            rest->body = NULL;
        }
        if (rest->end_line) {                        /* the block now covers the rest too */
            r->end_off = rest->end_off; r->end_line = rest->end_line; r->end_col = rest->end_col;
        }
        node_free(rest);
    }
    p_lex_check(p);
    return r;
}

/* Recovery is opt-in: a parser that was not asked stops at its first error,
** exactly as before. */
void parser_set_recovery(Parser *p, int on) { if (p) p->recover = on ? 1 : 0; }

int parser_has_error(Parser *p) { return p->error; }
const char *parser_get_error(Parser *p) { return p->errmsg; }
const LppSink *parser_diags(Parser *p) { return p ? p->diags : NULL; }
