/*
** test_parser.c — unit tests for src/parser/parser.c
**
** These pin down AST shape: which struct field each NodeType actually
** populates. This matters more than usual for Lua++ — historically,
** the single biggest source of transpiler2 bugs was an emitter
** reading node->left when the parser had written node->cond (or
** node->args instead of node->params, etc). These tests exist so a
** future refactor of the parser trips a test here, not a silent
** miscompile three layers away in codegen.
*/
#include "test_framework.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "parser/parser.h"

/* Parse Lua++ source and return the first top-level statement's AST
** node. parser_parse() always returns a NODE_BLOCK wrapping the whole
** program (mirroring how class bodies are wrapped — see
** parser_class_body_is_wrapped_in_block below), so callers that want
** "the statement I just wrote" need to unwrap blk->body once.
**
** Deliberately does not use ASSERT_* (which expand to `return;` and
** would not compile in a Node*-returning function) — instead it fails
** loudly via tf_fail() and returns NULL, which the calling TEST will
** immediately dereference, producing an obvious crash/failure rather
** than a silent false pass. */
static Node *parse_one(const char *src) {
    Parser *p   = parser_new(src);
    Node   *blk = parser_parse(p);
    if (parser_has_error(p)) {
        tf_fail(__FILE__, __LINE__, "parse_one: unexpected parse error: %s",
                parser_get_error(p));
        return NULL;
    }
    if (!blk || blk->type != NODE_BLOCK || !blk->body) {
        tf_fail(__FILE__, __LINE__, "parse_one: expected a non-empty program");
        return NULL;
    }
    return blk->body; /* leaked deliberately; tests are short-lived */
}

TEST(parser_var_decl_basic) {
    Node *n = parse_one("var x = 42");
    ASSERT_EQ_INT(n->type, NODE_VAR_DECL);
    ASSERT_STR_EQ(n->sval, "x");
    ASSERT_NOT_NULL(n->left);
}

TEST(parser_binary_stores_op_in_op_field) {
    /* Regression guard: emit_expr.c historically read node->sval for
    ** the operator; the parser actually writes it to node->op. */
    Node *n      = parse_one("var r = 2 * 3");
    Node *binary = n->left; /* the RHS of the var decl */
    ASSERT_EQ_INT(binary->type, NODE_BINARY);
    ASSERT_STR_EQ(binary->op, "*");
}

TEST(parser_unary_stores_op_in_op_field) {
    Node *n     = parse_one("var r = not true");
    Node *unary = n->left;
    ASSERT_EQ_INT(unary->type, NODE_UNARY);
    ASSERT_STR_EQ(unary->op, "not");
}

TEST(parser_if_uses_cond_and_body_fields) {
    Node *n = parse_one("IF x > 0 THEN\n  PRINT x\nEND");
    ASSERT_EQ_INT(n->type, NODE_IF);
    ASSERT_NOT_NULL(n->cond);
    ASSERT_NOT_NULL(n->body);
}

TEST(parser_while_uses_cond_field) {
    Node *n = parse_one("WHILE x > 0 DO\n  x = x - 1\nEND");
    ASSERT_EQ_INT(n->type, NODE_WHILE);
    ASSERT_NOT_NULL(n->cond);
}

TEST(parser_for_num_uses_init_cond_step_fields) {
    Node *n = parse_one("FOR i = 1, 10, 2 DO\n  PRINT i\nEND");
    ASSERT_EQ_INT(n->type, NODE_FOR_NUM);
    ASSERT_NOT_NULL(n->init);
    ASSERT_NOT_NULL(n->cond);
    ASSERT_NOT_NULL(n->step);
}

TEST(parser_func_def_uses_params_field) {
    Node *n = parse_one("func add(a, b)\n  return a + b\nend");
    ASSERT_EQ_INT(n->type, NODE_FUNC_DEF);
    ASSERT_NOT_NULL(n->params);
    ASSERT_STR_EQ(n->params->sval, "a");
    ASSERT_STR_EQ(n->params->next->sval, "b");
}

TEST(parser_class_body_is_wrapped_in_block) {
    /* Regression guard: class members live under node->body->body,
    ** not directly under node->body — node->body is a NODE_BLOCK. */
    Node *n = parse_one("Class Foo\n  var x = 0\nend");
    ASSERT_EQ_INT(n->type, NODE_CLASS);
    ASSERT_NOT_NULL(n->body);
    ASSERT_EQ_INT(n->body->type, NODE_BLOCK);
    ASSERT_NOT_NULL(n->body->body);
    ASSERT_EQ_INT(n->body->body->type, NODE_VAR_DECL);
}

TEST(parser_class_extends_stores_parent_in_sval2) {
    Node *n = parse_one("Class Dog extends Animal\nend");
    ASSERT_EQ_INT(n->type, NODE_CLASS);
    ASSERT_STR_EQ(n->sval, "Dog");
    ASSERT_STR_EQ(n->sval2, "Animal");
}

TEST(parser_class_extends_accepts_a_dotted_cross_module_name) {
    /* Part 24 checkpoint 5 (finding 5 from Part 23's open findings):
    ** `extends mod.Class` used to be a parse error (`expected
    ** expression (got '.')`) because the old code took only the one
    ** token right after `extends`. Verified against emit_class.c
    ** before assuming a wider parser accept was the whole fix (it
    ** wasn't quite -- see the cross-module warning test in
    ** test_transpiler2.c and run_modules.sh's case 8). */
    Node *n = parse_one("Class Dog extends animal.Animal\nend");
    ASSERT_EQ_INT(n->type, NODE_CLASS);
    ASSERT_STR_EQ(n->sval, "Dog");
    ASSERT_STR_EQ(n->sval2, "animal.Animal");
}

TEST(parser_ternary_uses_cond_left_right) {
    Node *n = parse_one("var r = a > b ? 1 : 2");
    Node *tern = n->left;
    ASSERT_EQ_INT(tern->type, NODE_TERNARY);
    ASSERT_NOT_NULL(tern->cond);
    ASSERT_NOT_NULL(tern->left);
    ASSERT_NOT_NULL(tern->right);
}

TEST(parser_method_call_requires_identifier_after_colon) {
    /* Regression guard: ':' inside a ternary's true-branch must NOT
    ** be consumed as a method-call separator. */
    Node *n = parse_one("PRINT a > b ? \"yes\" : \"no\"");
    ASSERT_EQ_INT(n->type, NODE_PRINT);
    Node *tern = n->left;
    ASSERT_EQ_INT(tern->type, NODE_TERNARY);
}

TEST(parser_reserved_word_default_usable_as_param_name) {
    Node *n = parse_one("func getOrDefault(key, default)\n"
                         "  IF key == nil THEN return default END\n"
                         "  return key\n"
                         "end");
    ASSERT_EQ_INT(n->type, NODE_FUNC_DEF);
    ASSERT_NOT_NULL(n->params->next);
}

TEST(parser_static_var_in_class) {
    Node *n = parse_one("Class C\n  static var X = 1\nend");
    Node *member = n->body->body;
    ASSERT_EQ_INT(member->type, NODE_STATIC_DEF);
    ASSERT_STR_EQ(member->sval, "X");
}

TEST(parser_match_uses_cond_and_cases_fields) {
    Node *n = parse_one(
        "MATCH x\n  CASE 1 PRINT \"one\"\n  DEFAULT PRINT \"other\"\nEND");
    ASSERT_EQ_INT(n->type, NODE_MATCH);
    ASSERT_NOT_NULL(n->cond);
    ASSERT_NOT_NULL(n->cases);
    ASSERT_EQ_INT(n->cases->type, NODE_CASE);
    ASSERT_NOT_NULL(n->cases->next);
    ASSERT_EQ_INT(n->cases->next->type, NODE_CASE_DEFAULT);
}

TEST(parser_match_case_body_does_not_swallow_following_default) {
    /* Regression guard: a CASE body parsed with the wrong terminator
    ** set would absorb a following DEFAULT's statements into its own
    ** body instead of stopping at the DEFAULT keyword. */
    Node *n = parse_one(
        "MATCH x\n  CASE 1 PRINT \"one\"\n  DEFAULT PRINT \"other\"\nEND");
    Node *case1 = n->cases;
    /* case1->body is a NODE_BLOCK; it should contain exactly the
    ** single PRINT "one" statement, not also the DEFAULT's PRINT. */
    ASSERT_NOT_NULL(case1->body);
    ASSERT_EQ_INT(case1->body->type, NODE_BLOCK);
    ASSERT_NOT_NULL(case1->body->body);
    ASSERT_NULL(case1->body->body->next);
}

TEST(parser_elseif_chains_through_elsebody) {
    Node *n = parse_one(
        "IF a THEN\n  PRINT 1\nELSEIF b THEN\n  PRINT 2\nELSE\n  PRINT 3\nEND");
    ASSERT_EQ_INT(n->type, NODE_IF);
    ASSERT_NOT_NULL(n->elsebody);
    ASSERT_EQ_INT(n->elsebody->type, NODE_IF);
}

TEST(parser_fstring_produces_segments) {
    Node *n = parse_one("PRINT f\"hello {name}\"");
    Node *fstr = n->left;
    ASSERT_EQ_INT(fstr->type, NODE_FSTRING);
    ASSERT_NOT_NULL(fstr->fsegs);
}

TEST(parser_reports_error_on_unterminated_block) {
    Parser *p = parser_new("IF x THEN\n  PRINT x");
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
}

TEST(parser_missing_operand_is_a_parse_error_not_silent_nil) {
    /* Regression guard: p_primary()'s final fallback used to
    ** silently consume any unrecognized token and return NODE_NIL,
    ** rather than reporting a parse error. This let a missing
    ** right-hand operand (`var x = 1 +`) silently swallow the START
    ** of the *next* statement instead of failing loudly. */
    Parser *p = parser_new("var x = 1 +\nvar y = 2");
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
}

TEST(parser_statement_keyword_is_never_swallowed_as_identifier) {
    /* Regression guard, more specific: the same bug above, but
    ** checking that a *keyword* (not just any garbage token) in
    ** expression position — specifically 'var', which starts a new
    ** statement — is never silently reinterpreted as a bare
    ** identifier reference. An earlier, overly-broad version of the
    ** p_primary() fallback treated ANY token whose text started with
    ** a letter as a valid identifier, which included 'var' itself. */
    Parser *p = parser_new("var x = 1 + var");
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
}

TEST(parser_default_still_allowed_as_bare_identifier_reference) {
    /* The fix for the two tests above must not regress the
    ** intentionally-supported case: keywords explicitly allow-listed
    ** in p_primary() (default, on, emit, once, repeat, until, local,
    ** static, type) remain usable as plain identifier references. */
    Node *n = parse_one(
        "func f(key, default)\n"
        "  IF key == nil THEN return default END\n"
        "  return key\n"
        "end");
    ASSERT_EQ_INT(n->type, NODE_FUNC_DEF);
    ASSERT_FALSE(n->type == NODE_NIL);
}

TEST(parser_error_message_includes_source_line_and_caret) {
    /* Part 19: parse errors now show the actual offending source line
    ** plus a '^' pointer at the error column (Rust/Clang-style),
    ** instead of just a bare "Line N:C" reference with no context. */
    Parser *p = parser_new("IF x THEN PRINT y");
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    const char *err = parser_get_error(p);
    ASSERT_STR_CONTAINS(err, "IF x THEN PRINT y");
    ASSERT_STR_CONTAINS(err, "^");
}

TEST(parser_error_source_line_matches_the_actual_error_line) {
    /* Specifically: when the error is on line 2 of a multi-line
    ** program, the displayed source context must be line 2's text,
    ** not line 1's — this is the exact scenario the p_primary
    ** statement-swallowing regression above produced misleadingly
    ** wrong output for, before either fix. */
    Parser *p = parser_new("var x = 1 +\nvar y = 2");
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    const char *err = parser_get_error(p);
    ASSERT_STR_CONTAINS(err, "Line 2");
    ASSERT_STR_CONTAINS(err, "var y = 2");
    /* Must NOT show line 1's text as the context line */
    ASSERT_TRUE(strstr(err, "var x = 1 +") == NULL);
}

TEST(parser_power_operator_is_right_associative) {
    /* 2^3^2 must parse as 2^(3^2), i.e. the nested '^' node hangs off
    ** the RIGHT child of the outer '^' node -- Lua defines '^' as
    ** right-associative, unlike every other binary operator. */
    Node *n = parse_one("var r = 2^3^2");
    Node *outer = n->left;
    ASSERT_EQ_INT(outer->type, NODE_BINARY);
    ASSERT_STR_EQ(outer->op, "^");
    ASSERT_EQ_INT(outer->left->type, NODE_NUMBER);
    ASSERT_EQ_INT(outer->right->type, NODE_BINARY);
    ASSERT_STR_EQ(outer->right->op, "^");
}

TEST(parser_subtraction_is_left_associative) {
    /* Contrast case: 10-3-2 must parse as (10-3)-2, i.e. the nested
    ** '-' node hangs off the LEFT child -- '-' is left-associative
    ** like nearly every other Lua++ binary operator. */
    Node *n = parse_one("var r = 10-3-2");
    Node *outer = n->left;
    ASSERT_EQ_INT(outer->type, NODE_BINARY);
    ASSERT_STR_EQ(outer->op, "-");
    ASSERT_EQ_INT(outer->right->type, NODE_NUMBER);
    ASSERT_EQ_INT(outer->left->type, NODE_BINARY);
    ASSERT_STR_EQ(outer->left->op, "-");
}

TEST(parser_enum_declaration_produces_var_decl_members) {
    /* `Enum Name MEMBER [= expr] ... end` -- members are represented
    ** as NODE_VAR_DECL (name + optional value expression), the same
    ** shape class field defaults already use, walked by
    ** emit_enum_def(). */
    Node *prog = parse_one(
        "Enum Direction\n"
        "  NORTH\n"
        "  SOUTH = 10\n"
        "end");
    ASSERT_EQ_INT(prog->type, NODE_ENUM);
    ASSERT_STR_EQ(prog->sval, "Direction");
    Node *first = prog->body->body;
    ASSERT_NOT_NULL(first);
    ASSERT_EQ_INT(first->type, NODE_VAR_DECL);
    ASSERT_STR_EQ(first->sval, "NORTH");
    ASSERT_TRUE(first->left == NULL);  /* no explicit value -> auto-increment */
    Node *second = first->next;
    ASSERT_NOT_NULL(second);
    ASSERT_STR_EQ(second->sval, "SOUTH");
    ASSERT_NOT_NULL(second->left);     /* explicit value expression present */
}

/* ====================================================================
** Part 22 regression guards (added Part 23).
**
** Each of these pins a bug that was found and fixed in Part 22 but had
** no standing test, so it could silently come back. The comments say
** what the bug WAS, so a future failure here is self-explanatory.
** ==================================================================== */

TEST(parser_var_at_end_of_input_is_a_parse_error) {
    /* Part 22: p_stmt_var() never checked that a name followed `var`,
    ** so a truncated file ending in a bare `var` let the parser take
    ** the lexer's "<EOF>" placeholder token as the variable name and
    ** emit `local <EOF>` -- invalid Lua, with no error anywhere. */
    Parser *p = parser_new("var");
    (void)parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    ASSERT_STR_CONTAINS(parser_get_error(p), "expected variable name");
}

TEST(parser_const_at_end_of_input_is_a_parse_error) {
    Parser *p = parser_new("const");
    (void)parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    ASSERT_STR_CONTAINS(parser_get_error(p), "expected constant name");
}

TEST(parser_truncated_var_after_a_valid_statement_is_a_parse_error) {
    /* The realistic shape of the bug: a whole file that is fine until
    ** it is cut off mid-declaration. */
    Parser *p = parser_new("var x = 1\nvar");
    (void)parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    ASSERT_STR_CONTAINS(parser_get_error(p), "expected variable name");
}

TEST(parser_eof_placeholder_is_never_taken_as_a_variable_name) {
    Parser *p   = parser_new("var");
    Node   *blk = parser_parse(p);
    ASSERT_NOT_NULL(blk);
    for (Node *s = blk->body; s; s = s->next)
        ASSERT_TRUE(strcmp(s->sval, "<EOF>") != 0);
}

TEST(parser_soft_keyword_once_is_still_a_valid_variable_name) {
    /* Part 22's FIRST fix for the EOF bug required a strict TK_NAME
    ** after `var`. The regression sweep caught it at once (stdlib
    ** 53 -> 45): this parser deliberately lets soft keywords act as
    ** identifiers (event_system.lpp has `var once = false`). This test
    ** exists so an "obvious" tightening can't repeat that mistake. */
    Node *n = parse_one("var once = false");
    ASSERT_NOT_NULL(n);
    ASSERT_EQ_INT(n->type, NODE_VAR_DECL);
    ASSERT_STR_EQ(n->sval, "once");
}

TEST(parser_soft_keyword_default_is_still_a_valid_variable_name) {
    /* data_structures.lpp has `var default = nil`. */
    Node *n = parse_one("var default = nil");
    ASSERT_NOT_NULL(n);
    ASSERT_EQ_INT(n->type, NODE_VAR_DECL);
    ASSERT_STR_EQ(n->sval, "default");
}

TEST(parser_unary_node_position_is_the_operator_token) {
    /* Part 22 (heap-use-after-free): p_unary() captured the operator
    ** token, called p_advance() -- which FREES that token -- and only
    ** then built the node from it. The fix builds the node first.
    **
    ** A normal allocator rarely overwrites freed memory quickly enough
    ** to notice, so the UAF itself is guarded by the ASan/UBSan sweep
    ** (tests/integration/run_sanitizers.sh). This is the deterministic
    ** half: the node must sit where the OPERATOR is. Reading p->cur
    ** after advancing (the tempting "simplification") would put it on
    ** the operand, on line 2 here. */
    Node *n = parse_one("var r = -\n  x");
    ASSERT_NOT_NULL(n);
    Node *u = n->left;
    ASSERT_EQ_INT(u->type, NODE_UNARY);
    ASSERT_EQ_INT(u->line, 1);
    ASSERT_EQ_INT(u->left->line, 2);
}

TEST(parser_binary_node_position_is_the_operator_token) {
    /* Same Part 22 bug in p_binary(). Line 1 is the operator's line;
    ** the right operand is on line 2. */
    Node *n = parse_one("var r = a +\n  b");
    ASSERT_NOT_NULL(n);
    Node *b = n->left;
    ASSERT_EQ_INT(b->type, NODE_BINARY);
    ASSERT_EQ_INT(b->line, 1);
    ASSERT_EQ_INT(b->right->line, 2);
}

TEST(parser_binary_node_column_sits_between_its_operands) {
    Node *n = parse_one("var r = a + b");
    ASSERT_NOT_NULL(n);
    Node *b = n->left;
    ASSERT_EQ_INT(b->type, NODE_BINARY);
    ASSERT_TRUE(b->left->col < b->col);
    ASSERT_TRUE(b->col < b->right->col);
}

TEST(parser_ternary_with_literal_branches_survives_token_churn) {
    /* Part 22 (heap-use-after-free): the ternary branch of p_expr()
    ** was the worst of the three -- three whole sub-expressions were
    ** parsed (many token alloc/frees) between the free and the read.
    ** Structure assertions here; the memory-safety half is the
    ** sanitizer sweep, which parses this same input under ASan. */
    Node *n = parse_one("var r = 1 + 2 > 3 ? 4 * 5 : 6 - 7");
    ASSERT_NOT_NULL(n);
    Node *t = n->left;
    ASSERT_EQ_INT(t->type, NODE_TERNARY);
    ASSERT_NOT_NULL(t->cond);
    ASSERT_NOT_NULL(t->left);
    ASSERT_NOT_NULL(t->right);
    ASSERT_EQ_INT(t->cond->type,  NODE_BINARY);
    ASSERT_EQ_INT(t->left->type,  NODE_BINARY);
    ASSERT_EQ_INT(t->right->type, NODE_BINARY);
    ASSERT_TRUE(t->line >= 1);
}


/* ---- Part 24: ternaries whose operands start with an identifier ---------
** Before Part 24 the parser read `x : name` as the method call `x:name`,
** so a ternary whose else-branch started with a name was a parse error
** (`c ? a : b`, `c ? o.x : o.y`, `c ? f(1) : g(2)`, chains). A ':' now
** separates a method call only if it TOUCHES the name after it. One test
** per operand form in CHANGELOG's Part 23 matrix. */
static Node *init_of(const char *expr) {
    static char src[256];
    snprintf(src, sizeof(src), "var r = %s", expr);
    Node *n = parse_one(src);
    return n ? n->left : NULL;
}

TEST(parser_ternary_identifier_branches) {
    Node *t = init_of("c ? a : b");
    ASSERT_NOT_NULL(t);
    ASSERT_EQ_INT(t->type, NODE_TERNARY);
    ASSERT_EQ_INT(t->cond->type,  NODE_NAME);
    ASSERT_EQ_INT(t->left->type,  NODE_NAME);
    ASSERT_EQ_INT(t->right->type, NODE_NAME);
    ASSERT_STR_EQ(t->left->sval,  "a");
    ASSERT_STR_EQ(t->right->sval, "b");
}

TEST(parser_ternary_field_branches) {
    Node *t = init_of("c ? o.x : o.y");
    ASSERT_NOT_NULL(t);
    ASSERT_EQ_INT(t->type, NODE_TERNARY);
    ASSERT_EQ_INT(t->left->type,  NODE_FIELD);
    ASSERT_EQ_INT(t->right->type, NODE_FIELD);
    ASSERT_STR_EQ(t->left->sval,  "x");
    ASSERT_STR_EQ(t->right->sval, "y");
}

TEST(parser_ternary_binary_branches) {
    Node *t = init_of("c ? a + 1 : b - 1");
    ASSERT_NOT_NULL(t);
    ASSERT_EQ_INT(t->type, NODE_TERNARY);
    ASSERT_EQ_INT(t->left->type,  NODE_BINARY);
    ASSERT_EQ_INT(t->right->type, NODE_BINARY);
    ASSERT_STR_EQ(t->left->op,  "+");
    ASSERT_STR_EQ(t->right->op, "-");
}

TEST(parser_ternary_number_then_identifier_branch) {
    Node *t = init_of("c ? 0 : b");
    ASSERT_NOT_NULL(t);
    ASSERT_EQ_INT(t->type, NODE_TERNARY);
    ASSERT_EQ_INT(t->left->type,  NODE_NUMBER);
    ASSERT_EQ_INT(t->right->type, NODE_NAME);
}

TEST(parser_ternary_call_branches) {
    Node *t = init_of("c ? f(1) : g(2)");
    ASSERT_NOT_NULL(t);
    ASSERT_EQ_INT(t->type, NODE_TERNARY);
    ASSERT_EQ_INT(t->left->type,  NODE_CALL);
    ASSERT_EQ_INT(t->right->type, NODE_CALL);
    ASSERT_STR_EQ(t->left->sval,  "f");
    ASSERT_STR_EQ(t->right->sval, "g");
}

TEST(parser_ternary_parenthesized_branches) {
    Node *t = init_of("c ? (a) : (b)");
    ASSERT_NOT_NULL(t);
    ASSERT_EQ_INT(t->type, NODE_TERNARY);
    ASSERT_STR_EQ(t->left->sval,  "a");
    ASSERT_STR_EQ(t->right->sval, "b");
}

TEST(parser_ternary_chain_nests_in_the_else_branch) {
    Node *t = init_of("c ? 1 : d ? 2 : 3");
    ASSERT_NOT_NULL(t);
    ASSERT_EQ_INT(t->type, NODE_TERNARY);
    ASSERT_EQ_INT(t->right->type, NODE_TERNARY);
    ASSERT_STR_EQ(t->right->cond->sval, "d");
}

TEST(parser_ternary_method_calls_in_both_branches) {
    Node *t = init_of("c ? k:get() : k:alt()");
    ASSERT_NOT_NULL(t);
    ASSERT_EQ_INT(t->type, NODE_TERNARY);
    ASSERT_EQ_INT(t->left->type,  NODE_METHOD_CALL);
    ASSERT_EQ_INT(t->right->type, NODE_METHOD_CALL);
    ASSERT_STR_EQ(t->left->sval,  "get");
    ASSERT_STR_EQ(t->right->sval, "alt");
}

TEST(parser_ternary_may_span_lines) {
    Node *t = init_of("c\n    ? a\n    : b");
    ASSERT_NOT_NULL(t);
    ASSERT_EQ_INT(t->type, NODE_TERNARY);
    ASSERT_STR_EQ(t->left->sval,  "a");
    ASSERT_STR_EQ(t->right->sval, "b");

    t = init_of("c ? a :\n    b");                /* newline right after the ':' */
    ASSERT_NOT_NULL(t);
    ASSERT_EQ_INT(t->type, NODE_TERNARY);
    ASSERT_STR_EQ(t->right->sval, "b");
}

TEST(parser_method_call_colon_may_start_a_line) {
    /* Pins "the ':' must touch the name AFTER it" (not "both sides"): a
    ** fluent chain with one call per line, and `k :m()`, stay method calls. */
    Node *m = init_of("k\n    :me()\n    :get()");
    ASSERT_NOT_NULL(m);
    ASSERT_EQ_INT(m->type, NODE_METHOD_CALL);
    ASSERT_STR_EQ(m->sval, "get");
    ASSERT_EQ_INT(m->left->type, NODE_METHOD_CALL);
    ASSERT_STR_EQ(m->left->sval, "me");
    ASSERT_STR_EQ(m->left->left->sval, "k");

    m = init_of("k :get()");
    ASSERT_NOT_NULL(m);
    ASSERT_EQ_INT(m->type, NODE_METHOD_CALL);
    ASSERT_STR_EQ(m->sval, "get");

    m = init_of("k:me():get()");                  /* the ordinary spelling */
    ASSERT_NOT_NULL(m);
    ASSERT_EQ_INT(m->type, NODE_METHOD_CALL);
    ASSERT_EQ_INT(m->left->type, NODE_METHOD_CALL);
}

TEST(parser_space_after_colon_is_not_a_method_call) {
    Parser *p = parser_new("var r = k : get()");
    (void)parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    ASSERT_STR_CONTAINS(parser_get_error(p), "unexpected ':'");
    ASSERT_STR_CONTAINS(parser_get_error(p), "ternary");
}

TEST(parser_ternary_colon_glued_to_else_operand_blames_that_line) {
    /* `c ? a:b` cannot be told from a method call. The error has to say
    ** why, and has to point at the `b` on line 1 -- before Part 24 the same
    ** input reported "expected '('" at the first token of the NEXT line. */
    Parser *p = parser_new("var r = c ? a:b\nvar z = 0");
    (void)parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    const char *err = parser_get_error(p);
    ASSERT_STR_CONTAINS(err, "[Line 1:");
    ASSERT_STR_CONTAINS(err, "ternary");
}

/* ---- Part 24: a grouped expression is not swallowed by a following PRINT -
** The "flexible" `("str")PRINT` syntax in p_primary() fired for ANY `)`
** followed by a PRINT token, even on the next line, so
**     var h = (a + b)
**     PRINT h
** compiled to `local h = nil` and lost the PRINT. */
TEST(parser_grouped_expression_is_not_swallowed_by_a_print_on_the_next_line) {
    Node *n = parse_one("var h = (a + b)\nPRINT h");
    ASSERT_NOT_NULL(n);
    ASSERT_EQ_INT(n->type, NODE_VAR_DECL);
    ASSERT_EQ_INT(n->left->type, NODE_BINARY);     /* not NODE_PRINT */
    ASSERT_NOT_NULL(n->next);
    ASSERT_EQ_INT(n->next->type, NODE_PRINT);
    ASSERT_STR_EQ(n->next->left->sval, "h");
}

TEST(parser_lowercase_print_after_a_grouped_expression_is_a_statement) {
    Node *n = parse_one("var h = (a + b)\nprint(h)");
    ASSERT_NOT_NULL(n);
    ASSERT_EQ_INT(n->left->type, NODE_BINARY);
    ASSERT_NOT_NULL(n->next);
    ASSERT_EQ_INT(n->next->type, NODE_PRINT);
}

TEST(parser_postfix_print_on_the_same_line_still_works) {
    Node *n = parse_one("(\"hi\")PRINT");
    ASSERT_NOT_NULL(n);
    ASSERT_EQ_INT(n->type, NODE_PRINT);
    ASSERT_EQ_INT(n->left->type, NODE_STRING);

    n = parse_one("(1 + 2) PRINT");
    ASSERT_NOT_NULL(n);
    ASSERT_EQ_INT(n->type, NODE_PRINT);
    ASSERT_EQ_INT(n->left->type, NODE_BINARY);
}

TEST(parser_postfix_print_on_the_next_line_is_a_separate_statement) {
    Node *n = parse_one("(\"hi\")\nPRINT \"next\"");
    ASSERT_NOT_NULL(n);
    ASSERT_NOT_NULL(n->next);
    ASSERT_EQ_INT(n->next->type, NODE_PRINT);
    ASSERT_EQ_INT(n->next->left->type, NODE_STRING);
    ASSERT_STR_EQ(n->next->left->sval, "next");
}

/* Part 24 checkpoint 4 — finding 3 from Part 23's open findings */

TEST(parser_call_paren_on_next_line_is_a_separate_statement) {
    /* `var s = f` / `(g)` / `PRINT s` used to parse `(g)` as a call on
    ** `f` from the PREVIOUS line (`local s = f(g)`) -- the mirror image
    ** of the `)PRINT` fix above: there, a newline stopped a *following*
    ** token from being swallowed into what came before; here, one
    ** stops a *preceding* name from reaching forward across it to
    ** claim a '('. */
    Node *n = parse_one("var s = f\n(g)\nPRINT s");
    ASSERT_NOT_NULL(n);
    ASSERT_EQ_INT(n->type, NODE_VAR_DECL);
    ASSERT_EQ_INT(n->left->type, NODE_NAME);       /* not NODE_CALL */
    ASSERT_STR_EQ(n->left->sval, "f");
    ASSERT_NOT_NULL(n->next);
    ASSERT_EQ_INT(n->next->type, NODE_NAME);       /* the bare (g) */
    ASSERT_STR_EQ(n->next->sval, "g");
    ASSERT_NOT_NULL(n->next->next);
    ASSERT_EQ_INT(n->next->next->type, NODE_PRINT);
    ASSERT_STR_EQ(n->next->next->left->sval, "s");
}

TEST(parser_call_paren_on_the_same_line_still_works) {
    /* Regression guard for the fix above: an ordinary same-line call
    ** must still parse as one, not get accidentally split in two. */
    Node *n = parse_one("f(g)");
    ASSERT_NOT_NULL(n);
    ASSERT_EQ_INT(n->type, NODE_CALL);
    ASSERT_STR_EQ(n->sval, "f");
    ASSERT_TRUE(n->next == NULL);
}

/* ====================================================================
   Part 25 / L0.0 -- malformed `var`, and lexer errors reaching the user.
   ==================================================================== */

static char *pp_build(const char *prefix, char fill, int n, const char *suffix) {
    size_t pl = strlen(prefix), sl = strlen(suffix);
    char *s = (char *)malloc(pl + (size_t)n + sl + 1);
    memcpy(s, prefix, pl);
    memset(s + pl, fill, (size_t)n);
    memcpy(s + pl + n, suffix, sl + 1);
    return s;
}

TEST(parser_var_without_a_name_is_an_error) {
    Parser *p = parser_new("var = 5");
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    ASSERT_STR_CONTAINS(parser_get_error(p), "expected variable name");
    parser_free(p);
}

TEST(parser_const_without_a_name_is_an_error) {
    Parser *p = parser_new("const = 1");
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    ASSERT_STR_CONTAINS(parser_get_error(p), "expected constant name");
    parser_free(p);
}

TEST(parser_var_with_a_normal_name_still_parses) {
    Parser *p = parser_new("var x = 5\nvar y = x");
    parser_parse(p);
    ASSERT_FALSE(parser_has_error(p));
    parser_free(p);
}

TEST(parser_surfaces_lexer_errors) {
    Parser *p = parser_new("PRINT(\"abc");
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    ASSERT_STR_CONTAINS(parser_get_error(p), "unterminated string");
    parser_free(p);
}

TEST(parser_lexer_error_shows_the_source_line_and_a_caret) {
    Parser *p = parser_new("var ok = 1\nvar s = \"abc\n");
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    ASSERT_STR_CONTAINS(parser_get_error(p), "Line 2:9");
    ASSERT_STR_CONTAINS(parser_get_error(p), "var s = \"abc");
    ASSERT_STR_CONTAINS(parser_get_error(p), "^");
    parser_free(p);
}

TEST(parser_overlong_string_is_an_error_not_a_silent_truncation) {
    char *src = pp_build("var s = \"", 'a', 600, "\"");
    Parser *p = parser_new(src);
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    ASSERT_STR_CONTAINS(parser_get_error(p), "string literal too long");
    parser_free(p);
    free(src);
}

TEST(parser_string_at_the_limit_parses_without_error) {
    char *src = pp_build("var s = \"", 'a', 511, "\"\nPRINT(#s)");
    Parser *p = parser_new(src);
    parser_parse(p);
    ASSERT_FALSE(parser_has_error(p));
    parser_free(p);
    free(src);
}

TEST(parser_data_inside_a_long_string_is_never_parsed_as_code) {
    char *src = pp_build("var s = '", 'A', 4090, ";PRINT(\"INJECTED\");--'\nPRINT(#s)");
    Parser *p = parser_new(src);
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    ASSERT_STR_CONTAINS(parser_get_error(p), "string literal too long");
    parser_free(p);
    free(src);
}


/* ============================================================
   Part 25 / L1.1 -- stray closers, empty statements, error recovery
   ============================================================ */

static Parser *parse_with(const char *src, int recover) {
    Parser *p = parser_new(src);
    if (recover) parser_set_recovery(p, 1);
    parser_parse(p);
    return p;
}
static int diag_count(Parser *p) {
    const LppSink *s = parser_diags(p);
    return s ? (int)lpp_sink_count(s) : 0;
}
static const LppDiag *diag_n(Parser *p, int i) {
    return lpp_sink_at(parser_diags(p), (size_t)i);
}
/* statements at the top level; -1 if the program has an error */
static int stmt_count(const char *src, int recover) {
    Parser *p = parser_new(src);
    if (recover) parser_set_recovery(p, 1);
    Node *blk = parser_parse(p);
    int n = 0;
    for (Node *s = blk ? blk->body : NULL; s; s = s->next) n++;
    return parser_has_error(p) ? -1 : n;       /* leaked deliberately; tests are short-lived */
}

TEST(parser_stray_end_at_the_top_level_is_an_error_not_a_silent_truncation) {
    /* B-036: this used to print 1 and silently drop `PRINT 2` */
    Parser *p = parse_with("PRINT 1\nend\nPRINT 2\n", 0);
    ASSERT_TRUE(parser_has_error(p));
    ASSERT_EQ_INT(diag_count(p), 1);
    ASSERT_EQ_INT(diag_n(p, 0)->code, LPP_E_STRAY_CLOSER);
    ASSERT_EQ_INT(diag_n(p, 0)->span.line, 2);
    ASSERT_STR_CONTAINS(parser_get_error(p), "closes nothing");
    parser_free(p);
}

TEST(parser_stray_else_elseif_until_and_case_are_errors_too) {
    const char *srcs[] = { "PRINT 1\nelse\nPRINT 2\n", "PRINT 1\nelseif x then\n",
                           "PRINT 1\nuntil x\n",       "PRINT 1\ncase 1\n" };
    for (int i = 0; i < 4; i++) {
        Parser *p = parse_with(srcs[i], 0);
        ASSERT_TRUE(parser_has_error(p));
        ASSERT_EQ_INT(diag_n(p, 0)->code, LPP_E_STRAY_CLOSER);
        ASSERT_EQ_INT(diag_n(p, 0)->span.line, 2);
        parser_free(p);
    }
}

TEST(parser_closers_that_belong_to_a_block_are_not_stray) {
    Parser *p = parse_with("if 1 then\n  PRINT 1\nelse\n  PRINT 2\nend\nrepeat\n  PRINT 3\nuntil 1\n", 0);
    ASSERT_FALSE(parser_has_error(p));
    parser_free(p);
}

TEST(parser_a_leading_semicolon_does_not_end_the_program) {
    /* B-037: `;` as the first statement used to end the block, so the whole
    ** program silently did nothing */
    ASSERT_EQ_INT(stmt_count(";\nvar x = 1\nvar y = 2\n", 0), 2);
}

TEST(parser_empty_statements_in_the_middle_do_not_drop_the_rest) {
    ASSERT_EQ_INT(stmt_count("var a = 1\n;;\nvar b = 2\n;\nvar c = 3\n", 0), 3);
}

TEST(parser_stops_at_the_first_error_unless_asked_to_recover) {
    Parser *p = parse_with("var = 1\nPRINT 2\nvar = 3\n", 0);
    ASSERT_EQ_INT(diag_count(p), 1);
    ASSERT_EQ_INT(diag_n(p, 0)->span.line, 1);
    parser_free(p);
}

TEST(parser_recovery_reports_every_independent_error) {
    Parser *p = parse_with("var = 1\nPRINT 2\nvar = 3\nPRINT 4\nvar = 5\n", 1);
    ASSERT_EQ_INT(diag_count(p), 3);
    ASSERT_EQ_INT(diag_n(p, 0)->span.line, 1);
    ASSERT_EQ_INT(diag_n(p, 1)->span.line, 3);
    ASSERT_EQ_INT(diag_n(p, 2)->span.line, 5);
    ASSERT_EQ_INT(diag_n(p, 2)->code, LPP_E_EXPECTED_VAR_NAME);
    parser_free(p);
}

TEST(parser_recovery_first_diagnostic_is_the_one_fail_fast_reports) {
    const char *src = "PRINT 1 +\nvar = 2\nend\n";
    Parser *a = parse_with(src, 0), *b = parse_with(src, 1);
    ASSERT_TRUE(diag_count(b) >= 2);
    ASSERT_EQ_INT(diag_n(a, 0)->code, diag_n(b, 0)->code);
    ASSERT_EQ_INT((int)diag_n(a, 0)->span.off, (int)diag_n(b, 0)->span.off);
    ASSERT_STR_EQ(diag_n(a, 0)->msg, diag_n(b, 0)->msg);
    ASSERT_STR_EQ(parser_get_error(a), parser_get_error(b));   /* the legacy text too */
    parser_free(a); parser_free(b);
}

TEST(parser_recovery_invents_nothing_in_a_program_that_is_fine) {
    const char *src = "func f(a, b)\n  if a > b then return a else return b end\nend\n"
                      "Class A\n  func m() return 1 end\nend\nvar x = f(1, 2)\nPRINT x\n";
    Parser *p = parse_with(src, 1);
    ASSERT_FALSE(parser_has_error(p));
    ASSERT_EQ_INT(diag_count(p), 0);
    ASSERT_EQ_INT(p->recoveries, 0);
    parser_free(p);
}

TEST(parser_recovery_keeps_the_rest_of_a_block_after_a_bad_statement) {
    /* the error is inside the function body: the body goes on, the function
    ** still ends at its own `end`, nothing after it is reported as stray */
    Parser *p = parse_with("func f()\n  var = 1\n  PRINT 2\n  return 3\nend\nPRINT f()\n", 1);
    ASSERT_EQ_INT(diag_count(p), 1);
    ASSERT_EQ_INT(diag_n(p, 0)->span.line, 2);
    parser_free(p);
}

TEST(parser_recovery_drops_a_whole_construct_whose_header_is_broken) {
    /* `if y == then` fails in the header; the END of that if is not a stray closer */
    Parser *p = parse_with("if y == then\n  PRINT 1\nend\nPRINT 2\n", 1);
    ASSERT_EQ_INT(diag_count(p), 1);
    ASSERT_EQ_INT(diag_n(p, 0)->code, LPP_E_EXPECTED_EXPR);
    parser_free(p);
}

TEST(parser_recovery_skips_constructs_opened_inside_the_skipped_statement) {
    /* the ELSE and END belong to the IF-expression in the skipped stretch */
    Parser *p = parse_with("P/RINT IF 5 > 3 THEN 1 ELSE 2 END\nPRINT 3\n", 1);
    ASSERT_EQ_INT(diag_count(p), 1);
    parser_free(p);
}

TEST(parser_recovery_still_reports_a_real_stray_closer_after_an_error) {
    Parser *p = parse_with("var = 1\nPRINT 2\nend\n", 1);
    ASSERT_EQ_INT(diag_count(p), 2);
    ASSERT_EQ_INT(diag_n(p, 0)->code, LPP_E_EXPECTED_VAR_NAME);
    ASSERT_EQ_INT(diag_n(p, 1)->code, LPP_E_STRAY_CLOSER);
    ASSERT_EQ_INT(diag_n(p, 1)->span.line, 3);
    parser_free(p);
}

TEST(parser_recovery_parses_the_statements_after_a_stray_closer) {
    Parser *p = parse_with("PRINT 1\nend\nvar = 2\n", 1);
    ASSERT_EQ_INT(diag_count(p), 2);
    ASSERT_EQ_INT(diag_n(p, 0)->code, LPP_E_STRAY_CLOSER);
    ASSERT_EQ_INT(diag_n(p, 1)->code, LPP_E_EXPECTED_VAR_NAME);
    ASSERT_EQ_INT(diag_n(p, 1)->span.line, 3);
    parser_free(p);
}

TEST(parser_recovery_reports_lexer_errors_found_after_the_first_error) {
    Parser *p = parse_with("var a = 1 $\nvar = 2\nvar b = 3 `\n", 1);
    ASSERT_EQ_INT(diag_count(p), 3);
    ASSERT_EQ_INT(diag_n(p, 0)->code, LPP_E_UNEXPECTED_CHAR);
    ASSERT_EQ_INT(diag_n(p, 1)->code, LPP_E_EXPECTED_VAR_NAME);
    ASSERT_EQ_INT(diag_n(p, 2)->code, LPP_E_UNEXPECTED_CHAR);
    parser_free(p);
}

TEST(parser_recovery_reports_a_construct_that_is_never_closed_once) {
    Parser *p = parse_with("func f()\n  if x then\n    PRINT 1\n", 1);
    ASSERT_TRUE(diag_count(p) >= 1);
    ASSERT_EQ_INT(diag_n(p, 0)->code, LPP_E_EXPECTED_TOKEN);
    parser_free(p);
}

TEST(parser_recovery_is_bounded_and_ends) {
    char big[4096]; big[0] = 0;
    for (int i = 0; i < 300; i++) strcat(big, "var = 1\n");
    Parser *p = parse_with(big, 1);
    ASSERT_TRUE(diag_count(p) >= 1);
    ASSERT_TRUE(diag_count(p) <= 50);       /* at most 49 recoveries + the last error */
    parser_free(p);
}

TEST(parser_recovery_terminates_on_garbage) {
    const char *junk[] = { ")))))))", "end end end end", "$$$ ### @@@", "((((((((", "if if if if",
                           "func func func", "[[[[]]]]]]", "} } } {", "case case default default",
                           "until until repeat repeat", "= = = = =", ", , , ," };
    for (int i = 0; i < (int)(sizeof junk / sizeof junk[0]); i++) {
        Parser *p = parse_with(junk[i], 1);
        ASSERT_TRUE(parser_has_error(p));           /* none of it is a program */
        ASSERT_TRUE(diag_count(p) >= 1);
        parser_free(p);
    }
}

TEST(parser_recovery_does_not_report_a_block_end_token_in_an_expression_twice) {
    /* `case` is a block-end token; met where an expression belongs it is one mistake, not two */
    Parser *p = parse_with("var cold = 1\nPRINT cold ? case + 1 : 2\nPRINT 3\n", 1);
    ASSERT_EQ_INT(diag_count(p), 1);
    ASSERT_EQ_INT(diag_n(p, 0)->code, LPP_E_EXPECTED_EXPR);
    parser_free(p);
}

TEST(parser_recovery_skips_a_closer_the_open_construct_does_not_accept) {
    /* a repeat is closed by `until`: the `end` inside it is junk, not the end of the block */
    Parser *p = parse_with("repeat\n  var = 1\n  end\nuntil x\nPRINT 2\n", 1);
    ASSERT_EQ_INT(diag_count(p), 1);
    ASSERT_EQ_INT(diag_n(p, 0)->span.line, 2);
    parser_free(p);
}

TEST(parser_recovery_skips_constructs_opened_inside_the_skipped_statement_in_a_block) {
    /* inside a function the inner END WOULD be accepted as the function's own, so the
    ** skip has to count the IF-expression it passes over */
    Parser *p = parse_with("func f(a)\n  P/RINT IF a > 0 THEN 1 ELSE 2 END\n  PRINT a\nend\nvar = 2\n", 1);
    ASSERT_EQ_INT(diag_count(p), 2);
    ASSERT_EQ_INT(diag_n(p, 0)->span.line, 2);
    ASSERT_EQ_INT(diag_n(p, 1)->span.line, 5);
    parser_free(p);
}

TEST(parser_recovery_reports_one_error_per_position) {
    /* two constructs that are never closed meet the end of the file at the same place:
    ** one report, not two identical ones (the second shows once the first is fixed) */
    Parser *p = parse_with("func f()\n  if x then\n    PRINT 1\n", 1);
    ASSERT_EQ_INT(diag_count(p), 1);
    ASSERT_EQ_INT(diag_n(p, 0)->code, LPP_E_EXPECTED_TOKEN);
    parser_free(p);
}

TEST(parser_recovery_reports_only_the_chained_string_errors_once) {
    /* two overlong strings that share a line are one imbalance seen twice; a
    ** string error on a later line is its own and is reported */
    char src[4096], longs[700];
    memset(longs, 'x', 600); longs[600] = 0;
    snprintf(src, sizeof src, "var a = \"%s\" var b = \"%s\"\nvar c = \"%s\"\n", longs, longs, longs);
    Parser *p = parse_with(src, 1);
    int strings = 0;
    for (int i = 0; i < diag_count(p); i++)
        if (diag_n(p, i)->code == LPP_E_STRING_TOO_LONG) strings++;
    ASSERT_EQ_INT(strings, 2);              /* the first, and the one on line 2; the one that shares line 1 is muted */
    parser_free(p);
}

int main(void) {
    printf("=== Parser unit tests ===\n");
    RUN_TEST(parser_var_decl_basic);
    RUN_TEST(parser_binary_stores_op_in_op_field);
    RUN_TEST(parser_unary_stores_op_in_op_field);
    RUN_TEST(parser_if_uses_cond_and_body_fields);
    RUN_TEST(parser_while_uses_cond_field);
    RUN_TEST(parser_for_num_uses_init_cond_step_fields);
    RUN_TEST(parser_func_def_uses_params_field);
    RUN_TEST(parser_class_body_is_wrapped_in_block);
    RUN_TEST(parser_class_extends_stores_parent_in_sval2);
    RUN_TEST(parser_class_extends_accepts_a_dotted_cross_module_name);
    RUN_TEST(parser_ternary_uses_cond_left_right);
    RUN_TEST(parser_method_call_requires_identifier_after_colon);
    RUN_TEST(parser_reserved_word_default_usable_as_param_name);
    RUN_TEST(parser_static_var_in_class);
    RUN_TEST(parser_match_uses_cond_and_cases_fields);
    RUN_TEST(parser_match_case_body_does_not_swallow_following_default);
    RUN_TEST(parser_elseif_chains_through_elsebody);
    RUN_TEST(parser_fstring_produces_segments);
    RUN_TEST(parser_reports_error_on_unterminated_block);
    RUN_TEST(parser_missing_operand_is_a_parse_error_not_silent_nil);
    RUN_TEST(parser_statement_keyword_is_never_swallowed_as_identifier);
    RUN_TEST(parser_default_still_allowed_as_bare_identifier_reference);
    RUN_TEST(parser_error_message_includes_source_line_and_caret);
    RUN_TEST(parser_error_source_line_matches_the_actual_error_line);
    RUN_TEST(parser_power_operator_is_right_associative);
    RUN_TEST(parser_subtraction_is_left_associative);
    RUN_TEST(parser_enum_declaration_produces_var_decl_members);
    /* Part 22 regression guards (added Part 23) */
    RUN_TEST(parser_var_at_end_of_input_is_a_parse_error);
    RUN_TEST(parser_const_at_end_of_input_is_a_parse_error);
    RUN_TEST(parser_truncated_var_after_a_valid_statement_is_a_parse_error);
    RUN_TEST(parser_eof_placeholder_is_never_taken_as_a_variable_name);
    RUN_TEST(parser_soft_keyword_once_is_still_a_valid_variable_name);
    RUN_TEST(parser_soft_keyword_default_is_still_a_valid_variable_name);
    RUN_TEST(parser_unary_node_position_is_the_operator_token);
    RUN_TEST(parser_binary_node_position_is_the_operator_token);
    RUN_TEST(parser_binary_node_column_sits_between_its_operands);
    RUN_TEST(parser_ternary_with_literal_branches_survives_token_churn);
    /* Part 24: ternary operands starting with an identifier; (expr)PRINT */
    RUN_TEST(parser_ternary_identifier_branches);
    RUN_TEST(parser_ternary_field_branches);
    RUN_TEST(parser_ternary_binary_branches);
    RUN_TEST(parser_ternary_number_then_identifier_branch);
    RUN_TEST(parser_ternary_call_branches);
    RUN_TEST(parser_ternary_parenthesized_branches);
    RUN_TEST(parser_ternary_chain_nests_in_the_else_branch);
    RUN_TEST(parser_ternary_method_calls_in_both_branches);
    RUN_TEST(parser_ternary_may_span_lines);
    RUN_TEST(parser_method_call_colon_may_start_a_line);
    RUN_TEST(parser_space_after_colon_is_not_a_method_call);
    RUN_TEST(parser_ternary_colon_glued_to_else_operand_blames_that_line);
    RUN_TEST(parser_grouped_expression_is_not_swallowed_by_a_print_on_the_next_line);
    RUN_TEST(parser_lowercase_print_after_a_grouped_expression_is_a_statement);
    RUN_TEST(parser_postfix_print_on_the_same_line_still_works);
    RUN_TEST(parser_postfix_print_on_the_next_line_is_a_separate_statement);
    RUN_TEST(parser_call_paren_on_next_line_is_a_separate_statement);
    RUN_TEST(parser_call_paren_on_the_same_line_still_works);
    /* Part 25 / L0.0 */
    RUN_TEST(parser_var_without_a_name_is_an_error);
    RUN_TEST(parser_const_without_a_name_is_an_error);
    RUN_TEST(parser_var_with_a_normal_name_still_parses);
    RUN_TEST(parser_surfaces_lexer_errors);
    RUN_TEST(parser_lexer_error_shows_the_source_line_and_a_caret);
    RUN_TEST(parser_overlong_string_is_an_error_not_a_silent_truncation);
    RUN_TEST(parser_string_at_the_limit_parses_without_error);
    RUN_TEST(parser_data_inside_a_long_string_is_never_parsed_as_code);
    /* Part 25 / L1.1 */
    RUN_TEST(parser_stray_end_at_the_top_level_is_an_error_not_a_silent_truncation);
    RUN_TEST(parser_stray_else_elseif_until_and_case_are_errors_too);
    RUN_TEST(parser_closers_that_belong_to_a_block_are_not_stray);
    RUN_TEST(parser_a_leading_semicolon_does_not_end_the_program);
    RUN_TEST(parser_empty_statements_in_the_middle_do_not_drop_the_rest);
    RUN_TEST(parser_stops_at_the_first_error_unless_asked_to_recover);
    RUN_TEST(parser_recovery_reports_every_independent_error);
    RUN_TEST(parser_recovery_first_diagnostic_is_the_one_fail_fast_reports);
    RUN_TEST(parser_recovery_invents_nothing_in_a_program_that_is_fine);
    RUN_TEST(parser_recovery_keeps_the_rest_of_a_block_after_a_bad_statement);
    RUN_TEST(parser_recovery_drops_a_whole_construct_whose_header_is_broken);
    RUN_TEST(parser_recovery_skips_constructs_opened_inside_the_skipped_statement);
    RUN_TEST(parser_recovery_still_reports_a_real_stray_closer_after_an_error);
    RUN_TEST(parser_recovery_parses_the_statements_after_a_stray_closer);
    RUN_TEST(parser_recovery_reports_lexer_errors_found_after_the_first_error);
    RUN_TEST(parser_recovery_reports_a_construct_that_is_never_closed_once);
    RUN_TEST(parser_recovery_is_bounded_and_ends);
    RUN_TEST(parser_recovery_terminates_on_garbage);
    RUN_TEST(parser_recovery_does_not_report_a_block_end_token_in_an_expression_twice);
    RUN_TEST(parser_recovery_skips_a_closer_the_open_construct_does_not_accept);
    RUN_TEST(parser_recovery_skips_constructs_opened_inside_the_skipped_statement_in_a_block);
    RUN_TEST(parser_recovery_reports_one_error_per_position);
    RUN_TEST(parser_recovery_reports_only_the_chained_string_errors_once);
    return TEST_REPORT();
}
