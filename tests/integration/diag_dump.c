/*
** tests/integration/diag_dump.c -- prints the diagnostics the front end
** produces for a file, as data: one line per diagnostic.
**
**   LPP1005 1:5-1:6 [4,5) error ast fix=none
**   code    line:col-end_line:end_col [off,end_off) severity level fix
**
** Byte-level findings (NUL byte, UTF-16) come first and stop the run, the
** way the file readers behave; otherwise the file is parsed and everything
** the parser's sink holds is printed. It exists so tests can look at the
** diagnostic DATA, and it is the independent recipe that `lppdb check` is
** held byte-identical to (tests/integration/run_lppdb.sh). Last line (without
** a report flag): "diagnostics=N dropped=D".
**
**   diag_dump --human file   the rustc-style text, one block per diagnostic
**   diag_dump --json  file   the lppdiag/1 JSON document
**   diag_dump --sarif file   the SARIF 2.1.0 document
*/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "parser/parser.h"
#include "lexer/lexer.h"
#include "version.h"

static const char *SEV[]  = { "error", "warning", "note", "help" };
static const char *LVL[]  = { "bytes", "tokens", "ast", "semantic", "values", "trace", "machine" };
static const char *FIX[]  = { "machine", "maybe", "hint" };

static void show(const LppDiag *d) {
    char code[12];
    lpp_code_str(d->code, code);
    char rel[48] = "";
    if (d->has_related) snprintf(rel, sizeof rel, " related=%d:%d", d->related_span.line, d->related_span.col);
    printf("%s %d:%d-%d:%d [%u,%u) %s %s fix=%s%s\n", code,
           d->span.line, d->span.col, d->span.end_line, d->span.end_col,
           d->span.off, d->span.end_off, SEV[d->severity], LVL[d->level],
           d->has_fix ? FIX[d->fix_kind] : "none", rel);
}

/* render the whole sink in the requested format to stdout */
static void report(const char *mode, const LppSink *s, const LppReportCtx *c) {
    if (strcmp(mode, "--human") == 0) {
        for (size_t i = 0; i < lpp_sink_count(s); i++) {
            size_t need = lpp_render_human(lpp_sink_at(s, i), c, NULL, 0);
            char *b = (char *)malloc(need + 1);
            lpp_render_human(lpp_sink_at(s, i), c, b, need + 1);
            fputs(b, stdout);
            free(b);
        }
        return;
    }
    size_t need = (strcmp(mode, "--json") == 0) ? lpp_render_json(s, c, NULL, 0) : lpp_render_sarif(s, c, NULL, 0);
    char *b = (char *)malloc(need + 1);
    if (strcmp(mode, "--json") == 0) lpp_render_json(s, c, b, need + 1); else lpp_render_sarif(s, c, b, need + 1);
    fputs(b, stdout);
    free(b);
}

int main(int argc, char **argv) {
    const char *mode = NULL;
    int recover = 0;                      /* --recover: report every error, not only the first */
    while (argc > 2 && argv[1][0] == '-') {
        if (strcmp(argv[1], "--recover") == 0) recover = 1; else mode = argv[1];
        argv++; argc--;
    }
    if (argc != 2) { fprintf(stderr, "usage: diag_dump [--human|--json|--sarif] [--recover] file.lpp\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", argv[1]); return 2; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)n + 1);
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) return 2;
    buf[n] = '\0'; fclose(f);

    LppDiag d;
    if (lexer_check_bytes_diag(buf, (size_t)n, &d) != 0) {
        if (mode) {
            LppSink *bs = lpp_sink_new(4);
            lpp_sink_emit(bs, &d);
            LppReportCtx bc = { argv[1], buf, (size_t)n, 0, LUAPP_VERSION };      /* offsets are into the whole file */
            report(mode, bs, &bc);
            lpp_sink_free(bs);
            return 0;
        }
        show(&d);
        printf("diagnostics=1 dropped=0\n");
        return 0;
    }
    Parser *p = parser_new(buf);
    if (recover) parser_set_recovery(p, 1);
    parser_parse(p);
    const LppSink *s = parser_diags(p);
    if (mode) {
        int bom = ((unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF) ? 3 : 0;
        LppReportCtx rc = { argv[1], buf + bom, (size_t)n - (size_t)bom, bom, LUAPP_VERSION };
        LppSink *empty = lpp_sink_new(1);
        report(mode, s ? s : empty, &rc);
        lpp_sink_free(empty);
        parser_free(p);
        free(buf);
        return 0;
    }
    size_t cnt = lpp_sink_count(s);
    for (size_t i = 0; i < cnt; i++) show(lpp_sink_at(s, i));
    printf("diagnostics=%zu dropped=%zu\n", cnt, lpp_sink_dropped(s));
    parser_free(p);
    free(buf);
    return 0;
}
