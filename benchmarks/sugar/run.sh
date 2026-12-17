#!/usr/bin/env bash
#
# benchmarks/sugar/run.sh [LUAPP_BIN] [RUNS]
#
# What a piece of syntax costs, next to the plain Lua++ that does the same job.
#
# Every program here comes in a pair: the one that uses the syntax and the one that does
# the same work without it (`foo.lpp` and `foo_plain.lpp`). Each runs RUNS times (default
# 5) with `lua++ run --time`; the table shows the median run time, and the ratio of the
# two. A pair whose two programs print different results gets no ratio: it compares
# nothing, and the script exits 1.
#
# The numbers are about THIS machine, this build and these loops (3,000,000 iterations;
# 200,000 for the f-string). Run it on yours and quote it with the header it prints.
#
# Usage:
#   benchmarks/sugar/run.sh                 # uses ./build/lua++, 5 runs
#   benchmarks/sugar/run.sh build/lua++ 9   # another binary, 9 runs

set -uo pipefail

BIN="${1:-./build/lua++}"
RUNS="${2:-5}"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if [[ ! -x "$BIN" ]]; then echo "error: lua++ binary not found or not executable: $BIN" >&2; exit 1; fi
if ! [[ "$RUNS" =~ ^[1-9][0-9]*$ ]]; then echo "error: RUNS must be a positive integer, got: $RUNS" >&2; exit 1; fi

# label | program that uses the syntax | program that does the same without it
PAIRS=(
    'a ?? b (a has a value)|coalesce|coalesce_plain'
    'f() ?? g() (a call, and a right side that is not a plain value)|coalesce_call|coalesce_call_plain'
    'o?.p|safenav_1level|safenav_1level_plain'
    'o?.p?.q|safenav_2levels|safenav_2levels_plain'
    'o?.p?.q ?? 0|safenav_2levels_coalesce|safenav_2levels_plain'
    'c ? 1 : 2 (literal branches)|ternary_literal|ternary_plain'
    'c ? a : b (variable branches)|ternary_variables|ternary_plain'
    's += i|compound_assign|compound_assign_plain'
    'continue|continue|continue_plain'
    'x \|> f|pipeline|pipeline_plain'
    'f"n={i}" against "n=" .. i|fstring|fstring_plain'
)

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# median_ms <program.lpp>: prints the median run time in ms, and leaves the program's stdout in $WORK/out
median_ms() {
    local prog="$1" times=() i t
    for ((i = 0; i < RUNS; i++)); do
        "$BIN" run --time "$prog" > "$WORK/out" 2> "$WORK/err" < /dev/null || return 1
        t=$(sed -n 's/^\[lua++\] \([0-9.]*\) ms$/\1/p' "$WORK/err" | head -n 1)
        [[ -n "$t" ]] || return 1
        times+=("$t")
    done
    printf '%s\n' "${times[@]}" | LC_ALL=C sort -g | sed -n "$(( (RUNS + 1) / 2 ))p"
}

echo "lua++:  $("$BIN" version 2>&1 | head -n 1)"
echo "date:   $(date -u +%Y-%m-%dT%H:%MZ)"
echo "system: $(uname -sm)  /  $(grep -m1 'model name' /proc/cpuinfo 2>/dev/null | sed 's/.*: //' || true)"
echo "runs:   $RUNS per program (median)"
echo
echo "| syntax | with the syntax (ms) | plain Lua++ (ms) | ratio |"
echo "|---|---:|---:|---:|"

status=0
for pair in "${PAIRS[@]}"; do
    IFS='|' read -r label sugar plain <<< "${pair//\\|/@@PIPE@@}"
    label="${label//@@PIPE@@/\\|}"
    s_ms=$(median_ms "$HERE/$sugar.lpp") || { echo "| $label | failed | | |"; status=1; continue; }
    cp "$WORK/out" "$WORK/out_sugar"
    p_ms=$(median_ms "$HERE/$plain.lpp") || { echo "| $label | $s_ms | failed | |"; status=1; continue; }
    if ! cmp -s "$WORK/out_sugar" "$WORK/out"; then
        echo "| $label | $s_ms | $p_ms | the two programs print different results |"; status=1; continue
    fi
    ratio=$(awk -v a="$s_ms" -v b="$p_ms" 'BEGIN { if (b + 0 > 0) printf "%.1fx", a / b; else print "n/a" }')
    echo "| $label | $s_ms | $p_ms | $ratio |"
done
exit $status
