/*
** src/transpiler2/codegen/codegen.c
** Lua++ Professional Transpiler v2 — Code Generator
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
*/

#include "codegen.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

/* ============================================================
   LINE COUNTER
   ============================================================ */

int codegen_count_lines(const char *src) {
    if (!src) return 0;
    int lines = 1;
    for (const char *p = src; *p; p++)
        if (*p == '\n') lines++;
    return lines;
}

/* ============================================================
   BASIC VALIDATION
   Checks: balanced do/end, function/end, if/end
   ============================================================ */

bool codegen_validate(const char *src, char *err_out,
                      size_t err_size) {
    if (!src) return true;

    int depth = 0;
    int line  = 1;
    const char *p = src;

    while (*p) {
        /* skip strings */
        if (*p == '"' || *p == '\'') {
            char q = *p++;
            while (*p && *p != q) {
                if (*p == '\\') p++;
                if (*p == '\n') line++;
                if (*p) p++;
            }
            if (*p) p++;
            continue;
        }

        /* skip line comments */
        if (*p == '-' && *(p+1) == '-') {
            while (*p && *p != '\n') p++;
            continue;
        }

        /* track newlines */
        if (*p == '\n') { line++; p++; continue; }

        /* keyword matching helper */
#define KW(word) (strncmp(p, word, sizeof(word)-1) == 0 && \
                  !isalnum((unsigned char)p[sizeof(word)-1]) && \
                  p[sizeof(word)-1] != '_')

        if (KW("function") || KW("do") || KW("then") || KW("repeat"))
            depth++;
        else if (KW("end") || KW("until"))
            depth--;

#undef KW

        if (depth < 0) {
            if (err_out)
                snprintf(err_out, err_size,
                         "unmatched 'end' at line %d", line);
            return false;
        }

        p++;
    }

    if (depth != 0) {
        if (err_out)
            snprintf(err_out, err_size,
                     "unclosed block: %d 'end' missing", depth);
        return false;
    }

    return true;
}

/* ============================================================
   MINIFIER
   Strips comments and collapses whitespace
   ============================================================ */

char *codegen_minify(const char *src) {
    if (!src) return strdup("");

    size_t  src_len = strlen(src);
    char   *out     = malloc(src_len + 1);
    size_t  oi      = 0;
    bool    in_str  = false;
    char    str_q   = 0;
    bool    prev_ws = false;
    bool    at_nl   = true;

    const char *p = src;
    while (*p) {
        /* inside string literal — pass through verbatim */
        if (in_str) {
            if (*p == '\\' && *(p+1)) {
                out[oi++] = *p++;
                out[oi++] = *p++;
                continue;
            }
            if (*p == str_q) in_str = false;
            out[oi++] = *p++;
            continue;
        }

        /* start of string */
        if (*p == '"' || *p == '\'') {
            in_str = true;
            str_q  = *p;
            prev_ws = at_nl = false;
            out[oi++] = *p++;
            continue;
        }

        /* line comment: -- ... */
        if (*p == '-' && *(p+1) == '-') {
            while (*p && *p != '\n') p++;
            continue;
        }

        /* newline → single space (preserve structure) */
        if (*p == '\n') {
            if (!prev_ws && oi > 0) {
                out[oi++] = '\n';
                prev_ws = true;
            }
            at_nl = true;
            p++;
            continue;
        }

        /* other whitespace → single space */
        if (isspace((unsigned char)*p)) {
            if (!prev_ws && oi > 0) {
                out[oi++] = ' ';
                prev_ws = true;
            }
            p++;
            continue;
        }

        prev_ws = false;
        at_nl   = false;
        out[oi++] = *p++;
    }

    out[oi] = '\0';
    return out;
}

/* ============================================================
   FINALIZE
   ============================================================ */

CodegenResult codegen_finalize(char *buf_code, CodegenOpts opts) {
    CodegenResult r;
    r.code       = buf_code;
    r.valid      = true;
    r.error[0]   = '\0';
    r.line_count = 0;

    if (!buf_code) {
        r.code  = strdup("");
        r.valid = false;
        return r;
    }

    /* Minify if requested */
    if (opts.minify) {
        char *min = codegen_minify(buf_code);
        free(buf_code);
        r.code = min;
    }

    /* Validate */
    if (opts.validate) {
        r.valid = codegen_validate(r.code, r.error, sizeof(r.error));
    } else {
        r.valid = true;
    }

    r.line_count = codegen_count_lines(r.code);
    return r;
}

void codegen_result_destroy(CodegenResult r) {
    free(r.code);
}
