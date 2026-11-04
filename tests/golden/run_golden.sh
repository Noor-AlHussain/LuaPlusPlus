#!/usr/bin/env bash
#
# tests/golden/run_golden.sh — regression-test the transpiler2 pipeline
# by running each tests/golden/cases/NN_name.lpp file through the real
# lua++ binary and diffing its stdout against the matching
# NN_name.expected file byte-for-byte.
#
# This catches the class of bug where generated Lua is syntactically
# valid but semantically wrong (e.g. a swapped ternary condition, or a
# unary `not` silently becoming arithmetic negation) — exactly the
# kind of regression a "does it build" check would miss.
#
# Usage:
#   ./run_golden.sh /path/to/lua++

set -uo pipefail

LUAPP_BIN="${1:-./build/lua++}"

if [[ ! -x "$LUAPP_BIN" ]]; then
    echo "error: lua++ binary not found or not executable: $LUAPP_BIN" >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CASES_DIR="$SCRIPT_DIR/cases"

pass=0
fail=0

for lpp_file in "$CASES_DIR"/*.lpp; do
    [[ -e "$lpp_file" ]] || continue
    base="${lpp_file%.lpp}"
    name="$(basename "$base")"
    expected_file="${base}.expected"

    if [[ ! -f "$expected_file" ]]; then
        echo "  SKIP  $name (no .expected file)"
        continue
    fi

    actual="$("$LUAPP_BIN" "$lpp_file" 2>&1)"
    expected="$(cat "$expected_file")"

    # Normalize away the absolute cases-directory path. Some golden
    # cases deliberately trigger a runtime error to test source-map
    # accuracy (see 20_sourcemap_error_line.lpp): the error message
    # embeds the exact path lua++ was invoked with, which is this
    # script's own $CASES_DIR — an absolute path that differs between
    # a contributor's machine and CI. .expected files reference such
    # cases using the placeholder "<case>" instead of a real path.
    actual_normalized="${actual//$CASES_DIR\//}"
    actual_normalized="${actual_normalized//$name.lpp/<case>}"

    if [[ "$actual_normalized" == "$expected" ]]; then
        pass=$((pass + 1))
        echo "  PASS  $name"
    else
        fail=$((fail + 1))
        echo "  FAIL  $name"
        echo "        --- expected ---"
        echo "$expected" | sed 's/^/        /'
        echo "        --- actual (normalized) ---"
        echo "$actual_normalized" | sed 's/^/        /'
    fi
done

echo ""
echo "════════════════════════════════════════"
echo " Golden tests: $pass passed, $fail failed"
echo "════════════════════════════════════════"

exit $((fail > 0 ? 1 : 0))
