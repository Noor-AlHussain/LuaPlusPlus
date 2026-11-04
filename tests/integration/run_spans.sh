#!/usr/bin/env bash
#
# tests/integration/run_spans.sh -- span fidelity of every AST node, measured
# over every real .lpp file in the repository (Part 25 / L0.1).
#
# Why this exists: a diagnostic, a checker rule or an editor integration is
# only as precise as the node spans underneath it. This runs span_check.c
# (invariants S1..S5, see its header) over the standard library, the golden
# cases and everything else under the repo, and fails on a single violation.
# It does not use the lua++ binary: it links the lexer/parser directly.
#
# Usage:   ./run_spans.sh            (from anywhere; finds the repo itself)
# Exit code: 0 if every node of every file that parses satisfies S1..S5.

set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT" || exit 1

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

LIB=$(find src -name '*.c' ! -name 'main*.c' | sort)
if ! gcc -O2 -w -I src -I src/transpiler2 -I luajit/src \
        tests/integration/span_check.c $LIB -o "$WORK/span_check" -lm 2> "$WORK/build.txt"; then
    cat "$WORK/build.txt" >&2
    echo "error: could not build span_check" >&2
    exit 1
fi

FILES=$(find . -name '*.lpp' -not -path './luajit/*' -not -path './.git/*' | sort)
out=$("$WORK/span_check" $FILES 2>&1); rc=$?
echo "$out"
echo ""
echo "========================================"
if [[ $rc -eq 0 ]]; then
    echo " Span checks: all invariants hold"
else
    echo " Span checks: FAILED"
fi
echo "========================================"
exit $rc
