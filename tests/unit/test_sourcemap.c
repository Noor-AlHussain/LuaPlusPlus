/*
** test_sourcemap.c — unit tests for src/transpiler2/codegen/sourcemap.c
**
** These test the source-map module directly, independent of the full
** transpile pipeline or the CLI's error-reporting plumbing in
** main_luajit.c. See tests/golden/cases/20_sourcemap_error_line.lpp
** for an end-to-end test that exercises the full chain (parse ->
** transpile -> LuaJIT runtime error -> translated error message).
**
** Context: srcmap_record()/srcmap_lookup()/srcmap_translate_error()
** existed and were fully implemented before Part 19, but were never
** actually called from main_luajit.c — every runtime error reported
** a line number inside the *generated* Lua (which includes ~170
** lines of runtime preamble ahead of the user's own code) rather
** than the original .lpp line. That gap, not this module's logic,
** was the actual bug; these tests cover the module itself.
*/
#include "test_framework.h"
#include "transpiler2/codegen/sourcemap.h"
#include <stdlib.h>

TEST(sourcemap_lookup_returns_recorded_line) {
    SourceMap *sm = srcmap_create("test.lpp");
    srcmap_record(sm, 42, 7, 3);

    int lpp_line = 0, lpp_col = 0;
    int found = srcmap_lookup(sm, 42, &lpp_line, &lpp_col);

    ASSERT_TRUE(found);
    ASSERT_EQ_INT(lpp_line, 7);
    ASSERT_EQ_INT(lpp_col, 3);
    srcmap_destroy(sm);
}

TEST(sourcemap_lookup_unrecorded_line_returns_not_found) {
    SourceMap *sm = srcmap_create("test.lpp");
    srcmap_record(sm, 10, 1, 1);

    int lpp_line = 0, lpp_col = 0;
    int found = srcmap_lookup(sm, 999, &lpp_line, &lpp_col);

    ASSERT_FALSE(found);
    srcmap_destroy(sm);
}

TEST(sourcemap_grows_capacity_for_large_line_numbers) {
    /* The map starts with a fixed initial capacity (512 in the
    ** current implementation) and must transparently grow — a
    ** generated-Lua line number well past that (e.g. from a large
    ** stdlib file with a big runtime preamble) must not be silently
    ** dropped or crash. */
    SourceMap *sm = srcmap_create("big.lpp");
    srcmap_record(sm, 5000, 200, 1);

    int lpp_line = 0;
    int found = srcmap_lookup(sm, 5000, &lpp_line, NULL);

    ASSERT_TRUE(found);
    ASSERT_EQ_INT(lpp_line, 200);
    srcmap_destroy(sm);
}

TEST(sourcemap_translate_error_rewrites_line_and_source_name) {
    SourceMap *sm = srcmap_create("game.lpp");
    /* Simulate: user's "return undefinedVar + 1" on .lpp line 2
    ** ended up on generated-Lua line 172 after the runtime preamble. */
    srcmap_record(sm, 172, 2, 10);

    char *translated = srcmap_translate_error(sm,
        "lua++:172: attempt to perform arithmetic on global 'undefinedVar' (a nil value)");

    ASSERT_NOT_NULL(translated);
    ASSERT_STR_CONTAINS(translated, "game.lpp:2:");
    ASSERT_STR_CONTAINS(translated, "undefinedVar");
    ASSERT_TRUE(strstr(translated, ":172:") == NULL);

    free(translated);
    srcmap_destroy(sm);
}

TEST(sourcemap_translate_error_falls_back_when_line_unmapped) {
    /* If the reported Lua line has no recorded mapping (e.g. it's
    ** inside the runtime preamble itself, not user code), translation
    ** should fall back to the original, unmodified error rather than
    ** fabricate a misleading .lpp line number. */
    SourceMap *sm = srcmap_create("game.lpp");
    /* Nothing recorded for line 5 */

    char *translated = srcmap_translate_error(sm,
        "lua++:5: some internal preamble error");

    ASSERT_NOT_NULL(translated);
    ASSERT_STR_CONTAINS(translated, "lua++:5:");
    free(translated);
    srcmap_destroy(sm);
}

TEST(sourcemap_translate_error_handles_null_map_gracefully) {
    /* When no source map exists at all (e.g. srcmap creation failed,
    ** or the caller never built one) translation must not crash —
    ** callers like report_lua_error() in main_luajit.c rely on this
    ** to safely fall back to the raw LuaJIT message. */
    char *translated = srcmap_translate_error(NULL, "some error");
    ASSERT_NULL(translated);
}

int main(void) {
    printf("=== Source map unit tests ===\n");
    RUN_TEST(sourcemap_lookup_returns_recorded_line);
    RUN_TEST(sourcemap_lookup_unrecorded_line_returns_not_found);
    RUN_TEST(sourcemap_grows_capacity_for_large_line_numbers);
    RUN_TEST(sourcemap_translate_error_rewrites_line_and_source_name);
    RUN_TEST(sourcemap_translate_error_falls_back_when_line_unmapped);
    RUN_TEST(sourcemap_translate_error_handles_null_map_gracefully);
    return TEST_REPORT();
}
