/*
** Lua++ Parser Header
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
** الجزء 02 — Parser كامل
*/

#ifndef LUAPP_PARSER_H
#define LUAPP_PARSER_H

#include "../lexer/lexer.h"

typedef enum {
    NODE_BLOCK,
    NODE_PRINT,
    NODE_VAR_DECL,
    NODE_CONST_DECL,
    NODE_ASSIGN,
    NODE_COMPOUND_ASSIGN,
    NODE_IF,
    NODE_WHILE,
    NODE_REPEAT,
    NODE_FOR_NUM,
    NODE_FOR_IN,
    NODE_RETURN,
    NODE_BREAK,
    NODE_CONTINUE,
    NODE_GOTO,
    NODE_LABEL,
    NODE_DO_BLOCK,
    NODE_CLASS,
    NODE_FUNC_DEF,
    NODE_METHOD_DEF,
    NODE_STATIC_DEF,
    NODE_CONSTRUCTOR,
    NODE_CALL,
    NODE_METHOD_CALL,
    NODE_NEW,
    NODE_SUPER_CALL,
    NODE_BINARY,
    NODE_UNARY,
    NODE_TERNARY,
    NODE_SAFE_NAV,
    NODE_NULL_COAL,
    NODE_PIPELINE,
    NODE_MATCH,
    NODE_CASE,
    NODE_CASE_DEFAULT,
    NODE_ON,
    NODE_EMIT,
    NODE_ONCE,
    NODE_ASYNC_FUNC,
    NODE_AWAIT,
    NODE_NUMBER,
    NODE_STRING,
    NODE_FSTRING,
    NODE_BOOL,
    NODE_NIL,
    NODE_VARARG,
    NODE_NAME,
    NODE_FIELD,
    NODE_INDEX,
    NODE_SELF,
    NODE_SUPER,
    NODE_ARRAY_NEW,
    NODE_TABLE,
    NODE_TABLE_FIELD,
    NODE_REQUIRE,
    NODE_IMPORT,
    NODE_ENUM,
    NODE_INLINE_FUNC,
    NODE_COUNT
} NodeType;

typedef struct FStringSegment {
    int   is_expr;
    char  text[512];
    struct Node *expr;
    struct FStringSegment *next;
} FStringSegment;

typedef struct Node {
    NodeType     type;
    int          line;
    int          col;
    char         sval[512];
    double       nval;
    int          ival;
    char         op[8];
    char         sval2[256];
    struct Node *left;
    struct Node *right;
    struct Node *cond;
    struct Node *body;
    struct Node *elsebody;
    struct Node *next;
    struct Node *args;
    struct Node *params;
    struct Node *cases;
    struct Node *init;
    struct Node *step;
    FStringSegment *fsegs;
    int          is_static;
    int          is_async;
    int          is_inline;
    int          is_const;
    int          is_public;
    /* Span. off/end_off are byte offsets into the scanned text (half-open);
    ** end_line/end_col is the position just past the node's last byte.
    ** off is the FIRST byte of the whole construct, while line/col above
    ** still mark the token the node was built from (the operator of a
    ** binary node, the name of a field access). end_line == 0 means "no
    ** span": the node was not parsed from the program text itself --
    ** f-string interpolations are parsed from a copy, so they carry none. */
    int          off;
    int          end_off;
    int          end_line;
    int          end_col;
} Node;

/* The token that opened a construct or a bracket, kept until it closes so a
** missing closer can point back at it. */
typedef struct {
    int tok;
    int off, end_off, line, col, end_line, end_col;
    int closed;      /* its END / UNTIL has been consumed (recovery must not look for another) */
} POpen;

typedef struct {
    Lexer  *lexer;
    Token  *cur;
    Token  *pk;
    int     error;
    char    errmsg[512];     /* the first error in its historical text; the
                             ** diagnostic itself (code, span, fix-it) is in `diags` */
    LppSink *diags;          /* every diagnostic, bounded; created on the first error */
    POpen   open[32];        /* constructs waiting for their END / UNTIL (innermost last) */
    int     open_n;
    POpen   br[64];          /* brackets waiting for their closer */
    int     br_n;
    int     last_end_off;    /* end of the last token consumed: it closes node spans */
    int     last_end_line;
    int     last_end_col;
    int     in_class;
    int     in_func;
    int     in_loop;
    int     panic;           /* 1 while unwinding after an error. With recovery off it never clears, so it equals `error` */
    int     recover;         /* 1 = keep parsing after an error (parser_set_recovery) */
    int     recoveries;      /* statements abandoned so far, bounded */
    int     err_open_n;      /* how many constructs were open where the last error was raised */
    int     last_err_off;    /* byte offset of the last error: with recovery a later one must be further on */
    int     skipping;        /* recovery is discarding tokens: they close nothing that is open */
    int     quote_error;     /* a string-literal error was reported ... */
    int     quote_err_end_line; /* ... and it ended on this line */
} Parser;

Parser     *parser_new       (const char *source);
void        parser_free      (Parser *p);
void        parser_set_recovery(Parser *p, int on);   /* opt in: report every error, not only the first */
Node       *parser_parse     (Parser *p);
Node       *parser_parse_expr(Parser *p);
Node       *node_new         (NodeType type, int line, int col);
void        node_free        (Node *n);
#ifdef LPP_DEBUG_AST   /* a debug dump that prints: kept out of the normal build so the parser has no I/O */
void        node_print       (Node *n, int indent);
#endif
const char *node_type_name   (NodeType t);
int         parser_has_error (Parser *p);
const char *parser_get_error (Parser *p);
const LppSink *parser_diags  (Parser *p);   /* every diagnostic, or NULL if none */

#endif
