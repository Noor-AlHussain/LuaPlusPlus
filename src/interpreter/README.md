# src/interpreter -- the tree-walk interpreter (the test and debug oracle)

An AST-walking interpreter for Lua++: no Lua, no LuaJIT, no transpiler. It
predates `transpiler2` and is roughly 250x slower than transpiler2 + LuaJIT.

## What it is for

One thing: a second, independent implementation to compare the product against.
If this interpreter and `lua++` disagree on a program, one of them is wrong, and
which one tells you which layer to look at. It is **not** a user-facing runtime,
it is not optimized, and it should not gain language features on its own.

## Where it lives

In **lppdb**, not in lua++ (Part 25 checkpoint 4, decision 1):

```
lppdb interp <file.lpp>        run a file
lppdb interp -e '<code>'       run a snippet
lppdb interp                   one-line-at-a-time prompt
```

`lua++` no longer links it: `lua++ --interp` and `lua++ --bench` (which compared
against it) are gone, and the product binary carries no `interp_*` symbol
(`tests/integration/run_cli.sh` reads the symbol table).

## Known disagreements with the JIT backend

It is lenient where LuaJIT is strict, which is exactly what a differential tool
will surface (checked with `lppdb interp -e` and `lua++ eval` on the same code):

- `PRINT nil + 1` prints `1` here (nil counts as 0); `lua++` stops with
  `attempt to perform arithmetic on a nil value`.
- `var t = nil` then `PRINT t.x` prints `nil` here; indexing nil is an error in LuaJIT.

## Tests

- `tests/unit/interpreter/test_interpreter.c` (CMake target `test_interpreter`).
- `tests/integration/run_lppdb.sh` holds `lppdb interp` to the exact behavior of
  the old `lua++ --interp` when given `LPP_OLD_BIN` (stdout, stderr, exit code).

## Known debt

Its `print` builtin and `rand()` are real I/O. `tests/integration/run_purity.sh`
ratchets its imports: they may shrink, never grow.
