/*
** test_interpreter.c -- unit tests for src/interpreter/interpreter.c
**
** The tree-walk interpreter is kept for differential testing against
** transpiler2 (see docs/architecture.md), so it is an OPTIONAL CMake
** target (LUAPP_BUILD_LPPDB). That is why this file lives in
** tests/unit/interpreter/ rather than tests/unit/: tests/CMakeLists.txt
** globs unit/test_*.c and links every match against only the frontend
** and transpiler2 libraries, which would fail to link here. It is
** registered separately, and only when the interpreter target exists.
*/
#include "test_framework.h"
#include "interpreter/interpreter.h"

TEST(interpreter_unhandled_expression_kind_is_an_error_not_silent_nil) {
    /* Part 22 (-Wswitch-enum audit): eval_node()'s `default:` used to
    ** `return val_nil()` with no error, so ANY expression node kind
    ** the interpreter didn't handle evaluated to nil silently -- the
    ** same class of gap NODE_GOTO/NODE_LABEL fell into before Part 20.
    ** It now reports through interp_error().
    **
    ** (NodeType)9999 is deliberately not a real kind: unlike a genuine
    ** but currently-unhandled kind, it can never become handled later
    ** and turn this into a spurious failure. */
    Node *blk = node_new(NODE_BLOCK, 1, 1);
    Node *pr  = node_new(NODE_PRINT, 1, 1);
    pr->left  = node_new((NodeType)9999, 7, 1);
    blk->body = pr;

    Interp *it = interp_new();
    ASSERT_NOT_NULL(it);
    interp_exec(it, blk);

    ASSERT_TRUE(interp_has_error(it));
    ASSERT_STR_CONTAINS(interp_get_error(it), "unhandled expression kind");
    ASSERT_STR_CONTAINS(interp_get_error(it), "Line 7");
}

TEST(interpreter_handled_expression_does_not_set_an_error) {
    /* The control for the test above: a normal program must not trip
    ** the new error path. */
    Parser *p   = parser_new("var x = 1 + 2");
    Node   *ast = parser_parse(p);
    ASSERT_FALSE(parser_has_error(p));

    Interp *it = interp_new();
    ASSERT_NOT_NULL(it);
    interp_exec(it, ast);
    ASSERT_FALSE(interp_has_error(it));
}

int main(void) {
    printf("=== Interpreter unit tests ===\n");
    RUN_TEST(interpreter_unhandled_expression_kind_is_an_error_not_silent_nil);
    RUN_TEST(interpreter_handled_expression_does_not_set_an_error);
    return TEST_REPORT();
}
