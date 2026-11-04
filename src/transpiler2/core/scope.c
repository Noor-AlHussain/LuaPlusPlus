/*
** src/transpiler2/core/scope.c
** Lua++ Professional Transpiler v2 — Scope Management
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
*/

#include "scope.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================
   RESERVED LUA KEYWORDS
   ============================================================ */

static const char *LUA_KEYWORDS[] = {
    "and", "break", "do", "else", "elseif", "end",
    "false", "for", "function", "goto", "if", "in",
    "local", "nil", "not", "or", "repeat", "return",
    "then", "true", "until", "while",
    /* LuaJIT extras */
    "goto",
    NULL
};

bool scope_is_lua_keyword(const char *name) {
    if (!name) return false;
    for (int i = 0; LUA_KEYWORDS[i]; i++) {
        if (strcmp(name, LUA_KEYWORDS[i]) == 0) return true;
    }
    return false;
}

/* ============================================================
   NAME MANGLING
   ============================================================ */

const char *scope_mangle(const char *name) {
    /* One slot per Lua keyword, so a returned pointer stays valid for the whole run: callers
    ** keep it (export_refs in emit_module.c). With one shared buffer, three exports named
    ** `local`, `until` and `repeat` all named whichever was mangled last (B-044). */
    static char slot[sizeof LUA_KEYWORDS / sizeof LUA_KEYWORDS[0]][32];
    if (!name) return "_nil_";
    for (int i = 0; LUA_KEYWORDS[i]; i++) {
        if (strcmp(name, LUA_KEYWORDS[i]) == 0) {
            if (!slot[i][0]) snprintf(slot[i], sizeof slot[i], "_kw_%s", name);
            return slot[i];
        }
    }
    return name;
}

/* ============================================================
   HASH FUNCTION FOR VAR TABLE
   ============================================================ */

static unsigned int var_hash(const char *name) {
    unsigned int h = 5381;
    while (*name) h = h * 33 ^ (unsigned char)*name++;
    return h % SCOPE_HASH_SIZE;
}

/* ============================================================
   SCOPE FRAME LIFECYCLE
   ============================================================ */

static ScopeFrame *frame_create(ScopeKind kind, ScopeFrame *parent,
                                  int depth) {
    ScopeFrame *f = calloc(1, sizeof(ScopeFrame));
    f->kind   = kind;
    f->parent = parent;
    f->depth  = depth;
    return f;
}

static void frame_destroy(ScopeFrame *f) {
    if (!f) return;
    /* free all var entries */
    for (int i = 0; i < SCOPE_HASH_SIZE; i++) {
        VarEntry *e = f->vars[i];
        while (e) {
            VarEntry *next = e->next;
            free(e);
            e = next;
        }
    }
    free(f);
}

/* ============================================================
   SCOPE STACK LIFECYCLE
   ============================================================ */

ScopeStack *scope_stack_create(void) {
    ScopeStack *s = calloc(1, sizeof(ScopeStack));
    /* push global scope */
    s->top   = frame_create(SCOPE_GLOBAL, NULL, 0);
    s->depth = 0;
    return s;
}

void scope_stack_destroy(ScopeStack *s) {
    if (!s) return;
    ScopeFrame *f = s->top;
    while (f) {
        ScopeFrame *parent = f->parent;
        frame_destroy(f);
        f = parent;
    }
    free(s);
}

/* ============================================================
   PUSH / POP
   ============================================================ */

void scope_push(ScopeStack *s, ScopeKind kind) {
    s->depth++;
    ScopeFrame *f = frame_create(kind, s->top, s->depth);
    s->top = f;
}

void scope_push_class(ScopeStack *s, const char *class_name) {
    scope_push(s, SCOPE_CLASS);
    if (class_name)
        strncpy(s->top->class_name, class_name,
                sizeof(s->top->class_name) - 1);
}

void scope_push_method(ScopeStack *s, const char *class_name,
                        const char *func_name, bool is_static,
                        bool is_constructor) {
    scope_push(s, is_static ? SCOPE_STATIC : SCOPE_METHOD);
    if (class_name)
        strncpy(s->top->class_name, class_name,
                sizeof(s->top->class_name) - 1);
    if (func_name)
        strncpy(s->top->func_name, func_name,
                sizeof(s->top->func_name) - 1);
    s->top->is_static      = is_static;
    s->top->is_constructor = is_constructor;
}

void scope_push_func(ScopeStack *s, const char *func_name) {
    scope_push(s, SCOPE_FUNC);
    if (func_name)
        strncpy(s->top->func_name, func_name,
                sizeof(s->top->func_name) - 1);
}

void scope_pop(ScopeStack *s) {
    if (!s->top || s->top->kind == SCOPE_GLOBAL) return;
    ScopeFrame *old = s->top;
    s->top   = old->parent;
    s->depth = s->top ? s->top->depth : 0;
    frame_destroy(old);
}

/* ============================================================
   VARIABLE DECLARATION & LOOKUP
   ============================================================ */

VarEntry *scope_declare(ScopeStack *s, const char *name, VarKind kind) {
    if (!s->top || !name) return NULL;
    unsigned int h  = var_hash(name);
    VarEntry    *e  = calloc(1, sizeof(VarEntry));
    strncpy(e->name,     name,                sizeof(e->name)     - 1);
    strncpy(e->lua_name, scope_mangle(name),  sizeof(e->lua_name) - 1);
    e->kind        = kind;
    e->scope_depth = s->depth;
    e->next        = s->top->vars[h];
    s->top->vars[h] = e;
    s->top->var_count++;
    return e;
}

VarEntry *scope_lookup(ScopeStack *s, const char *name) {
    if (!name) return NULL;
    unsigned int h = var_hash(name);
    ScopeFrame  *f = s->top;
    while (f) {
        VarEntry *e = f->vars[h];
        while (e) {
            if (strcmp(e->name, name) == 0) return e;
            e = e->next;
        }
        f = f->parent;
    }
    return NULL;
}

bool scope_is_local(ScopeStack *s, const char *name) {
    VarEntry *e = scope_lookup(s, name);
    if (!e) return false;
    return (e->kind == VAR_LOCAL || e->kind == VAR_PARAM);
}

bool scope_is_param(ScopeStack *s, const char *name) {
    VarEntry *e = scope_lookup(s, name);
    return e && e->kind == VAR_PARAM;
}

/* ============================================================
   CONTEXT QUERIES
   ============================================================ */

bool scope_in_class(ScopeStack *s) {
    ScopeFrame *f = s->top;
    while (f) {
        if (f->kind == SCOPE_CLASS || f->kind == SCOPE_METHOD ||
            f->kind == SCOPE_STATIC) return true;
        f = f->parent;
    }
    return false;
}

bool scope_in_method(ScopeStack *s) {
    ScopeFrame *f = s->top;
    while (f) {
        if (f->kind == SCOPE_METHOD) return true;
        f = f->parent;
    }
    return false;
}

bool scope_in_static(ScopeStack *s) {
    ScopeFrame *f = s->top;
    while (f) {
        if (f->kind == SCOPE_STATIC) return true;
        f = f->parent;
    }
    return false;
}

bool scope_in_constructor(ScopeStack *s) {
    ScopeFrame *f = s->top;
    while (f) {
        if ((f->kind == SCOPE_METHOD || f->kind == SCOPE_STATIC)
            && f->is_constructor) return true;
        f = f->parent;
    }
    return false;
}

bool scope_in_func(ScopeStack *s) {
    ScopeFrame *f = s->top;
    while (f) {
        if (f->kind == SCOPE_FUNC   ||
            f->kind == SCOPE_METHOD ||
            f->kind == SCOPE_STATIC ||
            f->kind == SCOPE_CLOSURE) return true;
        f = f->parent;
    }
    return false;
}

bool scope_in_closure(ScopeStack *s) {
    if (!s->top) return false;
    return s->top->kind == SCOPE_CLOSURE;
}

const char *scope_current_class(ScopeStack *s) {
    ScopeFrame *f = s->top;
    while (f) {
        if (f->class_name[0] != '\0') return f->class_name;
        f = f->parent;
    }
    return NULL;
}

const char *scope_current_func(ScopeStack *s) {
    ScopeFrame *f = s->top;
    while (f) {
        if (f->func_name[0] != '\0') return f->func_name;
        f = f->parent;
    }
    return NULL;
}

int scope_depth(ScopeStack *s) { return s->depth; }

/* ============================================================
   TEMP NAME GENERATOR
   ============================================================ */

const char *scope_temp_name(ScopeStack *s, const char *prefix) {
    (void)s;
    static char buf[64];
    static int  counter = 0;
    counter++;
    snprintf(buf, sizeof(buf), "__%s%d", prefix ? prefix : "t", counter);
    return buf;
}

/* ============================================================
   UPVALUE DETECTION
   ============================================================ */

void scope_mark_captured(ScopeStack *s, const char *name) {
    unsigned int h = var_hash(name);
    ScopeFrame  *f = s->top;
    while (f) {
        VarEntry *e = f->vars[h];
        while (e) {
            if (strcmp(e->name, name) == 0) {
                e->is_captured = true;
                return;
            }
            e = e->next;
        }
        f = f->parent;
    }
}

bool scope_is_captured(ScopeStack *s, const char *name) {
    VarEntry *e = scope_lookup(s, name);
    return e && e->is_captured;
}
