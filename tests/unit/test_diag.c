/*
** test_diag.c -- unit tests for src/diag/diag.c and the data the lexer and
** parser now produce (Part 25 checkpoint 2 / lppdb L0.1).
**
** Four things are pinned here:
**   1. the library itself: offset math, the bounded sink (fail closed), the
**      legacy text renderer, the fix-it applier;
**   2. token spans and node spans (the invariants over every real file are
**      in tests/integration/run_spans.sh; these are the exact-value cases);
**   3. every lexer error and the first parser errors carry a stable code and
**      a byte span, and parser_get_error() text is unchanged;
**   4. fix-its are checked by ACTING on them: apply, re-lex, the error is gone.
*/
#include "test_framework.h"
#include "diag/diag.h"
#include "lexer/lexer.h"
#include "parser/parser.h"
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void lex_all(Lexer *l) {
    for (;;) {
        Token *t = lexer_next(l);
        int eof = (t->type == TK_EOF);
        token_free(t);
        if (eof) break;
    }
}

/* lex `src` to the end and hand back the lexer (caller frees) */
static Lexer *lex(const char *src) {
    Lexer *l = lexer_new(src);
    lex_all(l);
    return l;
}

/* ============================================================
   1. THE LIBRARY
   ============================================================ */

TEST(diag_span_from_offsets_counts_like_the_lexer) {
    LppSpan sp;
    lpp_span_from_offsets("ab\ncd\n", 6, 3, 5, &sp);
    ASSERT_EQ_INT(sp.off, 3);      ASSERT_EQ_INT(sp.end_off, 5);
    ASSERT_EQ_INT(sp.line, 2);     ASSERT_EQ_INT(sp.col, 1);
    ASSERT_EQ_INT(sp.end_line, 2); ASSERT_EQ_INT(sp.end_col, 3);

    /* out-of-range and inverted offsets are clamped, never read past len */
    lpp_span_from_offsets("ab", 2, 50, 10, &sp);
    ASSERT_EQ_INT(sp.off, 2);
    ASSERT_EQ_INT(sp.end_off, 2);
    ASSERT_EQ_INT(sp.line, 1);
    ASSERT_EQ_INT(sp.col, 3);
}

TEST(diag_offset_from_linecol_roundtrips) {
    const char *t = "ab\ncd\n";
    ASSERT_EQ_INT((int)lpp_offset_from_linecol(t, 6, 2, 2), 4);
    ASSERT_EQ_INT((int)lpp_offset_from_linecol(t, 6, 1, 3), 2);     /* the '\n' itself */
    ASSERT_EQ_INT((int)lpp_offset_from_linecol(t, 6, 9, 9), 6);     /* past the end -> len */
    for (size_t off = 0; off <= 6; off++) {                         /* every offset round-trips */
        LppSpan sp;
        lpp_span_from_offsets(t, 6, off, off, &sp);
        ASSERT_EQ_INT((int)lpp_offset_from_linecol(t, 6, sp.line, sp.col), (int)off);
    }
}

TEST(diag_code_strings_are_stable) {
    char b[12];
    lpp_code_str(LPP_E_STRING_TOO_LONG, b);   ASSERT_STR_EQ(b, "LPP0004");
    lpp_code_str(LPP_E_EXPECTED_ENUM_NAME, b); ASSERT_STR_EQ(b, "LPP1006");
    lpp_code_str(LPP_E_STRAY_CLOSER, b);       ASSERT_STR_EQ(b, "LPP1007");
    ASSERT_STR_EQ(lpp_code_title(LPP_E_STRAY_CLOSER), "Closes nothing");
}

TEST(every_diagnostic_code_keeps_its_number) {
    /* The rule ids are public: they appear in the human report, in JSON and in SARIF, and
    ** docs/getting-started.md promises they are never reused or renumbered. If this test
    ** fails a number moved: put it back and retire the old code instead. */
    static const struct { int code; int number; } frozen[] = {
        { LPP_E_UTF16, 1 },            { LPP_E_NUL_BYTE, 2 },          { LPP_E_UNTERMINATED_STRING, 3 },
        { LPP_E_STRING_TOO_LONG, 4 },  { LPP_E_NUL_ESCAPE, 5 },        { LPP_E_NUMBER_TOO_LONG, 6 },
        { LPP_E_NAME_TOO_LONG, 7 },    { LPP_E_UNEXPECTED_CHAR, 8 },
        { LPP_E_EXPECTED_TOKEN, 1001 },{ LPP_E_UNEXPECTED_COLON, 1002 }, { LPP_E_EXPECTED_EXPR, 1003 },
        { LPP_E_METHOD_NEEDS_PAREN, 1004 }, { LPP_E_EXPECTED_VAR_NAME, 1005 },
        { LPP_E_EXPECTED_ENUM_NAME, 1006 }, { LPP_E_STRAY_CLOSER, 1007 },
    };
    char b[12], want[12];
    for (size_t i = 0; i < sizeof frozen / sizeof frozen[0]; i++) {
        ASSERT_TRUE(frozen[i].code == frozen[i].number);
        snprintf(want, sizeof want, "LPP%04d", frozen[i].number);
        lpp_code_str(frozen[i].code, b);
        ASSERT_STR_EQ(b, want);
        ASSERT_TRUE(lpp_code_title(frozen[i].code)[0] != '\0');
    }
}

TEST(sink_is_bounded_and_counts_every_drop) {
    /* A hostile file must not turn error reporting into a memory sink:
    ** a million diagnostics keep 64 and count the rest exactly. */
    LppSink *s = lpp_sink_new(64);
    ASSERT_NOT_NULL(s);
    LppDiag d;
    lpp_diag_init(&d, LPP_E_UNEXPECTED_CHAR, LPP_SEV_ERROR, LPP_LVL_TOKENS);
    int kept = 0;
    for (int i = 0; i < 1000000; i++) kept += lpp_sink_emit(s, &d);
    ASSERT_EQ_INT(kept, 64);
    ASSERT_EQ_INT((int)lpp_sink_count(s), 64);
    ASSERT_EQ_INT((int)lpp_sink_dropped(s), 1000000 - 64);
    ASSERT_EQ_INT((int)lpp_sink_errors(s), 1000000);
    lpp_sink_free(s);
}

TEST(sink_capacity_is_clamped) {
    LppSink *a = lpp_sink_new(0);                     /* at least one */
    LppDiag d;
    lpp_diag_init(&d, 1, LPP_SEV_ERROR, LPP_LVL_BYTES);
    lpp_sink_emit(a, &d);
    lpp_sink_emit(a, &d);
    ASSERT_EQ_INT((int)lpp_sink_count(a), 1);
    ASSERT_EQ_INT((int)lpp_sink_dropped(a), 1);
    lpp_sink_free(a);

    LppSink *b = lpp_sink_new((size_t)1 << 30);        /* never above the hard ceiling */
    for (int i = 0; i < 2000; i++) lpp_sink_emit(b, &d);
    ASSERT_EQ_INT((int)lpp_sink_count(b), LPP_SINK_HARD_MAX);
    ASSERT_EQ_INT((int)lpp_sink_dropped(b), 2000 - LPP_SINK_HARD_MAX);
    lpp_sink_free(b);
}

TEST(sink_keeps_order_and_only_errors_count_as_errors) {
    LppSink *s = lpp_sink_new(8);
    LppDiag d;
    lpp_diag_init(&d, 11, LPP_SEV_ERROR,   LPP_LVL_AST); lpp_sink_emit(s, &d);
    lpp_diag_init(&d, 22, LPP_SEV_WARNING, LPP_LVL_AST); lpp_sink_emit(s, &d);
    lpp_diag_init(&d, 33, LPP_SEV_NOTE,    LPP_LVL_AST); lpp_sink_emit(s, &d);
    ASSERT_EQ_INT((int)lpp_sink_count(s), 3);
    ASSERT_EQ_INT((int)lpp_sink_errors(s), 1);
    ASSERT_EQ_INT(lpp_sink_at(s, 0)->code, 11);
    ASSERT_EQ_INT(lpp_sink_at(s, 2)->code, 33);
    ASSERT_NULL(lpp_sink_at(s, 3));
    lpp_sink_clear(s);
    ASSERT_EQ_INT((int)lpp_sink_count(s), 0);
    ASSERT_EQ_INT((int)lpp_sink_errors(s), 0);
    lpp_sink_free(s);
}

TEST(legacy_render_is_the_historical_text) {
    LppDiag d;
    lpp_diag_init(&d, LPP_E_EXPECTED_TOKEN, LPP_SEV_ERROR, LPP_LVL_AST);
    lpp_diag_set_msg(&d, "expected 'end' (got 'foo')");
    d.span.line = 2;
    d.span.col  = 7;
    char out[512];
    lpp_diag_render_legacy(&d, "var a = 1\nvar b foo\n", out, sizeof out);
    ASSERT_STR_EQ(out, "Parse Error [Line 2:7]: expected 'end' (got 'foo')\n"
                       "  var b foo\n"
                       "        ^");

    lpp_diag_init(&d, LPP_E_NONE, LPP_SEV_ERROR, LPP_LVL_TOKENS);
    lpp_diag_set_msg(&d, "boom");
    d.span.line = 1;
    d.span.col  = 1;
    lpp_diag_render_legacy(&d, "x", out, sizeof out);
    ASSERT_STR_EQ(out, "Lexer Error [Line 1:1]: boom\n  x\n  ^");

    lpp_diag_render_legacy(&d, NULL, out, sizeof out);               /* no source: just the head */
    ASSERT_STR_EQ(out, "Lexer Error [Line 1:1]: boom");
}

TEST(legacy_render_keeps_the_old_buffer_limits) {
    LppDiag d;
    lpp_diag_init(&d, LPP_E_EXPECTED_TOKEN, LPP_SEV_ERROR, LPP_LVL_AST);
    char big[400];
    memset(big, 'A', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    lpp_diag_set_msg(&d, "%s", big);
    d.span.line = 1;
    d.span.col  = 1;
    char out[512];
    lpp_diag_render_legacy(&d, NULL, out, sizeof out);
    ASSERT_EQ_INT((int)strlen(out), 255);       /* the parser's head was a 256-byte buffer */
}

TEST(fix_apply_handles_insert_delete_and_bad_input) {
    LppDiag d;
    lpp_diag_init(&d, 1, LPP_SEV_ERROR, LPP_LVL_BYTES);
    char out[64];
    ASSERT_TRUE(lpp_diag_apply_fix(&d, "abc", 3, out, sizeof out) == (size_t)-1);   /* no fix-it */

    d.has_fix = 1;
    lpp_span_from_offsets("abc", 3, 1, 1, &d.fix_span);                              /* insert */
    strcpy(d.fix_text, "XY");
    ASSERT_EQ_INT((int)lpp_diag_apply_fix(&d, "abc", 3, out, sizeof out), 5);
    ASSERT_STR_EQ(out, "aXYbc");

    lpp_span_from_offsets("abc", 3, 1, 2, &d.fix_span);                              /* delete */
    d.fix_text[0] = '\0';
    ASSERT_EQ_INT((int)lpp_diag_apply_fix(&d, "abc", 3, out, sizeof out), 2);
    ASSERT_STR_EQ(out, "ac");

    ASSERT_EQ_INT((int)lpp_diag_apply_fix(&d, "abc", 3, out, 2), 2);                 /* too small: truncated, NUL-ended, full length returned */
    ASSERT_STR_EQ(out, "a");

    d.fix_span.end_off = 99;                                                         /* out of range */
    ASSERT_TRUE(lpp_diag_apply_fix(&d, "abc", 3, out, sizeof out) == (size_t)-1);
}

/* ============================================================
   2. TOKEN AND NODE SPANS
   ============================================================ */

TEST(token_spans_are_byte_offsets_and_end_positions) {
    Lexer *l = lexer_new("ab  cd\n+");
    Token *t = lexer_next(l);
    ASSERT_EQ_INT(t->off, 0);  ASSERT_EQ_INT(t->end_off, 2);
    ASSERT_EQ_INT(t->line, 1); ASSERT_EQ_INT(t->end_line, 1); ASSERT_EQ_INT(t->end_col, 3);
    token_free(t);
    t = lexer_next(l);
    ASSERT_EQ_INT(t->off, 4);  ASSERT_EQ_INT(t->end_off, 6);  ASSERT_EQ_INT(t->end_col, 7);
    token_free(t);
    t = lexer_next(l);
    ASSERT_EQ_INT(t->off, 7);  ASSERT_EQ_INT(t->end_off, 8);
    ASSERT_EQ_INT(t->line, 2); ASSERT_EQ_INT(t->col, 1);
    ASSERT_EQ_INT(t->end_line, 2); ASSERT_EQ_INT(t->end_col, 2);
    token_free(t);
    t = lexer_next(l);                                  /* EOF is an empty span at the end */
    ASSERT_EQ_INT(t->type, TK_EOF);
    ASSERT_EQ_INT(t->off, 8);  ASSERT_EQ_INT(t->end_off, 8);
    token_free(t);
    lexer_free(l);
}

TEST(token_spans_peeked_token_keeps_its_own_span) {
    Lexer *l = lexer_new("aa bb");
    Token *pk = lexer_peek(l);
    ASSERT_EQ_INT(pk->off, 0);
    ASSERT_EQ_INT(pk->end_off, 2);
    Token *a = lexer_next(l);              /* the peeked token */
    Token *b = lexer_next(l);
    ASSERT_EQ_INT(a->off, 0);
    ASSERT_EQ_INT(b->off, 3);
    ASSERT_EQ_INT(b->end_off, 5);
    token_free(a); token_free(b);
    lexer_free(l);
}

TEST(token_spans_are_relative_to_the_text_after_a_bom) {
    Lexer *l = lexer_new("\xEF\xBB\xBF" "x = 1");
    ASSERT_EQ_INT(l->bom_len, 3);
    Token *t = lexer_next(l);
    ASSERT_EQ_INT(t->off, 0);
    ASSERT_EQ_INT(t->end_off, 1);
    ASSERT_EQ_INT(t->col, 1);
    token_free(t);
    lexer_free(l);
}

static Node *first_stmt(Parser *p) {
    Node *blk = parser_parse(p);
    return blk ? blk->body : NULL;
}

TEST(node_span_of_a_binary_starts_at_its_left_operand) {
    Parser *p = parser_new("var x = a + b * c");
    Node *decl = first_stmt(p);
    ASSERT_FALSE(parser_has_error(p));
    ASSERT_EQ_INT(decl->off, 0);   ASSERT_EQ_INT(decl->end_off, 17);

    Node *plus = decl->left;
    ASSERT_STR_EQ(plus->op, "+");
    ASSERT_EQ_INT(plus->off, 8);   ASSERT_EQ_INT(plus->end_off, 17);
    ASSERT_EQ_INT(plus->col, 11);                         /* line/col still mark the operator */
    ASSERT_EQ_INT(plus->left->off, 8);   ASSERT_EQ_INT(plus->left->end_off, 9);

    Node *times = plus->right;
    ASSERT_STR_EQ(times->op, "*");
    ASSERT_EQ_INT(times->off, 12); ASSERT_EQ_INT(times->end_off, 17);
    ASSERT_EQ_INT(times->end_line, 1); ASSERT_EQ_INT(times->end_col, 18);
    parser_free(p);
}

TEST(node_span_starts_at_the_paren_of_a_parenthesised_operand) {
    /* `(a + b) * c` starts at the `(`, not at `a`: a span that begins inside a
    ** bracket pair still lexes, which is why run_spans.sh also checks that
    ** the brackets inside every span balance (S6). It found 314 such spans in
    ** the standard library before binary and postfix chains were fixed. */
    Parser *p = parser_new("var x = (a + b) * c");
    Node *decl = first_stmt(p);
    ASSERT_FALSE(parser_has_error(p));
    Node *times = decl->left;
    ASSERT_STR_EQ(times->op, "*");
    ASSERT_EQ_INT(times->off, 8);   ASSERT_EQ_INT(times->end_off, 19);     /* begins at the `(` */
    Node *plus = times->left;
    ASSERT_STR_EQ(plus->op, "+");
    ASSERT_EQ_INT(plus->off, 9);    ASSERT_EQ_INT(plus->end_off, 14);      /* the sum itself excludes its parens */
    parser_free(p);

    Parser *q = parser_new("var y = (a).b(1)");
    Node *call = first_stmt(q)->left;
    ASSERT_EQ_INT(call->off, 8);    ASSERT_EQ_INT(call->end_off, 16);      /* the chain begins at the `(` too */
    ASSERT_EQ_INT(call->left->off, 9);                                     /* the operand `a` itself excludes its parens */
    parser_free(q);

    Parser *r = parser_new("var z = (a).b");
    Node *fld = first_stmt(r)->left;                                       /* a plain field access, no call */
    ASSERT_EQ_INT(fld->type, NODE_FIELD);
    ASSERT_EQ_INT(fld->off, 8);     ASSERT_EQ_INT(fld->end_off, 13);
    parser_free(r);
}

TEST(node_span_of_a_call_includes_the_closing_paren) {
    Parser *p = parser_new("f(1, 2)\nvar y = 3\n");
    Node *call = first_stmt(p);
    ASSERT_FALSE(parser_has_error(p));
    ASSERT_EQ_INT(call->type, NODE_CALL);
    ASSERT_EQ_INT(call->off, 0);
    ASSERT_EQ_INT(call->end_off, 7);
    ASSERT_EQ_INT(call->end_col, 8);
    ASSERT_EQ_INT(call->next->off, 8);                    /* the next statement starts on line 2 */
    ASSERT_EQ_INT(call->next->line, 2);
    parser_free(p);
}

TEST(node_span_of_a_field_chain_starts_at_the_base) {
    Parser *p = parser_new("var v = a.b.c(1)");
    Node *decl = first_stmt(p);
    ASSERT_FALSE(parser_has_error(p));
    Node *call = decl->left;                              /* a.b.c(1) */
    ASSERT_EQ_INT(call->off, 8);   ASSERT_EQ_INT(call->end_off, 16);
    Node *field = call->left;                             /* a.b (the callee base) */
    ASSERT_EQ_INT(field->off, 8);
    ASSERT_TRUE(field->end_off <= call->end_off);
    parser_free(p);
}

TEST(node_span_empty_block_is_an_empty_span_where_it_would_start) {
    Parser *p = parser_new("if a then end");
    Node *n = first_stmt(p);
    ASSERT_FALSE(parser_has_error(p));
    Node *blk = n->body;
    ASSERT_EQ_INT(blk->type, NODE_BLOCK);
    ASSERT_EQ_INT(blk->off, 10);                          /* the `end` token */
    ASSERT_EQ_INT(blk->end_off, 10);
    ASSERT_EQ_INT(blk->end_line, 1);
    ASSERT_EQ_INT(n->off, 0);
    ASSERT_EQ_INT(n->end_off, 13);
    parser_free(p);
}

TEST(node_span_fstring_interpolations_carry_no_span_by_design) {
    Parser *p = parser_new("var s = f\"a{b}\"");
    Node *decl = first_stmt(p);
    ASSERT_FALSE(parser_has_error(p));
    Node *fs = decl->left;
    ASSERT_EQ_INT(fs->type, NODE_FSTRING);
    ASSERT_TRUE(fs->end_line > 0);                        /* the f-string itself has a span */
    int exprs = 0;
    for (FStringSegment *sg = fs->fsegs; sg; sg = sg->next) {
        if (!sg->is_expr) continue;
        exprs++;
        ASSERT_EQ_INT(sg->expr->end_line, 0);             /* parsed from a copy: no span, not a wrong one */
        ASSERT_EQ_INT(sg->expr->end_off, 0);
    }
    ASSERT_EQ_INT(exprs, 1);
    parser_free(p);
}

/* ============================================================
   3. EVERY LEXER ERROR CARRIES A STABLE CODE AND A BYTE SPAN
   ============================================================ */

TEST(lexer_unterminated_string_has_code_span_and_fix) {
    Lexer *l = lex("x = \"abc");
    const LppDiag *d = lexer_diag(l);
    ASSERT_NOT_NULL(d);
    ASSERT_EQ_INT(d->code, LPP_E_UNTERMINATED_STRING);
    ASSERT_EQ_INT(d->level, LPP_LVL_TOKENS);
    ASSERT_EQ_INT(d->span.off, 4);     ASSERT_EQ_INT(d->span.end_off, 8);
    ASSERT_EQ_INT(d->span.line, 1);    ASSERT_EQ_INT(d->span.col, 5);
    ASSERT_EQ_INT(d->span.end_line, 1); ASSERT_EQ_INT(d->span.end_col, 9);
    ASSERT_STR_CONTAINS(d->msg, "unterminated string literal");
    ASSERT_TRUE(d->has_fix);
    ASSERT_EQ_INT(d->fix_kind, LPP_FIX_MAYBE);
    ASSERT_STR_EQ(d->fix_text, "\"");
    ASSERT_EQ_INT(d->fix_span.off, 8);                    /* insert at the end of the line */
    ASSERT_EQ_INT(d->fix_span.end_off, 8);
    ASSERT_STR_CONTAINS(lexer_get_error(l), "Lexer Error [Line 1:5]");   /* legacy text unchanged */
    lexer_free(l);
}

TEST(lexer_fix_is_verified_by_acting_on_it) {
    /* Apply the fix-it, lex the result: the error must be gone. A fix-it
    ** that does not fix is worse than none. */
    const char *src = "x = \"abc";
    Lexer *l = lex(src);
    const LppDiag *d = lexer_diag(l);
    ASSERT_NOT_NULL(d);
    char out[64];
    size_t need = lpp_diag_apply_fix(d, src, strlen(src), out, sizeof out);
    ASSERT_EQ_INT((int)need, 9);
    ASSERT_STR_EQ(out, "x = \"abc\"");
    lexer_free(l);

    Lexer *l2 = lex(out);
    ASSERT_FALSE(lexer_has_error(l2));
    ASSERT_NULL(lexer_diag(l2));
    lexer_free(l2);

    /* a single-quoted string gets a single quote back */
    Lexer *l3 = lex("y = 'ab\nz = 1");
    const LppDiag *d3 = lexer_diag(l3);
    ASSERT_NOT_NULL(d3);
    ASSERT_STR_EQ(d3->fix_text, "'");
    ASSERT_EQ_INT(d3->fix_span.off, 7);                   /* end of line 1, before the '\n' */
    lexer_free(l3);
}

TEST(lexer_string_too_long_has_code_and_the_whole_literal_as_span) {
    char src[700];
    src[0] = '"';
    memset(src + 1, 'a', 600);
    src[601] = '"';
    src[602] = '\0';
    Lexer *l = lex(src);
    const LppDiag *d = lexer_diag(l);
    ASSERT_NOT_NULL(d);
    ASSERT_EQ_INT(d->code, LPP_E_STRING_TOO_LONG);
    ASSERT_EQ_INT(d->span.off, 0);
    ASSERT_EQ_INT(d->span.end_off, 602);
    ASSERT_FALSE(d->has_fix);
    lexer_free(l);
}

TEST(lexer_name_and_number_too_long_have_codes) {
    char src[700];
    memset(src, 'a', 600);
    src[600] = '\0';
    Lexer *l = lex(src);
    ASSERT_NOT_NULL(lexer_diag(l));
    ASSERT_EQ_INT(lexer_diag(l)->code, LPP_E_NAME_TOO_LONG);
    ASSERT_EQ_INT(lexer_diag(l)->span.end_off, 600);
    lexer_free(l);

    memset(src, '7', 300);
    src[300] = '\0';
    Lexer *n = lex(src);
    ASSERT_NOT_NULL(lexer_diag(n));
    ASSERT_EQ_INT(lexer_diag(n)->code, LPP_E_NUMBER_TOO_LONG);
    lexer_free(n);
}

TEST(lexer_nul_escape_unexpected_char_and_utf16_have_codes) {
    Lexer *a = lex("x = \"a\\0b\"");
    ASSERT_NOT_NULL(lexer_diag(a));
    ASSERT_EQ_INT(lexer_diag(a)->code, LPP_E_NUL_ESCAPE);
    lexer_free(a);

    Lexer *b = lex("x = 1 $ 2");
    ASSERT_NOT_NULL(lexer_diag(b));
    ASSERT_EQ_INT(lexer_diag(b)->code, LPP_E_UNEXPECTED_CHAR);
    ASSERT_EQ_INT(lexer_diag(b)->span.off, 6);
    ASSERT_EQ_INT(lexer_diag(b)->span.end_off, 7);        /* points at the offending byte */
    ASSERT_STR_CONTAINS(lexer_diag(b)->msg, "'$'");
    lexer_free(b);

    Lexer *c = lexer_new("\xFF\xFE" "x");
    ASSERT_NOT_NULL(lexer_diag(c));
    ASSERT_EQ_INT(lexer_diag(c)->code, LPP_E_UTF16);
    ASSERT_EQ_INT(lexer_diag(c)->span.off, 0);
    ASSERT_EQ_INT(lexer_diag(c)->span.end_off, 2);        /* the two BOM bytes */
    lexer_free(c);
}

TEST(lexer_first_error_wins_and_a_clean_source_has_no_diag) {
    Lexer *l = lex("$ \"abc");                            /* two errors; the first is the root cause */
    ASSERT_EQ_INT(lexer_diag(l)->code, LPP_E_UNEXPECTED_CHAR);
    lexer_free(l);
    Lexer *ok = lex("var x = 1");
    ASSERT_NULL(lexer_diag(ok));
    lexer_free(ok);
}

/* ============================================================
   4. THE BYTE CHECK, AS DATA
   ============================================================ */

TEST(check_bytes_nul_byte_is_data_with_a_deleting_fix) {
    const char buf[] = { 'v','a','r',' ','a', '\0', 'b' };
    LppDiag d;
    ASSERT_EQ_INT(lexer_check_bytes_diag(buf, sizeof buf, &d), -1);
    ASSERT_EQ_INT(d.code, LPP_E_NUL_BYTE);
    ASSERT_EQ_INT(d.level, LPP_LVL_BYTES);
    ASSERT_EQ_INT(d.span.off, 5);   ASSERT_EQ_INT(d.span.end_off, 6);
    ASSERT_EQ_INT(d.span.line, 1);  ASSERT_EQ_INT(d.span.col, 6);
    ASSERT_STR_CONTAINS(d.msg, "NUL byte at line 1, column 6 (offset 5)");

    char out[16];
    ASSERT_EQ_INT((int)lpp_diag_apply_fix(&d, buf, sizeof buf, out, sizeof out), 6);
    ASSERT_STR_EQ(out, "var ab");
    LppDiag again;
    ASSERT_EQ_INT(lexer_check_bytes_diag(out, strlen(out), &again), 0);   /* the fix clears the finding */

    char err[256];                                         /* the text API says the same thing */
    ASSERT_EQ_INT(lexer_check_bytes(buf, sizeof buf, err, sizeof err), -1);
    ASSERT_STR_EQ(err, d.msg);
}

TEST(check_bytes_utf16_is_data_and_clean_input_passes) {
    const char u16[] = { (char)0xFF, (char)0xFE, 'a', '\0' };
    LppDiag d;
    ASSERT_EQ_INT(lexer_check_bytes_diag(u16, 4, &d), -1);
    ASSERT_EQ_INT(d.code, LPP_E_UTF16);
    ASSERT_EQ_INT(d.span.end_off, 2);
    ASSERT_STR_CONTAINS(d.msg, "FF FE");
    ASSERT_EQ_INT(lexer_check_bytes_diag("var x = 1\n", 10, &d), 0);
    char err[64];
    ASSERT_EQ_INT(lexer_check_bytes("var x = 1\n", 10, err, sizeof err), 0);
}

/* ============================================================
   5. PARSER ERRORS ARE DATA TOO
   ============================================================ */

TEST(parser_error_is_a_diagnostic_with_code_and_token_span) {
    Parser *p = parser_new("var = 5\n");
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    const LppSink *s = parser_diags(p);
    ASSERT_NOT_NULL(s);
    ASSERT_EQ_INT((int)lpp_sink_count(s), 1);
    const LppDiag *d = lpp_sink_at(s, 0);
    ASSERT_EQ_INT(d->code, LPP_E_EXPECTED_VAR_NAME);
    ASSERT_EQ_INT(d->level, LPP_LVL_AST);
    ASSERT_EQ_INT(d->severity, LPP_SEV_ERROR);
    ASSERT_EQ_INT(d->span.off, 4);  ASSERT_EQ_INT(d->span.end_off, 5);   /* the offending `=` */
    ASSERT_EQ_INT(d->span.line, 1); ASSERT_EQ_INT(d->span.col, 5);
    ASSERT_EQ_INT(d->span.end_col, 6);
    ASSERT_STR_CONTAINS(d->msg, "expected variable name (got '=')");
    ASSERT_STR_CONTAINS(parser_get_error(p), "Parse Error [Line 1:5]: expected variable name (got '=')");
    parser_free(p);
}

TEST(parser_error_text_is_exactly_the_renderer_output) {
    /* parser_get_error() is a cache of lpp_diag_render_legacy() on the first
    ** diagnostic: same bytes, so nothing that parsed that text can notice. */
    const char *src = "var x = 1 +\nvar y = 2";
    Parser *p = parser_new(src);
    parser_parse(p);
    const LppDiag *d = lpp_sink_at(parser_diags(p), 0);
    ASSERT_NOT_NULL(d);
    char out[512];
    lpp_diag_render_legacy(d, src, out, sizeof out);
    ASSERT_STR_EQ(parser_get_error(p), out);
    ASSERT_EQ_INT(d->code, LPP_E_EXPECTED_EXPR);
    parser_free(p);
}

TEST(parser_forwards_a_lexer_diagnostic_whole) {
    Parser *p = parser_new("x = \"abc");
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    const LppDiag *d = lpp_sink_at(parser_diags(p), 0);
    ASSERT_NOT_NULL(d);
    ASSERT_EQ_INT(d->code, LPP_E_UNTERMINATED_STRING);
    ASSERT_EQ_INT(d->level, LPP_LVL_TOKENS);
    ASSERT_TRUE(d->has_fix);                              /* the fix-it survives the trip */
    ASSERT_STR_CONTAINS(parser_get_error(p), "Lexer Error [Line 1:5]");
    parser_free(p);
}

TEST(parser_with_no_error_has_no_sink) {
    Parser *p = parser_new("var x = 1");
    parser_parse(p);
    ASSERT_FALSE(parser_has_error(p));
    ASSERT_NULL(parser_diags(p));
    parser_free(p);
}

/* ============================================================
   6. A MISSING CLOSER NAMES THE CONSTRUCT THAT WAS NEVER CLOSED
   ============================================================ */

TEST(related_span_names_the_construct_that_was_never_closed) {
    Parser *p = parser_new("var a = 1\nif a then\n  PRINT(a)\n");
    parser_parse(p);
    const LppDiag *d = lpp_sink_at(parser_diags(p), 0);
    ASSERT_NOT_NULL(d);
    ASSERT_EQ_INT(d->code, LPP_E_EXPECTED_TOKEN);
    ASSERT_STR_CONTAINS(d->msg, "expected 'end'");
    ASSERT_TRUE(d->has_related);
    ASSERT_EQ_INT(d->related_span.line, 2);      ASSERT_EQ_INT(d->related_span.col, 1);
    ASSERT_EQ_INT(d->related_span.off, 10);      ASSERT_EQ_INT(d->related_span.end_off, 12);   /* the `if` token */
    ASSERT_STR_CONTAINS(d->related, "never closed");
    ASSERT_TRUE(d->span.line > 2);               /* the primary location is still the end of the file */
    /* and the historical text did not change: it never showed the related span */
    ASSERT_TRUE(strstr(parser_get_error(p), "never closed") == NULL);
    parser_free(p);
}

TEST(related_span_is_the_innermost_unclosed_construct) {
    Parser *p = parser_new("if x then\n  while y do\n    PRINT(1)\n");
    parser_parse(p);
    const LppDiag *d = lpp_sink_at(parser_diags(p), 0);
    ASSERT_NOT_NULL(d);
    ASSERT_TRUE(d->has_related);
    ASSERT_EQ_INT(d->related_span.line, 2);      /* the while, not the if: it is the one missing its end */
    parser_free(p);
}

TEST(related_span_covers_repeat_until_and_brackets) {
    Parser *p = parser_new("repeat\n  PRINT(1)\n");
    parser_parse(p);
    const LppDiag *d = lpp_sink_at(parser_diags(p), 0);
    ASSERT_NOT_NULL(d);
    ASSERT_STR_CONTAINS(d->msg, "expected 'until'");
    ASSERT_TRUE(d->has_related);
    ASSERT_EQ_INT(d->related_span.line, 1);
    parser_free(p);

    Parser *q = parser_new("f(1, 2\nvar y = 3\n");
    parser_parse(q);
    const LppDiag *e = lpp_sink_at(parser_diags(q), 0);
    ASSERT_NOT_NULL(e);
    ASSERT_STR_CONTAINS(e->msg, "expected ')'");
    ASSERT_TRUE(e->has_related);
    ASSERT_EQ_INT(e->related_span.line, 1);      ASSERT_EQ_INT(e->related_span.col, 2);
    ASSERT_EQ_INT(e->related_span.off, 1);       ASSERT_EQ_INT(e->related_span.end_off, 2);
    ASSERT_EQ_INT(e->span.line, 2);              /* noticed at the next statement */
    parser_free(q);

    Parser *r = parser_new("var t = { 1, 2\n");
    parser_parse(r);
    const LppDiag *g = lpp_sink_at(parser_diags(r), 0);
    ASSERT_NOT_NULL(g);
    ASSERT_STR_CONTAINS(g->msg, "expected '}'");
    ASSERT_TRUE(g->has_related);
    ASSERT_EQ_INT(g->related_span.off, 8);
    parser_free(r);
}

TEST(related_span_is_absent_when_there_is_no_opener) {
    Parser *p = parser_new("var = 5\n");
    parser_parse(p);
    ASSERT_FALSE(lpp_sink_at(parser_diags(p), 0)->has_related);
    parser_free(p);
    Parser *q = parser_new("x = \"abc");
    parser_parse(q);
    ASSERT_FALSE(lpp_sink_at(parser_diags(q), 0)->has_related);
    parser_free(q);
}

TEST(opener_tracking_balances_on_valid_programs) {
    const char *src =
        "Class A\n"
        "  func f(x)\n"
        "    if x then\n"
        "      for i = 1, 3 do\n"
        "        while x do\n"
        "          x = (x - 1) + ({ 1, 2 })[1]\n"
        "        end\n"
        "      end\n"
        "    end\n"
        "    repeat x = x + 1 until x > 2\n"
        "    return { a = f(1), [2] = (x) }\n"
        "  end\n"
        "end\n";
    Parser *p = parser_new(src);
    parser_parse(p);
    ASSERT_FALSE(parser_has_error(p));
    ASSERT_EQ_INT(p->open_n, 0);
    ASSERT_EQ_INT(p->br_n, 0);
    parser_free(p);
}

TEST(opener_tracking_stays_balanced_past_its_fixed_size) {
    /* 300 nested parentheses exceed the 64 recorded: the extra ones are not
    ** remembered, but the count must still come back to zero afterwards. */
    char src[1024];
    int n = 0;
    n += snprintf(src + n, sizeof src - (size_t)n, "var x = ");
    for (int i = 0; i < 300; i++) src[n++] = '(';
    src[n++] = '1';
    for (int i = 0; i < 300; i++) src[n++] = ')';
    src[n++] = '\n';
    src[n] = '\0';
    Parser *p = parser_new(src);
    parser_parse(p);
    ASSERT_FALSE(parser_has_error(p));
    ASSERT_EQ_INT(p->br_n, 0);

    /* and an error inside a nest this deep is still reported, never a crash */
    src[n - 2] = ' ';                                      /* drop the last ')' */
    Parser *q = parser_new(src);
    parser_parse(q);
    ASSERT_TRUE(parser_has_error(q));
    parser_free(p);
    parser_free(q);
}

/* ============================================================
   7. HOSTILE INPUT MUST NOT HANG THE PARSER
   ============================================================ */

TEST(parser_terminates_on_a_broken_table_constructor) {
    /* Regression for a denial of service found by mutation testing: on a
    ** token that cannot start an expression, `{ 1, 2 in(t)` made the table
    ** loop spin forever allocating one field node per turn (about 1.6 GB a
    ** second). The watchdog turns a regression into a failed run instead of
    ** a machine that has run out of memory; a correct parse takes microseconds. */
    alarm(1);
    Parser *p = parser_new("var t = { 1, 2\nin(t)\n");
    parser_parse(p);
    ASSERT_TRUE(parser_has_error(p));
    ASSERT_STR_CONTAINS(parser_get_error(p), "expected expression (got 'in')");
    parser_free(p);

    Parser *q = parser_new("var o = {x = 1, y = 2\nvar hot = true\nPRINT(hot)\n");
    parser_parse(q);
    ASSERT_TRUE(parser_has_error(q));
    ASSERT_STR_CONTAINS(parser_get_error(q), "expected expression (got 'var')");
    parser_free(q);
    alarm(0);
}

int main(void) {
    printf("=== Diagnostics unit tests ===\n");
    RUN_TEST(diag_span_from_offsets_counts_like_the_lexer);
    RUN_TEST(diag_offset_from_linecol_roundtrips);
    RUN_TEST(diag_code_strings_are_stable);
    RUN_TEST(every_diagnostic_code_keeps_its_number);
    RUN_TEST(sink_is_bounded_and_counts_every_drop);
    RUN_TEST(sink_capacity_is_clamped);
    RUN_TEST(sink_keeps_order_and_only_errors_count_as_errors);
    RUN_TEST(legacy_render_is_the_historical_text);
    RUN_TEST(legacy_render_keeps_the_old_buffer_limits);
    RUN_TEST(fix_apply_handles_insert_delete_and_bad_input);
    RUN_TEST(token_spans_are_byte_offsets_and_end_positions);
    RUN_TEST(token_spans_peeked_token_keeps_its_own_span);
    RUN_TEST(token_spans_are_relative_to_the_text_after_a_bom);
    RUN_TEST(node_span_of_a_binary_starts_at_its_left_operand);
    RUN_TEST(node_span_starts_at_the_paren_of_a_parenthesised_operand);
    RUN_TEST(node_span_of_a_call_includes_the_closing_paren);
    RUN_TEST(node_span_of_a_field_chain_starts_at_the_base);
    RUN_TEST(node_span_empty_block_is_an_empty_span_where_it_would_start);
    RUN_TEST(node_span_fstring_interpolations_carry_no_span_by_design);
    RUN_TEST(lexer_unterminated_string_has_code_span_and_fix);
    RUN_TEST(lexer_fix_is_verified_by_acting_on_it);
    RUN_TEST(lexer_string_too_long_has_code_and_the_whole_literal_as_span);
    RUN_TEST(lexer_name_and_number_too_long_have_codes);
    RUN_TEST(lexer_nul_escape_unexpected_char_and_utf16_have_codes);
    RUN_TEST(lexer_first_error_wins_and_a_clean_source_has_no_diag);
    RUN_TEST(check_bytes_nul_byte_is_data_with_a_deleting_fix);
    RUN_TEST(check_bytes_utf16_is_data_and_clean_input_passes);
    RUN_TEST(parser_error_is_a_diagnostic_with_code_and_token_span);
    RUN_TEST(parser_error_text_is_exactly_the_renderer_output);
    RUN_TEST(parser_forwards_a_lexer_diagnostic_whole);
    RUN_TEST(parser_with_no_error_has_no_sink);
    RUN_TEST(related_span_names_the_construct_that_was_never_closed);
    RUN_TEST(related_span_is_the_innermost_unclosed_construct);
    RUN_TEST(related_span_covers_repeat_until_and_brackets);
    RUN_TEST(related_span_is_absent_when_there_is_no_opener);
    RUN_TEST(opener_tracking_balances_on_valid_programs);
    RUN_TEST(opener_tracking_stays_balanced_past_its_fixed_size);
    RUN_TEST(parser_terminates_on_a_broken_table_constructor);
    return TEST_REPORT();
}
