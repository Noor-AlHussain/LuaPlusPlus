#!/bin/sh
# diverge.sh FILE.lpp -- run FILE on both backends and say whether they agree.
#
#   lua++ run      compiles the program to Lua and runs it on LuaJIT
#   lppdb interp   runs it in the tree-walk interpreter (the test oracle)
#
# Prints what each one said (stdout and stderr together, then the exit code) and exits 0 if they
# agree, 1 if they differ, 2 on a usage error. The programs are build/lua++ and build/lppdb unless
# LUAPP and LPPDB say otherwise. See CHALLENGE.md.
if [ $# -ne 1 ] || [ ! -f "$1" ]; then
    echo "usage: scripts/diverge.sh FILE.lpp" >&2
    exit 2
fi
LUAPP=${LUAPP:-build/lua++}
LPPDB=${LPPDB:-build/lppdb}
tmp=$(mktemp -d) || exit 2
trap 'rm -rf "$tmp"' EXIT
"$LUAPP" run "$1" > "$tmp/jit" 2>&1;       echo "exit $?" >> "$tmp/jit"
"$LPPDB" interp "$1" > "$tmp/interp" 2>&1; echo "exit $?" >> "$tmp/interp"
if cmp -s "$tmp/jit" "$tmp/interp"; then
    echo "the backends agree:"
    cat "$tmp/jit"
    exit 0
fi
echo "the backends differ"
echo "--- lua++ run (LuaJIT):"
cat "$tmp/jit"
echo "--- lppdb interp:"
cat "$tmp/interp"
exit 1
