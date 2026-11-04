/*
** src/transpiler2/core/emit.h
** Lua++ Professional Transpiler v2 — Output Emit Buffer
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** EmitBuffer: a growable string buffer with indentation
** tracking, line counting, and formatted output helpers.
**
** All generated Lua code flows through this module.
** Design goals:
**   - Zero copies: write directly into growing buffer
**   - Proper indentation: push/pop indent levels
**   - Line tracking: for source maps
**   - Fast: pre-allocated, doubles capacity on grow
*/

#ifndef LUAPP_EMIT_H
#define LUAPP_EMIT_H

#include <stddef.h>
#include <stdbool.h>
#include <stdarg.h>

/* ============================================================
   EMIT BUFFER
   ============================================================ */

#define EMIT_INITIAL_CAP  4096
#define EMIT_MAX_INDENT   64      /* max nesting depth    */
#define EMIT_INDENT_CHARS 4       /* spaces per level     */

typedef struct EmitBuffer {
    char  *data;          /* heap-allocated output string   */
    size_t size;          /* bytes written (excl. NUL)      */
    size_t cap;           /* allocated capacity             */
    int    indent;        /* current indent level (0-based) */
    int    lua_line;      /* current output line number     */
    int    indent_size;   /* spaces per indent (default 4)  */
    bool   at_line_start; /* true when next char starts line */
    bool   oom;           /* sticky: a write could not be made. Every later write is
                          ** dropped and emit_buf_take() returns NULL -- the library
                          ** reports it, it never ends the process (was: exit(1)) */
} EmitBuffer;

/* ============================================================
   LIFECYCLE
   ============================================================ */

EmitBuffer *emit_buf_create(int indent_size);
void        emit_buf_destroy(EmitBuffer *buf);

/* Detach and return the accumulated string (caller must free) */
char       *emit_buf_take(EmitBuffer *buf);

/* Get a read-only view of the current content */
const char *emit_buf_cstr(EmitBuffer *buf);

/* Reset buffer (keeps allocation) */
void        emit_buf_reset(EmitBuffer *buf);

/* ============================================================
   RAW OUTPUT — building blocks
   ============================================================ */

/* Write raw bytes (no indentation, no newline added) */
void emit_raw(EmitBuffer *buf, const char *s);
void emit_raw_n(EmitBuffer *buf, const char *s, size_t n);
void emit_char(EmitBuffer *buf, char c);

/* Write formatted string (like printf) */
void emit_fmt(EmitBuffer *buf, const char *fmt, ...);
void emit_vfmt(EmitBuffer *buf, const char *fmt, va_list ap);

/* ============================================================
   INDENTED OUTPUT — high-level helpers
   ============================================================ */

/* Write current indentation (spaces) */
void emit_indent(EmitBuffer *buf);

/* Write newline and reset at_line_start */
void emit_newline(EmitBuffer *buf);

/* Write indentation + content + newline */
void emit_line(EmitBuffer *buf, const char *fmt, ...);

/* Write indentation + content (no newline) */
void emit_iraw(EmitBuffer *buf, const char *s);

/* Write content + newline (no leading indent) */
void emit_raw_line(EmitBuffer *buf, const char *s);

/* Write a blank line */
void emit_blank(EmitBuffer *buf);

/* ============================================================
   INDENT CONTROL
   ============================================================ */

void emit_indent_push(EmitBuffer *buf);   /* indent++ */
void emit_indent_pop(EmitBuffer *buf);    /* indent-- */

/* Temporarily set indent to a specific level */
void emit_indent_set(EmitBuffer *buf, int level);
int  emit_indent_get(EmitBuffer *buf);

/* ============================================================
   COMMON LUA CONSTRUCTS
   ============================================================ */

/* local <name> = <value_code>\n */
void emit_local_assign(EmitBuffer *buf, const char *name,
                        const char *value);

/* <name> = <value_code>\n */
void emit_assign(EmitBuffer *buf, const char *name,
                  const char *value);

/* function <name>(<params>)\n */
void emit_func_open(EmitBuffer *buf, const char *name,
                     const char *params);

/* end  (de-indented) */
void emit_end(EmitBuffer *buf);

/* -- <comment>\n */
void emit_comment(EmitBuffer *buf, const char *fmt, ...);

/* --[[ <comment> ]]\n (multi-line) */
void emit_block_comment(EmitBuffer *buf, const char *text);

/* ============================================================
   STRING ESCAPING
   ============================================================ */

/* Write a Lua string literal with proper escaping */
void emit_string_literal(EmitBuffer *buf, const char *s);

/* Escape a string into a caller-supplied buffer.
** Returns pointer to static buffer (not thread-safe).      */
const char *lua_escape_string(const char *s);

/* ============================================================
   DIAGNOSTICS
   ============================================================ */

size_t emit_buf_size(EmitBuffer *buf);
bool   emit_buf_oom(EmitBuffer *buf);   /* true once any write has failed for lack of memory */
int    emit_buf_line(EmitBuffer *buf);

#endif /* LUAPP_EMIT_H */
