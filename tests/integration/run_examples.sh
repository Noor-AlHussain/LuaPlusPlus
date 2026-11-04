#!/usr/bin/env bash
# run_examples.sh -- every program in examples/ works on the shipped binaries.
#
# For each examples/<name>.lpp:
#   - lppdb check says "no errors"
#   - lua++ run exits 0 and prints exactly tests/examples/<name>.expected
#   - lppdb interp (the tree-walk oracle) prints the same, unless tests/examples/<name>.interp-skip
#     exists: its one line says why the interpreter cannot run the example yet
# An example without an expected file fails, and so does an expected file
# without an example, so a new example cannot skip the check.
#
# usage: tests/integration/run_examples.sh [path/to/lua++] [path/to/lppdb]
cd "$(dirname "$0")/../.." || exit 2
LUAPP=${1:-build/lua++}
LPPDB=${2:-build/lppdb}
pass=0; fail=0
ok()  { pass=$((pass + 1)); echo "  PASS  $1"; }
bad() { fail=$((fail + 1)); echo "  FAIL  $1"; }
out=$(mktemp); trap 'rm -f "$out"' EXIT

for f in examples/*.lpp; do
    n=$(basename "$f" .lpp)
    exp="tests/examples/$n.expected"
    if [ ! -f "$exp" ]; then bad "$n: no $exp"; continue; fi
    if "$LPPDB" check "$f" > "$out" 2>&1; then ok "$n: lppdb check is clean"
    else bad "$n: lppdb check failed: $(head -1 "$out")"; fi
    "$LUAPP" run "$f" > "$out" 2>&1; rc=$?
    if [ $rc -ne 0 ]; then bad "$n: lua++ run exited $rc: $(head -1 "$out")"
    elif ! cmp -s "$out" "$exp"; then bad "$n: lua++ run printed something else than $exp"
    else ok "$n: lua++ run prints the expected output"; fi
    if [ -s "tests/examples/$n.interp-skip" ]; then
        echo "  SKIP  $n: lppdb interp: $(head -n 1 "tests/examples/$n.interp-skip")"
    else
        "$LPPDB" interp "$f" > "$out" 2>&1; rc=$?
        if [ $rc -ne 0 ] || ! cmp -s "$out" "$exp"; then bad "$n: lppdb interp disagrees with the JIT"
        else ok "$n: lppdb interp agrees"; fi
    fi
done
for exp in tests/examples/*.expected; do
    n=$(basename "$exp" .expected)
    [ -f "examples/$n.lpp" ] || bad "$exp has no examples/$n.lpp"
done
for skip in tests/examples/*.interp-skip; do
    [ -e "$skip" ] || continue
    n=$(basename "$skip" .interp-skip)
    [ -f "examples/$n.lpp" ] || bad "$skip has no examples/$n.lpp"
done
echo "Example checks: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
