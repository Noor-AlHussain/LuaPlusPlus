#!/bin/sh
# luajit/build-lib.sh -- Part 24 checkpoint 9
#
# Builds LuaJIT's static library from the vendored source (luajit/src,
# luajit/dynasm, luajit/.relver) and installs it as
#
#     luajit/lib/<platform>/libluajit.a
#
# where <platform> is  <os>-<arch>[-musl]  (see detect_platform below):
# linux-x86_64, linux-aarch64, android-aarch64, macos-aarch64, ...
# One library per platform is what lets the project link everywhere: a
# static library is machine code for one CPU and one OS ABI, so the
# x86-64 Linux one that used to ship alone can't be used on a phone.
#
# Usage:
#   sh luajit/build-lib.sh                  build for THIS machine
#   sh luajit/build-lib.sh --force          ... even if lib/<platform>/ already has one
#   sh luajit/build-lib.sh --print-platform print this machine's platform key and exit
#   sh luajit/build-lib.sh --cc clang       use another compiler (default: $CC, else cc)
#   sh luajit/build-lib.sh --jobs 4         parallel jobs (default: number of CPUs)
#   sh luajit/build-lib.sh --libdir DIR     install under DIR instead of luajit/lib
#   sh luajit/build-lib.sh --keep           keep the scratch build directory
#
# Cross builds (a library for a machine other than this one) are the
# same command with the platform key spelled out and LuaJIT's own
# cross-compile variables passed to make after `--`:
#
#   sh luajit/build-lib.sh --platform linux-aarch64 --no-self-test -- \
#       CROSS=aarch64-linux-gnu-
#
# Recipes for each target come from LuaJIT's own doc/install.html; see
# luajit/lib/README.md. Cross builds can't run what they build, so they
# skip the run-time self-test and the link probe.
#
# Builds happen in a scratch copy of the source, never in luajit/src,
# so one tree can produce any number of platforms without `make clean`
# between them and without leaving objects behind.
#
# POSIX sh only: this runs under dash, busybox, bash, and on Termux.

set -u

die() { echo "build-lib.sh: $*" >&2; exit 1; }

usage() {
    sed -n '2,/^set -u/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'
}

LJ=$(cd "$(dirname "$0")" && pwd) || exit 1
SRC="$LJ/src"

cc=${CC:-cc}
cc_explicit=0
[ -n "${CC:-}" ] && cc_explicit=1
libdir=${LUAPP_LIBDIR:-$LJ/lib}
platform=""
jobs=""
force=0
self_test=1
keep=0
print_platform=0

while [ $# -gt 0 ]; do
    case $1 in
        --print-platform) print_platform=1 ;;
        --cc)       [ $# -ge 2 ] || die "--cc needs a value";       cc=$2; cc_explicit=1; shift ;;
        --platform) [ $# -ge 2 ] || die "--platform needs a value"; platform=$2; shift ;;
        --libdir)   [ $# -ge 2 ] || die "--libdir needs a value";   libdir=$2;   shift ;;
        --jobs)     [ $# -ge 2 ] || die "--jobs needs a value";     jobs=$2;     shift ;;
        --force)          force=1 ;;
        --no-self-test)   self_test=0 ;;
        --keep)           keep=1 ;;
        -h|--help)        usage; exit 0 ;;
        --)               shift; break ;;
        *)                die "unknown option: $1 (try --help)" ;;
    esac
    shift
done
# Whatever is left in "$@" goes to make.

# ---- platform key ------------------------------------------------------
#
# The library has to match the COMPILER's target, so the architecture
# comes from the compiler's own triple when it has one -- that's what
# keeps a 32-bit Termux userland on a 64-bit kernel (uname -m says
# armv8l, the compiler targets armv7a) and a Rosetta shell right. uname
# is the fallback. LUAPP_UNAME_S / LUAPP_UNAME_M / LUAPP_TRIPLE exist so
# the mapping can be tested for machines that aren't this one.
lower() { printf '%s' "$1" | tr 'A-Z' 'a-z' | tr -c 'a-z0-9_\n' '_'; }

detect_platform() {
    us=${LUAPP_UNAME_S:-$(uname -s 2>/dev/null)}
    um=${LUAPP_UNAME_M:-$(uname -m 2>/dev/null)}
    if [ "${LUAPP_TRIPLE+set}" = set ]; then
        triple=$LUAPP_TRIPLE
    else
        triple=$($cc -dumpmachine 2>/dev/null)
    fi

    archsrc=${triple%%-*}
    [ -n "$archsrc" ] || archsrc=$um

    case $archsrc in
        x86_64|amd64)                 arch=x86_64 ;;
        aarch64|arm64*)               arch=aarch64 ;;
        i?86|x86)                     arch=x86 ;;
        arm*)                         arch=arm ;;
        ppc64*|powerpc64*)            arch=ppc64 ;;
        ppc|powerpc)                  arch=ppc ;;
        mips64*)                      arch=mips64 ;;
        mips*)                        arch=mips ;;
        riscv64)                      arch=riscv64 ;;
        *)                            arch=$(lower "$archsrc") ;;
    esac

    case $us in
        Linux)
            case $triple in
                *android*) os=android ;;
                *)         os=linux ;;
            esac ;;
        Android)                      os=android ;;
        Darwin)                       os=macos ;;
        FreeBSD)                      os=freebsd ;;
        OpenBSD)                      os=openbsd ;;
        NetBSD)                       os=netbsd ;;
        DragonFly)                    os=dragonfly ;;
        SunOS)                        os=solaris ;;
        MINGW*|MSYS*|CYGWIN*)         os=windows ;;
        *)                            os=$(lower "$us") ;;
    esac

    key="$os-$arch"
    if [ "$os" = linux ]; then
        case $triple in *musl*) key="$key-musl" ;; esac
    fi
    printf '%s\n' "$key"
}

if [ "$print_platform" = 1 ]; then
    detect_platform
    exit 0
fi

# ---- preconditions -----------------------------------------------------
[ -f "$SRC/Makefile" ] && [ -d "$LJ/dynasm" ] || die "no LuaJIT source here ($SRC/Makefile and $LJ/dynasm are needed).
    Vendor an official LuaJIT 2.1 tree first: its src/ into luajit/src, its dynasm/ into luajit/dynasm,
    and its .relver into luajit/ (see luajit/lib/README.md)."

# src/Makefile builds the target compiler's name as $(CROSS)$(CC), so for a
# cross build make must NOT be handed our default "cc" ("aarch64-linux-gnu-cc"
# is not a compiler); only a compiler somebody asked for by name is passed on.
make_cc="CC=$cc"
case " $* " in
    *" CROSS="*)
        [ -n "$platform" ] || die "a cross build (CROSS=...) needs --platform NAME, the key to install under, e.g. linux-aarch64"
        self_test=0
        [ "$cc_explicit" = 1 ] || make_cc="" ;;
esac

if [ -z "$platform" ]; then
    platform=$(detect_platform)
fi
case $platform in
    ""|*[!a-z0-9_-]*) die "bad platform key '$platform' (lower-case letters, digits, '_' and '-' only)" ;;
esac

out="$libdir/$platform/libluajit.a"
if [ -f "$out" ] && [ "$force" = 0 ]; then
    echo "==> LuaJIT for $platform is already installed ($out); --force rebuilds it."
    exit 0
fi

if [ -z "$jobs" ]; then
    jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 1)
fi
case $jobs in ""|*[!0-9]*|0) jobs=1 ;; esac

# macOS refuses to build without a deployment target (src/Makefile).
if [ "$(uname -s 2>/dev/null)" = Darwin ] && [ -z "${MACOSX_DEPLOYMENT_TARGET:-}" ]; then
    case $platform in
        macos-aarch64) MACOSX_DEPLOYMENT_TARGET=11.0 ;;
        *)             MACOSX_DEPLOYMENT_TARGET=10.15 ;;
    esac
    export MACOSX_DEPLOYMENT_TARGET
fi

# ---- build in a scratch copy ------------------------------------------
tmp=$(mktemp -d "${TMPDIR:-/tmp}/luapp-ljbuild.XXXXXX" 2>/dev/null) || die "can't create a scratch directory under ${TMPDIR:-/tmp}"
cleanup() { [ "$keep" = 1 ] || rm -rf "$tmp"; }
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM HUP

mkdir "$tmp/src" "$tmp/dynasm" || exit 1
cp -R "$SRC/."       "$tmp/src/"    || die "couldn't copy $SRC"
cp -R "$LJ/dynasm/." "$tmp/dynasm/" || die "couldn't copy $LJ/dynasm"

# The version stamp ("LuaJIT 2.1.<n>") comes from ../.relver. Exports that
# drop dotfiles lose it, so luajit/RELVER is a visible copy of the same file.
if   [ -f "$LJ/.relver" ]; then cp "$LJ/.relver" "$tmp/.relver"
elif [ -f "$LJ/RELVER" ];  then cp "$LJ/RELVER"  "$tmp/.relver"
else echo "==> note: no luajit/.relver or luajit/RELVER; the library will say LuaJIT 2.1.ROLLING" >&2
fi

# A library or object left in luajit/src (the "active" copy lives there)
# would make make think there's nothing to do.
rm -f "$tmp/src/libluajit.a" "$tmp/src/libluajit.so" "$tmp/src/luajit" "$tmp/src/luajit.h"
( cd "$tmp/src" && make clean ) > /dev/null 2>&1 || true

log="$tmp/build.log"
echo "==> Building LuaJIT for $platform (${make_cc:-cross toolchain}, -j$jobs; this is a one-time build per platform)..."
if ! ( cd "$tmp/src" && make -j"$jobs" ${make_cc:+"$make_cc"} BUILDMODE=static "$@" ) > "$log" 2>&1; then
    keep=1
    echo "==> ERROR: the LuaJIT build failed. Last lines of its output:" >&2
    tail -n 25 "$log" >&2
    echo "    full log: $log" >&2
    exit 1
fi

lib="$tmp/src/libluajit.a"
[ -f "$lib" ] || die "make succeeded but produced no libluajit.a"
members=$(ar t "$lib" 2>/dev/null | wc -l | tr -d ' ')
[ "${members:-0}" -ge 50 ] || die "libluajit.a has only ${members:-0} objects; expected about 70"

# ---- verify (native builds only: a cross build can't run its output) --
jitinfo="not run (cross build or --no-self-test)"
if [ "$self_test" = 1 ]; then
    exe="$tmp/src/luajit"
    [ -x "$exe" ] || die "no luajit executable was built to self-test"
    st=0
    got=$("$exe" -e 'assert(jit.status(), "JIT is off"); local s=0; for i=1,3e6 do s=s+i%7 end; assert(s==8999997, "bad sum "..s); print(jit.os.." "..jit.arch)' 2>"$tmp/selftest.err") || st=$?
    if [ "$st" -eq 126 ] || [ "$st" -eq 127 ]; then
        echo "==> note: couldn't execute the freshly built luajit here (is ${TMPDIR:-/tmp} mounted noexec?); skipping the run-time self-test." >&2
    elif [ "$st" -ne 0 ]; then
        echo "==> ERROR: the freshly built LuaJIT failed its self-test:" >&2
        cat "$tmp/selftest.err" >&2
        keep=1; echo "    scratch kept at $tmp" >&2
        exit 1
    else
        jitinfo=$got
        # The platform key is a claim about this library; check it against
        # what LuaJIT itself says it is.
        case ${platform#*-} in
            x86_64|x86_64-musl)   want=x64 ;;
            aarch64)              want=arm64 ;;
            arm)                  want=arm ;;
            x86)                  want=x86 ;;
            ppc)                  want=ppc ;;
            mips|mips64)          want="" ;;
            *)                    want="" ;;
        esac
        gotarch=${got#* }
        if [ -n "$want" ] && [ "$gotarch" != "$want" ]; then
            die "the platform key says '$platform' but this LuaJIT reports jit.arch = '$gotarch' (expected '$want'); not installing it"
        fi
    fi
    # And the real test for a static library: can the project's compiler link it?
    if [ -f "$LJ/check-arch.sh" ]; then
        sh "$LJ/check-arch.sh" "$lib" "$cc" fresh || die "the library was built but can't be linked by $cc; not installing it"
    fi
fi

# ---- install -----------------------------------------------------------
mkdir -p "$libdir/$platform" || die "can't create $libdir/$platform"
cp "$lib" "$out" || die "can't write $out"

# luajit.h is generated at build time (version stamp from .relver) and is
# the same on every platform; keep the checked-in copy matching the library.
if [ -f "$tmp/src/luajit.h" ] && ! cmp -s "$tmp/src/luajit.h" "$SRC/luajit.h" 2>/dev/null; then
    cp "$tmp/src/luajit.h" "$SRC/luajit.h" && echo "==> updated $SRC/luajit.h to match the library"
fi

version=$(sed -n 's/^#define LUAJIT_VERSION[[:space:]]*"\(.*\)".*/\1/p' "$tmp/src/luajit.h" 2>/dev/null | head -n 1)
{
    echo "platform:  $platform"
    echo "luajit:    ${version:-unknown}"
    echo "snapshot:  $(cat "$tmp/.relver" 2>/dev/null || echo unknown)"
    echo "compiler:  $($cc --version 2>/dev/null | head -n 1)"
    echo "target:    $($cc -dumpmachine 2>/dev/null)"
    echo "built on:  $(uname -sm 2>/dev/null)"
    echo "built at:  $(date -u +%Y-%m-%dT%H:%M:%SZ 2>/dev/null)"
    echo "make args: BUILDMODE=static $*"
    echo "self-test: $jitinfo"
    echo "objects:   $members"
} > "$libdir/$platform/BUILDINFO"

size=$(wc -c < "$out" | tr -d ' ')
echo "==> Installed $out ($size bytes, ${version:-LuaJIT}, $members objects)"
exit 0
