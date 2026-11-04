/*
** test_lexer.c — unit tests for src/lexer/lexer.c
**
** These exercise the lexer directly (no parser involved) to pin down
** tokenization behavior: keyword case-insensitivity, number/string
** literals, f-strings, and the multi-character operators that are
** easy to get wrong (?., ??, |>, +=, ==, etc).
*/
#include "test_framework.h"
#include <stdlib.h>
#include "lexer/lexer.h"

TEST(lexer_tokenizes_integer) {
    Lexer *lx = lexer_new("42");
    Token *t  = lexer_next(lx);
    ASSERT_EQ_INT(t->type, TK_NUMBER);
    ASSERT_STR_EQ(t->value, "42");
    lexer_free(lx);
}

TEST(lexer_tokenizes_float) {
    Lexer *lx = lexer_new("3.14159");
    Token *t  = lexer_next(lx);
    ASSERT_EQ_INT(t->type, TK_NUMBER);
    ASSERT_STR_EQ(t->value, "3.14159");
    lexer_free(lx);
}

TEST(lexer_tokenizes_string) {
    Lexer *lx = lexer_new("\"hello world\"");
    Token *t  = lexer_next(lx);
    ASSERT_EQ_INT(t->type, TK_STRING);
    ASSERT_STR_EQ(t->value, "hello world");
    lexer_free(lx);
}

TEST(lexer_tokenizes_fstring) {
    Lexer *lx = lexer_new("f\"hi {name}\"");
    Token *t  = lexer_next(lx);
    ASSERT_EQ_INT(t->type, TK_FSTRING);
    lexer_free(lx);
}

TEST(lexer_keywords_are_case_insensitive) {
    const char *variants[] = {"class", "Class", "CLASS", "ClAsS"};
    for (int i = 0; i < 4; i++) {
        Lexer *lx = lexer_new(variants[i]);
        Token *t  = lexer_next(lx);
        ASSERT_EQ_INT(t->type, TK_CLASS);
        lexer_free(lx);
    }
}

TEST(lexer_tokenizes_identifier) {
    Lexer *lx = lexer_new("playerHealth");
    Token *t  = lexer_next(lx);
    ASSERT_EQ_INT(t->type, TK_NAME);
    ASSERT_STR_EQ(t->value, "playerHealth");
    lexer_free(lx);
}

TEST(lexer_tokenizes_safe_navigation) {
    Lexer *lx = lexer_new("a?.b");
    Token *t1 = lexer_next(lx); /* a */
    Token *t2 = lexer_next(lx); /* ?. */
    ASSERT_EQ_INT(t1->type, TK_NAME);
    ASSERT_EQ_INT(t2->type, TK_SAFE_NAV);
    lexer_free(lx);
}

TEST(lexer_tokenizes_null_coalesce) {
    Lexer *lx = lexer_new("a ?? b");
    lexer_next(lx); /* a */
    Token *t2 = lexer_next(lx); /* ?? */
    ASSERT_EQ_INT(t2->type, TK_NULL_COAL);
    lexer_free(lx);
}

TEST(lexer_distinguishes_question_from_null_coalesce) {
    /* Single '?' must NOT be mis-lexed as '??' */
    Lexer *lx = lexer_new("a ? b : c");
    lexer_next(lx); /* a */
    Token *t2 = lexer_next(lx); /* ? */
    ASSERT_EQ_INT(t2->type, TK_QUESTION);
    lexer_free(lx);
}

TEST(lexer_tokenizes_pipeline_operator) {
    Lexer *lx = lexer_new("x |> f");
    lexer_next(lx); /* x */
    Token *t2 = lexer_next(lx); /* |> */
    ASSERT_EQ_INT(t2->type, TK_PIPE);
    lexer_free(lx);
}

TEST(lexer_tokenizes_compound_assign) {
    Lexer *lx = lexer_new("+=");
    Token *t = lexer_next(lx);
    ASSERT_STR_EQ(t->value, "+=");
    lexer_free(lx);
}

TEST(lexer_tokenizes_not_equal) {
    Lexer *lx = lexer_new("a != b");
    lexer_next(lx);
    Token *t2 = lexer_next(lx);
    ASSERT_STR_EQ(t2->value, "!=");
    lexer_free(lx);
}

TEST(lexer_reports_eof) {
    Lexer *lx = lexer_new("");
    Token *t  = lexer_next(lx);
    ASSERT_EQ_INT(t->type, TK_EOF);
    lexer_free(lx);
}

TEST(lexer_tracks_line_numbers) {
    Lexer *lx = lexer_new("a\nb\nc");
    Token *t1 = lexer_next(lx);
    Token *t2 = lexer_next(lx);
    Token *t3 = lexer_next(lx);
    ASSERT_EQ_INT(t1->line, 1);
    ASSERT_EQ_INT(t2->line, 2);
    ASSERT_EQ_INT(t3->line, 3);
    lexer_free(lx);
}

TEST(lexer_peek_does_not_consume) {
    Lexer *lx = lexer_new("hello world");
    Token *peeked = lexer_peek(lx);
    Token *next   = lexer_next(lx);
    ASSERT_STR_EQ(peeked->value, "hello");
    ASSERT_STR_EQ(next->value, "hello");
    lexer_free(lx);
}

TEST(lexer_reserved_word_repeat_is_tokenized) {
    /* 'repeat' must tokenize as TK_REPEAT — the parser layer is
    ** responsible for allowing it as an identifier in contexts like
    ** parameter names; the lexer itself must stay unambiguous. */
    Lexer *lx = lexer_new("repeat");
    Token *t = lexer_next(lx);
    ASSERT_EQ_INT(t->type, TK_REPEAT);
    lexer_free(lx);
}

/* ---- Part 24: Token.space_before ---------------------------------------
** The parser tells a method-call ':' (`obj:m()`) from a ternary's ':'
** (`c ? a : m`) by whitespace, so the flag has to be exactly right:
** set by a space, a newline or a comment, clear for touching tokens, and
** unchanged by lexer_peek(). */
TEST(lexer_space_before_is_clear_for_touching_tokens) {
    Lexer *lx = lexer_new("a:b");
    Token *a = lexer_next(lx);
    Token *c = lexer_next(lx);
    Token *b = lexer_next(lx);
    ASSERT_EQ_INT(c->type, TK_COLON);
    ASSERT_EQ_INT(a->space_before, 0);   /* first token of the input */
    ASSERT_EQ_INT(c->space_before, 0);
    ASSERT_EQ_INT(b->space_before, 0);
    token_free(a); token_free(c); token_free(b);
    lexer_free(lx);
}

TEST(lexer_space_before_is_set_by_spaces_on_either_side) {
    Lexer *lx = lexer_new("a : b");
    Token *a = lexer_next(lx), *c = lexer_next(lx), *b = lexer_next(lx);
    ASSERT_EQ_INT(a->space_before, 0);
    ASSERT_EQ_INT(c->space_before, 1);
    ASSERT_EQ_INT(b->space_before, 1);
    token_free(a); token_free(c); token_free(b);
    lexer_free(lx);

    lx = lexer_new("a: b");                       /* space after only */
    a = lexer_next(lx); c = lexer_next(lx); b = lexer_next(lx);
    ASSERT_EQ_INT(c->space_before, 0);
    ASSERT_EQ_INT(b->space_before, 1);
    token_free(a); token_free(c); token_free(b);
    lexer_free(lx);

    lx = lexer_new("a :b");                       /* space before only */
    a = lexer_next(lx); c = lexer_next(lx); b = lexer_next(lx);
    ASSERT_EQ_INT(c->space_before, 1);
    ASSERT_EQ_INT(b->space_before, 0);
    token_free(a); token_free(c); token_free(b);
    lexer_free(lx);
}

TEST(lexer_space_before_counts_newlines_and_comments_as_space) {
    Lexer *lx = lexer_new("a\n:b");                /* leading-colon chain */
    Token *a = lexer_next(lx), *c = lexer_next(lx), *b = lexer_next(lx);
    ASSERT_EQ_INT(c->space_before, 1);
    ASSERT_EQ_INT(b->space_before, 0);
    token_free(a); token_free(c); token_free(b);
    lexer_free(lx);

    lx = lexer_new("a:\nb");                       /* newline after the colon */
    a = lexer_next(lx); c = lexer_next(lx); b = lexer_next(lx);
    ASSERT_EQ_INT(c->space_before, 0);
    ASSERT_EQ_INT(b->space_before, 1);
    token_free(a); token_free(c); token_free(b);
    lexer_free(lx);

    lx = lexer_new("a--[[x]]:b");                  /* a comment is whitespace too */
    a = lexer_next(lx); c = lexer_next(lx); b = lexer_next(lx);
    ASSERT_EQ_INT(c->type, TK_COLON);
    ASSERT_EQ_INT(c->space_before, 1);
    token_free(a); token_free(c); token_free(b);
    lexer_free(lx);

    lx = lexer_new("  a");                         /* leading whitespace */
    a = lexer_next(lx);
    ASSERT_EQ_INT(a->space_before, 1);
    token_free(a);
    lexer_free(lx);
}

TEST(lexer_space_before_survives_peek) {
    Lexer *lx = lexer_new("a :b");
    Token *a  = lexer_next(lx);
    Token *pk = lexer_peek(lx);                    /* the ':' */
    ASSERT_EQ_INT(pk->type, TK_COLON);
    ASSERT_EQ_INT(pk->space_before, 1);
    Token *c  = lexer_next(lx);                    /* same token, now consumed */
    ASSERT_EQ_INT(c->space_before, 1);
    Token *b  = lexer_next(lx);
    ASSERT_EQ_INT(b->space_before, 0);
    token_free(a); token_free(c); token_free(b);
    lexer_free(lx);
}

/* ====================================================================
   Part 25 / L0.0 -- byte-level hardening of the lexer.
   Every test pins a bug found by feeding the lexer hostile bytes.
   ==================================================================== */

/* "<prefix><n x fill><suffix>" on the heap */
static char *lx_build(const char *prefix, char fill, int n, const char *suffix) {
    size_t pl = strlen(prefix), sl = strlen(suffix);
    char *s = (char *)malloc(pl + (size_t)n + sl + 1);
    memcpy(s, prefix, pl);
    memset(s + pl, fill, (size_t)n);
    memcpy(s + pl + n, suffix, sl + 1);
    return s;
}

/* lex to EOF; returns how many tokens came before it */
static int lx_drain(Lexer *lx) {
    int n = 0;
    Token *t;
    while ((t = lexer_next(lx)) != NULL) {
        int eof = (t->type == TK_EOF);
        token_free(t);
        if (eof) break;
        n++;
    }
    return n;
}

TEST(lexer_string_at_the_limit_is_kept_whole) {
    char *src = lx_build("\"", 'a', LEXER_MAX_STRING, "\"");
    Lexer *lx = lexer_new(src);
    Token *t  = lexer_next(lx);
    ASSERT_EQ_INT(t->type, TK_STRING);
    ASSERT_EQ_INT((int)strlen(t->value), LEXER_MAX_STRING);
    ASSERT_FALSE(lexer_has_error(lx));
    token_free(t); lexer_free(lx); free(src);
}

TEST(lexer_string_over_the_limit_is_an_error_not_a_silent_cut) {
    char *src = lx_build("\"", 'a', LEXER_MAX_STRING + 1, "\"");
    Lexer *lx = lexer_new(src);
    ASSERT_EQ_INT(lx_drain(lx), 1);              /* one STRING, nothing after it */
    ASSERT_TRUE(lexer_has_error(lx));
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "too long");
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "512 bytes");
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "Line 1:1");   /* start of the literal */
    lexer_free(lx); free(src);
}

TEST(lexer_long_string_never_resumes_lexing_inside_the_literal) {
    /* It used to cut the literal near 4090 bytes and lex the rest as CODE,
    ** so ;PRINT("...") inside a string ran as a statement. */
    char *src = lx_build("'", 'A', 4090, ";PRINT(\"INJECTED\");--'");
    Lexer *lx = lexer_new(src);
    ASSERT_EQ_INT(lx_drain(lx), 1);
    ASSERT_TRUE(lexer_has_error(lx));
    lexer_free(lx); free(src);
}

TEST(lexer_long_bracket_string_is_consumed_to_its_end) {
    char *src = lx_build("[[", 'b', 9000, "]] PRINT(1)");
    Lexer *lx = lexer_new(src);
    ASSERT_EQ_INT(lx_drain(lx), 5);              /* STRING PRINT ( 1 ) */
    ASSERT_TRUE(lexer_has_error(lx));
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "too long");
    lexer_free(lx); free(src);
}

TEST(lexer_overlong_fstring_is_an_error) {
    char *src = lx_build("f\"", 'c', 600, "\"");
    Lexer *lx = lexer_new(src);
    ASSERT_EQ_INT(lx_drain(lx), 1);
    ASSERT_TRUE(lexer_has_error(lx));
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "too long");
    lexer_free(lx); free(src);
}

TEST(lexer_name_at_the_limit_is_fine) {
    char *src = lx_build("", 'x', LEXER_MAX_NAME, "");
    Lexer *lx = lexer_new(src);
    ASSERT_EQ_INT(lx_drain(lx), 1);
    ASSERT_FALSE(lexer_has_error(lx));
    lexer_free(lx); free(src);
}

TEST(lexer_long_name_is_an_error_not_a_split) {
    char *src = lx_build("", 'x', LEXER_MAX_NAME + 90, "");
    Lexer *lx = lexer_new(src);
    ASSERT_EQ_INT(lx_drain(lx), 1);              /* it used to split into two names */
    ASSERT_TRUE(lexer_has_error(lx));
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "identifier too long");
    lexer_free(lx); free(src);
}

TEST(lexer_number_at_the_limit_is_fine) {
    char *src = lx_build("", '7', LEXER_MAX_NUMBER, "");
    Lexer *lx = lexer_new(src);
    ASSERT_EQ_INT(lx_drain(lx), 1);
    ASSERT_FALSE(lexer_has_error(lx));
    lexer_free(lx); free(src);
}

TEST(lexer_overlong_numbers_are_errors_and_cannot_overflow_the_buffer) {
    /* decimal, hex, binary, fraction, exponent: all wrote into an unchecked
    ** char buf[256] on the stack. (The sanitizer sweep turns an overflow
    ** here into a hard failure.) */
    char *srcs[5];
    srcs[0] = lx_build("",   '9', 400, "");
    srcs[1] = lx_build("0x", 'f', 400, "");
    srcs[2] = lx_build("0b", '1', 400, "");
    srcs[3] = lx_build("1.", '7', 400, "");
    srcs[4] = lx_build("1e", '5', 400, "");
    for (int i = 0; i < 5; i++) {
        Lexer *lx = lexer_new(srcs[i]);
        ASSERT_EQ_INT(lx_drain(lx), 1);
        ASSERT_TRUE(lexer_has_error(lx));
        ASSERT_STR_CONTAINS(lexer_get_error(lx), "number literal too long");
        lexer_free(lx); free(srcs[i]);
    }
}

TEST(lexer_unterminated_string_is_an_error) {
    Lexer *lx = lexer_new("PRINT(\"abc");
    lx_drain(lx);
    ASSERT_TRUE(lexer_has_error(lx));
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "unterminated string");
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "Line 1:7");
    lexer_free(lx);
}

TEST(lexer_unterminated_bracket_string_is_an_error) {
    Lexer *lx = lexer_new("var s = [[abc");
    lx_drain(lx);
    ASSERT_TRUE(lexer_has_error(lx));
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "unterminated string");
    lexer_free(lx);
}

TEST(lexer_backslash_at_end_of_input_is_unterminated) {
    Lexer *lx = lexer_new("\"abc\\");
    lx_drain(lx);
    ASSERT_TRUE(lexer_has_error(lx));
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "unterminated string");
    lexer_free(lx);
}

TEST(lexer_nul_escape_is_an_error) {
    Lexer *lx = lexer_new("\"a\\0b\"");
    lx_drain(lx);
    ASSERT_TRUE(lexer_has_error(lx));
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "\\0 escape");
    lexer_free(lx);
}

TEST(lexer_skips_a_utf8_byte_order_mark) {
    Lexer *lx = lexer_new("\xEF\xBB\xBF" "var x");
    Token *t  = lexer_next(lx);
    ASSERT_EQ_INT(t->type, TK_VAR);
    ASSERT_EQ_INT(t->line, 1);
    ASSERT_EQ_INT(t->col, 1);
    ASSERT_FALSE(lexer_has_error(lx));
    token_free(t); lexer_free(lx);
}

TEST(lexer_flags_a_utf16_byte_order_mark) {
    Lexer *lx = lexer_new("\xFF\xFE" "x");
    lx_drain(lx);
    ASSERT_TRUE(lexer_has_error(lx));
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "UTF-16");
    lexer_free(lx);
}

TEST(lexer_check_bytes_rejects_a_nul_byte_and_says_where) {
    const char buf[] = "ab\ncd\0ef";             /* NUL at offset 5: line 2, column 3 */
    char why[256];
    ASSERT_EQ_INT(lexer_check_bytes(buf, sizeof buf - 1, why, sizeof why), -1);
    ASSERT_STR_CONTAINS(why, "line 2, column 3");
    ASSERT_STR_CONTAINS(why, "offset 5");
}

TEST(lexer_check_bytes_rejects_utf16_and_accepts_utf8) {
    char why[256];
    ASSERT_EQ_INT(lexer_check_bytes("\xFF\xFE" "a", 3, why, sizeof why), -1);
    ASSERT_STR_CONTAINS(why, "UTF-16");
    ASSERT_EQ_INT(lexer_check_bytes("\xEF\xBB\xBF" "PRINT(1)", 11, why, sizeof why), 0);
    ASSERT_EQ_INT(lexer_check_bytes("", 0, why, sizeof why), 0);
}

TEST(lexer_unexpected_byte_error_has_the_position_and_is_readable) {
    Lexer *lx = lexer_new("var x = 1\n\xC3\xA9");
    lx_drain(lx);
    ASSERT_TRUE(lexer_has_error(lx));
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "Line 2:1");
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "0xC3");
    lexer_free(lx);
}

TEST(lexer_first_error_wins) {
    Lexer *lx = lexer_new("\x01 \x02");
    lx_drain(lx);
    ASSERT_TRUE(lexer_has_error(lx));
    ASSERT_STR_CONTAINS(lexer_get_error(lx), "0x01");
    lexer_free(lx);
}


int main(void) {
    printf("=== Lexer unit tests ===\n");
    RUN_TEST(lexer_tokenizes_integer);
    RUN_TEST(lexer_tokenizes_float);
    RUN_TEST(lexer_tokenizes_string);
    RUN_TEST(lexer_tokenizes_fstring);
    RUN_TEST(lexer_keywords_are_case_insensitive);
    RUN_TEST(lexer_tokenizes_identifier);
    RUN_TEST(lexer_tokenizes_safe_navigation);
    RUN_TEST(lexer_tokenizes_null_coalesce);
    RUN_TEST(lexer_distinguishes_question_from_null_coalesce);
    RUN_TEST(lexer_tokenizes_pipeline_operator);
    RUN_TEST(lexer_tokenizes_compound_assign);
    RUN_TEST(lexer_tokenizes_not_equal);
    RUN_TEST(lexer_reports_eof);
    RUN_TEST(lexer_tracks_line_numbers);
    RUN_TEST(lexer_peek_does_not_consume);
    RUN_TEST(lexer_reserved_word_repeat_is_tokenized);
    /* Part 24: Token.space_before */
    RUN_TEST(lexer_space_before_is_clear_for_touching_tokens);
    RUN_TEST(lexer_space_before_is_set_by_spaces_on_either_side);
    RUN_TEST(lexer_space_before_counts_newlines_and_comments_as_space);
    RUN_TEST(lexer_space_before_survives_peek);
    /* Part 25 / L0.0: byte-level hardening */
    RUN_TEST(lexer_string_at_the_limit_is_kept_whole);
    RUN_TEST(lexer_string_over_the_limit_is_an_error_not_a_silent_cut);
    RUN_TEST(lexer_long_string_never_resumes_lexing_inside_the_literal);
    RUN_TEST(lexer_long_bracket_string_is_consumed_to_its_end);
    RUN_TEST(lexer_overlong_fstring_is_an_error);
    RUN_TEST(lexer_name_at_the_limit_is_fine);
    RUN_TEST(lexer_long_name_is_an_error_not_a_split);
    RUN_TEST(lexer_number_at_the_limit_is_fine);
    RUN_TEST(lexer_overlong_numbers_are_errors_and_cannot_overflow_the_buffer);
    RUN_TEST(lexer_unterminated_string_is_an_error);
    RUN_TEST(lexer_unterminated_bracket_string_is_an_error);
    RUN_TEST(lexer_backslash_at_end_of_input_is_unterminated);
    RUN_TEST(lexer_nul_escape_is_an_error);
    RUN_TEST(lexer_skips_a_utf8_byte_order_mark);
    RUN_TEST(lexer_flags_a_utf16_byte_order_mark);
    RUN_TEST(lexer_check_bytes_rejects_a_nul_byte_and_says_where);
    RUN_TEST(lexer_check_bytes_rejects_utf16_and_accepts_utf8);
    RUN_TEST(lexer_unexpected_byte_error_has_the_position_and_is_readable);
    RUN_TEST(lexer_first_error_wins);
    return TEST_REPORT();
}
