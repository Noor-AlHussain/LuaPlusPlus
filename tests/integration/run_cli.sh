#!/usr/bin/env bash
#
# tests/integration/run_cli.sh [LUAPP_BIN] -- the lua++ command line
# (Part 25 checkpoint 4 / L0.3).
#
# lua++ used to take flags (--dump, -e, --interp, --bench, --jit, --verbose)
# and now takes commands: run, eval, repl, emit, version, help. The tree-walk
# interpreter left the binary for lppdb. This pins the new contract:
#
#   - every command does what it says, and `lua++ file` still means `run`;
#   - exit codes: 0 ok, 1 compile or runtime error, 2 usage error -- and `emit`
#     exits 1 on a compile error (the old --dump said 0: B-025);
#   - a mistyped command, a missing or surplus argument and an unknown option
#     are usage errors, never "last positional wins";
#   - every removed flag is refused with the command to use instead;
#   - --no-jit really turns the LuaJIT compiler off (jit.status() says so);
#   - the product carries no interpreter (read from the symbol table when the
#     binary has one).
#
# Usage:   ./run_cli.sh /path/to/lua++
# Exit code: 0 if every check passes.

set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT" || exit 1
BIN="${1:-./lua++}"
[[ -x "$BIN" ]] || { echo "error: lua++ binary not found or not executable: $BIN" >&2; exit 1; }
BIN="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")"
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
VER="$(head -n 1 "$ROOT/VERSION" | tr -d '\r\n')"   # the one place the version lives

total=0; fail=0
printf 'PRINT "hello " .. 40 + 2\n'                         > "$WORK/hello.lpp"
printf 'var = 5\n'                                          > "$WORK/bad.lpp"
printf -- '-- a comment\nvar x = 1 -- trailing\nPRINT x\n'   > "$WORK/cm.lpp"

ok()  { total=$((total + 1)); echo "  PASS  $1"; }
bad() { total=$((total + 1)); fail=$((fail + 1)); echo "  FAIL  $1"; shift; for l in "$@"; do echo "        $l"; done; }

# check <description> <want_rc> <stdout has | = empty | "" any> <stderr has | = empty | "" any> -- args...
check() {
    local desc="$1" want="$2" oh="$3" eh="$4"; shift 5
    timeout 10 "$BIN" "$@" > "$WORK/o" 2> "$WORK/e" < /dev/null; local rc=$?
    local why=()
    [[ $rc -eq $want ]] || why+=("exit $rc, wanted $want")
    if   [[ "$oh" == "=" ]]; then [[ ! -s "$WORK/o" ]] || why+=("stdout is not empty: $(head -c 120 "$WORK/o")")
    elif [[ -n "$oh" ]];     then grep -qF -- "$oh" "$WORK/o" || why+=("stdout lacks: $oh")
    fi
    if   [[ "$eh" == "=" ]]; then [[ ! -s "$WORK/e" ]] || why+=("stderr is not empty: $(head -c 120 "$WORK/e")")
    elif [[ -n "$eh" ]];     then grep -qF -- "$eh" "$WORK/e" || why+=("stderr lacks: $eh")
    fi
    if [[ ${#why[@]} -eq 0 ]]; then ok "$desc"; else bad "$desc" "${why[@]}" "args: $*"; fi
}

capture() {  # capture <name> args... : stdout, stderr and exit code into $WORK/<name>.{out,err,rc}
    local n="$1"; shift
    timeout 10 "$BIN" "$@" > "$WORK/$n.out" 2> "$WORK/$n.err" < /dev/null; echo $? > "$WORK/$n.rc"
}
same_result() {  # same_result <description> <nameA> <nameB>
    if cmp -s "$WORK/$2.out" "$WORK/$3.out" && cmp -s "$WORK/$2.err" "$WORK/$3.err" && cmp -s "$WORK/$2.rc" "$WORK/$3.rc"
    then ok "$1"; else bad "$1" "stdout, stderr or exit code differ between $2 and $3"; fi
}

echo "lua++ command line"

# ── running ─────────────────────────────────────────────────────────
check "run <file> runs the program"                   0 "hello 42" "="  -- run "$WORK/hello.lpp"
check "<file> alone is the same as run"               0 "hello 42" "="  -- "$WORK/hello.lpp"
capture a run "$WORK/hello.lpp"; capture b "$WORK/hello.lpp"
same_result "run <file> and <file> are identical in stdout, stderr and exit code" a b
check "eval runs a snippet"                           0 "42" "="        -- eval 'PRINT 42'
check "eval -- takes code that starts with a dash"    0 "7" "="         -- eval -- $'-- a comment\nPRINT 7'
check "a runtime error exits 1 and says so"           1 "=" "Runtime Error"  -- eval 'PRINT nil + 1'
check "a compile error exits 1 and prints the error"  1 "=" "error[LPP1005]: expected variable name" -- run "$WORK/bad.lpp"

# The default error text is the report `lppdb check` prints (decision 11): the code and
# the message, the location, the source line, an underline -- and never again the old
# one-line "Parse Error [Line N:C]" form, whichever way the program reaches the compiler.
capture ce run "$WORK/bad.lpp"
if grep -qF 'bad.lpp:1:5' "$WORK/ce.err" && grep -qF '1 | var = 5' "$WORK/ce.err" && grep -qE '^  \|     \^' "$WORK/ce.err"; then
    ok "a compile error shows the location, the source line and an underline"
else bad "a compile error shows the location, the source line and an underline" "$(head -c 300 "$WORK/ce.err")"; fi
legacy=0
for args in "run $WORK/bad.lpp" "emit $WORK/bad.lpp" "$WORK/bad.lpp" "eval var=5"; do
    timeout 10 "$BIN" $args > "$WORK/lo" 2> "$WORK/le" < /dev/null
    if grep -qF 'Parse Error [Line' "$WORK/le" "$WORK/lo" || grep -qF 'Lexer Error [Line' "$WORK/le" "$WORK/lo"; then legacy=1; fi
done
[[ $legacy -eq 0 ]] && ok "run, emit, <file> and eval no longer print the old Parse Error [Line N:C] text" \
                    || bad "run, emit, <file> and eval no longer print the old Parse Error [Line N:C] text" "the old text came back"
printf 'if x then\nPRINT 1\n' > "$WORK/unclosed.lpp"
check "an unclosed block names the line that opened it"  1 "=" "this 'if' is never closed" -- run "$WORK/unclosed.lpp"
check "eval calls its code <stdin>"                      1 "=" "<stdin>:1:9"              -- eval 'var x = = 1'
# B-043: a ?. chain three deep, and ?? over a ?. chain, returned nil or the fallback because the
# generated function tested a temp name that another expression had overwritten
check "a ?. chain three deep gives the value (B-043)"    0 "deep" "=" -- eval 'var a = { b = { c = { d = "deep" } } } PRINT a?.b?.c?.d'
check "?? over a ?. chain keeps the value that is there"  0 "deep" "=" -- eval 'var a = { b = { c = { d = "deep" } } } PRINT a?.b?.c?.d ?? "fallback"'
# B-047: false is a value, not an absence. `a ~= nil and a or b` turned a false into b, and
# `a ~= nil and a.f or nil` turned a false field into nil; neither printed a message.
check "?? keeps a false that is there (B-047)"            0 "false" "=" -- eval 'var cfg = { sound = false } PRINT cfg.sound ?? true'
check "?. passes a false field through (B-047)"           0 "false" "=" -- eval 'var cfg = { sound = false } PRINT cfg?.sound'
check "?. on a field named like a Lua keyword loads (B-047)" 0 "5" "=" -- eval 'var r = { end = 5 } PRINT r?.end'
check "t[f()] ?? x calls f once (B-047)"                  0 "1"     "=" -- eval 'var c = 0 func k() c = c + 1 return "k" end var t = { k = 5 } var x = t[k()] ?? 0 PRINT c'
check "?? over a call keeps the value that is there"       0 "kept"  "=" -- eval 'func g() return "kept" end func h() return "other" end PRINT g() ?? h()'
check "?? over a call falls back when the call gives nil"  0 "other" "=" -- eval 'func g() return nil end func h() return "other" end PRINT g() ?? h()'
# ...and a generated file that calls the helpers behind ?? and ?. defines them: `lua++ run` has
# _luapp_coalesce as a global, so only the text of `lua++ emit` shows a program that would fail on its own.
helper_files=0; helper_undefined=""
for f in src/libraries/*/*.lpp examples/*.lpp tests/golden/cases/*.lpp tests/integration/*.lpp tests/integration/spans/*.lpp; do
    timeout 10 "$BIN" emit "$f" > "$WORK/em.lua" 2> /dev/null < /dev/null || continue
    helper_files=$((helper_files + 1))
    for h in _luapp_coalesce _luapp_nav; do
        calls=$(grep -c "$h(" "$WORK/em.lua"); defs=$(grep -c "^local \(function \)\?$h[;(]" "$WORK/em.lua")
        if [[ $defs -eq 0 && $calls -gt 0 ]]; then helper_undefined="$helper_undefined $f:$h"; fi
    done
done
if [[ $helper_files -ge 100 && -z "$helper_undefined" ]]; then
    ok "emit defines _luapp_coalesce / _luapp_nav in every file that calls them ($helper_files files)"
else bad "emit defines _luapp_coalesce / _luapp_nav in every file that calls them" "files checked: $helper_files (want 100 or more)" "calls without a definition:$helper_undefined"; fi
printf '\xef\xbb\xbfvar = 5\n' > "$WORK/bom.lpp"
check "a BOM does not move the reported column"          1 "=" "bom.lpp:1:5"             -- run "$WORK/bom.lpp"
printf 'PRINT 1\0PRINT 2\n' > "$WORK/nul.lpp"
check "a NUL byte is a diagnostic with a code too"       1 "=" "error[LPP0002]"           -- run "$WORK/nul.lpp"
printf 'var x = = "a\xe2\x80\xaeb"\n' > "$WORK/bidi.lpp"
capture bi run "$WORK/bidi.lpp"
if grep -qF '<U+202E>' "$WORK/bi.err" && ! LC_ALL=C grep -qF $'\xe2\x80\xae' "$WORK/bi.err"; then
    ok "a bidirectional control character in the quoted line is escaped, not echoed (B-031)"
else bad "a bidirectional control character in the quoted line is escaped, not echoed (B-031)" "$(head -c 300 "$WORK/bi.err")"; fi
printf 'var x = = "\033[31mred"\n' > "$WORK/esc.lpp"
capture es run "$WORK/esc.lpp"
if ! LC_ALL=C grep -qF $'\033' "$WORK/es.err" && [[ -s "$WORK/es.err" ]]; then
    ok "an ESC byte in the quoted line never reaches the terminal"
else bad "an ESC byte in the quoted line never reaches the terminal" "$(head -c 300 "$WORK/es.err" | od -c | head -3)"; fi
check "a file that cannot be opened exits 1"          1 "=" "cannot open"    -- run "$WORK/nope.lpp"
check "<file> that cannot be opened exits 1"          1 "=" "cannot open"    -- "$WORK/nope.lpp"

# ── --time and --no-jit ─────────────────────────────────────────────
check "run --time prints the time on stderr, not stdout" 0 "hello 42" "[lua++] " -- run --time "$WORK/hello.lpp"
check "--time after the file works too"                  0 "hello 42" "[lua++] " -- "$WORK/hello.lpp" --time
timeout 10 "$BIN" run --time "$WORK/hello.lpp" > "$WORK/o" 2> /dev/null < /dev/null
if grep -qF "[lua++]" "$WORK/o"; then bad "--time keeps its line out of stdout" "found [lua++] in stdout"
else ok "--time keeps its line out of stdout"; fi
check "eval --time prints the time on stderr"            0 "42" "[lua++] "        -- eval --time 'PRINT 42'

out="$(timeout 10 "$BIN" eval 'PRINT jit.status()' 2>&1 < /dev/null)"
[[ "$out" == true* ]]  && ok "the JIT compiler is on by default (jit.status() is true)" || bad "the JIT compiler is on by default" "got: ${out:0:40}"
out="$(timeout 10 "$BIN" eval --no-jit 'PRINT jit.status()' 2>&1 < /dev/null)"
[[ "$out" == false* ]] && ok "eval --no-jit turns the JIT compiler off (jit.status() is false)" || bad "eval --no-jit" "got: ${out:0:40}"
out="$(timeout 10 "$BIN" run --no-jit "$WORK/hello.lpp" 2>&1 < /dev/null)"
[[ "$out" == "hello 42" ]] && ok "run --no-jit gives the same output" || bad "run --no-jit gives the same output" "got: ${out:0:40}"

# ── emit ────────────────────────────────────────────────────────────
check "emit prints the generated Lua and nothing else" 0 'print(("hello "' "="  -- emit "$WORK/hello.lpp"
timeout 10 "$BIN" emit "$WORK/hello.lpp" > "$WORK/o" 2>&1 < /dev/null
if grep -qx "hello 42" "$WORK/o"; then bad "emit does not run the program" "the program's output appeared"
else ok "emit does not run the program"; fi
check "emit on a compile error exits 1 (B-025)"        1 "=" "error[LPP1005]"   -- emit "$WORK/bad.lpp"
capture a run "$WORK/bad.lpp"; capture b emit "$WORK/bad.lpp"
same_result "emit and run print the same compile error and exit code" a b
check "emit --comments keeps the comment header"       0 "-- Generated by" "="  -- emit --comments "$WORK/cm.lpp"
timeout 10 "$BIN" emit "$WORK/cm.lpp" > "$WORK/o" 2>&1 < /dev/null
if grep -qF -- "-- Generated by" "$WORK/o"; then bad "emit without --comments has no comment header" "header present"
else ok "emit without --comments has no comment header"; fi
check "emit on a file that cannot be opened exits 1"   1 "=" "cannot open"       -- emit "$WORK/nope.lpp"

# ── usage errors are exit 2 ─────────────────────────────────────────
check "a mistyped command is a usage error"            2 "=" "unknown command 'hepl'"        -- hepl
check "run without a file"                             2 "=" "missing <file.lpp>"            -- run
check "run with a second file (no 'last one wins')"    2 "=" "unexpected argument"           -- run "$WORK/hello.lpp" "$WORK/cm.lpp"
check "<file> with a second file"                      2 "=" "unexpected argument"           -- "$WORK/hello.lpp" "$WORK/cm.lpp"
check "eval without code"                              2 "=" "missing <code>"                -- eval
check "eval with unquoted code (two arguments)"        2 "=" "quote the code"                -- eval 'PRINT 1' 'PRINT 2'
check "emit without a file"                            2 "=" "missing <file.lpp>"            -- emit
check "emit with two files"                            2 "=" "unexpected argument"           -- emit "$WORK/hello.lpp" "$WORK/cm.lpp"
check "an unknown option"                              2 "=" "unknown option '--bogus'"      -- run --bogus "$WORK/hello.lpp"
check "an option the command does not take"            2 "=" "unknown option '--comments'"   -- run --comments "$WORK/hello.lpp"
check "repl takes no file"                             2 "=" "unexpected argument"           -- repl "$WORK/hello.lpp"
check "version takes no argument"                      2 "=" "takes no arguments"            -- version extra
check "help of an unknown command"                     2 "=" "unknown command 'bogus'"       -- help bogus
check "a usage error points at the help"               2 "=" "Try: lua++ help"               -- hepl

# ── removed flags say what to use instead ───────────────────────────
check "--interp moved to lppdb"                        2 "=" "lppdb interp"                  -- --interp "$WORK/hello.lpp"
check "--interp after a command is refused too"        2 "=" "lppdb interp"                  -- run --interp "$WORK/hello.lpp"
check "--bench was removed with the interpreter"       2 "=" "benchmarks/"                   -- --bench
check "--dump became emit"                             2 "=" "lua++ emit"                    -- --dump "$WORK/hello.lpp"
check "-e became eval"                                 2 "=" "lua++ eval"                    -- -e 'PRINT 1'
check "--jit has nothing to select any more"           2 "=" "no longer exists"              -- --jit "$WORK/hello.lpp"
check "--verbose became --time / --comments"           2 "=" "--time"                        -- --verbose "$WORK/hello.lpp"
check "-v became --time / --comments"                  2 "=" "--time"                        -- -v "$WORK/hello.lpp"

# ── help and version ────────────────────────────────────────────────
check "help lists the commands"                        0 "Commands:" "=" -- help
check "help points at lppdb"                           0 "lppdb check" "=" -- help
check "--help is help"                                 0 "Commands:" "=" -- --help
check "-h is help"                                     0 "Commands:" "=" -- -h
capture a help; capture b --help
same_result "help and --help print the same" a b
for c in run eval repl emit version help; do
    check "help $c" 0 "Usage: lua++ $c" "=" -- help "$c"
    capture a help "$c"; capture b "$c" --help
    same_result "help $c and $c --help print the same" a b
done
timeout 10 "$BIN" help > "$WORK/o" 2>&1 < /dev/null
if grep -qE -- '--(interp|bench|dump|jit|verbose)' "$WORK/o"; then bad "help names none of the removed flags" "a removed flag is still advertised"
else ok "help names none of the removed flags"; fi
check "version prints the Lua++ version"               0 "Lua++ $VER" "=" -- version
check "version prints the LuaJIT version"              0 "LuaJIT" "="  -- version
capture a version; capture b --version
same_result "version and --version print the same" a b

# ── the interactive session ─────────────────────────────────────────
repl() { printf '%b' "$1" | timeout 10 "$BIN" "${@:2}" 2>&1; }
out="$(repl 'PRINT 21 * 2\nexit\n')"
[[ "$out" == *"42"* && "$out" == *"Lua++"* ]] && ok "no arguments starts the session" || bad "no arguments starts the session" "$out"
[[ "$(repl 'PRINT 1\nexit\n')" == "$(repl 'PRINT 1\nexit\n' repl)" ]] && ok "repl is the same as no arguments" || bad "repl is the same as no arguments"
out="$(repl 'exit\n' repl --no-jit)"
[[ "$out" == *"(JIT off)"* ]] && ok "repl --no-jit says the JIT is off in its banner" || bad "repl --no-jit banner" "$out"
out="$(repl 'jit off\nPRINT jit.status()\nexit\n')"
[[ "$out" == *"JIT compiler off"* && "$out" == *"false"* ]] && ok "jit off inside the session turns the compiler off" || bad "jit off inside the session" "$out"
out="$(repl 'jit off\njit on\nPRINT jit.status()\nexit\n')"
[[ "$out" == *"JIT enabled"* && "$out" == *"true"* ]] && ok "jit on turns it back on" || bad "jit on inside the session" "$out"
out="$(repl 'help\nexit\n')"
[[ "$out" != *"bench"* && "$out" != *"AST"* && "$out" != *"nterpreter"* ]] \
    && ok "the session's help mentions neither bench nor the interpreter" || bad "the session's help" "$out"
out="$(repl 'dump PRINT 1\nexit\n')"
[[ "$out" == *"print(1)"* ]] && ok "dump <code> inside the session still shows the generated Lua" || bad "dump inside the session" "$out"

# ── the product carries no interpreter ──────────────────────────────
syms=""; command -v nm > /dev/null && syms="$(nm "$BIN" 2> /dev/null)"
if grep -qE ' (T|t) main$' <<< "$syms"; then
    n="$(grep -cE ' interp_(new|exec|free)$' <<< "$syms")"
    [[ "$n" -eq 0 ]] && ok "the binary carries no interpreter symbols" || bad "the binary carries no interpreter symbols" "found $n interp_* functions"
    n="$(grep -cE ' (luaL_newstate|lua_pcall|luaL_loadbuffer)$' <<< "$syms")"
    [[ "$n" -gt 0 ]] && ok "the probe sees LuaJIT in the binary (so the interpreter check can fail)" || bad "the probe sees LuaJIT in the binary" "no LuaJIT symbols found"
else
    echo "  SKIP  the binary has no symbol table (stripped?): interpreter check not run"
fi

echo ""
echo "========================================"
echo " CLI checks: $((total - fail))/$total passed"
echo "========================================"
exit $((fail > 0 ? 1 : 0))
