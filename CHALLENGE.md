# The Lua++ challenge: make the two backends disagree

Lua++ runs a program in two ways. `lua++ run` compiles it to Lua and runs that on LuaJIT. `lppdb interp` walks the syntax tree in a slow interpreter that we use as a test oracle. For any program they should print the same thing. When they do not, one of them has a bug, and we want to know which.

**Your job is to find a program on which they disagree**, or one where `lppdb check` says there are no errors and `lua++` then refuses the file, or one that crashes either tool. Open an issue with the *Divergence* template. A new find goes into [`HALL_OF_BUGS.md`](HALL_OF_BUGS.md) under the name or handle you choose, into the CHANGELOG entry of the release that fixes it, and your handle becomes the first line of the regression test that pins it (`-- found by <handle>`, in `tests/golden/cases/`): your name lives in the test suite. There is no prize beyond that: the point is a better compiler and an honest record of what the tests missed.

## How to check a program

<!-- doctest: skip: prog.lpp stands for your own file -->
```bash
scripts/diverge.sh prog.lpp
```

It runs both backends, prints what each said, and exits 1 if they differ.

## What makes a good find

- A small program: under 50 lines is best.
- Nothing that depends on the clock, random numbers, the file system or the network.
- Say which backend you think is right, and why. The language specification is [`docs/language-spec.md`](docs/language-spec.md).
- A crash or a hang in `lppdb check` or `lua++ emit` on any input is a security problem: report it as [`SECURITY.md`](SECURITY.md) says, not in a public issue.

## Already known (these do not count)

- `PRINT nil + 1`: the interpreter prints 1, LuaJIT raises an error.
- Static members: the interpreter cannot run them.
- `obj.method()` with a dot: the interpreter binds `self`, the JIT does not.
- Indexing an array literal: `t[1]` is nil in the interpreter.
- `?.` on a value that is neither nil nor a table, such as `cfg?.sound?.volume` when `sound` is `false`: the interpreter gives nil, LuaJIT raises an error.

Each of them has a repro in [`KNOWN_LIMITATIONS.md`](KNOWN_LIMITATIONS.md). The other kind of find, a file that `lppdb check` accepts and LuaJIT then refuses, happens often enough that it has a rate: 41 of 2,500 mutated test files (1.6%). A find of that kind counts when it is a program a person might write, not a random mutation.

## A demonstration

This program is already known to split the backends:

```lpp
-- known.lpp
var t = { 10, 20, 30 }
PRINT t[1]
```

<!-- doctest: exit 1, contains "the backends differ" -->
```bash
scripts/diverge.sh known.lpp
```
