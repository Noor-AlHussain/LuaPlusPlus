/*
** src/transpiler2/core/scope.h
** Lua++ Professional Transpiler v2 — Scope Management
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** Tracks lexical scopes during transpilation:
**   - Which variables are local vs global
**   - Whether we're inside a class / method / function
**   - Name mangling for collision avoidance
**   - Upvalue detection for closures
*/

#ifndef LUAPP_SCOPE_H
#define LUAPP_SCOPE_H

#include <stdbool.h>
#include <stddef.h>

/* ============================================================
   SCOPE KINDS
   ============================================================ */

typedef enum {
    SCOPE_GLOBAL   = 0,   /* top-level file scope              */
    SCOPE_FUNC     = 1,   /* function body                     */
    SCOPE_CLASS    = 2,   /* class body (between { ... })      */
    SCOPE_METHOD   = 3,   /* method inside class               */
    SCOPE_BLOCK    = 4,   /* if/while/for block                */
    SCOPE_CLOSURE  = 5,   /* anonymous function / closure      */
    SCOPE_STATIC   = 6    /* static method                     */
} ScopeKind;

/* ============================================================
   VARIABLE ENTRY
   ============================================================ */

typedef enum {
    VAR_LOCAL   = 0,   /* local variable in scope       */
    VAR_UPVALUE = 1,   /* captured from outer scope     */
    VAR_GLOBAL  = 2,   /* module-level global           */
    VAR_PARAM   = 3,   /* function parameter            */
    VAR_CLASS   = 4,   /* class name                    */
    VAR_FUNC    = 5    /* function name                 */
} VarKind;

typedef struct VarEntry {
    char         name[128];   /* original Lua++ name         */
    char         lua_name[128]; /* emitted Lua name           */
    VarKind      kind;
    int          scope_depth;  /* depth where declared        */
    bool         is_captured;  /* used in inner closure       */
    struct VarEntry *next;     /* hash-chain next             */
} VarEntry;

/* ============================================================
   SCOPE FRAME
   ============================================================ */

#define SCOPE_HASH_SIZE 64

typedef struct ScopeFrame {
    ScopeKind        kind;
    char             class_name[128];  /* if SCOPE_CLASS/METHOD  */
    char             func_name[128];   /* if SCOPE_FUNC/METHOD   */
    VarEntry        *vars[SCOPE_HASH_SIZE]; /* hash table of vars */
    int              var_count;
    int              depth;
    bool             is_constructor;   /* method is constructor?  */
    bool             is_static;        /* static method?          */
    struct ScopeFrame *parent;
} ScopeFrame;

/* ============================================================
   SCOPE STACK
   ============================================================ */

typedef struct ScopeStack {
    ScopeFrame *top;       /* current (innermost) frame   */
    int         depth;     /* current nesting depth       */
} ScopeStack;

/* ============================================================
   LIFECYCLE
   ============================================================ */

ScopeStack  *scope_stack_create(void);
void         scope_stack_destroy(ScopeStack *s);

/* ============================================================
   PUSH / POP
   ============================================================ */

void scope_push(ScopeStack *s, ScopeKind kind);
void scope_push_class(ScopeStack *s, const char *class_name);
void scope_push_method(ScopeStack *s, const char *class_name,
                        const char *func_name, bool is_static,
                        bool is_constructor);
void scope_push_func(ScopeStack *s, const char *func_name);
void scope_pop(ScopeStack *s);

/* ============================================================
   VARIABLE DECLARATION & LOOKUP
   ============================================================ */

/* Declare a new variable in the current scope */
VarEntry *scope_declare(ScopeStack *s, const char *name, VarKind kind);

/* Look up a variable walking up the scope chain.
** Returns NULL if not found (→ treat as global).          */
VarEntry *scope_lookup(ScopeStack *s, const char *name);

/* Is this name declared as local anywhere in scope chain? */
bool scope_is_local(ScopeStack *s, const char *name);

/* Is this name a parameter of the current function?       */
bool scope_is_param(ScopeStack *s, const char *name);

/* ============================================================
   CONTEXT QUERIES
   ============================================================ */

bool        scope_in_class(ScopeStack *s);
bool        scope_in_method(ScopeStack *s);
bool        scope_in_static(ScopeStack *s);
bool        scope_in_constructor(ScopeStack *s);
bool        scope_in_func(ScopeStack *s);
bool        scope_in_closure(ScopeStack *s);

/* Get innermost class name (NULL if not in class) */
const char *scope_current_class(ScopeStack *s);

/* Get innermost function name (NULL if not in function) */
const char *scope_current_func(ScopeStack *s);

/* Current nesting depth */
int         scope_depth(ScopeStack *s);

/* ============================================================
   NAME MANGLING
   ============================================================ */

/* Generate a Lua-safe name for a Lua++ identifier.
** Most names pass through unchanged.
** Reserved Lua words get a __ prefix.                    */
const char *scope_mangle(const char *name);

/* Is this a reserved Lua keyword? */
bool scope_is_lua_keyword(const char *name);

/* Generate unique temp name in current scope */
const char *scope_temp_name(ScopeStack *s, const char *prefix);

/* ============================================================
   UPVALUE DETECTION
   ============================================================ */

/* Mark a variable as captured (needed by closure emitter) */
void scope_mark_captured(ScopeStack *s, const char *name);

/* Check if var in outer scope is captured by inner closure */
bool scope_is_captured(ScopeStack *s, const char *name);

#endif /* LUAPP_SCOPE_H */
