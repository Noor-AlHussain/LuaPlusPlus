#!/usr/bin/env bash
#
# tests/integration/run_repl_checks.sh — smoke-test the REPL's
# stateful behavior by piping a scripted session into `lua++` (no
# arguments) and checking the output contains what's expected.
#
# This exists specifically to guard the Part 19 fix where top-level
# `var`/`Class` declarations were made to persist as Lua globals in
# REPL mode (see emit_var_decl() in emit_stmt.c and
# emit_class_header() in emit_class.c) — before that fix, a variable
# defined on one REPL line was always "nil" by the next line. It also
# covers the `history`/`!N`/`:type` commands added in the same part.
#
# Usage:
#   ./run_repl_checks.sh /path/to/lua++
#
# Exit code: 0 if every check's expected string appears in the
# session's combined stdout+stderr, 1 otherwise.

set -uo pipefail

LUAPP_BIN="${1:-./build/lua++}"

if [[ ! -x "$LUAPP_BIN" ]]; then
    echo "error: lua++ binary not found or not executable: $LUAPP_BIN" >&2
    exit 1
fi

fail=0
check_count=0

# run_check <description> <repl_input> <expected_substring>
run_check() {
    local desc="$1" input="$2" expected="$3"
    check_count=$((check_count + 1))
    local output
    output="$(printf '%s\nexit\n' "$input" | timeout 5 "$LUAPP_BIN" 2>&1)"
    if [[ "$output" == *"$expected"* ]]; then
        echo "  PASS  $desc"
    else
        fail=$((fail + 1))
        echo "  FAIL  $desc"
        echo "        expected to find: $expected"
        echo "        --- full session output ---"
        echo "$output" | sed 's/^/        /'
    fi
}

run_check "top-level var persists across separate inputs" \
    $'var x = 10\nPRINT x * 2' \
    "20"

run_check "top-level Class persists and is instantiable later" \
    $'Class Counter\n  var total = 0\n  func inc() self.total = self.total + 1 end\nend\nvar c = new Counter()\nc:inc()\nc:inc()\nPRINT c.total' \
    "2"

run_check "closures over a nested var still work (locals stay local)" \
    $'func makeCounter()\n  var count = 0\n  func increment()\n    count = count + 1\n    return count\n  end\n  return increment\nend\nvar inc = makeCounter()\nPRINT inc()\nPRINT inc()\nPRINT inc()' \
    "3"

run_check "history command lists a previously entered line" \
    $'var a = 1\nhistory' \
    "var a = 1"

run_check "!N re-runs a previous history entry" \
    $'var a = 5\nPRINT a\n!1\nPRINT a' \
    "5"

run_check ":type reports the runtime type of an expression" \
    $'var a = 5\n:type a' \
    "number"

echo ""
echo "════════════════════════════════════════"
echo " REPL checks: $((check_count - fail))/$check_count passed"
echo "════════════════════════════════════════"

exit $((fail > 0 ? 1 : 0))
