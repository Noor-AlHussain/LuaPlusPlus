/*
** Lua++ Interpreter Header
** Copyright (c) 2025-2026 Noor AlHussain -- MIT License
**
** Part 03 -- Interpreter Core + OOP Engine
**
** Lua++ is a game framework language built on LuaJIT.
** Target: Full game engine API compatibility.
** Design: Easy as Python, powerful as C for games.
*/

#ifndef LUAPP_INTERPRETER_H
#define LUAPP_INTERPRETER_H

#include "../parser/parser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ============================================================
   VERSION AND CONFIG
   ============================================================ */
#define LUAPP_MAX_STACK      1024
#define LUAPP_MAX_VARS       512
#define LUAPP_MAX_CLASSES    256
#define LUAPP_MAX_EVENTS     128
#define LUAPP_MAX_ARGS       64
#define LUAPP_MAX_FIELDS     128
#define LUAPP_CALL_DEPTH     512

/* ============================================================
   VALUE TYPES
   ============================================================ */
typedef enum {
    VAL_NIL       = 0,
    VAL_BOOL,
    VAL_NUMBER,
    VAL_STRING,
    VAL_TABLE,        /* OOP objects and arrays */
    VAL_FUNCTION,     /* Lua++ function */
    VAL_NATIVE,       /* C native function */
    VAL_CLASS,        /* class definition */
    VAL_USERDATA,     /* raw C pointer (FFI) */
} ValueType;

/* ============================================================
   FORWARD DECLARATIONS
   ============================================================ */
typedef struct Value    Value;
typedef struct Table    Table;
typedef struct Env      Env;
typedef struct Class    Class;
typedef struct Instance Instance;
typedef struct Interp   Interp;
typedef struct EventHandler EventHandler;

/* native function pointer */
typedef Value *(*NativeFunc)(Interp *it, Value **args, int nargs);

/* ============================================================
   TABLE ENTRY
   ============================================================ */
typedef struct TableEntry {
    char   key[256];
    Value *val;
    struct TableEntry *next;
} TableEntry;

/* ============================================================
   TABLE (used for arrays, objects, classes)
   ============================================================ */
struct Table {
    TableEntry  *buckets[64];    /* hash table */
    int          count;
    char         metaname[128];  /* class name if object */
    Class       *meta;           /* class reference */
    int          is_array;       /* 1 if array mode */
    int          array_len;      /* length if array */
    Value      **array_data;     /* fast array storage */
    int          array_cap;
};

/* ============================================================
   CLASS DEFINITION
   ============================================================ */
struct Class {
    char    name[256];
    char    parent[256];
    Class  *parent_class;
    Table  *fields;       /* default field values */
    Table  *methods;      /* method definitions */
    Table  *statics;      /* static members */
    Node   *constructor;  /* init func node */
    int     is_abstract;
};

/* ============================================================
   VALUE
   ============================================================ */
struct Value {
    ValueType type;
    union {
        double      n;          /* VAL_NUMBER */
        int         b;          /* VAL_BOOL */
        struct {
            char   *s;
            int     len;
        }           str;        /* VAL_STRING */
        Table      *table;      /* VAL_TABLE */
        struct {
            Node   *node;
            Env    *closure;
            int     is_async;
            int     is_inline;
        }           func;       /* VAL_FUNCTION */
        NativeFunc  native;     /* VAL_NATIVE */
        Class      *cls;        /* VAL_CLASS */
        void       *userdata;   /* VAL_USERDATA */
    };
    int refcount;
};

/* ============================================================
   ENVIRONMENT (variable scope)
   ============================================================ */
struct Env {
    char    names[LUAPP_MAX_VARS][256];
    Value  *vals [LUAPP_MAX_VARS];
    int     count;
    Env    *parent;
    int     is_global;
};

/* ============================================================
   EVENT HANDLER
   ============================================================ */
struct EventHandler {
    char    event[256];
    Node   *body;
    Env    *closure;
    int     once;           /* fire only once */
    int     fired;          /* already fired if once */
    EventHandler *next;
};

/* ============================================================
   CALL FRAME
   ============================================================ */
typedef struct CallFrame {
    char        func_name[256];
    int         line;
} CallFrame;

/* ============================================================
   INTERPRETER STATE
   ============================================================ */
struct Interp {
    /* global environment */
    Env        *global;

    /* class registry */
    Class      *classes[LUAPP_MAX_CLASSES];
    int         nclasses;

    /* event system */
    EventHandler *events;

    /* call stack (for error messages) */
    CallFrame   stack[LUAPP_CALL_DEPTH];
    int         stack_top;

    /* error state */
    int         error;
    char        errmsg[1024];
    int         error_line;

    /* return value (for func returns) */
    Value      *ret_val;
    int         returning;
    int         breaking;
    int         continuing;

    /* output function (default: printf) */
    void      (*print_fn)(const char *s);

    /* hot reload callback */
    void      (*reload_fn)(const char *file);
};

/* ============================================================
   VALUE API
   ============================================================ */
Value      *val_nil       (void);
Value      *val_bool      (int b);
Value      *val_number    (double n);
Value      *val_string    (const char *s);
Value      *val_string_n  (const char *s, int len);
Value      *val_table     (void);
Value      *val_array     (void);
Value      *val_func      (Node *node, Env *closure);
Value      *val_native    (NativeFunc fn);
Value      *val_class     (Class *cls);
Value      *val_userdata  (void *ptr);

void        val_retain    (Value *v);
void        val_release   (Value *v);
Value      *val_copy      (Value *v);

int         val_truthy    (Value *v);
int         val_equal     (Value *a, Value *b);
void        val_tostring  (Value *v, char *buf, int size);
void        val_print     (Value *v);
const char *val_type_name (ValueType t);

/* ============================================================
   TABLE API
   ============================================================ */
Table      *table_new     (void);
void        table_free    (Table *t);
void        table_set     (Table *t, const char *key, Value *val);
Value      *table_get     (Table *t, const char *key);
void        table_set_idx (Table *t, int idx, Value *val);
Value      *table_get_idx (Table *t, int idx);
int         table_length  (Table *t);
void        table_push    (Table *t, Value *val);
Value      *table_pop     (Table *t);
void        table_remove  (Table *t, const char *key);
Table      *table_copy    (Table *t);

/* ============================================================
   CLASS API
   ============================================================ */
Class      *class_new     (const char *name, const char *parent);
void        class_free    (Class *c);
void        class_set_method  (Class *c, const char *name, Node *fn, Env *env);
Value      *class_get_method  (Class *c, const char *name);
void        class_set_field   (Class *c, const char *name, Value *val);
Value      *class_get_field   (Class *c, const char *name);
Value      *class_instantiate (Interp *it, Class *c, Value **args, int nargs);

/* ============================================================
   ENVIRONMENT API
   ============================================================ */
Env        *env_new       (Env *parent);
void        env_free      (Env *e);
void        env_set       (Env *e, const char *name, Value *val);
void        env_set_local (Env *e, const char *name, Value *val);
Value      *env_get       (Env *e, const char *name);
Env        *env_global    (Env *e);

/* ============================================================
   INTERPRETER API
   ============================================================ */
Interp     *interp_new    (void);
void        interp_free   (Interp *it);
void        interp_exec   (Interp *it, Node *ast);
Value      *interp_eval   (Interp *it, Env *env, Node *n);
void        interp_call_event (Interp *it, const char *event,
                               Value **args, int nargs);

/* error helpers */
void        interp_error  (Interp *it, const char *fmt, ...);
int         interp_has_error(Interp *it);
const char *interp_get_error(Interp *it);
void        interp_clear_error(Interp *it);

/* native function registration */
void        interp_register_native(Interp *it, const char *name,
                                   NativeFunc fn);

/* smart error messages */
void        interp_smart_error(Interp *it, const char *varname,
                               const char *op, int line);

#endif /* LUAPP_INTERPRETER_H */
