#!/usr/bin/env bash
#
# tests/integration/run_luajit_build.sh — test the per-platform LuaJIT
# library machinery (Part 24 checkpoint 9):
#
#   luajit/build-lib.sh    --print-platform  (the platform key mapping)
#   luajit/ensure-lib.sh   (choose / sync / build / refuse)
#   luajit/build-lib.sh    (a real build; only with --full)
#
# The fast checks never build LuaJIT. The platform mapping is tested for
# machines that aren't this one through the LUAPP_UNAME_S / LUAPP_UNAME_M
# / LUAPP_TRIPLE hooks, and ensure-lib.sh is tested against throwaway
# luajit/ trees whose archives are built by THIS machine's own cc/ar, so
# the result doesn't depend on which platform the checked-in libraries
# were built for. (The link guard itself is run_luajit_check.sh.)
#
# --full also runs a real build of the vendored LuaJIT source into a
# temp directory (about 20s on one core), checks what it installs, and
# checks that asking again without --force changes nothing.
#
# Usage:
#   ./tests/integration/run_luajit_build.sh
#   ./tests/integration/run_luajit_build.sh --full
#   CC=clang ./tests/integration/run_luajit_build.sh
#
# Exit code: 0 if every check passed (skips don't count as failures).

set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
LJ="$REPO_ROOT/luajit"
CC="${CC:-cc}"
FULL=0
[[ "${1:-}" == "--full" ]] && FULL=1

for f in build-lib.sh ensure-lib.sh check-arch.sh; do
    [[ -f "$LJ/$f" ]] || { echo "error: $LJ/$f not found" >&2; exit 1; }
done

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

echo "LuaJIT per-platform library checks (CC=$CC)"

# ── 1. the platform key mapping ─────────────────────────────────────
# platform_for <uname -s> <uname -m> <compiler triple> -> prints the key
platform_for() {
    LUAPP_UNAME_S="$1" LUAPP_UNAME_M="$2" LUAPP_TRIPLE="$3" \
        sh "$LJ/build-lib.sh" --print-platform --cc "$CC" 2>/dev/null
}

# expect_key <expected> <uname -s> <uname -m> <triple>
map_bad=()
expect_key() {
    local want="$1" got
    got="$(platform_for "$2" "$3" "$4")"
    [[ "$got" == "$want" ]] || map_bad+=("($2, $3, '$4') -> '$got', wanted '$want'")
}
expect_key linux-x86_64        Linux   x86_64  x86_64-linux-gnu
expect_key linux-x86_64        Linux   x86_64  x86_64-pc-linux-gnu
expect_key linux-x86_64-musl   Linux   x86_64  x86_64-linux-musl
expect_key linux-aarch64       Linux   aarch64 aarch64-linux-gnu
expect_key linux-aarch64       Linux   aarch64 ""                              # no compiler: uname decides
expect_key linux-arm           Linux   armv7l  arm-linux-gnueabihf
expect_key linux-x86           Linux   i686    i686-linux-gnu
expect_key android-aarch64     Linux   aarch64 aarch64-unknown-linux-android24
expect_key android-arm         Linux   armv8l  armv7a-unknown-linux-androideabi24   # 32-bit userland, 64-bit kernel: the compiler wins
expect_key android-x86_64      Linux   x86_64  x86_64-linux-android
expect_key macos-aarch64       Darwin  arm64   arm64-apple-darwin23.0.0
expect_key macos-x86_64        Darwin  x86_64  x86_64-apple-darwin22.1.0
expect_key freebsd-x86_64      FreeBSD amd64   x86_64-unknown-freebsd14.0
if [[ ${#map_bad[@]} -eq 0 ]]; then
    report_pass "platform keys: 13 (uname, compiler triple) pairs map as documented"
else
    report_fail "platform keys: 13 (uname, compiler triple) pairs map as documented" "${map_bad[@]}"
fi

real_key="$(sh "$LJ/build-lib.sh" --print-platform --cc "$CC" 2>/dev/null)"
if [[ "$real_key" =~ ^[a-z0-9_]+(-[a-z0-9_]+)+$ ]]; then
    report_pass "this machine's key ($real_key) is a well-formed directory name"
else
    report_fail "this machine's key is a well-formed directory name" "got: '$real_key'"
fi

# ── fixtures for ensure-lib.sh ──────────────────────────────────────
# make_tree <name> -> a throwaway luajit/ tree holding real copies of the
# scripts, printed as its path. Its platform key is forced to
# "linux-x86_64" through the hooks (see ensure() below), whatever this
# machine really is.
make_tree() {
    local t="$WORK/$1"
    mkdir -p "$t/src" "$t/lib"
    cp "$LJ/build-lib.sh" "$LJ/ensure-lib.sh" "$LJ/check-arch.sh" "$t/"
    echo "$t"
}

printf 'void *luaL_newstate(void) { return (void *)1; }\n' > "$WORK/good.c"
if ! "$CC" -c -o "$WORK/good.o" "$WORK/good.c" 2>"$WORK/fixture.log" \
   || ! ar rcs "$WORK/good.a" "$WORK/good.o" 2>>"$WORK/fixture.log"; then
    echo "error: couldn't build the good-archive fixture with '$CC' + ar:" >&2
    cat "$WORK/fixture.log" >&2
    exit 1
fi
# a second, different good archive (extra symbol) so "stale copy" is detectable
printf 'void *luaL_newstate(void) { return (void *)1; }\nint luapp_fixture_marker = 7;\n' > "$WORK/good2.c"
"$CC" -c -o "$WORK/good2.o" "$WORK/good2.c" && ar rcs "$WORK/good2.a" "$WORK/good2.o"

# ensure <tree> -> sets E_OUT (stdout), E_ERR (stderr), E_CODE; key forced
ensure() {
    E_ERR="$(LUAPP_LJ_DIR="$1" LUAPP_UNAME_S=Linux LUAPP_UNAME_M=x86_64 LUAPP_TRIPLE=x86_64-linux-gnu \
             sh "$1/ensure-lib.sh" "$CC" 2>&1 >"$WORK/ensure.out")"
    E_CODE=$?
    E_OUT="$(cat "$WORK/ensure.out")"
}

# ── 2. a platform library is copied into place ──────────────────────
t="$(make_tree copy)"
mkdir -p "$t/lib/linux-x86_64"; cp "$WORK/good.a" "$t/lib/linux-x86_64/libluajit.a"
ensure "$t"
if [[ $E_CODE -eq 0 && -f "$t/src/libluajit.a" ]] && cmp -s "$t/lib/linux-x86_64/libluajit.a" "$t/src/libluajit.a" \
   && [[ "$E_OUT" == *"LuaJIT library ready (linux-x86_64)"* ]]; then
    report_pass "ensure-lib: copies lib/<platform>/libluajit.a into luajit/src/libluajit.a"
else
    report_fail "ensure-lib: copies lib/<platform>/libluajit.a into luajit/src/libluajit.a" \
        "exit $E_CODE; out: ${E_OUT:0:200}; err: ${E_ERR:0:200}"
fi

# ── 3. a stale active copy is replaced ──────────────────────────────
t="$(make_tree stale)"
mkdir -p "$t/lib/linux-x86_64"; cp "$WORK/good2.a" "$t/lib/linux-x86_64/libluajit.a"
cp "$WORK/good.a" "$t/src/libluajit.a"           # a different (older/foreign) active copy
ensure "$t"
if [[ $E_CODE -eq 0 ]] && cmp -s "$t/lib/linux-x86_64/libluajit.a" "$t/src/libluajit.a"; then
    report_pass "ensure-lib: replaces a stale active copy with the platform library"
else
    report_fail "ensure-lib: replaces a stale active copy with the platform library" \
        "exit $E_CODE; err: ${E_ERR:0:200}"
fi

# ── 4. already in sync: nothing is announced beyond 'ready' ─────────
ensure "$t"
if [[ $E_CODE -eq 0 && "$E_OUT" != *"using"* && "$E_OUT" == *"ready"* ]]; then
    report_pass "ensure-lib: when already in sync, it just reports ready"
else
    report_fail "ensure-lib: when already in sync, it just reports ready" "out: ${E_OUT:0:200}"
fi

# ── 5. no platform library, source present: it builds one ───────────
t="$(make_tree build)"
: > "$t/src/Makefile"                                  # "the source is vendored"
# a stand-in build script that installs the good fixture where the real one would
cat > "$t/build-lib.sh" <<EOF
#!/bin/sh
case "\$1" in --print-platform) echo linux-x86_64; exit 0 ;; esac
mkdir -p "$t/lib/linux-x86_64" && cp "$WORK/good.a" "$t/lib/linux-x86_64/libluajit.a"
echo "(stub build ran)"
EOF
ensure "$t"
if [[ $E_CODE -eq 0 && "$E_OUT" == *"stub build ran"* && -f "$t/src/libluajit.a" \
      && "$E_OUT" == *"building it from the vendored source"* ]]; then
    report_pass "ensure-lib: no library for the platform + source vendored -> builds one, then uses it"
else
    report_fail "ensure-lib: no library for the platform + source vendored -> builds one, then uses it" \
        "exit $E_CODE; out: ${E_OUT:0:240}; err: ${E_ERR:0:200}"
fi

# ── 6. no platform library, no source, no active copy: clear error ──
t="$(make_tree nothing)"
ensure "$t"
if [[ $E_CODE -eq 1 && "$E_ERR" == *"no LuaJIT library for this machine (linux-x86_64)"* \
      && "$E_ERR" == *"lib/linux-x86_64/libluajit.a"* ]]; then
    report_pass "ensure-lib: nothing to use and nothing to build from -> exit 1 naming the missing path"
else
    report_fail "ensure-lib: nothing to use and nothing to build from -> exit 1 naming the missing path" \
        "exit $E_CODE; err: ${E_ERR:0:300}"
fi

# ── 7. old layout (active copy only, no lib/, no source) still works ─
t="$(make_tree legacy)"
cp "$WORK/good.a" "$t/src/libluajit.a"
ensure "$t"
if [[ $E_CODE -eq 0 && "$E_OUT" == *"using the existing"* ]]; then
    report_pass "ensure-lib: a checkout with only the old active library keeps working (if it links)"
else
    report_fail "ensure-lib: a checkout with only the old active library keeps working (if it links)" \
        "exit $E_CODE; out: ${E_OUT:0:200}; err: ${E_ERR:0:200}"
fi

# ── 8. a platform library that can't link here is refused, loudly ───
magic="$(od -An -tx1 -N4 "$WORK/good.o" | tr -d ' \n')"
endian="$(od -An -tu1 -j5 -N1 "$WORK/good.o" | tr -d ' \n')"
if [[ "$magic" != "7f454c46" || "$endian" != "1" ]]; then
    report_skip "ensure-lib: a library that can't link here is refused (wrong-format fixture is ELF-only)"
else
    cur="$(od -An -tx1 -j18 -N1 "$WORK/good.o" | tr -d ' \n')"
    if [[ "$cur" == "b7" ]]; then new='\076'; else new='\267'; fi
    cp "$WORK/good.o" "$WORK/bad.o"
    printf "$new\\000" | dd of="$WORK/bad.o" bs=1 seek=18 count=2 conv=notrunc 2>/dev/null
    ar rcs "$WORK/bad.a" "$WORK/bad.o"
    t="$(make_tree wrong)"
    mkdir -p "$t/lib/linux-x86_64"; cp "$WORK/bad.a" "$t/lib/linux-x86_64/libluajit.a"
    ensure "$t"
    if [[ $E_CODE -eq 1 && "$E_ERR" == *"can't be linked on this machine"* \
          && "$E_ERR" == *"platform key: linux-x86_64"* ]]; then
        report_pass "ensure-lib: a platform library that can't link here is refused, naming its source"
    else
        report_fail "ensure-lib: a platform library that can't link here is refused, naming its source" \
            "exit $E_CODE; err: ${E_ERR:0:300}"
    fi
fi

# ── 9. a library built from another LuaJIT snapshot is flagged ───────
t="$(make_tree snapshot)"
mkdir -p "$t/lib/linux-x86_64"; cp "$WORK/good.a" "$t/lib/linux-x86_64/libluajit.a"
echo 1700000000 > "$t/.relver"
printf 'platform:  linux-x86_64\nsnapshot:  1699999999\n' > "$t/lib/linux-x86_64/BUILDINFO"
ensure "$t"
mismatch_ok=0
[[ $E_CODE -eq 0 && "$E_ERR" == *"WARNING"* && "$E_ERR" == *"1699999999"* && "$E_ERR" == *"1700000000"* \
   && "$E_ERR" == *"make luajit-rebuild"* ]] && mismatch_ok=1
printf 'platform:  linux-x86_64\nsnapshot:  1700000000\n' > "$t/lib/linux-x86_64/BUILDINFO"
ensure "$t"
if [[ $mismatch_ok -eq 1 && $E_CODE -eq 0 && "$E_ERR" != *"WARNING"* ]]; then
    report_pass "ensure-lib: warns (not fails) when the library's snapshot differs from the vendored source's"
else
    report_fail "ensure-lib: warns (not fails) when the library's snapshot differs from the vendored source's" \
        "mismatch case flagged: $mismatch_ok; matching case: exit $E_CODE, err: ${E_ERR:0:200}"
fi

# ── 10. build-lib.sh's argument handling, against a stand-in `make` ──
# A stub `make` logs its command line and leaves a 60-object libluajit.a
# behind, so what's checked is exactly what build-lib.sh asks make to do
# -- including for cross builds, which nothing here can actually run.
stubdir="$WORK/stubbin"; mkdir -p "$stubdir"
cat > "$stubdir/make" <<'STUB'
#!/bin/sh
for a in "$@"; do [ "$a" = clean ] && exit 0; done
printf '%s\n' "$*" >> "$MAKE_LOG"
mkdir -p .m; i=0
while [ $i -lt 60 ]; do cp "$FIXTURE_OBJ" ".m/m$i.o"; i=$((i + 1)); done
ar rcs libluajit.a .m/m*.o
echo '#define LUAJIT_VERSION "LuaJIT 2.1.1700000000"' > luajit.h
exit 0
STUB
chmod +x "$stubdir/make"

make_build_tree() {
    local bt; bt="$(make_tree "$1")"
    : > "$bt/src/Makefile"; mkdir -p "$bt/dynasm"; echo 1700000000 > "$bt/.relver"
    echo "$bt"
}
# build_lib <tree> <args...> -> B_CODE, B_OUT (stdout+stderr); the make log is $WORK/make.log
build_lib() {
    local bt="$1"; shift
    : > "$WORK/make.log"
    B_OUT="$(env -u CC MAKE_LOG="$WORK/make.log" FIXTURE_OBJ="$WORK/good.o" PATH="$stubdir:$PATH" \
             sh "$bt/build-lib.sh" --libdir "$bt/lib" "$@" 2>&1)"
    B_CODE=$?
}

bt="$(make_build_tree xbuild)"
build_lib "$bt" --platform linux-aarch64 --no-self-test -- CROSS=aarch64-linux-gnu- TARGET_CFLAGS=-O2
mlog="$(cat "$WORK/make.log")"
if [[ $B_CODE -eq 0 && -f "$bt/lib/linux-aarch64/libluajit.a" && -f "$bt/lib/linux-aarch64/BUILDINFO" \
      && "$mlog" == *"CROSS=aarch64-linux-gnu-"* && "$mlog" == *"TARGET_CFLAGS=-O2"* \
      && "$mlog" == *"BUILDMODE=static"* && "$mlog" != *"CC="* ]]; then
    report_pass "build-lib: a cross build forwards CROSS=... and installs under --platform, without a default CC="
else
    report_fail "build-lib: a cross build forwards CROSS=... and installs under --platform, without a default CC=" \
        "exit $B_CODE; make was run as: ${mlog:0:200}" "output: ${B_OUT:0:200}"
fi

bt="$(make_build_tree xnoplat)"
build_lib "$bt" -- CROSS=aarch64-linux-gnu-
if [[ $B_CODE -eq 1 && "$B_OUT" == *"needs --platform"* && ! -s "$WORK/make.log" ]]; then
    report_pass "build-lib: a cross build without --platform is refused before make runs"
else
    report_fail "build-lib: a cross build without --platform is refused before make runs" \
        "exit $B_CODE; make log: $(cat "$WORK/make.log"); output: ${B_OUT:0:200}"
fi

bt="$(make_build_tree nbuild)"
build_lib "$bt" --no-self-test
nlog="$(cat "$WORK/make.log")"
build_lib "$bt" --no-self-test --force --cc mycc
clog="$(cat "$WORK/make.log")"
if [[ -f "$bt/lib/$real_key/libluajit.a" && "$nlog" == *"CC=cc "* && "$nlog" == *"BUILDMODE=static"* \
      && "$clog" == *"CC=mycc "* ]]; then
    report_pass "build-lib: a native build passes CC=<compiler> (default cc, or --cc) and installs under this machine's key"
else
    report_fail "build-lib: a native build passes CC=<compiler> (default cc, or --cc) and installs under this machine's key" \
        "default run: ${nlog:0:120}" "--cc run: ${clog:0:120}"
fi

# ── 11. the Makefile gives users the entry points ────────────────────
if ! command -v make >/dev/null 2>&1; then
    report_skip "the Makefile has luajit and luajit-rebuild targets (make not installed)"
else
    p1="$(make -n -C "$REPO_ROOT" luajit 2>&1)"
    p2="$(make -n -C "$REPO_ROOT" luajit-rebuild 2>&1)"
    if [[ "$p1" == *"ensure-lib.sh"* && "$p2" == *"build-lib.sh --force"* && "$p2" == *"ensure-lib.sh"* ]]; then
        report_pass "the Makefile's luajit and luajit-rebuild targets run the new scripts"
    else
        report_fail "the Makefile's luajit and luajit-rebuild targets run the new scripts" \
            "luajit: ${p1:0:120}" "luajit-rebuild: ${p2:0:160}"
    fi
fi

# ── 12. (--full) a real build ───────────────────────────────────────
if [[ $FULL -ne 1 ]]; then
    report_skip "a real LuaJIT build from the vendored source (run with --full; ~20s)"
elif [[ ! -f "$LJ/src/Makefile" ]]; then
    report_skip "a real LuaJIT build (no vendored source in this tree)"
else
    libdir="$WORK/fulllib"
    full_out="$(sh "$LJ/build-lib.sh" --libdir "$libdir" --cc "$CC" 2>&1)"
    full_code=$?
    lib="$libdir/$real_key/libluajit.a"
    if [[ $full_code -eq 0 && -s "$lib" && -f "$libdir/$real_key/BUILDINFO" \
          && "$(ar t "$lib" | wc -l | tr -d ' ')" -ge 50 \
          && "$(cat "$libdir/$real_key/BUILDINFO")" == *"self-test: "[A-Za-z]* ]]; then
        report_pass "a real build installs lib/$real_key/libluajit.a plus BUILDINFO, self-tested"
    else
        report_fail "a real build installs lib/$real_key/libluajit.a plus BUILDINFO, self-tested" \
            "exit $full_code" "${full_out:0:400}"
    fi
    again="$(sh "$LJ/build-lib.sh" --libdir "$libdir" --cc "$CC" 2>&1)"
    if [[ $? -eq 0 && "$again" == *"already installed"* ]]; then
        report_pass "asking again without --force changes nothing"
    else
        report_fail "asking again without --force changes nothing" "${again:0:300}"
    fi
fi

# ── summary ─────────────────────────────────────────────────────────
echo ""
echo " LuaJIT library checks: $pass passed, $fail failed, $skip skipped"
echo ""
[[ $fail -eq 0 ]]
