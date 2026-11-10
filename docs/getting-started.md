# Getting started

## Requirements

- A C11 compiler — GCC ≥ 9 or Clang ≥ 10
- CMake ≥ 3.16
- POSIX `make` (for building LuaJIT itself)
- Linux or macOS (Windows via WSL is untested but should work — please
  report results)

## Build

```bash
git clone https://github.com/Noor-AlHussain/LuaPlusPlus.git
cd LuaPlusPlus
make
```

The first run on a machine sets up LuaJIT for it (see below; skipped on
subsequent runs), then configures and builds the project with CMake into
`build/`. You'll end up with:

```
build/lua++          the compiler + LuaJIT runner CLI
build/lppdb          the checker and debugger (no LuaJIT in it; carries the tree-walk interpreter)
```

If you'd rather drive CMake yourself:

```bash
make luajit        # puts a LuaJIT library that works on this machine at luajit/src/libluajit.a
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

### One LuaJIT library per platform

A static library is machine code for one CPU and one OS ABI, so LuaJIT's
`libluajit.a` can't be shared between, say, a PC and a phone. The project
keeps one per platform in `luajit/lib/<platform>/libluajit.a` (platform keys
look like `linux-x86_64`, `android-aarch64`, `macos-aarch64`; yours is
`sh luajit/build-lib.sh --print-platform`) and `make` picks the right one:

- **A library for your platform is there** — it's copied to
  `luajit/src/libluajit.a`, the path CMake and the tests link.
- **None yet** — LuaJIT is built from the source vendored in `luajit/`
  (about 20 s on a desktop core, once per platform) and installed as above.
  Nothing else to do — on a phone, this is what the first `make` is meant to
  do.
- Either way, `make` then checks that your compiler can really link the
  library (`luajit/check-arch.sh`) and stops right away, with the linker's
  own message, if it can't — instead of at the end of a long build.

`make luajit-rebuild` rebuilds it for your machine. Only **`linux-x86_64`**
ships prebuilt; the rest are built on first use, and that path has not yet
been exercised on ARM, Android, or macOS. Cross builds, the other platform
keys, and how to move to a newer LuaJIT are in
[`luajit/lib/README.md`](../luajit/lib/README.md). Driving CMake directly
skips the selection — run `make luajit` first, as above.

## Your first program

```bash
build/lua++ eval 'PRINT "hello, world"'
```

Or save a file and run it:

```lpp
-- hello.lpp
var name = "World"
PRINT f"Hello, {name}!"
```

```bash
build/lua++ hello.lpp
```

## The REPL

Running `lua++` with no arguments drops you into an interactive
session. The prompt is `>> ` (`..  ` for a continuation line inside an
unfinished block):

```
$ lua++
>> var x = 21
>> PRINT x * 2
42
```

Top-level `var` and `Class` declarations persist across separate
inputs — you can build something up incrementally:

```
>> var total = 0
>> func add(n) total = total + n end
>> add(5)
>> add(10)
>> PRINT total
15
```

(A `var`/`Class` declared *inside* a function or method body still
behaves like an ordinary Lua local — only top-level declarations get
this treatment, and only in the REPL; running a `.lpp` file is
unaffected.)

Useful commands, on top of ordinary Lua++ code:

| Command | Does |
|---|---|
| `history` | List every command you've run so far, numbered |
| `!N` | Re-run history entry `N` |
| `:type <expr>` | Print an expression's runtime type |
| `dump <code>` | Show the generated Lua for a snippet without running it |
| `jit on` / `jit off` | Turn LuaJIT's compiler on or off (off: LuaJIT's own interpreter runs the code) |
| `mem` / `gc` | Show LuaJIT memory usage / force a collection |
| `exit` / `quit` | Leave the REPL |

## The command line

`lua++` takes commands:

| Command | Does |
|---|---|
| `lua++ run <file>` | Run a program (`lua++ <file>` is the same) |
| `lua++ eval <code>` | Run a snippet: `lua++ eval 'PRINT 42'` |
| `lua++ repl` | Interactive session (what plain `lua++` starts) |
| `lua++ emit <file>` | Print the generated Lua and run nothing |
| `lua++ version` | Print the Lua++ and LuaJIT versions |
| `lua++ help [command]` | The command list, or one command's help |

Options: `--no-jit` (run, eval, repl) turns the LuaJIT compiler off, `--time`
(run, eval) prints the run time on stderr, `--comments` (emit) keeps the
comment header in the generated Lua. Exit codes: 0 ok, 1 a compile or runtime
error, 2 a usage error.

The flags `lua++` had before Part 25 checkpoint 4 (`--dump`, `-e`, `--interp`,
`--bench`, `--jit`, `--verbose`) are gone; typing one prints the command to use
instead.

## Inspecting generated Lua

Every `.lpp` file ultimately becomes plain Lua 5.1 before it runs.
To see exactly what `transpiler2` generated (useful when debugging,
or just to build intuition for how a Lua++ construct compiles):

```bash
build/lua++ emit hello.lpp
```

A file that does not compile prints its error and `emit` exits 1, like `run`.

## Checking a file without running it

`lppdb` is the checker and debugger: its own program, with no LuaJIT in it.

```bash
build/lppdb check hello.lpp                 # the errors it finds, as text; exit 0 clean, 1 errors, 2 trouble
build/lppdb check --max-errors=5 hello.lpp  # show at most 5 (the default is 50; 1 stops at the first)
build/lppdb check --format=json hello.lpp   # one lppdiag/1 document
build/lppdb check --format=sarif hello.lpp  # one SARIF 2.1.0 document
build/lppdb interp hello.lpp                # run it with the tree-walk interpreter
```

The `json` and `sarif` formats are **experimental until 1.0**. The JSON document carries
its schema as `"format":"lppdiag/1"` and the SARIF fingerprint key is `lppdiag/v1`; a change
that breaks a reader raises that number and is listed in the CHANGELOG. The rule ids
(`LPP1005` and the like) are never reused or renumbered, but new ones appear and the wording
of a message can change.

Two more commands: `lppdb version` prints the version, and `lppdb help [command]` shows
the help of one command (`lppdb help check` lists the options of `check`).

`check` does not stop at the first mistake: after an error the parser skips to the
next statement (or past the broken `if`/`while`/... it was in) and goes on, so one
run lists the errors it finds. `lua++` itself still stops at the first error.

`interp` is the oracle the LuaJIT backend is tested against, not a runtime to
build programs on; see [`src/interpreter/README.md`](../src/interpreter/README.md).

## Reading error messages

**Compile errors** (a parse error, or a character the lexer refuses) are
shown the way Rust shows them: the error code and message, the place, the
offending source line with an underline, and, when the parser can tell, the
line where an unclosed block was opened. `lua++` stops at the first one;
`lppdb check` lists them all.

<!-- doctest: error -->
```lpp
-- unclosed.lpp
var hp = 10
func heal(x)
    if x > 3 then
        hp = hp + x

PRINT(hp)
```

```
$ lua++ run unclosed.lpp
error[LPP1001]: expected 'end' (got '<EOF>')
 --> unclosed.lpp:8:1
  |
8 | 
  | ^
note: this 'if' is never closed
 --> unclosed.lpp:4:5
  |
4 |     if x > 3 then
  |     --
```

**Runtime errors** are translated back to the original `.lpp` file and
line automatically — even though every `.lpp` file compiles to Lua
with a sizeable runtime preamble ahead of your own code, the line
number you see always refers to your source, not the generated Lua:

```lpp
-- greet.lpp
func greet(name)
    return "Hello " .. name   -- line 3
end

greet(nil)
```

```
$ lua++ greet.lpp
Runtime Error: greet.lpp:3: attempt to concatenate local 'name' (a nil value)
```

## Running the test suite

```bash
make test
```

This builds (if needed) and runs:
- C unit tests for the lexer, parser, and transpiler2 codegen
  (`tests/unit/`)
- End-to-end `.lpp` integration tests run through the real binary
  (`tests/integration/`)
- Golden tests that diff actual output against known-good expected
  output for every historically tricky language feature
  (`tests/golden/`)

You can also smoke-test the full standard library — this confirms
every `.lpp` file parses, transpiles, and runs without crashing (a
weaker check than the `assert()`-based tests above; see
[`docs/stdlib-reference.md`](stdlib-reference.md) for which files have
real self-checks versus just crash-free execution):

```bash
./tests/integration/run_libraries.sh build/lua++
```

## Editor setup

There's no published syntax-highlighting extension yet (tracked for
Part 25 of the roadmap), but `.lpp` syntax is close enough to Lua that
setting your editor's Lua mode to also handle `.lpp` files gets you
most of the way there: keywords are case-insensitive (`Class`/`CLASS`/
`class` all work), `end` closes blocks the same way, and `--` starts a
comment.

## Next steps

- [Language specification](language-spec.md) — full grammar and
  semantics, including the list of known pitfalls worth memorizing
  early.
- [Standard library reference](stdlib-reference.md) — what's available
  out of the box.
- [Architecture](architecture.md) — for anyone who wants to read or
  modify the compiler itself.
