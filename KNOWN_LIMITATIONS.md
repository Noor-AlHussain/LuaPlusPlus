# Known limitations

Lua++ is an experimental beta. This page lists what does not work yet, what
has not been tested, and what we do not know. Every example on it is run by
`tests/integration/run_docs.sh`: when a limitation stops being true, that test
fails and the entry is removed.

## Where it has been tested

- **Tested:** Linux on x86-64 (the unit, golden and integration suites, the
  sanitizer sweep, the benchmarks).
- **Not tested:** Windows, macOS, and Linux on ARM64 including Android
  (Termux). The LuaJIT library for those platforms is built on first use
  (`make luajit`) and that path has not been run there. If you run `make test`
  on one of them, please tell us how it went.

## The language

<!-- finding: B-013 -->
### `obj.method()` does not pass `self`

Methods are compiled as colon methods. Calling one with a dot passes no
`self`, so the method fails on LuaJIT. Call methods with a colon:
`obj:method()`. The tree-walk interpreter (`lppdb interp`) binds `self` for
dot-calls, so the two disagree on this program. Whether the language should
bind it is undecided.

```lpp
-- dotcall.lpp
Class P
    var n = ""
    func init(name)
        self.n = name
    end
end
var p = new P("a")
p.init("b")
PRINT p.n
```

```
$ lua++ run dotcall.lpp
Runtime Error: dotcall.lpp:5: attempt to index local 'self' (a string value)
```

```
$ lppdb interp dotcall.lpp
b
```

<!-- finding: B-048 -->
### `obj?.method()` is not a safe call

`?.` followed by `(` is read as an ordinary dot-call. It does not stop when
`obj` is nil, and like any dot-call (the entry above) it passes no `self`. `?.`
is for fields; test with `IF obj != nil THEN` before calling. Both backends
stop on this program, so it is not a divergence.

```lpp
-- safecall.lpp
var o = nil
PRINT o?.name()
```

```
$ lua++ run safecall.lpp
Runtime Error: safecall.lpp:3: attempt to index local 'o' (a nil value)
```

<!-- finding: B-014 -->
### `tostring(obj)` on a class instance overflows the stack

The `__tostring` that Lua++ generates for a class calls `tostring(self)`.

```lpp
-- tostring.lpp
Class A
    var x = 1
end
PRINT tostring(new A())
```

<!-- doctest: exit 1, contains "stack overflow" -->
```bash
build/lua++ run tostring.lpp
```

<!-- finding: B-024 -->
### Errors inside an f-string `{...}` are found at run time, not at compile time

```lpp
-- fstring.lpp
var a = 1
var s = f"x={1 +} y={a}"
PRINT s
```

```
$ lppdb check fstring.lpp
fstring.lpp: no errors
```

<!-- doctest: exit 1, contains "attempt to perform arithmetic on a nil value" -->
```bash
build/lua++ run fstring.lpp
```

<!-- finding: B-042 -->
### A run-time error inside an f-string is reported on line 1

Whatever line the f-string is on, the error names line 1. The same
mistake outside an f-string is reported on the right line.

```lpp
-- fline.lpp
var a = 1
var b = 2
var s = f"{a + nil}"
PRINT s
```

```
$ lua++ run fline.lpp
Runtime Error: fline.lpp:1: attempt to perform arithmetic on a nil value
```

<!-- finding: B-038 -->
### A keyword used as a name can swallow the next line

`var y =` followed by a line that starts with a word the parser also accepts
as a name makes that word the initializer. `lppdb check` says there are no
errors, and `lua++` runs the file and prints a warning.

```lpp
-- discarded.lpp
var y =
PRINT y
```

```
$ lppdb check discarded.lpp
discarded.lpp: no errors
```

<!-- doctest: contains "expression discarded" -->
```bash
build/lua++ run discarded.lpp
```

<!-- finding: B-001 -->
### A string literal can be at most 511 bytes

A longer one is an error. Join pieces with `..` or load the text from a file.

<!-- doctest: exit 1, contains "string literal too long" -->
```bash
build/lua++ eval "PRINT \"$(head -c 600 /dev/zero | tr '\0' x)\""
```

<!-- finding: B-011 -->
### Identifiers are ASCII only

A non-ASCII byte outside a string or a comment is an error. Whether Unicode
identifiers will be allowed is undecided.

<!-- doctest: error -->
```lpp
-- naive.lpp
var naïve = 1
```

<!-- doctest: exit 1, contains "only allowed inside strings and comments" -->
```bash
build/lppdb check naive.lpp
```

<!-- finding: B-035 -->
### Programs cannot receive arguments

There is no `arg` table, and `lua++ run` refuses arguments after the file.

<!-- doctest: exit 2, contains "script arguments are not supported yet" -->
```bash
build/lua++ run examples/hello_world.lpp a
```

## Speed

<!-- finding: ternary -->
### A ternary whose first branch is not a literal is a function call

`cond ? a : b` compiles to `cond and a or b` only when `a` is a literal that
cannot be `false` or `nil`. Otherwise it compiles to a function that is
created and called on every evaluation, which LuaJIT does not compile into a
trace. In a loop of 1,000,000 iterations on our x86-64 test machine, the
ternary version below took about 57 ms and the same logic written with `IF`
took about 3.5 ms (about 16 times). Use `IF` in code that runs very often.

```lpp
-- ternary.lpp
var a = 1
var b = 2
var s = 0
for i = 1, 1000000 do
    s = s + (i % 2 == 0 ? a : b)
end
PRINT s
```

```lpp
-- branch.lpp
var a = 1
var b = 2
var s = 0
for i = 1, 1000000 do
    var v = b
    IF i % 2 == 0 THEN v = a END
    s = s + v
end
PRINT s
```

<!-- doctest: contains "[lua++]" -->
```bash
build/lua++ run --time ternary.lpp
build/lua++ run --time branch.lpp
```

<!-- finding: coalesce-closure -->
### A `??` over a call, with a right side that is not a plain value, is a function call

`a ?? b` compiles to a call of a one-line helper when `b` is a literal, a name,
`self` or `{}`. When `b` is anything else it still makes no function if `a` is
a name, a field, an index or a `?.` chain: the helper is called with `b`
guarded so that it runs only when `a` is nil. When `a` contains a call
(`f() ?? g()`) and `b` is not a plain value, it compiles to a function that is
created and called on every evaluation, the same cost as a ternary with a
non-literal branch. Store the call in a variable first, or use `IF`.
`benchmarks/sugar/run.sh` prints what each form costs on your machine, next to
the plain code that does the same job (the row for `f() ?? g()` is this one).

<!-- doctest: skip: prints a table of timings; run it on your machine -->
```bash
benchmarks/sugar/run.sh build/lua++
```

Closures created inside a hot loop, generators built on `coroutine.yield`, and
`string.gsub`, `string.match` and `string.gmatch` are slow for the same
reason: stock LuaJIT does not compile them. We measured this on the stock
library; the benchmark scripts for these are not in the repository yet.

## Checking a file

<!-- finding: B-029 -->
### `lppdb check` can say "no errors" about a file that LuaJIT then refuses

On a corpus of 2,500 files made by mutating our own test files (seed 7), the
front end rejected 1,563 of them, accepted 896 that LuaJIT loads, and accepted
41 (1.6%) that LuaJIT refuses. Reproduce it with
`tests/lppdb/run_detection_baseline.sh build/lua++ 2500 7`.

<!-- finding: B-039 -->
### `lppdb check` reports errors only

The warnings that `lua++` prints while it compiles (the "expression discarded"
one above) are not part of `check`, so a file can be clean for `check` and
still warn when `lua++` compiles it.

<!-- finding: B-046 -->
### After an error, a stray `end` right behind it is not reported

After an error `check` skips to the next statement and goes on. A stray `end`
right after the broken statement is skipped with it, so `check` reports one
error where there are two; the second shows up on the next run, once the first
is fixed. The same goes for a second error inside the same statement.

<!-- doctest: error -->
```lpp
-- two.lpp
var = 5
end
```

<!-- doctest: exit 1, contains "two.lpp:2:5" -->
```bash
build/lppdb check two.lpp
```

<!-- doctest: error -->
```lpp
-- one.lpp
var x = 5
end
```

<!-- doctest: exit 1, contains "one.lpp:3:1" -->
```bash
build/lppdb check one.lpp
```

<!-- finding: B-026 -->
### An error at the end of a file is reported one line too far

The end of the file is on the line after the last token when the file ends
with a newline. For an unclosed `if`, `while` and the like, the "never
closed" note points at the right place.

<!-- doctest: error -->
```lpp
-- eof.lpp
var x = 1 +
```

<!-- doctest: exit 1, contains "eof.lpp:3:1" -->
```bash
build/lppdb check eof.lpp
```

<!-- finding: B-012 -->
### Bidirectional control characters in a string are not reported

A string can contain characters such as U+202E that make source code display
differently from what it does (the "Trojan Source" attack). `lppdb check` does
not warn about them. It does escape them when it prints a line of source.

<!-- doctest: setup -->
```bash
printf 'PRINT "a\xe2\x80\xaeb"\n' > bidi.lpp
```

<!-- doctest: contains "no errors" -->
```bash
build/lppdb check bidi.lpp
```

<!-- finding: B-033 -->
### The interpreter and the JIT disagree in places

`lppdb interp` is lenient where LuaJIT is strict. It is the oracle the JIT is
tested against, not a runtime to build programs on. These two commands run the
same line:

```
$ lppdb interp -e 'PRINT nil + 1'
1
```

```
$ lua++ eval 'PRINT nil + 1'
Runtime Error: <stdin>:1: attempt to perform arithmetic on a nil value
```

Static members are another place: the interpreter cannot run them yet.

```lpp
-- statics.lpp
Class Counter
    static var total = 0
    static func increment()
        Counter.total = Counter.total + 1
        return Counter.total
    end
end
PRINT Counter.increment()
```

```
$ lua++ run statics.lpp
1
```

<!-- doctest: exit 1, contains "cannot set field 'total' on non-table value" -->
```bash
build/lppdb interp statics.lpp
```

The interpreter also cannot index an array literal: `t[1]` is nil there, although `#t` and `FOR ... IN` work.

```lpp
-- indexing.lpp
var t = { 10, 20, 30 }
PRINT t[1]
```

```
$ lua++ run indexing.lpp
10
```

```
$ lppdb interp indexing.lpp
nil
```

A `?.` on a value that is neither nil nor a table (a number, a `false`) is a
fourth place: the interpreter answers nil, and LuaJIT raises the error that
`.` would raise.

```lpp
-- navfalse.lpp
var cfg = { sound = false }
PRINT cfg?.sound?.volume
```

```
$ lua++ run navfalse.lpp
Runtime Error: navfalse.lpp:3: attempt to index a boolean value
```

```
$ lppdb interp navfalse.lpp
nil
```

<!-- finding: B-032 -->
### SARIF output is not validated against the official schema

`lppdb check --format=sarif` is checked structurally by
`tests/integration/validate_reports.py`, but it has not been run against the
official SARIF 2.1.0 JSON schema.

### `lppdb check` takes one file

There is no project mode yet.

## Security

<!-- finding: B-021 -->
- **No hardening flags by default.** The build does not enable stack
  protector, `_FORTIFY_SOURCE` or control-flow protection. We measured that
  set at +0.8% on transpiling a 1,717-line file with every suite passing; it
  is not switched on yet.
<!-- finding: B-022 -->
- **No coverage-guided fuzzing.** The repository has no libFuzzer or AFL
  harness. What it has is a mutation corpus run under AddressSanitizer and
  UBSan (`tests/integration/run_sanitizers.sh`,
  `tests/lppdb/run_detection_baseline.sh`).
<!-- finding: B-019 -->
- **The vendored LuaJIT is older than upstream.** It is version 2.1.1774638290
  (27 March 2026) and has not been updated since.
<!-- finding: B-020 -->
- **Memory use.** An AST node is 928 bytes and a token 1,044 bytes, because
  strings live in fixed-size buffers, so a very large source file uses a lot
  of memory.

See [`SECURITY.md`](SECURITY.md) for what counts as a security problem and how
to report one.
