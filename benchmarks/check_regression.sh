#!/usr/bin/env bash
#
# benchmarks/check_regression.sh — fail CI if the core hot-loop
# benchmark regresses past a generous threshold.
#
# This intentionally checks only one cheap, stable workload (not the
# full bench_main.c suite, which would make CI flaky on shared
# runners) — a 1,000,000-iteration sum loop through transpiler2 +
# LuaJIT. Historical baseline is ~10ms; CI runners are noisier than a
# dedicated machine, so the threshold below is set generously to
# avoid false positives while still catching a real regression (e.g.
# accidentally falling back to the legacy interpreter, or a pessimization
# that makes the JIT bail out of the hot loop).
#
# Usage:
#   ./check_regression.sh /path/to/lua++

set -euo pipefail

LUAPP_BIN="${1:-./build/lua++}"

# Generous upper bound in milliseconds. The real number on a quiet
# machine is ~10ms; CI runners can be 5-10x slower under load, and
# process-spawn overhead alone is often a few ms, so 500ms gives wide
# margin while still catching an order-of-magnitude regression (e.g.
# silently falling back to the ~2500ms tree-walk interpreter).
THRESHOLD_MS=500

if [[ ! -x "$LUAPP_BIN" ]]; then
    echo "error: lua++ binary not found or not executable: $LUAPP_BIN" >&2
    exit 1
fi

WORKLOAD='var sum = 0
FOR i = 1, 1000000 DO sum = sum + i END
PRINT sum'

start_ns=$(date +%s%N)
result=$("$LUAPP_BIN" eval "$WORKLOAD")
end_ns=$(date +%s%N)

elapsed_ms=$(( (end_ns - start_ns) / 1000000 ))

echo "Workload: 1,000,000-iteration sum loop"
echo "Result:   $result"
echo "Elapsed:  ${elapsed_ms}ms (threshold: ${THRESHOLD_MS}ms)"

if [[ "$result" != "500000500000" ]]; then
    echo "FAIL: incorrect result (expected 500000500000)"
    exit 1
fi

if (( elapsed_ms > THRESHOLD_MS )); then
    echo "FAIL: performance regression — ${elapsed_ms}ms exceeds ${THRESHOLD_MS}ms threshold"
    exit 1
fi

echo "OK: within performance threshold"
exit 0
