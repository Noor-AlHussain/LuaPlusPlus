#!/bin/sh
# luajit/ensure-lib.sh [C compiler]   -- Part 24 checkpoint 9
#
# Makes luajit/src/libluajit.a -- the one path CMake, the test scripts and
# the benchmarks all link -- a LuaJIT library that works on THIS machine.
# It is the "active" copy; the per-platform libraries live in
# luajit/lib/<platform>/libluajit.a (see luajit/lib/README.md) and this
# script copies the right one into place:
#
#   1. luajit/lib/<platform>/libluajit.a exists
#         -> copy it over the active one if they differ.
#   2. it doesn't, but the LuaJIT source is vendored (luajit/src/Makefile)
#         -> build it for this platform (luajit/build-lib.sh), then as 1.
#         This is the first-run path on a platform nobody has built for yet.
#   3. neither, but an active copy is already there (a checkout from before
#      luajit/lib existed, with no source)
#         -> keep it, subject to the check below.
#
# Then luajit/check-arch.sh makes sure the active library really links with
# this machine's compiler, so a library for the wrong platform stops the
# build here, with the reason, instead of at the end of a long one.
#
# Run by `make luajit` (and so by plain `make`). Exit 0: ready. Exit 1: not.
#
# LUAPP_LJ_DIR points it at another luajit/ tree (the tests use this).

set -u

LJ=${LUAPP_LJ_DIR:-$(cd "$(dirname "$0")" && pwd)} || exit 1
cc=${1:-${CC:-cc}}
libdir=${LUAPP_LIBDIR:-$LJ/lib}
active="$LJ/src/libluajit.a"

key=$(sh "$LJ/build-lib.sh" --print-platform --cc "$cc") || {
    echo "==> ERROR: couldn't work out this machine's platform key." >&2
    exit 1
}
plib="$libdir/$key/libluajit.a"

if [ -f "$plib" ]; then
    if [ ! -f "$active" ] || ! cmp -s "$plib" "$active"; then
        cp "$plib" "$active" || { echo "==> ERROR: couldn't write $active" >&2; exit 1; }
        echo "==> LuaJIT: using $plib"
    fi
elif [ -f "$LJ/src/Makefile" ]; then
    echo "==> LuaJIT: no library for $key yet; building it from the vendored source (first run on this platform only)."
    sh "$LJ/build-lib.sh" --cc "$cc" || exit 1
    [ -f "$plib" ] || { echo "==> ERROR: the build reported success but $plib doesn't exist." >&2; exit 1; }
    cp "$plib" "$active" || { echo "==> ERROR: couldn't write $active" >&2; exit 1; }
elif [ -f "$active" ]; then
    echo "==> LuaJIT: no $key library under $libdir and no source to build one; using the existing $active."
else
    {
        echo "==> ERROR: there is no LuaJIT library for this machine ($key)."
        echo "    Expected $plib,"
        echo "    and there's no LuaJIT source under $LJ/src to build one from."
        echo "    Vendor an official LuaJIT 2.1 tree there (see luajit/lib/README.md), or build the"
        echo "    library on this machine yourself and put it at that path."
    } >&2
    exit 1
fi

# A library built from one LuaJIT snapshot next to headers/source from another
# (e.g. after vendoring a newer LuaJIT) still links, but its version stamp is
# wrong and fixes can be silently missing. BUILDINFO records what built it.
if [ -f "$LJ/.relver" ] || [ -f "$LJ/RELVER" ]; then
    want=$(cat "$LJ/.relver" 2>/dev/null || cat "$LJ/RELVER" 2>/dev/null)
    have=$(sed -n 's/^snapshot:[[:space:]]*//p' "$libdir/$key/BUILDINFO" 2>/dev/null | head -n 1)
    if [ -n "$have" ] && [ -n "$want" ] && [ "$have" != "$want" ]; then
        echo "==> WARNING: $plib was built from LuaJIT snapshot $have, but the vendored source is $want." >&2
        echo "    It still links, but rebuild it to match:  make luajit-rebuild" >&2
    fi
fi

sh "$LJ/check-arch.sh" "$active" "$cc" || {
    echo "" >&2
    echo "    (platform key: $key; the library came from $plib)" >&2
    exit 1
}

echo "==> LuaJIT library ready ($key)."
exit 0
