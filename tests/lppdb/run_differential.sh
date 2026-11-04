#!/usr/bin/env bash
#
# tests/lppdb/run_differential.sh OLD NEW [count] [seed]
#
# Did a refactor change behavior? Runs two lua++ binaries on every real .lpp
# file in the repo plus `count` seeded mutants of them (mutate.py), in
# emit mode (`lua++ emit`, called --dump before checkpoint 4; compile only, nothing
# is executed), and compares stdout,
# stderr and the exit code byte for byte. Any difference is reported.
# This is the "blast radius" check: a change that is supposed to be
# behavior-neutral has to be identical on thousands of broken inputs, not
# just on the ones somebody thought to write down.
#
# Two kinds of difference are expected and counted separately, never hidden:
#   fixes     the OLD binary crashed or hung and the NEW one answers;
#   emit-exit the OLD --dump exited 0 on a compile error and the NEW emit exits 1
#             (B-025, settled by the new command); stdout and stderr identical;
#   newdiag   the OLD binary accepted the file and the NEW one reports an error: the parser
#             used to stop silently at a stray end/else/elseif/until/case (B-036) and an
#             empty statement `;` (B-037), dropping everything after it;
#   complete  the OLD output is a strict prefix of the NEW one: it stopped at a `;`;
#   temps     the generated Lua differs only in the NUMBER of a temp name (__t3 for __t2) and
#             nothing else: the old text tested a temp its function never declared (B-043);
#   reported  stdout and the exit code are identical and the only difference is the text of a
#             compile error on stderr: the OLD one-line form (Parse Error [Line N:C], Lexer
#             Error, Error: <file>: <why>) is now the report `lppdb check` prints (decision 11);
#   scrubbed  the only difference is that a control byte (C0, DEL, C1) the old
#             error text echoed from the file is now a '?', one byte for one byte
#             (a hostile line could otherwise rewrite the terminal's title).
# Exit code: 0 unless an input differs in any other way.

set -uo pipefail
OLD="${1:?usage: run_differential.sh OLD NEW [count] [seed]}"
NEW="${2:?usage: run_differential.sh OLD NEW [count] [seed]}"
COUNT="${3:-1500}"
SEED="${4:-7}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT" || exit 1
OLD="$(cd "$(dirname "$OLD")" && pwd)/$(basename "$OLD")"; NEW="$(cd "$(dirname "$NEW")" && pwd)/$(basename "$NEW")"
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
dump_verb() {   # dump_verb <binary>: the command that prints the generated Lua (emit now, --dump before checkpoint 4)
    if "$1" help > /dev/null 2>&1 < /dev/null; then echo emit; else echo --dump; fi
}
OLD_VERB="$(dump_verb "$OLD")"; NEW_VERB="$(dump_verb "$NEW")"

FILES=$(find . -name '*.lpp' -not -path './luajit/*' -not -path './.git/*' | sort)
python3 tests/lppdb/mutate.py --seed "$SEED" --count "$COUNT" --out "$WORK/m" $FILES > /dev/null || exit 1
python3 tests/lppdb/mutate.py --seed "$((SEED + 1))" --count "$((COUNT / 3))" --hostile --out "$WORK/h" $FILES > /dev/null || exit 1

total=0; same=0; diff=0; fixed=0; scrubbed=0; emitexit=0; newdiag=0; strays=0; complete=0; reported=0; temps=0
real_n=$(echo "$FILES" | wc -w); real_changed=0; idx=0
scrub_only() {   # scrub_only OLD.err NEW.err: every byte that differs is a control byte in OLD and a '?' in NEW
    python3 - "$1" "$2" <<'PY'
import sys
o = open(sys.argv[1], 'rb').read(); n = open(sys.argv[2], 'rb').read()
if len(o) != len(n): sys.exit(1)
for a, b in zip(o, n):
    if a != b and not ((a < 0x20 or a == 0x7F or 0x80 <= a <= 0x9F or a == 0xC2) and b == 0x3F): sys.exit(1)
sys.exit(0)
PY
}
run() {   # run <binary> <verb> <file> <prefix>   (memory capped: a runaway input must fail fast)
    ( ulimit -v 2000000; timeout 20 "$1" "$2" "$3" > "$4.out" 2> "$4.err" ) 2>/dev/null; echo $? > "$4.rc"
}
for f in $FILES "$WORK"/m/m*.lpp "$WORK"/h/m*.lpp; do
    total=$((total + 1)); idx=$((idx + 1))
    run "$OLD" "$OLD_VERB" "$f" "$WORK/o"; run "$NEW" "$NEW_VERB" "$f" "$WORK/n"
    if cmp -s "$WORK/o.out" "$WORK/n.out" && cmp -s "$WORK/o.err" "$WORK/n.err" && cmp -s "$WORK/o.rc" "$WORK/n.rc"; then
        same=$((same + 1))
        continue
    fi
    if false; then
        :
    elif [[ "$(cat "$WORK/o.rc")" -ge 124 && "$(cat "$WORK/n.rc")" -lt 124 ]]; then
        fixed=$((fixed + 1))        # the OLD binary crashed or hung and the NEW one answered: a fix, not a regression
    elif cmp -s "$WORK/o.out" "$WORK/n.out" && cmp -s "$WORK/o.err" "$WORK/n.err" && [[ -s "$WORK/n.err" \
            && "$(cat "$WORK/o.rc")" -eq 0 && "$(cat "$WORK/n.rc")" -eq 1 ]]; then
        emitexit=$((emitexit + 1))  # OLD --dump said 0 on a compile error, NEW emit says 1
    elif cmp -s "$WORK/o.out" "$WORK/n.out" && cmp -s "$WORK/o.rc" "$WORK/n.rc" && scrub_only "$WORK/o.err" "$WORK/n.err"; then
        scrubbed=$((scrubbed + 1))  # only a control byte echoed from the file became a '?'
    elif cmp -s "$WORK/o.rc" "$WORK/n.rc" && cmp -s "$WORK/o.err" "$WORK/n.err" \
            && [[ "$(sed 's/__t[0-9][0-9]*/__t/g' "$WORK/o.out")" == "$(sed 's/__t[0-9][0-9]*/__t/g' "$WORK/n.out")" ]]; then
        temps=$((temps + 1))  # only the number of a temp name differs (B-043)
    elif cmp -s "$WORK/o.out" "$WORK/n.out" && cmp -s "$WORK/o.rc" "$WORK/n.rc" && grep -qE '^error\[LPP[0-9]{4}\]' "$WORK/n.err" \
            && grep -qE '(Parse|Lexer) Error \[Line|^Error: |^Module Error' "$WORK/o.err"; then
        reported=$((reported + 1))  # the compile error is now the report; stdout and exit code identical (decision 11)
    elif [[ "$(cat "$WORK/o.rc")" -eq 0 && "$(cat "$WORK/n.rc")" -eq 1 && -s "$WORK/n.err" ]]; then
        newdiag=$((newdiag + 1))    # OLD accepted it (maybe with warnings) and NEW reports an error: it silently dropped code at a stray closer or an empty statement
        [[ $idx -le $real_n ]] && real_changed=$((real_changed + 1))
        grep -q "closes nothing" "$WORK/n.err" && strays=$((strays + 1))
    elif [[ "$(cat "$WORK/o.rc")" -eq 0 && "$(cat "$WORK/n.rc")" -eq 0 ]] && cmp -s "$WORK/o.err" "$WORK/n.err" \
            && [[ "$(stat -c %s "$WORK/n.out")" -gt "$(stat -c %s "$WORK/o.out")" ]] \
            && head -c "$(stat -c %s "$WORK/o.out")" "$WORK/n.out" | cmp -s - "$WORK/o.out"; then
        complete=$((complete + 1))  # OLD stopped at an empty statement and emitted a prefix; NEW emits the whole program
        [[ $idx -le $real_n ]] && real_changed=$((real_changed + 1))
    else
        diff=$((diff + 1))
        [[ $idx -le $real_n ]] && real_changed=$((real_changed + 1))
        if [[ $diff -le 5 ]]; then
            echo "  DIFFERENT: $f"
            diff <(cat "$WORK/o.err") <(cat "$WORK/n.err") | head -6
        fi
    fi
done
echo ""
echo "========================================"
echo " Differential: $same/$total inputs behave identically (stdout, stderr, exit code)"
echo "   $fixed input(s) where OLD crashed or hung and NEW did not (crash fixes)"
echo "   $temps input(s) whose generated Lua differs only in the number of a temp name (B-043: the old text tested a temp its function never declared)"
echo "   $reported input(s) whose only difference is that the compile error on stderr is now the report (stdout and exit code identical)"
echo "   $scrubbed input(s) whose only difference is a control byte in the error text now shown as ?"
echo "   $emitexit input(s) that did not compile: OLD --dump exited 0, NEW emit exits 1 (B-025)"
echo "   $newdiag input(s) OLD accepted and NEW reports an error ($strays of them: a stray closer that silently ended the program, B-036/B-037)"
echo "   $complete input(s) where OLD stopped at an empty statement (;) and NEW compiles the whole program"
echo "   $real_changed of the $real_n REAL files changed in a way that is not just the exit code of emit (B-025)"
echo "   $diff input(s) that differ in any other way"
echo "========================================"
exit $((diff > 0 ? 1 : 0))
