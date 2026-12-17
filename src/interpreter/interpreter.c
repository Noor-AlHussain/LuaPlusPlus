/*
** Lua++ Interpreter Implementation
** Copyright (c) 2025-2026 Noor AlHussain -- MIT License
**
** Interpreter Core + OOP Engine
**
** Full game framework interpreter:
**   - OOP: Class, Inheritance, self, super, static
**   - Smart Error Messages with fix suggestions
**   - Null Safety: ?. and ??
**   - Pattern Matching: match/case
**   - Pipeline Operator: |>
**   - F-string Interpolation
**   - Event System: on/emit/once
**   - Native function registration
**   - Reference counted values
*/

#include "interpreter.h"
#include "lpp_str.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>

/* ============================================================
   INTERNAL FORWARD DECLARATIONS
   ============================================================ */
static Value *exec_block  (Interp *it, Env *env, Node *block);
static Value *eval_node   (Interp *it, Env *env, Node *n);
static Value *eval_call   (Interp *it, Env *env, Node *n);
static Value *eval_method (Interp *it, Env *env, Node *n);

/* ============================================================
   VALUE TYPE NAMES
   ============================================================ */
const char *val_type_name(ValueType t) {
    switch (t) {
        case VAL_NIL:      return "nil";
        case VAL_BOOL:     return "bool";
        case VAL_NUMBER:   return "number";
        case VAL_STRING:   return "string";
        case VAL_TABLE:    return "table";
        case VAL_FUNCTION: return "function";
        case VAL_NATIVE:   return "native";
        case VAL_CLASS:    return "class";
        case VAL_USERDATA: return "userdata";
        default:           return "unknown";
    }
}

/* ============================================================
   VALUE CREATION
   ============================================================ */
Value *val_nil(void) {
    Value *v   = (Value *)calloc(1, sizeof(Value));
    v->type    = VAL_NIL;
    v->refcount = 1;
    return v;
}

Value *val_bool(int b) {
    Value *v   = (Value *)calloc(1, sizeof(Value));
    v->type    = VAL_BOOL;
    v->b       = b ? 1 : 0;
    v->refcount = 1;
    return v;
}

Value *val_number(double n) {
    Value *v   = (Value *)calloc(1, sizeof(Value));
    v->type    = VAL_NUMBER;
    v->n       = n;
    v->refcount = 1;
    return v;
}

Value *val_string(const char *s) {
    Value *v      = (Value *)calloc(1, sizeof(Value));
    v->type       = VAL_STRING;
    v->str.len    = s ? (int)strlen(s) : 0;
    v->str.s      = s ? strdup(s) : strdup("");
    v->refcount   = 1;
    return v;
}

Value *val_string_n(const char *s, int len) {
    Value *v      = (Value *)calloc(1, sizeof(Value));
    v->type       = VAL_STRING;
    v->str.s      = (char *)malloc(len + 1);
    memcpy(v->str.s, s, len);
    v->str.s[len] = '\0';
    v->str.len    = len;
    v->refcount   = 1;
    return v;
}

Value *val_table(void) {
    Value *v   = (Value *)calloc(1, sizeof(Value));
    v->type    = VAL_TABLE;
    v->table   = table_new();
    v->refcount = 1;
    return v;
}

Value *val_array(void) {
    Value *v       = (Value *)calloc(1, sizeof(Value));
    v->type        = VAL_TABLE;
    v->table       = table_new();
    v->table->is_array = 1;
    v->refcount    = 1;
    return v;
}

Value *val_func(Node *node, Env *closure) {
    Value *v         = (Value *)calloc(1, sizeof(Value));
    v->type          = VAL_FUNCTION;
    v->func.node     = node;
    v->func.closure  = closure;
    v->func.is_async = node ? node->is_async : 0;
    v->func.is_inline = node ? node->is_inline : 0;
    v->refcount      = 1;
    return v;
}

Value *val_native(NativeFunc fn) {
    Value *v    = (Value *)calloc(1, sizeof(Value));
    v->type     = VAL_NATIVE;
    v->native   = fn;
    v->refcount = 1;
    return v;
}

Value *val_class(Class *cls) {
    Value *v   = (Value *)calloc(1, sizeof(Value));
    v->type    = VAL_CLASS;
    v->cls     = cls;
    v->refcount = 1;
    return v;
}

Value *val_userdata(void *ptr) {
    Value *v       = (Value *)calloc(1, sizeof(Value));
    v->type        = VAL_USERDATA;
    v->userdata    = ptr;
    v->refcount    = 1;
    return v;
}

/* ============================================================
   VALUE REFERENCE COUNTING
   ============================================================ */
void val_retain(Value *v) {
    if (v) v->refcount++;
}

void val_release(Value *v) {
    if (!v) return;
    v->refcount--;
    if (v->refcount > 0) return;
    /* free resources */
    if (v->type == VAL_STRING && v->str.s) {
        free(v->str.s);
        v->str.s = NULL;
    }
    if (v->type == VAL_TABLE && v->table) {
        table_free(v->table);
        v->table = NULL;
    }
    free(v);
}

Value *val_copy(Value *v) {
    if (!v) return val_nil();
    switch (v->type) {
        case VAL_NIL:    return val_nil();
        case VAL_BOOL:   return val_bool(v->b);
        case VAL_NUMBER: return val_number(v->n);
        case VAL_STRING: return val_string(v->str.s);
        case VAL_TABLE:  { Value *nv = val_table(); nv->table = table_copy(v->table); return nv; }
        default:
            val_retain(v);
            return v;
    }
}

/* ============================================================
   VALUE UTILITIES
   ============================================================ */
int val_truthy(Value *v) {
    if (!v || v->type == VAL_NIL)  return 0;
    if (v->type == VAL_BOOL)       return v->b;
    if (v->type == VAL_NUMBER)     return v->n != 0.0;
    if (v->type == VAL_STRING)     return v->str.len > 0;
    if (v->type == VAL_TABLE)      return 1;
    if (v->type == VAL_FUNCTION)   return 1;
    if (v->type == VAL_NATIVE)     return 1;
    if (v->type == VAL_CLASS)      return 1;
    return 0;
}

int val_equal(Value *a, Value *b) {
    if (!a && !b) return 1;
    if (!a || !b) return 0;
    if (a->type != b->type) {
        /* number == number across int/float */
        if (a->type == VAL_NUMBER && b->type == VAL_NUMBER)
            return a->n == b->n;
        return 0;
    }
    switch (a->type) {
        case VAL_NIL:    return 1;
        case VAL_BOOL:   return a->b == b->b;
        case VAL_NUMBER: return a->n == b->n;
        case VAL_STRING: return strcmp(a->str.s, b->str.s) == 0;
        case VAL_TABLE:  return a->table == b->table;
        default:         return a == b;
    }
}

void val_tostring(Value *v, char *buf, int size) {
    if (!v || v->type == VAL_NIL) {
        snprintf(buf, size, "nil"); return;
    }
    switch (v->type) {
        case VAL_BOOL:
            snprintf(buf, size, "%s", v->b ? "true" : "false"); break;
        case VAL_NUMBER:
            if (v->n == (long long)v->n && v->n >= -1e15 && v->n <= 1e15)
                snprintf(buf, size, "%lld", (long long)v->n);
            else
                snprintf(buf, size, "%g", v->n);
            break;
        case VAL_STRING:
            snprintf(buf, size, "%s", v->str.s ? v->str.s : ""); break;
        case VAL_TABLE:
            if (v->table && v->table->metaname[0])
                snprintf(buf, size, "[%s instance]", v->table->metaname);
            else if (v->table && v->table->is_array)
                snprintf(buf, size, "[Array len=%d]", v->table->array_len);
            else
                snprintf(buf, size, "[table]");
            break;
        case VAL_FUNCTION:
            snprintf(buf, size, "[function]"); break;
        case VAL_NATIVE:
            snprintf(buf, size, "[native]"); break;
        case VAL_CLASS:
            snprintf(buf, size, "[class %s]",
                     v->cls ? v->cls->name : "?"); break;
        case VAL_USERDATA:
            snprintf(buf, size, "[userdata %p]", v->userdata); break;
        default:
            snprintf(buf, size, "[unknown]"); break;
    }
}

void val_print(Value *v) {
    char buf[2048];
    val_tostring(v, buf, 2047);
    printf("%s", buf);
}

/* ============================================================
   TABLE IMPLEMENTATION
   ============================================================ */
static unsigned int tbl_hash(const char *key) {
    unsigned int h = 5381;
    while (*key) h = ((h << 5) + h) + (unsigned char)*key++;
    return h % 64;
}

Table *table_new(void) {
    Table *t = (Table *)calloc(1, sizeof(Table));
    return t;
}

void table_free(Table *t) {
    if (!t) return;
    for (int i = 0; i < 64; i++) {
        TableEntry *e = t->buckets[i];
        while (e) {
            TableEntry *nx = e->next;
            val_release(e->val);
            free(e);
            e = nx;
        }
    }
    if (t->array_data) {
        for (int i = 0; i < t->array_len; i++)
            val_release(t->array_data[i]);
        free(t->array_data);
    }
    free(t);
}

void table_set(Table *t, const char *key, Value *val) {
    unsigned int h = tbl_hash(key);
    TableEntry *e  = t->buckets[h];
    while (e) {
        if (strcmp(e->key, key) == 0) {
            val_release(e->val);
            e->val = val;
            if (val) val_retain(val);
            return;
        }
        e = e->next;
    }
    /* new entry */
    TableEntry *ne = (TableEntry *)calloc(1, sizeof(TableEntry));
    lpp_copy(ne->key, 256, key);
    ne->val        = val;
    if (val) val_retain(val);
    ne->next       = t->buckets[h];
    t->buckets[h]  = ne;
    t->count++;
}

Value *table_get(Table *t, const char *key) {
    if (!t) return NULL;
    unsigned int h = tbl_hash(key);
    TableEntry *e  = t->buckets[h];
    while (e) {
        if (strcmp(e->key, key) == 0) return e->val;
        e = e->next;
    }
    return NULL;
}

void table_set_idx(Table *t, int idx, Value *val) {
    /* grow array_data if needed */
    if (idx >= t->array_cap) {
        int newcap = idx + 64;
        t->array_data = (Value **)realloc(t->array_data,
                                           newcap * sizeof(Value *));
        for (int i = t->array_cap; i < newcap; i++)
            t->array_data[i] = NULL;
        t->array_cap = newcap;
    }
    if (t->array_data[idx]) val_release(t->array_data[idx]);
    t->array_data[idx] = val;
    if (val) val_retain(val);
    if (idx >= t->array_len) t->array_len = idx + 1;
}

Value *table_get_idx(Table *t, int idx) {
    if (!t || idx < 0 || idx >= t->array_len) return NULL;
    if (t->array_data) return t->array_data[idx];
    return NULL;
}

int table_length(Table *t) {
    if (!t) return 0;
    if (t->is_array) return t->array_len;
    return t->count;
}

void table_push(Table *t, Value *val) {
    table_set_idx(t, t->array_len, val);
}

Value *table_pop(Table *t) {
    if (!t || t->array_len == 0) return val_nil();
    t->array_len--;
    Value *v = t->array_data[t->array_len];
    t->array_data[t->array_len] = NULL;
    return v ? v : val_nil();
}

void table_remove(Table *t, const char *key) {
    if (!t) return;
    unsigned int h = tbl_hash(key);
    TableEntry **prev = &t->buckets[h];
    TableEntry *e = *prev;
    while (e) {
        if (strcmp(e->key, key) == 0) {
            *prev = e->next;
            val_release(e->val);
            free(e);
            t->count--;
            return;
        }
        prev = &e->next;
        e = e->next;
    }
}

Table *table_copy(Table *t) {
    if (!t) return table_new();
    Table *nt = table_new();
    nt->is_array  = t->is_array;
    nt->array_len = t->array_len;
    lpp_copy(nt->metaname, 128, t->metaname);
    for (int i = 0; i < 64; i++) {
        TableEntry *e = t->buckets[i];
        while (e) {
            table_set(nt, e->key, val_copy(e->val));
            e = e->next;
        }
    }
    if (t->array_data) {
        nt->array_cap  = t->array_cap;
        nt->array_data = (Value **)calloc(nt->array_cap, sizeof(Value *));
        for (int i = 0; i < t->array_len; i++) {
            nt->array_data[i] = t->array_data[i] ?
                val_copy(t->array_data[i]) : NULL;
        }
    }
    return nt;
}

/* ============================================================
   CLASS IMPLEMENTATION
   ============================================================ */
Class *class_new(const char *name, const char *parent) {
    Class *c = (Class *)calloc(1, sizeof(Class));
    if (name)   lpp_copy(c->name, 256, name);
    if (parent) lpp_copy(c->parent, 256, parent);
    c->fields  = table_new();
    c->methods = table_new();
    c->statics = table_new();
    return c;
}

void class_free(Class *c) {
    if (!c) return;
    table_free(c->fields);
    table_free(c->methods);
    table_free(c->statics);
    free(c);
}

void class_set_method(Class *c, const char *name, Node *fn, Env *env) {
    Value *v = val_func(fn, env);
    table_set(c->methods, name, v);
    val_release(v);
}

Value *class_get_method(Class *c, const char *name) {
    if (!c) return NULL;
    Value *v = table_get(c->methods, name);
    if (v) return v;
    /* walk inheritance chain */
    if (c->parent_class)
        return class_get_method(c->parent_class, name);
    return NULL;
}

void class_set_field(Class *c, const char *name, Value *val) {
    table_set(c->fields, name, val);
}

Value *class_get_field(Class *c, const char *name) {
    if (!c) return NULL;
    Value *v = table_get(c->fields, name);
    if (v) return v;
    if (c->parent_class)
        return class_get_field(c->parent_class, name);
    return NULL;
}

Value *class_instantiate(Interp *it, Class *c, Value **args, int nargs) {
    /* create object table */
    Value *obj    = val_table();
    lpp_copy(obj->table->metaname, 128, c->name);
    obj->table->meta = c;

    /* copy default field values from class and all parents */
    Class *walk = c;
    while (walk) {
        for (int i = 0; i < 64; i++) {
            TableEntry *e = walk->fields->buckets[i];
            while (e) {
                /* only set if not already set (child overrides parent) */
                if (!table_get(obj->table, e->key))
                    table_set(obj->table, e->key, val_copy(e->val));
                e = e->next;
            }
        }
        walk = walk->parent_class;
    }

    /* store class reference */
    Value *cls_ref = val_class(c);
    table_set(obj->table, "__class", cls_ref);
    val_release(cls_ref);

    /* call constructor if args provided OR constructor takes no params */
    Value *ctor = class_get_method(c, "init");
    if (!ctor) ctor = class_get_method(c, "new");
    if (ctor && ctor->type == VAL_FUNCTION && ctor->func.node) {
        /* only auto-call if: args provided, OR constructor has no params */
        int has_params = (ctor->func.node->params != NULL);
        if (nargs > 0 || !has_params) {
            Env *fenv = env_new(ctor->func.closure ? ctor->func.closure : it->global);
            env_set_local(fenv, "self", obj);
            Node *param = ctor->func.node->params;
            for (int i = 0; i < nargs && param; i++, param = param->next)
                env_set_local(fenv, param->sval, args[i]);
            it->stack_top++;
            if (it->stack_top < LUAPP_CALL_DEPTH) {
                lpp_copy(it->stack[it->stack_top].func_name, 256, "init");
                it->stack[it->stack_top].line = ctor->func.node->line;
            }
            exec_block(it, fenv, ctor->func.node->body);
            it->returning = 0;
            it->stack_top--;
            env_free(fenv);
        }
    }

    return obj;
}

/* ============================================================
   ENVIRONMENT IMPLEMENTATION
   ============================================================ */
Env *env_new(Env *parent) {
    Env *e    = (Env *)calloc(1, sizeof(Env));
    e->parent = parent;
    e->is_global = (parent == NULL);
    return e;
}

void env_free(Env *e) {
    if (!e) return;
    for (int i = 0; i < e->count; i++)
        val_release(e->vals[i]);
    free(e);
}

void env_set_local(Env *e, const char *name, Value *val) {
    for (int i = 0; i < e->count; i++) {
        if (strcmp(e->names[i], name) == 0) {
            val_release(e->vals[i]);
            e->vals[i] = val;
            if (val) val_retain(val);
            return;
        }
    }
    if (e->count < LUAPP_MAX_VARS) {
        lpp_copy(e->names[e->count], 256, name);
        e->vals[e->count] = val;
        if (val) val_retain(val);
        e->count++;
    }
}

void env_set(Env *e, const char *name, Value *val) {
    /* search existing scopes first */
    Env *cur = e;
    while (cur) {
        for (int i = 0; i < cur->count; i++) {
            if (strcmp(cur->names[i], name) == 0) {
                val_release(cur->vals[i]);
                cur->vals[i] = val;
                if (val) val_retain(val);
                return;
            }
        }
        if (cur->is_global) break;
        cur = cur->parent;
    }
    /* set in current scope */
    env_set_local(e, name, val);
}

Value *env_get(Env *e, const char *name) {
    Env *cur = e;
    while (cur) {
        for (int i = 0; i < cur->count; i++) {
            if (strcmp(cur->names[i], name) == 0)
                return cur->vals[i];
        }
        cur = cur->parent;
    }
    return NULL;
}

Env *env_global(Env *e) {
    while (e && e->parent) e = e->parent;
    return e;
}

/* ============================================================
   SMART ERROR MESSAGES
   ============================================================ */
void interp_smart_error(Interp *it, const char *varname,
                        const char *op, int line) {
    char msg[1024];
    snprintf(msg, 1023,
        "\n"
        "  Error on Line %d:\n"
        "  '%s' is nil -- cannot use '%s'\n"
        "\n"
        "  Possible fixes:\n"
        "  1. Make sure '%s' is declared:  var %s = ...\n"
        "  2. Check spelling of '%s'\n"
        "  3. Use null safety:  %s?.%s\n"
        "\n"
        "  %d | ... %s %s ...\n"
        "       %*s^\n",
        line, varname, op,
        varname, varname,
        varname,
        varname, op,
        line,
        varname, op,
        (int)strlen(varname) + 5, "");
    it->error      = 1;
    it->error_line = line;
    lpp_copy(it->errmsg, 1024, msg);
}

void interp_error(Interp *it, const char *fmt, ...) {
    if (it->error) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(it->errmsg, 1023, fmt, ap);
    va_end(ap);
    it->error = 1;
}

int interp_has_error(Interp *it) { return it->error; }
const char *interp_get_error(Interp *it) { return it->errmsg; }
void interp_clear_error(Interp *it) {
    it->error = 0;
    it->errmsg[0] = '\0';
    it->error_line = 0;
}

/* ============================================================
   F-STRING EVALUATION
   ============================================================ */
static Value *eval_fstring(Interp *it, Env *env, Node *n) {
    FStringSegment *seg = n->fsegs;
    char buf[8192];
    int  pos = 0;
    while (seg && pos < 8190) {
        if (!seg->is_expr) {
            int len = (int)strlen(seg->text);
            if (pos + len < 8190) {
                memcpy(buf + pos, seg->text, len);
                pos += len;
            }
        } else if (seg->expr) {
            Value *v = eval_node(it, env, seg->expr);
            char tmp[512];
            val_tostring(v, tmp, 511);
            int len = (int)strlen(tmp);
            if (pos + len < 8190) {
                memcpy(buf + pos, tmp, len);
                pos += len;
            }
        }
        seg = seg->next;
    }
    buf[pos] = '\0';
    return val_string(buf);
}

/* ============================================================
   BINARY OPERATION EVALUATION
   ============================================================ */
static Value *eval_binary(Interp *it, Env *env, Node *n) {
    const char *op = n->op;

    /* short-circuit for and/or */
    if (strcmp(op, "and") == 0) {
        Value *l = eval_node(it, env, n->left);
        if (!val_truthy(l)) return l;
        val_release(l);
        return eval_node(it, env, n->right);
    }
    if (strcmp(op, "or") == 0) {
        Value *l = eval_node(it, env, n->left);
        if (val_truthy(l)) return l;
        val_release(l);
        return eval_node(it, env, n->right);
    }

    Value *l = eval_node(it, env, n->left);
    Value *r = eval_node(it, env, n->right);

    /* string concatenation .. */
    if (strcmp(op, "..") == 0) {
        char lb[2048], rb[2048];
        val_tostring(l, lb, 2047);
        val_tostring(r, rb, 2047);
        char res[4096];
        snprintf(res, 4095, "%s%s", lb, rb);
        val_release(l); val_release(r);
        return val_string(res);
    }

    /* arithmetic -- both must be numbers */
    double lv = 0, rv = 0;
    if (l->type == VAL_NUMBER) lv = l->n;
    else if (l->type == VAL_STRING && l->str.s) lv = atof(l->str.s);
    if (r->type == VAL_NUMBER) rv = r->n;
    else if (r->type == VAL_STRING && r->str.s) rv = atof(r->str.s);

    Value *res = NULL;

    if (strcmp(op, "+")  == 0) res = val_number(lv + rv);
    else if (strcmp(op, "-")  == 0) res = val_number(lv - rv);
    else if (strcmp(op, "*")  == 0) res = val_number(lv * rv);
    else if (strcmp(op, "/")  == 0) {
        if (rv == 0.0) { interp_error(it, "Error: division by zero on line %d", n->line); res = val_nil(); }
        else res = val_number(lv / rv);
    }
    else if (strcmp(op, "//") == 0) {
        if (rv == 0.0) { interp_error(it, "Error: floor division by zero on line %d", n->line); res = val_nil(); }
        else res = val_number(floor(lv / rv));
    }
    else if (strcmp(op, "%")  == 0) res = val_number(fmod(lv, rv));
    else if (strcmp(op, "^")  == 0) res = val_number(pow(lv, rv));
    /* comparison */
    else if (strcmp(op, "==") == 0) res = val_bool(val_equal(l, r));
    else if (strcmp(op, "~=") == 0) res = val_bool(!val_equal(l, r));
    else if (strcmp(op, "!=") == 0) res = val_bool(!val_equal(l, r));
    else if (strcmp(op, "<")  == 0) res = val_bool(lv < rv);
    else if (strcmp(op, ">")  == 0) res = val_bool(lv > rv);
    else if (strcmp(op, "<=") == 0) res = val_bool(lv <= rv);
    else if (strcmp(op, ">=") == 0) res = val_bool(lv >= rv);
    /* bitwise */
    else if (strcmp(op, "&")  == 0) res = val_number((double)((long long)lv & (long long)rv));
    else if (strcmp(op, "|")  == 0) res = val_number((double)((long long)lv | (long long)rv));
    else if (strcmp(op, "<<") == 0) res = val_number((double)((long long)lv << (int)rv));
    else if (strcmp(op, ">>") == 0) res = val_number((double)((long long)lv >> (int)rv));
    else res = val_nil();

    val_release(l);
    val_release(r);
    return res;
}

/* ============================================================
   FIELD ACCESS ON OBJECT
   ============================================================ */
static Value *get_field(Interp *it, Value *obj, const char *field) {
    /* suppress unused warning */ (void)it;
    if (!obj) return val_nil();
    if (obj->type == VAL_TABLE && obj->table) {
        /* check instance fields first */
        Value *v = table_get(obj->table, field);
        if (v) return v;
        /* check class methods */
        if (obj->table->meta) {
            Value *mv = class_get_method(obj->table->meta, field);
            if (mv) return mv;
            /* check class fields */
            mv = class_get_field(obj->table->meta, field);
            if (mv) return mv;
        }
        /* built-in array properties */
        if (obj->table->is_array) {
            if (strcmp(field, "length") == 0 ||
                strcmp(field, "len")    == 0 ||
                strcmp(field, "size")   == 0)
                return val_number(obj->table->array_len);
        }
        return val_nil();
    }
    if (obj->type == VAL_CLASS && obj->cls) {
        /* static field access */
        Value *v = table_get(obj->cls->statics, field);
        if (v) return v;
        v = class_get_method(obj->cls, field);
        if (v) return v;
    }
    return val_nil();
}

static void set_field(Interp *it, Value *obj, const char *field, Value *val) {
    if (!obj || obj->type != VAL_TABLE || !obj->table) {
        interp_error(it, "Error: cannot set field '%s' on non-table value", field);
        return;
    }
    table_set(obj->table, field, val);
}

/* ============================================================
   FUNCTION CALL
   ============================================================ */
static Value *call_function(Interp *it, Value *fn,
                            Value *self_val,
                            Value **args, int nargs) {
    if (!fn) return val_nil();

    if (fn->type == VAL_NATIVE) {
        /* native C function -- pass args directly */
        Value **full_args = args;
        Value  *result    = fn->native(it, full_args, nargs);
        return result ? result : val_nil();
    }

    if (fn->type == VAL_CLASS) {
        /* instantiate class */
        return class_instantiate(it, fn->cls, args, nargs);
    }

    if (fn->type != VAL_FUNCTION || !fn->func.node) return val_nil();

    Node *fnode = fn->func.node;
    Env  *fenv  = env_new(fn->func.closure ? fn->func.closure : it->global);

    /* bind self */
    if (self_val) env_set_local(fenv, "self", self_val);

    /* bind parameters to arguments */
    Node *param = fnode->params;
    int   pi    = 0;
    while (param && pi < nargs) {
        if (param->type == NODE_VARARG) {
            /* pack remaining args into array */
            Value *va = val_array();
            for (int i = pi; i < nargs; i++)
                table_push(va->table, args[i]);
            env_set_local(fenv, "arg", va);
            val_release(va);
            break;
        }
        env_set_local(fenv, param->sval, args[pi]);
        param = param->next;
        pi++;
    }
    /* nil for missing args */
    while (param && param->type != NODE_VARARG) {
        env_set_local(fenv, param->sval, val_nil());
        param = param->next;
    }

    /* push call frame */
    if (it->stack_top < LUAPP_CALL_DEPTH - 1) {
        it->stack_top++;
        lpp_copy(it->stack[it->stack_top].func_name, 256, fnode->sval);
        it->stack[it->stack_top].line = fnode->line;
    }

    exec_block(it, fenv, fnode->body);

    Value *ret = val_nil();
    if (it->ret_val) {
        ret = it->ret_val;
        it->ret_val = NULL;
        /* ret is already retained from when it was set */
    }
    it->returning = 0;
    it->stack_top--;
    env_free(fenv);
    return ret;
}

/* ============================================================
   EVALUATE CALL NODE
   ============================================================ */
static Value *eval_call(Interp *it, Env *env, Node *n) {
    Value *fn = eval_node(it, env, n->left);
    if (!fn || (fn->type != VAL_FUNCTION &&
                fn->type != VAL_NATIVE   &&
                fn->type != VAL_CLASS)) {
        /* smart error: not a function */
        if (!fn || fn->type == VAL_NIL) {
            interp_smart_error(it, n->sval, "()", n->line);
        } else {
            interp_error(it,
                "Error on Line %d: '%s' is a %s, not a function",
                n->line, n->sval, val_type_name(fn ? fn->type : VAL_NIL));
        }
        return val_nil();
    }

    /* collect arguments */
    Value *arg_vals[LUAPP_MAX_ARGS];
    int    nargs = 0;
    Node  *anode = n->args;
    while (anode && nargs < LUAPP_MAX_ARGS) {
        arg_vals[nargs++] = eval_node(it, env, anode);
        anode = anode->next;
    }

    Value *result = call_function(it, fn, NULL, arg_vals, nargs);

    for (int i = 0; i < nargs; i++) val_release(arg_vals[i]);
    val_release(fn);
    return result;
}

/* ============================================================
   EVALUATE METHOD CALL  obj.method(...)
   ============================================================ */
static Value *eval_method(Interp *it, Env *env, Node *n) {
    Value *obj = eval_node(it, env, n->left);
    if (!obj || obj->type == VAL_NIL) {
        interp_smart_error(it, n->left ? n->left->sval : "object",
                           n->sval, n->line);
        return val_nil();
    }

    Value *method = get_field(it, obj, n->sval);
    if (!method || (method->type != VAL_FUNCTION &&
                    method->type != VAL_NATIVE)) {
        interp_error(it,
            "Error on Line %d: '%s' has no method '%s'\n"
            "  Available: check class definition for %s",
            n->line,
            obj->table ? obj->table->metaname : val_type_name(obj->type),
            n->sval,
            obj->table ? obj->table->metaname : "this type");
        val_release(obj);
        return val_nil();
    }
    val_retain(method); /* retain before use -- get_field returns raw ptr */

    /* collect arguments */
    Value *arg_vals[LUAPP_MAX_ARGS];
    int    nargs = 0;
    Node  *anode = n->args;
    while (anode && nargs < LUAPP_MAX_ARGS) {
        arg_vals[nargs++] = eval_node(it, env, anode);
        anode = anode->next;
    }

    val_retain(obj); /* retain obj before call -- result may be obj (return self) */
    Value *result = call_function(it, method, obj, arg_vals, nargs);

    for (int i = 0; i < nargs; i++) val_release(arg_vals[i]);
    val_release(method);
    val_release(obj); /* release the extra retain */
    val_release(obj); /* release the original eval retain */
    return result;
}

/* ============================================================
   EVALUATE PATTERN MATCH
   ============================================================ */
static Value *eval_match(Interp *it, Env *env, Node *n) {
    Value *subject = eval_node(it, env, n->cond);
    Node  *cas     = n->cases;
    Value *result  = val_nil();

    while (cas) {
        if (cas->type == NODE_CASE_DEFAULT) {
            /* default case _ */
            val_release(result);
            result = exec_block(it, env, cas->body);
            break;
        }
        if (cas->type == NODE_CASE) {
            Value *pattern = eval_node(it, env, cas->cond);
            int matches = val_equal(subject, pattern);
            /* range match: number in range */
            if (!matches && subject->type == VAL_NUMBER &&
                pattern->type == VAL_NUMBER)
                matches = (subject->n == pattern->n);
            val_release(pattern);
            if (matches) {
                val_release(result);
                result = exec_block(it, env, cas->body);
                break;
            }
        }
        cas = cas->next;
    }
    val_release(subject);
    return result;
}

/* ============================================================
   EVALUATE PIPELINE  a |> f
   ============================================================ */
static Value *eval_pipeline(Interp *it, Env *env, Node *n) {
    Value *left = eval_node(it, env, n->left);
    Value *fn   = eval_node(it, env, n->right);

    if (!fn || (fn->type != VAL_FUNCTION && fn->type != VAL_NATIVE)) {
        interp_error(it, "Error on Line %d: right side of |> must be a function", n->line);
        val_release(left);
        val_release(fn);
        return val_nil();
    }

    Value *args[1] = { left };
    Value *result  = call_function(it, fn, NULL, args, 1);
    val_release(left);
    val_release(fn);
    return result;
}

/* ============================================================
   EVALUATE ARRAY NEW  Array(...)
   ============================================================ */
static Value *eval_array_new(Interp *it, Env *env, Node *n) {
    Value *arr = val_array();
    Node  *elem = n->args;
    while (elem) {
        Value *v = eval_node(it, env, elem);
        table_push(arr->table, v);
        val_release(v);
        elem = elem->next;
    }
    return arr;
}

/* ============================================================
   EVALUATE TABLE CONSTRUCTOR  { key=val, ... }
   ============================================================ */
static Value *eval_table_new(Interp *it, Env *env, Node *n) {
    Value *tbl = val_table();
    Node  *field = n->body;
    int    idx   = 1;
    while (field) {
        if (field->sval[0]) {
            /* key = val */
            Value *v = eval_node(it, env, field->left);
            table_set(tbl->table, field->sval, v);
            val_release(v);
        } else if (field->left && !field->right) {
            /* positional value */
            Value *v = eval_node(it, env, field->left);
            char key[32];
            snprintf(key, 31, "%d", idx++);
            table_set(tbl->table, key, v);
            val_release(v);
        } else if (field->left && field->right) {
            /* [expr] = val */
            Value *k = eval_node(it, env, field->left);
            Value *v = eval_node(it, env, field->right);
            char  ks[256];
            val_tostring(k, ks, 255);
            table_set(tbl->table, ks, v);
            val_release(k);
            val_release(v);
        }
        field = field->next;
    }
    return tbl;
}

/* ============================================================
   MAIN EVAL NODE
   ============================================================ */
static Value *eval_node(Interp *it, Env *env, Node *n) {
    if (!n || it->error) return val_nil();

    switch (n->type) {

        /* --- Literals --- */
        case NODE_NIL:    return val_nil();
        case NODE_BOOL:   return val_bool(n->ival);
        case NODE_NUMBER: return val_number(n->nval);
        case NODE_STRING: return val_string(n->sval);
        case NODE_VARARG: {
            Value *v = env_get(env, "arg");
            return v ? (val_retain(v), v) : val_nil();
        }

        /* --- F-string --- */
        case NODE_FSTRING:
            return eval_fstring(it, env, n);

        /* --- Name lookup --- */
        case NODE_NAME: {
            Value *v = env_get(env, n->sval);
            if (!v) {
                /* check class registry */
                for (int i = 0; i < it->nclasses; i++) {
                    if (strcmp(it->classes[i]->name, n->sval) == 0)
                        return val_class(it->classes[i]);
                }
                return val_nil();
            }
            val_retain(v);
            return v;
        }

        /* --- Self --- */
        case NODE_SELF: {
            Value *v = env_get(env, "self");
            if (v) { val_retain(v); return v; }
            return val_nil();
        }

        /* --- Super --- */
        case NODE_SUPER: {
            Value *self = env_get(env, "self");
            if (self && self->type == VAL_TABLE && self->table->meta) {
                Class *parent = self->table->meta->parent_class;
                if (parent) return val_class(parent);
            }
            return val_nil();
        }

        /* --- Field access  obj.field --- */
        case NODE_FIELD: {
            Value *obj = eval_node(it, env, n->left);
            Value *v   = get_field(it, obj, n->sval);
            val_release(obj);
            if (!v) return val_nil();
            val_retain(v);
            return v;
        }

        /* --- Safe navigation  obj?.field --- */
        case NODE_SAFE_NAV: {
            Value *obj = eval_node(it, env, n->left);
            if (!obj || obj->type == VAL_NIL) {
                val_release(obj);
                return val_nil();
            }
            Value *v = get_field(it, obj, n->sval);
            val_release(obj);
            if (!v) return val_nil();
            val_retain(v);
            return v;
        }

        /* --- Null coalescing  a ?? b --- */
        case NODE_NULL_COAL: {
            Value *l = eval_node(it, env, n->left);
            if (l && l->type != VAL_NIL) return l;
            val_release(l);
            return eval_node(it, env, n->right);
        }

        /* --- Index  obj[key] --- */
        case NODE_INDEX: {
            Value *obj = eval_node(it, env, n->left);
            Value *key = eval_node(it, env, n->right);
            Value *res = val_nil();
            if (obj && obj->type == VAL_TABLE && obj->table) {
                if (key->type == VAL_NUMBER) {
                    /* 1-based indexing for arrays */
                    int idx = (int)key->n - 1;
                    Value *iv = table_get_idx(obj->table, idx);
                    if (iv) { val_retain(iv); res = iv; }
                } else {
                    char ks[256];
                    val_tostring(key, ks, 255);
                    Value *iv = table_get(obj->table, ks);
                    if (iv) { val_retain(iv); res = iv; }
                }
            }
            val_release(obj);
            val_release(key);
            return res;
        }

        /* --- Binary --- */
        case NODE_BINARY:
            return eval_binary(it, env, n);

        /* --- Unary --- */
        case NODE_UNARY: {
            Value *v = eval_node(it, env, n->left);
            if (strcmp(n->op, "-") == 0) {
                double nv = (v->type == VAL_NUMBER) ? -v->n : 0;
                val_release(v);
                return val_number(nv);
            }
            if (strcmp(n->op, "not") == 0 || strcmp(n->op, "!") == 0) {
                int t = !val_truthy(v);
                val_release(v);
                return val_bool(t);
            }
            if (strcmp(n->op, "#") == 0) {
                double len = 0;
                if (v->type == VAL_STRING) len = v->str.len;
                else if (v->type == VAL_TABLE) len = table_length(v->table);
                val_release(v);
                return val_number(len);
            }
            return v;
        }

        /* --- Ternary  cond ? a : b --- */
        case NODE_TERNARY: {
            Value *cond = eval_node(it, env, n->cond);
            int    t    = val_truthy(cond);
            val_release(cond);
            return eval_node(it, env, t ? n->left : n->right);
        }

        /* --- Pipeline  a |> f --- */
        case NODE_PIPELINE:
            return eval_pipeline(it, env, n);

        /* --- Match --- */
        case NODE_MATCH:
            return eval_match(it, env, n);

        /* --- Call --- */
        case NODE_CALL:
            return eval_call(it, env, n);

        /* --- Method call --- */
        case NODE_METHOD_CALL:
            return eval_method(it, env, n);

        /* --- New --- */
        case NODE_NEW: {
            Class *cls = NULL;
            for (int i = 0; i < it->nclasses; i++) {
                if (strcmp(it->classes[i]->name, n->sval) == 0) {
                    cls = it->classes[i]; break;
                }
            }
            if (!cls) {
                interp_error(it, "Error on Line %d: class '%s' not found", n->line, n->sval);
                return val_nil();
            }
            Value *args[LUAPP_MAX_ARGS];
            int    nargs = 0;
            Node  *anode = n->args;
            while (anode && nargs < LUAPP_MAX_ARGS)
                args[nargs++] = eval_node(it, env, anode), anode = anode->next;
            Value *obj = class_instantiate(it, cls, args, nargs);
            for (int i = 0; i < nargs; i++) val_release(args[i]);
            return obj;
        }

        /* --- Array new --- */
        case NODE_ARRAY_NEW:
            return eval_array_new(it, env, n);

        /* --- Table constructor --- */
        case NODE_TABLE:
            return eval_table_new(it, env, n);

        /* --- Function as expression value --- */
        case NODE_FUNC_DEF:
        case NODE_METHOD_DEF:
        case NODE_INLINE_FUNC: {
            Value *fn = val_func(n, env);
            fn->func.is_async  = n->is_async;
            fn->func.is_inline = n->is_inline;
            return fn;
        }

        /* --- Require --- */
        case NODE_REQUIRE: {
            /* stub: return module name as string */
            return val_string(n->sval);
        }

        /* --- Await --- */
        case NODE_AWAIT:
            return eval_node(it, env, n->left);

        default:
            interp_error(it, "Error on Line %d: unhandled expression kind '%s'",
                         n->line, node_type_name(n->type));
            return val_nil();
    }
}

/* ============================================================
   EXECUTE STATEMENT (assignment, print, if, while, etc.)
   ============================================================ */
static Value *exec_stmt(Interp *it, Env *env, Node *n) {
    if (!n || it->error) return NULL;

    switch (n->type) {

        /* --- Print --- */
        case NODE_PRINT: {
            Value *v = eval_node(it, env, n->left);
            char buf[4096];
            val_tostring(v, buf, 4095);
            if (it->print_fn) it->print_fn(buf);
            else printf("%s\n", buf);
            val_release(v);
            return NULL;
        }

        /* --- Var / Const declaration --- */
        case NODE_VAR_DECL:
        case NODE_CONST_DECL: {
            Value *v = n->left ? eval_node(it, env, n->left) : val_nil();
            env_set(env, n->sval, v);
            val_release(v);
            return NULL;
        }

        /* --- Assignment --- */
        case NODE_ASSIGN: {
            Value *val = eval_node(it, env, n->right);
            Node  *tgt = n->left;

            if (!tgt) { val_release(val); return NULL; }

            if (tgt->type == NODE_NAME) {
                env_set(env, tgt->sval, val);
            } else if (tgt->type == NODE_FIELD || tgt->type == NODE_SAFE_NAV) {
                Value *obj = eval_node(it, env, tgt->left);
                set_field(it, obj, tgt->sval, val);
                val_release(obj);
            } else if (tgt->type == NODE_INDEX) {
                Value *obj = eval_node(it, env, tgt->left);
                Value *key = eval_node(it, env, tgt->right);
                if (obj && obj->type == VAL_TABLE) {
                    if (key->type == VAL_NUMBER) {
                        table_set_idx(obj->table, (int)key->n - 1, val);
                    } else {
                        char ks[256]; val_tostring(key, ks, 255);
                        table_set(obj->table, ks, val);
                    }
                }
                val_release(obj); val_release(key);
            }
            val_release(val);
            return NULL;
        }

        /* --- Compound assignment  +=  -=  *=  /= --- */
        case NODE_COMPOUND_ASSIGN: {
            Node  *tgt = n->left;
            if (!tgt) return NULL;
            Value *cur = eval_node(it, env, tgt);
            Value *rhs = eval_node(it, env, n->right);
            double lv  = (cur->type == VAL_NUMBER) ? cur->n : 0;
            double rv  = (rhs->type == VAL_NUMBER) ? rhs->n : 0;
            double res = lv;
            if      (strncmp(n->op, "+=", 2) == 0) res = lv + rv;
            else if (strncmp(n->op, "-=", 2) == 0) res = lv - rv;
            else if (strncmp(n->op, "*=", 2) == 0) res = lv * rv;
            else if (strncmp(n->op, "/=", 2) == 0) res = rv ? lv / rv : 0;
            Value *newv = val_number(res);
            if (tgt->type == NODE_NAME) {
                env_set(env, tgt->sval, newv);
            } else if (tgt->type == NODE_FIELD) {
                Value *obj = eval_node(it, env, tgt->left);
                set_field(it, obj, tgt->sval, newv);
                val_release(obj);
            }
            val_release(cur); val_release(rhs); val_release(newv);
            return NULL;
        }

        /* --- If / Elseif / Else --- */
        case NODE_IF: {
            Value *cond = eval_node(it, env, n->cond);
            int    t    = val_truthy(cond);
            val_release(cond);
            if (t) {
                Env *benv = env_new(env);
                exec_block(it, benv, n->body);
                env_free(benv);
            } else if (n->elsebody) {
                if (n->elsebody->type == NODE_IF) {
                    exec_stmt(it, env, n->elsebody);
                } else {
                    Env *benv = env_new(env);
                    exec_block(it, benv, n->elsebody);
                    env_free(benv);
                }
            }
            return NULL;
        }

        /* --- While --- */
        case NODE_WHILE: {
            int limit = 10000000;
            while (limit-- > 0 && !it->error && !it->returning) {
                Value *cond = eval_node(it, env, n->cond);
                int    t    = val_truthy(cond);
                val_release(cond);
                if (!t) break;
                Env *benv = env_new(env);
                exec_block(it, benv, n->body);
                env_free(benv);
                if (it->breaking) { it->breaking = 0; break; }
                if (it->continuing) it->continuing = 0;
            }
            return NULL;
        }

        /* --- Repeat...Until --- */
        case NODE_REPEAT: {
            int limit = 10000000;
            do {
                Env *benv = env_new(env);
                exec_block(it, benv, n->body);
                env_free(benv);
                if (it->breaking) { it->breaking = 0; break; }
                Value *cond = eval_node(it, env, n->cond);
                int    t    = val_truthy(cond);
                val_release(cond);
                if (t) break;
            } while (limit-- > 0 && !it->error && !it->returning);
            return NULL;
        }

        /* --- For numeric  for i = start, limit, step do --- */
        case NODE_FOR_NUM: {
            Value *start_v = eval_node(it, env, n->init);
            Value *limit_v = eval_node(it, env, n->cond);
            Value *step_v  = n->step ? eval_node(it, env, n->step) : val_number(1);
            double cur_n   = start_v->n;
            double lim_n   = limit_v->n;
            double step_n  = step_v->n;
            val_release(start_v); val_release(limit_v); val_release(step_v);
            int limit = 10000000;
            while (limit-- > 0 && !it->error && !it->returning) {
                if (step_n > 0 && cur_n > lim_n) break;
                if (step_n < 0 && cur_n < lim_n) break;
                Env   *benv = env_new(env);
                Value *iv   = val_number(cur_n);
                env_set_local(benv, n->sval, iv);
                val_release(iv);
                exec_block(it, benv, n->body);
                env_free(benv);
                if (it->breaking) { it->breaking = 0; break; }
                if (it->continuing) it->continuing = 0;
                cur_n += step_n;
            }
            return NULL;
        }

        /* --- For-in  for k, v in iter do --- */
        case NODE_FOR_IN: {
            Value *iter = eval_node(it, env, n->init);
            if (iter && iter->type == VAL_TABLE && iter->table) {
                /* collect var names */
                Node *vn1 = n->params;
                Node *vn2 = vn1 ? vn1->next : NULL;

                if (iter->table->is_array || iter->table->array_data) {
                    /* array iteration */
                    for (int i = 0; i < iter->table->array_len &&
                                    !it->error && !it->returning; i++) {
                        Env   *benv = env_new(env);
                        Value *idx  = val_number(i + 1);
                        Value *val  = iter->table->array_data[i];
                        if (!val) val = val_nil();
                        else val_retain(val);
                        if (vn1 && vn2) {
                            env_set_local(benv, vn1->sval, idx);
                            env_set_local(benv, vn2->sval, val);
                        } else if (vn1) {
                            env_set_local(benv, vn1->sval, val);
                        }
                        val_release(idx); val_release(val);
                        exec_block(it, benv, n->body);
                        env_free(benv);
                        if (it->breaking) { it->breaking = 0; break; }
                        if (it->continuing) it->continuing = 0;
                    }
                } else {
                    /* hash table iteration */
                    for (int bi = 0; bi < 64 && !it->error && !it->returning; bi++) {
                        TableEntry *e = iter->table->buckets[bi];
                        while (e && !it->error && !it->returning) {
                            Env   *benv = env_new(env);
                            Value *kv   = val_string(e->key);
                            Value *vv   = e->val ? e->val : val_nil();
                            val_retain(vv);
                            if (vn1 && vn2) {
                                env_set_local(benv, vn1->sval, kv);
                                env_set_local(benv, vn2->sval, vv);
                            } else if (vn1) {
                                env_set_local(benv, vn1->sval, vv);
                            }
                            val_release(kv); val_release(vv);
                            exec_block(it, benv, n->body);
                            env_free(benv);
                            if (it->breaking) { it->breaking = 0; break; }
                            if (it->continuing) it->continuing = 0;
                            e = e->next;
                        }
                    }
                }
            }
            val_release(iter);
            return NULL;
        }

        /* --- Class definition --- */
        case NODE_CLASS: {
            Class *c = class_new(n->sval, n->sval2[0] ? n->sval2 : NULL);
            /* resolve parent */
            if (n->sval2[0]) {
                for (int i = 0; i < it->nclasses; i++) {
                    if (strcmp(it->classes[i]->name, n->sval2) == 0) {
                        c->parent_class = it->classes[i]; break;
                    }
                }
                /* also check env */
                Value *pv = env_get(env, n->sval2);
                if (pv && pv->type == VAL_CLASS && pv->cls)
                    c->parent_class = pv->cls;
            }
            /* process class body */
            Node *member = n->body ? n->body->body : NULL;
            while (member) {
                if (member->type == NODE_VAR_DECL) {
                    Value *fv = member->left ?
                        eval_node(it, env, member->left) : val_nil();
                    class_set_field(c, member->sval, fv);
                    val_release(fv);
                } else if (member->type == NODE_FUNC_DEF ||
                           member->type == NODE_METHOD_DEF) {
                    if (strcmp(member->sval, "init") == 0 ||
                        strcmp(member->sval, "new")  == 0)
                        c->constructor = member;
                    class_set_method(c, member->sval, member, env);
                } else if (member->type == NODE_STATIC_DEF) {
                    Value *sv = val_func(member, env);
                    table_set(c->statics, member->sval, sv);
                    val_release(sv);
                }
                member = member->next;
            }
            /* register class */
            if (it->nclasses < LUAPP_MAX_CLASSES)
                it->classes[it->nclasses++] = c;
            /* also set in env so it can be used as constructor */
            Value *cv = val_class(c);
            env_set(env, n->sval, cv);
            val_release(cv);
            return NULL;
        }

        /* --- Enum declaration ---
        ** Builds a plain table: MEMBER -> value (auto-incrementing
        ** from 1, resuming after an explicit value + 1 -- see
        ** emit_enum_def() in transpiler2/emitters/emit_class.c for
        ** the full rationale, identical semantics here) plus a
        ** `_names` reverse (value -> name) lookup table. NOTE: unlike
        ** the transpiler2 backend (the default, production path),
        ** this tree-walk interpreter is an opt-in debug backend
        ** (`--interp`) and deliberately does not also synthesize a
        ** `nameOf()` native method here -- reading `_names[value]`
        ** directly covers the same need with no added interpreter
        ** machinery. */
        case NODE_ENUM: {
            Value *ev = val_table();
            Value *namesv = val_table();
            double next_value = 1.0;
            Node *member = n->body ? n->body->body : NULL;
            while (member) {
                if (member->type == NODE_VAR_DECL) {
                    double this_value = next_value;
                    if (member->left) {
                        Value *ex = eval_node(it, env, member->left);
                        if (!ex) ex = val_nil();
                        if (ex->type == VAL_NUMBER) this_value = ex->n;
                        table_set(ev->table, member->sval, ex);
                        val_release(ex);
                    } else {
                        Value *nv = val_number(this_value);
                        table_set(ev->table, member->sval, nv);
                        val_release(nv);
                    }
                    Value *namev = val_string(member->sval);
                    /* table_set_idx is 0-based (matching NODE_INDEX's
                    ** read path, which does idx = key - 1 to implement
                    ** Lua++'s 1-based indexing) -- subtract 1 from the
                    ** enum's own 1-based value here, or every
                    ** _names[N] lookup lands one slot off. */
                    table_set_idx(namesv->table, (int)this_value - 1, namev);
                    val_release(namev);
                    next_value = this_value + 1.0;
                }
                member = member->next;
            }
            table_set(ev->table, "_names", namesv);
            val_release(namesv);
            env_set(env, n->sval, ev);
            val_release(ev);
            return NULL;
        }

        /* --- Function definition --- */
        case NODE_FUNC_DEF:
        case NODE_METHOD_DEF: {
            Value *fn = val_func(n, env);
            fn->func.is_async  = n->is_async;
            fn->func.is_inline = n->is_inline;
            env_set(env, n->sval, fn);
            val_release(fn);
            return NULL;
        }

        /* --- Return --- */
        case NODE_RETURN: {
            Value *v = n->left ? eval_node(it, env, n->left) : val_nil();
            if (it->ret_val) val_release(it->ret_val);
            it->ret_val  = v;
            it->returning = 1;
            return NULL;
        }

        /* --- Break --- */
        case NODE_BREAK:
            it->breaking = 1;
            return NULL;

        /* --- Continue --- */
        case NODE_CONTINUE:
            it->continuing = 1;
            return NULL;

        /* --- Do block --- */
        case NODE_DO_BLOCK: {
            Env *benv = env_new(env);
            exec_block(it, benv, n->body);
            env_free(benv);
            return NULL;
        }

        /* --- On event --- */
        case NODE_ON:
        case NODE_ONCE: {
            EventHandler *h = (EventHandler *)calloc(1, sizeof(EventHandler));
            lpp_copy(h->event, 256, n->sval);
            h->body    = n->body;
            h->closure = env;
            h->once    = (n->type == NODE_ONCE);
            h->next    = it->events;
            it->events = h;
            return NULL;
        }

        /* --- Emit event --- */
        case NODE_EMIT: {
            Value *arg = n->args ? eval_node(it, env, n->args) : NULL;
            Value *args_arr[1];
            int    nargs = 0;
            if (arg) { args_arr[0] = arg; nargs = 1; }
            interp_call_event(it, n->sval, args_arr, nargs);
            if (arg) val_release(arg);
            return NULL;
        }

        /* --- Match statement --- */
        case NODE_MATCH: {
            Value *v = eval_match(it, env, n);
            val_release(v);
            return NULL;
        }

        /* --- Expression as statement (call, pipeline, etc.) --- */
        case NODE_CALL: {
            Value *v = eval_call(it, env, n);
            val_release(v);
            return NULL;
        }
        case NODE_METHOD_CALL: {
            Value *v = eval_method(it, env, n);
            val_release(v);
            return NULL;
        }
        case NODE_PIPELINE: {
            Value *v = eval_pipeline(it, env, n);
            val_release(v);
            return NULL;
        }

        /* --- Label / Goto (no-op for now) --- */
        case NODE_LABEL:
        case NODE_GOTO:
            return NULL;

        /* --- Require / Import --- */
        case NODE_REQUIRE:
        case NODE_IMPORT:
            return NULL;

        default:
            /* try as expression */
            {
                Value *v = eval_node(it, env, n);
                val_release(v);
            }
            return NULL;
    }
}

/* ============================================================
   EXECUTE BLOCK
   ============================================================ */
static Value *exec_block(Interp *it, Env *env, Node *block) {
    if (!block || it->error) return NULL;
    Node *stmt = (block->type == NODE_BLOCK) ? block->body : block;
    while (stmt && !it->error && !it->returning &&
           !it->breaking && !it->continuing) {
        exec_stmt(it, env, stmt);
        stmt = stmt->next;
    }
    return NULL;
}

/* ============================================================
   EVENT SYSTEM
   ============================================================ */
void interp_call_event(Interp *it, const char *event,
                       Value **args, int nargs) {
    EventHandler *h = it->events;
    while (h) {
        if (strcmp(h->event, event) == 0) {
            if (h->once && h->fired) { h = h->next; continue; }
            h->fired = 1;
            Env *benv = env_new(h->closure ? h->closure : it->global);
            /* bind args */
            for (int i = 0; i < nargs; i++) {
                char name[32]; snprintf(name, 31, "arg%d", i + 1);
                env_set_local(benv, name, args[i]);
            }
            exec_block(it, benv, h->body);
            it->returning = 0;
            env_free(benv);
        }
        h = h->next;
    }
}

/* ============================================================
   NATIVE FUNCTION REGISTRATION
   ============================================================ */
void interp_register_native(Interp *it, const char *name, NativeFunc fn) {
    Value *v = val_native(fn);
    env_set(it->global, name, v);
    val_release(v);
}

/* ============================================================
   BUILT-IN NATIVE FUNCTIONS
   ============================================================ */
static Value *native_tostring(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1) return val_string("nil");
    char buf[1024];
    val_tostring(args[0], buf, 1023);
    return val_string(buf);
}

static Value *native_tonumber(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1) return val_nil();
    if (args[0]->type == VAL_NUMBER) return val_copy(args[0]);
    if (args[0]->type == VAL_STRING) return val_number(atof(args[0]->str.s));
    if (args[0]->type == VAL_BOOL)   return val_number(args[0]->b);
    return val_nil();
}

static Value *native_type(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1) return val_string("nil");
    return val_string(val_type_name(args[0]->type));
}

static Value *native_assert(Interp *it, Value **args, int nargs) {
    if (nargs < 1 || !val_truthy(args[0])) {
        const char *msg = (nargs >= 2 && args[1]->type == VAL_STRING)
            ? args[1]->str.s : "Assertion failed";
        interp_error(it, "Error: %s", msg);
    }
    return val_nil();
}

static Value *native_error(Interp *it, Value **args, int nargs) {
    char buf[512] = "Error";
    if (nargs >= 1) val_tostring(args[0], buf, 511);
    interp_error(it, "%s", buf);
    return val_nil();
}

static Value *native_print(Interp *it, Value **args, int nargs) {
    for (int i = 0; i < nargs; i++) {
        char buf[2048];
        val_tostring(args[i], buf, 2047);
        if (it->print_fn) it->print_fn(buf);
        else printf("%s", buf);
        if (i < nargs - 1) printf("\t");
    }
    printf("\n");
    return val_nil();
}

static Value *native_math_floor(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1 || args[0]->type != VAL_NUMBER) return val_number(0);
    return val_number(floor(args[0]->n));
}

static Value *native_math_ceil(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1 || args[0]->type != VAL_NUMBER) return val_number(0);
    return val_number(ceil(args[0]->n));
}

static Value *native_math_abs(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1 || args[0]->type != VAL_NUMBER) return val_number(0);
    return val_number(fabs(args[0]->n));
}

static Value *native_math_sqrt(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1 || args[0]->type != VAL_NUMBER) return val_number(0);
    return val_number(sqrt(args[0]->n));
}

static Value *native_math_max(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1) return val_number(0);
    double m = args[0]->n;
    for (int i = 1; i < nargs; i++)
        if (args[i]->n > m) m = args[i]->n;
    return val_number(m);
}

static Value *native_math_min(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1) return val_number(0);
    double m = args[0]->n;
    for (int i = 1; i < nargs; i++)
        if (args[i]->n < m) m = args[i]->n;
    return val_number(m);
}

static Value *native_math_sin(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1) return val_number(0);
    return val_number(sin(args[0]->n));
}

static Value *native_math_cos(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1) return val_number(0);
    return val_number(cos(args[0]->n));
}

static Value *native_math_random(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs == 0) return val_number((double)rand() / RAND_MAX);
    if (nargs == 1) return val_number((int)(rand() % (int)args[0]->n) + 1);
    int lo = (int)args[0]->n, hi = (int)args[1]->n;
    return val_number(lo + rand() % (hi - lo + 1));
}

static Value *native_string_len(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1 || args[0]->type != VAL_STRING) return val_number(0);
    return val_number(args[0]->str.len);
}

static Value *native_string_upper(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1 || args[0]->type != VAL_STRING) return val_string("");
    char buf[2048];
    lpp_copy(buf, 2048, args[0]->str.s);
    for (int i = 0; buf[i]; i++) buf[i] = toupper((unsigned char)buf[i]);
    return val_string(buf);
}

static Value *native_string_lower(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1 || args[0]->type != VAL_STRING) return val_string("");
    char buf[2048];
    lpp_copy(buf, 2048, args[0]->str.s);
    for (int i = 0; buf[i]; i++) buf[i] = tolower((unsigned char)buf[i]);
    return val_string(buf);
}

static Value *native_string_sub(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 2 || args[0]->type != VAL_STRING) return val_string("");
    int start = (int)args[1]->n - 1;
    int end   = nargs >= 3 ? (int)args[2]->n : args[0]->str.len;
    int len   = args[0]->str.len;
    if (start < 0) start = 0;
    if (end > len) end = len;
    if (start >= end) return val_string("");
    return val_string_n(args[0]->str.s + start, end - start);
}

static Value *native_array_push(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 2 || args[0]->type != VAL_TABLE) return val_nil();
    table_push(args[0]->table, args[1]);
    return val_nil();
}

static Value *native_array_pop(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1 || args[0]->type != VAL_TABLE) return val_nil();
    return table_pop(args[0]->table);
}

static Value *native_array_len(Interp *it, Value **args, int nargs) {
    (void)it;
    if (nargs < 1 || args[0]->type != VAL_TABLE) return val_number(0);
    return val_number(table_length(args[0]->table));
}

/* ============================================================
   REGISTER ALL BUILT-INS
   ============================================================ */
static void register_builtins(Interp *it) {
    /* core */
    interp_register_native(it, "tostring",     native_tostring);
    interp_register_native(it, "tonumber",     native_tonumber);
    interp_register_native(it, "type",         native_type);
    interp_register_native(it, "assert",       native_assert);
    interp_register_native(it, "error",        native_error);
    interp_register_native(it, "print",        native_print);

    /* math */
    interp_register_native(it, "floor",        native_math_floor);
    interp_register_native(it, "ceil",         native_math_ceil);
    interp_register_native(it, "abs",          native_math_abs);
    interp_register_native(it, "sqrt",         native_math_sqrt);
    interp_register_native(it, "max",          native_math_max);
    interp_register_native(it, "min",          native_math_min);
    interp_register_native(it, "sin",          native_math_sin);
    interp_register_native(it, "cos",          native_math_cos);
    interp_register_native(it, "random",       native_math_random);

    /* string */
    interp_register_native(it, "strlen",       native_string_len);
    interp_register_native(it, "strupper",     native_string_upper);
    interp_register_native(it, "strlower",     native_string_lower);
    interp_register_native(it, "strsub",       native_string_sub);

    /* array */
    interp_register_native(it, "push",         native_array_push);
    interp_register_native(it, "pop",          native_array_pop);
    interp_register_native(it, "len",          native_array_len);

    /* constants */
    Value *pi = val_number(3.14159265358979323846);
    env_set(it->global, "PI", pi);
    val_release(pi);
    Value *vt = val_bool(1);
    env_set(it->global, "true",  vt); val_release(vt);
    Value *vf = val_bool(0);
    env_set(it->global, "false", vf); val_release(vf);
    Value *vn = val_nil();
    env_set(it->global, "nil",   vn); val_release(vn);
}

/* ============================================================
   INTERPRETER API
   ============================================================ */
Interp *interp_new(void) {
    Interp *it   = (Interp *)calloc(1, sizeof(Interp));
    it->global   = env_new(NULL);
    it->global->is_global = 1;
    it->stack_top = -1;
    register_builtins(it);
    return it;
}

void interp_free(Interp *it) {
    if (!it) return;
    /* free events */
    EventHandler *h = it->events;
    while (h) { EventHandler *nx = h->next; free(h); h = nx; }
    /* free classes */
    for (int i = 0; i < it->nclasses; i++)
        class_free(it->classes[i]);
    /* free return val */
    if (it->ret_val) val_release(it->ret_val);
    env_free(it->global);
    free(it);
}

void interp_exec(Interp *it, Node *ast) {
    if (!ast || it->error) return;
    exec_block(it, it->global, ast);
}

Value *interp_eval(Interp *it, Env *env, Node *n) {
    return eval_node(it, env ? env : it->global, n);
}
