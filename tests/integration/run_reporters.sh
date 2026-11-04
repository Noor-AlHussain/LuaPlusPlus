#!/usr/bin/env bash
#
# tests/integration/run_reporters.sh [count] [seed]
#
# The three reporters (human, JSON, SARIF) over files nobody wrote by hand
# (Part 25 checkpoint 3 / L0.2): the seeded corpus, every real .lpp file, and
# `count` seeded mutants made with --hostile (control bytes, bidi characters,
# invalid UTF-8, multi-byte text, BOMs, CRLF), and 800 generated column cases
# (gen_column_cases.py) that put such text before the diagnostic on its own line. validate_reports.py checks each
# report with an independent parser and an independent reading of the file
# (see its header): valid JSON, SARIF shape, every region cross-checked
# against the file bytes, and human text that is safe to print.
#
# Exit code: 0 if every report of every file is valid.

set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT" || exit 1
COUNT="${1:-1500}"; SEED="${2:-5}"
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT

LIB=$(find src -name '*.c' ! -name 'main*.c' | sort)
gcc -O2 -w -I src -I src/transpiler2 -I luajit/src tests/integration/diag_dump.c $LIB \
    -o "$WORK/diag_dump" -lm || { echo "error: could not build diag_dump" >&2; exit 1; }

FILES=$(find . -name '*.lpp' -not -path './luajit/*' -not -path './.git/*' | sort)
python3 tests/lppdb/mutate.py --seed "$SEED" --count "$COUNT" --hostile --out "$WORK/m" $FILES > /dev/null || exit 1
# the byte-level findings are reported before parsing; make sure those paths are covered too
python3 tests/lppdb/gen_column_cases.py "$WORK/c" 800 9 > /dev/null || exit 1     # hostile and multi-byte text BEFORE the diagnostic
printf 'var a = 1\nvar b\0 = 2\n' > "$WORK/m/nul_byte.lpp"
printf '\377\376v\000a\000r\000' > "$WORK/m/utf16.lpp"
printf '\357\273\277var = 5\n' > "$WORK/m/bom_then_error.lpp"

python3 tests/integration/validate_reports.py "$WORK/diag_dump" $FILES "$WORK"/m/*.lpp "$WORK"/c/*.lpp
rc=$?
echo ""
echo "========================================"
if [[ $rc -eq 0 ]]; then echo " Reporter checks: every report valid and cross-checked"
else echo " Reporter checks: FAILED"; fi
echo "========================================"
exit $rc
