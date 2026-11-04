/*
** src/transpiler2/core/emit.c
** Lua++ Professional Transpiler v2 — Output Emit Buffer
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
*/

#include "emit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <stdint.h>

/* ============================================================
   INTERNAL: grow buffer to fit at least `need` more bytes
   ============================================================ */

static bool buf_ensure(EmitBuffer *buf, size_t need) {
    if (buf->oom) return false;
    size_t required = buf->size + need + 1; /* +1 for NUL */
    if (required < buf->size) { buf->oom = true; return false; }   /* size_t overflow */
    if (required <= buf->cap) return true;
    size_t new_cap = buf->cap ? buf->cap : EMIT_INITIAL_CAP;
    while (new_cap < required) {
        if (new_cap > SIZE_MAX / 2) { buf->oom = true; return false; }
        new_cap *= 2;
    }
    char *grown = realloc(buf->data, new_cap);
    if (!grown) { buf->oom = true; return false; }   /* the old block is still valid */
    buf->data = grown;
    buf->cap  = new_cap;
    return true;
}

/* ============================================================
   LIFECYCLE
   ============================================================ */

EmitBuffer *emit_buf_create(int indent_size) {
    EmitBuffer *buf = calloc(1, sizeof(EmitBuffer));
    buf->cap         = EMIT_INITIAL_CAP;
    buf->data        = malloc(buf->cap);
    if (buf->data) buf->data[0] = '\0';
    else { buf->oom = true; buf->cap = 0; }
    buf->size        = 0;
    buf->indent      = 0;
    buf->lua_line    = 1;
    buf->indent_size = (indent_size > 0) ? indent_size : 4;
    buf->at_line_start = true;
    return buf;
}

void emit_buf_destroy(EmitBuffer *buf) {
    if (!buf) return;
    free(buf->data);
    free(buf);
}

char *emit_buf_take(EmitBuffer *buf) {
    if (!buf) return NULL;
    if (!buf_ensure(buf, 1)) return NULL;   /* never hand back truncated code */
    /* ensure NUL terminator */
    buf->data[buf->size] = '\0';
    char *result = buf->data;
    buf->data = malloc(EMIT_INITIAL_CAP);
    if (!buf->data) {                        /* result is complete; later writes are dropped */
        buf->oom = true; buf->size = 0; buf->cap = 0;
        return result;
    }
    buf->data[0] = '\0';
    buf->size = 0;
    buf->cap  = EMIT_INITIAL_CAP;
    return result;
}

const char *emit_buf_cstr(EmitBuffer *buf) {
    if (!buf_ensure(buf, 1)) return "";      /* a buffer that ran out of memory has no usable text */
    buf->data[buf->size] = '\0';
    return buf->data;
}

void emit_buf_reset(EmitBuffer *buf) {
    buf->size          = 0;
    buf->indent        = 0;
    buf->lua_line      = 1;
    buf->at_line_start = true;
    if (buf->data) buf->data[0] = '\0';
}

size_t emit_buf_size(EmitBuffer *buf) { return buf->size; }
bool   emit_buf_oom(EmitBuffer *buf)  { return buf && buf->oom; }
int    emit_buf_line(EmitBuffer *buf) { return buf->lua_line; }

/* ============================================================
   RAW OUTPUT
   ============================================================ */

void emit_raw_n(EmitBuffer *buf, const char *s, size_t n) {
    if (!s || n == 0) return;
    if (!buf_ensure(buf, n)) return;
    memcpy(buf->data + buf->size, s, n);
    buf->size += n;
    /* count newlines for line tracking */
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\n') {
            buf->lua_line++;
            buf->at_line_start = true;
        } else {
            buf->at_line_start = false;
        }
    }
}

void emit_raw(EmitBuffer *buf, const char *s) {
    if (!s) return;
    emit_raw_n(buf, s, strlen(s));
}

void emit_char(EmitBuffer *buf, char c) {
    emit_raw_n(buf, &c, 1);
}

void emit_vfmt(EmitBuffer *buf, const char *fmt, va_list ap) {
    /* first pass: measure */
    va_list ap2;
    va_copy(ap2, ap);
    int needed = vsnprintf(NULL, 0, fmt, ap2);
    va_end(ap2);
    if (needed <= 0) return;

    if (!buf_ensure(buf, (size_t)needed + 1)) return;
    vsnprintf(buf->data + buf->size, (size_t)needed + 1, fmt, ap);
    /* don't use emit_raw_n: count newlines in the formatted result */
    const char *start = buf->data + buf->size;
    buf->size += (size_t)needed;
    for (int i = 0; i < needed; i++) {
        if (start[i] == '\n') {
            buf->lua_line++;
            buf->at_line_start = true;
        } else {
            buf->at_line_start = false;
        }
    }
}

void emit_fmt(EmitBuffer *buf, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    emit_vfmt(buf, fmt, ap);
    va_end(ap);
}

/* ============================================================
   INDENTED OUTPUT
   ============================================================ */

void emit_indent(EmitBuffer *buf) {
    int spaces = buf->indent * buf->indent_size;
    for (int i = 0; i < spaces; i++) emit_char(buf, ' ');
}

void emit_newline(EmitBuffer *buf) {
    emit_char(buf, '\n');
}

void emit_line(EmitBuffer *buf, const char *fmt, ...) {
    emit_indent(buf);
    va_list ap;
    va_start(ap, fmt);
    emit_vfmt(buf, fmt, ap);
    va_end(ap);
    emit_char(buf, '\n');
}

void emit_iraw(EmitBuffer *buf, const char *s) {
    emit_indent(buf);
    emit_raw(buf, s);
}

void emit_raw_line(EmitBuffer *buf, const char *s) {
    emit_raw(buf, s);
    emit_char(buf, '\n');
}

void emit_blank(EmitBuffer *buf) {
    emit_char(buf, '\n');
}

/* ============================================================
   INDENT CONTROL
   ============================================================ */

void emit_indent_push(EmitBuffer *buf) {
    if (buf->indent < EMIT_MAX_INDENT) buf->indent++;
}

void emit_indent_pop(EmitBuffer *buf) {
    if (buf->indent > 0) buf->indent--;
}

void emit_indent_set(EmitBuffer *buf, int level) {
    if (level >= 0 && level <= EMIT_MAX_INDENT)
        buf->indent = level;
}

int emit_indent_get(EmitBuffer *buf) {
    return buf->indent;
}

/* ============================================================
   COMMON LUA CONSTRUCTS
   ============================================================ */

void emit_local_assign(EmitBuffer *buf, const char *name,
                        const char *value) {
    emit_line(buf, "local %s = %s", name, value);
}

void emit_assign(EmitBuffer *buf, const char *name,
                  const char *value) {
    emit_line(buf, "%s = %s", name, value);
}

void emit_func_open(EmitBuffer *buf, const char *name,
                     const char *params) {
    emit_line(buf, "function %s(%s)", name, params ? params : "");
    emit_indent_push(buf);
}

void emit_end(EmitBuffer *buf) {
    emit_indent_pop(buf);
    emit_line(buf, "end");
}

void emit_comment(EmitBuffer *buf, const char *fmt, ...) {
    emit_indent(buf);
    emit_raw(buf, "-- ");
    va_list ap;
    va_start(ap, fmt);
    emit_vfmt(buf, fmt, ap);
    va_end(ap);
    emit_char(buf, '\n');
}

void emit_block_comment(EmitBuffer *buf, const char *text) {
    emit_line(buf, "--[[ %s ]]", text);
}

/* ============================================================
   STRING ESCAPING
   ============================================================ */

void emit_string_literal(EmitBuffer *buf, const char *s) {
    if (!s) { emit_raw(buf, "\"\""); return; }
    emit_char(buf, '"');
    for (const char *p = s; *p; p++) {
        unsigned char c = (unsigned char)*p;
        switch (c) {
            case '"':  emit_raw(buf, "\\\""); break;
            case '\\': emit_raw(buf, "\\\\"); break;
            case '\n': emit_raw(buf, "\\n");  break;
            case '\r': emit_raw(buf, "\\r");  break;
            case '\t': emit_raw(buf, "\\t");  break;
            case '\0': emit_raw(buf, "\\0");  break;
            default:
                if (c < 32) {
                    emit_fmt(buf, "\\%d", (int)c);
                } else {
                    emit_char(buf, (char)c);
                }
                break;
        }
    }
    emit_char(buf, '"');
}

const char *lua_escape_string(const char *s) {
    static char escaped[4096];
    if (!s) { escaped[0] = '\0'; return escaped; }
    size_t out = 0;
    escaped[out++] = '"';
    for (const char *p = s; *p && out < sizeof(escaped) - 6; p++) {
        unsigned char c = (unsigned char)*p;
        switch (c) {
            case '"':  escaped[out++] = '\\'; escaped[out++] = '"'; break;
            case '\\': escaped[out++] = '\\'; escaped[out++] = '\\'; break;
            case '\n': escaped[out++] = '\\'; escaped[out++] = 'n'; break;
            case '\r': escaped[out++] = '\\'; escaped[out++] = 'r'; break;
            case '\t': escaped[out++] = '\\'; escaped[out++] = 't'; break;
            default:
                if (c < 32) {
                    out += snprintf(escaped + out,
                                    sizeof(escaped) - out, "\\%d", c);
                } else {
                    escaped[out++] = (char)c;
                }
                break;
        }
    }
    escaped[out++] = '"';
    escaped[out]   = '\0';
    return escaped;
}
