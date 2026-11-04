#!/usr/bin/env bash
#
# tests/integration/run_purity.sh -- the compile pipeline performs no I/O,
# proven from the object files (Part 25 checkpoint 2 / L0.1).
#
# The claim: the lexer, the parser, the diagnostics library and every
# transpiler2 stage touch no stream, no file, no environment, no clock and
# never end the process. They take memory in and give memory back; the
# DRIVER (main_luajit.c, main_lppdb.c, depwalk.c) does all the talking. That is
# what lets a hostile .lpp file be parsed without the parser being able to
# print, write, exec or exit -- the first brick of the planned privilege
# split (CSP-L), and the reason diagnostics are data rather than stderr.
#
# How it is checked: every stage is compiled to an object file and `nm -u`
# lists the symbols it imports. Anything on the deny list fails the run.
# (gcc turns fprintf(stderr, "x") into fwrite + stderr and printf into
# puts / __printf_chk, so the list names those spellings too.)
#
# Known debt, ratcheted: the tree-walk interpreter's print builtin and
# rand() are real I/O. Its imports may not GROW beyond the recorded set;
# they should shrink when output and randomness become injected.
#
# Before this checkpoint 5 of the 14 stage objects failed this check
# (parser: puts/stdout from a debug AST dump; emit.c: exit/fwrite/stderr;
# sourcemap.c, symbol_table.c, transpiler_core.c: stderr).
#
# Usage:   ./run_purity.sh            (from anywhere)
# Exit code: 0 if every pure stage is clean and the interpreter did not grow.

set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT" || exit 1
command -v nm >/dev/null || { echo "error: nm not found (binutils)" >&2; exit 1; }

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

DENY='^(exit|_exit|_Exit|abort|quick_exit|atexit|printf|vprintf|fprintf|vfprintf|dprintf|puts|fputs|putchar|putc|fputc|fwrite|fread|fopen|freopen|fdopen|fclose|fflush|fgets|fgetc|getc|getchar|gets|scanf|fscanf|vscanf|stdin|stdout|stderr|getenv|secure_getenv|setenv|putenv|system|popen|pclose|unlink|remove|rename|mkdir|rmdir|chdir|open|openat|creat|close|read|write|fork|vfork|execv|execve|execvp|execl|execlp|socket|connect|bind|listen|accept|send|recv|dlopen|dlsym|rand|srand|random|srandom|time|clock|gettimeofday|clock_gettime|getpid|signal|sigaction|raise|kill)$|^__(v?f?printf|dprintf|fread|fgets|read)_chk$'
INTERP_ALLOWED=" printf __printf_chk putchar puts rand "     # the recorded debt

pass=0; fail=0; total=0

imports_of() {   # imports_of <file.c> -> sorted, deduplicated deny-listed imports
    local o="$WORK/$(echo "$1" | tr '/' '_').o"
    gcc -O2 -w -I src -I src/transpiler2 -I luajit/src -c "$1" -o "$o" || { echo "BUILD-FAILED"; return; }
    nm -u "$o" | awk '{print $2}' | sed 's/@.*//' | grep -E "$DENY" | sort -u | tr '\n' ' '
}

PURE="$(find src/diag -name '*.c' | sort | tr '\n' ' ') src/lexer/lexer.c src/parser/parser.c $(find src/transpiler2 -name '*.c' | sort | tr '\n' ' ')"
for f in $PURE; do
    total=$((total + 1))
    bad="$(imports_of "$f")"
    if [[ -z "$bad" ]]; then
        pass=$((pass + 1)); echo "  PASS  $f: no I/O imports"
    else
        fail=$((fail + 1)); echo "  FAIL  $f imports: $bad"
    fi
done

total=$((total + 1))
bad="$(imports_of src/interpreter/interpreter.c)"
grew=""
for sym in $bad; do [[ "$INTERP_ALLOWED" == *" $sym "* ]] || grew="$grew $sym"; done
if [[ -z "$grew" ]]; then
    pass=$((pass + 1)); echo "  PASS  src/interpreter/interpreter.c: known debt only ($bad)"
else
    fail=$((fail + 1)); echo "  FAIL  src/interpreter/interpreter.c gained new I/O imports:$grew"
fi

echo ""
echo "========================================"
echo " Purity checks: $pass/$total passed"
echo "========================================"
exit $((fail > 0 ? 1 : 0))
