#!/usr/bin/env bash
#
# tests/integration/run_libraries.sh — run every src/libraries/**/*.lpp
# file's embedded test suite against a given lua++ binary.
#
# IMPORTANT: "PASS" here means the file parsed, transpiled, and ran to
# completion without a runtime error or timeout — NOT that its logic
# was verified correct. Only 23 of the 53 stdlib files currently
# contain real assert()-based self-checks (particle.lpp,
# ui_framework.lpp, input.lpp, ecs.lpp, gameloop.lpp, scene.lpp,
# tween.lpp, random.lpp, quaternion.lpp, save.lpp, utility_ai.lpp,
# inventory.lpp, console.lpp, localization.lpp, rpc.lpp, dialogue.lpp,
# quest.lpp, palette.lpp, softbody.lpp, dsp.lpp, matrix4.lpp,
# perception.lpp, validation.lpp); the rest have no embedded assertions at all, so a PASS
# for them only means "didn't crash," which is a much weaker
# guarantee. Silent-but-wrong output (as opposed to a crash) will not
# be caught by this script for those files. See
# docs/stdlib-reference.md's status note and CHANGELOG.md for the
# current, honest picture, and tests/golden/ for behavior that *is*
# verified byte-for-byte.
#
# Each library file that does have assert() checks is expected to run
# them at the bottom and exit non-zero on failure (the same convention
# used by tests/integration/*.lpp). This script aggregates results
# across the whole standard library and prints a pass/fail summary —
# CI fails the build if any file regresses below the known-good
# baseline.
#
# Usage:
#   ./run_libraries.sh /path/to/lua++
#
# Exit code: 0 if pass-count >= baseline, 1 otherwise.

set -uo pipefail

LUAPP_BIN="${1:-./build/lua++}"
TIMEOUT_SECS=10

# Known-good baseline as of Part 21 — CI fails if we regress below
# this. Raise it deliberately whenever a previously-failing file is
# fixed or a new library file is added; never lower it to make a red
# build green.
BASELINE_PASS=53

if [[ ! -x "$LUAPP_BIN" ]]; then
    echo "error: lua++ binary not found or not executable: $LUAPP_BIN" >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
LIB_DIR="$REPO_ROOT/src/libraries"

pass=0
fail=0
timeout_count=0
failed_files=()

while IFS= read -r -d '' file; do
    rel="${file#"$REPO_ROOT"/}"
    if timeout "$TIMEOUT_SECS" "$LUAPP_BIN" "$file" >/tmp/lpp_lib_out.$$ 2>&1; then
        pass=$((pass + 1))
        echo "  PASS  $rel"
    else
        rc=$?
        if [[ $rc -eq 124 ]]; then
            timeout_count=$((timeout_count + 1))
            echo "  TIMEOUT  $rel"
        else
            fail=$((fail + 1))
            echo "  FAIL  $rel"
            sed 's/^/        /' /tmp/lpp_lib_out.$$ | tail -3
        fi
        failed_files+=("$rel")
    fi
    rm -f /tmp/lpp_lib_out.$$
done < <(find "$LIB_DIR" -name "*.lpp" -print0 | sort -z)

total=$((pass + fail + timeout_count))

echo ""
echo "════════════════════════════════════════"
echo " PASS: $pass   FAIL: $fail   TIMEOUT: $timeout_count   / $total"
echo "════════════════════════════════════════"

if [[ $pass -lt $BASELINE_PASS ]]; then
    echo ""
    echo "REGRESSION: $pass passing is below baseline of $BASELINE_PASS"
    echo "Failed/timed-out files:"
    printf '  - %s\n' "${failed_files[@]}"
    exit 1
fi

echo ""
echo "OK: $pass >= baseline of $BASELINE_PASS"
exit 0
