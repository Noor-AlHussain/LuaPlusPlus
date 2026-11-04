#!/bin/sh
# luajit/check-arch.sh <path/to/libluajit.a> [C compiler command [fresh]]
#
# Part 24 checkpoint 8. The top-level Makefile's `luajit` target used to
# decide "already built, skipping" purely from whether the .a EXISTED.
# The .a that ships with a checkpoint is a prebuilt, stock upstream
# LuaJIT for ONE platform (x86-64 Linux, for the shipped one), so on any
# other architecture -- first hit on a Termux/Android build -- that check
# passed and the wrong binary got linked in, surfacing only as a linker
# error at the very end of a long build.
#
# This checks the archive the one way that works on every platform
# without depending on `file` / `readelf` / `otool`: try to link a tiny
# program against it, with the compiler that will do the real build.
#
# It is differential on purpose, so it can never block a build that
# would have worked: a CONTROL program is linked first, with the same
# libraries but no archive. If even that fails, this machine's toolchain
# can't link anything, the real build will report the real problem, and
# this script says nothing and succeeds. Only "control links, archive
# doesn't" is reported.
#
# Exit 0: the archive links, or it couldn't be determined.
# Exit 1: the archive is unusable on this machine.
#
# A third argument, `fresh`, says the archive was just built here (luajit/build-lib.sh
# passes it), which changes only the advice in the error text.
#
# POSIX sh only (no [[ ]], no arrays, no `local`): it runs under dash on
# Debian/Ubuntu and on Termux.

lib=$1
cc=${2:-cc}
fresh=${3:-}

if [ -z "$lib" ]; then
    echo "usage: $0 <path/to/libluajit.a> [C compiler command]" >&2
    exit 2
fi
[ -f "$lib" ] || exit 0

tmp=$(mktemp -d 2>/dev/null)
if [ -z "$tmp" ] || [ ! -d "$tmp" ]; then
    tmp="${TMPDIR:-/tmp}/luapp-check.$$"
    mkdir -p "$tmp" || exit 0
fi
trap 'rm -rf "$tmp"' EXIT INT TERM HUP

# The libraries the real link line uses (see Makefile / CMakeLists.txt).
libs="-lpthread -lm -ldl"

printf 'int main(void) { return 0; }\n' > "$tmp/control.c"
printf 'extern void *luaL_newstate(void);\nint main(void) { return luaL_newstate() == 0; }\n' > "$tmp/probe.c"

# Unquoted $cc and $libs are intentional: both are word lists.
if ! $cc -o "$tmp/control" "$tmp/control.c" $libs > "$tmp/control.log" 2>&1; then
    exit 0
fi
if $cc -o "$tmp/probe" "$tmp/probe.c" "$lib" $libs > "$tmp/probe.log" 2>&1; then
    exit 0
fi

# ---- the control links, the archive does not --------------------------
machine=$($cc -dumpmachine 2>/dev/null)
[ -n "$machine" ] || machine="unknown"
sysinfo=$(uname -sm 2>/dev/null)
[ -n "$sysinfo" ] || sysinfo="unknown"

# Fatal only on POSITIVE evidence that the archive is the wrong format
# for this machine -- the linker's own words. Anything else (a library
# the real link line supplies but this probe doesn't, a flag difference
# such as -no-pie, ...) is a warning that lets the real build decide,
# so this guard can't block a build that would have worked. The
# patterns cover GNU ld ("file in wrong format", "file format not
# recognized"), lld ("is incompatible with", "unknown file type") and
# Apple ld ("ignoring file ..., building for ... but attempting to link
# with file built for ..."). Only GNU ld's wording has been exercised
# here; the other two are from their documented message formats.
if grep -Eqi 'wrong format|not recognized|incompatible|ignoring file|unknown file type|not an ELF' "$tmp/probe.log"; then
    fatal=1
else
    fatal=0
fi

hdr="$(dirname "$lib")/luajit.h"
ver=""
if [ -f "$hdr" ]; then
    ver=$(sed -n 's/^#define LUAJIT_VERSION[[:space:]]*"\(.*\)".*/\1/p' "$hdr" | head -n 1)
fi

if [ "$fatal" = 0 ]; then
    {
        echo "==> WARNING: a small test program didn't link against $lib,"
        echo "    though a trivial one did, and the linker's message doesn't say"
        echo "    why. Continuing -- if the real link step fails, this is the"
        echo "    likely cause."
        echo "    linker said:"
        head -n 5 "$tmp/probe.log" | sed 's/^/        /'
    } >&2
    exit 0
fi

{
    echo "==> ERROR: $lib can't be linked on this machine."
    echo ""
    echo "    A trivial program links fine here, but not against this archive."
    if [ "$fresh" != fresh ]; then
        echo "    A static library is machine code for one CPU and one OS ABI, so a library"
        echo "    built for a different architecture or OS (the one that shipped first was"
        echo "    x86-64 Linux) can't be used here."
    fi
    echo ""
    echo "    this machine : $sysinfo  (compiler target: $machine)"
    echo "    linker said  :"
    head -n 5 "$tmp/probe.log" | sed 's/^/        /'
    echo ""
    if [ "$fresh" = fresh ]; then
        echo "    This library was just built on this machine, so the toolchain is the suspect,"
        echo "    not the library: the linker's message above says what it couldn't do."
    elif [ -f "$(dirname "$lib")/Makefile" ]; then
        echo "    Fix: the LuaJIT source is vendored in this tree, so build the library for this"
        echo "    machine:"
        echo "        make luajit-rebuild        (or: sh luajit/build-lib.sh --force)"
    else
        echo "    Fix: build official LuaJIT 2.1 from source ON this machine (luajit.org) and"
        echo "    copy the resulting src/libluajit.a over $lib."
        if [ -n "$ver" ]; then
            echo "    The headers next to it (lua.h, lauxlib.h, lualib.h, luaconf.h, luajit.h) are"
            echo "    $ver; keep the library and those headers from the same snapshot when you can."
        fi
    fi
} >&2
exit 1
