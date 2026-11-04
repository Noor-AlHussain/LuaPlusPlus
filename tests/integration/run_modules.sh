#!/usr/bin/env bash
#
# tests/integration/run_modules.sh — end-to-end tests for the module
# system (`import` / `require` + src/depwalk.c).
#
# Why this exists: Part 22 built the module system and verified it by
# hand against a 2-file project and a 3-file chain, but none of the
# other suites (53 stdlib files, golden, REPL, unit) exercises it — no
# stdlib file `import`s anything. Writing the first real tests for it
# (Part 23) immediately found four bugs, all covered below:
#
#   * require("ffi") / import "bit" (LuaJIT built-ins) hard-failed at
#     build time with "cannot find module", because depwalk treated
#     "no <name>.lpp in the project" as fatal. Built-ins, plain .lua
#     files and C modules must be left to Lua's own require().
#   * import "sub/mod" generated `local sub/mod = require(...)` (not
#     Lua) -- emit_import() never derived the local name.
#   * import "sub.mod" had no defined meaning (Lua's require treats '.'
#     as a directory separator; depwalk looked for a file literally
#     named "sub.mod.lpp").
#   * import "../x" made depwalk WRITE <entry-dir>/x.lua -- silently
#     overwriting a hand-written file of the user's.
#
# Every case builds a throwaway project in a temp dir, runs the real
# lua++ binary in it, and checks stdout / exit code / stderr.
#
# Usage:
#   ./run_modules.sh /path/to/lua++
#
# Exit code: 0 if every case passes, 1 otherwise.

set -uo pipefail

LUAPP_BIN="${1:-./build/lua++}"
if [[ ! -x "$LUAPP_BIN" ]]; then
    echo "error: lua++ binary not found or not executable: $LUAPP_BIN" >&2
    exit 1
fi
# Absolute path: every case cd's into its own project directory.
LUAPP_BIN="$(cd "$(dirname "$LUAPP_BIN")" && pwd)/$(basename "$LUAPP_BIN")"

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

pass=0
fail=0

# ── helpers ─────────────────────────────────────────────────────────

# new_project -> prints the path of a fresh, empty project directory
#
# Found while testing Part 24 checkpoint 7 (LUAPP_PATH, case 9 below):
# the previous version incremented case_no and used it to name the
# directory, but every call site does `d="$(new_project)"` -- command
# substitution always runs in a subshell, so case_no's increment never
# made it back to this function's caller. Every single call in this
# whole file was silently returning the exact same directory
# ($WORK/case_1); tests kept passing anyway because each one writes
# every file it needs right before running, so a shared directory
# still behaved correctly UNLESS a test (like case 9's) needed two
# actually-different project directories to exist at once. mktemp -d
# sidesteps the whole problem: uniqueness comes from the filesystem,
# not a shell variable no subshell can update.
new_project() {
    mktemp -d "$WORK/case_XXXXXX"
}

# w <dir> <relative-path>   (file body on stdin)
w() {
    mkdir -p "$(dirname "$1/$2")"
    cat > "$1/$2"
}

# run_in <dir> <entry> -> sets RUN_OUT, RUN_ERR, RUN_CODE
run_in() {
    local d="$1" entry="$2"
    RUN_OUT="$(cd "$d" && timeout 10 "$LUAPP_BIN" "$entry" 2>"$d/.stderr")"
    RUN_CODE=$?
    RUN_ERR="$(cat "$d/.stderr")"
}

report_pass() {
    pass=$((pass + 1))
    echo "  PASS  $1"
}

report_fail() {
    fail=$((fail + 1))
    echo "  FAIL  $1"
    shift
    for line in "$@"; do echo "        $line"; done
    echo "        --- stdout ---"
    echo "$RUN_OUT" | sed 's/^/        /'
    echo "        --- stderr ---"
    echo "$RUN_ERR" | sed 's/^/        /'
    echo "        --- exit code: $RUN_CODE ---"
}

# expect_ok <desc> <dir> <entry> <exact expected stdout>
expect_ok() {
    local desc="$1" d="$2" entry="$3" expected="$4"
    run_in "$d" "$entry"
    if [[ $RUN_CODE -eq 0 && "$RUN_OUT" == "$expected" ]]; then
        report_pass "$desc"
    else
        report_fail "$desc" "expected exit 0 and stdout exactly:" \
                            "  ${expected//$'\n'/\\n}"
    fi
}

# expect_fail <desc> <dir> <entry> <stderr must contain> [stdout must NOT contain]
expect_fail() {
    local desc="$1" d="$2" entry="$3" needle="$4" forbidden="${5:-}"
    run_in "$d" "$entry"
    if [[ $RUN_CODE -eq 124 ]]; then
        report_fail "$desc" "TIMED OUT (hang) -- expected a clean failure"
    elif [[ $RUN_CODE -eq 0 ]]; then
        report_fail "$desc" "expected a non-zero exit"
    elif [[ "$RUN_ERR" != *"$needle"* ]]; then
        report_fail "$desc" "expected stderr to contain: $needle"
    elif [[ -n "$forbidden" && "$RUN_OUT" == *"$forbidden"* ]]; then
        report_fail "$desc" "stdout must not contain: $forbidden"
    else
        report_pass "$desc"
    fi
}

# expect_ok_with_warning <desc> <dir> <entry> <exact expected stdout> <stderr must contain>
expect_ok_with_warning() {
    local desc="$1" d="$2" entry="$3" expected="$4" needle="$5"
    run_in "$d" "$entry"
    if [[ $RUN_CODE -ne 0 ]]; then
        report_fail "$desc" "expected exit 0, got $RUN_CODE"
    elif [[ "$RUN_OUT" != "$expected" ]]; then
        report_fail "$desc" "expected stdout exactly:" "  ${expected//$'\n'/\\n}"
    elif [[ "$RUN_ERR" != *"$needle"* ]]; then
        report_fail "$desc" "expected stderr to contain: $needle"
    else
        report_pass "$desc"
    fi
}

echo "Module system checks ($LUAPP_BIN)"
echo

# ── 1. the basic round trip (Part 22's own manual check) ────────────
d="$(new_project)"
w "$d" helper.lpp <<'EOF'
const X = 41
func bump(n)
    return n + 1
end
EOF
w "$d" main.lpp <<'EOF'
import "helper"
PRINT helper.bump(helper.X)
EOF
expect_ok "two-file project: exported func and const round-trip" "$d" main.lpp "42"

# ── 2. transitive chain ─────────────────────────────────────────────
d="$(new_project)"
w "$d" c.lpp <<'EOF'
func leaf()
    return "leaf"
end
EOF
w "$d" b.lpp <<'EOF'
import "c"
func mid()
    return "mid>" .. c.leaf()
end
EOF
w "$d" main.lpp <<'EOF'
import "b"
PRINT b.mid()
EOF
expect_ok "three-file transitive chain (main -> b -> c)" "$d" main.lpp "mid>leaf"

# ── 3. every kind of export ─────────────────────────────────────────
d="$(new_project)"
w "$d" mod.lpp <<'EOF'
Class Point
    func init(x, y)
        self.x = x
        self.y = y
    end
end
Enum Color
    RED
    GREEN
End
var counter = 5
EOF
w "$d" main.lpp <<'EOF'
import "mod"
var p = mod.Point.new(3, 4)
PRINT p.x + p.y
PRINT mod.Color.GREEN
PRINT mod.Color.nameOf(2)
PRINT mod.counter
EOF
expect_ok "class, enum and var exports are all usable from the importer" \
    "$d" main.lpp $'7\n2\nGREEN\n5'

# ── 4. __MAIN__ guard ───────────────────────────────────────────────
d="$(new_project)"
w "$d" lib.lpp <<'EOF'
func answer()
    return 42
end
if __MAIN__ then
    PRINT "lib run directly"
end
EOF
w "$d" main.lpp <<'EOF'
import "lib"
PRINT lib.answer()
EOF
expect_ok "__MAIN__ is true when a file is run directly" "$d" lib.lpp "lib run directly"
expect_ok "__MAIN__ is false when the same file is imported" "$d" main.lpp "42"

# ── 5. the real stdlib file the Part 22 handoff used to verify this ─
QUAT="$REPO_ROOT/src/libraries/math/quaternion.lpp"
if [[ -f "$QUAT" ]]; then
    d="$(new_project)"
    cp "$QUAT" "$d/quaternion.lpp"
    w "$d" main.lpp <<'EOF'
import "quaternion"
PRINT "imported quietly"
EOF
    run_in "$d" quaternion.lpp
    direct_lines=$(printf '%s\n' "$RUN_OUT" | grep -c .)
    if [[ $RUN_CODE -eq 0 && $direct_lines -gt 1 ]]; then
        report_pass "stdlib quaternion.lpp run directly still prints its self-test output"
    else
        report_fail "stdlib quaternion.lpp run directly still prints its self-test output" \
                    "expected exit 0 and several lines of output"
    fi
    expect_ok "stdlib quaternion.lpp is completely silent when imported" \
        "$d" main.lpp "imported quietly"
else
    echo "  SKIP  quaternion.lpp checks (file not found at $QUAT)"
fi

# ── 6. a module imported from two places loads exactly once ─────────
d="$(new_project)"
w "$d" shared.lpp <<'EOF'
PRINT "shared loaded"
func s()
    return 1
end
EOF
w "$d" a.lpp <<'EOF'
import "shared"
func fa()
    return shared.s()
end
EOF
w "$d" b.lpp <<'EOF'
import "shared"
func fb()
    return shared.s() + 1
end
EOF
w "$d" main.lpp <<'EOF'
import "a"
import "b"
PRINT a.fa() + b.fb()
EOF
expect_ok "a module imported by two files loads once" "$d" main.lpp $'shared loaded\n3'

# ── 7. nested and dotted module names (were both broken) ────────────
d="$(new_project)"
w "$d" sub/mod.lpp <<'EOF'
func hi()
    return "hi from sub"
end
EOF
w "$d" main_slash.lpp <<'EOF'
import "sub/mod"
PRINT mod.hi()
EOF
w "$d" main_dot.lpp <<'EOF'
import "sub.mod"
PRINT mod.hi()
EOF
expect_ok "import \"sub/mod\" binds the last path component" "$d" main_slash.lpp "hi from sub"
expect_ok "import \"sub.mod\" (Lua-style dotted name) resolves to sub/mod.lpp" \
    "$d" main_dot.lpp "hi from sub"

# ── 8. LuaJIT built-ins and plain .lua files must still be loadable ─
d="$(new_project)"
w "$d" main.lpp <<'EOF'
var ffi = require("ffi")
PRINT typeof(ffi.os)
EOF
expect_ok "require(\"ffi\") -- a LuaJIT built-in -- is not treated as a missing module" \
    "$d" main.lpp "string"

d="$(new_project)"
w "$d" main.lpp <<'EOF'
import "bit"
PRINT bit.band(12, 10)
EOF
expect_ok "import \"bit\" -- a LuaJIT built-in -- is not treated as a missing module" \
    "$d" main.lpp "8"

d="$(new_project)"
w "$d" plainlua.lua <<'EOF'
return { greet = function() return "hello from lua" end }
EOF
w "$d" main.lpp <<'EOF'
import "plainlua"
PRINT plainlua.greet()
EOF
expect_ok "a hand-written plain .lua module next to the entry file still loads" \
    "$d" main.lpp "hello from lua"

# ── 9. failure modes must be clean, loud, and fast ──────────────────
d="$(new_project)"
w "$d" main.lpp <<'EOF'
import "no_such_module_xyz"
PRINT "after"
EOF
expect_fail "a genuinely missing module fails and names the module" \
    "$d" main.lpp "no_such_module_xyz" "after"

d="$(new_project)"
w "$d" ca.lpp <<'EOF'
import "cb"
func fa()
    return 1
end
EOF
w "$d" cb.lpp <<'EOF'
import "ca"
func fb()
    return 2
end
EOF
w "$d" main.lpp <<'EOF'
import "ca"
PRINT "cycle ran"
EOF
expect_fail "an import cycle terminates with a clean error instead of hanging" \
    "$d" main.lpp "loop or previous error loading module" "cycle ran"

d="$(new_project)"
w "$d" bad.lpp <<'EOF'
var x = 1
var
EOF
w "$d" main.lpp <<'EOF'
PRINT "should-not-run"
import "bad"
EOF
expect_fail "a syntax error in a module fails the build before anything runs" \
    "$d" main.lpp "expected variable name" "should-not-run"
expect_fail "the syntax error in a module is the report, with the module's own file name" \
    "$d" main.lpp "error[LPP1005]" "should-not-run"

d="$(new_project)"
w "$d" midbad.lpp <<'EOF'
var x = 1
var = 5
PRINT x
EOF
w "$d" main.lpp <<'EOF'
PRINT "should-not-run"
import "midbad"
EOF
expect_fail "the report points at the line of the module that is wrong" \
    "$d" main.lpp "midbad.lpp:2:5" "should-not-run"

d="$(new_project)"
printf 'var x = 1\0var y = 2\n' > "$d/nulmod.lpp"
w "$d" main.lpp <<'EOF'
PRINT "should-not-run"
import "nulmod"
EOF
expect_fail "a NUL byte in a module is reported as a diagnostic with a code too" \
    "$d" main.lpp "error[LPP0002]" "should-not-run"

# -- 9b. exports named like Lua keywords keep their own values (B-044) --
# A name that is a Lua keyword but not a Lua++ keyword is mangled to _kw_<name>. The
# references the module exports kept pointed into ONE shared buffer, so three such exports
# all became the last one: `PRINT kw.local` printed 7.
d="$(new_project)"
w "$d" kw.lpp <<'EOF'
var local = 5
var until = 6
var repeat = 7
EOF
w "$d" main.lpp <<'EOF'
import "kw"
PRINT kw.local
PRINT kw.until
PRINT kw.repeat
EOF
expect_ok "three exports named like Lua keywords keep their own values (B-044)" "$d" main.lpp $'5\n6\n7'

# ── 10. module names may not escape the project (data-loss bug) ─────
d="$(new_project)"
mkdir -p "$d/proj"
w "$d" x.lpp <<'EOF'
func fromParent()
    return "parent"
end
EOF
w "$d" proj/x.lua <<'EOF'
-- PRECIOUS HAND-WRITTEN FILE
return {}
EOF
w "$d" proj/main.lpp <<'EOF'
import "../x"
PRINT 1
EOF
run_in "$d/proj" main.lpp
if [[ $RUN_CODE -ne 0 && "$RUN_ERR" == *"invalid module name"* ]] \
   && grep -q "PRECIOUS HAND-WRITTEN FILE" "$d/proj/x.lua"; then
    report_pass "import \"../x\" is rejected and does NOT overwrite the user's own x.lua"
else
    report_fail "import \"../x\" is rejected and does NOT overwrite the user's own x.lua" \
        "expected non-zero exit, 'invalid module name' on stderr, and proj/x.lua untouched" \
        "proj/x.lua now starts: $(head -c 60 "$d/proj/x.lua" | head -1)"
fi

d="$(new_project)"
w "$d" main.lpp <<'EOF'
import "/etc/passwd"
PRINT 1
EOF
expect_fail "an absolute module name is rejected" "$d" main.lpp "invalid module name"

d="$(new_project)"
w "$d" main.lpp <<'EOF'
import "a//b"
PRINT 1
EOF
expect_fail "a module name with an empty path segment is rejected" \
    "$d" main.lpp "invalid module name"

# ── 11. module isolation (Part 24) ───────────────────────────────────
# Full design rationale and measurements are in CHANGELOG.md; these
# pin the runtime behavior end to end (see test_transpiler2.c for the
# matching generated-code-shape unit tests).

d="$(new_project)"
w "$d" moda.lpp <<'EOF'
func helper()
    return "A-helper"
end
func runA()
    return helper()
end
EOF
w "$d" modb.lpp <<'EOF'
func helper()
    return "B-helper"
end
func runB()
    return helper()
end
EOF
w "$d" main.lpp <<'EOF'
import "moda"
import "modb"
PRINT moda.runA()
PRINT modb.runB()
PRINT typeof(helper)
EOF
expect_ok "two modules with a same-named private helper stay isolated" \
    "$d" main.lpp $'A-helper\nB-helper\nnil'

d="$(new_project)"
w "$d" ea.lpp <<'EOF'
Enum Color
    RED
    GREEN
End
EOF
w "$d" eb.lpp <<'EOF'
Enum Color
    BLUE
    YELLOW
    PINK
End
EOF
w "$d" main.lpp <<'EOF'
import "ea"
import "eb"
PRINT ea.Color.nameOf(1)
PRINT eb.Color.nameOf(1)
EOF
expect_ok "two modules with a same-named Enum keep their own values" \
    "$d" main.lpp $'RED\nBLUE'

d="$(new_project)"
w "$d" mod.lpp <<'EOF'
func setIt()
    strayIsolationTotal = 5
end
EOF
w "$d" main.lpp <<'EOF'
import "mod"
mod.setIt()
PRINT typeof(strayIsolationTotal)
EOF
expect_ok "a stray global write inside a module func does not leak to the importer" \
    "$d" main.lpp "nil"

d="$(new_project)"
w "$d" mod.lpp <<'EOF'
IF true THEN
    func inner()
        return "x"
    end
END
EOF
w "$d" main.lpp <<'EOF'
import "mod"
PRINT typeof(inner)
EOF
expect_ok "a func declared inside a top-level IF block does not leak to the importer" \
    "$d" main.lpp "nil"

d="$(new_project)"
{
    for i in $(seq 0 199); do
        printf 'func f%d()\n    return %d\nend\n' "$i" "$i"
    done
    printf 'func helper()\n    return "A"\nend\n'
} | w "$d" mod.lpp
w "$d" main.lpp <<'EOF'
import "mod"
PRINT mod.f0() .. " " .. mod.f199() .. " " .. mod.helper() .. " " .. typeof(f0) .. " " .. typeof(helper)
EOF
expect_ok "a module with 200 top-level funcs (over the hoisting safety margin) still isolates correctly" \
    "$d" main.lpp "0 199 A nil nil"

d="$(new_project)"
{
    for i in $(seq 0 199); do
        printf 'func fa%d()\n    return %d\nend\n' "$i" "$i"
    done
    printf 'func helper()\n    return "A-big"\nend\nfunc useHelper()\n    return helper()\nend\n'
} | w "$d" biga.lpp
{
    for i in $(seq 0 199); do
        printf 'func fb%d()\n    return %d\nend\n' "$i" "$i"
    done
    printf 'func helper()\n    return "B-big"\nend\nfunc useHelper()\n    return helper()\nend\n'
} | w "$d" bigb.lpp
w "$d" main.lpp <<'EOF'
import "biga"
import "bigb"
PRINT biga.useHelper()
PRINT bigb.useHelper()
EOF
expect_ok "two modules over the hoisting safety margin (200 funcs each) with a same-named helper still stay isolated" \
    "$d" main.lpp $'A-big\nB-big'

# ── 8. cross-module class inheritance (Part 24 checkpoint 5) ────────
d="$(new_project)"
w "$d" animal.lpp <<'EOF'
Class Animal
    var species = "unknown"
    var legs = 4

    func speak()
        PRINT self.species .. " says hello"
    end

    static func classify()
        return "Animalia"
    end
end
EOF
w "$d" main.lpp <<'EOF'
import "animal"

Class DogNoCtor extends animal.Animal
end

var d1 = DogNoCtor.new()
PRINT d1.species
PRINT d1.legs
d1:speak()
PRINT DogNoCtor.classify()
EOF
expect_ok "cross-module extends: method/static dispatch and field defaults all inherit with no own constructor" \
    "$d" main.lpp $'unknown\n4\nunknown says hello\nAnimalia'

d="$(new_project)"
w "$d" animal.lpp <<'EOF'
Class Animal
    var species = "unknown"
end
EOF
w "$d" main.lpp <<'EOF'
import "animal"

Class DogWithCtor extends animal.Animal
    func init(name)
        self.name = name
    end
end

var d2 = DogWithCtor.new("Rex")
PRINT d2.name
EOF
expect_ok_with_warning \
    "cross-module extends + own constructor: warns that the ancestor's field defaults are not auto-applied" \
    "$d" main.lpp "Rex" \
    "extends 'animal.Animal' across a module boundary and defines its own constructor"

# ── 9. LUAPP_PATH stdlib/shared-module search path (Part 24 checkpoint 7) ──
shared="$(new_project)"
w "$shared" greeter.lpp <<'EOF'
func hello(name)
    return "Hello, " .. name .. "!"
end
EOF

d="$(new_project)"
w "$d" main.lpp <<'EOF'
import "greeter"
PRINT greeter.hello("World")
EOF
unset LUAPP_PATH
expect_fail "import with no LUAPP_PATH set and the module not in the project dir fails at run time" \
    "$d" main.lpp "module 'greeter' not found"

export LUAPP_PATH="$shared"
expect_ok "import resolves via LUAPP_PATH when the module isn't in the project's own directory" \
    "$d" main.lpp "Hello, World!"

d="$(new_project)"
w "$d" main.lpp <<'EOF'
import "utils/math"
var v = math.Vec2(3, 4)
PRINT v.x
PRINT v.y
EOF
export LUAPP_PATH="/nonexistent-first-entry:$REPO_ROOT/src/libraries"
expect_ok "LUAPP_PATH tries multiple colon-separated directories in order until one has the module" \
    "$d" main.lpp $'3\n4'
unset LUAPP_PATH

# ── summary ─────────────────────────────────────────────────────────
echo
echo "════════════════════════════════════════"
echo " Module checks: $pass passed, $fail failed"
echo "════════════════════════════════════════"
[[ $fail -eq 0 ]]
