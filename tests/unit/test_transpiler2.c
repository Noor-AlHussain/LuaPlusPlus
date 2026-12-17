/*
** test_transpiler2.c — codegen regression tests for src/transpiler2/.
**
** Every test here compiles real Lua++ source through the actual
** production pipeline (parser_parse -> transpiler2_run) and inspects
** the generated Lua text. This is deliberately black-box: it doesn't
** care how transpiler2 is internally structured, only that the Lua it
** emits is correct. That makes these tests resilient to internal
** refactors while still catching the class of bug that has hurt this
** project the most — an emitter reading the wrong AST field and
** silently producing wrong-but-valid Lua (e.g. the ternary-condition
** swap, or `NOT x` emitting `-(x)` instead of `not (x)`).
*/
#include "test_framework.h"
#include "parser/parser.h"
#include "transpiler2/transpiler2.h"

/* Compile Lua++ source to a Lua code string via the real pipeline.
** Fails the calling test (via tf_fail) and returns NULL on any parse
** or transpile error, rather than asserting directly — this function
** returns a value, so it can't use the void-returning ASSERT_* macros. */
static char *compile_to_lua(const char *src) {
    Parser *p   = parser_new(src);
    Node   *ast = parser_parse(p);
    if (parser_has_error(p)) {
        tf_fail(__FILE__, __LINE__, "compile_to_lua: parse error: %s",
                parser_get_error(p));
        return NULL;
    }

    TranspileOpts opts = transpile_opts_default();
    opts.source_name    = "<test>";
    char *lua = transpiler2_run((ASTNode *)ast, opts);
    if (!lua) {
        tf_fail(__FILE__, __LINE__, "compile_to_lua: transpile returned NULL");
        return NULL;
    }
    return lua; /* caller-owned; tests free() or leak (short-lived process) */
}

TEST(codegen_multiplication_emits_star_not_plus) {
    /* Regression: binary_op_str() once ignored node->op and defaulted
    ** every binary operator to '+'. */
    char *lua = compile_to_lua("var a = 2 * 3");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "2 * 3");
    free(lua);
}

TEST(codegen_not_emits_lua_not_not_minus) {
    /* Regression: emit_unary() read node->sval (always empty for unary
    ** nodes) instead of node->op, so it fell through to the '-' branch
    ** and `NOT x` was emitted as `-(x)` — arithmetic negation of a
    ** boolean, which crashes LuaJIT at runtime. */
    char *lua = compile_to_lua("var a = not true");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "not ");
    free(lua);
}

TEST(codegen_ternary_condition_is_not_swapped) {
    /* Regression: emit_ternary() read node->left as the condition
    ** (parser actually stores it in node->cond), which silently
    ** inverted every ternary expression's result. */
    char *lua = compile_to_lua("var r = 5 > 3 ? \"yes\" : \"no\"");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "5 > 3");
    ASSERT_STR_CONTAINS(lua, "and");
    ASSERT_STR_CONTAINS(lua, "or");
    free(lua);
}

/* Part 24 checkpoint 6 (finding 4 from Part 23's open findings) */

TEST(codegen_ternary_falsy_true_branch_uses_the_safe_form) {
    /* `cond and (a) or (b)` silently gives `b` whenever `a`'s runtime
    ** value is false/nil, even when `cond` is true -- `c ? false : 5`
    ** gave `5`, not `false`. The tree-walk interpreter never had this
    ** bug (it checks cond's truthiness directly, not (cond and a)'s).
    ** A literal `false` true-branch can never be mistaken for safe, so
    ** it must use the real if/then/else form instead. */
    char *lua = compile_to_lua("var r = c ? false : 5");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "if (c) then return (false) else return (5)");
    ASSERT_TRUE(strstr(lua, "and (false) or") == NULL);
    free(lua);
}

TEST(codegen_ternary_with_safe_literal_true_branch_keeps_the_fast_form) {
    /* Performance regression guard for the fix above: a true-branch
    ** that's provably never false/nil (a number literal here) must
    ** keep using the fast `and`/`or` idiom, not pay for a closure call
    ** it doesn't need. Checks for this ternary's own unsafe-path text
    ** specifically, not "no function() anywhere" -- the stdlib prelude
    ** compile_to_lua() includes has its own unrelated IIFE (an event
    ** helper), so a blanket check would false-positive on that. */
    char *lua = compile_to_lua("var r = c ? 10 : 20");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "and (10) or (20)");
    ASSERT_TRUE(strstr(lua, "then return (10)") == NULL);
    free(lua);
}

TEST(codegen_function_params_are_emitted) {
    /* Regression: emit_func_def() read node->args (always NULL for a
    ** function definition; that field is for call-site arguments) and
    ** silently emitted `function name()` for any number of params. */
    char *lua = compile_to_lua("func add(a, b)\n  return a + b\nend");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "function add(a, b)");
    free(lua);
}

TEST(codegen_lambda_params_are_emitted) {
    char *lua = compile_to_lua("var f = func(x, y) return x + y end");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "function(x, y)");
    free(lua);
}

TEST(codegen_class_emits_new_constructor) {
    char *lua = compile_to_lua(
        "Class Vec2\n"
        "  var x = 0\n"
        "  func init(px) self.x = px end\n"
        "end");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "Vec2.new");
    free(lua);
}

TEST(codegen_class_is_callable_without_new_keyword) {
    /* `Vec2()` must work as shorthand for `Vec2.new()` — many stdlib
    ** files predate the `new` keyword convention. */
    char *lua = compile_to_lua("Class Vec2\nend");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "__call");
    free(lua);
}

TEST(codegen_inheritance_without_own_constructor_delegates_to_parent) {
    char *lua = compile_to_lua(
        "Class Animal\n"
        "  func init(n) self.name = n end\n"
        "end\n"
        "Class Dog extends Animal\n"
        "end");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "Animal.new");
    free(lua);
}

TEST(codegen_for_num_loop_counts_correctly) {
    /* Regression: emit_for_num() read node->left/right (always NULL)
    ** instead of node->init/node->cond, emitting `for i = nil, nil`. */
    char *lua = compile_to_lua("FOR i = 1, 10 DO\n  PRINT i\nEND");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "for ");
    ASSERT_STR_CONTAINS(lua, "1");
    ASSERT_STR_CONTAINS(lua, "10");
    free(lua);
}

TEST(codegen_while_loop_uses_real_condition) {
    /* Regression: emit_while_stmt() read node->left (NULL) instead of
    ** node->cond, emitting `while nil do` — an infinite-loop-or-noop
    ** depending on Lua's nil truthiness rules. */
    char *lua = compile_to_lua("var i = 1\nWHILE i <= 3 DO\n  i = i + 1\nEND");
    ASSERT_NOT_NULL(lua);
    ASSERT_TRUE(strstr(lua, "while nil") == NULL);
    free(lua);
}

TEST(codegen_compound_assign_uses_correct_operator) {
    /* Regression: emit_compound_assign() read node->sval (empty for
    ** this node kind) instead of node->op, so `a -= b` was emitted as
    ** `a = a + (b)` regardless of the actual operator. */
    char *lua = compile_to_lua("var a = 10\na -= 3");
    ASSERT_NOT_NULL(lua);
    ASSERT_TRUE(strstr(lua, "a + (3)") == NULL);
    free(lua);
}

TEST(codegen_reserved_word_field_uses_bracket_notation) {
    /* `repeat` is a Lua keyword; `t.repeat` is not valid Lua syntax. */
    char *lua = compile_to_lua("var t = {repeat = true}\nPRINT t.repeat");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "[\"repeat\"]");
    free(lua);
}

TEST(codegen_fstring_interpolates_in_order) {
    char *lua = compile_to_lua("var name = \"world\"\nPRINT f\"hello {name}!\"");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "tostring(");
    free(lua);
}

TEST(codegen_static_var_becomes_class_field_assignment) {
    char *lua = compile_to_lua("Class C\n  static var X = 5\nend");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "C.X");
    free(lua);
}

TEST(codegen_floor_division_uses_math_floor) {
    /* Regression: LuaJIT targets Lua 5.1, which has no '//' operator
    ** at all (that syntax is Lua 5.3+) — binary_op_str() once passed
    ** "//" straight through as literal Lua text, producing a syntax
    ** error at load time. It must compile to math.floor(a / b). */
    char *lua = compile_to_lua("var r = 10 // 3");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "math.floor(");
    ASSERT_TRUE(strstr(lua, "10 // 3") == NULL);
    free(lua);
}

TEST(codegen_continue_emits_matching_label) {
    /* Regression: emit_continue_stmt() referenced a `static int
    ** continue_id` that was read but never incremented, and no loop
    ** emitter ever wrote the matching `::__continue_N::` label —
    ** every `continue` compiled to a `goto` targeting a label that
    ** did not exist anywhere in the output, which LuaJIT rejected at
    ** load time. */
    char *lua = compile_to_lua(
        "FOR i = 1, 5 DO\n  IF i == 3 THEN continue END\nEND");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "goto __continue_0");
    ASSERT_STR_CONTAINS(lua, "::__continue_0::");
    free(lua);
}

TEST(codegen_repeat_until_condition_is_not_nil) {
    /* Regression: emit_repeat_stmt() read node->left for the
    ** until-condition (parser actually stores it in node->cond,
    ** mirroring IF/WHILE), so every `REPEAT ... UNTIL cond` compiled
    ** to `until nil` regardless of what cond was — an infinite loop
    ** in Lua, since nil is always falsy. */
    char *lua = compile_to_lua("var i = 0\nREPEAT\n  i = i + 1\nUNTIL i >= 5");
    ASSERT_NOT_NULL(lua);
    ASSERT_TRUE(strstr(lua, "until nil") == NULL);
    ASSERT_STR_CONTAINS(lua, "until (i >= 5)");
    free(lua);
}

TEST(codegen_match_emits_elseif_chain_for_multiple_cases) {
    /* Regression: emit_match_stmt() read node->left/node->body for
    ** the subject/case-list (parser stores them in node->cond /
    ** node->cases) and cas->left for each case pattern (parser
    ** stores it in cas->cond) — every MATCH silently compiled to a
    ** single `local __tN = nil` with no if/elseif chain at all. */
    char *lua = compile_to_lua(
        "MATCH x\n  CASE 1 PRINT \"one\"\n  CASE 2 PRINT \"two\"\nEND");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "if ");
    ASSERT_STR_CONTAINS(lua, "== 1");
    ASSERT_STR_CONTAINS(lua, "elseif ");
    ASSERT_STR_CONTAINS(lua, "== 2");
    free(lua);
}

TEST(codegen_match_case_body_stops_before_default) {
    /* Regression: a CASE body was parsed with the generic p_block(),
    ** whose terminator set deliberately excludes TK_DEFAULT (so
    ** 'default' stays usable as an identifier elsewhere) — so a CASE
    ** body would silently swallow a following DEFAULT case's
    ** statements as part of its own body, and the DEFAULT branch
    ** never became separately reachable. */
    char *lua = compile_to_lua(
        "MATCH x\n"
        "  CASE 1 PRINT \"one\"\n"
        "  DEFAULT PRINT \"other\"\n"
        "END");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "else");
    /* The default branch's print must NOT appear inside the case-1
    ** branch — i.e. "one" must come before "else" in the output. */
    char *one_pos  = strstr(lua, "\"one\"");
    char *else_pos = strstr(lua, "else");
    ASSERT_NOT_NULL(one_pos);
    ASSERT_NOT_NULL(else_pos);
    ASSERT_TRUE(one_pos < else_pos);
    free(lua);
}

/* Compile with a caller-supplied TranspileOpts rather than the
** default, for tests that need repl_mode=true. Mirrors
** compile_to_lua() above but does not hardcode transpile_opts_default(). */
static char *compile_to_lua_with_opts(const char *src, TranspileOpts opts) {
    Parser *p   = parser_new(src);
    Node   *ast = parser_parse(p);
    if (parser_has_error(p)) {
        tf_fail(__FILE__, __LINE__, "compile_to_lua_with_opts: parse error: %s",
                parser_get_error(p));
        return NULL;
    }
    char *lua = transpiler2_run((ASTNode *)ast, opts);
    if (!lua) {
        tf_fail(__FILE__, __LINE__, "compile_to_lua_with_opts: transpile returned NULL");
    }
    return lua;
}

TEST(codegen_repl_mode_top_level_var_becomes_global) {
    /* Regression: the REPL compiles each input as an independent
    ** chunk against a persistent lua_State. A top-level `var`
    ** compiling to a Lua `local` (the non-REPL default) vanishes the
    ** moment that chunk finishes running, so a variable defined on
    ** one REPL line was always "nil" by the next line — a REPL that
    ** can't remember what you just typed. In repl_mode, top-level
    ** `var` must compile to a bare global assignment instead. */
    TranspileOpts opts = transpile_opts_default();
    opts.repl_mode = true;
    char *lua = compile_to_lua_with_opts("var x = 10", opts);
    ASSERT_NOT_NULL(lua);
    ASSERT_TRUE(strstr(lua, "local x") == NULL);
    ASSERT_STR_CONTAINS(lua, "x = 10");
    free(lua);
}

TEST(codegen_repl_mode_nested_var_stays_local) {
    /* The repl_mode global-promotion must NOT reach inside a function
    ** body — a local declared inside a function the user just typed
    ** at the REPL must keep genuine Lua local semantics (otherwise
    ** closures over it would silently break, promoting it to a
    ** shared global instead of a per-call local). */
    TranspileOpts opts = transpile_opts_default();
    opts.repl_mode = true;
    char *lua = compile_to_lua_with_opts(
        "func f()\n  var y = 5\n  return y\nend", opts);
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "local y");
    free(lua);
}

TEST(codegen_repl_mode_off_top_level_var_stays_local) {
    /* And the reverse: with repl_mode left at its default (false, as
    ** used by file execution, --dump, --bench, and every other entry
    ** point), a top-level `var` must keep behaving exactly as before
    ** — this is the regression guard that repl_mode is truly opt-in
    ** and doesn't change behavior for the 28/37 stdlib baseline or
    ** any other non-REPL script. */
    char *lua = compile_to_lua("var x = 10");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "local x");
    free(lua);
}

TEST(codegen_repl_mode_top_level_class_becomes_global) {
    /* Same rationale as codegen_repl_mode_top_level_var_becomes_global,
    ** applied to Class declarations — a class defined on one REPL
    ** line must be usable (instantiable) on a later one. */
    TranspileOpts opts = transpile_opts_default();
    opts.repl_mode = true;
    char *lua = compile_to_lua_with_opts("Class Foo\nend", opts);
    ASSERT_NOT_NULL(lua);
    ASSERT_TRUE(strstr(lua, "local Foo") == NULL);
    ASSERT_STR_CONTAINS(lua, "Foo = {}");
    free(lua);
}

TEST(codegen_subclass_inherits_method_when_callable_shorthand_present) {
    /* Regression: setmetatable() REPLACES a table's whole metatable
    ** rather than merging into it. __index (inheritance) and __call
    ** (the ClassName() shorthand) used to be set via two SEPARATE
    ** setmetatable() calls, so the second one silently wiped out the
    ** first -- every subclass lost inherited methods as soon as the
    ** (always-present) callable shorthand was added. Both must now
    ** come from a single combined setmetatable() call. */
    char *lua = compile_to_lua(
        "Class Animal\n"
        "  func speak() return \"...\" end\n"
        "end\n"
        "Class Dog extends Animal\n"
        "  constructor(name) self.name = name end\n"
        "end");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "__index = Animal");
    ASSERT_STR_CONTAINS(lua, "__call = function");
    /* Must be ONE combined setmetatable(), not two separate calls */
    ASSERT_TRUE(strstr(lua, "__index = Animal, __call") != NULL ||
                strstr(lua, "__index=Animal, __call") != NULL);
    free(lua);
}

TEST(codegen_for_in_uses_pairs_not_ipairs) {
    /* Regression: FOR..IN emitted ipairs(), which only visits integer
    ** keys -- a string-keyed hash table (e.g. self.pools["a"] = x)
    ** silently iterated zero times. */
    char *lua = compile_to_lua(
        "Class Registry\n"
        "  var items=nil\n"
        "  constructor() self.items = {} end\n"
        "  func countKeys()\n"
        "    var n = 0\n"
        "    FOR k,v IN self.items DO n = n + 1 END\n"
        "    return n\n"
        "  end\n"
        "end");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "pairs(self.items)");
    ASSERT_TRUE(strstr(lua, "ipairs(self.items)") == NULL);
    free(lua);
}

TEST(codegen_nested_or_inside_comparison_keeps_parens) {
    /* Regression: the old shape-based needs_parens heuristic dropped
    ** parens around a nested 'or' inside a comparison, so
    ** `holdTime >= (secs or 0.5)` emitted as `holdTime >= secs or 0.5`
    ** -- which regroups as `(holdTime >= secs) or 0.5` since 'or'
    ** binds looser than '>=', silently returning a value instead of a
    ** boolean. */
    char *lua = compile_to_lua("var r = holdTime >= (secs or 0.5)");
    ASSERT_NOT_NULL(lua);
    ASSERT_TRUE(strstr(lua, ">= secs or 0.5") == NULL);
    free(lua);
}

TEST(codegen_raw_goto_and_label_are_emitted) {
    /* Regression: NODE_GOTO / NODE_LABEL had no case in emit_stmt()'s
    ** switch and silently fell through to the default no-op branch --
    ** both the jump and the label vanished from generated output. */
    char *lua = compile_to_lua(
        "FOR i = 1, 3 DO\n"
        "  if i == 2 then goto skip end\n"
        "  PRINT i\n"
        "  ::skip::\n"
        "END");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "goto skip");
    ASSERT_STR_CONTAINS(lua, "::skip::");
    free(lua);
}

TEST(codegen_child_constructor_inherits_parent_field_defaults) {
    /* Regression: when a subclass defines its OWN constructor, none
    ** of the parent class's `var field = default` initializations
    ** were applied -- setmetatable() only wires up __index for method
    ** dispatch, it doesn't run any ancestor's field-init code, and
    ** the child's own constructor bypasses the Case-1 delegation to
    ** Parent.new(...) that would otherwise cover this. */
    char *lua = compile_to_lua(
        "Class Widget\n"
        "  var enabled=true\n"
        "  constructor(n) self.name = n end\n"
        "end\n"
        "Class Button extends Widget\n"
        "  var text=\"\"\n"
        "  constructor(t) self.text = t end\n"
        "end");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "function Button.new");
    ASSERT_STR_CONTAINS(lua, "self.enabled = true");
    free(lua);
}

TEST(codegen_enum_auto_increments_and_resumes_after_explicit_value) {
    /* Auto-increment starts at 1 (never 0 -- an integer table key of
    ** 0 crashes this project's runtime) and resumes from an explicit
    ** value + 1 for subsequent unspecified members. */
    char *lua = compile_to_lua(
        "Enum HttpStatus\n"
        "  OK\n"
        "  CREATED\n"
        "  NOT_FOUND = 404\n"
        "  SERVER_ERROR\n"
        "end");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "HttpStatus.OK = 1");
    ASSERT_STR_CONTAINS(lua, "HttpStatus.CREATED = 2");
    ASSERT_STR_CONTAINS(lua, "HttpStatus.NOT_FOUND = 404");
    ASSERT_STR_CONTAINS(lua, "HttpStatus.SERVER_ERROR = 405");
    ASSERT_STR_CONTAINS(lua, "function HttpStatus.nameOf(value)");
    free(lua);
}

/* ====================================================================
** Part 22 regression guards (added Part 23): emit_var_decl() fallback
** and the module system's codegen half (module_mode export table,
** __MAIN__ guard, import local-name derivation).
** ==================================================================== */

/* Like compile_to_lua(), but as an imported module: TranspileOpts
** .module_mode makes emit_module() append a `return {...}` export
** table -- exactly what depwalk.c does for every dependency. */
static char *compile_module_to_lua(const char *src) {
    Parser *p   = parser_new(src);
    Node   *ast = parser_parse(p);
    if (parser_has_error(p)) {
        tf_fail(__FILE__, __LINE__, "compile_module_to_lua: parse error: %s",
                parser_get_error(p));
        return NULL;
    }
    TranspileOpts opts = transpile_opts_default();
    opts.source_name   = "<test-module>";
    opts.module_mode   = true;
    char *lua = transpiler2_run((ASTNode *)ast, opts);
    if (!lua) {
        tf_fail(__FILE__, __LINE__, "compile_module_to_lua: transpile returned NULL");
        return NULL;
    }
    return lua;
}

TEST(codegen_var_decl_with_empty_name_falls_back_to_underscore) {
    /* Part 22 (-Waddress): emit_var_decl() tested `node->sval ? ... :
    ** "_"`, but sval is a char[512] ARRAY, so that condition is always
    ** true and the "_" branch was dead code -- an empty name emitted
    ** `local  = nil`. The parser can no longer produce an empty-named
    ** declaration (see the EOF tests in test_parser.c), so this
    ** hand-builds the AST to reach the fallback directly. */
    Node *blk = node_new(NODE_BLOCK, 1, 1);
    blk->body = node_new(NODE_VAR_DECL, 1, 1);   /* sval left empty */
    TranspileOpts opts = transpile_opts_default();
    opts.source_name   = "<test>";
    char *lua = transpiler2_run((ASTNode *)blk, opts);
    ASSERT_NOT_NULL(lua);
    /* Match the whole line: "local _" alone would also match the
    ** prelude's `local __MAIN__`. */
    ASSERT_STR_CONTAINS(lua, "\nlocal _\n");
    free(lua);
}

TEST(codegen_every_compiled_file_declares_the_main_guard) {
    /* Part 22: `local __MAIN__ = (select('#', ...) == 0)` is true only
    ** when a file is run directly (this CLI calls the entry chunk with
    ** zero args; require() always passes the module name). Every
    ** compiled file carries it, so `if __MAIN__ then ... end` works
    ** anywhere. */
    char *lua = compile_to_lua("var a = 1");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "local __MAIN__ = (select('#', ...) == 0)");
    free(lua);
}

TEST(codegen_module_mode_returns_an_export_table) {
    /* Part 22: emit_module() collects every top-level func/var/const.
    ** A first attempt walked `root` instead of `root->body` (root is
    ** the single NODE_BLOCK wrapper) and silently exported nothing. */
    char *lua = compile_module_to_lua(
        "const X = 41\nfunc bump(n)\n    return n + 1\nend\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "return {");
    ASSERT_STR_CONTAINS(lua, "[\"X\"] = X");
    ASSERT_STR_CONTAINS(lua, "[\"bump\"] = bump");
    free(lua);
}

TEST(codegen_non_module_mode_has_no_export_table) {
    /* The export table is module-mode only: the entry file must not
    ** `return` a table (it would be discarded, but it is also wasted
    ** work and would change what the entry chunk's exit looks like). */
    char *lua = compile_to_lua("const X = 41\nfunc bump(n)\n    return n + 1\nend\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_TRUE(strstr(lua, "[\"bump\"] = bump") == NULL);
    free(lua);
}

TEST(codegen_module_mode_exports_classes_and_enums) {
    char *lua = compile_module_to_lua(
        "Class Point\n    func init(x, y)\n        self.x = x\n"
        "        self.y = y\n    end\nend\n"
        "Enum Color\n    RED\n    GREEN\nEnd\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "[\"Point\"] = Point");
    ASSERT_STR_CONTAINS(lua, "[\"Color\"] = Color");
    free(lua);
}

TEST(codegen_module_mode_export_of_var_uses_the_mangled_local) {
    /* Part 22: var/const are declared under scope_mangle(name), but
    ** func/class/enum are declared under the RAW name. The export table
    ** must reference whichever each is actually declared under --
    ** the wrong one silently references an undeclared Lua local (or,
    ** for a reserved word like `function`, is a Lua syntax error).
    ** The key stays the source-level name. */
    char *lua = compile_module_to_lua("const function = 3\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "local _kw_function = 3");
    ASSERT_STR_CONTAINS(lua, "[\"function\"] = _kw_function");
    free(lua);
}

TEST(codegen_require_as_an_expression_is_emitted_not_dropped_to_nil) {
    /* Found in Part 23 while writing the first module-system tests:
    ** NODE_REQUIRE had no case in emit_expr()'s dispatcher, so
    ** `var ffi = require("ffi")` hit the `default:` branch -- a warning
    ** only printed under --verbose, plus a literal `nil` -- and
    ** compiled to `local ffi = nil`. */
    char *lua = compile_to_lua("var ffi = require(\"ffi\")\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "local ffi = require(\"ffi\")");
    ASSERT_TRUE(strstr(lua, "local ffi = nil") == NULL);
    free(lua);
}

TEST(codegen_import_of_a_plain_name_binds_that_name) {
    char *lua = compile_to_lua("import \"helper\"\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "local helper = require(\"helper\")");
    free(lua);
}

TEST(codegen_import_of_a_slash_path_binds_the_last_component) {
    /* Documented Known pitfall until Part 23: emit_import() derived the
    ** last path component, then an unconditional
    ** `if (node->sval[0]) localname = node->sval;` (commented "explicit
    ** alias" -- but the parser has no alias syntax, sval IS the module
    ** string) overwrote it, giving `local sub/mod = require(...)`,
    ** which is not Lua. */
    char *lua = compile_to_lua("import \"sub/mod\"\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "local mod = require(\"sub/mod\")");
    ASSERT_TRUE(strstr(lua, "local sub/mod") == NULL);
    free(lua);
}

TEST(codegen_import_of_a_dotted_name_binds_the_last_component) {
    char *lua = compile_to_lua("import \"sub.mod\"\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "local mod = require(\"sub.mod\")");
    free(lua);
}

TEST(codegen_import_sanitizes_a_non_identifier_local_name) {
    char *lua = compile_to_lua("import \"my-lib\"\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "local my_lib = require(\"my-lib\")");
    free(lua);
}

/* ====================================================================
** Part 24: module isolation. Full design rationale, the options
** considered, and their measurements are in CHANGELOG.md; these pin
** the generated-code SHAPE (see tests/integration/run_modules.sh,
** section 11, for the matching end-to-end runtime behavior).
** ==================================================================== */

TEST(codegen_module_isolation_setfenv_runs_for_every_module) {
    char *lua = compile_module_to_lua("func helper()\n    return 1\nend\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "setfenv(1, setmetatable(");
    free(lua);
}

TEST(codegen_module_isolation_hoists_top_level_func_names_when_safe) {
    char *lua = compile_module_to_lua(
        "func helper()\n    return 1\nend\n"
        "func runA()\n    return helper()\nend\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "\nlocal helper, runA\n");
    free(lua);
}

TEST(codegen_module_isolation_does_not_hoist_classes) {
    /* Class is already `local` (emit_class_def); hoisting it too would
    ** make the later `local Point = {}` a second, shadowing local.
    ** collect_hoist_names() only gathers NODE_FUNC_DEF / NODE_ENUM. */
    char *lua = compile_module_to_lua(
        "Class Point\n    func init(x, y)\n        self.x = x\n"
        "        self.y = y\n    end\nend\n"
        "func helper()\n    return 1\nend\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "local Point = {}");
    ASSERT_STR_CONTAINS(lua, "\nlocal helper\n");
    ASSERT_TRUE(strstr(lua, "local Point, helper") == NULL);
    free(lua);
}

TEST(codegen_module_isolation_does_not_hoist_over_the_safety_margin) {
    /* 200 top-level funcs is over the 150-name margin (LuaJIT's real
    ** cliff is 171 — see CHANGELOG.md for the measurement), so this
    ** module must fall back to setfenv alone: no hoisted-locals line,
    ** but still isolated (setfenv is still present either way). */
    enum { N = 200 };
    size_t cap = (size_t)N * 32 + 64;
    char *src = malloc(cap);
    size_t off = 0;
    for (int i = 0; i < N; i++)
        off += (size_t)snprintf(src + off, cap - off,
                                 "func f%d()\n    return %d\nend\n", i, i);
    char *lua = compile_module_to_lua(src);
    free(src);
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "setfenv(1, setmetatable(");
    ASSERT_TRUE(strstr(lua, "local f0, f1") == NULL);
    free(lua);
}

/* ============================================================
   PART 24 CHECKPOINT 3: LOUD DEFAULTS
   ============================================================
   Background (ROADMAP_TO_V2.md, "Follow-up found in Part 23"):
   main_luajit.c only ever printed transpiler warnings under
   --verbose, so emit_expr()'s and emit_stmt()'s `default:` branches
   were effectively silent. The one real instance still hitting this
   at the time (require() as an expression) was fixed in Part 23;
   `await x` was the other -- unimplemented, and explicitly called out
   as needing the language author's sign-off before turning it into a
   hard error, since doing so naively would have turned a working (if
   silently-wrong) construct into "won't build". */

TEST(codegen_await_expr_is_unwrapped_not_dropped_to_nil) {
    /* Before this fix, NODE_AWAIT had no case in emit_expr()'s
    ** dispatcher, so `var x = await f()` hit the `default:` branch --
    ** a warning only printed with --verbose, plus a literal `nil` --
    ** and silently compiled to `local x = nil`, diverging from the
    ** tree-walk interpreter, which already evaluates and returns the
    ** inner expression (interpreter.c: `case NODE_AWAIT: return
    ** eval_node(it, env, n->left);`). This matches that stub. */
    char *lua = compile_to_lua("var x = await slowValue()\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "local x = slowValue()");
    ASSERT_TRUE(strstr(lua, "local x = nil") == NULL);
    free(lua);
}

TEST(codegen_await_as_bare_statement_is_unwrapped_not_dropped) {
    /* A bare `await f()` (no assignment) reaches emit_stmt()'s
    ** dispatcher, not emit_expr()'s -- NODE_AWAIT needed adding to
    ** the "standalone expression used as a statement" case group
    ** there too (alongside NODE_CALL etc.), or it silently vanished
    ** from the output completely (emit_stmt's default emits nothing
    ** at all, an even quieter loss than emit_expr's literal nil). */
    char *lua = compile_to_lua("await slowValue()\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "slowValue()");
    free(lua);
}

TEST(codegen_unhandled_expr_kind_is_a_hard_error_not_a_silent_nil) {
    /* Defends the *mechanism*, not any one construct: every real
    ** NodeType now has a case in emit_expr()'s dispatcher, so the
    ** only way to reach its default is a NodeType that doesn't
    ** correspond to any real syntax -- hand-built here as a value
    ** past the end of the enum. If a future parser change ever adds a
    ** NodeType without a matching emitter case, this must fail
    ** compilation loudly, not silently emit `nil`. */
    Node *bogus = node_new((NodeType)NODE_COUNT, 1, 1);
    Node *decl  = node_new(NODE_VAR_DECL, 1, 1);
    strncpy(decl->sval, "x", sizeof(decl->sval) - 1);
    decl->left = bogus;
    Node *root  = node_new(NODE_BLOCK, 1, 1);
    root->body  = decl;

    TranspileOpts opts = transpile_opts_default();
    opts.source_name = "<test>";
    TranspileResult r = transpiler2_compile((ASTNode *)root, opts);

    ASSERT_TRUE(error_list_has_errors(r.errors));
    ASSERT_EQ_INT(r.errors->warning_count, 0);
    ASSERT_NOT_NULL(r.errors->head);
    ASSERT_STR_CONTAINS(r.errors->head->msg, "unhandled expression kind");

    transpile_result_destroy(r);
    node_free(root);
}

TEST(codegen_unhandled_stmt_kind_warns_but_does_not_fail_compilation) {
    /* emit_stmt()'s default is reached by any real, valid expression
    ** kind used as a bare statement that isn't a call/new (NODE_CALL
    ** and friends, and now NODE_AWAIT) -- e.g. golden test
    ** 41_postfix_print_same_line's `("x")` line, a parenthesized
    ** string literal on its own line. Lua has no valid statement form
    ** for a bare discarded value, so dropping it is the only correct
    ** compilation strategy: unlike emit_expr()'s default (hardened to
    ** a hard error above), this one must stay a WARNING, or that
    ** pre-existing, intentional no-op becomes a build failure.
    ** Verified against the same out-of-range NodeType as above, since
    ** every real expression-typed NodeType would just as validly
    ** reach this same default and must keep compiling. */
    Node *bogus = node_new((NodeType)NODE_COUNT, 1, 1);
    Node *root  = node_new(NODE_BLOCK, 1, 1);
    root->body  = bogus;

    TranspileOpts opts = transpile_opts_default();
    opts.source_name = "<test>";
    TranspileResult r = transpiler2_compile((ASTNode *)root, opts);

    ASSERT_FALSE(error_list_has_errors(r.errors));
    ASSERT_TRUE(r.errors->warning_count > 0);
    ASSERT_NOT_NULL(r.errors->head);
    ASSERT_STR_CONTAINS(r.errors->head->msg, "unhandled statement kind");
    ASSERT_NOT_NULL(r.code);

    transpile_result_destroy(r);
    node_free(root);
}

/* ============================================================
   PART 24 CHECKPOINT 5: CROSS-MODULE CLASS INHERITANCE
   ============================================================ */

TEST(codegen_cross_module_extends_with_own_constructor_warns) {
    /* A class extending a dotted (cross-module) parent AND defining
    ** its own constructor can't have that parent's field defaults
    ** auto-applied -- this module's symbol table was never going to
    ** know a class from a different module's own separate compilation
    ** pass (see run_modules.sh's case 8 for the no-own-constructor
    ** case, which needs none of this and just works). Any
    ** single-file compile naturally exercises the gap: no class named
    ** "mod.Base" is ever registered in a plain single-file program's
    ** symbol table, cross-module or not. */
    Parser *p = parser_new(
        "Class Dog extends mod.Base\n"
        "    func init(name)\n"
        "        self.name = name\n"
        "    end\n"
        "end\n");
    Node *ast = parser_parse(p);
    ASSERT_FALSE(parser_has_error(p));

    TranspileOpts opts = transpile_opts_default();
    opts.source_name = "<test>";
    TranspileResult r = transpiler2_compile((ASTNode *)ast, opts);

    ASSERT_FALSE(error_list_has_errors(r.errors));   /* still compiles */
    ASSERT_TRUE(r.errors->warning_count > 0);
    ASSERT_NOT_NULL(r.errors->head);
    ASSERT_STR_CONTAINS(r.errors->head->msg, "across a module boundary");
    ASSERT_STR_CONTAINS(r.errors->head->msg, "mod.Base");

    transpile_result_destroy(r);
    node_free(ast);
}

/* ============================================================
   B-047: `false` IS A VALUE, NOT AN ABSENCE (?? and ?.)

   `a ?? b` and `a?.f` were lowered to `a ~= nil and a or b` and
   `a ~= nil and a.f or nil`, which turn a `false` into `b` and into
   nil. They call two helpers now, defined once at the top of the
   generated file; these tests pin that shape from the text (the
   golden cases 45-49 pin the behaviour by running it).
   ============================================================ */

#include <string.h>

/* The generated file from `local __MAIN__` on: the prelude's own helper
** code is excluded, so a search for a pattern sees only the program. */
static const char *user_part(const char *lua) {
    const char *m = strstr(lua, "local __MAIN__");
    return m ? m : lua;
}

static int count_of(const char *hay, const char *needle) {
    int n = 0;
    for (const char *p = hay; (p = strstr(p, needle)) != NULL; p += strlen(needle)) n++;
    return n;
}

TEST(codegen_safe_nav_calls_the_helper_and_never_feeds_the_test_to_or) {
    char *lua = compile_to_lua("var o = nil\nvar a = o?.f\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "local _luapp_nav;");
    ASSERT_STR_CONTAINS(user_part(lua), "_luapp_nav(o).f");
    ASSERT_TRUE(strstr(user_part(lua), "~= nil and") == NULL);
    free(lua);
}

TEST(codegen_safe_nav_chain_is_nested_calls_with_no_closure) {
    char *lua = compile_to_lua("var a = nil\nvar d = a?.b?.c?.d\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(user_part(lua),
        "_luapp_nav(_luapp_nav(_luapp_nav(a).b).c).d");
    ASSERT_TRUE(strstr(user_part(lua), "function()") == NULL);   /* the chain made a closure per step */
    free(lua);
}

TEST(codegen_safe_nav_field_named_like_a_lua_keyword_is_a_string_key) {
    /* `r?.end` used to be emitted as `r.end`: the generated Lua did not load. */
    char *lua = compile_to_lua("var r = nil\nvar a = r?.end\nvar b = r?.goto\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(user_part(lua), "_luapp_nav(r)[\"end\"]");
    ASSERT_STR_CONTAINS(user_part(lua), "_luapp_nav(r)[\"goto\"]");
    ASSERT_TRUE(strstr(user_part(lua), "r.end") == NULL);
    free(lua);
}

TEST(codegen_null_coalesce_with_a_simple_default_calls_the_helper) {
    char *lua = compile_to_lua("var a = nil\nvar b = a ?? \"d\"\nvar c = a ?? {}\nvar d = a ?? b\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(lua, "local function _luapp_coalesce(");
    ASSERT_STR_CONTAINS(user_part(lua), "_luapp_coalesce(a, \"d\")");
    ASSERT_STR_CONTAINS(user_part(lua), "_luapp_coalesce(a, {})");
    ASSERT_STR_CONTAINS(user_part(lua), "_luapp_coalesce(a, b)");
    ASSERT_TRUE(strstr(user_part(lua), "~= nil and") == NULL);
    free(lua);
}

TEST(codegen_null_coalesce_lazy_default_over_a_pure_left_makes_no_closure) {
    /* The right side must not run when the left side has a value, so it
    ** cannot be a plain argument: it is guarded by the left side being nil. */
    char *lua = compile_to_lua("var t = {}\nvar b = t.x ?? compute()\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(user_part(lua), "_luapp_coalesce(t.x, t.x == nil and (compute()))");
    ASSERT_TRUE(strstr(user_part(lua), "function()") == NULL);
    free(lua);
}

TEST(codegen_null_coalesce_over_a_safe_nav_with_a_lazy_default_makes_no_closure) {
    /* a ?. chain over names reads fields, like a.b does: it can be read twice. */
    char *lua = compile_to_lua("var o = nil\nvar cfg = {}\nvar a = o?.p ?? cfg.default\nvar b = o?.p?.q ?? compute()\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_STR_CONTAINS(user_part(lua),
        "_luapp_coalesce(_luapp_nav(o).p, _luapp_nav(o).p == nil and (cfg.default))");
    ASSERT_TRUE(strstr(user_part(lua), "function()") == NULL);
    free(lua);
}

TEST(codegen_null_coalesce_over_a_call_evaluates_the_call_once) {
    char *lua = compile_to_lua("var a = get() ?? other()\nvar b = get() ?? 0\n");
    ASSERT_NOT_NULL(lua);
    /* a call is not pure: it may not be read twice. */
    ASSERT_EQ_INT(count_of(user_part(lua), "get()"), 2);          /* once per ?? */
    ASSERT_STR_CONTAINS(user_part(lua), "_luapp_coalesce(get(), 0)");
    free(lua);
}

TEST(codegen_index_with_a_call_in_the_key_is_not_pure_for_null_coalesce) {
    /* `t[key()] ?? x` ran key() twice, whatever the right side was. */
    char *lua = compile_to_lua("var t = {}\nvar a = t[key()] ?? 0\nvar b = t[key()] ?? other()\n");
    ASSERT_NOT_NULL(lua);
    ASSERT_EQ_INT(count_of(user_part(lua), "key()"), 2);          /* once per ?? */
    free(lua);
}

TEST(codegen_helpers_are_defined_only_when_the_program_uses_them) {
    char *none = compile_to_lua("var a = 1\nPRINT a\n");
    ASSERT_NOT_NULL(none);
    ASSERT_TRUE(strstr(none, "_luapp_coalesce") == NULL);
    ASSERT_TRUE(strstr(none, "_luapp_nav") == NULL);
    free(none);

    char *coal = compile_to_lua("var a = nil\nPRINT a ?? 1\n");
    ASSERT_NOT_NULL(coal);
    ASSERT_STR_CONTAINS(coal, "local function _luapp_coalesce(");
    ASSERT_TRUE(strstr(coal, "_luapp_nav") == NULL);
    free(coal);

    char *nav = compile_to_lua("var a = nil\nPRINT a?.b\n");
    ASSERT_NOT_NULL(nav);
    ASSERT_STR_CONTAINS(nav, "local _luapp_nav;");
    ASSERT_TRUE(strstr(nav, "_luapp_coalesce") == NULL);
    free(nav);
}

TEST(codegen_helpers_are_defined_before_the_program_and_before_any_use) {
    char *lua = compile_to_lua("var a = nil\nPRINT a ?? 1\nPRINT a?.b\n");
    ASSERT_NOT_NULL(lua);
    const char *def_c = strstr(lua, "local function _luapp_coalesce(");
    const char *def_s = strstr(lua, "local _luapp_nav;");
    const char *main  = strstr(lua, "local __MAIN__");
    ASSERT_NOT_NULL(def_c);
    ASSERT_NOT_NULL(def_s);
    ASSERT_NOT_NULL(main);
    ASSERT_TRUE(def_c < main);
    ASSERT_TRUE(def_s < main);
    free(lua);
}

/* The helpers are defined only if the scan of the program saw an operator,
** and the scan runs before anything is emitted. An operator in a place the
** scan does not visit would leave a call to a function the file never
** defines. One operator per program, in each place an expression can sit. */
TEST(codegen_helper_is_defined_for_an_operator_in_every_position) {
    static const struct { const char *where, *src, *helper; } cases[] = {
        { "IF condition",       "var a = nil\nIF a ?? true THEN PRINT 1 END\n",                      "_luapp_coalesce" },
        { "ELSE branch",        "var a = nil\nIF a THEN PRINT 1 ELSE PRINT a ?? 2 END\n",            "_luapp_coalesce" },
        { "WHILE condition",    "var a = nil\nWHILE a ?? false DO PRINT 1 END\n",                    "_luapp_coalesce" },
        { "UNTIL condition",    "var a = nil\nREPEAT PRINT 1 UNTIL a ?? true\n",                     "_luapp_coalesce" },
        { "FOR bound",          "var a = nil\nFOR i = 1, a ?? 3 DO PRINT i END\n",                   "_luapp_coalesce" },
        { "FOR IN source",      "var a = nil\nFOR i, v IN a ?? Array(1) DO PRINT i END\n",           "_luapp_coalesce" },
        { "ternary condition",  "var a = nil\nvar r = a?.x ? 1 : 2\n",                               "_luapp_nav"  },
        { "ternary branch",     "var a = nil\nvar r = true ? (a ?? 1) : 2\n",                        "_luapp_coalesce" },
        { "f-string",           "var a = nil\nPRINT f\"v={a ?? 1}\"\n",                              "_luapp_coalesce" },
        { "MATCH subject",      "var a = nil\nMATCH a ?? 1\n    CASE 1 PRINT 1\n    DEFAULT PRINT 2\nEND\n", "_luapp_coalesce" },
        { "MATCH case body",    "var a = nil\nMATCH 1\n    CASE 1 PRINT a ?? 1\n    DEFAULT PRINT 2\nEND\n",  "_luapp_coalesce" },
        { "table value",        "var a = nil\nvar t = { k = a ?? 1 }\n",                             "_luapp_coalesce" },
        { "class method",       "Class Box\n    var v = nil\n    func get() return self.v ?? 1 end\nend\n", "_luapp_coalesce" },
        { "static method",      "Class Box\n    static var v = nil\n    static func get() return Box.v ?? 1 end\nend\n", "_luapp_coalesce" },
        { "function value",     "var a = nil\nvar f = func() return a ?? 1 end\n",                   "_luapp_coalesce" },
        { "call argument",      "var a = nil\nPRINT(a ?? 1)\n",                                      "_luapp_coalesce" },
        { "method argument",    "Class B\n    func f(x) return x end\nend\nvar a = nil\nvar b = B()\nPRINT b:f(a ?? 1)\n", "_luapp_coalesce" },
        { "index key",          "var t = {}\nvar a = nil\nPRINT t[a ?? 1]\n",                       "_luapp_coalesce" },
        { "compound assign",    "var t = { n = 1 }\nt.n += t.n ?? 1\n",                              "_luapp_coalesce" },
        { "event handler",      "var a = nil\nON \"ping\" DO\n    PRINT a ?? 1\nEND\n",             "_luapp_coalesce" },
        { "safe-nav chain",     "var a = nil\nvar b = a?.b?.c\n",                                    "_luapp_nav"  },
        { "safe-nav in f-string","var a = nil\nPRINT f\"{a?.b}\"\n",                                "_luapp_nav"  },
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        char *lua = compile_to_lua(cases[i].src);
        if (!lua) { tf_fail(__FILE__, __LINE__, "did not compile: %s", cases[i].where); return; }
        char def[64];
        if (strcmp(cases[i].helper, "_luapp_nav") == 0) snprintf(def, sizeof def, "local _luapp_nav;");
        else snprintf(def, sizeof def, "local function %s(", cases[i].helper);
        if (!strstr(lua, def))
            tf_fail(__FILE__, __LINE__, "no definition of %s for an operator in: %s", cases[i].helper, cases[i].where);
        if (!strstr(user_part(lua), cases[i].helper))
            tf_fail(__FILE__, __LINE__, "the program does not call %s in: %s", cases[i].helper, cases[i].where);
        free(lua);
    }
}


int main(void) {
    printf("=== transpiler2 codegen regression tests ===\n");
    RUN_TEST(codegen_multiplication_emits_star_not_plus);
    RUN_TEST(codegen_not_emits_lua_not_not_minus);
    RUN_TEST(codegen_ternary_condition_is_not_swapped);
    RUN_TEST(codegen_ternary_falsy_true_branch_uses_the_safe_form);
    RUN_TEST(codegen_ternary_with_safe_literal_true_branch_keeps_the_fast_form);
    RUN_TEST(codegen_function_params_are_emitted);
    RUN_TEST(codegen_lambda_params_are_emitted);
    RUN_TEST(codegen_class_emits_new_constructor);
    RUN_TEST(codegen_class_is_callable_without_new_keyword);
    RUN_TEST(codegen_inheritance_without_own_constructor_delegates_to_parent);
    RUN_TEST(codegen_for_num_loop_counts_correctly);
    RUN_TEST(codegen_while_loop_uses_real_condition);
    RUN_TEST(codegen_compound_assign_uses_correct_operator);
    RUN_TEST(codegen_reserved_word_field_uses_bracket_notation);
    RUN_TEST(codegen_fstring_interpolates_in_order);
    RUN_TEST(codegen_static_var_becomes_class_field_assignment);
    RUN_TEST(codegen_floor_division_uses_math_floor);
    RUN_TEST(codegen_continue_emits_matching_label);
    RUN_TEST(codegen_repeat_until_condition_is_not_nil);
    RUN_TEST(codegen_match_emits_elseif_chain_for_multiple_cases);
    RUN_TEST(codegen_match_case_body_stops_before_default);
    RUN_TEST(codegen_repl_mode_top_level_var_becomes_global);
    RUN_TEST(codegen_repl_mode_nested_var_stays_local);
    RUN_TEST(codegen_repl_mode_off_top_level_var_stays_local);
    RUN_TEST(codegen_repl_mode_top_level_class_becomes_global);
    RUN_TEST(codegen_subclass_inherits_method_when_callable_shorthand_present);
    RUN_TEST(codegen_for_in_uses_pairs_not_ipairs);
    RUN_TEST(codegen_nested_or_inside_comparison_keeps_parens);
    RUN_TEST(codegen_raw_goto_and_label_are_emitted);
    RUN_TEST(codegen_child_constructor_inherits_parent_field_defaults);
    RUN_TEST(codegen_enum_auto_increments_and_resumes_after_explicit_value);
    /* Part 22 regression guards (added Part 23) */
    RUN_TEST(codegen_var_decl_with_empty_name_falls_back_to_underscore);
    RUN_TEST(codegen_every_compiled_file_declares_the_main_guard);
    RUN_TEST(codegen_module_mode_returns_an_export_table);
    RUN_TEST(codegen_non_module_mode_has_no_export_table);
    RUN_TEST(codegen_module_mode_exports_classes_and_enums);
    RUN_TEST(codegen_module_mode_export_of_var_uses_the_mangled_local);
    RUN_TEST(codegen_require_as_an_expression_is_emitted_not_dropped_to_nil);
    RUN_TEST(codegen_import_of_a_plain_name_binds_that_name);
    RUN_TEST(codegen_import_of_a_slash_path_binds_the_last_component);
    RUN_TEST(codegen_import_of_a_dotted_name_binds_the_last_component);
    RUN_TEST(codegen_import_sanitizes_a_non_identifier_local_name);
    /* Part 24: module isolation */
    RUN_TEST(codegen_module_isolation_setfenv_runs_for_every_module);
    RUN_TEST(codegen_module_isolation_hoists_top_level_func_names_when_safe);
    RUN_TEST(codegen_module_isolation_does_not_hoist_classes);
    RUN_TEST(codegen_module_isolation_does_not_hoist_over_the_safety_margin);
    /* Part 24 checkpoint 3: loud defaults */
    RUN_TEST(codegen_await_expr_is_unwrapped_not_dropped_to_nil);
    RUN_TEST(codegen_await_as_bare_statement_is_unwrapped_not_dropped);
    RUN_TEST(codegen_unhandled_expr_kind_is_a_hard_error_not_a_silent_nil);
    RUN_TEST(codegen_unhandled_stmt_kind_warns_but_does_not_fail_compilation);
    RUN_TEST(codegen_cross_module_extends_with_own_constructor_warns);
    /* B-047: false is a value, not an absence */
    RUN_TEST(codegen_safe_nav_calls_the_helper_and_never_feeds_the_test_to_or);
    RUN_TEST(codegen_safe_nav_chain_is_nested_calls_with_no_closure);
    RUN_TEST(codegen_safe_nav_field_named_like_a_lua_keyword_is_a_string_key);
    RUN_TEST(codegen_null_coalesce_with_a_simple_default_calls_the_helper);
    RUN_TEST(codegen_null_coalesce_lazy_default_over_a_pure_left_makes_no_closure);
    RUN_TEST(codegen_null_coalesce_over_a_safe_nav_with_a_lazy_default_makes_no_closure);
    RUN_TEST(codegen_null_coalesce_over_a_call_evaluates_the_call_once);
    RUN_TEST(codegen_index_with_a_call_in_the_key_is_not_pure_for_null_coalesce);
    RUN_TEST(codegen_helpers_are_defined_only_when_the_program_uses_them);
    RUN_TEST(codegen_helpers_are_defined_before_the_program_and_before_any_use);
    RUN_TEST(codegen_helper_is_defined_for_an_operator_in_every_position);
    return TEST_REPORT();
}
