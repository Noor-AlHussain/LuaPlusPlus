/*
** Lua++ Lexer Header
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** الجزء 01 — Lexer كامل
** يدعم:
**   - Case-insensitive keywords
**   - String Interpolation f"..."
**   - Null Safety Operators ?. ??
**   - Pipeline Operator |>
**   - Pattern Matching tokens
**   - كل tokens لغة Lua++
*/

#ifndef LUAPP_LEXER_H
#define LUAPP_LEXER_H

#include "../diag/diag.h"


#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* ============================================================
   TOKEN TYPES
   ============================================================ */
typedef enum {

    /* --- Literals --- */
    TK_NUMBER,          /* 42  3.14  0xFF */
    TK_STRING,          /* "hello"  'world' */
    TK_FSTRING,         /* f"Player {name}" */
    TK_NAME,            /* identifier */
    TK_EOF,

    /* --- Keywords (all case-insensitive) --- */
    TK_CLASS,           /* class / CLASS / Class */
    TK_EXTENDS,         /* extends */
    TK_FUNC,            /* func / function */
    TK_END,             /* end */
    TK_VAR,             /* var */
    TK_IF,              /* if */
    TK_ELSE,            /* else */
    TK_ELSEIF,          /* elseif */
    TK_THEN,            /* then */
    TK_FOR,             /* for */
    TK_WHILE,           /* while */
    TK_DO,              /* do */
    TK_RETURN,          /* return */
    TK_IN,              /* in */
    TK_TRUE,            /* true */
    TK_FALSE,           /* false */
    TK_NIL,             /* nil */
    TK_AND,             /* and */
    TK_OR,              /* or */
    TK_NOT,             /* not */
    TK_BREAK,           /* break */
    TK_CONTINUE,        /* continue */
    TK_PRINT,           /* print / PRINT */
    TK_SELF,            /* self */
    TK_NEW,             /* new */
    TK_ARRAY,           /* Array */
    TK_REQUIRE,         /* require */
    TK_IMPORT,          /* import */
    TK_EXPORT,          /* export */
    TK_MATCH,           /* match */
    TK_CASE,            /* case */
    TK_DEFAULT,         /* default / _ */
    TK_ON,              /* on  (event system) */
    TK_EMIT,            /* emit */
    TK_ONCE,            /* once */
    TK_ASYNC,           /* async */
    TK_AWAIT,           /* await */
    TK_INLINE,          /* inline */
    TK_LOCAL,           /* local */
    TK_GLOBAL,          /* global */
    TK_CONST,           /* const */
    TK_ENUM,            /* enum */
    TK_SWITCH,          /* switch */
    TK_TYPE,            /* type hint keyword */
    TK_SUPER,           /* super (parent class) */
    TK_STATIC,          /* static */
    TK_PUBLIC,          /* public */
    TK_PRIVATE,         /* private */
    TK_REPEAT,          /* repeat */
    TK_UNTIL,           /* until */
    TK_GOTO,            /* goto */

    /* --- Arithmetic Operators --- */
    TK_PLUS,            /* +  */
    TK_MINUS,           /* -  */
    TK_STAR,            /* *  */
    TK_SLASH,           /* /  */
    TK_DOUBLESLASH,     /* // (floor division) */
    TK_PERCENT,         /* %  */
    TK_CARET,           /* ^  */
    TK_HASH,            /* #  */

    /* --- Comparison Operators --- */
    TK_EQ,              /* == */
    TK_NEQ,             /* ~= or != */
    TK_LT,              /* <  */
    TK_GT,              /* >  */
    TK_LE,              /* <= */
    TK_GE,              /* >= */

    /* --- Assignment Operators --- */
    TK_ASSIGN,          /* =  */
    TK_PLUS_ASSIGN,     /* += */
    TK_MINUS_ASSIGN,    /* -= */
    TK_STAR_ASSIGN,     /* *= */
    TK_SLASH_ASSIGN,    /* /= */

    /* --- String Operator --- */
    TK_CONCAT,          /* .. */
    TK_DOTS,            /* ... */

    /* --- Null Safety (Lua++ exclusive) --- */
    TK_QUESTION,        /* ?  */
    TK_SAFE_NAV,        /* ?. */
    TK_NULL_COAL,       /* ?? */

    /* --- Pipeline (Lua++ exclusive) --- */
    TK_PIPE,            /* |> */

    /* --- Arrow (match/case) --- */
    TK_ARROW,           /* -> */
    TK_FAT_ARROW,       /* => */

    /* --- Bitwise Operators --- */
    TK_BAND,            /* & */
    TK_BOR,             /* | */
    TK_BXOR,            /* ~ */
    TK_BLSHIFT,         /* << */
    TK_BRSHIFT,         /* >> */

    /* --- Delimiters --- */
    TK_LPAREN,          /* ( */
    TK_RPAREN,          /* ) */
    TK_LBRACE,          /* { */
    TK_RBRACE,          /* } */
    TK_LBRACKET,        /* [ */
    TK_RBRACKET,        /* ] */
    TK_SEMICOLON,       /* ; */
    TK_COLON,           /* : */
    TK_DOUBLECOLON,     /* :: */
    TK_COMMA,           /* , */
    TK_DOT,             /* . */
    TK_AT,              /* @ (decorators) */

    /* --- Increment/Decrement --- */
    TK_PLUSPLUS,        /* ++ */
    TK_MINUSMINUS,      /* -- (not comment here) */

    TK_COUNT

} TokenType;

/* ============================================================
   TOKEN STRUCTURE
   ============================================================ */
typedef struct {
    TokenType   type;
    char        value[1024];    /* raw token value */
    int         line;
    int         col;
    int         is_interpolated; /* 1 if f-string */
    int         space_before;    /* 1 if whitespace or a comment separated this
                                    token from the previous one. The parser uses it
                                    to tell a method-call ':' (`obj:m()`) from a
                                    ternary's ':' (`c ? a : m`) -- see p_postfix() */
    /* Span of the token: byte offsets into the scanned text (half-open),
    ** and the position just past its last byte. Stamped in one place,
    ** lexer_next(), so no token kind can forget it. */
    int         off;
    int         end_off;
    int         end_line;
    int         end_col;
} Token;

/* ============================================================
   TOKEN LIMITS
   Anything longer than these is a compile error. It is never cut
   short, and a scanner never stops in the middle of a literal and
   resumes lexing the tail as code (that used to turn string data
   into executable tokens). The AST keeps a string or a name in
   Node.sval[512], so 511 bytes is the most text that survives.
   ============================================================ */
#define LEXER_MAX_STRING  511
#define LEXER_MAX_NAME    510
#define LEXER_MAX_NUMBER  255

/* ============================================================
   LEXER STATE
   ============================================================ */
typedef struct {
    const char *src;
    int         pos;
    int         line;
    int         col;
    int         length;
    /* error state */
    int         error;
    char        errmsg[512];
    int         err_line;      /* where the first error starts */
    int         err_col;
    LppDiag     diag;          /* the first error as data; errmsg is its legacy text */
    int         tok_start;     /* offset where the token being scanned begins */
    int         bom_len;       /* bytes of UTF-8 BOM skipped before `src`     */
    /* token buffer for lookahead */
    Token      *peeked;
    int         has_peeked;
} Lexer;

/* ============================================================
   KEYWORD TABLE ENTRY
   ============================================================ */
typedef struct {
    const char *word;
    TokenType   type;
} Keyword;

/* ============================================================
   PUBLIC API
   ============================================================ */
Lexer      *lexer_new    (const char *source);
void        lexer_free   (Lexer *l);
Token      *lexer_next   (Lexer *l);
Token      *lexer_peek   (Lexer *l);
Token      *token_new    (TokenType type, const char *value, int line, int col);
void        token_free   (Token *t);
const char *token_name   (TokenType t);
int         token_is_kw  (Token *t);

/* ============================================================
   INTERNAL HELPERS (used by parser)
   ============================================================ */
void        lexer_set_error (Lexer *l, const char *msg);
void        lexer_clear_error(Lexer *l);   /* forget the recorded error so a later one is recorded too (parser recovery) */
int         lexer_has_error (Lexer *l);
const char *lexer_get_error (Lexer *l);
void        lexer_set_error_at (Lexer *l, int line, int col, const char *msg);
void        lexer_error     (Lexer *l, int code, int line, int col, const char *msg);
const LppDiag *lexer_diag   (Lexer *l);   /* the first error, or NULL */

/* Same check as lexer_check_bytes(), but the finding comes back as data
** (stable code, byte span, a fix-it for the NUL byte). Returns 0 or -1. */
int         lexer_check_bytes_diag (const char *buf, size_t len, LppDiag *out);

/* Validate the raw bytes of a source file before it is lexed. Returns 0
** if fine, -1 with a message in `err` for a NUL byte (the lexer works on
** C strings, so everything after one would be silently ignored) or a
** UTF-16 byte-order mark. A UTF-8 BOM is fine: lexer_new() skips it. */
int         lexer_check_bytes (const char *buf, size_t len, char *err, size_t errsz);

#endif /* LUAPP_LEXER_H */
