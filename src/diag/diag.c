/*
** src/diag/diag.c
** Lua++ diagnostics -- see diag.h.
** Copyright (c) 2025-2026 Noor AlHussain -- MIT License
**
** PURE: no stream, no file, no environment, no exit(). The only libc calls
** are the ones that work on memory (snprintf family, mem*, str*, malloc).
*/

#include "diag.h"

#include <stdarg.h>
#include <stdio.h>      /* snprintf / vsnprintf only: they write memory */
#include <stdlib.h>
#include <string.h>

/* ============================================================
   BUILDING A DIAGNOSTIC
   ============================================================ */

void lpp_diag_init(LppDiag *d, int code, LppSeverity sev, LppLevel lvl) {
    memset(d, 0, sizeof *d);
    d->code     = code;
    d->severity = sev;
    d->level    = lvl;
}

void lpp_diag_set_msg(LppDiag *d, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(d->msg, sizeof d->msg, fmt, ap);   /* truncates, never overruns */
    va_end(ap);
}

void lpp_code_str(int code, char out[12]) {
    snprintf(out, 12, "LPP%04d", code);
}

/* ============================================================
   OFFSETS <-> POSITIONS
   Counted exactly like lx_advance(): a '\n' starts a new line at
   column 1, every other BYTE advances the column by one.
   ============================================================ */

void lpp_span_from_offsets(const char *src, size_t len,
                           size_t off, size_t end_off, LppSpan *out) {
    if (off > len)     off     = len;
    if (end_off > len) end_off = len;
    if (end_off < off) end_off = off;

    out->off     = (unsigned)off;
    out->end_off = (unsigned)end_off;
    out->line    = out->end_line = 1;
    out->col     = out->end_col  = 1;

    int line = 1, col = 1;
    for (size_t i = 0; ; i++) {
        if (i == off) { out->line = line; out->col = col; }
        if (i == end_off) { out->end_line = line; out->end_col = col; return; }
        if (src[i] == '\n') { line++; col = 1; } else col++;
    }
}

size_t lpp_offset_from_linecol(const char *src, size_t len, int line, int col) {
    int l = 1, c = 1;
    for (size_t i = 0; i < len; i++) {
        if (l == line && c == col) return i;
        if (src[i] == '\n') { l++; c = 1; } else c++;
    }
    return len;
}

/* ============================================================
   THE BOUNDED SINK
   ============================================================ */

struct LppSink {
    LppDiag *items;
    size_t   n, cap, max_keep;
    size_t   dropped;
    size_t   errors;
};

LppSink *lpp_sink_new(size_t max_keep) {
    LppSink *s = (LppSink *)calloc(1, sizeof *s);
    if (!s) return NULL;
    if (max_keep < 1) max_keep = 1;
    if (max_keep > LPP_SINK_HARD_MAX) max_keep = LPP_SINK_HARD_MAX;
    s->max_keep = max_keep;
    return s;
}

void lpp_sink_free(LppSink *s) {
    if (!s) return;
    free(s->items);
    free(s);
}

int lpp_sink_emit(LppSink *s, const LppDiag *d) {
    if (!s || !d) return 0;
    if (d->severity == LPP_SEV_ERROR) s->errors++;
    if (s->n >= s->max_keep) { s->dropped++; return 0; }
    if (s->n == s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 4;
        if (nc > s->max_keep) nc = s->max_keep;
        LppDiag *p = (LppDiag *)realloc(s->items, nc * sizeof *p);
        if (!p) { s->dropped++; return 0; }       /* fail closed: count it, never abort */
        s->items = p;
        s->cap   = nc;
    }
    s->items[s->n++] = *d;
    return 1;
}

size_t lpp_sink_count  (const LppSink *s) { return s ? s->n       : 0; }
size_t lpp_sink_dropped(const LppSink *s) { return s ? s->dropped : 0; }
size_t lpp_sink_errors (const LppSink *s) { return s ? s->errors  : 0; }

const LppDiag *lpp_sink_at(const LppSink *s, size_t i) {
    return (s && i < s->n) ? &s->items[i] : NULL;
}

void lpp_sink_clear(LppSink *s) {
    if (!s) return;
    s->n = s->dropped = s->errors = 0;            /* keeps the buffer for reuse */
}

/* ============================================================
   RENDERING: the historical text, byte for byte
   (this is the code that used to live in parser.c as
   p_extract_source_line() / p_error_head(); the output did not change)
   ============================================================ */

/* Extract line `target_line` (1-indexed) from `src` into `out`
** (NUL-terminated, at most out_size-1 bytes). Lines longer than the buffer
** are cut and "..." is appended. Returns the length of the line before
** any cut, or 0 if the line does not exist (an EOF error past the last
** line). */
static int extract_line(const char *src, int target_line,
                        char *out, size_t out_size) {
    if (!src || target_line < 1 || out_size == 0) { out[0] = '\0'; return 0; }

    int line = 1;
    const char *line_start = src;
    const char *p = src;

    while (*p && line < target_line) {
        if (*p == '\n') { line++; line_start = p + 1; }
        p++;
    }
    if (line != target_line) { out[0] = '\0'; return 0; }

    const char *line_end = line_start;
    while (*line_end && *line_end != '\n') line_end++;

    int full_len  = (int)(line_end - line_start);
    int copy_len  = full_len;
    int truncated = 0;
    if ((size_t)copy_len >= out_size - 4) {       /* room for "..." + NUL */
        copy_len  = (int)out_size - 4;
        truncated = 1;
    }
    memcpy(out, line_start, (size_t)copy_len);
    if (truncated) {
        out[copy_len] = out[copy_len + 1] = out[copy_len + 2] = '.';
        copy_len += 3;
    }
    out[copy_len] = '\0';
    return full_len;
}

/* The source line and the message quote a file that may be hostile: an ESC
** byte in them would reach the terminal and rewrite its title or colours.
** Control bytes (C0 except tab, DEL) and C1 controls (U+0080..U+009F, two
** bytes in UTF-8) become '?', one '?' per byte so columns and the caret stay
** where they were. (The newer reporters in diag_report.c escape much more.) */
static void scrub_controls(char *s) {
    for (size_t i = 0; s[i]; i++) {
        unsigned char c = (unsigned char)s[i];
        if ((c < 0x20 && c != '\t') || c == 0x7F) s[i] = '?';
        else if (c == 0xC2 && (unsigned char)s[i + 1] >= 0x80 && (unsigned char)s[i + 1] <= 0x9F) {
            s[i] = '?'; s[i + 1] = '?'; i++;
        }
    }
}

size_t lpp_diag_render_legacy(const LppDiag *d, const char *src,
                              char *out, size_t cap) {
    /* The head was built into a 256-byte buffer for parser errors and a
    ** 512-byte one for lexer errors; keeping both sizes keeps even the
    ** over-long messages identical. */
    char   head[512];
    int    is_parse = (d->level == LPP_LVL_AST);
    size_t head_cap = is_parse ? 256 : 512;
    snprintf(head, head_cap, "%s [Line %d:%d]: %s",
             is_parse ? "Parse Error" : "Lexer Error",
             d->span.line, d->span.col, d->msg);
    scrub_controls(head);

    char srcline[256];
    int  full_len = src ? extract_line(src, d->span.line, srcline, sizeof srcline) : 0;
    if (full_len > 0) scrub_controls(srcline);

    if (full_len > 0 && srcline[0] != '\0') {
        /* columns are 1-indexed; keep the caret inside the text we show */
        int caret_col = d->span.col > 0 ? d->span.col - 1 : 0;
        int shown_len = (int)strlen(srcline);
        if (caret_col > shown_len) caret_col = shown_len;

        char caret[256];
        int  n = 0;
        for (; n < caret_col && n < (int)sizeof(caret) - 2; n++) caret[n] = ' ';
        caret[n++] = '^';
        caret[n]   = '\0';

        return (size_t)snprintf(out, cap, "%s\n  %s\n  %s", head, srcline, caret);
    }
    return (size_t)snprintf(out, cap, "%s", head);
}

/* ============================================================
   FIX-ITS
   ============================================================ */

size_t lpp_diag_apply_fix(const LppDiag *d, const char *src, size_t len,
                          char *out, size_t cap) {
    if (!d || !d->has_fix || !src) return (size_t)-1;
    size_t a  = d->fix_span.off;
    size_t b  = d->fix_span.end_off;
    size_t tl = strlen(d->fix_text);
    if (a > b || b > len) return (size_t)-1;

    size_t need = len - (b - a) + tl;
    if (cap > 0) {
        const char  *part[3] = { src, d->fix_text, src + b };
        const size_t plen[3] = { a,   tl,          len - b  };
        size_t w = 0;
        for (int i = 0; i < 3; i++) {
            size_t room = cap - 1 - w;
            size_t k    = plen[i] < room ? plen[i] : room;
            memcpy(out + w, part[i], k);
            w += k;
        }
        out[w] = '\0';
    }
    return need;
}
