#!/usr/bin/env bash
#
# tests/lppdb/run_detection_baseline.sh [LUAPP_BIN] [count] [seed]
#
# Measures what the compiler does with inputs nobody wrote by hand: seeded
# mutants of every real .lpp file (mutate.py), each compiled in --dump mode
# (nothing is executed), under a memory limit and a time limit. The command that
# prints the generated Lua is `emit` (it was called --dump before checkpoint 4; an
# older binary is detected and driven with --dump).
#
#   rejected        stdout empty and a diagnostic on stderr   (detected)
#   accepted_ok     Lua came out and LuaJIT loads it          (accepted)
#   accepted_bad    Lua came out and LuaJIT REFUSES it        (FALSE ACCEPT:
#                   the compiler said fine and was wrong -- the free oracle)
#   crash / hang    killed by a signal, or still running after 10 s
#
# (Rejection is read from stdout/stderr, not from the exit code: the old --dump
# exited 0 on a parse error and the new emit exits 1; both leave stdout empty.)
#
# crash+hang must be 0: that is the hard check (a malformed file must never
# take the compiler down). The false-accept rate is a recorded baseline that
# the lppdb checker (L1) has to push down, never a number to talk around.
# Memory is capped with ulimit -v so a runaway allocation fails fast instead
# of taking the machine with it (LPP_ULIMIT_V=unlimited for a sanitized binary,
# whose shadow memory needs the address space).
#
# Exit code: 0 if no mutant crashed or hung.

set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT" || exit 1
BIN="${1:-./lua++}"; COUNT="${2:-1500}"; SEED="${3:-7}"
[[ -x "$BIN" ]] || { echo "error: lua++ binary not found: $BIN" >&2; exit 1; }
BIN="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")"
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
VERB=emit; "$BIN" help > /dev/null 2>&1 < /dev/null || VERB=--dump

gcc -O2 -w -I luajit/src tests/lppdb/luaload_check.c luajit/src/libluajit.a -lm -ldl -o "$WORK/luaload" 2>/dev/null \
    || { echo "error: could not build luaload_check (is luajit/src/libluajit.a built? run make luajit)" >&2; exit 1; }
FILES=$(find . -name '*.lpp' -not -path './luajit/*' -not -path './.git/*' | sort)
python3 tests/lppdb/mutate.py --seed "$SEED" --count "$COUNT" --out "$WORK/m" $FILES > /dev/null || exit 1

rejected=0; ok=0; bad=0; crash=0; hang=0; total=0
: > "$WORK/bad.txt"; : > "$WORK/crash.txt"; : > "$WORK/badops.txt"
while IFS=$'\t' read -r name op src; do
    total=$((total + 1))
    f="$WORK/m/$name"
    ( ulimit -v "${LPP_ULIMIT_V:-2000000}"; timeout 10 "$BIN" "$VERB" "$f" > "$WORK/out" 2> "$WORK/err" ) < /dev/null; rc=$?
    if   [[ $rc -eq 124 ]]; then hang=$((hang + 1));  echo "hang   $name $op $src (rc=$rc)" >> "$WORK/crash.txt"
    elif [[ $rc -ge 128 ]]; then crash=$((crash + 1)); echo "crash  $name $op $src (rc=$rc)" >> "$WORK/crash.txt"
    elif [[ ! -s "$WORK/out" && -s "$WORK/err" ]]; then rejected=$((rejected + 1))
    else
        if "$WORK/luaload" "$WORK/out" 2> "$WORK/lerr"; then ok=$((ok + 1))
        else bad=$((bad + 1)); echo "$op" >> "$WORK/badops.txt"; echo "$name $op $src :: $(head -1 "$WORK/lerr" | cut -c1-110)" >> "$WORK/bad.txt"; fi
    fi
done < "$WORK/m/manifest.tsv"

pct() { awk -v a="$1" -v b="$2" 'BEGIN{printf "%.1f", (b ? 100*a/b : 0)}'; }
echo "mutants: $total (seed $SEED)   binary: $BIN"
echo "  rejected (diagnosed):        $rejected  ($(pct $rejected $total)%)"
echo "  accepted, Lua loads:         $ok  ($(pct $ok $total)%)"
echo "  accepted, Lua REFUSED:       $bad  ($(pct $bad $total)%)   <- false accepts"
echo "  crashed or hung:             $((crash + hang))"
accepted=$((ok + bad))
echo "  false accepts among accepted: $bad/$accepted  ($(pct $bad $accepted)%)"
if [[ -s "$WORK/crash.txt" ]]; then echo ""; echo "crashes/hangs (regenerate with: mutate.py --seed $SEED --count $COUNT):"; head -12 "$WORK/crash.txt" | sed 's/^/  /'; fi
if [[ -s "$WORK/bad.txt" ]]; then
    echo ""; echo "false accepts by mutation operator:"
    sort "$WORK/badops.txt" | uniq -c | sort -rn | head -7 | sed 's/^/  /'
    echo ""; echo "first false accepts:"; head -6 "$WORK/bad.txt" | sed 's/^/  /'
fi
echo ""
echo "========================================"
echo " Detection baseline: $((crash + hang)) crashes/hangs in $total mutants"
echo "========================================"
exit $(( (crash + hang) > 0 ? 1 : 0 ))
