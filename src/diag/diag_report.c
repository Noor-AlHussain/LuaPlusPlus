/*
** src/diag/diag_report.c -- reporters over LppDiag: human, JSON, SARIF 2.1.0.
** Copyright (c) 2025-2026 Noor AlHussain -- MIT License
**
** PURE: every function renders into a caller buffer. No stream, no file, no
** environment, no exit(). See diag.h for the contract (safe to print, units).
*/

#include "diag.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================
   A WRITER WITH snprintf SEMANTICS
   ============================================================ */

typedef struct { char *buf; size_t cap, len; } W;

static void w_put(W *w, const char *s, size_t n) {
    if (w->cap > 0 && w->len < w->cap - 1) {
        size_t room = w->cap - 1 - w->len;
        memcpy(w->buf + w->len, s, n < room ? n : room);
    }
    w->len += n;
}
static void w_str(W *w, const char *s)  { w_put(w, s, strlen(s)); }
static void w_ch (W *w, char c)         { w_put(w, &c, 1); }
static void w_num(W *w, long long v)    { char t[32]; int n = snprintf(t, sizeof t, "%lld", v); w_put(w, t, (size_t)n); }
static void w_pad(W *w, char c, size_t n) { while (n--) w_ch(w, c); }
static size_t w_done(W *w) {
    if (w->cap > 0) w->buf[w->len < w->cap ? w->len : w->cap - 1] = '\0';
    return w->len;
}

/* ============================================================
   UTF-8 AND WHAT IS UNSAFE TO PRINT
   ============================================================ */

/* Decode the code point at s[i] (i < n). Returns the bytes consumed (>= 1).
** *cp is the code point, or -1 for an invalid byte (consumed alone). Strict:
** no overlong forms, no surrogates, nothing above U+10FFFF. */
static int u8_next(const unsigned char *s, size_t n, size_t i, long *cp) {
    unsigned char b = s[i];
    if (b < 0x80) { *cp = b; return 1; }
    int need = 0; long v = 0; unsigned char lo = 0x80, hi = 0xBF;
    if      (b >= 0xC2 && b <= 0xDF) { need = 1; v = b & 0x1F; }
    else if (b >= 0xE0 && b <= 0xEF) { need = 2; v = b & 0x0F; if (b == 0xE0) lo = 0xA0; if (b == 0xED) hi = 0x9F; }
    else if (b >= 0xF0 && b <= 0xF4) { need = 3; v = b & 0x07; if (b == 0xF0) lo = 0x90; if (b == 0xF4) hi = 0x8F; }
    else { *cp = -1; return 1; }
    if (i + (size_t)need >= n) { *cp = -1; return 1; }       /* truncated sequence */
    for (int k = 1; k <= need; k++) {
        unsigned char c = s[i + (size_t)k];
        if (c < (k == 1 ? lo : 0x80) || c > (k == 1 ? hi : 0xBF)) { *cp = -1; return 1; }
        v = (v << 6) | (c & 0x3F);
    }
    *cp = v;
    return need + 1;
}

/* Characters that must never reach a terminal or a log viewer raw: C0 (and
** DEL), C1, soft hyphen, the Arabic letter mark, zero-width and directional
** marks, line/paragraph separators and bidi embeddings/overrides/isolates,
** the invisible operators, the byte-order mark, interlinear annotation and
** the tag block. */
static int cp_is_unsafe(long cp) {
    return cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F) || cp == 0xAD || cp == 0x61C ||
           (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x2028 && cp <= 0x202E) ||
           (cp >= 0x2060 && cp <= 0x206F) || cp == 0xFEFF || (cp >= 0xFFF9 && cp <= 0xFFFB) ||
           (cp >= 0xE0000 && cp <= 0xE007F);
}

/* Escaped single-line text for the human report: tab -> space, unsafe ->
** <U+XXXX>, invalid byte -> <0xNN>, everything else as it came. */
static void w_safe(W *w, const char *s, size_t n) {
    const unsigned char *u = (const unsigned char *)s;
    for (size_t i = 0; i < n; ) {
        long cp; int k = u8_next(u, n, i, &cp);
        char t[24];
        if (cp < 0)               { snprintf(t, sizeof t, "<0x%02X>", u[i]); w_str(w, t); }
        else if (cp == '\t')      { w_ch(w, ' '); }
        else if (cp_is_unsafe(cp)){ snprintf(t, sizeof t, "<U+%04lX>", cp); w_str(w, t); }
        else                      { w_put(w, s + i, (size_t)k); }
        i += (size_t)k;
    }
}

/* A JSON string, always valid: quotes, backslashes and control characters
** escaped, every unsafe code point as \uXXXX (a surrogate pair above the BMP),
** invalid UTF-8 as \ufffd. */
static void w_json(W *w, const char *s, size_t n) {
    const unsigned char *u = (const unsigned char *)s;
    w_ch(w, '"');
    for (size_t i = 0; i < n; ) {
        unsigned char c = u[i];
        if (c == '"')  { w_str(w, "\\\""); i++; continue; }
        if (c == '\\') { w_str(w, "\\\\"); i++; continue; }
        if (c == '\n') { w_str(w, "\\n");  i++; continue; }
        if (c == '\r') { w_str(w, "\\r");  i++; continue; }
        if (c == '\t') { w_str(w, "\\t");  i++; continue; }
        long cp; int k = u8_next(u, n, i, &cp);
        char t[24];
        if (cp < 0) { w_str(w, "\\ufffd"); }
        else if (cp_is_unsafe(cp)) {
            if (cp > 0xFFFF) {
                long v = cp - 0x10000;
                snprintf(t, sizeof t, "\\u%04lx\\u%04lx", 0xD800 + (v >> 10), 0xDC00 + (v & 0x3FF));
            } else snprintf(t, sizeof t, "\\u%04lx", cp);
            w_str(w, t);
        } else w_put(w, s + i, (size_t)k);
        i += (size_t)k;
    }
    w_ch(w, '"');
}
static void w_jsonz(W *w, const char *s) { w_json(w, s, strlen(s)); }

/* A URI reference: unreserved characters and '/' as they are, the rest %XX. */
static void w_uri(W *w, const char *s) {
    static const char hex[] = "0123456789ABCDEF";
    w_ch(w, '"');
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        unsigned char c = *p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '.' || c == '_' || c == '~' || c == '/') w_ch(w, (char)c);
        else { w_ch(w, '%'); w_ch(w, hex[c >> 4]); w_ch(w, hex[c & 15]); }
    }
    w_ch(w, '"');
}

/* ============================================================
   POSITIONS
   ============================================================ */

#define LINE_WIN   1024     /* bytes looked at on each side of a span when quoting a line */
#define COL_SCAN   65536    /* longest line prefix scanned to count code points            */

/* The 1-based code-point column of src[off], given its byte column on the line. */
static long cp_col(const LppReportCtx *c, size_t off, int byte_col) {
    if (byte_col < 1) byte_col = 1;
    size_t back = (size_t)(byte_col - 1);
    if (!c || !c->src || back > COL_SCAN || back > off || off > c->len) return byte_col;
    const unsigned char *u = (const unsigned char *)c->src;
    long n = 0;
    for (size_t i = off - back; i < off; ) { long cp; i += (size_t)u8_next(u, c->len, i, &cp); n++; }
    return n + 1;
}

/* The line containing src[off], bounded to LINE_WIN bytes each side. */
static void line_bounds(const LppReportCtx *c, size_t off, size_t *ls, size_t *le, int *cut_l, int *cut_r) {
    const char *s = c->src; size_t len = c->len;
    if (off > len) off = len;
    size_t lo = off > LINE_WIN ? off - LINE_WIN : 0, i = off;
    while (i > lo && s[i - 1] != '\n') i--;
    *cut_l = (i > 0 && s[i - 1] != '\n');
    size_t hi = (off + LINE_WIN < len) ? off + LINE_WIN : len, j = off;
    while (j < hi && s[j] != '\n' && s[j] != '\r') j++;
    *cut_r = (j < len && s[j] != '\n' && s[j] != '\r');
    *ls = i; *le = j;
}

/* ============================================================
   TITLES AND FINGERPRINTS
   ============================================================ */

const char *lpp_code_title(int code) {
    switch (code) {
        case LPP_E_UTF16:               return "UTF-16 source file";
        case LPP_E_NUL_BYTE:            return "NUL byte in source";
        case LPP_E_UNTERMINATED_STRING: return "Unterminated string literal";
        case LPP_E_STRING_TOO_LONG:     return "String literal too long";
        case LPP_E_NUL_ESCAPE:          return "NUL escape in string";
        case LPP_E_NUMBER_TOO_LONG:     return "Number literal too long";
        case LPP_E_NAME_TOO_LONG:       return "Name too long";
        case LPP_E_UNEXPECTED_CHAR:     return "Unexpected character";
        case LPP_E_EXPECTED_TOKEN:      return "Expected token";
        case LPP_E_UNEXPECTED_COLON:    return "Unexpected colon";
        case LPP_E_EXPECTED_EXPR:       return "Expected expression";
        case LPP_E_METHOD_NEEDS_PAREN:  return "Method call needs parentheses";
        case LPP_E_EXPECTED_VAR_NAME:   return "Expected variable name";
        case LPP_E_EXPECTED_ENUM_NAME:  return "Expected enum member name";
        case LPP_E_STRAY_CLOSER:        return "Closes nothing";
        default:                        return "";
    }
}

static uint64_t fnv(uint64_t h, const void *p, size_t n) {
    const unsigned char *u = (const unsigned char *)p;
    for (size_t i = 0; i < n; i++) { h ^= u[i]; h *= 0x100000001b3ULL; }
    return h;
}

void lpp_diag_fingerprint(const LppDiag *d, const LppReportCtx *c, char out[17]) {
    uint64_t h = 0xcbf29ce484222325ULL;
    char t[16];
    int n = snprintf(t, sizeof t, "%d|", d->code);
    h = fnv(h, t, (size_t)n);
    if (c && c->src && c->len) {
        size_t ls, le; int cl, cr;
        line_bounds(c, d->span.off, &ls, &le, &cl, &cr);
        while (ls < le && (c->src[ls] == ' ' || c->src[ls] == '\t')) ls++;
        while (le > ls && (c->src[le - 1] == ' ' || c->src[le - 1] == '\t')) le--;
        h = fnv(h, c->src + ls, le - ls);
    }
    snprintf(out, 17, "%016llx", (unsigned long long)h);
}

/* The fingerprints of every diagnostic in the sink, each with an occurrence
** counter so two identical findings on identical lines stay distinct without
** depending on their position. Each fingerprint is computed ONCE (the sink
** holds at most LPP_SINK_HARD_MAX); only 16-byte compares are quadratic. */
typedef struct { char s[32]; } Fp;

static void fp_all(const LppSink *s, const LppReportCtx *c, Fp *out) {
    size_t n = lpp_sink_count(s);
    for (size_t i = 0; i < n; i++) {
        char base[17];
        int occ = 0;
        lpp_diag_fingerprint(lpp_sink_at(s, i), c, base);
        for (size_t k = 0; k < i; k++) if (memcmp(out[k].s, base, 16) == 0) occ++;
        snprintf(out[i].s, sizeof out[i].s, "%s:%d", base, occ);
    }
}

/* ============================================================
   THE HUMAN REPORT
   ============================================================ */

#define MAX_CELLS  (2 * LINE_WIN * 8 + 64)
#define WIN_CELLS  100

typedef struct {
    char     text[MAX_CELLS + 16];
    uint16_t cellb[MAX_CELLS + 16];     /* display cell -> byte index into text */
    int      ncells;
    size_t   tlen;
} Disp;

static void d_cell(Disp *d, char ch) {
    if (d->ncells >= MAX_CELLS) return;
    d->cellb[d->ncells++] = (uint16_t)d->tlen;
    d->text[d->tlen++] = ch;
}
static void d_ascii(Disp *d, const char *s) { while (*s) d_cell(d, *s++); }

/* Display form of src[ls,le): one cell per code point, escapes expand to
** several. *c0 / *c1 receive the cell index of byte offsets t0 / t1. */
static void disp_build(Disp *d, const LppReportCtx *c, size_t ls, size_t le,
                       size_t t0, size_t t1, int *c0, int *c1) {
    const unsigned char *u = (const unsigned char *)c->src;
    int got0 = 0, got1 = 0;
    d->ncells = 0; d->tlen = 0;
    for (size_t i = ls; i < le && d->ncells < MAX_CELLS - 12; ) {
        if (!got0 && i >= t0) { *c0 = d->ncells; got0 = 1; }
        if (!got1 && i >= t1) { *c1 = d->ncells; got1 = 1; }
        long cp; int k = u8_next(u, c->len, i, &cp);
        char t[24];
        if (cp == '\t')               d_ascii(d, "    ");
        else if (cp < 0)            { snprintf(t, sizeof t, "<0x%02X>", u[i]); d_ascii(d, t); }
        else if (cp_is_unsafe(cp))  { snprintf(t, sizeof t, "<U+%04lX>", cp); d_ascii(d, t); }
        else if (d->ncells < MAX_CELLS) {
            d->cellb[d->ncells++] = (uint16_t)d->tlen;
            memcpy(d->text + d->tlen, c->src + i, (size_t)k);
            d->tlen += (size_t)k;
        }
        i += (size_t)k;
    }
    if (!got0) *c0 = d->ncells;
    if (!got1) *c1 = d->ncells;
    d->cellb[d->ncells] = (uint16_t)d->tlen;
}

static int digits_of(long v) { int n = 1; while (v >= 10) { v /= 10; n++; } return n; }

static const char *sev_name(LppSeverity s) {
    return s == LPP_SEV_ERROR ? "error" : s == LPP_SEV_WARNING ? "warning" : s == LPP_SEV_NOTE ? "note" : "help";
}

static void snippet(W *w, const LppReportCtx *c, const LppSpan *sp, int gutter, char mark) {
    const char *file = (c && c->file) ? c->file : "<input>";
    long line = sp->line < 1 ? 1 : sp->line;
    w_pad(w, ' ', (size_t)gutter); w_str(w, "--> ");
    w_safe(w, file, strlen(file));
    w_ch(w, ':'); w_num(w, line); w_ch(w, ':'); w_num(w, cp_col(c, sp->off, sp->col)); w_ch(w, '\n');
    if (!c || !c->src || sp->line < 1) return;

    size_t ls, le; int cl, cr;
    line_bounds(c, sp->off, &ls, &le, &cl, &cr);
    Disp *d = (Disp *)malloc(sizeof *d);
    if (!d) return;                                     /* fail closed: the header alone is still true */
    size_t t1 = (sp->end_line != sp->line || sp->end_off > le) ? le : sp->end_off;
    int sc = 0, ec = 0;
    disp_build(d, c, ls, le, sp->off, t1, &sc, &ec);

    int a = 0, b = d->ncells;                            /* the window of cells we print */
    if (d->ncells > WIN_CELLS) {
        a = sc > 30 ? sc - 30 : 0;
        b = a + WIN_CELLS < d->ncells ? a + WIN_CELLS : d->ncells;
        if (sc >= b) { b = sc + 1 < d->ncells ? sc + 1 : d->ncells; a = b > WIN_CELLS ? b - WIN_CELLS : 0; }
    }
    int left = (a > 0) || cl, right = (b < d->ncells) || cr;
    int width = ec - sc; if (width < 1) width = 1;
    if (sc + width > b) width = b - sc > 0 ? b - sc : 1;

    w_pad(w, ' ', (size_t)gutter); w_str(w, " |\n");
    w_pad(w, ' ', (size_t)(gutter - digits_of(line))); w_num(w, line); w_str(w, " | ");
    if (left) w_str(w, "...");
    w_put(w, d->text + d->cellb[a], (size_t)(d->cellb[b] - d->cellb[a]));
    if (right) w_str(w, "...");
    w_ch(w, '\n');
    w_pad(w, ' ', (size_t)gutter); w_str(w, " | ");
    w_pad(w, ' ', (size_t)((left ? 3 : 0) + (sc - a)));
    w_pad(w, mark, (size_t)width);
    w_ch(w, '\n');
    free(d);
}

/* "insert `x` at 2:14" / "delete 2:3..2:6" / "replace 2:3..2:6 with `x`" */
static void fix_text(W *w, const LppDiag *d, const LppReportCtx *c) {
    const LppSpan *f = &d->fix_span;
    long l0 = f->line < 1 ? 1 : f->line, c0 = cp_col(c, f->off, f->col);
    long l1 = f->end_line < 1 ? 1 : f->end_line, c1 = cp_col(c, f->end_off, f->end_col);
    size_t tl = strlen(d->fix_text);
    if (f->off == f->end_off) {
        w_str(w, "insert `"); w_safe(w, d->fix_text, tl); w_str(w, "` at ");
        w_num(w, l0); w_ch(w, ':'); w_num(w, c0);
    } else {
        w_str(w, tl ? "replace " : "delete ");
        w_num(w, l0); w_ch(w, ':'); w_num(w, c0); w_str(w, ".."); w_num(w, l1); w_ch(w, ':'); w_num(w, c1);
        if (tl) { w_str(w, " with `"); w_safe(w, d->fix_text, tl); w_ch(w, '`'); }
    }
}

static const char *fix_kind_name(LppFixKind k) {
    return k == LPP_FIX_MACHINE ? "machine-applicable" : k == LPP_FIX_MAYBE ? "maybe-incorrect" : "suggestion";
}

size_t lpp_render_human(const LppDiag *d, const LppReportCtx *c, char *out, size_t cap) {
    W w = { out, cap, 0 };
    char code[12];
    lpp_code_str(d->code, code);
    w_str(&w, sev_name(d->severity)); w_ch(&w, '['); w_str(&w, code); w_str(&w, "]: ");
    w_safe(&w, d->msg, strlen(d->msg)); w_ch(&w, '\n');

    int gutter = digits_of(d->span.line < 1 ? 1 : d->span.line);
    if (d->has_related) {
        int g2 = digits_of(d->related_span.line < 1 ? 1 : d->related_span.line);
        if (g2 > gutter) gutter = g2;
    }
    snippet(&w, c, &d->span, gutter, '^');
    if (d->note[0]) { w_str(&w, "note: "); w_safe(&w, d->note, strlen(d->note)); w_ch(&w, '\n'); }
    if (d->has_related) {
        w_str(&w, "note: "); w_safe(&w, d->related, strlen(d->related)); w_ch(&w, '\n');
        snippet(&w, c, &d->related_span, gutter, '-');
    }
    if (d->has_fix) {
        w_str(&w, "help: "); fix_text(&w, d, c);
        w_str(&w, " ["); w_str(&w, fix_kind_name(d->fix_kind)); w_str(&w, "]\n");
    }
    return w_done(&w);
}

/* ============================================================
   JSON
   ============================================================ */

static const char *LVL_NAME[] = { "bytes", "tokens", "ast", "semantic", "values", "trace", "machine" };

static void w_region(W *w, const LppReportCtx *c, const LppSpan *sp) {
    long bom = c ? c->bom_len : 0;
    long l0 = sp->line < 1 ? 1 : sp->line, l1 = sp->end_line < 1 ? 1 : sp->end_line;
    w_str(w, "{\"startLine\":");   w_num(w, l0);
    w_str(w, ",\"startColumn\":"); w_num(w, cp_col(c, sp->off, sp->col));
    w_str(w, ",\"endLine\":");     w_num(w, l1);
    w_str(w, ",\"endColumn\":");   w_num(w, cp_col(c, sp->end_off, sp->end_col));
    w_str(w, ",\"byteOffset\":");  w_num(w, bom + (long)sp->off);
    w_str(w, ",\"byteLength\":");  w_num(w, (long)sp->end_off - (long)sp->off);
    w_ch(w, '}');
}

char *lpp_render_human_alloc(const LppDiag *d, const LppReportCtx *c) {
    size_t need = lpp_render_human(d, c, NULL, 0);
    char  *b    = (char *)malloc(need + 1);
    if (b) lpp_render_human(d, c, b, need + 1);
    return b;
}

size_t lpp_render_json(const LppSink *s, const LppReportCtx *c, char *out, size_t cap) {
    W w = { out, cap, 0 };
    const char *file = (c && c->file) ? c->file : "<input>";
    w_str(&w, "{\"format\":\"lppdiag/1\",\"file\":"); w_jsonz(&w, file);
    w_str(&w, ",\"bomLength\":"); w_num(&w, c ? c->bom_len : 0);
    w_str(&w, ",\"errors\":");    w_num(&w, (long long)lpp_sink_errors(s));
    w_str(&w, ",\"dropped\":");   w_num(&w, (long long)lpp_sink_dropped(s));
    w_str(&w, ",\"diagnostics\":[");
    Fp fps[LPP_SINK_HARD_MAX];
    fp_all(s, c, fps);
    for (size_t i = 0; i < lpp_sink_count(s); i++) {
        const LppDiag *d = lpp_sink_at(s, i);
        char code[12];
        const char *fp = fps[i].s;
        lpp_code_str(d->code, code);
        if (i) w_ch(&w, ',');
        w_str(&w, "{\"code\":");     w_jsonz(&w, code);
        w_str(&w, ",\"title\":");     w_jsonz(&w, lpp_code_title(d->code));
        w_str(&w, ",\"severity\":");  w_jsonz(&w, sev_name(d->severity));
        w_str(&w, ",\"level\":");     w_jsonz(&w, LVL_NAME[d->level]);
        w_str(&w, ",\"message\":");   w_jsonz(&w, d->msg);
        w_str(&w, ",\"region\":");    w_region(&w, c, &d->span);
        if (d->note[0]) { w_str(&w, ",\"note\":"); w_jsonz(&w, d->note); }
        if (d->has_related) {
            w_str(&w, ",\"related\":{\"message\":"); w_jsonz(&w, d->related);
            w_str(&w, ",\"region\":"); w_region(&w, c, &d->related_span); w_ch(&w, '}');
        }
        if (d->has_fix) {
            w_str(&w, ",\"fix\":{\"kind\":"); w_jsonz(&w, d->fix_kind == LPP_FIX_MACHINE ? "machine" : d->fix_kind == LPP_FIX_MAYBE ? "maybe" : "hint");
            w_str(&w, ",\"region\":"); w_region(&w, c, &d->fix_span);
            w_str(&w, ",\"text\":");   w_jsonz(&w, d->fix_text); w_ch(&w, '}');
        }
        w_str(&w, ",\"fingerprint\":"); w_jsonz(&w, fp);
        w_ch(&w, '}');
    }
    w_str(&w, "]}\n");
    return w_done(&w);
}

/* ============================================================
   SARIF 2.1.0
   ============================================================ */

static const char *sev_sarif(LppSeverity s) { return s == LPP_SEV_ERROR ? "error" : s == LPP_SEV_WARNING ? "warning" : "note"; }

static void w_physical(W *w, const LppReportCtx *c, const char *file, const LppSpan *sp) {
    w_str(w, "{\"artifactLocation\":{\"uri\":"); w_uri(w, file);
    w_str(w, ",\"index\":0},\"region\":"); w_region(w, c, sp); w_ch(w, '}');
}

size_t lpp_render_sarif(const LppSink *s, const LppReportCtx *c, char *out, size_t cap) {
    W w = { out, cap, 0 };
    const char *file = (c && c->file) ? c->file : "<input>";
    size_t n = lpp_sink_count(s);

    /* the distinct rules, in first-seen order */
    int codes[64]; size_t nrules = 0;
    for (size_t i = 0; i < n; i++) {
        int code = lpp_sink_at(s, i)->code, seen = 0;
        for (size_t k = 0; k < nrules; k++) if (codes[k] == code) { seen = 1; break; }
        if (!seen && nrules < 64) codes[nrules++] = code;
    }

    w_str(&w, "{\"$schema\":\"https://json.schemastore.org/sarif-2.1.0.json\",\"version\":\"2.1.0\",\"runs\":[{");
    w_str(&w, "\"tool\":{\"driver\":{\"name\":\"lppdb\"");
    if (c && c->tool_version) { w_str(&w, ",\"version\":"); w_jsonz(&w, c->tool_version); }
    w_str(&w, ",\"rules\":[");
    for (size_t k = 0; k < nrules; k++) {
        char code[12];
        lpp_code_str(codes[k], code);
        if (k) w_ch(&w, ',');
        w_str(&w, "{\"id\":"); w_jsonz(&w, code);
        w_str(&w, ",\"shortDescription\":{\"text\":"); w_jsonz(&w, lpp_code_title(codes[k]));
        w_str(&w, "}}");
    }
    w_str(&w, "]}},\"columnKind\":\"unicodeCodePoints\",\"artifacts\":[{\"location\":{\"uri\":");
    w_uri(&w, file);
    w_str(&w, "},\"length\":"); w_num(&w, (long long)(c ? c->len : 0) + (c ? c->bom_len : 0));
    w_str(&w, "}],\"results\":[");
    Fp fps[LPP_SINK_HARD_MAX];
    fp_all(s, c, fps);
    for (size_t i = 0; i < n; i++) {
        const LppDiag *d = lpp_sink_at(s, i);
        char code[12];
        const char *fp = fps[i].s;
        long ri = -1;                      /* a code past the 64 listed rules simply has no ruleIndex */
        lpp_code_str(d->code, code);
        for (size_t k = 0; k < nrules; k++) if (codes[k] == d->code) ri = (long)k;
        if (i) w_ch(&w, ',');
        w_str(&w, "{\"ruleId\":"); w_jsonz(&w, code);
        if (ri >= 0) { w_str(&w, ",\"ruleIndex\":"); w_num(&w, ri); }
        w_str(&w, ",\"level\":"); w_jsonz(&w, sev_sarif(d->severity));
        w_str(&w, ",\"message\":{\"text\":"); w_jsonz(&w, d->msg);
        w_str(&w, "},\"locations\":[{\"physicalLocation\":"); w_physical(&w, c, file, &d->span);
        w_str(&w, "}]");
        if (d->has_related) {
            w_str(&w, ",\"relatedLocations\":[{\"id\":1,\"message\":{\"text\":"); w_jsonz(&w, d->related);
            w_str(&w, "},\"physicalLocation\":"); w_physical(&w, c, file, &d->related_span); w_str(&w, "}]");
        }
        if (d->has_fix) {
            char desc[200];
            W dw = { desc, sizeof desc, 0 };
            fix_text(&dw, d, c);
            w_done(&dw);
            w_str(&w, ",\"fixes\":[{\"description\":{\"text\":"); w_jsonz(&w, desc);
            w_str(&w, "},\"artifactChanges\":[{\"artifactLocation\":{\"uri\":"); w_uri(&w, file);
            w_str(&w, ",\"index\":0},\"replacements\":[{\"deletedRegion\":"); w_region(&w, c, &d->fix_span);
            w_str(&w, ",\"insertedContent\":{\"text\":"); w_jsonz(&w, d->fix_text);
            w_str(&w, "}}]}],\"properties\":{\"lppFixKind\":");
            w_jsonz(&w, d->fix_kind == LPP_FIX_MACHINE ? "machine" : d->fix_kind == LPP_FIX_MAYBE ? "maybe" : "hint");
            w_str(&w, "}}]");
        }
        w_str(&w, ",\"partialFingerprints\":{\"lppdiag/v1\":"); w_jsonz(&w, fp); w_str(&w, "}}");
    }
    w_str(&w, "]}]}\n");
    return w_done(&w);
}
