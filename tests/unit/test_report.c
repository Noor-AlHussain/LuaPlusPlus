/*
** test_report.c -- unit tests for the reporters in src/diag/diag_report.c
** (Part 25 checkpoint 3 / lppdb L0.2): human, JSON, SARIF, fingerprints, and
** the property that matters most for text that quotes a hostile file: it is
** safe to print. The checks over thousands of real and mutated files
** (valid JSON by an independent parser, offsets cross-checked against the
** file bytes) are in tests/integration/run_reporters.sh.
*/
#include "test_framework.h"
#include "diag/diag.h"
#include "lexer/lexer.h"
#include "parser/parser.h"
#include <stdlib.h>
#include <string.h>

static char big[1 << 17];

static LppDiag mk(int code, LppLevel lvl, const char *msg, const char *src, size_t off, size_t end) {
    LppDiag d;
    lpp_diag_init(&d, code, LPP_SEV_ERROR, lvl);
    lpp_diag_set_msg(&d, "%s", msg);
    lpp_span_from_offsets(src, strlen(src), off, end, &d.span);
    return d;
}
static LppReportCtx cx(const char *file, const char *src) {
    LppReportCtx c = { file, src, strlen(src), 0, NULL };
    return c;
}
/* a one-diagnostic sink: emit, render, free */
static LppSink *one(const LppDiag *d) {
    LppSink *s = lpp_sink_new(8);
    lpp_sink_emit(s, d);
    return s;
}

/* a strict UTF-8 validator, written independently of the one under test */
static int valid_utf8(const unsigned char *s, size_t n) {
    for (size_t i = 0; i < n; ) {
        unsigned char b = s[i];
        if (b < 0x80) { i++; continue; }
        int k = (b >= 0xC2 && b <= 0xDF) ? 1 : (b >= 0xE0 && b <= 0xEF) ? 2 : (b >= 0xF0 && b <= 0xF4) ? 3 : -1;
        if (k < 0 || i + (size_t)k >= n) return 0;
        for (int j = 1; j <= k; j++) if ((s[i + (size_t)j] & 0xC0) != 0x80) return 0;
        if (b == 0xE0 && s[i + 1] < 0xA0) return 0;
        if (b == 0xED && s[i + 1] > 0x9F) return 0;
        if (b == 0xF0 && s[i + 1] < 0x90) return 0;
        if (b == 0xF4 && s[i + 1] > 0x8F) return 0;
        i += (size_t)k + 1;
    }
    return 1;
}
/* no raw control byte except the '\n' that ends lines */
static int printable_text(const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\n') continue;
        if (c < 0x20 || c == 0x7F) return 0;
    }
    return valid_utf8((const unsigned char *)s, n);
}

/* ============================================================
   THE HUMAN REPORT
   ============================================================ */

TEST(human_underlines_the_span_under_the_source_line) {
    const char *src = "var = 5\n";
    LppDiag d = mk(LPP_E_EXPECTED_VAR_NAME, LPP_LVL_AST, "expected variable name (got '=')", src, 4, 5);
    LppReportCtx c = cx("t.lpp", src);
    lpp_render_human(&d, &c, big, sizeof big);
    ASSERT_STR_EQ(big, "error[LPP1005]: expected variable name (got '=')\n"
                       " --> t.lpp:1:5\n"
                       "  |\n"
                       "1 | var = 5\n"
                       "  |     ^\n");
}

TEST(human_underline_is_as_wide_as_the_span) {
    const char *src = "if a then\n";
    LppDiag d = mk(LPP_E_EXPECTED_TOKEN, LPP_LVL_AST, "boom", src, 3, 4);
    d.span.end_off = 9; d.span.end_col = 10;                  /* "a then": 6 bytes, one line */
    LppReportCtx c = cx("t.lpp", src);
    lpp_render_human(&d, &c, big, sizeof big);
    ASSERT_STR_CONTAINS(big, "1 | if a then\n  |    ^^^^^^\n");
}

TEST(human_shows_the_related_span_as_a_second_excerpt) {
    const char *src = "var a = 1\nif a then\n  PRINT(a)\n";
    LppDiag d = mk(LPP_E_EXPECTED_TOKEN, LPP_LVL_AST, "expected 'end' (got '')", src, 31, 31);
    d.has_related = 1;
    lpp_span_from_offsets(src, strlen(src), 10, 12, &d.related_span);
    snprintf(d.related, sizeof d.related, "this 'if' is never closed");
    LppReportCtx c = cx("t.lpp", src);
    lpp_render_human(&d, &c, big, sizeof big);
    ASSERT_STR_EQ(big, "error[LPP1001]: expected 'end' (got '')\n"
                       " --> t.lpp:4:1\n"
                       "  |\n"
                       "4 | \n"
                       "  | ^\n"
                       "note: this 'if' is never closed\n"
                       " --> t.lpp:2:1\n"
                       "  |\n"
                       "2 | if a then\n"
                       "  | --\n");
}

TEST(human_shows_the_fixit_as_help) {
    const char *src = "x = \"abc\n";
    LppDiag d = mk(LPP_E_UNTERMINATED_STRING, LPP_LVL_TOKENS, "unterminated string literal", src, 4, 8);
    d.has_fix = 1; d.fix_kind = LPP_FIX_MAYBE;
    lpp_span_from_offsets(src, strlen(src), 8, 8, &d.fix_span);
    strcpy(d.fix_text, "\"");
    LppReportCtx c = cx("t.lpp", src);
    lpp_render_human(&d, &c, big, sizeof big);
    ASSERT_STR_CONTAINS(big, "help: insert `\"` at 1:9 [maybe-incorrect]\n");
}

TEST(human_never_prints_a_control_or_bidi_character_raw) {
    /* an ESC sequence in the quoted line would set the terminal's title;
    ** U+202E reverses the text that follows it on screen. Both come out as
    ** visible escapes and the underline still lands under the offender. */
    const char *src = "x\t= \x1b[31m$ \xe2\x80\xae" "evil";
    LppDiag d = mk(LPP_E_UNEXPECTED_CHAR, LPP_LVL_TOKENS, "unexpected character '$'", src, 9, 10);
    LppReportCtx c = cx("t.lpp", src);
    lpp_render_human(&d, &c, big, sizeof big);
    char want[512];
    snprintf(want, sizeof want,
             "error[LPP0008]: unexpected character '$'\n"
             " --> t.lpp:1:10\n"
             "  |\n"
             "1 | x    = <U+001B>[31m$ <U+202E>evil\n"
             "  | %*s^\n", 19, "");
    ASSERT_STR_EQ(big, want);
    ASSERT_TRUE(printable_text(big, strlen(big)));
}

TEST(human_escapes_invalid_utf8_and_hostile_messages_and_file_names) {
    const char src[] = "a \xff b $";
    LppDiag d = mk(LPP_E_UNEXPECTED_CHAR, LPP_LVL_TOKENS, "got '\x1b]0;x\x07'", src, 7, 8);
    LppReportCtx c = { "ev\x1b" "il.lpp", src, strlen(src), 0, NULL };
    lpp_render_human(&d, &c, big, sizeof big);
    ASSERT_STR_CONTAINS(big, "<0xFF>");
    ASSERT_STR_CONTAINS(big, "got '<U+001B>]0;x<U+0007>'");
    ASSERT_STR_CONTAINS(big, "ev<U+001B>il.lpp");
    ASSERT_TRUE(printable_text(big, strlen(big)));
}

TEST(human_windows_a_very_long_line_around_the_span) {
    static char src[1000];
    memset(src, 'a', 600);
    src[600] = 'X';
    memset(src + 601, 'b', 300);
    src[901] = '\0';
    LppDiag d = mk(LPP_E_UNEXPECTED_CHAR, LPP_LVL_TOKENS, "x", src, 600, 601);
    LppReportCtx c = cx("t.lpp", src);
    lpp_render_human(&d, &c, big, sizeof big);
    const char *line = strstr(big, "1 | ");
    const char *under = strstr(big, "\n  | ");
    ASSERT_NOT_NULL(line);
    ASSERT_NOT_NULL(under);
    ASSERT_TRUE(strncmp(line + 4, "...", 3) == 0);                /* cut on the left ... */
    ASSERT_TRUE(strchr(line, '\n') - line < 130);                  /* ... and bounded */
    const char *xcol = strchr(line + 4, 'X');
    ASSERT_NOT_NULL(xcol);
    const char *caret = strchr(under + 5, '^');
    ASSERT_NOT_NULL(caret);
    ASSERT_EQ_INT((int)(xcol - (line + 4)), (int)(caret - (under + 5)));   /* the caret is under the X */
}

TEST(human_follows_snprintf_semantics) {
    const char *src = "var = 5\n";
    LppDiag d = mk(LPP_E_EXPECTED_VAR_NAME, LPP_LVL_AST, "expected variable name (got '=')", src, 4, 5);
    LppReportCtx c = cx("t.lpp", src);
    size_t need = lpp_render_human(&d, &c, NULL, 0);               /* size only */
    size_t full = lpp_render_human(&d, &c, big, sizeof big);
    ASSERT_EQ_INT((int)need, (int)full);
    char small[20];
    memset(small, 'Z', sizeof small);
    size_t n2 = lpp_render_human(&d, &c, small, 10);
    ASSERT_EQ_INT((int)n2, (int)full);                             /* the length the whole text needs */
    ASSERT_EQ_INT((int)strlen(small), 9);                          /* at most cap-1 bytes + NUL */
    ASSERT_TRUE(strncmp(small, big, 9) == 0);
    ASSERT_EQ_INT(small[10], 'Z');                                 /* nothing written past cap */
}

TEST(human_is_safe_to_print_whatever_the_bytes) {
    /* 3000 lines of pseudo-random bytes with a span somewhere inside:
    ** whatever is in them, the text that comes out has no control byte and is
    ** valid UTF-8. */
    unsigned long long x = 88172645463325252ULL;
    static char src[300];
    for (int round = 0; round < 3000; round++) {
        size_t n = 1 + (size_t)((x = x * 6364136223846793005ULL + 1442695040888963407ULL) >> 33) % 120;
        for (size_t i = 0; i < n; i++) {
            x = x * 6364136223846793005ULL + 1442695040888963407ULL;
            unsigned char b = (unsigned char)(x >> 40);
            src[i] = (char)((b % 7 == 0) ? 0x1b : (b % 11 == 0) ? '\n' : (b % 13 == 0) ? 0xe2 : b);
            if (src[i] == 0) src[i] = 1;
        }
        src[n] = '\0';
        size_t off = (size_t)((x >> 20) % (n + 1)), end = off + (size_t)((x >> 8) % 6);
        LppDiag d = mk(LPP_E_UNEXPECTED_CHAR, LPP_LVL_TOKENS, src, src, off, end > n ? n : end);
        LppReportCtx c = cx(src, src);
        size_t len = lpp_render_human(&d, &c, big, sizeof big);
        ASSERT_TRUE(len < sizeof big);
        ASSERT_TRUE(printable_text(big, len));
    }
}

/* ============================================================
   JSON
   ============================================================ */

TEST(human_alloc_gives_the_same_text_as_the_buffer_form) {
    const char *src = "var = 5\n";
    LppDiag d = mk(LPP_E_EXPECTED_VAR_NAME, LPP_LVL_AST, "expected variable name (got '=')", src, 4, 5);
    LppReportCtx c = cx("t.lpp", src);
    lpp_render_human(&d, &c, big, sizeof big);
    char *a = lpp_render_human_alloc(&d, &c);
    ASSERT_NOT_NULL(a);
    ASSERT_STR_EQ(a, big);
    free(a);
}

TEST(human_alloc_is_as_safe_to_print_as_the_buffer_form) {
    /* a hostile file: a bidirectional control and an ESC byte in the quoted line and in its name */
    const char *src = "var x = \"a\xe2\x80\xae" "b\x1b[31m\"\n";
    LppDiag d = mk(LPP_E_EXPECTED_EXPR, LPP_LVL_AST, "boom", src, 8, 9);
    LppReportCtx c = cx("t\x1b.lpp", src);
    char *a = lpp_render_human_alloc(&d, &c);
    ASSERT_NOT_NULL(a);
    ASSERT_STR_CONTAINS(a, "<U+202E>");
    for (const char *p = a; *p; p++) ASSERT_TRUE((unsigned char)*p >= 0x20 || *p == '\n');
    free(a);
}

TEST(json_carries_code_region_and_exact_byte_offsets) {
    const char *src = "var = 5\n";
    LppDiag d = mk(LPP_E_EXPECTED_VAR_NAME, LPP_LVL_AST, "expected variable name (got '=')", src, 4, 5);
    LppSink *s = one(&d);
    LppReportCtx c = cx("t.lpp", src);
    lpp_render_json(s, &c, big, sizeof big);
    ASSERT_STR_CONTAINS(big, "{\"format\":\"lppdiag/1\",\"file\":\"t.lpp\",\"bomLength\":0,\"errors\":1,\"dropped\":0,\"diagnostics\":[");
    ASSERT_STR_CONTAINS(big, "\"code\":\"LPP1005\",\"title\":\"Expected variable name\",\"severity\":\"error\",\"level\":\"ast\"");
    ASSERT_STR_CONTAINS(big, "\"region\":{\"startLine\":1,\"startColumn\":5,\"endLine\":1,\"endColumn\":6,\"byteOffset\":4,\"byteLength\":1}");
    lpp_sink_free(s);
}

TEST(json_byte_offsets_count_the_bom_and_columns_count_code_points) {
    const char *src = "\xc3\xa9 = $\n";                       /* "é = $": the $ is byte 5, code point 5 */
    LppDiag d = mk(LPP_E_UNEXPECTED_CHAR, LPP_LVL_TOKENS, "x", src, 5, 6);
    LppSink *s = one(&d);
    LppReportCtx c = { "t.lpp", src, strlen(src), 3, NULL };   /* as if a BOM preceded the text */
    lpp_render_json(s, &c, big, sizeof big);
    ASSERT_STR_CONTAINS(big, "\"bomLength\":3");
    ASSERT_STR_CONTAINS(big, "\"startColumn\":5,\"endLine\":1,\"endColumn\":6,\"byteOffset\":8,\"byteLength\":1");
    lpp_sink_free(s);
}

TEST(json_escapes_everything_a_hostile_file_can_put_in_a_message) {
    const char *src = "x\n";
    LppDiag d = mk(LPP_E_UNEXPECTED_CHAR, LPP_LVL_TOKENS, "q\" b\\ n\n e\x1b bad\xff rlo\xe2\x80\xae tag\xf3\xa0\x80\x81 ok\xc3\xa9", src, 0, 1);
    LppSink *s = one(&d);
    LppReportCtx c = cx("t.lpp", src);
    size_t len = lpp_render_json(s, &c, big, sizeof big);
    ASSERT_STR_CONTAINS(big, "q\\\" b\\\\ n\\n e\\u001b bad\\ufffd rlo\\u202e tag\\udb40\\udc01 ok\xc3\xa9");
    for (size_t i = 0; i + 1 < len; i++) ASSERT_TRUE((unsigned char)big[i] >= 0x20);   /* no raw control byte */
    ASSERT_TRUE(valid_utf8((const unsigned char *)big, len));
    lpp_sink_free(s);
}

TEST(json_reports_related_fix_and_dropped_counts) {
    const char *src = "x = \"abc\n";
    LppDiag d = mk(LPP_E_UNTERMINATED_STRING, LPP_LVL_TOKENS, "unterminated string literal", src, 4, 8);
    d.has_fix = 1; d.fix_kind = LPP_FIX_MAYBE;
    lpp_span_from_offsets(src, strlen(src), 8, 8, &d.fix_span);
    strcpy(d.fix_text, "\"");
    d.has_related = 1;
    lpp_span_from_offsets(src, strlen(src), 0, 1, &d.related_span);
    snprintf(d.related, sizeof d.related, "started here");
    LppSink *s = lpp_sink_new(1);
    lpp_sink_emit(s, &d);
    lpp_sink_emit(s, &d);                                       /* dropped */
    LppReportCtx c = cx("t.lpp", src);
    lpp_render_json(s, &c, big, sizeof big);
    ASSERT_STR_CONTAINS(big, "\"errors\":2,\"dropped\":1");
    ASSERT_STR_CONTAINS(big, "\"related\":{\"message\":\"started here\",\"region\":{");
    ASSERT_STR_CONTAINS(big, "\"fix\":{\"kind\":\"maybe\",\"region\":{\"startLine\":1,\"startColumn\":9");
    ASSERT_STR_CONTAINS(big, "\"text\":\"\\\"\"}");
    lpp_sink_free(s);
}

/* ============================================================
   SARIF 2.1.0
   ============================================================ */

TEST(sarif_has_the_required_shape) {
    const char *src = "var a = 1\nif a then\n  PRINT(a)\n";
    LppDiag d = mk(LPP_E_EXPECTED_TOKEN, LPP_LVL_AST, "expected 'end' (got '')", src, 31, 31);
    d.has_related = 1;
    lpp_span_from_offsets(src, strlen(src), 10, 12, &d.related_span);
    snprintf(d.related, sizeof d.related, "this 'if' is never closed");
    LppSink *s = one(&d);
    LppReportCtx c = { "dir/my file.lpp", src, strlen(src), 0, "1.2.3" };
    lpp_render_sarif(s, &c, big, sizeof big);
    ASSERT_STR_CONTAINS(big, "{\"$schema\":\"https://json.schemastore.org/sarif-2.1.0.json\",\"version\":\"2.1.0\",\"runs\":[{");
    ASSERT_STR_CONTAINS(big, "\"tool\":{\"driver\":{\"name\":\"lppdb\",\"version\":\"1.2.3\",\"rules\":[{\"id\":\"LPP1001\",\"shortDescription\":{\"text\":\"Expected token\"}}]}}");
    ASSERT_STR_CONTAINS(big, "\"columnKind\":\"unicodeCodePoints\"");
    ASSERT_STR_CONTAINS(big, "\"artifacts\":[{\"location\":{\"uri\":\"dir/my%20file.lpp\"},\"length\":31}]");
    ASSERT_STR_CONTAINS(big, "{\"ruleId\":\"LPP1001\",\"ruleIndex\":0,\"level\":\"error\",\"message\":{\"text\":\"expected 'end' (got '')\"}");
    ASSERT_STR_CONTAINS(big, "\"locations\":[{\"physicalLocation\":{\"artifactLocation\":{\"uri\":\"dir/my%20file.lpp\",\"index\":0},\"region\":{\"startLine\":4,\"startColumn\":1");
    ASSERT_STR_CONTAINS(big, "\"relatedLocations\":[{\"id\":1,\"message\":{\"text\":\"this 'if' is never closed\"},\"physicalLocation\":");
    ASSERT_STR_CONTAINS(big, "\"partialFingerprints\":{\"lppdiag/v1\":\"");
    lpp_sink_free(s);
}

TEST(sarif_fix_is_a_replacement_with_a_deleted_region) {
    const char *src = "x = \"abc\n";
    LppDiag d = mk(LPP_E_UNTERMINATED_STRING, LPP_LVL_TOKENS, "unterminated string literal", src, 4, 8);
    d.has_fix = 1; d.fix_kind = LPP_FIX_MAYBE;
    lpp_span_from_offsets(src, strlen(src), 8, 8, &d.fix_span);
    strcpy(d.fix_text, "\"");
    LppSink *s = one(&d);
    LppReportCtx c = cx("t.lpp", src);
    lpp_render_sarif(s, &c, big, sizeof big);
    ASSERT_STR_CONTAINS(big, "\"fixes\":[{\"description\":{\"text\":\"insert `\\\"` at 1:9\"},\"artifactChanges\":[{\"artifactLocation\":{\"uri\":\"t.lpp\",\"index\":0},\"replacements\":[{\"deletedRegion\":{\"startLine\":1,\"startColumn\":9,\"endLine\":1,\"endColumn\":9,\"byteOffset\":8,\"byteLength\":0},\"insertedContent\":{\"text\":\"\\\"\"}}]}],\"properties\":{\"lppFixKind\":\"maybe\"}}]");
    lpp_sink_free(s);
}

TEST(sarif_lists_each_rule_once_and_points_results_at_it) {
    const char *src = "a\nb\n";
    LppSink *s = lpp_sink_new(8);
    int codes[3] = { LPP_E_EXPECTED_EXPR, LPP_E_UNEXPECTED_CHAR, LPP_E_EXPECTED_EXPR };
    for (int i = 0; i < 3; i++) {
        LppDiag d = mk(codes[i], LPP_LVL_AST, "m", src, (size_t)i % 2 * 2, (size_t)i % 2 * 2 + 1);
        lpp_sink_emit(s, &d);
    }
    LppReportCtx c = cx("t.lpp", src);
    lpp_render_sarif(s, &c, big, sizeof big);
    ASSERT_STR_CONTAINS(big, "\"rules\":[{\"id\":\"LPP1003\"");
    ASSERT_STR_CONTAINS(big, "{\"id\":\"LPP0008\"");
    const char *p = strstr(big, "\"results\":[");
    ASSERT_NOT_NULL(p);
    ASSERT_NOT_NULL(strstr(p, "\"ruleId\":\"LPP1003\",\"ruleIndex\":0"));
    ASSERT_NOT_NULL(strstr(p, "\"ruleId\":\"LPP0008\",\"ruleIndex\":1"));
    int n = 0;
    for (const char *q = big; (q = strstr(q, "\"id\":\"LPP1003\"")); q++) n++;
    ASSERT_EQ_INT(n, 1);
    lpp_sink_free(s);
}

/* ============================================================
   FINGERPRINTS: STABLE ACROSS UNRELATED EDITS
   ============================================================ */

TEST(fingerprint_survives_lines_inserted_above_and_indentation_changes) {
    const char *a = "var x = 1\nvar = 5\n";
    const char *b = "-- new\n-- comment\nvar x = 1\n    var = 5   \n";
    LppDiag da = mk(LPP_E_EXPECTED_VAR_NAME, LPP_LVL_AST, "m", a, 14, 15);
    LppDiag db = mk(LPP_E_EXPECTED_VAR_NAME, LPP_LVL_AST, "m", b, 38, 39);
    LppReportCtx ca = cx("t.lpp", a), cb = cx("t.lpp", b);
    char fa[17], fb[17];
    lpp_diag_fingerprint(&da, &ca, fa);
    lpp_diag_fingerprint(&db, &cb, fb);
    ASSERT_EQ_INT((int)strlen(fa), 16);
    ASSERT_STR_EQ(fa, fb);                                      /* the line moved and was re-indented: same finding */
}

TEST(fingerprint_changes_with_the_code_and_with_the_line_text) {
    const char *a = "var = 5\n";
    const char *b = "var = 6\n";
    LppDiag d1 = mk(LPP_E_EXPECTED_VAR_NAME, LPP_LVL_AST, "m", a, 4, 5);
    LppDiag d2 = mk(LPP_E_EXPECTED_EXPR,     LPP_LVL_AST, "m", a, 4, 5);
    LppDiag d3 = mk(LPP_E_EXPECTED_VAR_NAME, LPP_LVL_AST, "m", b, 4, 5);
    LppReportCtx ca = cx("t.lpp", a), cb = cx("t.lpp", b);
    char f1[17], f2[17], f3[17];
    lpp_diag_fingerprint(&d1, &ca, f1);
    lpp_diag_fingerprint(&d2, &ca, f2);
    lpp_diag_fingerprint(&d3, &cb, f3);
    ASSERT_TRUE(strcmp(f1, f2) != 0);
    ASSERT_TRUE(strcmp(f1, f3) != 0);
}

TEST(fingerprint_keeps_identical_findings_on_identical_lines_distinct) {
    const char *src = "var = 5\nvar = 5\n";
    LppSink *s = lpp_sink_new(8);
    LppDiag d1 = mk(LPP_E_EXPECTED_VAR_NAME, LPP_LVL_AST, "m", src, 4, 5);
    LppDiag d2 = mk(LPP_E_EXPECTED_VAR_NAME, LPP_LVL_AST, "m", src, 12, 13);
    lpp_sink_emit(s, &d1);
    lpp_sink_emit(s, &d2);
    LppReportCtx c = cx("t.lpp", src);
    lpp_render_json(s, &c, big, sizeof big);
    const char *p1 = strstr(big, "\"fingerprint\":\"");
    ASSERT_NOT_NULL(p1);
    const char *p2 = strstr(p1 + 10, "\"fingerprint\":\"");
    ASSERT_NOT_NULL(p2);
    ASSERT_TRUE(strncmp(p1 + 15, p2 + 15, 16) == 0);            /* same base hash ... */
    ASSERT_TRUE(p1[15 + 16 + 1] == '0' && p2[15 + 16 + 1] == '1');   /* ... told apart by occurrence */
    lpp_sink_free(s);
}

/* ============================================================
   THE LEGACY TEXT STOPPED ECHOING CONTROL BYTES
   ============================================================ */

TEST(legacy_render_never_echoes_control_bytes) {
    const char src[] = "var s = 7 $ \x1b]0;PWNED\x07\x1b[31m red\n";
    LppDiag d = mk(LPP_E_UNEXPECTED_CHAR, LPP_LVL_TOKENS, "unexpected character '$' \x1b[2J", src, 12, 13);
    char out[1024];
    size_t n = lpp_diag_render_legacy(&d, src, out, sizeof out);
    ASSERT_TRUE(printable_text(out, n));
    ASSERT_NULL(strchr(out, 0x1b));
    ASSERT_STR_CONTAINS(out, "?]0;PWNED?");                      /* replaced one byte for one byte: */
    ASSERT_STR_CONTAINS(out, "         ^");                      /* ... so the caret did not move   */
}

TEST(legacy_render_replaces_c1_controls_two_bytes_for_two) {
    const char src[] = "a \xc2\x9b" "31m $\n";                   /* U+009B is a one-character CSI */
    LppDiag d = mk(LPP_E_UNEXPECTED_CHAR, LPP_LVL_TOKENS, "m", src, 9, 10);
    char out[512];
    lpp_diag_render_legacy(&d, src, out, sizeof out);
    ASSERT_STR_CONTAINS(out, "  a ??31m $");
}

int main(void) {
    printf("=== Reporter unit tests ===\n");
    RUN_TEST(human_underlines_the_span_under_the_source_line);
    RUN_TEST(human_underline_is_as_wide_as_the_span);
    RUN_TEST(human_shows_the_related_span_as_a_second_excerpt);
    RUN_TEST(human_shows_the_fixit_as_help);
    RUN_TEST(human_never_prints_a_control_or_bidi_character_raw);
    RUN_TEST(human_escapes_invalid_utf8_and_hostile_messages_and_file_names);
    RUN_TEST(human_windows_a_very_long_line_around_the_span);
    RUN_TEST(human_follows_snprintf_semantics);
    RUN_TEST(human_is_safe_to_print_whatever_the_bytes);
    RUN_TEST(human_alloc_gives_the_same_text_as_the_buffer_form);
    RUN_TEST(human_alloc_is_as_safe_to_print_as_the_buffer_form);
    RUN_TEST(json_carries_code_region_and_exact_byte_offsets);
    RUN_TEST(json_byte_offsets_count_the_bom_and_columns_count_code_points);
    RUN_TEST(json_escapes_everything_a_hostile_file_can_put_in_a_message);
    RUN_TEST(json_reports_related_fix_and_dropped_counts);
    RUN_TEST(sarif_has_the_required_shape);
    RUN_TEST(sarif_fix_is_a_replacement_with_a_deleted_region);
    RUN_TEST(sarif_lists_each_rule_once_and_points_results_at_it);
    RUN_TEST(fingerprint_survives_lines_inserted_above_and_indentation_changes);
    RUN_TEST(fingerprint_changes_with_the_code_and_with_the_line_text);
    RUN_TEST(fingerprint_keeps_identical_findings_on_identical_lines_distinct);
    RUN_TEST(legacy_render_never_echoes_control_bytes);
    RUN_TEST(legacy_render_replaces_c1_controls_two_bytes_for_two);
    return TEST_REPORT();
}
