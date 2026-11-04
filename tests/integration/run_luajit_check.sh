#!/usr/bin/env bash
#
# tests/integration/run_luajit_check.sh — test luajit/check-arch.sh, the
# guard `make` runs (Part 24 checkpoints 8-9) to catch a libluajit.a that
# was built for a different platform than the machine doing the build.
# (The platform-library selection around it is tested by run_luajit_build.sh.)
#
# Self-contained on purpose: every archive here is built by THIS
# machine's own `cc` and `ar`, never the checked-in libluajit.a. That
# archive is prebuilt for one platform, so a test that used it would
# (correctly!) fail on any other — which is the very thing the guard
# exists to report, and the wrong thing for a test to trip over.
#
# The wrong-format archive is made by rewriting the ELF machine field
# of a good object, so that case is only implemented for ELF (Linux,
# Android/Termux, BSDs) and is reported as SKIP elsewhere (macOS).
#
# Usage:
#   ./tests/integration/run_luajit_check.sh
#   CC=clang ./tests/integration/run_luajit_check.sh
#
# Exit code: 0 if every check passed (skips don't count as failures).

set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
GUARD="$REPO_ROOT/luajit/check-arch.sh"
CC="${CC:-cc}"

if [[ ! -f "$GUARD" ]]; then
    echo "error: guard script not found: $GUARD" >&2
    exit 1
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

pass=0
fail=0
skip=0

report_pass() { pass=$((pass + 1)); echo "  PASS  $1"; }
report_skip() { skip=$((skip + 1)); echo "  SKIP  $1"; }
report_fail() {
    fail=$((fail + 1))
    echo "  FAIL  $1"
    shift
    local line
    for line in "$@"; do echo "        $line"; done
}

# run_guard <archive> [compiler] -> sets G_CODE, G_ERR
run_guard() {
    G_ERR="$(sh "$GUARD" "$1" "${2:-$CC}" 2>&1 >/dev/null)"
    G_CODE=$?
}

echo "check-arch.sh checks (CC=$CC)"

# ── fixtures: a good archive, built by this machine ─────────────────
printf 'void *luaL_newstate(void) { return (void *)1; }\n' > "$WORK/good.c"
if ! "$CC" -c -o "$WORK/good.o" "$WORK/good.c" 2>"$WORK/fixture.log" \
   || ! ar rcs "$WORK/good.a" "$WORK/good.o" 2>>"$WORK/fixture.log"; then
    echo "error: couldn't build the good-archive fixture with '$CC' + ar:" >&2
    cat "$WORK/fixture.log" >&2
    exit 1
fi

# ── fixture: a wrong-format archive (ELF only) ───────────────────────
BAD_OK=0
magic="$(od -An -tx1 -N4 "$WORK/good.o" | tr -d ' \n')"
endian="$(od -An -tu1 -j5 -N1 "$WORK/good.o" | tr -d ' \n')"
if [[ "$magic" == "7f454c46" && "$endian" == "1" ]]; then
    # Point e_machine (2 bytes at offset 18) at an architecture other
    # than this machine's: AArch64 (0xB7) unless it already is, then
    # x86-64 (0x3E).
    cur="$(od -An -tx1 -j18 -N1 "$WORK/good.o" | tr -d ' \n')"
    if [[ "$cur" == "b7" ]]; then new='\076'; else new='\267'; fi
    cp "$WORK/good.o" "$WORK/bad.o"
    printf "$new\\000" | dd of="$WORK/bad.o" bs=1 seek=18 count=2 conv=notrunc 2>/dev/null
    ar rcs "$WORK/bad.a" "$WORK/bad.o"
    BAD_OK=1
fi

# ── 1. a good archive passes silently ───────────────────────────────
run_guard "$WORK/good.a"
if [[ $G_CODE -eq 0 && -z "$G_ERR" ]]; then
    report_pass "an archive this machine can link passes, silently"
else
    report_fail "an archive this machine can link passes, silently" \
        "exit $G_CODE, stderr: $G_ERR"
fi

# ── 2. a wrong-format archive is fatal, with the actionable message ─
if [[ $BAD_OK -ne 1 ]]; then
    report_skip "a wrong-format archive is fatal (only implemented for little-endian ELF objects)"
else
    run_guard "$WORK/bad.a"
    if [[ $G_CODE -eq 1 && "$G_ERR" == *"can't be linked on this machine"* \
          && "$G_ERR" == *"build official LuaJIT"* ]]; then
        report_pass "a wrong-format archive is fatal, with the actionable message"
    else
        report_fail "a wrong-format archive is fatal, with the actionable message" \
            "expected exit 1 and the ERROR text; got exit $G_CODE" \
            "stderr: ${G_ERR:0:300}"
    fi
fi

# ── 3. a toolchain that can't link anything is never blamed ─────────
run_guard "$WORK/good.a" "no-such-compiler-xyz"
if [[ $G_CODE -eq 0 && -z "$G_ERR" ]]; then
    report_pass "a toolchain that can't link a trivial program: silent, exit 0"
else
    report_fail "a toolchain that can't link a trivial program: silent, exit 0" \
        "exit $G_CODE, stderr: $G_ERR"
fi

# ── 4. a missing archive is the Makefile's own branch, not ours ─────
run_guard "$WORK/does-not-exist.a"
if [[ $G_CODE -eq 0 && -z "$G_ERR" ]]; then
    report_pass "a missing archive: silent, exit 0"
else
    report_fail "a missing archive: silent, exit 0" \
        "exit $G_CODE, stderr: $G_ERR"
fi

# ── 5. an unrelated link failure only warns, never blocks ───────────
printf '!<arch>\n' > "$WORK/empty.a"
run_guard "$WORK/empty.a"
if [[ $G_CODE -eq 0 && "$G_ERR" == *"WARNING"* ]]; then
    report_pass "a probe failure that isn't a format mismatch: warning only, exit 0"
else
    report_fail "a probe failure that isn't a format mismatch: warning only, exit 0" \
        "expected exit 0 with a WARNING; got exit $G_CODE" \
        "stderr: ${G_ERR:0:300}"
fi

# ── 6. the Makefile's luajit target goes through ensure-lib.sh ──────
if ! command -v make >/dev/null 2>&1; then
    report_skip "the Makefile's luajit target runs luajit/ensure-lib.sh (make not installed)"
else
    plan="$(make -n -C "$REPO_ROOT" luajit 2>&1)"
    if [[ "$plan" == *"ensure-lib.sh"* ]]; then
        report_pass "the Makefile's luajit target runs luajit/ensure-lib.sh"
    else
        report_fail "the Makefile's luajit target runs luajit/ensure-lib.sh" \
            "'make -n luajit' doesn't mention ensure-lib.sh"
    fi
fi

# ── 7. with vendored source next to the archive, the advice is the rebuild command ─
if [[ $BAD_OK -ne 1 ]]; then
    report_skip "vendored-source advice names the rebuild command (needs the ELF fixture)"
else
    mkdir -p "$WORK/vendored"
    : > "$WORK/vendored/Makefile"
    cp "$WORK/bad.a" "$WORK/vendored/libluajit.a"
    run_guard "$WORK/vendored/libluajit.a"
    if [[ $G_CODE -eq 1 && "$G_ERR" == *"make luajit-rebuild"* \
          && "$G_ERR" != *"build official LuaJIT"* ]]; then
        report_pass "with the source vendored beside the archive, the advice is 'make luajit-rebuild'"
    else
        report_fail "with the source vendored beside the archive, the advice is 'make luajit-rebuild'" \
            "exit $G_CODE, stderr: ${G_ERR:0:300}"
    fi
fi

# ── 8. a library that was just built here blames the toolchain, not the platform ─
if [[ $BAD_OK -ne 1 ]]; then
    report_skip "a freshly built library blames the toolchain (needs the ELF fixture)"
else
    G_ERR="$(sh "$GUARD" "$WORK/bad.a" "$CC" fresh 2>&1 >/dev/null)"; G_CODE=$?
    if [[ $G_CODE -eq 1 && "$G_ERR" == *"just built on this machine"* \
          && "$G_ERR" != *"different architecture or OS"* ]]; then
        report_pass "a library that was just built here blames the toolchain, not the platform"
    else
        report_fail "a library that was just built here blames the toolchain, not the platform" \
            "exit $G_CODE, stderr: ${G_ERR:0:300}"
    fi
fi

# ── summary ─────────────────────────────────────────────────────────
echo ""
echo " check-arch.sh checks: $pass passed, $fail failed, $skip skipped"
echo ""
[[ $fail -eq 0 ]]
