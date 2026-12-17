# Architecture

This document is for anyone modifying the compiler itself, not for
people writing Lua++ programs (see `language-spec.md` and
`stdlib-reference.md` for that). It explains how source text becomes
running LuaJIT bytecode, and — more importantly — documents the single
recurring class of bug that has cost this project the most time, so
you can avoid reintroducing it.

## Pipeline overview

```
  .lpp source
       │
       ▼
  ┌─────────┐     src/lexer/lexer.c
  │  Lexer  │     source text → Token stream
  └────┬────┘
       ▼
  ┌─────────┐     src/parser/parser.c
  │ Parser  │     tokens → AST (a tree of `Node`, aliased as ASTNode
  └────┬────┘     in transpiler2 — see core/ast_compat.h)
       ▼
  ┌───────────────┐   src/transpiler2/
  │  transpiler2   │   AST → Lua 5.1 source text
  └────┬───────────┘
       ▼
  ┌─────────┐     luajit/  (vendored, prebuilt)
  │ LuaJIT  │     Lua source → JIT-compiled execution
  └─────────┘
```

`src/interpreter/` is a fourth, parallel path (AST → direct execution,
no Lua/LuaJIT involved at all) kept only as a slow reference
implementation for differential testing — it is not part of the
`lua++` binary's normal execution path and should not be extended with
new language features.

## Diagnostics (`src/diag/`)

Every stage reports a problem as DATA, not as text on a stream. `LppDiag`
(`src/diag/diag.h`) carries a stable code (`LPP0003`), a severity, the depth of
the finding (bytes / tokens / AST / ...), a span with byte offsets and an END
line and column, a note, one fix-it and one related span (for a missing `end`:
the construct that was never closed). `LppSink` keeps a bounded number of them
and counts what it had to drop. Rendering is a pure function of the data; only
the drivers (`main_luajit.c`, `main_lppdb.c`, `depwalk.c`) write to a stream.

The reporters (`src/diag/diag_report.c`) turn a diagnostic into text: rustc-style
human text (underlined span, related span, fix-it), `lppdiag/1` JSON and SARIF
2.1.0. Lines are 1-based, columns are 1-based in Unicode code points, and
`byteOffset`/`byteLength` are exact and relative to the whole file (BOM
included). Every reporter escapes what it quotes from the file (control and
bidi characters, invalid UTF-8): the file is hostile input, and a diagnostic
must be safe to print. `tests/integration/run_reporters.sh` checks the reports
of thousands of hostile files against an independent reading of the bytes.

`lppdb check` (`src/main_lppdb.c`) is the entry point that prints these reports:
it feeds the reporters from `lexer_check_bytes_diag()` and `parser_diags()` the
way `tests/integration/diag_dump.c` always did, and
`tests/integration/run_lppdb.sh` holds the two byte-identical in all three
formats. `lppdb` is its own binary and links no LuaJIT; `lua++` links neither the
reporters nor the interpreter.

The parser can recover from an error (`parser_set_recovery`, off unless asked):
the statement that failed is abandoned and tokens are skipped to the next place a
statement can start (or, when the error was inside something closed by `end` --
a broken `if` header -- to that construct's `end`), then parsing resumes, so one
run reports the errors it finds. `lppdb check` switches it on; `lua++` never does and
stops at the first error as before. Errors raised while unwinding are echoes of
the root cause and are not reported, nor is an error at or before the position of
the last one. `tests/lppdb/measure_recovery.py` measures it on seeded mutants (the
first diagnostic is always the fail-fast one, nothing is invented in a file the
fail-fast parser accepts, and about 89% of the files get no suspected echo), and
`tests/lppdb/corpus/multi/` pins the exact diagnostics of 15 files with several
mistakes. The same change made the parser stop silently dropping code: a stray
`end`/`else`/`elseif`/`until`/`case` at the top level is now error LPP1007, and an
empty statement (`;`) no longer ends the block it is in.

Two consequences worth knowing before you edit a stage:

- **The compile pipeline performs no I/O.** The lexer, the parser, `diag` and
  every `transpiler2` object import no stream, file, environment or clock
  symbol and never end the process; `tests/integration/run_purity.sh` checks it
  with `nm -u` and fails the build if one comes back. Do not add a `printf` to a
  stage "just to debug": use a diagnostic, or compile the debug dump under
  `-DLPP_DEBUG_AST` / `-DLPP_DEBUG_SRCMAP` / `-DLPP_DEBUG_SYMBOLS`.
- **Every node has a span.** `Node.off/end_off/end_line/end_col` are closed in
  one place (`SPAN_WRAP` in `parser.c`) plus a few loops. A new Node-returning
  parse function must be defined with `SPAN_WRAP(name) { ... }`; a function that
  returns a LIST of nodes must close each element itself.
  `tests/integration/run_spans.sh` measures six invariants over every real `.lpp`
  file and fails on one violation.

## The lexer (`src/lexer/lexer.c`)

Standard hand-written tokenizer. A few things worth knowing:

- **Keywords are case-insensitive** — the keyword table is checked
  against a lowercased copy of each identifier.
- **`--` is the only comment syntax.** `//` is reserved for the
  floor-division operator (see the language spec) — this was a real
  ambiguity that existed until Part 18 (the lexer used to treat `//`
  as a second comment marker, silently swallowing floor-division
  expressions).
- **Reserved words still tokenize as their keyword type** (`repeat` →
  `TK_REPEAT`, not `TK_NAME`) even where the parser later allows them
  as identifiers — see the parser section below for how that tension
  is resolved.

## The parser (`src/parser/parser.c`)

Hand-written recursive-descent parser producing a `Node` tree (the
`Node` struct and `NodeType` enum live in `parser.h`). A few
parser-level conventions worth internalizing:

- **`parser_parse()` always returns a `NODE_BLOCK`** wrapping the
  whole program, even for a single statement. Class bodies work the
  same way: `Class Foo ... end`'s `node->body` is itself a
  `NODE_BLOCK`, and the actual members are in `node->body->body`. Any
  code that walks "the class body" or "the program" needs to unwrap
  this once. (`tests/unit/test_parser.c`'s
  `parser_class_body_is_wrapped_in_block` test exists specifically to
  pin this down.)
- **Reserved words as identifiers** are handled at the point of use,
  not by changing what the lexer produces. `p_paramlist()` and the
  table-literal key parser both accept any token (including
  `TK_REPEAT`, `TK_DEFAULT`, etc.) where an identifier is expected.
  `p_mangle_reserved()` and the `is_lua_reserved()` check in
  `emit_expr.c` are what make this safe to emit as valid Lua later
  (bracket notation: `t["repeat"]` instead of `t.repeat`).
- **`TK_DEFAULT` is deliberately excluded from `p_is_block_end()`**
  so that `default` stays usable as an ordinary parameter name
  (`func getOrDefault(key, default)`) everywhere in the language
  *except* inside a `MATCH` statement, where `p_stmt_match()` has its
  own local block-parsing helper (`p_match_case_body()`) that *does*
  stop at `TK_DEFAULT`. This is intentionally not solved by changing
  the shared `p_is_block_end()` — see the comment on that function for
  why a global change would be wrong.

## transpiler2 (`src/transpiler2/`)

This is the actual code generator — the piece that matters most for
correctness and the piece most likely to need changes.

```
core/
  transpiler_core.{h,c}   TranspilerCtx (the compilation context
                           threaded through every emitter call),
                           TranspileOpts, ErrorList/TError, the
                           loop-label stack (for `continue`)
  emit.{h,c}               EmitBuffer — a growable string buffer with
                           indentation tracking (emit_line, emit_raw,
                           emit_indent_push/pop, ...)
  scope.{h,c}               ScopeStack — lexical scope tracking, used
                           for identifier mangling / shadowing checks
  symbol_table.{h,c}       Known classes and builtins, used by the
                           optimizer and by class-inheritance codegen

emitters/
  emit_expr.c               Every expression NodeType (binary, unary,
                           ternary, calls, table/array literals,
                           f-strings, ...)
  emit_stmt.c               Every statement NodeType (if/while/for/
                           repeat/match, break/continue, var decls,
                           assignment)
  emit_class.c               Class → Lua table + metatable, .new()
                           constructor, inheritance delegation,
                           static members, the __call shorthand
  emit_func.c               Function/method definitions and parameter
                           lists
  emit_module.c             File-level driver + the runtime preamble
                           (ArrayList, event helpers, etc.)

optimizer/
  optimizer.c               Constant folding and dead-code elimination,
                           run optionally before emission (see
                           TranspileOpts.optimize)

codegen/
  codegen.c                 Output post-processing (minification,
                           basic validation)
  sourcemap.c                .lpp line ↔ generated .lua line mapping
```

### The pipeline, phase by phase

Both public entry points (`transpiler2_run()` for the simple
string-in/string-out API, `transpiler2_compile()` for the richer
`TranspileResult` with errors and a source map) run the same five
phases, defined in `core/transpiler_core.c`:

1. **Scan** (`scan_node`, and `scan_helper_use` for the `??` and `?.`
   helpers) — walk the AST to discover which runtime helpers are
   actually needed (does this program use `ArrayList`? f-strings? the
   `??` operator?) and to register class names in the symbol table, so
   later phases don't need forward declarations. `scan_helper_use`
   visits every child of every node, because the generated file
   defines its `??` and `?.` helpers at the top, before any expression
   is emitted: a use it missed would be a call to a function the file
   never defines.
2. **Optimize** (optional, `optimizer_run`) — constant folding and
   dead-code elimination over the AST, controlled by
   `TranspileOpts.optimize`.
3. **Emit runtime header** — writes the Lua preamble (helper functions
   like `ArrayList`, `typeof`, event helpers). The `TranspilerCtx`
   struct has `needs_*` flags (`needs_array`, `needs_events`,
   `needs_coalesce`, ...) intended for the scan phase to selectively
   enable only the helpers a given program actually uses. Two of them
   are used: `needs_coalesce` and `needs_safenav` make
   `emit_runtime_header()` write `_luapp_coalesce` and `_luapp_nav`,
   one line each, only when the program uses `??` or `?.`. It does not
   consult the others yet — it unconditionally emits the rest of the
   preamble every time. `emit_runtime_needed()` is the intended future
   home for the selective version of the rest. This means every
   compiled program currently carries the full runtime preamble
   regardless of size, which is harmless for correctness but is a
   known opportunity for smaller output on trivial scripts.
4. **Emit module** (`emit_module`) — walks the (possibly optimized)
   AST and emits the actual program body via the `emit_expr`/
   `emit_stmt`/`emit_class`/`emit_func` dispatch tables.
5. **Collect result** — pull the accumulated text out of the
   `EmitBuffer`, attach any errors/warnings and (for
   `transpiler2_compile`) the source map, and tear down the context.

### The one bug pattern to know before touching an emitter

**AST field names are not symmetric across node kinds**, and an
emitter reading the wrong field produces *syntactically valid,
semantically wrong* Lua — the kind of bug that survives a build and
sometimes survives casual testing too. This has been, by a wide
margin, the single largest source of bugs in this codebase. A
non-exhaustive list of examples actually hit (all now fixed, all now
covered by a regression test — see the file paths):

| Node kind | Wrong field read | Correct field | What broke | Regression test |
|---|---|---|---|---|
| `NODE_BINARY` | `node->sval` | `node->op` | every binary operator defaulted to `+` | `test_transpiler2.c: codegen_multiplication_emits_star_not_plus` |
| `NODE_UNARY` | `node->sval` | `node->op` | `not x` emitted as `-(x)` (arithmetic negation of a boolean) | `codegen_not_emits_lua_not_not_minus` |
| `NODE_TERNARY` | `node->left` as condition | `node->cond` | every ternary's result was inverted | `codegen_ternary_condition_is_not_swapped` |
| `NODE_FUNC_DEF` | `node->args` | `node->params` | every function emitted with zero parameters | `codegen_function_params_are_emitted` |
| `NODE_IF` / `NODE_WHILE` | `node->left` as condition | `node->cond` | `while nil do` — infinite-loop-or-noop | `codegen_while_loop_uses_real_condition` |
| `NODE_REPEAT` | `node->left` as until-condition | `node->cond` | `until nil` — infinite loop, always | `codegen_repeat_until_condition_is_not_nil` |
| `NODE_COMPOUND_ASSIGN` | `node->sval` | `node->op` | `a -= b` emitted as `a = a + (b)` | `codegen_compound_assign_uses_correct_operator` |
| `NODE_MATCH` | `node->left`/`node->body` | `node->cond`/`node->cases` | every `MATCH` compiled to a dead no-op | `codegen_match_emits_elseif_chain_for_multiple_cases` |
| `NODE_CLASS` (members) | `node->body` directly | `node->body->body` | class members silently dropped | `parser_class_body_is_wrapped_in_block` |
| `NODE_CLASS` (parent) | `node->sval` | `node->sval2` | inheritance couldn't find the parent class | — |

**The practical rule:** before writing `node->anything` in a new or
modified emitter, open `src/parser/parser.h` and find the exact
`p_stmt_*`/`p_*` function in `parser.c` that constructs that
`NodeType`, and copy the field names it actually assigns to. Do not
assume symmetry with a similar-looking node kind just because two
constructs are conceptually related — check every single time, for
every field, even if a neighboring node kind you already checked used
the same field name for a similar purpose.

**When adding a new emitter**, add a black-box codegen test in
`tests/unit/test_transpiler2.c` that compiles a real snippet through
`compile_to_lua()` and asserts on the generated text — this catches
the field-mismatch bug class directly, independent of how the AST is
internally shaped, which is exactly why that test file is structured
the way it is (see the file's own header comment).

## Adding a language feature: a checklist

1. **Lexer**: add a token type in `lexer.h`, teach `lexer_next()` to
   produce it. Add a `tests/unit/test_lexer.c` case.
2. **Parser**: add a `NodeType`, write the `p_*` function, wire it
   into `p_stmt()` or `p_primary()`/`p_postfix()` as appropriate.
   Write down which fields you're storing data in — then add a
   `tests/unit/test_parser.c` case asserting exactly those fields,
   using the *actual* field names, not names that "should" be right.
3. **transpiler2**: add the emitter case in the right `emit_*.c` file,
   reading the *same* field names the parser test just pinned down.
   Add a `tests/unit/test_transpiler2.c` black-box case.
4. **End-to-end**: add a `tests/golden/cases/NN_feature.lpp` +
   `.expected` pair that actually runs the feature through LuaJIT and
   checks real output — this is what would have caught every bug in
   the table above immediately, since all of them produced Lua that
   *looked* plausible in isolation but did the wrong thing at runtime.
5. Update `docs/language-spec.md` with a verified example (run it
   against the real binary before writing it down — see that
   document's own opening note).

## Why keep the tree-walk interpreter, and why is it in lppdb?

`src/interpreter/` (an AST-walking tree interpreter, no Lua involved) predates
`transpiler2` and is roughly 250x slower. It is kept for exactly one purpose: as
a second, independent implementation to differentially test against when a
`transpiler2` bug is suspected -- if the interpreter and `transpiler2`+LuaJIT
disagree on a program's output, that is a strong signal about which layer has the
bug. It is not optimized, not actively developed, and should not gain new
language features on its own.

Since Part 25 checkpoint 4 it is part of `lppdb` (`lppdb interp`), not of `lua++`:
the product no longer carries a debugging oracle, and the tool that is meant to
compare the two backends is where the oracle lives. The `LUAPP_BUILD_LPPDB`
CMake option builds both. See [`src/interpreter/README.md`](../src/interpreter/README.md).
