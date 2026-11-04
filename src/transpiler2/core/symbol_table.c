/*
** src/transpiler2/core/symbol_table.c
** Lua++ Professional Transpiler v2 — Symbol Table
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
*/

#include "symbol_table.h"
#include "scope.h"   /* for scope_mangle */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

/* ============================================================
   HASH
   ============================================================ */

static unsigned int sym_hash(const char *name) {
    unsigned int h = 5381;
    while (*name) h = h * 33 ^ (unsigned char)*name++;
    return h % SYM_TABLE_SIZE;
}

/* ============================================================
   LIFECYCLE
   ============================================================ */

SymbolTable *sym_table_create(void) {
    SymbolTable *t = calloc(1, sizeof(SymbolTable));
    sym_register_builtins(t);
    return t;
}

void sym_table_destroy(SymbolTable *t) {
    if (!t) return;
    for (int i = 0; i < SYM_TABLE_SIZE; i++) {
        SymEntry *e = t->entries[i];
        while (e) {
            SymEntry *next = e->next;
            free(e);
            e = next;
        }
    }
    ClassInfo *ci = t->classes;
    while (ci) {
        ClassInfo *next = ci->next;
        free(ci);
        ci = next;
    }
    free(t);
}

/* ============================================================
   SYMBOL OPERATIONS
   ============================================================ */

SymEntry *sym_define(SymbolTable *t, const char *name, SymKind kind) {
    if (!t || !name) return NULL;
    unsigned int h = sym_hash(name);

    /* check for existing entry — update in place */
    SymEntry *e = t->entries[h];
    while (e) {
        if (strcmp(e->sym_name, name) == 0) {
            e->sym_kind = kind;
            return e;
        }
        e = e->next;
    }

    /* create new entry */
    e = calloc(1, sizeof(SymEntry));
    strncpy(e->sym_name,     name,                sizeof(e->sym_name)     - 1);
    strncpy(e->lua_name, scope_mangle(name),  sizeof(e->lua_name) - 1);
    e->sym_kind = kind;
    e->sym_type = LTYPE_UNKNOWN;
    e->next = t->entries[h];
    t->entries[h] = e;
    t->entry_count++;
    return e;
}

SymEntry *sym_lookup(SymbolTable *t, const char *name) {
    if (!t || !name) return NULL;
    unsigned int h = sym_hash(name);
    SymEntry *e = t->entries[h];
    while (e) {
        if (strcmp(e->sym_name, name) == 0) return e;
        e = e->next;
    }
    return NULL;
}

bool sym_exists(SymbolTable *t, const char *name) {
    return sym_lookup(t, name) != NULL;
}

void sym_mark_used(SymbolTable *t, const char *name) {
    SymEntry *e = sym_lookup(t, name);
    if (e) e->is_used = true;
}

/* ============================================================
   CLASS REGISTRY
   ============================================================ */

ClassInfo *sym_register_class(SymbolTable *t, const char *name,
                               const char *parent) {
    if (!t || !name) return NULL;

    /* check for existing */
    ClassInfo *ci = t->classes;
    while (ci) {
        if (strcmp(ci->name, name) == 0) {
            if (parent && parent[0])
                strncpy(ci->parent, parent, sizeof(ci->parent) - 1);
            return ci;
        }
        ci = ci->next;
    }

    ci = calloc(1, sizeof(ClassInfo));
    strncpy(ci->name, name, sizeof(ci->name) - 1);
    if (parent && parent[0])
        strncpy(ci->parent, parent, sizeof(ci->parent) - 1);

    ci->next   = t->classes;
    t->classes = ci;
    t->class_count++;

    /* also add to symbol table */
    SymEntry *e = sym_define(t, name, SYM_CLASS);
    e->sym_type = LTYPE_CLASS;
    strncpy(e->class_name, name, sizeof(e->class_name) - 1);

    return ci;
}

ClassInfo *sym_find_class(SymbolTable *t, const char *name) {
    if (!t || !name) return NULL;
    ClassInfo *ci = t->classes;
    while (ci) {
        if (strcmp(ci->name, name) == 0) return ci;
        ci = ci->next;
    }
    return NULL;
}

bool sym_class_exists(SymbolTable *t, const char *name) {
    return sym_find_class(t, name) != NULL;
}

void sym_set_class_fields(SymbolTable *t, const char *name, void *fields) {
    ClassInfo *ci = sym_find_class(t, name);
    if (ci) ci->fields = fields;
}

bool sym_inherits_from(SymbolTable *t, const char *child,
                        const char *ancestor) {
    if (!t || !child || !ancestor) return false;
    /* walk inheritance chain up to 32 levels */
    char cur[128];
    strncpy(cur, child, sizeof(cur) - 1);
    for (int depth = 0; depth < 32; depth++) {
        ClassInfo *ci = sym_find_class(t, cur);
        if (!ci || ci->parent[0] == '\0') return false;
        if (strcmp(ci->parent, ancestor) == 0) return true;
        strncpy(cur, ci->parent, sizeof(cur) - 1);
    }
    return false;
}

/* ============================================================
   BUILT-IN REGISTRATION
   ============================================================ */

static const struct { const char *name; SymKind kind; } BUILTINS[] = {
    /* I/O */
    { "PRINT",    SYM_BUILTIN },
    { "print",    SYM_BUILTIN },
    /* Math */
    { "abs",      SYM_BUILTIN },
    { "floor",    SYM_BUILTIN },
    { "ceil",     SYM_BUILTIN },
    { "sqrt",     SYM_BUILTIN },
    { "sin",      SYM_BUILTIN },
    { "cos",      SYM_BUILTIN },
    { "max",      SYM_BUILTIN },
    { "min",      SYM_BUILTIN },
    { "random",   SYM_BUILTIN },
    /* Array */
    { "Array",    SYM_BUILTIN },
    { "push",     SYM_BUILTIN },
    { "pop",      SYM_BUILTIN },
    { "len",      SYM_BUILTIN },
    /* String */
    { "strlen",   SYM_BUILTIN },
    { "strsub",   SYM_BUILTIN },
    { "strupper", SYM_BUILTIN },
    { "strlower", SYM_BUILTIN },
    { "strfind",  SYM_BUILTIN },
    { "tostring", SYM_BUILTIN },
    { "tonumber", SYM_BUILTIN },
    { "typeof",   SYM_BUILTIN },
    /* Control */
    { "assert",   SYM_BUILTIN },
    { "error",    SYM_BUILTIN },
    { "pairs",    SYM_BUILTIN },
    { "ipairs",   SYM_BUILTIN },
    { "pcall",    SYM_BUILTIN },
    { "xpcall",   SYM_BUILTIN },
    { "type",     SYM_BUILTIN },
    { "select",   SYM_BUILTIN },
    { "unpack",   SYM_BUILTIN },
    { NULL, 0 }
};

void sym_register_builtins(SymbolTable *t) {
    for (int i = 0; BUILTINS[i].name; i++) {
        SymEntry *e = sym_define(t, BUILTINS[i].name, BUILTINS[i].kind);
        e->is_used = true;  /* builtins are always "used" */
    }
}

/* ============================================================
   DIAGNOSTICS
   ============================================================ */

#ifdef LPP_DEBUG_SYMBOLS
void sym_print_unused(SymbolTable *t) {
    if (!t) return;
    for (int i = 0; i < SYM_TABLE_SIZE; i++) {
        SymEntry *e = t->entries[i];
        while (e) {
            if (!e->is_used && e->sym_kind != SYM_BUILTIN) {
                fprintf(stderr, "  [unused] %s (line %d)\n",
                        e->sym_name, e->defined_line);
            }
            e = e->next;
        }
    }
}
#endif /* LPP_DEBUG_SYMBOLS */

int sym_entry_count(SymbolTable *t) { return t ? t->entry_count : 0; }
int sym_class_count(SymbolTable *t) { return t ? t->class_count : 0; }
