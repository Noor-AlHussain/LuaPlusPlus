#!/usr/bin/env bash
#
# tests/integration/run_bytelevel.sh -- byte-level input hardening, through
# the real lua++ CLI (Part 25 / L0.0).
#
# Why this exists: probing the lexer with hostile bytes found that
#   * a string literal over ~4094 bytes was cut and its TAIL WAS LEXED AS
#     CODE (data inside a string ran as a statement);
#   * any string over 511 bytes was silently truncated (Node.sval[512]);
#   * an identifier over 510 characters was split into two names;
#   * a number over 255 characters overflowed a stack buffer
#     (lx_read_number wrote into an unchecked char buf[256]);
#   * a NUL byte silently ended the program (everything after it ignored);
#   * `var = 5` declared a variable named "=" and emitted invalid Lua;
#   * lexer errors were recorded and then never read by anything.
# Each case below pins the fixed behavior.
#
# Test inputs are built with octal printf escapes and head -c, never \x
# (dash's printf does not understand \x, which once produced a test file
# that did not contain the bytes it claimed to).
#
# Usage:   ./run_bytelevel.sh /path/to/lua++
# Exit code: 0 if every case passes, 1 otherwise.

set -uo pipefail

LUAPP_BIN="${1:-./build/lua++}"
if [[ ! -x "$LUAPP_BIN" ]]; then
    echo "error: lua++ binary not found or not executable: $LUAPP_BIN" >&2
    exit 1
fi
LUAPP_BIN="$(cd "$(dirname "$LUAPP_BIN")" && pwd)/$(basename "$LUAPP_BIN")"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
fail=0
check_count=0

rep() { head -c "$2" /dev/zero | tr '\0' "$1"; }      # rep <char> <count>

# check <description> <file> <must-contain> [must-not-contain]
# A crash (exit status >= 124: timeout or fatal signal) always fails.
check() {
    local desc="$1" file="$2" want="$3" unwanted="${4:-}"
    check_count=$((check_count + 1))
    local out rc ok=1
    out="$(cd "$WORK" && timeout 10 "$LUAPP_BIN" "$file" 2>&1)"; rc=$?
    [[ "$out" == *"$want"* ]] || ok=0
    [[ -z "$unwanted" || "$out" != *"$unwanted"* ]] || ok=0
    [[ $rc -lt 124 ]] || ok=0
    if [[ $ok -eq 1 ]]; then
        echo "  PASS  $desc"
    else
        fail=$((fail + 1))
        echo "  FAIL  $desc  (exit status $rc)"
        echo "        expected to contain: $want"
        [[ -n "$unwanted" ]] && echo "        must NOT contain:    $unwanted"
        echo "        --- output (first 6 lines) ---"
        echo "$out" | head -n 6 | cut -c1-200 | sed 's/^/        /'
    fi
}

# -- 1. over-long literals --------------------------------------------
{ printf 'var s = "'; rep a 511; printf '"\nPRINT(#s)\n'; } > "$WORK/s511.lpp"
check "string of exactly 511 bytes keeps all its bytes" s511.lpp "511"

{ printf 'var s = "'; rep a 512; printf '"\nPRINT(#s)\n'; } > "$WORK/s512.lpp"
check "string of 512 bytes is an error, not a silent cut" s512.lpp "string literal too long (512 bytes"

{ printf 'var s = "'; rep a 4100; printf '"\nPRINT(#s)\n'; } > "$WORK/s4100.lpp"
check "string of 4100 bytes is an error (it used to desync the lexer)" s4100.lpp "string literal too long (4100 bytes"

{ printf "var s = '"; rep A 4090; printf ';PRINT("INJECTED-FROM-INSIDE-A-STRING");--'"'"'\nPRINT(#s)\n'; } > "$WORK/inject.lpp"
check "data inside a long string is never executed as code" inject.lpp "too long" "INJECTED-FROM-INSIDE-A-STRING"

{ printf 'var s = [['; rep b 9000; printf ']]\nPRINT(1)\n'; } > "$WORK/long.lpp"
check "bracket string over the limit is an error" long.lpp "string literal too long"

{ printf 'var '; rep x 600; printf ' = 7\n'; } > "$WORK/name600.lpp"
check "identifier of 600 characters is an error, not two names" name600.lpp "identifier too long"

{ printf 'var '; rep x 300; printf ' = 7\nPRINT('; rep x 300; printf ')\n'; } > "$WORK/name300.lpp"
check "identifier of 300 characters still works" name300.lpp "7"

{ printf 'PRINT('; rep 9 400; printf ')\n'; } > "$WORK/num400.lpp"
check "400-digit number is an error and cannot overflow the buffer" num400.lpp "number literal too long"

{ printf 'PRINT(0x'; rep f 400; printf ')\n'; } > "$WORK/hex400.lpp"
check "400-digit hex number is an error and cannot overflow the buffer" hex400.lpp "number literal too long"

# -- 2. unterminated / escapes ----------------------------------------
printf 'PRINT("abc\n' > "$WORK/unterminated.lpp"
check "unterminated string is an error" unterminated.lpp "unterminated string literal"

printf 'PRINT("a\\0b")\n' > "$WORK/nulescape.lpp"
check "the \\0 escape is an error (a token cannot hold a NUL)" nulescape.lpp '\0 escape'

# -- 3. bytes of the file itself --------------------------------------
printf 'PRINT(1)\n\0PRINT(2)\n' > "$WORK/nul.lpp"
check "a NUL byte in the file is an error, not a silent end of program" nul.lpp "NUL byte at line 2"

printf '\357\273\277PRINT(1)\n' > "$WORK/bom.lpp"
check "a UTF-8 byte-order mark is skipped without warnings" bom.lpp "1" "warning"

printf '\377\376P\000R\000I\000N\000T\000' > "$WORK/utf16.lpp"
check "a UTF-16 file gets a clear error" utf16.lpp "UTF-16"

printf 'var caf\303\251 = 1\n' > "$WORK/nonascii.lpp"
check "a non-ASCII byte outside strings is an error, not a mangled name" nonascii.lpp "unexpected byte 0xC3"

printf 'PRINT(1)\r\nPRINT(2)\r\nvar = \r\n' > "$WORK/crlf.lpp"
check "CRLF files report the right line number" crlf.lpp "crlf.lpp:3:"

# -- 4. malformed var ---------------------------------------------------
printf 'var = 5\nPRINT(1)\n' > "$WORK/varname.lpp"
check "var without a name is a parse error" varname.lpp "expected variable name"

# -- 5. the same checks reach files that are imported -----------------
mkdir -p "$WORK/proj"
printf 'import "m"\nPRINT(1)\n' > "$WORK/proj/main.lpp"
printf 'PRINT("in m")\n\0\n' > "$WORK/proj/m.lpp"
check "a NUL byte in an imported module is an error" proj/main.lpp "NUL byte"

# -- 6. ordinary programs are unaffected -------------------------------
printf 'var x = 5\nPRINT(x * 2)\n' > "$WORK/ok.lpp"
check "an ordinary program still runs" ok.lpp "10"

echo ""
echo "========================================"
echo " Byte-level checks: $((check_count - fail))/$check_count passed"
echo "========================================"

exit $((fail > 0 ? 1 : 0))
