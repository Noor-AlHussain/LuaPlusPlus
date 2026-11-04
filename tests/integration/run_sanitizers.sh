#!/usr/bin/env bash
#
# tests/integration/run_sanitizers.sh — the AddressSanitizer +
# UndefinedBehaviorSanitizer sweep.
#
# Why this exists: Part 22 found three heap-use-after-free bugs in the
# parser (p_unary, p_binary, the ternary branch of p_expr) by running
# this kind of build for the first time. Each read a token AFTER
# p_advance() had freed it. A normal allocator hides that almost
# perfectly -- no test that checks final output (golden, stdlib, REPL)
# can see it, and even the deterministic position checks in
# tests/unit/test_parser.c only catch two of the three. Only a
# sanitizer build guards all of them, so this script IS the standing
# regression guard for that bug class.
#
# What it does:
#   1. builds lua++, lppdb and every unit-test binary with
#      -fsanitize=address,undefined (all findings FATAL:
#      -fno-sanitize-recover=all -- by default UBSan only prints and
#      carries on with exit code 0, which a sweep must never trust);
#   2. runs every unit binary, then the golden, stdlib, REPL, module, byte-level
#      and command-line suites against the sanitized lua++, and the lppdb
#      suite (check == diag_dump, interp, its command line) against the
#      sanitized lppdb;
#   3. sends every sanitizer report to a log directory and fails if it
#      is non-empty at the end, so a report can't hide behind a
#      sub-script that doesn't check exit codes.
#
# Not run here: benchmarks/check_regression.sh (timing under a
# sanitizer means nothing).
#
# detect_leaks=0 is deliberate: the CLI never frees the AST and relies
# on process exit, which is fine for a transpile-and-exit tool. Revisit
# if the parser is ever reused inside a long-running process (e.g. an
# LSP server -- ROADMAP_TO_V2.md Phase 5).
#
# Usage:
#   ./tests/integration/run_sanitizers.sh
#
# Environment: CC (default gcc), LUAJIT_DIR (default <repo>/luajit/src,
# which must contain a built libluajit.a).
#
# Exit code: 0 if every stage passes and no sanitizer report was
# written, 1 otherwise.

set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
CC="${CC:-gcc}"
LUAJIT_DIR="${LUAJIT_DIR:-$REPO_ROOT/luajit/src}"
LUAJIT_LIB="$LUAJIT_DIR/libluajit.a"

if [[ ! -f "$LUAJIT_LIB" ]]; then
    echo "error: $LUAJIT_LIB not found (build LuaJIT first)" >&2
    exit 1
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK/obj" "$WORK/logs" "$WORK/out"

SAN_FLAGS=(-fsanitize=address,undefined -fno-sanitize-recover=all
           -fno-omit-frame-pointer -O1 -g -w)
INC=(-I "$REPO_ROOT/src" -I "$REPO_ROOT/src/transpiler2"
     -I "$LUAJIT_DIR" -I "$REPO_ROOT/tests/unit")

export ASAN_OPTIONS="detect_leaks=0:log_path=$WORK/logs/asan"
export UBSAN_OPTIONS="print_stacktrace=1:log_path=$WORK/logs/ubsan"

stage_fail=0

stage() {  # stage <name> -- reads the exit status of the previous command
    local name="$1" code="$2" outfile="$3"
    if [[ "$code" -eq 0 ]]; then
        echo "  PASS  $name"
    else
        stage_fail=$((stage_fail + 1))
        echo "  FAIL  $name (exit $code)"
        [[ -f "$outfile" ]] && tail -n 15 "$outfile" | sed 's/^/        /'
    fi
}

echo "Sanitizer sweep (ASan + UBSan, all findings fatal)"

# ── build ───────────────────────────────────────────────────────────
# Every library source except the two CLI entry points. Globbed on
# purpose: a hard-coded list rots the day someone adds a source file.
# (a read loop, not `mapfile`: macOS still ships bash 3.2, which has none)
LIB_SRCS=()
while IFS= read -r f; do LIB_SRCS+=("$f"); done < <(
    find "$REPO_ROOT/src" -name '*.c' ! -name 'main*.c' | sort)

OBJS=()
build_ok=1
for s in "${LIB_SRCS[@]}"; do
    o="$WORK/obj/$(echo "${s#"$REPO_ROOT"/}" | tr '/' '_').o"
    if ! "$CC" "${SAN_FLAGS[@]}" "${INC[@]}" -c "$s" -o "$o" 2>"$WORK/out/build.txt"; then
        build_ok=0; break
    fi
    OBJS+=("$o")
done
# lua++ is linked from what the product really contains: not the tree-walk
# interpreter (it lives in lppdb). The reporters ARE in: lua++ prints the same
# human report as `lppdb check` (decision 11).
# lppdb is linked from exactly the objects it needs -- if it ever needs more,
# this link fails. (tests/integration/run_cli.sh reads the symbol table.)
PRODUCT_OBJS=(); LPPDB_OBJS=()
for o in "${OBJS[@]}"; do
    case "$o" in
        *src_interpreter_interpreter.c.o) ;;
        *) PRODUCT_OBJS+=("$o") ;;
    esac
    case "$o" in
        *src_diag_*|*src_lexer_*|*src_parser_*|*src_interpreter_*) LPPDB_OBJS+=("$o") ;;
    esac
done
if [[ $build_ok -eq 1 ]]; then
    "$CC" "${SAN_FLAGS[@]}" "${INC[@]}" "$REPO_ROOT/src/main_luajit.c" \
        "${PRODUCT_OBJS[@]}" "$LUAJIT_LIB" -lpthread -lm -ldl \
        -o "$WORK/lua++" 2>"$WORK/out/build.txt" || build_ok=0
fi
if [[ $build_ok -eq 1 ]]; then
    "$CC" "${SAN_FLAGS[@]}" "${INC[@]}" "$REPO_ROOT/src/main_lppdb.c" \
        "${LPPDB_OBJS[@]}" -lm \
        -o "$WORK/lppdb" 2>"$WORK/out/build_lppdb.txt" || { build_ok=0; cp "$WORK/out/build_lppdb.txt" "$WORK/out/build.txt"; }
fi
if [[ $build_ok -eq 0 ]]; then
    echo "  FAIL  build (sanitized lua++ / lppdb)"
    sed 's/^/        /' "$WORK/out/build.txt" | tail -n 15
    exit 1
fi
echo "  PASS  build (sanitized lua++ and lppdb)"

# ── unit tests ──────────────────────────────────────────────────────
UNIT_SRCS=()
while IFS= read -r f; do UNIT_SRCS+=("$f"); done < <(
    find "$REPO_ROOT/tests/unit" -name 'test_*.c' ! -name test_framework.c | sort)
for t in "${UNIT_SRCS[@]}"; do
    name="$(basename "$t" .c)"
    if "$CC" "${SAN_FLAGS[@]}" "${INC[@]}" "$t" \
            "$REPO_ROOT/tests/unit/test_framework.c" "${OBJS[@]}" \
            -lm -o "$WORK/$name" 2>"$WORK/out/$name.build.txt"; then
        "$WORK/$name" >"$WORK/out/$name.txt" 2>&1
        stage "unit: $name" $? "$WORK/out/$name.txt"
    else
        stage "unit: $name (build)" 1 "$WORK/out/$name.build.txt"
    fi
done

# ── suites against the sanitized lua++ ──────────────────────────────
SAN_BIN="$WORK/lua++"
"$REPO_ROOT/tests/golden/run_golden.sh" "$SAN_BIN" >"$WORK/out/golden.txt" 2>&1
stage "golden tests" $? "$WORK/out/golden.txt"

"$REPO_ROOT/tests/integration/run_libraries.sh" "$SAN_BIN" >"$WORK/out/libs.txt" 2>&1
stage "stdlib integration" $? "$WORK/out/libs.txt"

"$REPO_ROOT/tests/integration/run_repl_checks.sh" "$SAN_BIN" >"$WORK/out/repl.txt" 2>&1
stage "REPL checks" $? "$WORK/out/repl.txt"

"$REPO_ROOT/tests/integration/run_modules.sh" "$SAN_BIN" >"$WORK/out/modules.txt" 2>&1
stage "module checks" $? "$WORK/out/modules.txt"

"$REPO_ROOT/tests/integration/run_bytelevel.sh" "$SAN_BIN" >"$WORK/out/bytelevel.txt" 2>&1
stage "byte-level checks" $? "$WORK/out/bytelevel.txt"

"$REPO_ROOT/tests/integration/run_cli.sh" "$SAN_BIN" >"$WORK/out/cli.txt" 2>&1
stage "command-line checks" $? "$WORK/out/cli.txt"

# Seeded mutants of every real .lpp file: broken input is where memory errors
# live, and none of the stages above feeds the compiler any. The sanitizers
# watch (their reports are collected below); crashes and hangs fail the stage.
LPP_ULIMIT_V=unlimited "$REPO_ROOT/tests/lppdb/run_detection_baseline.sh" "$SAN_BIN" 300 7 >"$WORK/out/mutants.txt" 2>&1
stage "seeded mutants (300)" $? "$WORK/out/mutants.txt"

# The reporters quote hostile files into fixed buffers: that is exactly
# where an out-of-bounds write would be. diag_dump is built with the
# sanitizers and validate_reports.py checks every report of 300 hostile
# mutants and 200 column cases (hostile and multi-byte text before the
# diagnostic) with an independent parser.
if "$CC" "${SAN_FLAGS[@]}" "${INC[@]}" "$REPO_ROOT/tests/integration/diag_dump.c" \
        "${OBJS[@]}" -lm -o "$WORK/diag_dump" 2>"$WORK/out/diag_dump.build.txt"; then
    (
        FILES=$(find "$REPO_ROOT" -name '*.lpp' -not -path '*/luajit/*' -not -path '*/.git/*' | sort)
        python3 "$REPO_ROOT/tests/lppdb/mutate.py" --seed 5 --count 300 --hostile --out "$WORK/rm" $FILES >/dev/null &&
        python3 "$REPO_ROOT/tests/lppdb/gen_column_cases.py" "$WORK/rc" 200 9 >/dev/null &&
        python3 "$REPO_ROOT/tests/integration/validate_reports.py" "$WORK/diag_dump" "$WORK"/rm/*.lpp "$WORK"/rc/*.lpp
    ) >"$WORK/out/reporters.txt" 2>&1
    stage "reporters over hostile files (500)" $? "$WORK/out/reporters.txt"
    # lppdb check must print, byte for byte, what the sanitized diag_dump prints --
    # through the sanitized lppdb, on hostile files, in all three formats.
    DIAG_DUMP="$WORK/diag_dump" LPP_ULIMIT_V=unlimited "$REPO_ROOT/tests/integration/run_lppdb.sh" \
        "$WORK/lppdb" 120 5 >"$WORK/out/lppdb.txt" 2>&1
    stage "lppdb (check == diag_dump, interp, command line)" $? "$WORK/out/lppdb.txt"
    # parser recovery on seeded mutants: no crash or hang under the sanitizers, and the first
    # diagnostic is still the one the fail-fast parser reports
    python3 "$REPO_ROOT/tests/lppdb/measure_recovery.py" "$WORK/diag_dump" 300 7 >"$WORK/out/recovery.txt" 2>&1
    stage "parser recovery over seeded mutants" $? "$WORK/out/recovery.txt"
else
    stage "reporters (build)" 1 "$WORK/out/diag_dump.build.txt"
fi

# ── any sanitizer report, from any stage, is a failure ─────────────
shopt -s nullglob
reports=("$WORK"/logs/*)
if [[ ${#reports[@]} -gt 0 ]]; then
    stage_fail=$((stage_fail + 1))
    echo "  FAIL  sanitizer reports were written (${#reports[@]} file(s)); first one:"
    head -n 25 "${reports[0]}" | sed 's/^/        /'
else
    echo "  PASS  no sanitizer reports"
fi

echo
echo "════════════════════════════════════════"
if [[ $stage_fail -eq 0 ]]; then
    echo " Sanitizer sweep: clean"
else
    echo " Sanitizer sweep: $stage_fail stage(s) FAILED"
fi
echo "════════════════════════════════════════"
[[ $stage_fail -eq 0 ]]
