/*
** src/transpiler2/core/symbol_table.h
** Lua++ Professional Transpiler v2 — Symbol Table
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** Tracks all symbols seen during transpilation:
**   classes, functions, globals, imports.
** Used by optimizer and emitters for type inference
** and smarter code generation.
*/

#ifndef LUAPP_SYMBOL_TABLE_H
#define LUAPP_SYMBOL_TABLE_H

#include <stdbool.h>
#include <stddef.h>

/* ============================================================
   SYMBOL KINDS
   ============================================================ */

typedef enum {
    SYM_UNKNOWN   = 0,
    SYM_CLASS     = 1,
    SYM_FUNCTION  = 2,
    SYM_VARIABLE  = 3,
    SYM_CONSTANT  = 4,
    SYM_IMPORT    = 5,
    SYM_BUILTIN   = 6
} SymKind;

/* ============================================================
   INFERRED TYPE INFO
   ============================================================ */

typedef enum {
    LTYPE_UNKNOWN = 0,
    LTYPE_NIL     = 1,
    LTYPE_BOOL    = 2,
    LTYPE_NUMBER  = 3,
    LTYPE_STRING  = 4,
    LTYPE_TABLE   = 5,
    LTYPE_FUNC    = 6,
    LTYPE_CLASS   = 7,   /* instance of a class  */
    LTYPE_ARRAY   = 8    /* Array() instance     */
} LuaType;

/* ============================================================
   SYMBOL ENTRY
   ============================================================ */

typedef struct SymEntry {
    char        sym_name[128];   /* symbol name                */
    char        lua_name[128];   /* emitted Lua name           */
    SymKind     sym_kind;
    LuaType     sym_type;
    char        class_name[128]; /* for SYM_CLASS instances    */
    int         defined_line;    /* line where defined         */
    bool        is_exported;     /* visible outside module?    */
    bool        is_used;         /* referenced anywhere?       */
    struct SymEntry *next;       /* hash chain                 */
} SymEntry;

/* ============================================================
   CLASS INFO
   ============================================================ */

typedef struct ClassInfo {
    char        name[128];
    char        parent[128];     /* base class name, or ""    */
    bool        has_constructor;
    bool        has_tostring;
    int         method_count;
    int         field_count;
    void       *fields;          /* class body member list (ASTNode*),
                                  ** stored as void* to avoid pulling the
                                  ** parser AST header into this file;
                                  ** used by emit_class.c to walk a
                                  ** class's ancestor chain and apply
                                  ** every ancestor's `var field =
                                  ** default` initializations even when
                                  ** a subclass defines its own
                                  ** constructor. */
    struct ClassInfo *next;
} ClassInfo;

/* ============================================================
   SYMBOL TABLE
   ============================================================ */

#define SYM_TABLE_SIZE 128

typedef struct SymbolTable {
    SymEntry    *entries[SYM_TABLE_SIZE];
    ClassInfo   *classes;        /* linked list of class defs  */
    int          entry_count;
    int          class_count;
} SymbolTable;

/* ============================================================
   LIFECYCLE
   ============================================================ */

SymbolTable *sym_table_create(void);
void         sym_table_destroy(SymbolTable *t);

/* ============================================================
   SYMBOL OPERATIONS
   ============================================================ */

SymEntry *sym_define(SymbolTable *t, const char *name, SymKind kind);
SymEntry *sym_lookup(SymbolTable *t, const char *name);
bool      sym_exists(SymbolTable *t, const char *name);
void      sym_mark_used(SymbolTable *t, const char *name);

/* ============================================================
   CLASS REGISTRY
   ============================================================ */

ClassInfo *sym_register_class(SymbolTable *t, const char *name,
                               const char *parent);
ClassInfo *sym_find_class(SymbolTable *t, const char *name);
bool       sym_class_exists(SymbolTable *t, const char *name);

/* Attach a class's body member list (ASTNode*, passed as void* — see
** ClassInfo.fields) so ancestor field defaults can be looked up later
** when emitting a subclass's constructor. */
void       sym_set_class_fields(SymbolTable *t, const char *name,
                                 void *fields);

/* Check if class A inherits from class B (directly or via chain) */
bool       sym_inherits_from(SymbolTable *t, const char *child,
                              const char *ancestor);

/* ============================================================
   BUILT-IN SYMBOL REGISTRATION
   ============================================================ */

/* Register all Lua++ built-ins (PRINT, Array, push, pop…) */
void sym_register_builtins(SymbolTable *t);

/* ============================================================
   DIAGNOSTICS
   ============================================================ */

#ifdef LPP_DEBUG_SYMBOLS   /* debug dump that prints: not in the normal build (no I/O in this stage) */
/* List unused symbols (for dead-code detection) */
void sym_print_unused(SymbolTable *t);
#endif

int  sym_entry_count(SymbolTable *t);
int  sym_class_count(SymbolTable *t);

#endif /* LUAPP_SYMBOL_TABLE_H */
