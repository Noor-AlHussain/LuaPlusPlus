#!/usr/bin/env python3
"""
tests/lppdb/mutation_check.py -- do the new tests have teeth?

A test that cannot fail proves nothing. This breaks the implementation on
purpose, one small change at a time, in a scratch copy, and requires that the
named check goes RED. A mutant that survives means a check is decoration.

Each row: (id, file, exact text to replace, replacement, [checks that must catch it]).
An anchor that no longer matches is reported SKIPPED (the code moved: update
the row), never silently passed. Equivalent mutants (a change that cannot alter
behavior, like removing a redundant guard) do not belong here: an earlier row
was dropped for exactly that reason.

usage: python3 tests/lppdb/mutation_check.py          exit 0 = every mutant killed
"""
import os, shutil, subprocess, sys, tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))

MUTANTS = [
 ('spans:table-field-not-closed', 'src/parser/parser.c',
  "            span_end(p, field);\n            if (!first) first = field; else last->next = field;",
  "            if (!first) first = field; else last->next = field;", ['spans']),
 ('spans:binary-starts-at-operator', 'src/parser/parser.c',
  "        n->off = start_off;                    /* starts at the left operand's first token */\n",
  "", ['spans', 'unit']),
 ('spans:inner-span-overwritten-by-the-outer-parse', 'src/parser/parser.c',
  "if (n && !n->end_line) { n->off = so; span_end(p, n); }",
  "if (n) { n->end_line = 0; n->off = so; span_end(p, n); }", ['spans', 'unit']),
 ('spans:binary-starts-inside-the-paren', 'src/parser/parser.c',
  "        n->off = start_off;                    /* starts at the left operand's first token */\n",
  "        if (left) n->off = left->off;\n", ['spans', 'unit']),
 ('spans:postfix-chain-starts-inside-the-paren', 'src/parser/parser.c',
  "            acc->off  = start_off;", "            acc->off  = base->off;", ['spans', 'unit']),
 ('spans:index-starts-inside-the-paren', 'src/parser/parser.c',
  "            idx->off = start_off;", "            idx->off = base->off;", ['spans', 'unit']),
 ('spans:coalesce-starts-inside-the-paren', 'src/parser/parser.c',
  "            nc->off   = start_off;", "            nc->off   = base->off;", ['spans']),
 ('spans:pipeline-starts-inside-the-paren', 'src/parser/parser.c',
  "            pipe->off   = start_off;", "            pipe->off   = base->off;", ['spans']),
 ('report:json-control-chars-raw', 'src/diag/diag_report.c',
  r"""        else if (cp_is_unsafe(cp)) {
            if (cp > 0xFFFF) {""", r"""        else if (cp > 0x7F && cp_is_unsafe(cp)) {
            if (cp > 0xFFFF) {""", ['report', 'reporters']),
 ('report:json-invalid-utf8-passes-through', 'src/diag/diag_report.c',
  r"""        if (cp < 0) { w_str(w, "\\ufffd"); }""", r"""        if (cp < 0) { w_put(w, s + i, 1); }""", ['report', 'reporters']),
 ('report:bidi-printed-raw', 'src/diag/diag_report.c',
  "(cp >= 0x200B && cp <= 0x200F) || (cp >= 0x2028 && cp <= 0x202E) ||", "(cp >= 0x200B && cp <= 0x200F) ||", ['report']),
 ('report:underline-one-short', 'src/diag/diag_report.c',
  "    int width = ec - sc; if (width < 1) width = 1;", "    int width = ec - sc - 1; if (width < 1) width = 1;", ['report']),
 ('report:end-column-off-by-one', 'src/diag/diag_report.c',
  r"""w_num(w, cp_col(c, sp->end_off, sp->end_col));""", r"""w_num(w, cp_col(c, sp->end_off, sp->end_col) - 1);""", ['report', 'reporters']),
 ('report:bom-not-added-to-offsets', 'src/diag/diag_report.c',
  "w_num(w, bom + (long)sp->off);", "w_num(w, (long)sp->off);", ['report', 'reporters']),
 ('report:columns-counted-in-bytes', 'src/diag/diag_report.c',
  "    for (size_t i = off - back; i < off; ) { long cp; i += (size_t)u8_next(u, c->len, i, &cp); n++; }",
  "    for (size_t i = off - back; i < off; ) { long cp; size_t k = (size_t)u8_next(u, c->len, i, &cp); i += k; n += (long)k; }", ['report', 'reporters']),
 ('report:fingerprint-uses-the-line-number', 'src/diag/diag_report.c',
  r"""    int n = snprintf(t, sizeof t, "%d|", d->code);""", r"""    int n = snprintf(t, sizeof t, "%d|%d|", d->code, d->span.line);""", ['report']),
 ('report:sarif-ruleindex-off-by-one', 'src/diag/diag_report.c',
  r"""w_str(&w, ",\"ruleIndex\":"); w_num(&w, ri);""", r"""w_str(&w, ",\"ruleIndex\":"); w_num(&w, ri + 1);""", ['report', 'reporters']),
 ('report:sarif-related-location-renamed', 'src/diag/diag_report.c',
  r"""w_str(&w, ",\"relatedLocations\":[{\"id\":1""", r"""w_str(&w, ",\"relatedLocationz\":[{\"id\":1""", ['report']),
 ('report:long-lines-not-windowed', 'src/diag/diag_report.c',
  "    if (d->ncells > WIN_CELLS) {", "    if (d->ncells > 100000000) {", ['report']),
 ('report:uri-not-percent-encoded', 'src/diag/diag_report.c',
  "        else { w_ch(w, '%'); w_ch(w, hex[c >> 4]); w_ch(w, hex[c & 15]); }", "        else w_ch(w, (char)c);", ['report']),
 ('legacy:control-bytes-echoed-again', 'src/diag/diag.c',
  "    if (full_len > 0) scrub_controls(srcline);\n", "", ['report']),
 ('legacy:message-not-scrubbed', 'src/diag/diag.c',
  "    scrub_controls(head);\n", "", ['report']),
 ('token:end-offset-lost', 'src/lexer/lexer.c',
  "        t->end_off  = l->pos;            /* position just past the token   */",
  "        t->end_off  = t->off;", ['unit']),
 ('sink:drops-not-counted', 'src/diag/diag.c',
  "if (s->n >= s->max_keep) { s->dropped++; return 0; }",
  "if (s->n >= s->max_keep) { return 0; }", ['unit']),
 ('render:historical-text-changed', 'src/diag/diag.c',
  'is_parse ? "Parse Error" : "Lexer Error"', 'is_parse ? "Parse error" : "Lexer Error"', ['unit']),
 ('offsets:linecol-fallback-wrong', 'src/diag/diag.c',
  "        if (src[i] == '\\n') { l++; c = 1; } else c++;\n    }\n    return len;",
  "        if (src[i] == '\\n') { l++; c = 1; } else c++;\n    }\n    return 0;", ['unit']),
 ('parser:lexer-diagnostic-dropped', 'src/parser/parser.c',
  "    p_emit(p, ld);\n    if (p->recover) lexer_clear_error(p->lexer);   /* so a later lexer error is recorded too */\n}", "    (void)ld;\n}", ['unit']),
 ('lexer:fix-inserted-in-the-wrong-place', 'src/lexer/lexer.c',
  "lpp_span_from_offsets(l->src, len, eol, eol, &d->fix_span);",
  "lpp_span_from_offsets(l->src, len, start, start, &d->fix_span);", ['unit']),
 ('bytes:nul-span-empty', 'src/lexer/lexer.c',
  "lpp_span_from_offsets(buf, len, off, off + 1, &out->span);",
  "lpp_span_from_offsets(buf, len, off, off, &out->span);", ['unit']),
 ('purity:exit-comes-back', 'src/transpiler2/core/emit.c',
  "    if (!grown) { buf->oom = true; return false; }   /* the old block is still valid */",
  "    if (!grown) { buf->oom = true; exit(1); return false; }", ['purity']),
 ('related:bracket-opener-not-recorded', 'src/parser/parser.c',
  "            br_push(p, p->cur);\n        else if", "            (void)0;\n        else if", ['unit', 'corpus']),
 ('related:no-opener-ever-found', 'src/parser/parser.c',
  "static const POpen *p_unclosed_for(Parser *p, TokenType closer) {\n",
  "static const POpen *p_unclosed_for(Parser *p, TokenType closer) {\n    return NULL;\n", ['unit', 'corpus']),
 ('dos:table-loop-ignores-errors', 'src/parser/parser.c',
  "while (!p_check(p, TK_RBRACE) && !p_at_end(p) && !p->panic) {",
  "while (!p_check(p, TK_RBRACE) && !p_at_end(p)) {", ['unit']),
 ('report:sarif-tool-name-not-lppdb', 'src/diag/diag_report.c',
  r"""\"name\":\"lppdb\"""", r"""\"name\":\"lua++\"""", ['report', 'reporters']),
 ('lppdb:exit-code-ignores-errors', 'src/main_lppdb.c',
  "    rc = errors > 0 ? 1 : 0;", "    rc = 0;", ['lppdb']),
 ('lppdb:bom-not-skipped-for-positions', 'src/main_lppdb.c',
  "        int bom = (n >= 3 && (unsigned char)buf[0] == 0xEF &&", "        int bom = (0 && (unsigned char)buf[0] == 0xEF &&", ['lppdb']),
 ('lppdb:json-prints-sarif', 'src/main_lppdb.c',
  'else if (strcmp(v, "json")  == 0) fmt = FMT_JSON;', 'else if (strcmp(v, "json")  == 0) fmt = FMT_SARIF;', ['lppdb']),
 ('lppdb:byte-level-findings-skipped', 'src/main_lppdb.c',
  "    if (lexer_check_bytes_diag(buf, n, &bd) != 0) {", "    if (0 && lexer_check_bytes_diag(buf, n, &bd) != 0) {", ['lppdb']),
 ('lppdb:summary-goes-to-stdout', 'src/main_lppdb.c',
  'fprintf(stderr, "%s: no errors\\n", file);', 'fprintf(stdout, "%s: no errors\\n", file);', ['lppdb']),
 ('lppdb:directory-read-as-a-file', 'src/main_lppdb.c',
  "    if (!S_ISREG(st.st_mode)) {", "    if (0) {", ['lppdb']),
 ('lppdb:interp-always-exits-0', 'src/main_lppdb.c',
  "    return had_err ? 1 : 0;", "    return 0;", ['lppdb']),
 ('cli:emit-exits-0-on-a-compile-error', 'src/main_luajit.c',
  '    if (!lua_src) return 1;\n    printf("%s", lua_src);', '    if (!lua_src) return 0;\n    printf("%s", lua_src);', ['cli']),
 ('cli:interp-flag-hint-lost', 'src/main_luajit.c',
  'if (strcmp(arg, "--interp") == 0)', 'if (0)', ['cli']),
 ('cli:no-jit-ignored', 'src/main_luajit.c',
  "    else     luapp_jit_off(vm->L);", "    else     luapp_jit_on(vm->L);", ['cli']),
 ('cli:last-positional-wins-again', 'src/main_luajit.c',
  "        if (npos == 0 || out->arg) {", "        if (npos == 0) {", ['cli']),
 ('cli:mistyped-command-tried-as-a-file', 'src/main_luajit.c',
  "    if (!strchr(cmd, '.') && !strchr(cmd, '/') && access(cmd, F_OK) != 0) {", "    if (0) {", ['cli']),
 ('cli:run-time-printed-on-stdout', 'src/main_luajit.c',
  '    int rc = vm_run(vm, src);\n    if (ca.time) fprintf(stderr,', '    int rc = vm_run(vm, src);\n    if (ca.time) fprintf(stdout,', ['cli']),
 ('cli:emit-always-keeps-comments', 'src/main_luajit.c',
  "    vm->emit_comments = ca.comments;", "    vm->emit_comments = 1;", ['cli']),
 ('cli:compile-error-printed-in-the-legacy-form', 'src/main_luajit.c',
  '        print_front_end_error(vm->source_name, src, p);', '        fprintf(stderr, "%s\\n", parser_get_error(p));', ['cli']),
 ('cli:error-not-found-falls-back-to-the-legacy-text', 'src/main_luajit.c',
  '        if (lpp_sink_at(s, i)->severity == LPP_SEV_ERROR) { d = lpp_sink_at(s, i); break; }', '        if (0) { d = lpp_sink_at(s, i); break; }', ['cli']),
 ('cli:byte-level-error-printed-in-the-legacy-form', 'src/main_luajit.c',
  '            if (text) { fputs(text, stderr); free(text); }\n            else      fprintf(stderr, "Error: %s: %s\\n", path, bd.msg);',
  '            if (0) { fputs(text, stderr); free(text); }\n            else      fprintf(stderr, "Error: %s: %s\\n", path, bd.msg);', ['cli']),
 ('modules:syntax-error-in-a-module-printed-in-the-legacy-form', 'src/depwalk.c',
  '                if (text) { fputs(text, stderr); free(text); }\n                else      fprintf(stderr, "%s\\n", parser_get_error(p));',
  '                if (0) { fputs(text, stderr); free(text); }\n                else      fprintf(stderr, "%s\\n", parser_get_error(p));', ['modules']),
 ('modules:byte-level-error-in-a-module-without-the-report', 'src/depwalk.c',
  '            if (text) { fputs(text, stderr); free(text); }\n            else      fprintf(stderr, "%s\\n", bd.msg);',
  '            if (0) { fputs(text, stderr); free(text); }\n            else      fprintf(stderr, "%s\\n", bd.msg);', ['modules']),
 ('lppdb:interp-compile-error-printed-in-the-legacy-form', 'src/main_lppdb.c',
  '        if (text) { fputs(text, stderr); free(text); return; }', '        if (0) { fputs(text, stderr); free(text); return; }', ['lppdb']),
 ('report:sarif-fingerprint-key-spelled-differently', 'src/diag/diag_report.c',
  '{\\"lppdiag/v1\\":', '{\\"lppDiag/v1\\":', ['report', 'reporters']),
 ('diag:a-code-is-renumbered', 'src/diag/diag.h',
  '    LPP_E_STRAY_CLOSER        = 1007', '    LPP_E_STRAY_CLOSER        = 1008', ['unit']),
 # B-047: `false` is a value, not an absence. (A row for the temporary of the old `?.` closure used to
 # stand here: that closure no longer exists, `?.` is a call to _luapp_nav.)
 ('cli:coalesce-helper-tests-truthiness', 'src/transpiler2/emitters/emit_module.c',
  'local function _luapp_coalesce(a, b) if a ~= nil then return a end return b end',
  'local function _luapp_coalesce(a, b) if a then return a end return b end', ['cli', 'golden']),
 ('cli:safe-navigation-helper-never-hands-the-value-on', 'src/transpiler2/emitters/emit_module.c',
  'function _luapp_nav(a) if a == nil then return e end return a end end',
  'function _luapp_nav(a) if a == nil then return e end return e end end', ['cli', 'golden']),
 ('golden:index-key-counted-as-pure-again', 'src/transpiler2/emitters/emit_expr.c',
  'return expr_is_pure(node->left) && expr_is_pure(node->right);',
  'return expr_is_pure(node->left);', ['cli', 'golden', 'codegen']),
 ('golden:lazy-default-is-evaluated-early', 'src/transpiler2/emitters/emit_expr.c',
  "            return node->body == NULL;   /* `{}` and nothing else */\n        default:\n            return false;",
  "            return node->body == NULL;   /* `{}` and nothing else */\n        default:\n            return true;", ['golden', 'codegen']),
 ('codegen:helper-flags-miss-conditions', 'src/transpiler2/core/transpiler_core.c',
  "        scan_helper_use(ctx, node->cond);\n", "", ['codegen']),
 ('codegen:helper-flags-miss-f-strings', 'src/transpiler2/core/transpiler_core.c',
  "        for (FStringSegment *seg = node->fsegs; seg; seg = seg->next)\n            scan_helper_use(ctx, seg->expr);\n", "", ['codegen']),
 ('cli:safe-navigation-helper-is-never-defined', 'src/transpiler2/emitters/emit_module.c',
  "    if (ctx->needs_safenav)\n        emit_line(", "    if (0)\n        emit_line(", ['cli', 'codegen']),
 ('cli:null-coalescing-returns-another-temp', 'src/transpiler2/emitters/emit_expr.c',
  '"else return (", tmp, tmp);', '"else return (", tmp, "__t0");', ['cli', 'golden']),
 ('modules:keyword-names-share-one-buffer-again', 'src/transpiler2/core/scope.c',
  '            if (!slot[i][0]) snprintf(slot[i], sizeof slot[i], "_kw_%s", name);\n            return slot[i];',
  '            snprintf(slot[0], sizeof slot[0], "_kw_%s", name);\n            return slot[0];', ['modules']),
 ('cli:report-counts-the-bom-as-text', 'src/main_luajit.c',
  '        int    bom = (n >= 3 && (unsigned char)src[0] == 0xEF', '        int    bom = (0 && n >= 3 && (unsigned char)src[0] == 0xEF', ['cli']),

 ('parser:stray-closer-not-reported', 'src/parser/parser.c',
  "    while (!p->panic && !p_at_end(p)) {\n        p_error(p, LPP_E_STRAY_CLOSER", "    while (0 && !p->panic && !p_at_end(p)) {\n        p_error(p, LPP_E_STRAY_CLOSER", ['unit', 'corpus']),
 ('parser:empty-statement-ends-the-block', 'src/parser/parser.c',
  "            ** were consumed, so go on. */\n            if (p->cur && p->cur->off != off0) continue;", "            ** were consumed, so go on. */\n            if (0) continue;", ['unit']),
 ('parser:recovery-never-clears-the-panic', 'src/parser/parser.c',
  "        p->panic = 0;\n        p_lex_check(p);                              /* a lexer error found while skipping is reported now */", "        p_lex_check(p);                              /* a lexer error found while skipping is reported now */", ['unit', 'corpus']),
 ('parser:no-construct-level-skip', 'src/parser/parser.c',
  "        if (levels > 0) {\n            p_skip_constructs(p, levels);", "        if (0) {\n            p_skip_constructs(p, levels);", ['unit', 'corpus']),
 ('parser:skip-ignores-constructs-opened-inside', 'src/parser/parser.c',
  "                TokenType t = p->cur->type;\n                p_advance(p);\n                if (p_opens_construct(t)) nest++;", "                TokenType t = p->cur->type;\n                p_advance(p);\n                if (0) nest++;", ['unit', 'corpus']),
 ('parser:every-closer-is-a-resume-point', 'src/parser/parser.c',
  "    if (p_is_block_end(p)) return p_closer_is_valid(p);", "    if (p_is_block_end(p)) return 1;", ['unit', 'corpus']),
 ('parser:same-offset-error-reported-again', 'src/parser/parser.c',
  "    if (p->recover && p->recoveries > 0 && (int)d.span.off <= p->last_err_off) return;", "    if (0) return;", ['unit', 'corpus']),
 ('parser:closed-constructs-are-skipped-for-again', 'src/parser/parser.c',
  "            if (i >= P_OPEN_MAX || !p->open[i].closed) levels++;", "            levels++;", ['unit', 'corpus']),
 ('parser:phantom-openers-are-counted', 'src/parser/parser.c',
  "        while (n > 0 && n <= P_OPEN_MAX && p->cur && p->open[n - 1].off == p->cur->off) n--;", "        while (0) n--;", ['unit', 'corpus']),
 ('parser:chained-string-errors-all-muted', 'src/parser/parser.c',
  "    if (p->recover && p->quote_error && is_string && ld->span.line <= p->quote_err_end_line) {", "    if (p->recover && p->quote_error && is_string) {", ['unit']),
 ('parser:chained-string-errors-never-muted', 'src/parser/parser.c',
  "    if (p->recover && p->quote_error && is_string && ld->span.line <= p->quote_err_end_line) {", "    if (0 && p->recover && p->quote_error && is_string && ld->span.line <= p->quote_err_end_line) {", ['unit']),
 ('parser:lexer-error-stays-recorded-after-it-is-reported', 'src/parser/parser.c',
  "    if (p->recover) lexer_clear_error(p->lexer);   /* so a later lexer error is recorded too */", "", ['unit', 'corpus']),
 ('parser:recovery-has-no-bound', 'src/parser/parser.c',
  "        if (p->recoveries >= P_RECOVER_MAX) return 0;\n        p->recoveries++;\n        if (p->br_n > br0)", "        p->recoveries++;\n        if (p->br_n > br0)", ['unit']),
 ('lppdb:max-errors-is-ignored', 'src/main_lppdb.c',
  "        if (s && lpp_sink_count(s) > (size_t)max_errors) {", "        if (0 && s && lpp_sink_count(s) > (size_t)max_errors) {", ['lppdb']),
 ('lppdb:recovery-never-switched-on', 'src/main_lppdb.c',
  "        if (max_errors > 1) parser_set_recovery(p, 1);", "        if (0) parser_set_recovery(p, 1);", ['lppdb']),
 ('lppdb:max-errors-1-still-recovers', 'src/main_lppdb.c',
  "        if (max_errors > 1) parser_set_recovery(p, 1);", "        if (max_errors > 0) parser_set_recovery(p, 1);", ['lppdb']),
]

def run(cmd, cwd, mem=None):
    pre = 'ulimit -v %d; ' % mem if mem else ''
    r = subprocess.run(['bash', '-c', pre + cmd], cwd=cwd, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, timeout=300)
    return r.returncode

def check(kind, d, mutant_id):
    if kind == 'spans':  return run('bash tests/integration/run_spans.sh', d)
    if kind == 'purity': return run('bash tests/integration/run_purity.sh', d)
    if kind == 'corpus': return run('bash tests/integration/run_diag_corpus.sh', d)
    if kind == 'reporters': return run('bash tests/integration/run_reporters.sh 200 5', d)
    if kind == 'report':
        lib = ("$(find src -name '*.c' ! -name 'main*.c' | sort)")
        return run("gcc -O0 -w -I src -I src/transpiler2 -I tests/unit tests/unit/test_report.c "
                   "tests/unit/test_framework.c %s -o /tmp/mc_report -lm && /tmp/mc_report" % lib, d)
    if kind == 'unit':
        lib = ("$(find src -name '*.c' ! -name 'main*.c' | sort)")
        cmd = ("gcc -O0 -w -I src -I src/transpiler2 -I tests/unit tests/unit/test_diag.c "
               "tests/unit/test_framework.c %s -o /tmp/mc_unit -lm && /tmp/mc_unit" % lib)
        cmd += (" && gcc -O0 -w -I src -I src/transpiler2 -I tests/unit tests/unit/test_parser.c "
                "tests/unit/test_framework.c %s -o /tmp/mc_unit_parser -lm && /tmp/mc_unit_parser" % lib)
        # a runaway loop must fail fast, not eat the machine
        return run(cmd, d, mem=1500000 if 'dos:' in mutant_id else None)
    if kind == 'lppdb':   # builds lppdb and the diag_dump oracle from the scratch tree itself
        return run('bash tests/integration/run_lppdb.sh "" 60 5', d)
    if kind in ('cli', 'modules'):  # builds lua++ from the scratch tree (LuaJIT is the prebuilt one in the repo)
        srcs = ("src/main_luajit.c src/depwalk.c src/diag/diag.c src/diag/diag_report.c src/lexer/lexer.c src/parser/parser.c "
                "$(find src/transpiler2 -name '*.c' | sort)")
        return run("ln -sfn %s/luajit luajit && gcc -O1 -w -I luajit/src -I src -o /tmp/mc_lpp %s "
                   "luajit/src/libluajit.a -lpthread -lm -ldl && bash tests/integration/%s /tmp/mc_lpp"
                   % (ROOT, srcs, 'run_cli.sh' if kind == 'cli' else 'run_modules.sh'), d)
    if kind == 'golden':   # builds lua++ from the scratch tree and runs every golden case with it
        srcs = ("src/main_luajit.c src/depwalk.c src/diag/diag.c src/diag/diag_report.c src/lexer/lexer.c src/parser/parser.c "
                "$(find src/transpiler2 -name '*.c' | sort)")
        return run("ln -sfn %s/luajit luajit && gcc -O1 -w -I luajit/src -I src -o /tmp/mc_lpp_golden %s "
                   "luajit/src/libluajit.a -lpthread -lm -ldl && bash tests/golden/run_golden.sh /tmp/mc_lpp_golden"
                   % (ROOT, srcs), d)
    if kind == 'codegen':  # the transpiler unit tests (the text of the generated Lua)
        lib = ("$(find src -name '*.c' ! -name 'main*.c' | sort)")
        return run("gcc -O0 -w -I src -I src/transpiler2 -I tests/unit tests/unit/test_transpiler2.c "
                   "tests/unit/test_framework.c %s -o /tmp/mc_codegen -lm && /tmp/mc_codegen" % lib, d)
    raise ValueError(kind)

def baseline_is_green():
    """A mutant only counts as killed if the checks were green before it: a check
    that is already red 'kills' everything."""
    d = tempfile.mkdtemp(prefix='mut_base_')
    try:
        shutil.copytree(os.path.join(ROOT, 'src'), os.path.join(d, 'src'))
        shutil.copytree(os.path.join(ROOT, 'tests'), os.path.join(d, 'tests'))
        shutil.copy(os.path.join(ROOT, 'VERSION'), os.path.join(d, 'VERSION'))   # the tests read the version from it
        bad = [k for k in ('spans', 'purity', 'corpus', 'unit', 'report', 'reporters', 'lppdb', 'cli', 'modules', 'golden', 'codegen') if check(k, d, 'baseline') != 0]
        if bad:
            print('baseline is RED for: %s -- fix that before trusting any mutant' % ', '.join(bad))
        return not bad
    finally:
        shutil.rmtree(d, ignore_errors=True)

def main():
    if not baseline_is_green():
        sys.exit(2)
    print('  baseline: every check green on the unmodified tree')
    killed = survived = skipped = 0
    only = os.environ.get('MUT_ONLY', '')
    for mid, rel, old, new, checks in MUTANTS:
        if only and not any(x in mid for x in only.split(',')):
            continue
        d = tempfile.mkdtemp(prefix='mut_')
        try:
            shutil.copytree(os.path.join(ROOT, 'src'), os.path.join(d, 'src'))
            shutil.copytree(os.path.join(ROOT, 'tests'), os.path.join(d, 'tests'))
            shutil.copy(os.path.join(ROOT, 'VERSION'), os.path.join(d, 'VERSION'))   # the tests read the version from it
            p = os.path.join(d, rel)
            s = open(p, encoding='utf-8').read()
            if s.count(old) != 1:
                print('  SKIPPED   %-44s anchor matched %d times (update the row)' % (mid, s.count(old)))
                skipped += 1
                continue
            open(p, 'w', encoding='utf-8').write(s.replace(old, new))
            red = [k for k in checks if check(k, d, mid) != 0]
            if red:
                print('  KILLED    %-44s by %s' % (mid, ', '.join(red))); killed += 1
            else:
                print('  SURVIVED  %-44s (%s stayed green)' % (mid, ', '.join(checks))); survived += 1
        finally:
            shutil.rmtree(d, ignore_errors=True)
    print('\nmutants: %d killed, %d survived, %d skipped' % (killed, survived, skipped))
    sys.exit(1 if survived or skipped else 0)

if __name__ == '__main__':
    main()
