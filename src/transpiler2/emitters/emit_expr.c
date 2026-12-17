/*
** src/transpiler2/emitters/emit_expr.c
** Lua++ transpiler2 — Expression Emitter
** Copyright (c) 2025-2026 Noor AlHussain — MIT License
**
** Converts every Lua++ expression AST node into clean Lua code.
** Handles: literals, operators, calls, ??, ?., |>, f-strings,
**          new, super, table/array constructors, closures.
*/

#include "emit_expr.h"

/* Lua reserved words that cannot be used as dot-notation field names */
static int is_lua_reserved(const char *name) {
    static const char *reserved[] = {
        "and","break","do","else","elseif","end","false","for",
        "function","goto","if","in","local","nil","not","or",
        "repeat","return","then","true","until","while", NULL
    };
    for (int i = 0; reserved[i]; i++)
        if (strcmp(name, reserved[i]) == 0) return 1;
    return 0;
}

#include "emit_stmt.h"
#include "../core/emit.h"
#include "../core/scope.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* ============================================================
   MAIN DISPATCH
   ============================================================ */

void emit_expr(TranspilerCtx *ctx, ASTNode *node) {
    if (!node) { emit_raw(ctx->buf, "nil"); return; }

    /* record source map */
    if (node->line > 0)
        srcmap_record(ctx->srcmap,
                      emit_buf_line(ctx->buf),
                      node->line, node->col);

    switch (node->type) {

        /* --- Literals ------------------------------------ */
        case NODE_NUMBER:  emit_number(ctx, node);  break;
        case NODE_STRING:  emit_string(ctx, node);  break;
        case NODE_BOOL:    emit_bool(ctx, node);    break;
        case NODE_NIL:     emit_nil(ctx, node);     break;
        case NODE_VARARG:  emit_vararg(ctx, node);  break;

        /* --- Names --------------------------------------- */
        case NODE_NAME:    emit_name(ctx, node);    break;
        case NODE_SELF:    emit_self(ctx, node);    break;
        case NODE_SUPER:   emit_super(ctx, node);   break;

        /* --- Operators ----------------------------------- */
        case NODE_BINARY:          emit_binary(ctx, node);          break;
        case NODE_UNARY:           emit_unary(ctx, node);           break;
        case NODE_COMPOUND_ASSIGN: emit_compound_assign(ctx, node); break;

        /* --- Lua++ operators ----------------------------- */
        case NODE_NULL_COAL: emit_null_coal(ctx, node); break;
        case NODE_SAFE_NAV:  emit_safe_nav(ctx, node);  break;
        case NODE_PIPELINE:  emit_pipeline(ctx, node);  break;
        case NODE_FSTRING:   emit_fstring(ctx, node);   break;
        case NODE_TERNARY:   emit_ternary(ctx, node);   break;

        /* --- Access -------------------------------------- */
        case NODE_INDEX:  emit_index(ctx, node);       break;
        case NODE_FIELD:  emit_field_access(ctx, node); break;

        /* --- Calls --------------------------------------- */
        case NODE_CALL:        emit_call(ctx, node);        break;
        case NODE_METHOD_CALL: emit_method_call(ctx, node); break;
        case NODE_NEW:         emit_new(ctx, node);         break;
        case NODE_SUPER_CALL:  emit_super_call(ctx, node);  break;

        /* --- Constructors -------------------------------- */
        case NODE_TABLE:      emit_table_literal(ctx, node); break;
        case NODE_ARRAY_NEW:  emit_array_new(ctx, node);     break;
        case NODE_FUNC_DEF:
        case NODE_INLINE_FUNC: emit_func_expr(ctx, node);   break;

        /* --- Modules ------------------------------------- */
        case NODE_REQUIRE:     emit_require_expr(ctx, node); break;

        /* --- Async (interim stub) ------------------------- */
        case NODE_AWAIT:       emit_await_expr(ctx, node);   break;

        default:
            ctx_error(ctx, node, "unhandled expression kind '%s' -- not supported by the transpiler",
                      node_type_name(node->type));
            emit_raw(ctx->buf, "nil");
            break;
    }
}

/* ============================================================
   LITERALS
   ============================================================ */

void emit_number(TranspilerCtx *ctx, ASTNode *node) {
    /* emit integer without decimal point when possible */
    double v = node->nval;
    long   i = (long)v;
    if ((double)i == v) {
        emit_fmt(ctx->buf, "%ld", i);
    } else {
        /* %.14g gives full double precision without trailing zeros */
        emit_fmt(ctx->buf, "%.14g", v);
    }
}

void emit_string(TranspilerCtx *ctx, ASTNode *node) {
    emit_string_literal(ctx->buf, node->sval[0] ? node->sval : "");
}

/* `require("mod")` used as an EXPRESSION, e.g. `var ffi = require("ffi")`.
** (The statement forms `require("x")` / `import "x"` go through
** emit_import() in emit_func.c, which also declares the local.)
**
** This kind used to have no case in emit_expr()'s dispatcher, so
** it fell into the `default:` branch: a warning that is only printed
** with --verbose, plus a literal `nil`. `var ffi = require("ffi")`
** silently compiled to `local ffi = nil` and failed later with
** "attempt to index a nil value". */
void emit_require_expr(TranspilerCtx *ctx, ASTNode *node) {
    emit_raw(ctx->buf, "require(");
    emit_string_literal(ctx->buf, node->sval[0] ? node->sval : "");
    emit_raw(ctx->buf, ")");
}

/* `await expr` -- async/await are reserved, lexed keywords, but real
** async (a coroutine-based design driven by a Scheduler:tick() -- see
** ROADMAP_TO_V2.md's "On the horizon") hasn't been built yet. Until
** it is, this matches the tree-walk interpreter's own documented
** interim semantics (interpreter.c's `case NODE_AWAIT:
** return eval_node(it, env, n->left);`): no suspension, just evaluate
** and yield the inner expression synchronously.
**
** Before this fix, NODE_AWAIT had no case in emit_expr()'s
** dispatcher, so it fell into the `default:` branch: a warning only
** printed with --verbose, plus a literal `nil`. `var x = await f()`
** silently compiled to `local x = nil` on the JIT backend while the
** interpreter ran it correctly -- a backend divergence, not just a
** silent bug. */
void emit_await_expr(TranspilerCtx *ctx, ASTNode *node) {
    emit_expr(ctx, node->left);
}

void emit_bool(TranspilerCtx *ctx, ASTNode *node) {
    emit_raw(ctx->buf, node->ival ? "true" : "false");
}

void emit_nil(TranspilerCtx *ctx, ASTNode *node) {
    (void)node;
    emit_raw(ctx->buf, "nil");
}

void emit_vararg(TranspilerCtx *ctx, ASTNode *node) {
    (void)node;
    emit_raw(ctx->buf, "...");
}

/* ============================================================
   NAMES
   ============================================================ */

void emit_name(TranspilerCtx *ctx, ASTNode *node) {
    if (!node->sval[0]) { emit_raw(ctx->buf, "nil"); return; }
    /* mark symbol as used */
    sym_mark_used(ctx->symbols, node->sval);
    /* apply mangling for Lua keywords */
    emit_raw(ctx->buf, scope_mangle(node->sval));
}

void emit_self(TranspilerCtx *ctx, ASTNode *node) {
    (void)node;
    emit_raw(ctx->buf, "self");
}

void emit_super(TranspilerCtx *ctx, ASTNode *node) {
    (void)node;
    /* super → __super (the parent class table) */
    const char *cls = scope_current_class(ctx->scopes);
    if (cls) {
        /* find parent */
        ClassInfo *ci = sym_find_class(ctx->symbols, cls);
        if (ci && ci->parent[0]) {
            emit_raw(ctx->buf, ci->parent);
            return;
        }
    }
    emit_raw(ctx->buf, "__super");
}

/* ============================================================
   BINARY OPERATORS
   ============================================================ */

const char *binary_op_str(TranspilerCtx *ctx, ASTNode *node) {
    (void)ctx;
    /*
    ** Parser stores the operator string in node->op (char[8]).
    ** We map Lua++ operators to valid Lua equivalents.
    */
    const char *op = node->op[0] ? node->op : "+";

    if (strcmp(op, "!=")  == 0) return "~=";
    if (strcmp(op, "&&")  == 0) return "and";
    if (strcmp(op, "||")  == 0) return "or";
    if (strcmp(op, "!")   == 0) return "not";
    if (strcmp(op, "**")  == 0) return "^";     /* power */
    /* NOTE: "//" (floor division) is handled specially in emit_binary()
    ** below — LuaJIT targets Lua 5.1, which has no '//' operator at
    ** all (that syntax is Lua 5.3+). It must be emitted as
    ** math.floor(a / b), not passed through as text. */
    if (strcmp(op, "..")  == 0) return "..";    /* concat */
    if (strcmp(op, "AND") == 0) return "and";
    if (strcmp(op, "OR")  == 0) return "or";
    if (strcmp(op, "NOT") == 0) return "not";
    return op;  /* +, -, *, /, %, ==, <, >, <=, >= pass through */
}

/* Lua operator precedence, low to high — used to decide when a nested
** binary (or ternary) sub-expression needs its own parentheses to
** preserve grouping once we always parenthesize the outer node. A
** shape-based heuristic ("left is a NAME, right is a NUMBER -> skip
** parens") used to live here instead; it didn't account for nesting,
** so e.g. `holdTime >= (secs or 0.5)`'s inner `or` node matched that
** shape and lost its parens, silently regrouping as
** `(holdTime >= secs) or 0.5` since `or` binds looser than `>=`. */
static int lua_op_precedence(const char *op) {
    if (!op) return 0;
    if (strcmp(op, "or")  == 0) return 1;
    if (strcmp(op, "and") == 0) return 2;
    if (strcmp(op, "<")==0 || strcmp(op,">")==0 || strcmp(op,"<=")==0 ||
        strcmp(op, ">=")==0 || strcmp(op,"==")==0 || strcmp(op,"~=")==0) return 3;
    if (strcmp(op, "..")  == 0) return 4;
    if (strcmp(op, "<<")==0 || strcmp(op,">>")==0) return 5;
    if (strcmp(op, "|")   == 0) return 6;
    if (strcmp(op, "&")   == 0) return 7;
    if (strcmp(op, "+")==0 || strcmp(op,"-")==0) return 8;
    if (strcmp(op, "*")==0 || strcmp(op,"/")==0 || strcmp(op,"%")==0) return 9;
    if (strcmp(op, "^")   == 0) return 10;
    return 0;
}

static bool child_needs_parens(ASTNode *child, int parent_prec, bool is_right_side) {
    if (!child) return false;
    if (child->type == NODE_TERNARY) return true;
    if (child->type != NODE_BINARY)  return false;
    int child_prec = lua_op_precedence(child->op[0] ? child->op : "");
    if (child_prec == 0) return false;
    if (is_right_side) return child_prec <= parent_prec;
    return child_prec < parent_prec;
}

void emit_binary(TranspilerCtx *ctx, ASTNode *node) {
    /* Floor division has no Lua 5.1 / LuaJIT equivalent operator —
    ** emit it as a function call instead of falling through to the
    ** generic infix-operator path below. */
    if (node->op[0] && strcmp(node->op, "//") == 0) {
        emit_raw(ctx->buf, "math.floor(");
        emit_expr(ctx, node->left);
        emit_raw(ctx->buf, " / ");
        emit_expr(ctx, node->right);
        emit_raw(ctx->buf, ")");
        return;
    }

    const char *op   = binary_op_str(ctx, node);
    int         prec = lua_op_precedence(op);
    bool left_parens  = child_needs_parens(node->left,  prec, false);
    bool right_parens = child_needs_parens(node->right, prec, true);

    emit_char(ctx->buf, '(');
    if (left_parens)  emit_char(ctx->buf, '(');
    emit_expr(ctx, node->left);
    if (left_parens)  emit_char(ctx->buf, ')');
    emit_fmt(ctx->buf, " %s ", op);
    if (right_parens) emit_char(ctx->buf, '(');
    emit_expr(ctx, node->right);
    if (right_parens) emit_char(ctx->buf, ')');
    emit_char(ctx->buf, ')');
}

void emit_unary(TranspilerCtx *ctx, ASTNode *node) {
    /* Parser stores unary operator in node->op (not node->sval) */
    const char *op = node->op[0] ? node->op : (node->sval[0] ? node->sval : "-");
    if (strcmp(op, "!") == 0 || strcmp(op, "not") == 0 ||
        strcmp(op, "NOT") == 0) {
        emit_raw(ctx->buf, "not ");
    } else if (strcmp(op, "-") == 0) {
        emit_raw(ctx->buf, "-");
    } else if (strcmp(op, "#") == 0) {
        emit_raw(ctx->buf, "#");
    } else {
        emit_raw(ctx->buf, op);
        emit_char(ctx->buf, ' ');
    }
    emit_char(ctx->buf, '(');
    emit_expr(ctx, node->left);
    emit_char(ctx->buf, ')');
}

/* ============================================================
   COMPOUND ASSIGN  (+=, -=, *=, /=)
   Emitted as a statement: name = name op value
   ============================================================ */

void emit_compound_assign(TranspilerCtx *ctx, ASTNode *node) {
    /* Parser stores compound op in node->op (e.g. "+=", "-=", "*=", "/=", "%=") */
    const char *op = node->op[0] ? node->op : (node->sval[0] ? node->sval : "+=");
    char base_op = op[0]; /* '+', '-', '*', '/', '%' */

    emit_indent(ctx->buf);
    emit_expr(ctx, node->left);
    emit_fmt(ctx->buf, " = ");
    emit_expr(ctx, node->left);
    emit_fmt(ctx->buf, " %c ", base_op);
    emit_char(ctx->buf, '(');
    emit_expr(ctx, node->right);
    emit_char(ctx->buf, ')');
    emit_newline(ctx->buf);
}

/* ============================================================
   NULL COALESCING  ??

   a ?? b is `a` when a ~= nil and `b` otherwise; `b` is evaluated only
   when `a` is nil. `false` is a value, not an absence: `false ?? 1`
   is `false`. The Lua idiom `a ~= nil and a or b` cannot say that (it
   hands `b` back whenever `a` is false, B-047), so the outcome of the
   test is never fed to `or`. Three shapes, cheapest first:

     b cannot fail and has no effect (literal, name, `self`, `{}`):
         _luapp_coalesce(A, B)
     a is pure (names, fields, indexes, ?. : no call), b is anything:
         _luapp_coalesce(A, A == nil and (B))      -- B runs only if A is nil
     a is anything else (a call, a ?. chain), b is anything:
         (function() local t = A; if t ~= nil then return t
                     else return (B) end end)()    -- A runs once, B lazily

   Only the last shape makes a closure, and only when neither of the
   first two applies. _luapp_coalesce is defined once, at the top of
   the generated file, when the program uses `??` (emit_runtime_header
   in emit_module.c).
   ============================================================ */

/* Can `node` be evaluated before it is known to be needed, with no
** effect anyone could see and no way to fail? Then `a ?? node` may
** pass it to _luapp_coalesce() as a plain argument. Reading a name or
** `self` never raises in Lua; `{}` allocates a table nobody keeps when
** `a` wins. Anything with a call, an operator or a field access is out:
** it might run code, or index a nil. */
static bool expr_is_eager_safe(ASTNode *node) {
    if (!node) return true;
    switch (node->type) {
        case NODE_NUMBER:
        case NODE_STRING:
        case NODE_BOOL:
        case NODE_NIL:
        case NODE_NAME:
        case NODE_SELF:
            return true;
        case NODE_TABLE:
            return node->body == NULL;   /* `{}` and nothing else */
        default:
            return false;
    }
}

void emit_null_coal(TranspilerCtx *ctx, ASTNode *node) {
    ctx->needs_coalesce = true;

    if (expr_is_eager_safe(node->right)) {
        emit_raw(ctx->buf, "_luapp_coalesce(");
        emit_expr(ctx, node->left);
        emit_raw(ctx->buf, ", ");
        emit_expr(ctx, node->right);
        emit_char(ctx->buf, ')');
    } else if (expr_is_pure(node->left)) {
        /* `A == nil and (B)` is B when A is nil and `false` otherwise, and
        ** _luapp_coalesce() ignores its second argument unless A is nil:
        ** B is evaluated lazily, and a `false` in A still comes back as
        ** `false`. A is read twice, which is harmless: it is pure. */
        emit_raw(ctx->buf, "_luapp_coalesce(");
        emit_expr(ctx, node->left);
        emit_raw(ctx->buf, ", ");
        emit_expr(ctx, node->left);
        emit_raw(ctx->buf, " == nil and (");
        emit_expr(ctx, node->right);
        emit_raw(ctx->buf, "))");
    } else {
        /* General form: one evaluation of A, B only when A is nil. */
        char tmp[32];
        ctx_tmp_name(ctx, tmp, sizeof tmp);
        emit_fmt(ctx->buf, "(function() local %s = ", tmp);
        emit_expr(ctx, node->left);
        emit_fmt(ctx->buf, "; if %s ~= nil then return %s "
                            "else return (", tmp, tmp);
        emit_expr(ctx, node->right);
        emit_raw(ctx->buf, ") end end)()");
    }
}

/* ============================================================
   SAFE NAVIGATION  ?.

   a?.b is nil when a is nil and `a.b` otherwise, so a field that holds
   `false` comes back as `false` (the old `a ~= nil and a.b or nil`
   turned it into nil, B-047). The left side is evaluated once whatever
   it is, and there is no closure:

     a?.b        →  _luapp_nav(a).b
     a?.b?.c     →  _luapp_nav(_luapp_nav(a).b).c

   _luapp_nav(x) is `x`, or a table with no fields when x is nil, so the
   index that follows reads nil. The index itself stays in the line of
   the program: a `?.` on a value that cannot be indexed (a number, a
   `false`) fails there, with the program's own line number, not inside
   a helper. A name that is a reserved word in Lua (`o?.end`) is written
   as ["end"], the way emit_field_access writes it.

   `a?.b(args)` is not this node: the parser turns it into a dot-call
   (KNOWN_LIMITATIONS.md). _luapp_nav is defined once, at the top of the
   generated file, when the program uses `?.` (emit_runtime_header).
   ============================================================ */

void emit_safe_nav(TranspilerCtx *ctx, ASTNode *node) {
    ctx->needs_safenav = true;

    emit_raw(ctx->buf, "_luapp_nav(");
    emit_expr(ctx, node->left);
    emit_char(ctx->buf, ')');
    if (!node->sval[0]) {
        emit_raw(ctx->buf, "[nil]");   /* no name: the parser does not produce this */
    } else if (is_lua_reserved(node->sval)) {
        emit_raw(ctx->buf, "[\"");
        emit_raw(ctx->buf, node->sval);
        emit_raw(ctx->buf, "\"]");
    } else {
        emit_char(ctx->buf, '.');
        emit_raw(ctx->buf, node->sval);
    }
}

/* ============================================================
   PIPELINE  |>
   a |> f  →  f(a)
   a |> f |> g  →  g(f(a))   (left-associative)
   ============================================================ */

void emit_pipeline(TranspilerCtx *ctx, ASTNode *node) {
    ctx->needs_pipeline = true;
    /* node->left = input expr, node->right = function expr */
    emit_expr(ctx, node->right);
    emit_char(ctx->buf, '(');
    emit_expr(ctx, node->left);
    emit_char(ctx->buf, ')');
}

/* ============================================================
   F-STRING INTERPOLATION
   f"Hello {name}!" → string.format("Hello %s!", name)
   or   ("Hello " .. tostring(name) .. "!")
   ============================================================ */

void emit_fstring(TranspilerCtx *ctx, ASTNode *node) {
    /*
    ** Parser stores f-string segments in node->fsegs (FStringSegment linked list).
    ** Each segment has:
    **   seg->text  — literal text prefix
    **   seg->expr  — interpolated expression (NULL for trailing literal)
    **
    ** We emit:  "literal" .. tostring(expr) .. "literal2" .. tostring(expr2) ...
    */
    FStringSegment *seg = node->fsegs;

    if (!seg) {
        /* no segments: plain string stored in sval */
        emit_string_literal(ctx->buf, node->sval);
        return;
    }

    bool first = true;

    while (seg) {
        if (!seg->is_expr) {
            /* literal text segment */
            if (seg->text[0]) {
                if (!first) emit_raw(ctx->buf, " .. ");
                emit_string_literal(ctx->buf, seg->text);
                first = false;
            }
        } else {
            /* expression segment: seg->text holds raw source, seg->expr is parsed */
            if (seg->expr) {
                if (!first) emit_raw(ctx->buf, " .. ");
                emit_raw(ctx->buf, "tostring(");
                emit_expr(ctx, seg->expr);
                emit_raw(ctx->buf, ")");
                first = false;
            }
        }
        seg = seg->next;
    }

    if (first) emit_raw(ctx->buf, "\"\"");  /* empty f-string */
}

/* ============================================================
   TERNARY  cond ? a : b
   →  (cond and (a) or (b))
   ============================================================ */

/* Is `node`'s value provably never false/nil, regardless of what it
** evaluates to? Used by emit_ternary() below to decide whether the
** fast `cond and (a) or (b)` lowering is safe for a given true-branch
** `a` -- Lua's `or` silently substitutes `b` whenever `a` turns out
** falsy, which is wrong whenever `cond` was actually true. Deliberately
** conservative: anything not listed here falls back to the always-
** correct (if slower) if/then/else form rather than risk a false
** negative -- e.g. a NODE_NAME or NODE_CALL is NOT included, even
** though most variables and return values aren't false/nil in
** practice, because this function can't know that without real type
** inference, which this transpiler doesn't do. */
static bool expr_is_always_truthy(ASTNode *node) {
    if (!node) return false;
    switch (node->type) {
        case NODE_NUMBER:
        case NODE_STRING:
        case NODE_TABLE:
        case NODE_NEW:
            return true;
        case NODE_BOOL:
            return node->ival != 0;   /* literal `true`, not `false` */
        default:
            return false;
    }
}

void emit_ternary(TranspilerCtx *ctx, ASTNode *node) {
    /*
    ** Parser: cond → node->cond,  true_branch → node->left,  false_branch → node->right
    **
    ** Fast path -- the Lua idiom `(cond) and (a) or (b)` -- only when
    ** `a` is provably never false/nil (expr_is_always_truthy() above).
    ** Otherwise this idiom is wrong: `cond and (a)` itself becomes
    ** falsy whenever `a`'s runtime value is, so `or (b)` silently
    ** kicks in even though `cond` was true (`c ? false : 5` gave `5`,
    ** not `false`).
    **
    ** The safe path is a real `if`/`then`/`else`, wrapped as an
    ** immediately-invoked function so it still works as a plain
    ** expression anywhere a ternary can appear. This costs a closure
    ** call, but is the only *correct* option available without a
    ** statement-hoisting mechanism (emitting a temp local + a real
    ** `if` before whatever statement this ternary sits inside) --
    ** which this transpiler doesn't have; building one is a bigger
    ** change than this fix, and wasn't attempted here. Measured
    ** against the alternatives (always-safe vs. this hybrid vs.
    ** leaving the bug) in CHANGELOG.md (the ternary entry).
    ** Correct either way: exactly one branch ever runs (matches the
    ** tree-walk interpreter's own NODE_TERNARY case), never both.
    */
    if (expr_is_always_truthy(node->left)) {
        emit_raw(ctx->buf, "(");
        emit_expr(ctx, node->cond);
        emit_raw(ctx->buf, " and (");
        emit_expr(ctx, node->left);
        emit_raw(ctx->buf, ") or (");
        emit_expr(ctx, node->right);
        emit_raw(ctx->buf, "))");
    } else {
        emit_raw(ctx->buf, "(function() if (");
        emit_expr(ctx, node->cond);
        emit_raw(ctx->buf, ") then return (");
        emit_expr(ctx, node->left);
        emit_raw(ctx->buf, ") else return (");
        emit_expr(ctx, node->right);
        emit_raw(ctx->buf, ") end end)()");
    }
}

/* ============================================================
   ACCESS
   ============================================================ */

void emit_index(TranspilerCtx *ctx, ASTNode *node) {
    emit_expr(ctx, node->left);
    emit_char(ctx->buf, '[');
    emit_expr(ctx, node->right);
    emit_char(ctx->buf, ']');
}

void emit_field_access(TranspilerCtx *ctx, ASTNode *node) {
    emit_expr(ctx, node->left);
    if (is_lua_reserved(node->sval)) {
        emit_raw(ctx->buf, "[\"");
        emit_raw(ctx->buf, node->sval);
        emit_raw(ctx->buf, "\"]");
    } else {
        emit_char(ctx->buf, '.');
        emit_raw(ctx->buf, node->sval[0] ? node->sval : "nil");
    }
}

/* ============================================================
   ARGUMENT LIST
   ============================================================ */

void emit_arg_list(TranspilerCtx *ctx, ASTNode *args) {
    ASTNode *a = args;
    bool first  = true;
    while (a) {
        if (!first) emit_raw(ctx->buf, ", ");
        emit_expr(ctx, a);
        first = false;
        a = a->next;
    }
}

/* ============================================================
   FUNCTION CALLS
   ============================================================ */

void emit_call(TranspilerCtx *ctx, ASTNode *node) {
    /* node->left = callee, node->args = argument list */
    emit_expr(ctx, node->left);
    emit_char(ctx->buf, '(');
    emit_arg_list(ctx, node->args);
    emit_char(ctx->buf, ')');
}

void emit_method_call(TranspilerCtx *ctx, ASTNode *node) {
    /*
    ** node->left  = object
    ** node->sval  = method name
    ** node->args  = arguments
    ** node->ival  = 0 → colon call (obj:method())
    **              1 → dot call   (obj.method())
    */
    emit_expr(ctx, node->left);
    if (node->ival == 1) {
        /* dot-call: obj.method(args) — no implicit self */
        emit_char(ctx->buf, '.');
    } else {
        /* colon-call: obj:method(args) — implicit self */
        emit_char(ctx->buf, ':');
    }
    emit_raw(ctx->buf, node->sval[0] ? node->sval : "nil");
    emit_char(ctx->buf, '(');
    emit_arg_list(ctx, node->args);
    emit_char(ctx->buf, ')');
}

/* ============================================================
   NEW  (class instantiation)
   new Player("Rex", 100)
   → Player.new("Rex", 100)
   ============================================================ */

void emit_new(TranspilerCtx *ctx, ASTNode *node) {
    ctx->needs_instanceof = true;
    /* node->sval = class name, node->args = ctor args */
    const char *cls = node->sval[0] ? node->sval : "Object";
    emit_raw(ctx->buf, cls);
    emit_raw(ctx->buf, ".new(");
    emit_arg_list(ctx, node->args);
    emit_char(ctx->buf, ')');
}

/* ============================================================
   SUPER CALL
   super:method(args)  →  ParentClass.method(self, args)
   ============================================================ */

void emit_super_call(TranspilerCtx *ctx, ASTNode *node) {
    const char *cls    = scope_current_class(ctx->scopes);
    const char *parent = NULL;
    if (cls) {
        ClassInfo *ci = sym_find_class(ctx->symbols, cls);
        if (ci && ci->parent[0]) parent = ci->parent;
    }
    if (!parent) parent = "__super";

    emit_raw(ctx->buf, parent);
    emit_char(ctx->buf, '.');
    emit_raw(ctx->buf, node->sval[0] ? node->sval : "init");
    emit_raw(ctx->buf, "(self");
    if (node->args) {
        emit_raw(ctx->buf, ", ");
        emit_arg_list(ctx, node->args);
    }
    emit_char(ctx->buf, ')');
}

/* ============================================================
   TABLE LITERAL  { k=v, ... } or { v, ... }
   ============================================================ */

void emit_table_literal(TranspilerCtx *ctx, ASTNode *node) {
    ASTNode *fields = node->body;
    if (!fields) { emit_raw(ctx->buf, "{}"); return; }

    emit_raw(ctx->buf, "{");

    /* check if it's a multi-field table */
    bool multiline = false;
    ASTNode *f = fields;
    int count = 0;
    while (f) { count++; f = f->next; }
    multiline = (count > 2);

    if (multiline) {
        emit_newline(ctx->buf);
        emit_indent_push(ctx->buf);
    }

    f = fields;
    bool first = true;
    while (f) {
        if (!first) {
            emit_raw(ctx->buf, ",");
            if (multiline) emit_newline(ctx->buf);
            else emit_char(ctx->buf, ' ');
        }
        if (multiline) emit_indent(ctx->buf);

        if (f->type == NODE_TABLE_FIELD) {
            /* key = value pair */
            if (f->sval[0]) {
                /* string key — use ["key"] for Lua reserved words */
                if (is_lua_reserved(f->sval)) {
                    emit_raw(ctx->buf, "[\"");
                    emit_raw(ctx->buf, f->sval);
                    emit_raw(ctx->buf, "\"] = ");
                } else {
                    emit_raw(ctx->buf, f->sval);
                    emit_raw(ctx->buf, " = ");
                }
                emit_expr(ctx, f->left);
            } else if (f->left && f->left->type == NODE_INDEX) {
                /* [expr] = value */
                emit_char(ctx->buf, '[');
                emit_expr(ctx, f->left->left);
                emit_raw(ctx->buf, "] = ");
                emit_expr(ctx, f->left->right);
            } else {
                /* positional value */
                emit_expr(ctx, f->left);
            }
        } else {
            /* bare expression (positional) */
            emit_expr(ctx, f);
        }

        first = false;
        f = f->next;
    }

    if (multiline) {
        emit_newline(ctx->buf);
        emit_indent_pop(ctx->buf);
        emit_indent(ctx->buf);
    }
    emit_char(ctx->buf, '}');
}

/* ============================================================
   ARRAY NEW   Array(v1, v2, v3)
   →  {v1, v2, v3}  with __luapp_array metatable
   ============================================================ */

void emit_array_new(TranspilerCtx *ctx, ASTNode *node) {
    ctx->needs_array = true;
    emit_raw(ctx->buf, "_luapp_array({");
    emit_arg_list(ctx, node->args);
    emit_raw(ctx->buf, "})");
}

/* ============================================================
   ANONYMOUS FUNCTION / CLOSURE
   func(a, b) ... end  →  function(a, b) ... end
   ============================================================ */

/* forward-declared; implemented in emit_func.c */
extern void emit_func_body(TranspilerCtx *ctx, ASTNode *node,
                            bool is_method, bool is_static);

void emit_func_expr(TranspilerCtx *ctx, ASTNode *node) {
    emit_raw(ctx->buf, "function(");

    /* emit parameters */
    ASTNode *param = node->params;
    bool first = true;
    while (param) {
        if (!first) emit_raw(ctx->buf, ", ");
        emit_raw(ctx->buf, param->sval[0] ? param->sval : "_");
        first = false;
        param = param->next;
    }
    emit_raw(ctx->buf, ")");
    emit_newline(ctx->buf);
    emit_indent_push(ctx->buf);

    /* emit body */
    scope_push_func(ctx->scopes, NULL);
    ctx->func_depth++;

    ASTNode *stmt = node->body;
    extern void emit_stmt(TranspilerCtx *ctx, ASTNode *node);
    while (stmt) {
        emit_stmt(ctx, stmt);
        stmt = stmt->next;
    }

    ctx->func_depth--;
    scope_pop(ctx->scopes);

    emit_indent_pop(ctx->buf);
    emit_indent(ctx->buf);
    emit_raw(ctx->buf, "end");
}

/* ============================================================
   HELPER: is expr pure (safe to evaluate twice)?
   ============================================================ */

bool expr_is_pure(ASTNode *node) {
    if (!node) return true;
    switch (node->type) {
        case NODE_NUMBER:
        case NODE_STRING:
        case NODE_BOOL:
        case NODE_NIL:
        case NODE_NAME:
        case NODE_SELF:
            return true;
        case NODE_FIELD:
        case NODE_SAFE_NAV:          /* a?.b reads a field, as a.b does */
            return expr_is_pure(node->left);
        case NODE_INDEX:             /* the key too: `t[f()]` runs f    */
            return expr_is_pure(node->left) && expr_is_pure(node->right);
        default:
            return false;
    }
}
