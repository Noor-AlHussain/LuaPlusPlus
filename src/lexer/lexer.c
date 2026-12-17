/*
** Lua++ Lexer Implementation
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
*/

#include "lexer.h"

#include "lpp_str.h"
/* ============================================================
   KEYWORD TABLE — all keywords
   Comparison is always done after converting to lowercase.
   ============================================================ */
static Keyword kw_table[] = {
    {"class",       TK_CLASS},
    {"extends",     TK_EXTENDS},
    {"func",        TK_FUNC},
    {"function",    TK_FUNC},
    {"end",         TK_END},
    {"var",         TK_VAR},
    {"if",          TK_IF},
    {"else",        TK_ELSE},
    {"elseif",      TK_ELSEIF},
    {"then",        TK_THEN},
    {"for",         TK_FOR},
    {"while",       TK_WHILE},
    {"do",          TK_DO},
    {"return",      TK_RETURN},
    {"in",          TK_IN},
    {"true",        TK_TRUE},
    {"false",       TK_FALSE},
    {"nil",         TK_NIL},
    {"null",        TK_NIL},
    {"and",         TK_AND},
    {"or",          TK_OR},
    {"not",         TK_NOT},
    {"break",       TK_BREAK},
    {"continue",    TK_CONTINUE},
    {"print",       TK_PRINT},
    {"self",        TK_SELF},
    {"this",        TK_SELF},
    {"new",         TK_NEW},
    {"array",       TK_ARRAY},
    {"require",     TK_REQUIRE},
    {"import",      TK_IMPORT},
    {"export",      TK_EXPORT},
    {"match",       TK_MATCH},
    {"case",        TK_CASE},
    {"default",     TK_DEFAULT},
    {"on",          TK_ON},
    {"emit",        TK_EMIT},
    {"once",        TK_ONCE},
    {"async",       TK_ASYNC},
    {"await",       TK_AWAIT},
    {"inline",      TK_INLINE},
    {"local",       TK_LOCAL},
    {"global",      TK_GLOBAL},
    {"const",       TK_CONST},
    {"enum",        TK_ENUM},
    {"switch",      TK_SWITCH},
    {"type",        TK_TYPE},
    {"super",       TK_SUPER},
    {"static",      TK_STATIC},
    {"public",      TK_PUBLIC},
    {"private",     TK_PRIVATE},
    {"repeat",      TK_REPEAT},
    {"until",       TK_UNTIL},
    {"goto",        TK_GOTO},
    {NULL,          0}
};

/* ============================================================
   TOKEN NAMES — used by debug output and error messages
   ============================================================ */
static const char *tk_names[] = {
    /* literals */
    "NUMBER", "STRING", "FSTRING", "NAME", "EOF",
    /* keywords */
    "class", "extends", "func", "end", "var",
    "if", "else", "elseif", "then", "for",
    "while", "do", "return", "in",
    "true", "false", "nil", "and", "or", "not",
    "break", "continue", "print", "self", "new",
    "Array", "require", "import", "export",
    "match", "case", "default",
    "on", "emit", "once",
    "async", "await", "inline",
    "local", "global", "const", "enum", "switch",
    "type", "super", "static", "public", "private",
    "repeat", "until", "goto",
    /* arithmetic */
    "+", "-", "*", "/", "//", "%", "^", "#",
    /* comparison */
    "==", "~=", "<", ">", "<=", ">=",
    /* assignment */
    "=", "+=", "-=", "*=", "/=",
    /* string */
    "..", "...",
    /* null safety */
    "?", "?.", "??",
    /* pipeline */
    "|>",
    /* arrows */
    "->", "=>",
    /* bitwise */
    "&", "|", "~", "<<", ">>",
    /* delimiters */
    "(", ")", "{", "}", "[", "]",
    ";", ":", "::", ",", ".", "@",
    /* inc/dec */
    "++", "--"
};

/* ============================================================
   TOKEN HELPERS
   ============================================================ */
const char *token_name(TokenType t) {
    if (t >= 0 && t < TK_COUNT)
        return tk_names[t];
    return "UNKNOWN";
}

Token *token_new(TokenType type, const char *value, int line, int col) {
    Token *t   = (Token *)calloc(1, sizeof(Token));
    t->type    = type;
    t->line    = line;
    t->col     = col;
    t->is_interpolated = 0;
    t->space_before    = 0;
    if (value)
        lpp_copy(t->value, 1024, value);
    return t;
}

void token_free(Token *t) {
    if (t) free(t);
}

int token_is_kw(Token *t) {
    return t && t->type >= TK_CLASS && t->type <= TK_GOTO;
}

/* ============================================================
   LEXER CREATION / DESTRUCTION
   ============================================================ */
Lexer *lexer_new(const char *source) {
    Lexer *l   = (Lexer *)calloc(1, sizeof(Lexer));
    const unsigned char *u = (const unsigned char *)source;
    int utf16 = (u[0] == 0xFF && u[1] == 0xFE) || (u[0] == 0xFE && u[1] == 0xFF);
    if (u[0] == 0xEF && u[1] == 0xBB && u[2] == 0xBF) {
        source += 3;                      /* UTF-8 byte-order mark: not part of the program */
        l->bom_len = 3;
    }
    l->src     = source;
    l->pos     = 0;
    l->line    = 1;
    l->col     = 1;
    l->length  = (int)strlen(source);
    l->error   = 0;
    l->errmsg[0] = '\0';
    l->has_peeked = 0;
    l->peeked  = NULL;
    if (utf16)
        lexer_error(l, LPP_E_UTF16, 1, 1, "the source is UTF-16 (byte-order mark); Lua++ source must be UTF-8");
    return l;
}

void lexer_free(Lexer *l) {
    if (!l) return;
    if (l->peeked) token_free(l->peeked);
    free(l);
}

void lexer_error(Lexer *l, int code, int line, int col, const char *msg) {
    if (l->error) return;                 /* the first error is the root cause */
    l->error    = 1;
    l->err_line = line;
    l->err_col  = col;
    snprintf(l->errmsg, sizeof(l->errmsg), "Lexer Error [Line %d:%d]: %s",
             line, col, msg);

    /* The same error as data: stable code, byte span, and a fix-it where
    ** one is usually right. errmsg above is its historical rendering. */
    LppDiag *d = &l->diag;
    lpp_diag_init(d, code, LPP_SEV_ERROR, LPP_LVL_TOKENS);
    lpp_diag_set_msg(d, "%s", msg);

    size_t len   = (size_t)l->length;
    size_t start = lpp_offset_from_linecol(l->src, len, line, col);
    size_t end   = (size_t)l->pos;        /* the scanner has consumed the offender */
    if (code == LPP_E_UTF16) end = start + 2;                /* the two BOM bytes */
    if (end <= start) end = (start < len) ? start + 1 : start;   /* point at >= 1 byte */
    lpp_span_from_offsets(l->src, len, start, end, &d->span);
    d->span.line = line;                  /* keep exactly the numbers the message prints */
    d->span.col  = col;

    /* Unterminated string: closing the quote at the end of its line is the
    ** usual repair. MAYBE, because the string might be meant to run on. */
    if (code == LPP_E_UNTERMINATED_STRING && start < len &&
        (l->src[start] == '"' || l->src[start] == '\'')) {
        size_t eol = start;
        while (eol < len && l->src[eol] != '\n' && l->src[eol] != '\r') eol++;
        d->has_fix  = 1;
        d->fix_kind = LPP_FIX_MAYBE;
        lpp_span_from_offsets(l->src, len, eol, eol, &d->fix_span);
        d->fix_text[0] = l->src[start];
        d->fix_text[1] = '\0';
    }
}

void lexer_set_error_at(Lexer *l, int line, int col, const char *msg) {
    lexer_error(l, LPP_E_NONE, line, col, msg);
}

const LppDiag *lexer_diag(Lexer *l) {
    return (l && l->error) ? &l->diag : NULL;
}

void lexer_set_error(Lexer *l, const char *msg) {
    lexer_set_error_at(l, l->line, l->col, msg);
}

int lexer_check_bytes_diag(const char *buf, size_t len, LppDiag *out) {
    const unsigned char *u = (const unsigned char *)buf;
    if (len >= 2 && ((u[0] == 0xFF && u[1] == 0xFE) || (u[0] == 0xFE && u[1] == 0xFF))) {
        lpp_diag_init(out, LPP_E_UTF16, LPP_SEV_ERROR, LPP_LVL_BYTES);
        lpp_diag_set_msg(out,
            "the file is UTF-16 (byte-order mark %02X %02X); Lua++ source must be UTF-8 - re-save it as UTF-8",
            u[0], u[1]);
        lpp_span_from_offsets(buf, len, 0, 2, &out->span);
        return -1;
    }
    const char *nul = len ? (const char *)memchr(buf, 0, len) : NULL;
    if (nul) {
        size_t off = (size_t)(nul - buf);
        lpp_diag_init(out, LPP_E_NUL_BYTE, LPP_SEV_ERROR, LPP_LVL_BYTES);
        lpp_span_from_offsets(buf, len, off, off + 1, &out->span);
        lpp_diag_set_msg(out,
            "NUL byte at line %d, column %d (offset %zu): NUL bytes are not allowed in Lua++ source, everything after one would be silently ignored",
            out->span.line, out->span.col, off);
        out->has_fix  = 1;                 /* delete the byte; MAYBE: a human should look */
        out->fix_kind = LPP_FIX_MAYBE;
        out->fix_span = out->span;
        out->fix_text[0] = '\0';
        return -1;
    }
    return 0;
}

int lexer_check_bytes(const char *buf, size_t len, char *err, size_t errsz) {
    LppDiag d;
    if (lexer_check_bytes_diag(buf, len, &d) == 0) return 0;
    snprintf(err, errsz, "%s", d.msg);
    return -1;
}

void lexer_clear_error(Lexer *l) { if (l) l->error = 0; }

int lexer_has_error(Lexer *l) {
    return l->error;
}

const char *lexer_get_error(Lexer *l) {
    return l->errmsg;
}

/* ============================================================
   INTERNAL NAVIGATION
   ============================================================ */
static char lx_cur(Lexer *l) {
    return (l->pos < l->length) ? l->src[l->pos] : '\0';
}

static char lx_peek1(Lexer *l) {
    return (l->pos + 1 < l->length) ? l->src[l->pos + 1] : '\0';
}

static char lx_peek2(Lexer *l) {
    return (l->pos + 2 < l->length) ? l->src[l->pos + 2] : '\0';
}

static void lx_advance(Lexer *l) {
    if (l->pos >= l->length) return;
    if (l->src[l->pos] == '\n') {
        l->line++;
        l->col = 1;
    } else {
        l->col++;
    }
    l->pos++;
}

static void lx_advance_n(Lexer *l, int n) {
    for (int i = 0; i < n; i++) lx_advance(l);
}

/* ============================================================
   SKIP WHITESPACE AND COMMENTS
   ============================================================ */
static void lx_skip(Lexer *l) {
    while (l->pos < l->length) {
        char c = lx_cur(l);

        /* whitespace */
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            lx_advance(l);
            continue;
        }

        /* single line comment -- */
        if (c == '-' && lx_peek1(l) == '-') {
            /* check for long comment --[[ ]] */
            if (lx_peek1(l) == '-' && lx_peek2(l) == '[') {
                lx_advance_n(l, 2);
                if (lx_cur(l) == '[') {
                    lx_advance(l);
                    /* find ]] */
                    while (l->pos < l->length) {
                        if (lx_cur(l) == ']' && lx_peek1(l) == ']') {
                            lx_advance_n(l, 2);
                            break;
                        }
                        lx_advance(l);
                    }
                    continue;
                }
            }
            /* regular -- comment */
            while (l->pos < l->length && lx_cur(l) != '\n')
                lx_advance(l);
            continue;
        }

        /* NOTE: '//' is intentionally NOT a comment starter — it is the
        ** floor-division operator (produced by the '/' case further
        ** below). '--' is Lua++'s sole single-line comment syntax;
        ** every stdlib/example file already uses it exclusively, so
        ** removing '//' as a comment does not break existing source. */

        /* multi-line comment: slash-star ... star-slash */
        if (c == '/' && lx_peek1(l) == '*') {
            lx_advance_n(l, 2);
            while (l->pos < l->length) {
                if (lx_cur(l) == '*' && lx_peek1(l) == '/') {
                    lx_advance_n(l, 2);
                    break;
                }
                lx_advance(l);
            }
            continue;
        }

        /* hash comment # (script style) */
        if (c == '#' && lx_peek1(l) == '!') {
            while (l->pos < l->length && lx_cur(l) != '\n')
                lx_advance(l);
            continue;
        }

        break;
    }
}

/* ============================================================
   KEYWORD LOOKUP — case insensitive
   ============================================================ */
static void str_tolower(char *dst, const char *src, int maxlen) {
    int i = 0;
    while (src[i] && i < maxlen - 1) {
        dst[i] = (char)tolower((unsigned char)src[i]);
        i++;
    }
    dst[i] = '\0';
}

/* Bounded text sink for the literal scanners. It never writes past `cap`
** bytes and counts how long the text really is, so a scanner can report
** "too long" instead of cutting the text and re-lexing its tail as code. */
typedef struct {
    char   *buf;
    int     cap;
    int     n;
    size_t  total;
} LxText;

static void lx_put(LxText *t, char c) {
    t->total++;
    if (t->n < t->cap) t->buf[t->n++] = c;
}

static Token *lx_finish_string(Lexer *l, LxText *t, TokenType type,
                               int line, int col, int closed, int nul_escape) {
    t->buf[t->n] = '\0';
    if (!closed) {
        lexer_error(l, LPP_E_UNTERMINATED_STRING, line, col,
            "unterminated string literal (end of file reached without a closing quote)");
    } else if (t->total > (size_t)t->cap) {
        char msg[200];
        snprintf(msg, sizeof msg,
            "string literal too long (%zu bytes, maximum %d): split it into pieces joined with .. or load it from a file",
            t->total, t->cap);
        lexer_error(l, LPP_E_STRING_TOO_LONG, line, col, msg);
    } else if (nul_escape) {
        lexer_error(l, LPP_E_NUL_ESCAPE, line, col,
            "the \\0 escape is not supported: a string literal cannot contain a NUL byte");
    }
    return token_new(type, t->buf, line, col);
}

static Token *lx_finish_number(Lexer *l, LxText *t, int line, int col) {
    t->buf[t->n] = '\0';
    if (t->total > (size_t)t->cap) {
        char msg[120];
        snprintf(msg, sizeof msg, "number literal too long (%zu characters, maximum %d)",
                 t->total, t->cap);
        lexer_error(l, LPP_E_NUMBER_TOO_LONG, line, col, msg);
    }
    return token_new(TK_NUMBER, t->buf, line, col);
}

static TokenType kw_lookup(const char *word) {
    char lower[256];
    str_tolower(lower, word, 256);
    for (int i = 0; kw_table[i].word != NULL; i++) {
        if (strcmp(lower, kw_table[i].word) == 0)
            return kw_table[i].type;
    }
    return TK_NAME;
}

/* ============================================================
   READ NUMBER
   supports: 42  3.14  0xFF  0b1010  1_000_000
   ============================================================ */
static Token *lx_read_number(Lexer *l) {
    int  line = l->line;
    int  col  = l->col;
    char raw[LEXER_MAX_NUMBER + 1];
    LxText t = { raw, LEXER_MAX_NUMBER, 0, 0 };

    /* hex 0x */
    if (lx_cur(l) == '0' && (lx_peek1(l) == 'x' || lx_peek1(l) == 'X')) {
        lx_put(&t, lx_cur(l)); lx_advance(l);
        lx_put(&t, lx_cur(l)); lx_advance(l);
        while (isxdigit((unsigned char)lx_cur(l)) || lx_cur(l) == '_') {
            if (lx_cur(l) != '_') lx_put(&t, lx_cur(l));
            lx_advance(l);
        }
        return lx_finish_number(l, &t, line, col);
    }

    /* binary 0b */
    if (lx_cur(l) == '0' && (lx_peek1(l) == 'b' || lx_peek1(l) == 'B')) {
        lx_put(&t, lx_cur(l)); lx_advance(l);
        lx_put(&t, lx_cur(l)); lx_advance(l);
        while (lx_cur(l) == '0' || lx_cur(l) == '1' || lx_cur(l) == '_') {
            if (lx_cur(l) != '_') lx_put(&t, lx_cur(l));
            lx_advance(l);
        }
        return lx_finish_number(l, &t, line, col);
    }

    /* decimal / float — allow _ separator */
    while (isdigit((unsigned char)lx_cur(l)) || lx_cur(l) == '_') {
        if (lx_cur(l) != '_') lx_put(&t, lx_cur(l));
        lx_advance(l);
    }

    /* decimal point */
    if (lx_cur(l) == '.' && isdigit((unsigned char)lx_peek1(l))) {
        lx_put(&t, '.');
        lx_advance(l);
        while (isdigit((unsigned char)lx_cur(l))) {
            lx_put(&t, lx_cur(l));
            lx_advance(l);
        }
    }

    /* exponent e/E */
    if (lx_cur(l) == 'e' || lx_cur(l) == 'E') {
        lx_put(&t, lx_cur(l));
        lx_advance(l);
        if (lx_cur(l) == '+' || lx_cur(l) == '-') {
            lx_put(&t, lx_cur(l));
            lx_advance(l);
        }
        while (isdigit((unsigned char)lx_cur(l))) {
            lx_put(&t, lx_cur(l));
            lx_advance(l);
        }
    }

    return lx_finish_number(l, &t, line, col);
}

/* ============================================================
   READ STRING
   supports: "..."  '...'  [[...]]  multi-line
   ============================================================ */
static Token *lx_read_string(Lexer *l, char quote) {
    int  line = l->line;
    int  col  = l->col;
    char raw[LEXER_MAX_STRING + 1];
    LxText t = { raw, LEXER_MAX_STRING, 0, 0 };
    int  closed = 0, nul_escape = 0;

    lx_advance(l); /* skip opening quote */

    while (l->pos < l->length) {
        char c = lx_cur(l);
        if (c == quote) { closed = 1; break; }

        if (c == '\\') {
            lx_advance(l);
            if (l->pos >= l->length) break;   /* a lone backslash at EOF */
            char esc = lx_cur(l);
            switch (esc) {
                case 'n':  lx_put(&t, '\n'); break;
                case 't':  lx_put(&t, '\t'); break;
                case 'r':  lx_put(&t, '\r'); break;
                case '\\': lx_put(&t, '\\'); break;
                case '"':  lx_put(&t, '"');  break;
                case '\'': lx_put(&t, '\''); break;
                case '0':  nul_escape = 1;   break; /* a token is a C string */
                case 'a':  lx_put(&t, '\a'); break;
                case 'b':  lx_put(&t, '\b'); break;
                case 'f':  lx_put(&t, '\f'); break;
                case 'v':  lx_put(&t, '\v'); break;
                default:
                    lx_put(&t, '\\');
                    lx_put(&t, esc);
                    break;
            }
            lx_advance(l);
        } else {
            lx_put(&t, c);
            lx_advance(l);
        }
    }

    if (closed) lx_advance(l); /* skip closing quote */
    return lx_finish_string(l, &t, TK_STRING, line, col, closed, nul_escape);
}

/* ============================================================
   READ LONG STRING [[...]]
   ============================================================ */
static Token *lx_read_long_string(Lexer *l) {
    int  line = l->line;
    int  col  = l->col;
    char raw[LEXER_MAX_STRING + 1];
    LxText t = { raw, LEXER_MAX_STRING, 0, 0 };
    int  closed = 0;

    lx_advance_n(l, 2); /* skip [[ */

    while (l->pos < l->length) {
        if (lx_cur(l) == ']' && lx_peek1(l) == ']') {
            lx_advance_n(l, 2);
            closed = 1;
            break;
        }
        lx_put(&t, lx_cur(l));
        lx_advance(l);
    }
    return lx_finish_string(l, &t, TK_STRING, line, col, closed, 0);
}

/* ============================================================
   READ F-STRING  f"Player {name} has {hp} HP"
   stores raw content including {} for interpreter
   ============================================================ */
static Token *lx_read_fstring(Lexer *l) {
    int  line = l->line;
    int  col  = l->col;
    char raw[LEXER_MAX_STRING + 1];
    LxText t = { raw, LEXER_MAX_STRING, 0, 0 };
    int  closed = 0;
    char quote;

    lx_advance(l); /* skip f */
    quote = lx_cur(l);
    lx_advance(l); /* skip opening quote */

    while (l->pos < l->length) {
        char c = lx_cur(l);
        if (c == quote) { closed = 1; break; }
        if (c == '\\') {
            lx_advance(l);
            if (l->pos >= l->length) break;
            char esc = lx_cur(l);
            switch (esc) {
                case 'n':  lx_put(&t, '\n'); break;
                case 't':  lx_put(&t, '\t'); break;
                case '"':  lx_put(&t, '"');  break;
                case '\'': lx_put(&t, '\''); break;
                case '\\': lx_put(&t, '\\'); break;
                default:
                    lx_put(&t, '\\');
                    lx_put(&t, esc);
                    break;
            }
            lx_advance(l);
        } else {
            lx_put(&t, c);
            lx_advance(l);
        }
    }

    if (closed) lx_advance(l);
    Token *tok = lx_finish_string(l, &t, TK_FSTRING, line, col, closed, 0);
    tok->is_interpolated = 1;
    return tok;
}

/* ============================================================
   READ IDENTIFIER OR KEYWORD
   ============================================================ */
static Token *lx_read_name(Lexer *l) {
    int  line = l->line;
    int  col  = l->col;
    char raw[LEXER_MAX_NAME + 1];
    LxText t = { raw, LEXER_MAX_NAME, 0, 0 };

    while (isalnum((unsigned char)lx_cur(l)) || lx_cur(l) == '_') {
        lx_put(&t, lx_cur(l));
        lx_advance(l);
    }
    raw[t.n] = '\0';
    if (t.total > (size_t)t.cap) {
        char msg[120];
        snprintf(msg, sizeof msg, "identifier too long (%zu characters, maximum %d)",
                 t.total, t.cap);
        lexer_error(l, LPP_E_NAME_TOO_LONG, line, col, msg);
    }

    TokenType kw = kw_lookup(raw);
    return token_new(kw, raw, line, col);
}

/* ============================================================
   MAIN TOKENIZER — lexer_scan / lexer_next
   ============================================================ */
/* Scan one token. `*had_space` is set to 1 when whitespace (newlines
** included) or a comment was skipped in front of it. lexer_next()
** stamps that onto Token.space_before. It is done in one place rather
** than at each `return token_new(...)` below so that no token kind can
** forget it. */
static Token *lexer_scan(Lexer *l, int *had_space) {

    int pos0 = l->pos;
    lx_skip(l);
    *had_space = (l->pos > pos0);
    l->tok_start = l->pos;               /* where this token begins */

    int line = l->line;
    int col  = l->col;

    /* EOF */
    if (l->pos >= l->length)
        return token_new(TK_EOF, "<EOF>", line, col);

    char c  = lx_cur(l);
    char c1 = lx_peek1(l);

    /* ---- f-string: f"..." or f'...' ---- */
    if ((c == 'f' || c == 'F') && (c1 == '"' || c1 == '\''))
        return lx_read_fstring(l);

    /* ---- Number ---- */
    if (isdigit((unsigned char)c) ||
        (c == '.' && isdigit((unsigned char)c1)))
        return lx_read_number(l);

    /* ---- String ---- */
    if (c == '"' || c == '\'')
        return lx_read_string(l, c);

    /* ---- Long string [[ ---- */
    if (c == '[' && c1 == '[')
        return lx_read_long_string(l);

    /* ---- Identifier / Keyword ---- */
    if (isalpha((unsigned char)c) || c == '_')
        return lx_read_name(l);

    /* ---- Operators and delimiters ---- */
    lx_advance(l);
    char c2 = lx_cur(l);  /* char after c */
    char c3 = lx_peek1(l);

    switch (c) {

        /* arithmetic */
        case '+':
            if (c2 == '+') { lx_advance(l); return token_new(TK_PLUSPLUS,      "++", line, col); }
            if (c2 == '=') { lx_advance(l); return token_new(TK_PLUS_ASSIGN,   "+=", line, col); }
            return token_new(TK_PLUS, "+", line, col);

        case '-':
            if (c2 == '=') { lx_advance(l); return token_new(TK_MINUS_ASSIGN,  "-=", line, col); }
            if (c2 == '>') { lx_advance(l); return token_new(TK_ARROW,         "->", line, col); }
            return token_new(TK_MINUS, "-", line, col);

        case '*':
            if (c2 == '=') { lx_advance(l); return token_new(TK_STAR_ASSIGN,   "*=", line, col); }
            return token_new(TK_STAR, "*", line, col);

        case '/':
            if (c2 == '/') {
                lx_advance(l);
                if (lx_cur(l) == '=') { lx_advance(l); return token_new(TK_SLASH_ASSIGN, "/=", line, col); }
                return token_new(TK_DOUBLESLASH, "//", line, col);
            }
            if (c2 == '=') { lx_advance(l); return token_new(TK_SLASH_ASSIGN,  "/=", line, col); }
            return token_new(TK_SLASH, "/", line, col);

        case '%': return token_new(TK_PERCENT,  "%",  line, col);
        case '^': return token_new(TK_CARET,    "^",  line, col);
        case '#': return token_new(TK_HASH,     "#",  line, col);
        case '@': return token_new(TK_AT,       "@",  line, col);

        /* comparison */
        case '=':
            if (c2 == '=') { lx_advance(l); return token_new(TK_EQ,        "==", line, col); }
            if (c2 == '>') { lx_advance(l); return token_new(TK_FAT_ARROW, "=>", line, col); }
            return token_new(TK_ASSIGN, "=", line, col);

        case '~':
            if (c2 == '=') { lx_advance(l); return token_new(TK_NEQ,   "~=", line, col); }
            return token_new(TK_BXOR, "~", line, col);

        case '!':
            if (c2 == '=') { lx_advance(l); return token_new(TK_NEQ,   "!=", line, col); }
            return token_new(TK_NOT, "!", line, col);

        case '<':
            if (c2 == '=') { lx_advance(l); return token_new(TK_LE,       "<=",  line, col); }
            if (c2 == '<') { lx_advance(l); return token_new(TK_BLSHIFT,  "<<",  line, col); }
            return token_new(TK_LT, "<", line, col);

        case '>':
            if (c2 == '=') { lx_advance(l); return token_new(TK_GE,       ">=",  line, col); }
            if (c2 == '>') { lx_advance(l); return token_new(TK_BRSHIFT,  ">>",  line, col); }
            return token_new(TK_GT, ">", line, col);

        /* dots and concat */
        case '.':
            if (c2 == '.') {
                lx_advance(l);
                if (lx_cur(l) == '.') { lx_advance(l); return token_new(TK_DOTS,   "...", line, col); }
                return token_new(TK_CONCAT, "..", line, col);
            }
            return token_new(TK_DOT, ".", line, col);

        /* null safety and pipeline */
        case '?':
            if (c2 == '.') { lx_advance(l); return token_new(TK_SAFE_NAV,  "?.", line, col); }
            if (c2 == '?') { lx_advance(l); return token_new(TK_NULL_COAL, "??", line, col); }
            return token_new(TK_QUESTION, "?", line, col);

        /* bitwise and pipeline */
        case '|':
            if (c2 == '>') { lx_advance(l); return token_new(TK_PIPE, "|>", line, col); }
            return token_new(TK_BOR, "|", line, col);

        case '&': return token_new(TK_BAND, "&", line, col);

        /* colon */
        case ':':
            if (c2 == ':') { lx_advance(l); return token_new(TK_DOUBLECOLON, "::", line, col); }
            return token_new(TK_COLON, ":", line, col);

        /* delimiters */
        case '(': return token_new(TK_LPAREN,    "(",  line, col);
        case ')': return token_new(TK_RPAREN,    ")",  line, col);
        case '{': return token_new(TK_LBRACE,    "{",  line, col);
        case '}': return token_new(TK_RBRACE,    "}",  line, col);
        case '[': return token_new(TK_LBRACKET,  "[",  line, col);
        case ']': return token_new(TK_RBRACKET,  "]",  line, col);
        case ';': return token_new(TK_SEMICOLON, ";",  line, col);
        case ',': return token_new(TK_COMMA,     ",",  line, col);

        default: {
            /* unknown character — report and skip */
            char msg[96];
            unsigned char uc = (unsigned char)c;
            int printable = (uc >= 0x20 && uc < 0x7f);
            if (printable) snprintf(msg, sizeof msg, "unexpected character '%c'", c);
            else snprintf(msg, sizeof msg,
                          "unexpected byte 0x%02X (only allowed inside strings and comments)", uc);
            lexer_error(l, LPP_E_UNEXPECTED_CHAR, line, col, msg);
            char val[2] = {printable ? c : '?', '\0'};
            return token_new(TK_NAME, val, line, col);
        }
    }

    (void)c3; /* suppress unused warning */
}

Token *lexer_next(Lexer *l) {

    /* return peeked token if any (it was stamped when it was scanned) */
    if (l->has_peeked) {
        Token *t      = l->peeked;
        l->peeked     = NULL;
        l->has_peeked = 0;
        return t;
    }

    int    had_space = 0;
    Token *t         = lexer_scan(l, &had_space);
    if (t) {
        t->space_before = had_space;
        t->off      = l->tok_start;      /* span: [tok_start, pos) and the */
        t->end_off  = l->pos;            /* position just past the token   */
        t->end_line = l->line;
        t->end_col  = l->col;
    }
    return t;
}

/* ============================================================
   PEEK — returns next token without consuming
   ============================================================ */
Token *lexer_peek(Lexer *l) {
    if (!l->has_peeked) {
        l->peeked     = lexer_next(l);
        l->has_peeked = 1;
    }
    return l->peeked;
}
