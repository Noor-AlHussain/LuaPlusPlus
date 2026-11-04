#!/usr/bin/env bash
#
# tests/integration/run_lppdb.sh [LPPDB_BIN] [count] [seed] -- lppdb itself
# (Part 25 checkpoint 4 / L0.3).
#
# lppdb is its own binary: `lppdb check` reports every diagnostic of a file in
# human, JSON or SARIF form, `lppdb interp` is the tree-walk interpreter that
# moved out of lua++. With no argument the script builds lppdb (and the oracle
# below) from src/, which is how tests/lppdb/mutation_check.py runs it on a
# scratch copy. What it holds:
#
#   1. the command line: exit codes (0 no errors, 1 errors found or the program
#      failed, 2 usage error or unreadable file), usage errors, help, version,
#      the summary on stderr only, `--` and both spellings of --format, recovery
#      (every error of a file, --max-errors);
#   2. `check` is byte-identical to tests/integration/diag_dump.c --recover -- the
#      independent recipe lppdb's driver was written from -- in all three
#      formats (and `--max-errors=1` to the fail-fast diag_dump), over every real .lpp file, `count` seeded hostile mutants
#      (control bytes, bidi characters, invalid UTF-8, BOMs, CRLF), generated
#      column cases, and the byte-level findings (NUL, UTF-16, BOM): so the
#      reporters' guarantees hold through the real entry point, and the exit
#      code is 1 exactly when the report says errors > 0;
#   3. validate_reports.py (valid JSON, SARIF shape, every region cross-checked
#      against the file bytes, safe-to-print text) accepts what lppdb prints;
#   4. product shape: lppdb links no VM (read from the symbol table, with a
#      probe that proves it can see symbols) and the interpreter is in it.
#
# LPP_OLD_BIN=/path/to/an/older/lua++ (optional, one-time migration check): the
# interpreter must behave exactly as the old `lua++ --interp` did on every real
# file and `count` mutants -- stdout, stderr and exit code.
#
# Environment: DIAG_DUMP=/path to reuse a prebuilt oracle (the sanitizer sweep
# does); LPP_ULIMIT_V=unlimited for a sanitized binary.
# Exit code: 0 if every check passes.

set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT" || exit 1
COUNT="${2:-600}"; SEED="${3:-5}"
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
VER="$(head -n 1 "$ROOT/VERSION" | tr -d '\r\n')"   # the one place the version lives

LIB=$(find src -name '*.c' ! -name 'main*.c' | sort)
LPPDB="${1:-}"
if [[ -z "$LPPDB" ]]; then
    gcc -O2 -w -I src -o "$WORK/lppdb" src/main_lppdb.c src/diag/diag.c src/diag/diag_report.c \
        src/lexer/lexer.c src/parser/parser.c src/interpreter/interpreter.c -lm \
        || { echo "error: could not build lppdb" >&2; exit 1; }
    LPPDB="$WORK/lppdb"
fi
[[ -x "$LPPDB" ]] || { echo "error: lppdb binary not found or not executable: $LPPDB" >&2; exit 1; }
LPPDB="$(cd "$(dirname "$LPPDB")" && pwd)/$(basename "$LPPDB")"
DUMP="${DIAG_DUMP:-}"
if [[ -z "$DUMP" ]]; then
    gcc -O2 -w -I src -I src/transpiler2 -I luajit/src tests/integration/diag_dump.c $LIB -o "$WORK/diag_dump" -lm \
        || { echo "error: could not build diag_dump" >&2; exit 1; }
    DUMP="$WORK/diag_dump"
fi
ULIM="${LPP_ULIMIT_V:-4000000}"

total=0; fail=0
ok()  { total=$((total + 1)); echo "  PASS  $1"; }
bad() { total=$((total + 1)); fail=$((fail + 1)); echo "  FAIL  $1"; shift; for l in "$@"; do echo "        $l"; done; }

printf 'PRINT "hello " .. 40 + 2\n' > "$WORK/ok.lpp"
printf 'var a = 1\nvar = 5\n'        > "$WORK/bad.lpp"
: > "$WORK/empty.lpp"
printf 'var a = 1\nvar b\0 = 2\n'    > "$WORK/nul_byte.lpp"
printf '\377\376v\000a\000r\000'     > "$WORK/utf16.lpp"
printf '\357\273\277var = 5\n'       > "$WORK/bom_then_error.lpp"
printf 'PRINT nil + 1\n'             > "$WORK/runtime_error.lpp"     # fine to the compiler; the interpreter is lenient about nil arithmetic
printf 'nosuchfunc(1)\n'              > "$WORK/interp_error.lpp"       # calling nil: the interpreter fails at run time
printf 'var = 1\nPRINT "a"\nvar = 2\nPRINT "b"\nvar = 3\n' > "$WORK/multi.lpp"   # three independent errors: lines 1, 3, 5
printf 'PRINT 1\nend\nPRINT 2\n'  > "$WORK/stray_end.lpp"          # B-036: used to print 1 and drop the rest
mkdir "$WORK/adir"

# check <description> <want_rc> <stdout has | = empty | "" any> <stderr has | = empty | "" any> -- args...
check() {
    local desc="$1" want="$2" oh="$3" eh="$4"; shift 5
    ( ulimit -v "$ULIM"; timeout 20 "$LPPDB" "$@" > "$WORK/o" 2> "$WORK/e" < /dev/null ) 2> /dev/null; local rc=$?
    local why=()
    [[ $rc -eq $want ]] || why+=("exit $rc, wanted $want")
    if   [[ "$oh" == "=" ]]; then [[ ! -s "$WORK/o" ]] || why+=("stdout is not empty: $(head -c 120 "$WORK/o")")
    elif [[ -n "$oh" ]];     then grep -qF -- "$oh" "$WORK/o" || why+=("stdout lacks: $oh")
    fi
    if   [[ "$eh" == "=" ]]; then [[ ! -s "$WORK/e" ]] || why+=("stderr is not empty: $(head -c 120 "$WORK/e")")
    elif [[ -n "$eh" ]];     then grep -qF -- "$eh" "$WORK/e" || why+=("stderr lacks: $eh")
    fi
    if [[ ${#why[@]} -eq 0 ]]; then ok "$desc"; else bad "$desc" "${why[@]}" "args: $*"; fi
}
capture() { local n="$1"; shift; timeout 20 "$LPPDB" "$@" > "$WORK/$n.out" 2> "$WORK/$n.err" < /dev/null; echo $? > "$WORK/$n.rc"; }
same_result() {
    if cmp -s "$WORK/$2.out" "$WORK/$3.out" && cmp -s "$WORK/$2.err" "$WORK/$3.err" && cmp -s "$WORK/$2.rc" "$WORK/$3.rc"
    then ok "$1"; else bad "$1" "stdout, stderr or exit code differ between $2 and $3"; fi
}

echo "lppdb command line"
check "version"                                      0 "lppdb $VER" "="                     -- version
check "--version"                                    0 "lppdb $VER" "="                     -- --version
check "help lists the commands"                      0 "check <file>" "="                   -- help
check "no arguments prints the help and exits 2"     2 "=" "Usage: lppdb"               --
check "an unknown command is a usage error"          2 "=" "unknown command 'chek'"         -- chek
check "a usage error points at the help"             2 "=" "Try: lppdb help"                -- chek
capture a help; capture b --help; same_result "help and --help print the same" a b
for c in check interp version help; do
    check "help $c"                                  0 "Usage: lppdb $c" "="                -- help "$c"
    capture a help "$c"; capture b "$c" --help
    same_result "help $c and $c --help print the same" a b
done
check "help of an unknown command"                   2 "=" "unknown command 'bogus'"        -- help bogus

echo "lppdb check"
check "a clean file: exit 0, nothing on stdout, a summary on stderr"  0 "=" "no errors"      -- check "$WORK/ok.lpp"
check "a file with an error: exit 1, the rustc-style block"           1 "error[LPP1005]" "1 error" -- check "$WORK/bad.lpp"
check "the summary says where"                                        1 "" "bad.lpp: 1 error"     -- check "$WORK/bad.lpp"
check "an empty file is clean"                                        0 "=" "no errors"           -- check "$WORK/empty.lpp"
check "--format=json on a clean file"                                 0 '"errors":0' "="          -- check --format=json "$WORK/ok.lpp"
check "--format json (two words) is the same"                         0 '"errors":0' "="          -- check --format json "$WORK/ok.lpp"
check "--format=json on a file with an error"                         1 '"errors":1' "="          -- check --format=json "$WORK/bad.lpp"
check "--format=sarif is SARIF 2.1.0"                                 1 '"version":"2.1.0"' "="   -- check --format=sarif "$WORK/bad.lpp"
check "the SARIF tool is lppdb"                                       1 '"name":"lppdb"' "="      -- check --format=sarif "$WORK/bad.lpp"
check "the SARIF tool carries lppdb's version"                        1 "\"name\":\"lppdb\",\"version\":\"$VER\"" "=" -- check --format=sarif "$WORK/bad.lpp"
check "every error is reported, not only the first (3 of 3)"           1 "error[LPP1005]" "3 errors" -- check "$WORK/multi.lpp"
n="$(grep -c '^error\[' "$WORK/o")"
[[ "$n" -eq 3 ]] && ok "the human report has three blocks" || bad "the human report has three blocks" "found $n"
check "--max-errors=1 stops at the first error"                       1 "error[LPP1005]" "1 error"  -- check --max-errors=1 "$WORK/multi.lpp"
n="$(grep -c '^error\[' "$WORK/o")"; m="$(grep -c 'not shown' "$WORK/e")"
[[ "$n" -eq 1 && "$m" -eq 0 ]] && ok "--max-errors=1 prints one block and hides nothing" || bad "--max-errors=1 prints one block" "blocks $n, 'not shown' lines $m"
check "--max-errors=2 shows two and counts the third"                 1 "error[LPP1005]" "3 errors (1 not shown)" -- check --max-errors=2 "$WORK/multi.lpp"
n="$(grep -c '^error\[' "$WORK/o")"
[[ "$n" -eq 2 ]] && ok "--max-errors=2 prints two blocks" || bad "--max-errors=2 prints two blocks" "found $n"
check "--max-errors 2 (two words) is the same"                        1 "error[LPP1005]" "3 errors (1 not shown)" -- check --max-errors 2 "$WORK/multi.lpp"
check "json counts all three and says one was dropped"                1 '"errors":3,"dropped":1' "="  -- check --format=json --max-errors=2 "$WORK/multi.lpp"
check "json without a cap holds all three"                            1 '"errors":3,"dropped":0' "="  -- check --format=json "$WORK/multi.lpp"
check "a stray end is an error, not a silent truncation (B-036)"      1 "error[LPP1007]" "1 error"   -- check "$WORK/stray_end.lpp"
check "--max-errors=0 is refused"                                     2 "=" "wants a number from 1 to 1000" -- check --max-errors=0 "$WORK/ok.lpp"
check "--max-errors=1001 is refused"                                  2 "=" "wants a number from 1 to 1000" -- check --max-errors=1001 "$WORK/ok.lpp"
check "--max-errors=x is refused"                                     2 "=" "wants a number from 1 to 1000, not 'x'" -- check --max-errors=x "$WORK/ok.lpp"
check "--max-errors without a value"                                  2 "=" "needs a value"          -- check --max-errors
check "check --help documents --max-errors"                           0 "--max-errors=N" "="          -- check --help
check "--format=human is the default"                                 1 "error[LPP1005]" "1 error" -- check --format=human "$WORK/bad.lpp"
check "-- ends the options"                                           0 "=" "no errors"           -- check -- "$WORK/ok.lpp"
check "a NUL byte is reported before parsing (exit 1)"                1 "error[" "1 error"        -- check "$WORK/nul_byte.lpp"
check "a UTF-16 file is reported (exit 1)"                            1 "error[" "1 error"        -- check "$WORK/utf16.lpp"
check "a BOM before an error is skipped for positions (exit 1)"       1 "error[LPP1005]" "1 error" -- check "$WORK/bom_then_error.lpp"
check "a compile-clean file with a runtime bug is clean for check"    0 "=" "no errors"           -- check "$WORK/runtime_error.lpp"
check "no file"                                                       2 "=" "missing <file.lpp>"  -- check
check "two files"                                                     2 "=" "one file at a time"  -- check "$WORK/ok.lpp" "$WORK/bad.lpp"
check "an unknown option"                                             2 "=" "unknown option '--bogus'" -- check --bogus "$WORK/ok.lpp"
check "an unknown format"                                             2 "=" "unknown format 'xml'" -- check --format=xml "$WORK/ok.lpp"
check "--format without a value"                                      2 "=" "needs a value"       -- check --format
check "a file that does not exist is exit 2, not 1"                   2 "=" "cannot open"         -- check "$WORK/nope.lpp"
check "a directory is not a regular file"                             2 "=" "not a regular file"  -- check "$WORK/adir"
check "json mode keeps stderr empty"                                  1 "" "="                    -- check --format=json "$WORK/bad.lpp"
check "sarif mode keeps stderr empty"                                 1 "" "="                    -- check --format=sarif "$WORK/bad.lpp"

echo "lppdb interp"
check "interp runs a file"                           0 "hello 42" "="                       -- interp "$WORK/ok.lpp"
check "interp -e runs a snippet"                     0 "42" "="                             -- interp -e 'PRINT 40 + 2'
check "a runtime error exits 1"                      1 "=" "is nil"                         -- interp "$WORK/interp_error.lpp"
check "a compile error exits 1 with the report (decision 11)" 1 "=" "error[LPP1005]"          -- interp "$WORK/bad.lpp"
check "the report says where: file, line and column"        1 "=" "bad.lpp:2:5"                -- interp "$WORK/bad.lpp"
check "interp -e calls its code <-e>"                       1 "=" "<-e>:1:5"                   -- interp -e 'var = 5'
check "a file that cannot be opened exits 1"         1 "=" "cannot open"                    -- interp "$WORK/nope.lpp"
check "a NUL byte in the file is refused (exit 1)"   1 "=" "nul_byte.lpp"                   -- interp "$WORK/nul_byte.lpp"
check "-e without code"                              2 "=" "-e needs a code argument"       -- interp -e
check "a file and -e together"                       2 "=" "not both"                       -- interp "$WORK/ok.lpp" -e 'PRINT 1'
check "two files"                                    2 "=" "one file at a time"             -- interp "$WORK/ok.lpp" "$WORK/bad.lpp"
check "an unknown option"                            2 "=" "unknown option '--jit'"         -- interp --jit "$WORK/ok.lpp"
out="$(printf 'PRINT 1 + 1\nexit\n' | timeout 10 "$LPPDB" interp 2>&1)"
[[ "$out" == *"2"* && "$out" == *"tree-walk interpreter"* ]] && ok "interp with no argument starts the prompt" || bad "interp with no argument starts the prompt" "$out"

echo "lppdb product shape"
syms=""; command -v nm > /dev/null && syms="$(nm "$LPPDB" 2> /dev/null)"
if grep -qE ' (T|t) main$' <<< "$syms"; then
    n="$(grep -cE ' (luaL_newstate|lua_newstate|lua_pcall|luaL_loadbuffer|luaopen_base)$|^[0-9a-f]+ [A-Za-z] lj_' <<< "$syms")"
    [[ "$n" -eq 0 ]] && ok "lppdb links no VM (no LuaJIT symbols)" || bad "lppdb links no VM" "found $n LuaJIT symbols"
    n="$(grep -cE ' interp_(new|exec|free)$' <<< "$syms")"
    [[ "$n" -ge 3 ]] && ok "the interpreter is in lppdb (the probe sees symbols)" || bad "the interpreter is in lppdb" "found $n interp_* functions"
else
    echo "  SKIP  the binary has no symbol table (stripped?): product-shape check not run"
fi

# ── check == diag_dump, byte for byte, plus the exit code ───────────
echo "lppdb check against the independent recipe (diag_dump)"
FILES=$(find . -name '*.lpp' -not -path './luajit/*' -not -path './.git/*' | sort)
python3 tests/lppdb/mutate.py --seed "$SEED" --count "$COUNT" --hostile --out "$WORK/m" $FILES > /dev/null || exit 1
python3 tests/lppdb/gen_column_cases.py "$WORK/c" "$((COUNT / 2))" 9 > /dev/null || exit 1
ALL="$FILES $WORK/multi.lpp $WORK/stray_end.lpp $WORK/ok.lpp $WORK/bad.lpp $WORK/empty.lpp $WORK/nul_byte.lpp $WORK/utf16.lpp $WORK/bom_then_error.lpp $WORK/runtime_error.lpp"
nfiles=0; nbytes=0; nrc=0; shown=0; nfirst=0
for f in $ALL "$WORK"/m/m*.lpp "$WORK"/c/*.lpp; do
    nfiles=$((nfiles + 1))
    for mode in human json sarif; do
        ( ulimit -v "$ULIM"; timeout 20 "$LPPDB" check --format="$mode" "$f" > "$WORK/a" 2> /dev/null < /dev/null ); rc=$?
        "$DUMP" "--$mode" --recover "$f" > "$WORK/b" 2> /dev/null < /dev/null
        if ! cmp -s "$WORK/a" "$WORK/b"; then
            nbytes=$((nbytes + 1))
            if [[ $shown -lt 4 ]]; then shown=$((shown + 1)); echo "  DIFFERENT ($mode): $f"; diff <(head -c 400 "$WORK/a") <(head -c 400 "$WORK/b") | head -5; fi
        fi
        if [[ "$mode" == json ]]; then
            errs=-1; [[ "$(head -c 300 "$WORK/a")" =~ \"errors\":([0-9]+) ]] && errs="${BASH_REMATCH[1]}"
            want=$([[ $errs -gt 0 ]] && echo 1 || echo 0)
            if [[ $errs -lt 0 || $rc -ne $want ]]; then
                nrc=$((nrc + 1))
                [[ $shown -lt 4 ]] && { shown=$((shown + 1)); echo "  EXIT CODE: $f -> exit $rc, report says errors=$errs"; }
            fi
        fi
    done
    # --max-errors=1 turns recovery off: it must be exactly the fail-fast diag_dump
    ( ulimit -v "$ULIM"; timeout 20 "$LPPDB" check --format=json --max-errors=1 "$f" > "$WORK/a" 2> /dev/null < /dev/null )
    "$DUMP" --json "$f" > "$WORK/b" 2> /dev/null < /dev/null
    cmp -s "$WORK/a" "$WORK/b" || { nfirst=$((nfirst + 1)); [[ $shown -lt 4 ]] && { shown=$((shown + 1)); echo "  FAIL-FAST DIFFERENT: $f"; }; }
done
[[ $nbytes -eq 0 ]] && ok "check is byte-identical to diag_dump --recover: $nfiles files x 3 formats" \
                    || bad "check is byte-identical to diag_dump --recover" "$nbytes of $((nfiles * 3)) outputs differ"
[[ $nfirst -eq 0 ]] && ok "check --max-errors=1 is byte-identical to the fail-fast diag_dump: $nfiles files" \
                    || bad "check --max-errors=1 is byte-identical to the fail-fast diag_dump" "$nfirst of $nfiles files differ"
[[ $nrc -eq 0 ]] && ok "the exit code is 1 exactly when the report says errors > 0 ($nfiles files)" \
                 || bad "the exit code matches the report" "$nrc of $nfiles files disagree"

# ── recovery quality, measured (L1.1) ────────────────────────────────
# Seeded one-breakage mutants of the files that parse cleanly: the first diagnostic must be the
# fail-fast one, nothing may be invented in a file the fail-fast parser accepts, nothing may crash
# or hang, and at least 85% of the rejected files must get no suspected echo. (Too few mutants
# make the rate noisy, so the quick runs of the mutation check skip it.)
if [[ $COUNT -ge 300 ]]; then
    python3 tests/lppdb/measure_recovery.py "$DUMP" "$COUNT" "$SEED" --min-cascade-free 85 > "$WORK/recovery.txt" 2>&1
    if [[ $? -eq 0 ]]; then
        pct="$(sed -n 's/.*cascade-free.*= \([0-9.]*%\).*/\1/p' "$WORK/recovery.txt" | head -1)"
        ok "recovery over $COUNT seeded mutants: first diagnostic unchanged, nothing invented, no crash, $pct cascade-free (>= 85%)"
    else
        bad "recovery quality (tests/lppdb/measure_recovery.py)" "$(tail -n 8 "$WORK/recovery.txt")"
    fi
fi

# ── the independent validator accepts what lppdb prints ─────────────
printf '#!/bin/sh\nrc=0\n"%s" check --format="${1#--}" "$2" || rc=$?\n[ "$rc" -le 1 ] || exit "$rc"\nexit 0\n' "$LPPDB" > "$WORK/as_dump"
chmod +x "$WORK/as_dump"
SUB=$(ls "$WORK"/m/m*.lpp | head -n "$((COUNT / 3))")
python3 tests/integration/validate_reports.py "$WORK/as_dump" $ALL $SUB "$WORK"/c/*.lpp > "$WORK/validate.txt" 2>&1
vrc=$?
[[ $vrc -eq 0 ]] && ok "validate_reports.py accepts the human, JSON and SARIF output of lppdb ($(grep -o 'files=[0-9]*' "$WORK/validate.txt" | head -1))" \
                 || bad "validate_reports.py accepts what lppdb prints" "$(tail -n 4 "$WORK/validate.txt")"

# ── migration: the interpreter behaves as the old --interp did ──────
if [[ -n "${LPP_OLD_BIN:-}" ]]; then
    echo "lppdb interp against the old lua++ --interp ($LPP_OLD_BIN)"
    python3 tests/lppdb/mutate.py --seed "$((SEED + 2))" --count "$COUNT" --out "$WORK/im" $FILES > /dev/null || exit 1
    inter=0; idiff=0; ishown=0; bothhang=0; explained=0
    for f in $FILES "$WORK"/im/m*.lpp; do
        inter=$((inter + 1))
        ( ulimit -v 2000000; timeout 10 "$LPP_OLD_BIN" --interp "$f" > "$WORK/io" 2> "$WORK/ie" < /dev/null ); echo $? > "$WORK/irc"
        ( ulimit -v 2000000; timeout 10 "$LPPDB" interp "$f" > "$WORK/no" 2> "$WORK/ne" < /dev/null ); echo $? > "$WORK/nrc"
        if [[ "$(cat "$WORK/irc")" -eq 124 && "$(cat "$WORK/nrc")" -eq 124 ]]; then
            bothhang=$((bothhang + 1))     # both killed by the 10 s limit: what they printed before that is timing
        elif cmp -s "$WORK/io" "$WORK/no" && cmp -s "$WORK/ie" "$WORK/ne" && cmp -s "$WORK/irc" "$WORK/nrc"; then
            :
        elif { grep -q "this closes nothing" "$WORK/ne" && ! grep -q "this closes nothing" "$WORK/ie"; } \
                || { grep -q 'error\[LPP' "$WORK/ne" && ! grep -q 'error\[LPP' "$WORK/ie" && ! grep -qE '(Parse|Lexer) Error \[Line' "$WORK/ie"; } \
                || { cmp -s "$WORK/io" "$WORK/no" && cmp -s "$WORK/irc" "$WORK/nrc" \
                     && grep -qE '(Parse|Lexer) Error \[Line' "$WORK/ie" && grep -q 'error\[LPP' "$WORK/ne"; } \
                || { [[ "$(cat "$WORK/irc")" -eq 0 && "$(stat -c %s "$WORK/no")" -gt "$(stat -c %s "$WORK/io")" ]] \
                     && head -c "$(stat -c %s "$WORK/io")" "$WORK/no" | cmp -s - "$WORK/io"; }; then
            # Only when the OLD binary predates the parser fixes of checkpoint 5: it silently dropped the rest
            # of the program at a stray end/else/elseif/until/case (B-036) or at an empty statement (B-037).
            explained=$((explained + 1))
        else
            idiff=$((idiff + 1))
            if [[ $ishown -lt 4 ]]; then ishown=$((ishown + 1)); echo "  DIFFERENT: $f (old rc $(cat "$WORK/irc"), new rc $(cat "$WORK/nrc"))"; diff <(head -c 300 "$WORK/ie") <(head -c 300 "$WORK/ne") | head -4; fi
        fi
    done
    [[ $idiff -eq 0 ]] && ok "lppdb interp == the old lua++ --interp on $inter files (stdout, stderr, exit code; $bothhang hung in both; $explained differ only where the old parser dropped code silently, B-036/B-037)" \
                       || bad "lppdb interp == the old lua++ --interp" "$idiff of $inter files differ"
fi

echo ""
echo "========================================"
echo " lppdb checks: $((total - fail))/$total passed"
echo "========================================"
exit $((fail > 0 ? 1 : 0))
