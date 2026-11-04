/*
** src/transpiler2/emitters/emit_class.c
** Lua++ Professional Transpiler v2 — Class / OOP Emitter
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
*/

#include "emit_class.h"
#include "emit_expr.h"
#include "emit_stmt.h"
#include "../core/emit.h"
#include "../core/scope.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ============================================================
   FORWARD DECLARATIONS
   ============================================================ */

extern void emit_func_body(TranspilerCtx *ctx, ASTNode *node,
                            bool is_method, bool is_static);

/* ============================================================
   INTERNAL HELPERS
   ============================================================ */

/* Collect all NODE_FIELD nodes from class body */
static ASTNode *collect_fields(ASTNode *body) { /* used by emit_class_header */
    ASTNode *cur = body;
    while (cur) {
        if (cur->type == NODE_FIELD) return cur;
        cur = cur->next;
    }
    return NULL;
}

/* Count fields in class body */
static int count_fields(ASTNode *body) {
    int n = 0;
    ASTNode *cur = body;
    while (cur) {
        if (cur->type == NODE_FIELD) n++;
        cur = cur->next;
    }
    return n;
}

/* Find constructor (NODE_CONSTRUCTOR) in class body */
static ASTNode *find_constructor(ASTNode *body) {
    ASTNode *cur = body;
    while (cur) {
        /* Explicit constructor() syntax */
        if (cur->type == NODE_CONSTRUCTOR) return cur;
        /* func init() pattern (workaround for constructor arg-passing bug) */
        if (cur->type == NODE_FUNC_DEF &&
            strcmp(cur->sval, "init") == 0) return cur;
        cur = cur->next;
    }
    return NULL;
}

/* Check if class has a custom __tostring method */
static bool has_tostring(ASTNode *body) {
    ASTNode *cur = body;
    while (cur) {
        if ((cur->type == NODE_METHOD_DEF || cur->type == NODE_FUNC_DEF)
            && cur->sval[0] && strcmp(cur->sval, "__tostring") == 0)
            return true;
        cur = cur->next;
    }
    return false;
}

/* ============================================================
   EMIT CLASS HEADER
   Emits the table + metatable setup
   ============================================================ */

static void emit_class_header(TranspilerCtx *ctx,
                               const char *name,
                               const char *parent) {
    emit_blank(ctx->buf);

    /* Comment: class name */
    if (ctx->opts.emit_comments) {
        if (parent && parent[0])
            emit_comment(ctx->buf, "class %s extends %s", name, parent);
        else
            emit_comment(ctx->buf, "class %s", name);
    }

    /* local ClassName = {}  (or a bare global assignment in REPL mode —
    ** see the identical rationale on emit_var_decl() in emit_stmt.c;
    ** classes are always emitted at the top level, so no depth check
    ** is needed here the way emit_var_decl() needs one for `var`). */
    if (ctx->opts.repl_mode)
        emit_line(ctx->buf, "%s = {}", name);
    else
        emit_line(ctx->buf, "local %s = {}", name);

    /* ClassName.__index = ClassName */
    emit_line(ctx->buf, "%s.__index = %s", name, name);

    /* ClassName.__name = "ClassName" (useful for debugging) */
    emit_line(ctx->buf, "%s.__name = %s", name,
              lua_escape_string(name));

    /* Inheritance is now wired up in emit_class_def()'s final step,
    ** combined into the same setmetatable() call as the __call
    ** shorthand. setmetatable() REPLACES a table's whole metatable
    ** rather than merging into it, so setting __index here and then
    ** __call separately later would silently wipe out this __index
    ** link -- see emit_class_def() for the combined call. */

    emit_blank(ctx->buf);
}

/* Emit `self.field = default` for every NODE_VAR_DECL in a class body
** member list. Shared between a class's own field defaults and its
** ancestors' (see the ancestor-chain walk in emit_new_constructor()). */
static void emit_field_defaults(TranspilerCtx *ctx, ASTNode *flist) {
    ASTNode *cur = flist;
    while (cur) {
        if (cur->type == NODE_VAR_DECL && cur->sval[0]) {
            emit_indent(ctx->buf);
            emit_fmt(ctx->buf, "self.%s = ", cur->sval);
            if (cur->left)
                emit_expr(ctx, cur->left);
            else
                emit_raw(ctx->buf, "nil");
            emit_newline(ctx->buf);
        }
        cur = cur->next;
    }
}

/* ============================================================
   EMIT .new() CONSTRUCTOR
   ============================================================ */

static void emit_new_constructor(TranspilerCtx *ctx,
                                  const char   *class_name,
                                  const char   *parent,
                                  ASTNode      *fields,
                                  ASTNode      *ctor) {
    /*
    ** function ClassName.new(params...)
    **     local self = setmetatable({}, ClassName)
    **     -- default field values
    **     self.field = default
    **     -- constructor body (user code)
    **     ...
    **     return self
    ** end
    */

    /*
    ** Case 1: child class has no constructor + has parent
    **   → delegate to Parent.new(...) then re-stamp metatable
    */
    if (!ctor && parent && parent[0]) {
        emit_line(ctx->buf, "function %s.new(...)", class_name);
        emit_indent_push(ctx->buf);
        emit_line(ctx->buf, "local self = %s.new(...)", parent);
        emit_line(ctx->buf, "setmetatable(self, %s)", class_name);
        emit_line(ctx->buf, "return self");
        emit_indent_pop(ctx->buf);
        emit_line(ctx->buf, "end");
        emit_blank(ctx->buf);
        return;
    }

    /* Case 2: build parameter list from constructor node */
    char params[512] = "";
    if (ctor && ctor->params) {
        ASTNode *p = ctor->params;
        bool first = true;
        while (p) {
            if (!first) strncat(params, ", ", sizeof(params) - strlen(params) - 1);
            strncat(params, p->sval[0] ? p->sval : "_",
                    sizeof(params) - strlen(params) - 1);
            first = false;
            p = p->next;
        }
    }

    emit_indent(ctx->buf);
    if (params[0])
        emit_fmt(ctx->buf, "function %s.new(%s)", class_name, params);
    else
        emit_fmt(ctx->buf, "function %s.new()", class_name);
    emit_newline(ctx->buf);
    emit_indent_push(ctx->buf);

    /* local self = setmetatable({}, ClassName) */
    emit_line(ctx->buf,
              "local self = setmetatable({}, %s)", class_name);

    /* Default field values.
    **
    ** setmetatable() only wires up method dispatch via __index — it
    ** does NOT run any ancestor class's field-init code. Case 1 above
    ** covers the "no own constructor" case by delegating straight to
    ** Parent.new(...), which transitively runs the whole ancestor
    ** chain's field defaults. But when a class DOES define its own
    ** constructor (this path), that delegation never happens, so
    ** without this walk every ancestor's `var field = default`
    ** declarations would be silently skipped, leaving those fields
    ** nil on the instance.
    **
    ** Walk from the topmost ancestor down to (but not including) this
    ** class, applying each one's own field defaults in order, so a
    ** more-derived class's own field defaults (emitted right after
    ** this block) can still shadow/override an ancestor default. */
    if (parent && parent[0]) {
        const char *chain[64];
        int chain_len = 0;
        char cur_name[128];
        strncpy(cur_name, parent, sizeof(cur_name) - 1);
        cur_name[sizeof(cur_name) - 1] = '\0';
        while (cur_name[0] && chain_len < 64) {
            ClassInfo *ci = sym_find_class(ctx->symbols, cur_name);
            if (!ci) {
                /* Cross-module parent (Part 24 checkpoint 5): each
                ** module is transpiled in isolation (see checkpoint
                ** 2), so this module's symbol table only ever knows
                ** the classes it defines itself -- a dotted name like
                ** "mod.Class" can never resolve here, in this module
                ** or any other. Loud, not silent: without this
                ** warning, an ancestor's field defaults would just
                ** vanish from this constructor with no sign anything
                ** was skipped (plain method/static inheritance and
                ** the no-own-constructor delegation path in Case 1
                ** above are unaffected -- both just emit the parent
                ** name as a Lua expression and let it resolve at
                ** runtime). */
                if (strchr(cur_name, '.')) {
                    ctx_warn(ctx, ctor,
                        "class '%s' extends '%s' across a module boundary and defines its own constructor -- "
                        "field defaults from '%s' (or its own ancestors) won't be applied automatically; "
                        "set them explicitly in this constructor if needed",
                        class_name, parent, cur_name);
                }
                break;
            }
            chain[chain_len++] = ci->name;
            if (!ci->parent[0]) break;
            strncpy(cur_name, ci->parent, sizeof(cur_name) - 1);
            cur_name[sizeof(cur_name) - 1] = '\0';
        }
        for (int i = chain_len - 1; i >= 0; i--) {
            ClassInfo *ci = sym_find_class(ctx->symbols, chain[i]);
            if (ci && ci->fields) {
                emit_field_defaults(ctx, (ASTNode *)ci->fields);
            }
        }
    }

    /* class fields: parser emits them as NODE_VAR_DECL inside class body */
    emit_field_defaults(ctx, fields);

    /* Constructor body */
    if (ctor && ctor->body) {
        scope_push_method(ctx->scopes, class_name, "new",
                          false, true);
        ctx->in_constructor = true;
        ctx->current_class  = class_name;

        /* Declare params as locals in scope */
        if (ctor->params) {
            ASTNode *p = ctor->params;
            while (p) {
                scope_declare(ctx->scopes,
                              p->sval[0] ? p->sval : "_",
                              VAR_PARAM);
                p = p->next;
            }
        }

        ASTNode *stmt = ctor->body;
        while (stmt) {
            emit_stmt(ctx, stmt);
            stmt = stmt->next;
        }

        ctx->in_constructor = false;
        scope_pop(ctx->scopes);
    }

    /* return self */
    emit_line(ctx->buf, "return self");

    emit_indent_pop(ctx->buf);
    emit_line(ctx->buf, "end");
    emit_blank(ctx->buf);
}

/* ============================================================
   EMIT INSTANCE METHOD
   func greet()  →  function ClassName:greet()
   ============================================================ */

static void emit_method(TranspilerCtx *ctx,
                         const char   *class_name,
                         ASTNode      *node) {
    const char *mname = node->sval[0] ? node->sval : "_method";

    /* Build parameter string */
    char params[512] = "";
    if (node->params) {
        ASTNode *p = node->params;
        bool first  = true;
        while (p) {
            if (!first) strncat(params, ", ",
                                sizeof(params) - strlen(params) - 1);
            strncat(params, p->sval[0] ? p->sval : "_",
                    sizeof(params) - strlen(params) - 1);
            first = false;
            p = p->next;
        }
    }

    /* Emit: function ClassName:methodName(params) */
    emit_indent(ctx->buf);
    if (params[0])
        emit_fmt(ctx->buf, "function %s:%s(%s)", class_name, mname, params);
    else
        emit_fmt(ctx->buf, "function %s:%s()", class_name, mname);
    emit_newline(ctx->buf);
    emit_indent_push(ctx->buf);

    /* Emit body */
    scope_push_method(ctx->scopes, class_name, mname, false, false);
    ctx->in_method     = true;
    ctx->current_class = class_name;
    ctx->current_func  = mname;

    /* Declare params */
    if (node->params) {
        ASTNode *p = node->params;
        while (p) {
            scope_declare(ctx->scopes,
                          p->sval[0] ? p->sval : "_",
                          VAR_PARAM);
            p = p->next;
        }
    }

    ASTNode *stmt = node->body;
    while (stmt) {
        emit_stmt(ctx, stmt);
        stmt = stmt->next;
    }

    ctx->in_method    = false;
    ctx->current_func = NULL;
    scope_pop(ctx->scopes);

    emit_indent_pop(ctx->buf);
    emit_line(ctx->buf, "end");
    emit_blank(ctx->buf);
}

/* ============================================================
   EMIT STATIC METHOD
   static func create()  →  function ClassName.create()
   ============================================================ */

static void emit_static(TranspilerCtx *ctx,
                          const char   *class_name,
                          ASTNode      *node) {
    const char *mname = node->sval[0] ? node->sval : "_static";

    char params[512] = "";
    if (node->params) {
        ASTNode *p = node->params;
        bool first  = true;
        while (p) {
            if (!first) strncat(params, ", ",
                                sizeof(params) - strlen(params) - 1);
            strncat(params, p->sval[0] ? p->sval : "_",
                    sizeof(params) - strlen(params) - 1);
            first = false;
            p = p->next;
        }
    }

    emit_indent(ctx->buf);
    if (params[0])
        emit_fmt(ctx->buf, "function %s.%s(%s)", class_name, mname, params);
    else
        emit_fmt(ctx->buf, "function %s.%s()", class_name, mname);
    emit_newline(ctx->buf);
    emit_indent_push(ctx->buf);

    scope_push_method(ctx->scopes, class_name, mname, true, false);
    ctx->in_static     = true;
    ctx->current_class = class_name;
    ctx->current_func  = mname;

    if (node->params) {
        ASTNode *p = node->params;
        while (p) {
            scope_declare(ctx->scopes,
                          p->sval[0] ? p->sval : "_",
                          VAR_PARAM);
            p = p->next;
        }
    }

    ASTNode *stmt = node->body;
    while (stmt) {
        emit_stmt(ctx, stmt);
        stmt = stmt->next;
    }

    ctx->in_static    = false;
    ctx->current_func = NULL;
    scope_pop(ctx->scopes);

    emit_indent_pop(ctx->buf);
    emit_line(ctx->buf, "end");
    emit_blank(ctx->buf);
}

/* ============================================================
   EMIT DEFAULT __tostring
   ============================================================ */

static void emit_default_tostring(TranspilerCtx *ctx,
                                   const char   *class_name) {
    emit_indent(ctx->buf);
    emit_fmt(ctx->buf,
             "function %s:__tostring()", class_name);
    emit_newline(ctx->buf);
    emit_indent_push(ctx->buf);
    emit_line(ctx->buf, "return \"%s(\" .. "
                        "tostring(self) .. \")\"", class_name);
    emit_indent_pop(ctx->buf);
    emit_line(ctx->buf, "end");
    emit_blank(ctx->buf);
}

/* ============================================================
   EMIT instanceof / __type helper
   ============================================================ */

static void emit_instanceof_meta(TranspilerCtx *ctx,
                                  const char   *class_name) {
    /* Store class name in __name for instanceof checks */
    emit_line(ctx->buf,
              "%s.__type = \"%s\"", class_name, class_name);
}

/* ============================================================
   MAIN: emit_class_def
   ============================================================ */

void emit_class_def(TranspilerCtx *ctx, ASTNode *node) {
    if (!node || !node->sval[0]) return;

    const char *class_name = node->sval;
    const char *parent     = (node->sval2[0] ? node->sval2 : NULL);   /* NULL or parent class name */

    /* Register in symbol table */
    sym_register_class(ctx->symbols, class_name,
                       parent ? parent : "");

    /* ---- 1. Header (table + metatable) ---- */
    emit_class_header(ctx, class_name, parent);

    /* ---- 2. Collect class members ----
    **  node->body is a NODE_BLOCK wrapper; members are in node->body->body */
    ASTNode *body_blk = node->body;
    ASTNode *members  = body_blk ? body_blk->body : NULL;
    ASTNode *ctor     = find_constructor(members);

    /* Attach this class's member list to the symbol table so that a
    ** *subclass's* constructor can later walk up the inheritance chain
    ** and apply this class's `var field = default` field
    ** initializations, even when the subclass defines its own
    ** constructor (see emit_new_constructor()). */
    sym_set_class_fields(ctx->symbols, class_name, (void *)members);

    /* ---- 3. .new() constructor ---- */
    scope_push_class(ctx->scopes, class_name);
    ctx->class_depth++;
    ctx->current_class = class_name;

    emit_new_constructor(ctx, class_name, parent, members, ctor);

    /* ---- 4. Methods and static methods ---- */
    ASTNode *cur = members;
    while (cur) {
        switch (cur->type) {

            case NODE_METHOD_DEF:
            case NODE_FUNC_DEF:
                /* Skip NODE_CONSTRUCTOR — handled inside .new() already */
                if (cur->type == NODE_CONSTRUCTOR) break;
                /* emit func init() as a real method so self:init() works */
                emit_method(ctx, class_name, cur);
                break;

            case NODE_CONSTRUCTOR:
                /* already emitted inside .new() */
                break;

            case NODE_STATIC_DEF:
                if (cur->left && cur->type != NODE_FUNC_DEF) {
                    /* static var NAME = value → ClassName.NAME = value */
                    emit_indent(ctx->buf);
                    emit_fmt(ctx->buf, "%s.%s = ", class_name,
                             cur->sval[0] ? cur->sval : "_field");
                    emit_expr(ctx, cur->left);
                    emit_newline(ctx->buf);
                } else {
                    emit_static(ctx, class_name, cur);
                }
                break;

            case NODE_FIELD:
            case NODE_VAR_DECL:
                /* fields handled in .new() — skip here */
                break;

            default:
                /* Any other node inside class body */
                emit_stmt(ctx, cur);
                break;
        }
        cur = cur->next;
    }

    /* ---- 5. Default __tostring if not user-defined ---- */
    if (!has_tostring(members)) {
        emit_default_tostring(ctx, class_name);
    }

    /* ---- 6. instanceof helper ---- */
    emit_instanceof_meta(ctx, class_name);

    ctx->class_depth--;
    ctx->current_class = NULL;
    scope_pop(ctx->scopes);

    /* ---- 7. Make class callable: ClassName(...) == ClassName.new(...) ----
    **  Ensures ClassName() works as alias for ClassName.new(). Combined
    **  with __index here (rather than as two separate setmetatable()
    **  calls) because setmetatable() REPLACES a table's whole metatable
    **  instead of merging into it -- doing __index in emit_class_header()
    **  and __call here separately would silently wipe out inheritance. */
    if (parent && parent[0]) {
        emit_line(ctx->buf,
            "setmetatable(%s, {__index = %s, __call = function(_, ...) return %s.new(...) end})",
            class_name, parent, class_name);
    } else {
        emit_line(ctx->buf,
            "setmetatable(%s, {__call = function(_, ...) return %s.new(...) end})",
            class_name, class_name);
    }

    emit_blank(ctx->buf);
}

/* ============================================================
   EMIT ENUM DEFINITION
   ============================================================
** Enum Direction
**   NORTH
**   SOUTH
** end
** ------------------------------------------------------------->
** Direction = {}
** Direction.NORTH = 1
** Direction.SOUTH = 2
** Direction._names = {}
** Direction._names[1] = "NORTH"
** Direction._names[2] = "SOUTH"
** function Direction.nameOf(value) return Direction._names[value] end
**
** Members auto-increment starting at 1 (NEVER 0 -- an integer table
** key of 0 crashes this project's runtime, see the constraints list
** in HANDOFF_PROMPT.md) and continue from the last value + 1,
** whether that value came from auto-increment or an explicit
** `NAME = expr`. Auto-increment tracking only follows an explicit
** value when that value is a plain numeric literal (NODE_NUMBER) --
** an explicit value given as a more complex expression (e.g.
** `NAME = SOME_CONST * 2`) still emits correctly, but subsequent
** unspecified members resume counting from the last STATICALLY-KNOWN
** value rather than the actual runtime result of that expression
** (the same limitation real enum implementations like C's have, for
** the same reason: only a constant expression is analyzable at
** compile time).
*/
static double enum_member_static_value(ASTNode *member, double fallback) {
    if (member->left && member->left->type == NODE_NUMBER) {
        return member->left->nval;
    }
    return fallback;
}

static void emit_enum_number(TranspilerCtx *ctx, double value) {
    double rounded = floor(value);
    if (value == rounded) {
        emit_fmt(ctx->buf, "%.0f", value);
    } else {
        emit_fmt(ctx->buf, "%g", value);
    }
}

void emit_enum_def(TranspilerCtx *ctx, ASTNode *node) {
    if (!node || !node->sval[0]) return;

    const char *enum_name = node->sval;
    ASTNode *body_blk = node->body;
    ASTNode *members  = body_blk ? body_blk->body : NULL;

    emit_line(ctx->buf, "%s = {}", enum_name);

    double next_value = 1.0;
    ASTNode *cur = members;
    while (cur) {
        if (cur->type == NODE_VAR_DECL && cur->sval[0]) {
            double this_value = next_value;
            if (cur->left) {
                emit_indent(ctx->buf);
                emit_fmt(ctx->buf, "%s.%s = ", enum_name, cur->sval);
                emit_expr(ctx, cur->left);
                emit_newline(ctx->buf);
                this_value = enum_member_static_value(cur, this_value);
            } else {
                emit_indent(ctx->buf);
                emit_fmt(ctx->buf, "%s.%s = ", enum_name, cur->sval);
                emit_enum_number(ctx, this_value);
                emit_newline(ctx->buf);
            }
            next_value = this_value + 1.0;
        }
        cur = cur->next;
    }

    emit_line(ctx->buf, "%s._names = {}", enum_name);
    next_value = 1.0;
    cur = members;
    while (cur) {
        if (cur->type == NODE_VAR_DECL && cur->sval[0]) {
            double this_value = enum_member_static_value(cur, next_value);
            emit_indent(ctx->buf);
            emit_fmt(ctx->buf, "%s._names[", enum_name);
            emit_enum_number(ctx, this_value);
            emit_fmt(ctx->buf, "] = \"%s\"", cur->sval);
            emit_newline(ctx->buf);
            next_value = this_value + 1.0;
        }
        cur = cur->next;
    }

    emit_line(ctx->buf, "function %s.nameOf(value)", enum_name);
    emit_indent_push(ctx->buf);
    emit_line(ctx->buf, "return %s._names[value]", enum_name);
    emit_indent_pop(ctx->buf);
    emit_line(ctx->buf, "end");

    emit_blank(ctx->buf);
}

