# Changelog

All notable changes to Lua++ are documented here. Format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/). The first public
release was `0.1.0-beta.1`. The version lives in the file
[`VERSION`](VERSION), and every other place that shows it is generated from
that file or checked against it (`tests/integration/run_versions.sh`).
The entries below `[Unreleased]` use the project's earlier internal
numbering, `MAJOR.MINOR.PART` (`1.12.17` was Part 17), which was never
released: the number of a part says nothing about stability, and 1.x is not
a promise the project makes yet.

## [Unreleased]

## [0.1.0-beta.3] -- 2026-12-30

This update fixes a bug that gave a wrong answer without any message: on the JIT backend `??` turned a
`false` into its default, and `?.` turned a field that holds `false` into `nil` (B-047, described in
`HALL_OF_BUGS.md`). Every earlier build has it. It also brings the build to zero compiler warnings, adds the
benchmark of the syntax sugar, and adds the files GitHub reads for issues and pull requests.

### Fixed (0.1.0-beta.3 -- `false` is a value, not an absence: `??` and `?.`, B-047)

- **`cfg.sound ?? true` returned `true` when `cfg.sound` was `false`, and `cfg?.sound` returned `nil`.**
  `lppdb interp` printed `false` for both, so `scripts/diverge.sh` said the backends differ. The cause was
  the generated Lua: `a ~= nil and a or b` and `a ~= nil and a.f or nil` give `b` and `nil` whenever the
  value is `false`. Now `a ?? b` is `_luapp_coalesce(a, b)` when `b` is a literal, a name, `self` or `{}`;
  `_luapp_coalesce(a, a == nil and (b))` when `a` is a name, a field, an index or a `?.` chain (so `b` runs
  only if `a` is nil); and a function that is created and called on every evaluation, as before, only when
  `a` contains a call and `b` is not a plain value. And `a?.f` is `_luapp_nav(a).f`, where `_luapp_nav(x)` is `x`, or a table with no
  fields when `x` is nil. The generated file defines the helpers at its top, one line each, only when the
  program uses the operator, so a program that does not use `??` or `?.` is generated as before.
  Evidence: `sh scripts/diverge.sh tests/golden/cases/45_null_coalesce_and_safe_nav_keep_false.lpp` says the
  backends agree (it said they differ on the old build), and `lua++ emit` on it shows the helper calls.
- **A program that got `nil` out of `o?.p?.q` because `o.p` was `false` now gets the error that `o.p.q`
  gives.** `?.` looks only for `nil`. The error names the program's own line, because the index stays in the
  program's code and is not hidden in a helper (golden case 50). The interpreter still answers `nil` there;
  that is listed in `KNOWN_LIMITATIONS.md` and in the challenge's list of known divergences.
- **`t[key()] ?? x` called `key()` twice.** An index counted as free of side effects whatever its key was,
  and the old form read the left side twice. Golden case 46 counts the calls.
- **`o?.end` was emitted as `o.end`, which is not Lua: the program did not load.** The field name is written
  as `["end"]` now, as `o.end` already was (golden case 48).
- **`?.` no longer creates a function for every evaluation, and `??` does so only when its left side contains
  a call and its right side is not a plain value.** `benchmarks/sugar/run.sh` measures each form against the
  hand-written code on your machine (the rows `o?.p?.q`, `o?.p?.q ?? 0` and `f() ?? g()`).
- **The helpers are defined whenever a program calls them.** The flag that decides it is set by a walk over
  all twelve child slots of every node. The walk that was already there (`scan_node`) reaches five of them, and
  it skips the condition of an `IF`, `WHILE` and ternary, the `ELSE` branch, loop bounds, `MATCH` cases and
  f-string interpolations: a program whose only `??` sat in one of those would have called a function the
  file never defines. `lua++ run` hides that, because the VM
  defines `_luapp_coalesce` as a global; `lua++ emit` does not.
  Evidence: `tests/integration/run_cli.sh` emits all 106 programs of the repository and fails if one calls a
  helper it does not define; the unit test `codegen_helper_is_defined_for_an_operator_in_every_position`
  covers each position with one operator and fails if the walk skips any.
- **New finding B-048: `obj?.method()` is not a safe call.** The parser reads it as a dot-call, so it does not
  stop when `obj` is nil and passes no `self`. Listed in `KNOWN_LIMITATIONS.md` with a repro; not changed.

### Added (0.1.0-beta.3 -- tests, benchmark, repository files)

- **Tests for B-047.** Golden cases 45 to 50 (44 before); eleven tests of the generated Lua in
  `tests/unit/test_transpiler2.c` (51 before); seven checks in `tests/integration/run_cli.sh` (85 before);
  and seven rows in `tests/lppdb/mutation_check.py` that break the fix again, with two new kinds of check
  for it, `golden` and `codegen`. The row that mutated the temporary of the old `?.` function is gone with
  that function, and the row for the temporary of the `??` function now also fails a golden case.
  Evidence: `MUT_ONLY=coalesce-helper,never-hands,index-key,lazy-default,helper-flags,never-defined python3 tests/lppdb/mutation_check.py`.
- **`benchmarks/sugar/`.** Twenty programs in eleven comparisons, each a piece of syntax against the plain code that
  does the same job, and `run.sh`, which runs each program five times with `lua++ run --time` and prints the medians as a
  Markdown table. A pair whose two programs print different results gets no ratio. It takes a binary as an
  argument, so the same table can be made for an older build.
- **`.gitattributes`** marks `luajit/` as vendored, so GitHub's language bar describes the project.
  **`.github/pull_request_template.md`** follows `CONTRIBUTING.md`, and **`submissions/README.md`** says how to
  send a program that breaks Lua++ as a pull request. The *Divergence* issue form that `CHALLENGE.md` asks for
  was already in `.github/ISSUE_TEMPLATE/`, and is unchanged.
- **README:** the top of the page now says what Lua++ is, gives the five commands, and links the challenge.
- **Docs:** `docs/language-spec.md` states that only `nil` counts as missing for `??` and `?.`;
  `KNOWN_LIMITATIONS.md` has an entry for B-048, one for the `??` that still makes a function, and a repro for
  `?.` on a value that is neither nil nor a table; `CHALLENGE.md` lists that last one as already known.

### Changed (0.1.0-beta.3 -- the build and the docs)

- **The build has no compiler warnings: 75 before, 0 now** (gcc 13.3, `-Wall -Wextra -Wno-unused-parameter`).
  `src/lpp_str.h` has `lpp_copy` and `lpp_append`, bounded copies that always end in NUL; they replace 84 calls
  of `strncpy` and 14 of `strncat`. Three buffers grew (`tmp[520]` and `full[1600]` in `parser.c`,
  `typebuf[4128]` in `main_luajit.c`), `depwalk.c` has `depwalk_join` and reports `Module Error: ... path too
  long` instead of cutting a path, and two unused functions in `emit_class.c` are gone.
  Evidence: the build script prints `warnings=0`; the same build of the previous tree printed `warnings=75`.
- **New finding B-046, and `lppdb check` no longer claims to list every error.** After an error `check` skips to
  the next statement, and a stray `end` right behind the broken statement is skipped with it, so one error is
  reported where there are two; the second shows up on the next run. `KNOWN_LIMITATIONS.md` has the entry with
  two repros that the docs check runs, and `docs/architecture.md` and `docs/getting-started.md` say "the errors
  it finds" where they said "every error".
- **A module that uses both `??` and `?.` can hoist 169 names before LuaJIT's limit of 200 locals, not 171.** The
  two helpers are two chunk-level locals. The limit of 150 names stays, and the comment in `emit_module.c` gives
  both numbers. Evidence: a build with `NAME_LIMIT` raised to 400 and a module of N functions that uses both
  operators: 169 load, 170 do not; with neither operator, 171 load and 172 do not.
- **Comments and docs that described the old code now describe the new.** `emit_expr.h` still gave the old
  `a ~= nil and a or b` lowering of `??` and `?.` (and an incomplete one of the ternary); `emit_module.c`,
  `transpiler_core.h` and `docs/architecture.md` said that no `needs_*` flag was read, and two flags are. The
  comments of the new code use one style (`/* ... */` with `**` on the lines between, `→` for a lowering, three
  spaces before a comment after code), and `lpp_str.h` documents `lpp_copy` and `lpp_append` the same way.
- **`docs/stdlib-reference.md`** said 37 files, 28 that run and 7 with an `assert`; it says 53 and 23 now, as
  the README does (`ls src/libraries/*/*.lpp | wc -l`, and `grep -l 'assert(' src/libraries/*/*.lpp | wc -l`).
- **Version `0.1.0-beta.3`.** `HALL_OF_BUGS.md` names the beta of a fix as `beta.2`, not as a three-part
  number, because the version check rejects a version number that is not the current one.

## [0.1.0-beta.2] -- 2026-11-05

The first public tag was `0.1.0-beta.1`. This update fixes two bugs that gave a wrong answer without any
message (B-043 and B-044, described under "Part 25 checkpoint 6" below), which any copy of the first beta
cut before 5 November 2026 still contains. It also adds the challenge and the hall of bugs, and a README
paragraph on how the project is tested.

### Added (0.1.0-beta.2 -- launch material and a faster docs check)

- **`CHALLENGE.md`, `HALL_OF_BUGS.md` and `scripts/diverge.sh`.** The challenge asks readers to find a
  program on which `lua++ run` and `lppdb interp` disagree (or one that `lppdb check` accepts and LuaJIT
  refuses, or one that crashes a tool); `scripts/diverge.sh prog.lpp` runs both and exits 1 if they differ.
  The hall of bugs lists what got past the tests (B-043, B-044, B-013, B-036/B-037, and the documentation
  that said things that were not true), what caught each, and what pins it now. Both pages are run by the
  docs check, so their examples cannot rot.
- **New finding B-045.** `lppdb interp` cannot index an array literal: `t[1]` is nil there (`#t` and
  `FOR ... IN` work), and the JIT prints 10. Listed in `KNOWN_LIMITATIONS.md` with a repro and in the
  challenge's list of known divergences, next to `PRINT nil + 1`, static members and dot-calls.
- **README: "How it is tested".** A short paragraph on the checks that do not depend on anyone's word (tests,
  sanitizers, a mutation check of the tests, a comparison with the previous build, documentation run as a test),
  with links to the hall of bugs and the challenge.
- **Fixed: the docs check was slow enough to time out `make test` on a phone.** The doctest ran
  `lppdb interp benchmarks/loop.lpp` (about 3 s on a PC) every time, and the self-test runs the doctest
  a dozen times. The README still shows the command, and the doctest skips it. CTest timeouts went up
  (docs 300 s, examples 120 s, versions 120 s), and the self-test carries the label `slow` (timeout
  1,800 s): `ctest -LE slow` skips it.
- **Version `0.1.0-beta.2`.** Generated from `VERSION` as before; `tests/docs/selftest.py` now reads the
  version it breaks from that file instead of spelling it out.

### Changed (Part 25 checkpoint 6 -- launch Step 1, the consistency pass, first half: the docs tell the truth, one version, one error text)

Decided by the author on 2026-10-27: the repository is `LuaPlusPlus` on
`github.com/Noor-AlHussain`; the first beta is `0.1.0-beta.1`; the new human
report is the default error text and the old text is removed; the output
formats keep their names and are experimental until 1.0; script arguments stay
out of the beta; the syntax may change before 1.0 (every change is listed
here). Security reports go to noorhack.dev@gmail.com, collaboration to
noorhack.work@gmail.com.

- **Breaking: the compile-error text.** `lua++` (`run`, `eval`, `emit`,
  `lua++ <file>` and the REPL), `lppdb interp` and an error in an imported
  file now print the report that `lppdb check` prints: the code and message,
  the place, the source line with an underline, the "never closed" note, the
  fix-it. `lua++` still stops at the first error. The old one-line forms
  `Parse Error [Line N:C]: ...` and `Lexer Error [Line N:C]: ...`, and
  `Error: <file>: <why>` for a NUL byte or UTF-16, are no longer printed; an
  import with a NUL byte says `Module Error: cannot use <file>` and shows the
  report. The report quotes the offending line and escapes what it quotes, so
  **B-031 is closed**: a bidirectional control character in that line is
  printed as `<U+202E>`, where the old text echoed it raw. `lua++` now links
  the reporter: 810,056 bytes against 792,864 (unstripped, +17,192).
  The function that builds the old text (`parser_get_error`) stays as an
  internal API for the unit tests and as the fallback when memory runs out.
  Evidence that nothing else changed: `run_differential.sh` between the
  checkpoint-5 binary and this one, over 2,159 inputs (the 159 real files, 1,500
  seeded mutants, 500 hostile mutants), `emit` mode: 846 identical, 1,294 differ
  only in the text of the compile error on stderr (stdout and exit code
  identical), 19 differ only in the number of a temp name (the B-043 fix below),
  0 crashes fixed or introduced, 0 other differences; the stdlib and every other
  real file generate byte-identical Lua. The tests: `run_cli.sh` 75 -> 85 checks, golden cases 21, 38 and 39
  regenerated (same positions, now with an underline), `run_lppdb.sh` 74 -> 76,
  `run_modules.sh` 30 -> 33, two unit tests for `lpp_render_human_alloc`, and 7
  new mutants (4 `lua++`, 2 imports, 1 `lppdb interp`) all killed.
- **Added: one version, in one place (B-016).** `VERSION` is one line,
  `0.1.0-beta.1`. `scripts/gen_version.sh` writes `src/version.h` from it, and
  `lua++ version` (`Lua++ 0.1.0-beta.1`, no longer `Lua++ v1.12.17`), `lua++ help`,
  the REPL banner, `lppdb version` (no longer `0.1.0`), the SARIF tool version and
  the header of emitted Lua (`Transpiler v0.1.0-beta.1`, no longer `v2.0.0`) all
  take it from there. CMake's `project()` carries the numeric part, and the
  README badge the whole number. Removed: `src/lppdb_version.h`, and macros nothing
  used (`LUAPP_RUNTIME_VERSION`, two `LUAPP_VERSION_STR`, `LUAPP_URL`, which
  pointed at a repository that does not exist, and a second `LUAPP_COPYRIGHT`
  with other wording). Fixed in the same pass: the REPL banner printed
  `LuaJIT LuaJIT` and its box did not fit; it now sizes its frame to its longest
  line. `tests/integration/run_versions.sh` (11 checks) fails on a stray
  three-part version number anywhere in the text of the project, and checks that
  every program says the same number.
- **Changed: output format names.** The SARIF fingerprint key is now
  `lppdiag/v1` (it was `lppDiag/v1`), next to the JSON tag `lppdiag/1`. Both
  formats are labeled **experimental until 1.0** in `lppdb help check` and in
  `docs/getting-started.md`: a change that breaks a reader raises the number and is
  listed here. The diagnostic codes are never reused or renumbered, and a unit
  test now freezes the number of every one.
- **Fixed: two code-generation bugs that gave a wrong answer without any message (B-043, B-044),
  found while writing the launch material.** (1) `a?.b?.c?.d` returned `nil` and `x?.y ?? z`
  returned `z` whenever the `?.` chain had a non-trivial left side, on the JIT backend (the
  interpreter was right): `ctx_tmp_name` returned a pointer to ONE shared buffer, so a nested
  expression that asked for its own temp overwrote the name of the outer one, and the generated
  function tested a temp it had never declared. The same helper served `MATCH`. It now writes
  into the caller's buffer (three call sites). (2) Three module exports named after Lua keywords
  (`var local`, `var until`, `var repeat`) all printed the last value (7 7 7 instead of 5 6 7):
  `scope_mangle` returned a pointer into one shared buffer and `export_refs` kept it; each keyword
  now has its own slot. Neither was caught by the 245 unit tests, the golden suite, the stdlib
  run or the mutation check, because every test used the construct once or with a literal; the
  README's promise of `?.` and `??` had only been exercised on the nil path. Tests that fail
  on the checkpoint-5 binary and pass now: golden case 44 (a chain three deep, `??` over a chain,
  `MATCH` over a chain), two `run_cli.sh` checks, a `run_modules.sh` check, and the features
  example (`found|found` where the old binary prints `nil|none`); three new mutants that
  re-introduce the bugs are killed. Two more static-buffer helpers were read and are safe
  (`lua_escape_string` is used once per call; `scope_temp_name` has no callers).
- **Fixed: two of the three shipped examples failed on `lua++` (B-013).**
  `examples/player_class.lpp` and `examples/simple_game.lpp` called methods with a
  dot, so `self` was not bound; `lppdb check` called both clean, so only running
  them showed it. They use `obj:method()` now. The language question (should `.`
  bind `self`, as the interpreter does) is still open and is listed in
  `KNOWN_LIMITATIONS.md`. New: `examples/features.lpp`, which uses every feature
  the README names, and `tests/integration/run_examples.sh` (`make examples`):
  `lppdb check` is clean, `lua++ run` prints exactly `tests/examples/<name>.expected`,
  and the interpreter agrees unless `<name>.interp-skip` says why not.
- **Added: the docs are run.** `tests/docs/doctest.py`
  (`tests/integration/run_docs.sh`) runs every `lua++` and `lppdb` command and every
  `lpp` block in the README and the docs, compares transcripts and the REPL session,
  checks that every flag and command named exists and that every one that exists is
  named, checks the repository name, the links and two numbers the README states.
  First run, over 63 blocks: it found the `<org>` placeholder and a clone command
  whose `cd` would fail on a case-sensitive system, a link to a `CONTRIBUTING.md`
  that did not exist, the old error text, two `lppdb` commands no page named, and
  that the number of library files and the number of them that call `assert()`
  were wrong (28 of 37 and 7; it is 53 of 53 and 23). By reading what it ran, the
  same pass found claims a program cannot check: the performance table (`~10 ms`,
  `~2,500 ms`, `250x`; measured now: about 3 ms and about 3,100 ms, and the
  ratio is gone because the slow side is a test oracle), "No runtime overhead"
  (every compiled file starts with a runtime preamble), "53 unit tests and 19 golden
  tests" (now neither number: they rot), "stable" (the beta promises no syntax
  stability), a CI badge for a workflow that does not exist, and a pointer to
  benchmark methodology that is not in the repository. `docs/language-spec.md` said a
  ternary whose true branch is `false` or `nil` gives the wrong answer; it gives the
  right one, through a function call that is slow in a hot loop (about 16 times
  slower in `KNOWN_LIMITATIONS.md`'s repro), and the page says so now.
  `tests/docs/selftest.py` breaks a copy of the docs 24 ways (a block that no longer
  parses, a command that fails, a transcript with other output, a flag that does not
  exist, a stale number, a stray version, a regressed example, ...) and expects the
  matching check to go red: 24 of 24 killed.
- **Added: `KNOWN_LIMITATIONS.md`**, one entry per open finding that a user can hit,
  each with a command that shows it (the docs doctest runs them, so an entry that
  stops being true fails the test), plus what has and has not been tested.
  New findings: **B-041**, `lppdb interp` cannot run static members (the JIT can);
  **B-042**, a run-time error inside an f-string is reported on line 1.
  Also new: `CONTRIBUTING.md` and `SECURITY.md`.
- **Removed: `make fmt` and `make lint`**; they printed "lpp-fmt not built --
  see tools/lpp-fmt" and there is no `tools/` directory.
- **Evidence for the checkpoint, on the final tree:** `run_cli.sh` 85/85, golden 44,
  `run_lppdb.sh` 76/76, `run_modules.sh` 34, `run_bytelevel.sh` 19, REPL 6, spans
  (112,258 nodes, 0 violations), purity 17, diagnostic corpus 45, examples 11 checks,
  versions 11, docs doctest 94 blocks / 0 failures, unit tests 245 (lexer 39, parser 86,
  transpiler2 51, sourcemap 6, diag 38, report 23, interpreter 2), reporters 2,459
  files / 0 violations, sanitizer sweep clean, detection baseline 1,563 of 2,500
  diagnosed and 0 crashes, recovery 1,199 of 1,199 first diagnostics identical, mutation
  check **76 of 76 killed** (64 before this checkpoint + 12 for it), docs self-test 24 of
  24 killed.

### Changed (Part 25 checkpoint 5 -- lppdb L1.1: the parser recovers from errors, so `lppdb check` reports every mistake of a file; two bugs that silently dropped code are fixed)

L1 starts with "report all of a user's errors, not only the first". Reading the
parser for that turned up two bugs of the same class as B-005 (the rest of a
program silently dropped), which are fixed in the same change.

- **Fixed: a stray closer ended the parse silently (B-036).** A stray `end`,
  `else`, `elseif`, `until` or `case` at the top level made the parser stop
  without an error and drop everything after it: `PRINT 1` / `end` / `PRINT 2`
  printed `1` and exited 0. It is error **LPP1007** "Closes nothing" now:
  `this closes nothing: no block is open here (got 'end')`.
- **Fixed: an empty statement ended its block (B-037).** A file that started with
  `;` ran as an empty program (nothing printed, exit 0) and `;;` in the middle
  dropped the rest. `;` is skipped now.
- **Evidence for both:** none of the 137 files that existed before changes
  behavior; the 5 files that differ are the corpus cases written for these
  fixes. On the same 2,500 seeded mutants (seed 7, same seed files) the
  checkpoint-3 binary diagnoses 1,456 (58.2%) and falsely accepts 57 (2.3%:
  accepted by the front end, refused by LuaJIT); this one diagnoses 1,563 (62.5%)
  and falsely accepts 41 (1.6%). (Compare baselines only by running the old binary
  on the same files: the checkpoint-4 handoff's 55.1% was measured on fewer seed
  files.)
- **Added: parser error recovery, opt-in.** `parser_set_recovery(p, 1)`; `lppdb`
  turns it on, `lua++` never does and keeps stopping at the first error with the
  same text and exit code. After a statement fails the parser skips to the next
  place a statement can start, or past the whole construct when the error was in
  a header closed by `end` (`if y == then ... end` leaves no stray `end` behind),
  and goes on. It is bounded (at most 49 recoveries, so at most 50 diagnostics),
  consumes at least one token per recovery, does not report errors raised while
  unwinding or at or before the position of the last one, clears reported lexer
  errors so later ones are recorded, and mutes a later string error that starts
  on the line where the previous one ended (one unbalanced quote re-pairs every
  later quote). New parser state: `panic` (unwinding) apart from `error` (an
  error exists), `recover`, `recoveries`, `err_open_n`, `last_err_off`,
  `quote_error`, `skipping`; `POpen.closed`; `lexer_clear_error()`.
- **`lppdb check --max-errors=N`** (1 to 1000, default 50). `1` is the fail-fast
  parser without recovery; the rest are counted as `(M not shown)` and as
  `dropped` in the JSON.
- **Measured** (`tests/lppdb/measure_recovery.py`, one-breakage mutants of the
  files that parse cleanly): seed 7: 1,199 rejected by the fail-fast parser, the
  first diagnostic identical in all 1,199, 0 errors invented in the 1,301
  accepted, 0 crashes or hangs, 89.2% with no suspected echo; seed 11: 1,124
  rejected, identical 1,124, 0 invented, 0 crashes, 89.0%. (A construct reported
  as never closed at the end of the file is a second real symptom and is not
  counted as an echo.)
- **Tests that are new:** parser unit tests 63 -> 86; `tests/lppdb/corpus/multi/`,
  15 files whose diagnostics must be exactly the expected ones, none lost and
  none echoed; the syntax corpus 41 -> 45 (stray end/else/until, empty
  statements are valid); `run_lppdb.sh` 57 -> 74 checks (`check` held
  byte-identical to `diag_dump --recover`, `--max-errors=1` to the fail-fast
  `diag_dump`, a recovery-quality gate); 16 new mutation rows, all killed (64 in
  all); a recovery stage in the sanitizer sweep (19 stages, clean).
- **Differential, checkpoint-3 binary against this one, 2,156 inputs:** 856
  identical; 1,203 did not compile and differ only in the exit code of `emit`;
  84 were accepted by the old binary and are rejected now (83 with the new
  stray-closer error); 13 where the old one stopped at `;` and the new one
  compiles it all; 0 differ any other way. `lppdb interp` against the old
  `lua++ --interp` over 756 files: 0 unexplained differences.
- **Not fixed, found on the way:** B-038 (`var y =` followed by a line that
  starts with `PRINT` takes `PRINT` as the initializer and `check` says "no
  errors") and B-039 (`check` does not run the transpiler's warnings).
- **Known limits of recovery:** after an error in a class, enum or construct
  header the rest of that construct is skipped, so a second mistake inside it
  shows only after the first is fixed; `check` still takes one file; nothing was
  measured on code written by other people, on ARM64 or under `cmake`.

### Changed (Part 25 checkpoint 4 -- lppdb L0.3: `lppdb` is its own binary, the interpreter moved into it, `lua++` got commands)

The question was where the checker's entry point lives: a separate binary or
`lua++ db`. The author chose a separate `lppdb`, on one condition: the
tree-walk interpreter leaves lua++'s commands (it became part of lppdb), and
lua++'s own commands are made more advanced, changed to new commands. The
names of the new commands were left to the implementer; they are in the
handoff as a pending decision (a rename is a small edit).

- **`lppdb`** (`src/main_lppdb.c`; own version `0.1.0` in `src/lppdb_version.h`;
  121,048 bytes stripped, built from lexer + parser + diag + reporters +
  interpreter only, **no LuaJIT linked**, read from the symbol table):
  - `lppdb check [--format=human|json|sarif] <file>`: the reporters of L0.2
    behind a real entry point. One file (several is L1). Human text on stdout and a
    one-line summary on stderr; JSON and SARIF print one document on stdout and
    nothing on stderr. Exit 0 no errors, 1 errors found, 2 usage error or
    unreadable file (a directory or a FIFO is refused, not read). It is the
    recipe `tests/integration/diag_dump.c` always was (byte-level findings first,
    then the parser's sink, the BOM skipped for the report context).
  - `lppdb interp [<file> | -e <code>]`: the old `lua++ --interp`, same stdout,
    stderr and exit code (file-read errors keep the old `Error: ...` text); with
    no argument a one-line-at-a-time prompt. It is the test and debug oracle, not
    a runtime: `src/interpreter/README.md` says so, with the first two places it
    disagrees with the JIT (`PRINT nil + 1` prints 1 here and is an error on
    LuaJIT; indexing a nil gives nil here and an error there).
  - `lppdb help [command]`, `lppdb version`.
  - The SARIF `tool.driver.name` is `lppdb` now (it said `lua++` while no driver
    existed), with lppdb's version.
- **`lua++` takes commands**: `run <file>` (and `lua++ <file>` as shorthand),
  `eval <code>`, `repl`, `emit <file>`, `version`, `help [command]`; options
  `--no-jit` (run, eval, repl), `--time` (run, eval), `--comments` (emit).
  Exit codes 0 ok, 1 compile or runtime error, 2 usage error.
  - **Removed, each refused with the command to use instead (exit 2):**
    `--interp` (-> `lppdb interp`), `--bench` (it compared against the
    interpreter), `--jit`, `--verbose`/`-v` (-> `--time` / `--comments`), `-e`
    (-> `eval`), `--dump` (-> `emit`). The REPL's `bench` is gone with them.
  - **`emit` exits 1 on a compile error** (B-025: the old `--dump` printed the
    error and exited 0 while run mode exited 1). Its stdout and stderr are
    byte-identical to the old `--dump`.
  - **Stricter:** a surplus positional argument is a usage error. The old CLI let
    the last one win silently (`lua++ a.lpp b.lpp` ran only `b.lpp`). An unknown
    option is a usage error; a word with no `.` and no `/` that is neither a
    command nor an existing file is "unknown command", not "cannot open".
  - **`jit on` / `jit off` in the REPL** now toggle LuaJIT's compiler only (off:
    LuaJIT's own interpreter runs the code; `jit.status()` shows it), and so does
    `--no-jit`.
  - The binary shrank 736,168 -> 703,400 bytes stripped and carries no
    `interp_*` symbol. `src/main.c` (the old interpreter-only CLI) and the CMake
    target `lua++_interp` are deleted: `lppdb interp` supersedes them.
- **Tests that are new:** `tests/integration/run_cli.sh` (75 checks of the
  lua++ contract) and `tests/integration/run_lppdb.sh` (its command line, `check`
  held byte-identical to `diag_dump` in all three formats over every real file,
  hostile mutants, column cases and the byte-level cases, the exit code against
  the report, `validate_reports.py` through lppdb, the no-VM probe, and with
  `LPP_OLD_BIN` the interpreter migration check). `mutation_check.py` has two
  new check kinds and 15 new mutants (48 of 48 killed). The sanitizer sweep
  links lua++ and lppdb from exactly the objects each contains and gained three
  stages (18 in all). `run_differential.sh` and `run_detection_baseline.sh`
  detect the verb (`emit` or `--dump`) per binary and the differential counts
  the exit-code change on its own line.
- **Why not `lua++ db`:** measured, adding the reporters to lua++ costs 16,384
  bytes (2.2%) for every user; a separate binary leaves the product what it was
  minus the interpreter, and the checker needs no VM (a check-only probe is
  84,184 bytes stripped).
- **Measured.** Differential, the checkpoint-3 binary against this one, 2,137
  inputs (137 real files, 1,500 seeded mutants, 500 hostile mutants):
  1,008 identical in stdout, stderr and exit code, 1,129 that do not
  compile differ only in the exit code of `emit`, 0 differ otherwise. The
  detection baseline is unchanged (2,500 mutants, seed 7: 55.1% diagnosed, 65 false accepts = 2.6%, 0 crashes or hangs).
  `lppdb interp` against the old `lua++ --interp`: 737 files, 0 differences.
  `lppdb check` against `diag_dump`: 1,044 files x 3 formats byte-identical.
- **Not run / not done:** no `cmake` here, so the new target, the option
  `LUAPP_BUILD_LPPDB` and the two ctest registrations follow the existing
  pattern and were not run; nothing was run on ARM64 or Termux; script
  arguments are still unsupported (there is no `arg` table; a surplus
  positional is refused instead of ignored); `emit` still resolves imports and
  writes `.luapp-build/` like `--dump` did; the default error text, the banner
  and the version drift (B-016, decision 6) are untouched. `lua++ version` prints
  the same hard-coded v1.12.17 that `--help` printed.

### Added (Part 25 checkpoint 3 -- lppdb L0.2: reporters that are safe to print)
Checkpoint 2 made diagnostics data. This turns them back into text and
documents without trusting the file they quote.

- **`src/diag/diag_report.c`** (pure: renders into a caller buffer with
  snprintf semantics; `nm -u` clean). Three renderings of the same `LppDiag`:
  - `lpp_render_human`: rustc-style. `error[LPP1005]: ...`, `--> file:line:col`,
    the source line with an underline from the span start to its end, the
    related span as a second excerpt ("note: this 'if' is never closed"), the
    fix-it as `help: insert \`"\` at 1:9 [maybe-incorrect]`. A long line is
    windowed around the span (a test checks the caret is under the right
    character); a multi-line span is underlined on its first line.
  - `lpp_render_json`: `lppdiag/1` with code, title, severity, level, message,
    region, related, fix and fingerprint per diagnostic, plus `errors` and
    `dropped`.
  - `lpp_render_sarif`: SARIF 2.1.0, one run, one artifact, `rules`, results
    with `ruleId`/`ruleIndex`, regions, `relatedLocations`, `fixes`
    (`deletedRegion` + `insertedContent`) and `partialFingerprints`.
  - Units are the ones editors and SARIF use: 1-based lines; 1-based columns in
    Unicode code points (an invalid byte counts as one; past 64 KiB of one line
    the column falls back to bytes); `byteOffset`/`byteLength` exact and
    relative to the whole file, BOM included.
  - `lpp_diag_fingerprint`: 64-bit FNV-1a of the code and the whitespace-trimmed
    text of the primary line (the reports add an occurrence counter so two
    identical findings on identical lines stay distinct). Inserting lines above
    or re-indenting the line leaves it unchanged; editing the line or changing
    the code changes it. Each fingerprint is computed once per diagnostic.
  - `lpp_code_title`: a short stable title per code, the SARIF rule text.
- **Safe to print.** A diagnostic quotes the file it is about, and that file is
  hostile input. Every reporter escapes what it quotes (message, file name and
  source line alike): C0 controls (a tab becomes a space) and DEL, C1 controls,
  soft hyphen, zero-width and directional marks, bidi embeddings, overrides and
  isolates (Trojan Source), line and paragraph separators, the byte-order mark,
  the tag block and invalid UTF-8. They come out as `<U+202E>` / `<0xFF>` in the
  text and `\u202e` / `\ufffd` in JSON and SARIF. The human text contains no
  byte below 0x20 except `\n`; the JSON and SARIF are always valid JSON.
- **Tools and tests.** `diag_dump --human|--json|--sarif` (a test tool; there is
  still no CLI flag, see L0.3). `test_report` (21 tests). `tests/integration/
  run_reporters.sh` + `validate_reports.py` check every report of every file
  with an INDEPENDENT reader: Python's strict `json`, the SARIF shape, and every
  region cross-checked against the file bytes (line, code-point column, end
  position and byte offsets recomputed from the file with its own UTF-8 reader),
  JSON and SARIF against each other, and the human text for raw control bytes.
  `tests/lppdb/gen_column_cases.py` builds files with hostile and multi-byte
  text BEFORE the diagnostic on its own line, because random mutation almost
  never puts it there (first run: 0 of 920 diagnostics had a code-point column
  different from the byte column, so the conversion was not really exercised).
  `mutate.py --hostile` adds an opt-in operator (ESC and C1 sequences, bidi
  characters, invalid UTF-8, emoji, Arabic, CJK, DEL, CR); weight 0 by default
  so every earlier seed produces byte-identical mutants (800 compared).
  `mutation_check.py` now breaks the implementation 33 ways (14 new, in the
  reporters and the legacy renderer) and requires a check to go red; the
  sanitizer sweep has 16 stages (+`test_report`, +the reporters over 500 hostile
  files with ASan+UBSan). CMake: `report_checks` registered (CMake itself is
  unverified here); `diag_report.c` is in `luapp_frontend`, so the `lua++`
  binary does not link it until a driver uses it. `run_purity.sh` now audits
  every file in `src/diag/` (17 checks).

### Fixed (Part 25 checkpoint 3)
- **Terminal escape injection through the error text (B-030).** The error text
  echoed the offending source line, and the quoted token, byte for byte. A
  `.lpp` file with `ESC ] 0 ; ... BEL` on that line rewrote the terminal's title
  and `ESC [ 31 m` changed its colours the moment someone compiled it;
  reproduced on the checkpoint-2 binary (2 ESC bytes in the error text).
  Control bytes (C0 except tab, DEL) and C1 controls (two bytes in UTF-8) in the
  message and the quoted line are now `?`, one byte for one byte, so columns and
  the caret do not move; the same attack file now prints 0 ESC bytes. Evidence
  that nothing else changed: the checkpoint-1 and the current binary on 3,470
  inputs (every real file, 2,500 seeded mutants and 833 hostile ones), stdout +
  stderr + exit code: 3,359 identical, 79 where the old binary crashed or hung,
  32 whose only difference is a control byte shown as `?`, 0 anything else.

### Measured (Part 25 checkpoint 3)
- Reports: 2,440 files (the corpus, every real file, 1,500 hostile mutants, 800
  column cases, and the NUL, UTF-16 and BOM-then-error cases), 1,716
  diagnostics, 3,774 regions cross-checked against the file bytes, 644 of them
  with multi-byte text before them on their line: 0 violations in JSON, SARIF
  or the human text.
- 33 of 33 mutants of the implementation killed; 0 sanitizer reports.
- `test_report` 21/21; all earlier unit tests unchanged (lexer 39, parser 63,
  transpiler2 51, sourcemap 6, diag 37, interpreter 2).

### Found, not fixed (Part 25 checkpoint 3)
- **The legacy error text still echoes bidirectional and other invisible
  characters raw** (B-031): only control bytes are scrubbed there (a bidi
  override is not a terminal control, it is a visual spoof). The new human
  reporter escapes them; whether the CLI should adopt it is decision 11.
- SARIF has been checked structurally by `validate_reports.py` (required
  fields, types, unique rules, 1-based ordered regions, agreement with the JSON)
  and NOT against the official JSON schema: the schema cannot be fetched in the
  sandbox. Run it once with `jsonschema` where there is network.
- A sink holds at most 1,024 diagnostics and the SARIF rule table 64 distinct
  codes (14 exist); past 64 a result simply has no `ruleIndex`.

### Decisions left to the language author (Part 25 checkpoint 3)
Everything under checkpoint 2 and 1 still stands, plus: **11.** whether the CLI's
default error text becomes the new human report (underline, related span,
escapes) or stays the legacy three lines with the new one behind a flag, and
**12.** the output formats' names and versions (`lppdiag/1`, the SARIF
`partialFingerprints` key `lppDiag/v1`) before anything outside the repo reads
them.

### Added (Part 25 checkpoint 2 -- lppdb L0.1: diagnostics are data, spans have an end)
`errmsg[512]` held ONE formatted string. A string cannot carry a stable code,
a byte span, an END position or a fix, so nothing downstream (a checker, a
JSON/SARIF reporter, an editor) had anything to read. Now:

- **`src/diag/diag.{h,c}`** (new, pure: no I/O). `LppDiag` = stable code
  (`LPP0003`; 8 lexer/byte codes `LPP0001-0008`, 6 parser codes `LPP1001-1006`,
  never renumbered), severity, depth-ladder level (bytes / tokens / AST /
  semantic / values / trace / machine), a span with byte offsets and an END
  line/col, a note, ONE fix-it graded MACHINE / MAYBE / HINT, and ONE related
  span. `LppSink` is bounded and fail-closed: it keeps at most 1..1024
  diagnostics, counts every drop exactly and never aborts (a million
  diagnostics keep 64). Renderers write into a caller buffer;
  `lpp_diag_render_legacy()` reproduces the old text byte for byte;
  `lpp_diag_apply_fix()` applies a fix-it.
- **Spans.** `Token` and `Node` carry `off`, `end_off`, `end_line`, `end_col`
  (byte offsets are into the text the lexer scanned, i.e. after a BOM;
  `Lexer.bom_len` says how many bytes were skipped). Each is stamped in ONE
  place so no kind can forget it: `lexer_next()` for tokens, `SPAN_WRAP` (every
  Node-returning parse function) plus a handful of loops for nodes. A node's
  span starts at the first token of the whole construct, `(` included
  (`Node.line/col` still mark the token it was built from, e.g. the operator);
  a block spans its statements, an empty block is an empty span; f-string
  interpolations are parsed from a copy and carry NO span (`end_line == 0`)
  rather than a wrong one.
- **Every lexer error and every parser error site has a stable code**;
  `lexer_diag()`, `lexer_check_bytes_diag()` and `parser_diags()` return them
  as data. Fix-its today: unterminated string (MAYBE: close the quote at the
  end of its line) and NUL byte (MAYBE: delete it). Both are verified by acting
  on them: apply, re-lex, the error is gone.
- **A missing closer names what was never closed.** The parser remembers the
  token that opened every `if`/`while`/`for`/`func`/`class`/... and every
  bracket until it closes; "expected 'end'" / "expected ')'" now carries that
  token as the related span ("this 'if' is never closed"). Before, the only
  location was the end of the file. `parser_get_error()` text is unchanged
  (it is the first diagnostic rendered by the legacy renderer).
- **Tests.** `test_diag` (37). `tests/integration/run_spans.sh` (span
  fidelity S1-S6 over every real `.lpp` file: 112,018 nodes, 0 violations;
  `zoo.lpp` exercises every syntactic form the parser can build, 55 of 58 node
  types; the other 3 are never created by the parser). `run_purity.sh`
  (16 checks). `run_diag_corpus.sh` (41 seeded cases: 36 files in
  `tests/lppdb/corpus/syntax/` + 5 byte-level ones built at run time).
  `tests/lppdb/`: `mutate.py` (seeded mutation generator), `run_detection_
  baseline.sh`, `run_differential.sh OLD NEW`, `mutation_check.py` (breaks the
  implementation 19 ways and requires a check to go red; the baseline must be
  green first), `luaload_check.c` (LuaJIT as a free oracle). The sanitizer
  sweep now has 14 stages (+`test_diag`, +300 seeded mutants under
  ASan+UBSan). CMake: `span_checks` and `purity_checks` registered (CMake
  itself is unverified here); `test_diag.c` is picked up by the unit glob.

### Fixed (Part 25 checkpoint 2)
- **Denial of service in the parser, found by mutation testing.** In a table
  constructor, a token that cannot start an expression (`{ 1, 2 in(t)`, or a
  `var` where the `}` should be) made `p_expr()` report the error WITHOUT
  consuming anything, and the loop went round forever allocating one field node
  per turn (about 1.6 GB per second) until the process was killed. 16 of 2,500
  seeded mutants did it; the checkpoint-1 binary does too. The loop now stops on
  an error. Regression: a unit test with a one-second watchdog and corpus cases
  35 and 36. After the fix: 0 crashes or hangs in 14,500 mutants (three seeds).
- **B-015: `exit(1)` is gone from `emit.c`.** Out-of-memory is a sticky flag on
  the buffer: later writes are dropped, `emit_buf_take()` returns NULL (never
  truncated code), and `transpiler2_compile()` reports "out of memory while
  generating code" as an error. The unchecked `malloc`s in `emit.c` are checked.
- **Node spans began inside a bracket pair.** `(a + b) * c` started at `a`, and
  so did every postfix chain on a parenthesised base (`(a).b(1)`): the span still
  lexed, so S1-S5 passed it. The balance invariant S6 found 314 such spans in the
  standard library; binary and postfix nodes now start at the first token of the
  chain.

### Changed (Part 25 checkpoint 2; behavior-neutral for the CLI)
- **The compile pipeline performs no I/O, proven from the object files.**
  `nm -u` on every stage: before, 5 of 14 stage objects imported I/O
  (`parser.o`: puts/stdout from a debug AST dump; `emit.o`: exit/fwrite/stderr;
  `sourcemap.o`, `symbol_table.o`, `transpiler_core.o`: stderr); now 0 of 15
  (lexer, parser, diag, all of transpiler2). `error_list_print` moved to the
  header-only `src/transpiler2/errlist_stdio.h` (included by the drivers only);
  `transpiler2_run()` no longer prints (only the unit tests call it);
  `node_print`, `srcmap_dump` and `sym_print_unused` (zero callers anywhere)
  compile only with `-DLPP_DEBUG_AST` / `-DLPP_DEBUG_SRCMAP` /
  `-DLPP_DEBUG_SYMBOLS`. The tree-walk interpreter still prints and calls
  `rand()`: recorded as ratcheted debt in `run_purity.sh`, not changed.
- `Parser.errmsg` is now a cache rendered from the first diagnostic.
- gcc warnings in the project build: 9 -> 7 (the removed debug printers).
- Evidence that nothing a user can see changed: the checkpoint-1 and the new
  binary were run in `--dump` mode on 2,637 inputs (every real `.lpp` file and
  2,500 seeded mutants) and compared on stdout, stderr and exit code: 2,580
  identical, 57 where the OLD binary crashed or hung and the new one answers
  (the DoS above), 0 different in any other way.

### Measured (Part 25 checkpoint 2) -- the baseline the lppdb checker (L1) has to beat
14,500 seeded mutants of the real files (`run_detection_baseline.sh`, seeds
7 / 11 / 23), compiled with `--dump` (nothing runs):
- diagnosed 55-58%; accepted and the generated Lua loads 40-42%.
- **False accepts: 2.4-2.8% of all mutants (5.7-6.3% of the accepted ones)** --
  the compiler said fine and LuaJIT then refused the Lua it generated.
- Crashes or hangs: 16 of 2,500 (0.64%) before the table-loop fix, 0 after.
- The 41-case corpus: 21/21 exact-line, 7/7 next-token/EOF, 10/10 unclosed
  constructs; the related span names the opening line 14/14 (it had no related
  span at all before).

### Found, not fixed (Part 25 checkpoint 2) -- each with a repro, none changed
- **Errors inside an f-string `{...}` are dropped.** `var s = f"x={1 +} y={a}"`
  compiles (`--dump` exits 0, Lua is produced) and fails at RUN time with
  "attempt to perform arithmetic on a nil value": `p_fstring_segs()` parses the
  interpolation with a sub-parser and frees it without reading `sub->error`.
  This is a false-accept class. Fixing it turns programs that compile today
  into compile errors: author decision.
- **`lua++ --dump bad.lpp` exits 0 on a parse error** (run mode and `--interp`
  exit 1). Unchanged from checkpoint 1.
- **An error at end of file is reported at the EOF token**, which is on the line
  AFTER the last token when the file ends with a newline (`var x = 1 +` then
  `var y` reports the next statement's line; golden 21 pins this).
- `NODE_SUPER_CALL`, `NODE_ASYNC_FUNC`, `NODE_INLINE_FUNC` exist in the enum but
  the parser never creates them (async/inline are flags on function nodes).
- `static func ...` and `constructor(...)` that are never closed carry no
  related span (their first token is a modifier or a plain name, not a keyword
  the opener tracking watches).

### Decisions left to the language author (Part 25 checkpoint 2)
Everything listed under checkpoint 1 still stands, plus: the f-string
interpolation errors above; the `--dump` exit code; whether an error at end of
file should be reported at the last token instead; and the `lppdb` entry point
(L0.3: a separate binary or `lua++ db`).

### Fixed (Part 25 checkpoint 1 -- L0.0 byte-level hardening of the lexer)
First step of the `lppdb` plan: probe the lexer with hostile bytes and fail
closed instead of mis-lexing. Every item was reproduced against the Part 24
binary first, then pinned by a test that fails on that binary.

- **String data became code.** A string literal of about 4094+ bytes made the
  lexer cut the literal (`char buf[4096]`) and resume lexing its tail as code,
  so `;PRINT("...")` inside a string ran as a statement. A literal that is too
  long is now a compile error, and every scanner consumes a literal to its
  closing quote instead of stopping inside it.
- **Stack buffer overflow in `lx_read_number`** (`char buf[256]`, unchecked
  writes): a number of 256+ characters aborted the process (exit 134; ASan
  reports stack-buffer-overflow). Now a clean "number literal too long" error.
- **Silent truncation.** A string over 511 bytes was cut without a word (the
  AST keeps text in `Node.sval[512]`) and an identifier over 510 characters was
  split into two names. Both are errors now (`LEXER_MAX_STRING/NAME/NUMBER`).
- **Lexer errors were never read.** `lexer_has_error()` / `lexer_get_error()`
  had no callers, so every lexer error was swallowed. The parser now checks
  after every token fetch (`p_lex_check`) and reports the first one with its
  true position, the source line and a caret.
- **Unterminated string literals** were accepted (the rest of the file became
  the string). An error now.
- **The `\0` escape** silently ended the string (a token is a C string). An
  error now.
- **A NUL byte in a source file** silently ended the program. The three file
  readers (`main_luajit.c`, `depwalk.c`, `main.c`) now call
  `lexer_check_bytes()` and refuse the file with line, column and offset. A
  UTF-16 file (BOM FF FE / FE FF) gets a clear error instead of garbage.
- **UTF-8 BOM** produced three bogus "unhandled statement" warnings; it is
  skipped by `lexer_new()`.
- **`var = 5`** declared a variable named "=" and emitted invalid Lua
  (`local =`) that only LuaJIT rejected. A parse error now ("expected variable
  name"; same for `const`).
- A stray non-ASCII byte outside strings and comments was mangled into a name
  with warnings; it is an error naming the byte ("unexpected byte 0xC3").

### Added (Part 25 checkpoint 1 -- tests)
- `test_lexer` 20 -> 39 and `test_parser` 55 -> 63.
- `tests/integration/run_bytelevel.sh` (19 CLI cases), registered in CMake as
  `bytelevel_checks` and as a stage of the sanitizer sweep.
- Mutation-checked: the script passes 3/19 against the Part 24 binary; eight
  deliberate regressions of the fix each turn a unit test red; the Part 24
  lexer on a 400-digit number fails under ASan.
- Build-system fixes found by the same pass (CMake only; the plain gcc build
  was never affected): `src/depwalk.c` is now part of the `lua++` target, and
  `unit/test_framework.c` (the shared harness, no `main`) is excluded from the
  unit-test glob.

### Decisions left to the language author (Part 25 checkpoint 1)
- Strings over 511 bytes are now an error (they used to be cut silently).
  Real long-string support means keeping text outside `Node.sval[512]`, the
  "Node diet" planned with CSP-L.
- Non-ASCII identifiers (for example `cafe` with an accent) are rejected with
  a clear error; supporting Unicode identifiers is a language decision.

### Not covered (Part 25 checkpoint 1)
- A real `cmake` build and `ctest` (cmake is not installed in the sandbox) and
  any ARM64 / Termux run. Bidirectional-control characters (U+202E) still pass
  silently inside strings (verified with real bytes); an `lppdb check` rule is
  planned.

### Fixed (Part 24 checkpoint 9 — one LuaJIT static library per platform, built from vendored LuaJIT source)
Checkpoint 8 made `make` notice an x86-64-only `libluajit.a` on another
platform; the language author's answer was to upload the official LuaJIT
2.1 source (`LuaJIT-2_1.zip`, commit `fbb36bb`, `.relver` 1774638290 =
2026-03-27) and ask for a static library for every system and
architecture. Checked before building anything:
- **It builds here, and reproduces what shipped.** LuaJIT's own makefile
  in `BUILDMODE=static` produces a 969,328-byte `libluajit.a` in 19 s on
  this one core — the same 70 members as the old prebuilt (969,416 bytes);
  its `luajit` executable reports JIT on, Linux x64. `-j8` and `-j4`
  builds are byte-identical to the serial one.
- **The uploaded snapshot is older than what shipped.** 2.1.1774638290
  vs. the old prebuilt's 2.1.1780076327 (about two months). The four
  public headers (`lua.h`, `lauxlib.h`, `lualib.h`, `luaconf.h`) are
  byte-identical between them; only the generated `luajit.h` differs, in
  its version stamp. Their source was kept because it's the source they
  supplied, and the project builds and passes every suite against it;
  moving to a newer LuaJIT is the short procedure in
  `luajit/lib/README.md`.
- **What this environment can build.** Only a native x86-64 `gcc`: no
  cross compilers, no clang/zig/qemu, no 32-bit libc (`gcc -m32` fails),
  no network. So `linux-x86_64` is the only platform a library could be
  built *and tested* for here. Static libraries for ARM, Android and macOS
  cannot be produced in this sandbox — they have to be built on (or
  cross-built for) those platforms.

What was built instead is everything that makes producing and using them
routine:
- **LuaJIT is vendored** in upstream's own layout: `luajit/src` (its 194
  source files, plus the `luajit.h` generated for this snapshot, beside
  Lua++'s own `luapp_*` files), `luajit/dynasm`, `luajit/.relver` and a
  visible copy `luajit/RELVER` (exports that drop dotfiles lose
  `.relver`, and the version stamp comes from it), and LuaJIT's MIT
  `COPYRIGHT`. Docs and `etc/` weren't copied.
- **`luajit/build-lib.sh`** builds one platform's library in a scratch
  copy of the source (never in `luajit/src`, so one tree can make any
  number of platforms and leave nothing behind) and installs it as
  `luajit/lib/<platform>/libluajit.a` plus a `BUILDINFO` (snapshot,
  compiler, target, host, date, self-test result). Native builds are
  self-tested (JIT on, a 3M-iteration loop, `jit.arch` checked against
  the platform key) and link-probed with the project's compiler before
  anything is installed. Cross builds pass LuaJIT's own variables after
  `--` (`--platform` required; no default `CC=`, because the makefile
  forms the target compiler as `$(CROSS)$(CC)`); the recipes from
  LuaJIT's `doc/install.html` for this snapshot are in
  `luajit/lib/README.md`. Reads `uname`/the compiler triple for the key.
- **Platform keys** are `<os>-<arch>[-musl]`. The architecture comes from
  the *compiler's* target before `uname -m`, so a 32-bit Termux userland
  on a 64-bit kernel (`armv8l`) is `android-arm`; Android is its own OS
  key, separate from glibc Linux (same CPU, different C library — a
  static library calls into one).
- **`luajit/ensure-lib.sh`**, run by `make luajit` (so plain `make`):
  uses `luajit/lib/<platform>/libluajit.a` if present, otherwise builds it
  from the vendored source (first run on a platform), copies it to
  `luajit/src/libluajit.a` — the "active" path CMake and every test script
  already link, so `CMakeLists.txt` and the scripts are untouched — and
  runs checkpoint 8's link guard. New `make luajit-rebuild`. Warns (not
  fails) when a library's `BUILDINFO` snapshot differs from `.relver`.
- `check-arch.sh`'s advice now fits the situation: with source vendored it
  names `make luajit-rebuild`; for a library just built here it blames the
  toolchain rather than the platform.
- `luajit/lib/linux-x86_64/libluajit.a` was built by `build-lib.sh`
  itself; `luajit/src/libluajit.a` is now a generated copy of it.

**Verified:** the `linux-x86_64` library builds, self-tests, links into
`lua++`, and every suite passes against it (see the counts in the handoff);
the platform-key mapping for 13 (uname, triple) pairs; `ensure-lib.sh`'s
branches against fixture trees; `build-lib.sh`'s make command line for
cross, missing-`--platform` and native cases against a stand-in `make`.
**Not verified:** any platform other than `linux-x86_64` — in particular
the Termux first-run build (depends on the phone's clang/make/ar, a
writable and executable temp dir, `getconf`), the macOS deployment-target
defaults (11.0 for arm64, 10.15 for x86-64, from LuaJIT's makefile
requirement, never run), and the cross recipes, which are LuaJIT's
documented ones and nothing here ran them. CMake driven directly doesn't
select a library — `make luajit` first.

### Added (Part 24 checkpoint 9 — tests, mutation-checked)
- New `tests/integration/run_luajit_build.sh` (14 checks, +2 with `--full`,
  which also runs a real build, ~20 s): the platform-key mapping for 13 pairs;
  this machine's key is a valid directory name; `ensure-lib.sh` copies a
  platform library into place, replaces a stale active copy, reports
  "ready" when already in sync, builds when there's no library but source
  is vendored, errors naming the missing path when there's neither,
  keeps working on a checkout with only the old active library, refuses a
  platform library that can't link, and warns on a snapshot mismatch;
  `build-lib.sh` forwards `CROSS=...` without a default `CC=`, refuses a
  cross build without `--platform`, and passes `CC=<compiler>` natively;
  the Makefile has both targets; a real build installs the library plus
  `BUILDINFO`, and asking again without `--force` changes nothing.
  Fixtures are built by the test machine's own `cc`/`ar`, never the
  checked-in libraries, so the result doesn't depend on which platform
  they were built for.
- `run_luajit_check.sh` 6 → 8 checks: the Makefile goes through
  `ensure-lib.sh`; the vendored-source and just-built advice variants.
- Mutation-checked, each caught by exactly the check meant to catch it:
  `arm*` matched before `arm64*`; Android detection removed; `ensure-lib`
  always re-copying, skipping the link guard, never building, preferring
  the stale active copy, ignoring or always raising the snapshot warning;
  the Makefile losing `luajit-rebuild`; `--force` semantics lost; the
  `jit.arch` expectation wrong; `BUILDINFO` not written; cross builds
  getting a default `CC=`; `--platform` no longer required; `--cc` not
  forwarded.

### Fixed (Part 24 checkpoint 8 — `make` catches a libluajit.a built for the wrong platform, early and loudly)
From the same first-ever real build that found checkpoint 3's cmake bug
(a Termux/Android device): the log opened with `==> LuaJIT already
built, skipping.`, and the language author's own conclusion was that a
static library is needed per system for the language to support every
system. Checked against the real files before touching anything:
- The top-level `Makefile`'s `luajit` target decided "already built"
  purely from `[ -f luajit/src/libluajit.a ]` — existence, never fit.
- The `.a` that ships is **x86-64 ELF** (`file` on an extracted member),
  and this sandbox is x86-64 too — so every test in every part so far
  ran on the one platform that library happens to be built for. Nothing
  here could ever have caught a mismatch.
- It is **stock upstream LuaJIT**: 70 members, all LuaJIT's own
  `lj_*` / `lib_*` objects, no `luapp_*` object and no `luapp_*` symbol
  defined in it. Lua++'s bridge to LuaJIT (`luapp_bridge.h`) is
  header-only (`static inline`), and `luajit/src/luapp_{lex,parse,gc}.c`
  aren't referenced by the Makefile, `CMakeLists.txt`, the test scripts
  or the benchmarks. So "a library per system" just means an official
  LuaJIT build made on that system (the checked-in headers are
  `LuaJIT 2.1.1780076327`).

Added `luajit/check-arch.sh`, run by `make luajit` whenever a `.a`
already exists: it tries to link a tiny program that references
`luaL_newstate` against the archive, using the same compiler and
libraries as the real link. Link-probing rather than parsing the
archive because it needs no `file` / `readelf` / `otool` and works for
any object format. Built so it can't block a build that would have
worked: (1) a CONTROL program is linked first with no archive — if even
that fails the toolchain is the problem, the script stays silent and
the real build reports it; (2) a failed probe is only fatal when the
linker's own output says the archive is the wrong format (`wrong
format`, `not recognized`, `incompatible`, `ignoring file`, ...) —
anything else is a warning that lets the real build decide. Fatal
output shows the machine (`uname -sm`, `cc -dumpmachine`), the linker's
first lines, and the fix (build official LuaJIT on that machine, copy
its `src/libluajit.a` over, keep the headers from the same snapshot).
`docs/getting-started.md` gained a "One LuaJIT library per platform"
section saying the same.

**Not verified, and not done:**
- Never run on ARM, Android/Termux or macOS — this sandbox is x86-64
  Linux only. The wrong-format case was simulated by rewriting an
  object's ELF machine field to AArch64 (GNU ld: "file in wrong
  format"); the lld and Apple ld message patterns in the script come
  from their documented formats, not from having seen them here.
- CMake driven directly (not through `make`) skips the guard.
  `cmake` still isn't installed here, and the first real cmake run
  already found a bug in untested CMake code, so untested CMake was
  not added on top.
- *(Since done — see checkpoint 9, above.)* No per-platform library *layout* (e.g. `luajit/lib/<os>-<arch>/`
  picked by `uname`). That touches the Makefile, `CMakeLists.txt` and
  every script and doc that names `luajit/src/libluajit.a`, and it is
  the language author's call how libraries for other platforms get
  produced and stored — this sandbox has no cross toolchain and the
  ZIP has no LuaJIT source to build them from anyway.

### Added (Part 24 checkpoint 8 — tests, mutation-checked)
- New `tests/integration/run_luajit_check.sh` (6 checks): a good
  archive passes silently; a wrong-format archive is fatal with the
  actionable message; a toolchain that can't link anything is never
  blamed (silent, exit 0); a missing archive is silent; a probe failure
  that isn't a format mismatch is a warning only; the Makefile's
  `luajit` target actually runs the guard. Every archive is built by the
  machine running the test (its own `cc` + `ar`), never the checked-in
  `.a` — that one is prebuilt for one platform, so using it would make
  the test fail on exactly the machines the guard is for. The
  wrong-format case is ELF-only and reports SKIP elsewhere. Not
  registered in `tests/CMakeLists.txt` (no `cmake` here to check the
  edit).
- Mutation-checked, each caught by exactly one check: removing the
  Makefile wiring; making the guard never fatal; making it fatal on any
  probe failure (dropping the evidence gate); dropping the control
  probe.

### Fixed (Part 24 checkpoint 7 — LUAPP_PATH: a stdlib/shared-module search path)
Finding 2 from Part 23's open findings, next in the handoff's own
"next step" order once checkpoints 3-6 were done. The ROADMAP note had
already named the simplest real option — "a `LUAPP_PATH` environment
variable searched after the project root" — so this was mostly
building exactly that, not deciding it fresh: `depwalk.c`'s module
resolution only ever looked for `<name>.lpp` under the entry file's own
directory (a single project root, by design — see `depwalk.h`'s header
comment on why resolution isn't per-file). A name not found there falls
through to Lua's own `require()`, and a stdlib file requiring another
stdlib file by name works fine *within* `src/libraries/`, but the
shipped stdlib couldn't be `import`ed from a project that wasn't
sitting right next to it.

`depwalk_find_source()` now checks the project root first (unchanged),
then, only if that misses, each directory listed in `LUAPP_PATH`
(colon-separated, first match wins). Build output is unaffected: a
module found via `LUAPP_PATH` still compiles to the *running* project's
own `.luapp-build/`, never wherever the source came from — keeping
`depwalk.h`'s single-build-root design intact. A name that resolves
nowhere (checked path or `LUAPP_PATH`) is still not an error, same as
before: Lua's own `require()` gets the last word, same reasoning as
`require("ffi")` / `import "bit"`.

**Found while writing the integration test for this, not before: a
real bug in the test harness itself, not this fix.**
`run_modules.sh`'s `new_project()` incremented a counter and used it to
name each fresh project directory — but every call site does
`d="$(new_project)"`, and command substitution always runs in a
subshell, so the increment never reached back to the caller. Every
single call in this entire file, across every part that's touched it,
had been silently returning the exact same directory
(`$WORK/case_1`). It never surfaced before because every existing test
writes every file it needs immediately before running, so a shared
directory still behaved correctly — right up until this checkpoint's
own test needed two *actually different* project directories to exist
at the same time (one playing "the project", one playing "a shared
library elsewhere on LUAPP_PATH"). Fixed by switching to `mktemp -d`,
which gets its uniqueness from the filesystem instead of a shell
variable no subshell can update. All 27 pre-existing cases in the file
still pass with real per-case isolation now, not accidental sharing.

Verified: a real two-file project (module in one directory, importer
in another) fails at run time with Lua's own "module not found" error
without `LUAPP_PATH`, and succeeds with it set — both with a
purpose-written module and with a real shipped stdlib file
(`utils/math.lpp`'s `Vec2`). Multiple colon-separated directories are
tried in order, including a leading nonexistent one, to confirm the
search doesn't stop at the first miss.

### Added (Part 24 checkpoint 7 — tests, mutation-checked)
- Integration tests (`run_modules.sh`) 27 → 30: import fails without
  `LUAPP_PATH` and the module elsewhere (regression guard — confirms
  the project-root-only behavior is unchanged when the variable isn't
  set); import succeeds with `LUAPP_PATH` pointing at a purpose-built
  module; import succeeds via the second of two colon-separated
  `LUAPP_PATH` entries when the first doesn't have it, using a real
  stdlib file rather than another synthetic fixture.
- Mutation-checked: ignoring `LUAPP_PATH` entirely fails exactly the two
  positive cases and leaves the regression guard green (it behaves like
  the variable being unset, which is what that case tests); stopping
  after the first `LUAPP_PATH` entry fails only the multi-directory
  case.
- `new_project()` rewritten (see above) — every existing case in the
  file re-verified passing under the fix, not just the three new ones.
- `docs/language-spec.md`: `LUAPP_PATH` documented in the Modules
  section (with the exact env var usage), and the now-fixed "no stdlib
  search path" limitation removed.
- `.luapp-build/`'s missing `.gitignore` entry is still outstanding —
  this checkpoint's ZIP doesn't carry hidden files either, same as
  every part before it.

### Fixed (Part 24 checkpoint 6 — the ternary/IF-expression falsy-true-branch bug)
Finding 4 from Part 23's open findings. The language author's priority
was explicit going in: investigate the options, but correctness comes
first. `emit_ternary()`'s own comment already named the bug precisely
("this fails when true_val is false/nil — acceptable for Lua++") —
`cond and (a) or (b)` silently substitutes `b` whenever `a`'s *runtime
value* is falsy, even when `cond` is true, because Lua's `and`/`or`
short-circuit on values, not on which branch "won". `c ? false : 5`
gave `5`, not `false`. `IF cond THEN val ELSE val END` used as an
expression shares the exact same bug for free: the parser builds it as
a `NODE_TERNARY` directly (`p_primary()`), so both syntaxes go through
`emit_ternary()`. Checking the interpreter found this was a real
backend divergence, not just a language quirk: `eval_node()`'s
`NODE_TERNARY` case checks the condition's truthiness directly and
evaluates only the matching branch — it never had this bug.

Investigated three options before picking one, per this project's own
practice of comparing candidates on the same binary rather than
guessing:
1. **Always safe** — wrap every ternary as
   `(function() if (cond) then return (a) else return (b) end end)()`.
   Always correct (matches the interpreter exactly: exactly one branch
   ever executes), but pays a closure call for every ternary, including
   the overwhelming majority that were never buggy in the first place
   (`cond ? 1 : 0`, `cond ? "yes" : "no"`, etc.).
2. **Hoist a temp local + a real `if` before the enclosing statement**
   — correct and no closure-call cost, but this transpiler has no
   mechanism for a nested expression to insert statements *before* the
   one it's inside (checked: nothing like it exists anywhere in
   `transpiler2/`). Building one is real new architecture, not a
   ternary fix, so it wasn't attempted here.
3. **Hybrid (chosen)** — keep the fast `and`/`or` idiom only when the
   true-branch is provably never false/nil (a number, string, table
   literal, `new` expression, or literal `true` — anything else, since
   this transpiler doesn't do type inference, falls back to option 1's
   safe form). Correct in every case, at zero cost for the common,
   syntactically-obvious ones.

Measured cost of option 3 against the real codebase and a synthetic
worst case, not just asserted: dumping and diffing all 56 real
stdlib/example files found exactly 6 whose ternaries hit the slow path
at all (`graphics/renderer.lpp`, four files under `physics/`, and
`tools/profiler.lpp` — mostly field accesses like `self.bodyB.x` as a
true-branch, which can't be proven safe without knowing the field is
always a number). A synthetic hot-loop micro-benchmark (2,000,000
iterations, a function call in every true-branch — the worst realistic
case) ran in 4ms on the old idiom versus 85ms with the closure-call
fallback: roughly 21x slower in that specific case, but still ~42ns per
evaluation, meaning it would take hundreds of these per frame at 60fps
before it costs a noticeable fraction of a frame budget. Real
regression coverage below the "should be fine in practice" read of
that number, in case it's ever wrong for someone's actual workload.

### Added (Part 24 checkpoint 6 — tests, mutation-checked)
- Unit tests (`test_transpiler2.c`) 49 → 51: a `false`-literal
  true-branch now emits the safe `if`/`then`/`else` form (and never the
  buggy `and (false) or` text); a number-literal true-branch still
  emits the fast `and`/`or` form (explicit performance-regression
  guard, checked against this ternary's own emitted text rather than
  "no closures anywhere" — `compile_to_lua()`'s stdlib prelude has an
  unrelated IIFE of its own, an early draft of this test false-positived
  on that before narrowing the check).
- Golden cases 42 → 43: `43_ternary_falsy_true_branch_is_correct`
  covers a true condition with a falsy true-branch (both `?:` and
  `IF`/`ELSE` syntax), a false condition, and a safe literal branch
  together — verified identical on `--interp`.
- Mutation-checked: forcing the fast path unconditionally reproduces
  the original bug (caught by its unit test *and* independently by the
  new golden case); forcing the safe path unconditionally is caught by
  the performance-guard unit test.
- `docs/language-spec.md`: removed the now-fixed pitfall row.

### Fixed (Part 24 checkpoint 5 — cross-module class inheritance)
Finding 5 from Part 23's open findings (found while testing checkpoint
2's module isolation; documented then as a known limitation, not
attempted at the time). The language author asked for it to be
verified before starting, since the ROADMAP note guessed it was
"probably just widening what `p_extends` accepts to a dotted name, but
verify against the parser before assuming that" — and verifying found
that guess half right. The parser fix genuinely was that small:
`extends` only ever consumed one token after the keyword, so
`Class Sub extends mod.Class` grabbed `mod` into `sval2` and then choked
on the `.` trying to parse the class body (`expected expression
(got '.')`). Now it consumes a full dotted name.

But `sval2` (the parent name) turned out to feed three different
consumers in `emit_class.c`, and only checking each one against the
real code (not assuming the parser fix was the whole story) surfaced
that they don't all handle a cross-module name equally:
- The `setmetatable(Class, {__index = parent, ...})` call and the
  no-own-constructor delegation path (`Parent.new(...)`) both just emit
  `parent` as a Lua expression and let it resolve at runtime — a dotted
  name works here with no changes at all. This covers method dispatch,
  static members, and (via delegation) field defaults too, for any
  subclass that doesn't define its own constructor.
- The ancestor-chain walk that inlines field defaults into a
  subclass's *own* constructor looks the parent up in *this module's*
  symbol table (`sym_find_class`) — and since each module is
  transpiled in isolation (checkpoint 2), that lookup can never
  succeed for a name from another module, no matter how it's spelled.
  Previously-inherited field defaults would have silently stopped
  appearing. Fixed loud instead of silent, per this same part's own
  checkpoint 3 precedent: when the walk hits an unresolvable dotted
  name, it now warns (by default, not `--verbose`-gated) that the
  subclass's own constructor needs to set those fields itself, rather
  than leaving them silently `nil`.

Verified end-to-end against a real two-file project (not just unit
tests): method calls, static calls, and no-own-constructor field
defaults all inherit correctly across the module boundary with zero
compile-time cross-module knowledge; a subclass with its own
constructor gets the warning and, as documented, its cross-module
ancestor's fields stay unset unless the constructor sets them.

### Added (Part 24 checkpoint 5 — tests, mutation-checked)
- Parser tests 54 → 55: `extends mod.Class` stores the full dotted name
  in `sval2`.
- Unit tests (`test_transpiler2.c`) 48 → 49: a class extending a dotted
  name with its own constructor produces the cross-module warning
  (`error_list_has_errors` stays false — it still compiles).
- Integration tests (`run_modules.sh`) 25 → 27: a real two-file project
  where a subclass with no own constructor inherits method dispatch,
  static members, and field defaults from a cross-module parent; a
  second project where a subclass *with* its own constructor gets the
  warning (new `expect_ok_with_warning` helper: exit 0, exact stdout,
  and a required stderr substring, together).
- Mutation-checked: reverting the parser fix reproduces the original
  parse error exactly (caught immediately — the test harness's
  `parse_one` helper doesn't tolerate a parse error where none is
  expected); reverting the warning is caught by both its own unit test
  and independently by `run_modules.sh`'s case 8.
- `docs/language-spec.md`: replaced the "not supported" limitation with
  what actually works now and the one remaining, narrower caveat.

### Fixed (Part 24 checkpoint 4 — a `(` at line start no longer continues the previous expression)
Finding 3 from Part 23's open findings, approved by the language author
alongside the same "a newline ends the expression" principle already
used for the `)PRINT` fix (checkpoint 3's entry below; both were found
and left open together). Verified on the real binary first: `var s = f`
/ `(g)` / `PRINT s` parsed as `local s = f(g)` — a call whose argument
list happened to start on the next line — matching Lua 5.1's own
well-known ambiguity, except Lua 5.1 rejects it outright and Lua++
silently accepted it. `p_postfix()`'s `func call: name(...)` branch now
also requires the `(` to be on the same source line as whatever it's
being called on; when it isn't, the postfix loop falls through to its
trailing `break`, returning the base expression as-is and leaving `(g)`
for the statement parser to pick up as its own, separate statement — a
bare grouped expression, silently discarded the same way `("x")`
already is (golden test 41; checkpoint 3's `emit_stmt` default).

Measured cost: dumped and diffed every one of the 53 stdlib files plus
the 3 `examples/` files (56 real `.lpp` files, none of them test
fixtures) against a pre-fix build — 0 changed. Full regression sweep
after the change: 53/53 stdlib, 42/42 golden, 25/25 modules, 6/6 REPL,
54/54 unit (parser 52 → 54), ASan+UBSan clean.

### Added (Part 24 checkpoint 4 — tests, mutation-checked)
- Parser tests 52 → 54: a call whose `(` starts a new line now parses
  as two separate statements (the callee alone, then the parenthesized
  argument as its own bare-expression statement); an ordinary same-line
  call is unaffected (explicit regression guard).
- Mutation-checked: removing the same-line check reproduces the
  original merge-into-one-call bug (caught by the new "separate
  statements" test only, as expected); inverting the comparison
  (`!=` for `==`) breaks both new tests *and* a pre-existing ternary
  test that calls on both branches — confirming the mutation's blast
  radius extends well beyond this one fix, exactly because ordinary
  same-line calls are the overwhelmingly common case.
- `docs/language-spec.md`: removed the now-stale "a line that starts
  with `(`..." pitfall row, and added one for what a bare non-call
  expression statement actually does now that it's reachable on
  purpose (silently dropped, with a visible warning) rather than
  merged into a call by accident.

### Fixed (Part 24 checkpoint 3 — loud defaults: the transpiler's `default:` branches no longer fail silently)
Finding 1 from Part 23's ROADMAP note ("Follow-up found in Part 23 (not
done — needs a policy decision)"), picked up after checkpoint 2. Verified
on the real binary before touching anything: `main_luajit.c` printed
transpiler warnings only under `--verbose`, so `emit_expr()`'s and
`emit_stmt()`'s `default:` branches were effectively silent. The one real
instance still hitting this was `await x` — reserved, lexed, and already
a documented no-op stub on the tree-walk interpreter (`interpreter.c`:
`case NODE_AWAIT: return eval_node(it, env, n->left);`), but with no case
at all in transpiler2, so it hit `emit_expr()`'s default: a warning only
shown with `--verbose`, plus a literal `nil`. `var x = await f()`
silently compiled to `local x = nil` on the JIT backend while the
interpreter ran it correctly — a backend divergence, not just a silent
bug.

The language author approved the proposed fix (hard errors, warnings on
by default), with the exact trade-off the ROADMAP note flagged: doing it
naively would turn `await` from "silently wrong" into "won't build."
Fixed properly instead of naively: `NODE_AWAIT` got a real case in both
`emit_expr()` (unwraps to the inner expression, matching the
interpreter's stub exactly) and `emit_stmt()` (a bare `await f()`
statement reaches the *statement* dispatcher, not the expression one —
it had no case there either, and would have kept silently vanishing from
the output even after the expression-level fix alone). Only then did
`emit_expr()`'s default become a hard error (`ctx_error`, not
`ctx_warn`) for a genuinely unknown expression kind.

**Found while writing the regression test for the statement-level
default (verify-against-the-real-binary caught this before it shipped):**
hardening `emit_stmt()`'s default to a hard error the same way broke an
existing, intentional case — golden test 41's `("x")` line (a
parenthesized string literal used as a bare, deliberately-discarded
statement, part of checkpoint 2's `(expr)PRINT` fix). Lua has no valid
statement form for a bare discarded value, so dropping it is the only
correct compilation strategy for *any* non-call expression used as a
statement, not just this one — `emit_stmt()`'s default stays a warning,
not an error. It's still louder than before, though: with the
`--verbose` gate removed (below), that warning now shows by default,
where it used to be invisible even to someone looking for it (see
`41_postfix_print_same_line.expected`, updated to include it).

`main_luajit.c` no longer gates warning output behind `--verbose`
(`if (r.errors->warning_count > 0)`, unconditionally) — the other half
of "warnings on by default." Since both real gaps this uncovered
(`require`, `await`) are now fixed, `emit_stmt()`'s default above is
currently the only remaining `ctx_warn()` call site, so this mostly
future-proofs against the next one.

Verified: full regression sweep (53/53 stdlib, 48/48 unit, 42/42 golden,
6/6 REPL, 25/25 modules, ASan+UBSan clean) plus a JIT/interpreter
differential check on the new golden case — identical output on both
backends.

### Fixed (Part 24 checkpoint 3 — cmake build: a broken generator expression, found via a real `cmake --build` for the first time)
Not caught by anything run in this sandbox — `cmake` isn't installed here,
so `tests/CMakeLists.txt`'s registration has never actually been built
this way (see "Known gaps" in every part so far). The language author
ran `make` (the top-level `Makefile` wraps `cmake -S . -B build` +
`cmake --build build`) on a real device for the first time and hit:
```
error: no such file or directory: '$<0:-g3'
error: unsupported argument 'undefined>' to option '-fsanitize='
```
on every `.c.o` target. Root cause: `CMakeLists.txt`'s
`add_compile_options()` had
`$<$<CONFIG:Debug>:-g3 -O0 -fsanitize=address,undefined>` — one generator
expression packing three space-separated flags into a single value.
CMake splits its own function arguments on unquoted whitespace *before*
generator expressions are evaluated, so this was never one token: it was
already three by the time generation ran (`$<$<CONFIG:Debug>:-g3`,
`-O0`, `-fsanitize=address,undefined>`), each now a broken, unclosed
generator expression that fails to evaluate and gets passed to the
compiler as literal text instead. `add_link_options()`'s
`-fsanitize=address,undefined` has a comma but no space, so it was never
reachable by this build (the failure is at compile time, before
linking) — left as-is since it isn't provably broken, but not verified
either. Fixed by giving each flag its own single-flag generator
expression instead of combining them. **Not verified against a real
`cmake` build** (still not installed in this sandbox) — the fix follows
from how CMake's argument parsing is documented to work, not from
reproducing and re-running the failure; needs confirming on the
language author's device.

### Added (Part 24 checkpoint 3 — tests, mutation-checked)

- Unit tests (`test_transpiler2.c`) 44 → 48: `await` unwraps to its inner
  expression as a sub-expression and as a bare statement; a hand-built
  out-of-range `NodeType` (no real syntax reaches either default any
  more) proves the expression-level default is now a hard error and the
  statement-level default stays a warning that still compiles
  successfully. Golden cases 41 → 42:
  `42_await_evaluates_and_yields_inner_expr` exercises both `await` forms
  together with a call-counting side effect, confirming each `await`
  runs its inner call exactly once — verified identical on `--interp`.
  `41_postfix_print_same_line.expected` gained the new, now-visible
  warning line for its `("x")` case.
- Mutation-checked: reverting the expression-level `NODE_AWAIT` case
  reproduces the original nil-emission (and, since the statement-level
  case delegates to `emit_expr()`, breaks the bare-statement test too);
  reverting just the statement-level case breaks only that one test;
  reverting either default's severity (error vs. warning) is caught by
  its own unit test — and, for the statement-level default specifically,
  independently by golden test 41 as well (confirmed by re-running both
  after each mutation).

### Fixed (Part 24 — module isolation: two same-named top-level func/Enum declarations across modules no longer collide)
Finding 1 from Part 23's module-system hardening, picked up as the next
step after the ternary fix below. Verified on the real binary before
touching anything: two modules each defining a private `helper()`, with
an exported wrapper that calls it —

```lpp
-- moda.lpp                 -- modb.lpp
func helper()                func helper()
    return "A-helper"            return "B-helper"
end                           end
func runA()                  func runB()
    return helper()              return helper()
end                           end
```

`moda.runA()` returned `"B-helper"` — the later import's `helper` silently
won, because top-level `func` (and `Enum`) become ordinary Lua globals in
module mode. Writing the correctness matrix for this fix found two more
leaks not covered by that framing, since neither is a `func`/`Enum` at the
top level: a stray global write inside a module `func`, and a `func`
declared inside a top-level `IF` block. Both leak into `_G` the same way.

The two candidate fixes from Part 23's notes were prototyped behind a
`-DMODISO=n` compile-time switch (module-mode only; entry files and the
REPL are untouched either way) and benchmarked, per the working method,
before anything was decided:
- **(a) hoist** one `local a, b, c` line for every top-level `func`/`Enum`
  before the body. Fastest (up to 15% faster than today on call-heavy
  code), but doesn't touch the stray-global or nested-block leaks, and
  LuaJIT hard-caps a function at 200 locals / 60 upvalues (confirmed on
  this repo's own `libluajit.a`), so a module past 171 hoisted names, or
  with one function referencing more than 60 of them, fails to *load*
  with a misleading position (`main.lpp:517: function at line 516 has
  more than 60 upvalues` — the CLI applies the entry file's source map to
  a line from the generated module file, not the 2-line entry file it
  names).
- **(b) setfenv** — `setfenv(1, setmetatable({}, {__index = _G}))` right
  after the prelude, with the 24 built-ins a diagnostic scan (every
  environment read that misses, across all 53 stdlib files —
  `setmetatable`, `print`, `tostring`, `pairs`) pre-copied in to save the
  `__index` hop for them. No cap, and it closes the stray-global and
  nested-block leaks (a) doesn't. Costs nothing measurable once the
  built-ins are pre-copied, except on interpreter-only builds without the
  JIT, where an unlisted built-in still pays the hop (measured up to ~2x
  on a builtins-heavy loop with the raw, non-pre-copied version).

**Presented as options, per the working method** — the language author
asked for a third instead: a hybrid combining both, not a choice between
them. A Lua `local` always resolves before the environment is consulted,
so declaring the hoisted locals *and* calling `setfenv` in the same chunk
don't conflict. Shipped design: every module runs under its own
environment unconditionally (full isolation, no exceptions — closes the
stray-global and nested-block leaks in every module), and its top-level
`func`/`Enum` names *also* become true Lua locals whenever a
transpile-time check proves it safe. The check walks every
function-defining node in the module — top-level funcs, class methods,
statics, constructors, async funcs, inline closures, at any nesting depth
— for the most hoisted names any single one of them would need as
upvalues, counting through nested closures on purpose: Lua must thread a
name down as an upvalue of every enclosing function to reach an inner
closure that uses it, so that reference genuinely costs the outer
function a slot too. That matches LuaJIT's real upvalue-chaining behavior
(confirmed against the raw limits above, not assumed), so the count is
exact for the upvalues hoisting itself introduces — though it doesn't
model interaction with upvalues from unrelated closures already in a
function (not a live issue today: worst case across all 98 `.lpp` files
is 12 of the 60 available). "Safe" means ≤150 names (real cliff: 171) and
no function needing more than 50 of them (real cliff: 60) — both with
margin so ordinary prelude growth can't quietly erode them.

Verified this doesn't just avoid the load-time crash: at 200 top-level
funcs and at 80 mutually-called funcs (both over the caps above), values
still compute correctly and the module is still fully isolated from the
importer — it just runs at (b)'s speed for that one module instead of
(a)'s. No `.lpp` file in this codebase needs the fallback today (largest
real module, `math/vector.lpp`: 13 hoisted names, 1 max upvalue
reference). Five variants total were built behind the switch (today's
behavior, (a), (b), (b) with the built-ins pre-copied, and the shipped
hybrid) and benchmarked against each other, JIT on and off, on synthetic
hot loops and on `math/vector.lpp`'s real functions driven from an entry
loop: the hybrid tracks (a)'s call-heavy wins (up to 15% faster) and adds
no measurable cost from also running setfenv underneath.

### Added (Part 24 — module isolation: tests, mutation-checked)
- Unit tests (codegen-level, `test_transpiler2.c`) 40 → 44: setfenv runs
  for every module; top-level `func`/`Enum` names are hoisted as locals
  when safe; a `Class` is never part of the hoisted set (it's already
  `local`); a 200-func module (over the safety margin) gets no
  hoisted-locals line at all, only `setfenv`.
- Integration tests (`tests/integration/run_modules.sh`) 19 → 25: the
  `moda`/`modb` collision above; two modules with a same-named `Enum`
  keeping their own values; the stray-global leak; the nested-`IF`-func
  leak; a single 200-func module still computing correctly and staying
  isolated; two 200-func modules with a same-named helper staying
  isolated from each other.
- Mutation-checked against the pre-fix binary: all four unit tests and
  five of the six integration cases went red as expected. The sixth —
  two big modules, originally checked by calling `.helper()` on each
  directly — passed by accident: a module's export table captures a
  name's value at the *end* of that module's own load, before the next
  import can overwrite the global, so the old bug only shows up on a
  *later* call through a wrapper function, not at export time. Fixed by
  having both modules export a `useHelper()` wrapper instead, matching
  the shape of the first case; it then failed on the pre-fix binary as
  expected. All six pass on the fixed binary; the pre-existing 19 are
  unaffected either way.

### Fixed (Part 24 — the inline ternary, and a second, larger bug found while fixing it)
Both changes below are language-behavior decisions, so per the working
method they were put to the language author as options with evidence
first: the whitespace rule was prototyped in a scratch copy and run
against every suite before anything touched the real tree. Each bug was
reproduced against the real binary, and each fix has tests that were
mutation-checked (see "Added (Part 24)").

- **The inline ternary `cond ? a : b` no longer misparses when a branch is
  followed by `: name`.** `p_postfix` read `x : name` as the method call
  `x:name`, so any ternary whose else-branch started with a name was a
  parse error. Fix: a `:` is a method-call separator only when it
  **touches the name that follows it** (`obj:name`); a `:` followed by
  whitespace — a space or a newline — is the ternary's else-separator.
  The lexer now stamps every token with `space_before` (set by a space,
  a newline or a comment) and the parser reads it in exactly one place.
  Whitespace *before* the `:` is deliberately still allowed: the
  roadmap's first wording ("must touch both neighbours") would have
  broken one-call-per-line chains (`obj` / `:a()` / `:b()` on separate
  lines), which parse today. Golden 37 pins this; putting the stricter
  rule back turns exactly that test (and one parser test) red.
  Every form in Part 23's matrix works now (`c ? a : b`, `c ? o.x : o.y`,
  `c ? a + 1 : b - 1`, `c ? 0 : b`, `c ? f(1) : g(2)`), and so do forms
  the matrix didn't cover: **chained ternaries** (`n >= 90 ? "A" :
  n >= 80 ? "B" : "F"` failed whatever the first branch was, because the
  else-branch starts with a name), method calls in either branch, and a
  ternary split over several lines.
  The cost, measured rather than guessed: across all 84 `.lpp` files
  (stdlib, tests, examples) 4,047 of 4,047 method-call colons touch their
  name and 14 of 14 ternary colons are written ` : `, so nothing in the
  repository changed behavior. Stated plainly for everyone else: (1) a
  method call written with a space after its colon (`k : get()`,
  `k: get()`) used to work and is now a parse error — with a message that
  says why; (2) `c ? a :b` is not a ternary (write `c ? a : b`), and
  `c ? a:b` is ambiguous by construction and gets its own error.
- **`("str")PRINT` swallowed any grouped expression followed by a PRINT
  line — not only inside ternaries.** Found by bisecting the Part 23
  note that `c ? (a) : (b)` "silently drops the next statement": that
  was never the ternary. The undocumented postfix-print syntax in
  `p_primary()` fired for any `)` followed by a PRINT token, even on the
  next line, so `var hyp = (a*a + b*b)` / `PRINT hyp` compiled to
  `local hyp = nil` and printed nothing, and `print(hyp)` after it
  produced the invalid Lua `nil(hyp)`. Fix (the author's choice): keep
  the syntax, but only when PRINT is on the same line as the `)`.
  `("hi")PRINT`, `("hi") PRINT` and `(1 + 2)PRINT` work as before. A free
  improvement: a missing `DO` after a parenthesised loop condition now
  reports `expected 'do' (got 'PRINT')` at the right token instead of
  blaming the first token of the loop body.
- **Two new diagnostics, because a whitespace-sensitive rule needs
  messages that explain it.** A stray `:` now says that a method call has
  no space after its colon; a method name with no `(` after it says that a
  ternary's `:` needs a space, and is reported at the name (before, it
  blamed the first token of the *next statement*).

### Added (Part 24 — tests for all of the above, mutation-checked)
- Lexer tests 16 → 20 (`space_before`: touching tokens, a space on either
  side, newline and comment, survives `lexer_peek`); parser tests 36 → 52
  (one per operand form in Part 23's matrix, plus chains, method calls in
  both branches, multi-line, leading-colon chains, both diagnostics and
  the `(expr)PRINT` cases); golden cases 27 → 41 (28–41, one per operand
  form; 36 and 37 are regression pins and also pass on the old binary —
  against the pre-fix binary the other 12 fail).
- Mutation results (each bug re-introduced into a scratch copy and
  everything rebuilt): old ternary bug → goldens 28–31, 33–35, 38 and 9
  parser tests red; the roadmap's stricter rule → *only* golden 37 and
  `parser_method_call_colon_may_start_a_line` red; old PRINT bug →
  goldens 32, 40, 41 and 3 parser tests; lexer never sets the flag → the
  ternary tests plus 3 lexer tests; lexer forgets newlines/comments →
  golden 34, 1 lexer test and `parser_ternary_may_span_lines`; either
  diagnostic removed → its golden and its parser test. One gap, stated
  plainly: if `lexer_peek()` dropped the flag, only
  `lexer_space_before_survives_peek` would notice — the parser never
  calls `lexer_peek()`, so nothing user-visible depends on it today.
- Differential test: all 14 new golden programs give identical output on
  the transpiler2/LuaJIT backend and on `--interp`.

### Corrections to earlier notes (Part 24)
- Part 23 recorded `c ? (a) : (b)` "silently drops the next statement" as
  a ternary failure mode. It isn't one: the `:` there is followed by `(`,
  which was never read as a method call. It was the `(expr)PRINT` bug
  above, and only the PRINT change fixes it (a whitespace rule alone does
  not — verified on a build with the rule and without the PRINT change).
- The recorded workaround `IF c THEN a ELSE b END` is a parse-level
  workaround only: the block form lowers to the same `c and a or b`, so it
  shares the falsy-true-branch trap (`IF c THEN false ELSE 5 END` gives
  `5`). Only a full IF *statement* avoids it, as the spec already said.

### Known gaps after Part 24 (tracked, not forgotten)

- **Per-platform LuaJIT libraries: the machinery exists (checkpoints 8-9),
  only `linux-x86_64` is built.** `luajit/lib/<platform>/` holds one static
  library per platform and `make` selects or builds the right one, but
  ARM, Android and macOS libraries have never been produced — this
  sandbox can't — and none of the paths that would produce them (a
  Termux/native first run, the macOS defaults, the documented cross
  recipes, `check-arch.sh` on a real ARM/macOS toolchain) has run. Natural
  next steps: the language author's first `make` on the phone (which
  builds and installs `android-aarch64`, to be committed afterwards), and
  a CI matrix on native runners (ROADMAP Phase 6). Driving CMake directly
  skips the selection (`make luajit` first). Separately: the vendored
  LuaJIT (2.1.1774638290) is two months older than the library that
  shipped before (2.1.1780076327); headers are identical, and updating is
  the procedure in `luajit/lib/README.md`.
- ✅ **[Fixed in Part 24 checkpoint 4]** ~~A `(` that starts a line is
  read as a call on the previous expression.~~ Lua's own ambiguity — but
  Lua 5.1 rejects it and Lua++ accepted it silently. Verified: `var s =
  f` / `(g)` / `PRINT s` compiled to `local s = f(g)`. Now a newline
  ends the expression there, same principle as the `)PRINT` fix; see
  checkpoint 4's entry above.
- ✅ **[Fixed in Part 24 checkpoint 6]** ~~The falsy-true-branch
  lowering (`cond and a or b`) is shared by both ternary forms; `c ?
  false : 5` gives `5`.~~ Fixed with a hybrid (fast idiom only when the
  true-branch is provably never false/nil, a real `if`/`then`/`else`
  otherwise) — see checkpoint 6's entry above for the measured cost.
- ✅ **[Fixed in Part 24 checkpoint 7]** ~~Still open from Part 23,
  unchanged: no stdlib search path.~~ `LUAPP_PATH` — see checkpoint 7's
  entry above.
- **New, found while fixing checkpoint 3's loud-defaults gap (corrected
  after re-checking against the real binary — the first write-up used a
  ternary example that turned out to be a parse error):** some
  side-effecting expression *statements* are dropped by the JIT backend
  but evaluated by the interpreter. The parser accepts any
  `p_postfix()`-level expression as a bare statement; `emit_stmt()` only
  has cases for calls, `new`, `super(...)` and `await`, so everything
  else reaches its `default:` — a warning (visible by default since
  checkpoint 3) and no code. Verified, JIT vs. `--interp`, with a
  counter each function bumps:
  - `5 |> double` and `a() |> double` (pipeline statements): JIT drops
    the whole statement — including the `a()` call inside it; the
    interpreter runs it. **Real side-effect loss, JIT only.**
  - `x ?? a()` with `x` nil: JIT drops it; the interpreter calls
    `a()`. **Same.** (With `x` set, neither calls `a()` — no difference.)
  - Bare name / literal / field / `x?.y`: dropped with a warning on the
    JIT; the interpreter evaluates them, but with no observable effect,
    so nothing is lost in practice.
  - `c ? a() : b()` as a statement is **not** in this list: it's a parse
    error on both backends (`expected expression (got '?')`).
  - `(a())` (a grouped call) works on both; it's a call node.
  Not fixed this part: the default could instead emit the expression
  into a discard so side effects still run, but that changes what the
  transpiler emits for an existing pattern — the language author's
  call, same as checkpoint 3 itself needed. **If it is done, the discard
  must be block-scoped — `do local _ = (expr) end`, not a bare `local _
  = (expr)`:** verified against the real binary, 250 same-scope `local _
  = 1` statements fail to load (`main function has more than 200 local
  variables`; it trips at line 172 because the stdlib prelude already
  holds some of the 200 slots), while 250 `do ... end`-wrapped ones run
  fine. A bare version would trade a dropped statement for the same
  200-locals cliff module isolation had to design around. (A narrower
  alternative: give pipeline statements their own case — a pipeline
  lowers to a plain call, which is a valid Lua statement — and leave
  `??` and the pure forms to the warning.)
- **Found while testing module isolation:** ✅ **[cross-module
  inheritance fixed in Part 24 checkpoint 5]** ~~`Class Sub extends
  mod.Class` is a parse error (`expected expression (got '.')`).~~
  Still open, unrelated and pre-existing: `examples/player_class.lpp`
  and `examples/simple_game.lpp` fail as plain entry files (`attempt to
  index local 'self' (a string value)` / `... 'enemy' (a nil value)`);
  no suite runs `examples/`.
- The module-isolation safety check's one stated limit (doesn't model a
  function's upvalues from sources unrelated to hoisting) is unexercised
  by any test — today's codebase can't reach it (see the Fixed entry
  above).
- CMake: first run for real by the language author on a Termux/Android
  device, which found a broken generator expression (fixed above,
  checkpoint 3 — cmake build) — **that fix is still unconfirmed**:
  `cmake` isn't installed in this sandbox, so it's reasoned from how
  CMake parses arguments, not re-run. `tests/CMakeLists.txt`'s test
  registration specifically still hasn't been exercised at all (the
  build failed at compile time, before reaching it). Hidden files
  (`.gitignore`, `.github/`) were not in the ZIP, so nothing about
  them could be checked or edited.

### Fixed (Part 23 — bugs found by writing the module system's first real tests)
Nothing here was guesswork: each bug was reproduced against the real
binary first, and each fix has a test that was confirmed to fail
without it.

- **`require("ffi")` / `import "bit"` — LuaJIT built-ins, plain `.lua`
  files and C modules — hard-failed at build time.** Part 22's
  `depwalk` treated "no `<name>.lpp` in the project" as fatal
  (`Module Error: cannot find module 'ffi' (looked for ./ffi.lpp)`,
  exit 1 — even for `--dump`). But anything that isn't a Lua++ project
  file is Lua's own `require()`'s job at run time, and the module
  system had made every one of those unusable. Now a name with no
  matching `.lpp` is skipped by depwalk and resolved (or not) by Lua at
  run time; a name that resolves nowhere still fails, with Lua's
  standard `module 'x' not found` message listing every path searched.
  The trade-off, stated plainly: a typo'd module name is now a
  *run-time* error rather than a build-time one.
- **`require("x")` used as an expression silently compiled to `nil`.**
  `NODE_REQUIRE` had no case in `emit_expr()`'s dispatcher, so
  `var ffi = require("ffi")` fell into `default:` and became
  `local ffi = nil` (plus a warning nobody sees — see the correction
  below). This pre-dates Part 22: the statement forms always worked,
  the expression form never did. Added `emit_require_expr()`.
- **`import "sub/mod"` generated `local sub/mod = require(...)` — not
  Lua** (the documented Known limitation). `emit_import()` derived the
  last path component and then threw it away: an unconditional
  `if (node->sval[0]) localname = node->sval;`, commented "explicit
  alias", overwrote it — but the parser has no alias syntax, `sval` IS
  the module string. Now binds the last component (`mod`), sanitised
  into a valid identifier (`my-lib` -> `my_lib`; a leading digit gets a
  `_` prefix; bytes >= 0x80 are kept, since LuaJIT allows UTF-8 in
  identifiers).
- **Dotted module names now mean what they mean in Lua.**
  `import "sub.mod"` made depwalk look for a file literally named
  `sub.mod.lpp`, but Lua's `require` treats `.` as a directory
  separator — so even a successfully built `sub.mod.lua` could never
  be found at run time. `.` and `/` now both separate path segments:
  `"sub.mod"` and `"sub/mod"` are the same module, `sub/mod.lpp`.
- **A `..` in a module name made depwalk overwrite the user's own
  file (data loss).** `import "../x"` read `<entry-dir>/../x.lpp` and
  wrote `<entry-dir>/.luapp-build/../x.lua` — i.e. `<entry-dir>/x.lua`.
  Reproduced by putting a hand-written `x.lua` next to the entry file
  and watching it get replaced by generated code. Module names are now
  validated — every segment non-empty, no `\` — which rejects `..`,
  absolute paths and `a//b` up front with
  `Module Error: <file>:<line>: invalid module name '...'`, so a name
  can never reach outside the project root or `.luapp-build/`.
- Smaller depwalk changes made in passing: `.luapp-build/` is created
  only when something is actually built (a project that only requires
  built-ins no longer gets an empty stray directory); a syntax error in
  a module now says which module file it is in; an unreadable module
  file is a distinct "cannot read" error instead of "cannot find".

### Added (Part 23 — regression coverage for every Part 22 fix, and the module system's first tests)
Closes the Part 22 "no regression tests yet" gap. Every test below was
**mutation-checked**: the bug was re-introduced into a scratch copy of
the source and the test confirmed to go red. A test that can't fail
proves nothing — and doing this is what showed which layer really
guards which bug:
- The unary and binary use-after-frees also fail the deterministic
  position tests (glibc clobbers the freed token's fields), but the
  **ternary use-after-free passes all 36 parser tests in a normal build**
  and is caught *only* by the sanitizer sweep.
- Parser unit tests, 26 -> 36: `var`/`const` at end of input is a parse
  error (3 cases) and `<EOF>` is never taken as a name; soft keywords
  `once` and `default` remain valid variable names (this guards the
  over-strict first fix that regressed stdlib 53 -> 45); unary and
  binary nodes sit at the *operator's* position, checked across a line
  break; a ternary parses with 3 sub-expressions of token churn.
- Transpiler unit tests, 29 -> 40: the `emit_var_decl` empty-name
  fallback (hand-built AST — the parser can no longer produce one);
  the `__MAIN__` preamble; the module-mode export table for
  func/var/const/class/enum, incl. the mangled-vs-raw name rule
  (`const function = 3` -> `["function"] = _kw_function`); the import
  local-name rules; expression-position `require`.
- New `tests/unit/interpreter/test_interpreter.c` (2 tests): the
  `eval_node()` unhandled-kind error, with a control that a normal
  program doesn't trip it. Kept out of the `unit/test_*.c` glob because
  that loop links only the frontend + transpiler2 libraries and the
  interpreter is an optional CMake target.
- New `tests/integration/run_modules.sh` — 19 end-to-end cases on real
  multi-file projects in temp dirs: round trip, 3-level chain, every
  export kind, `__MAIN__` both ways, real stdlib `quaternion.lpp`
  silent-when-imported / verbose-when-run, load-once, nested and dotted
  names, `ffi`/`bit`/plain-`.lua`, missing module, import cycle (must
  terminate), syntax error in a module, and the `..` / absolute /
  empty-segment rejections (asserting the user's `x.lua` is untouched).
- New `tests/integration/run_sanitizers.sh` — builds `lua++` and every
  unit binary with `-fsanitize=address,undefined`, all findings fatal
  (`-fno-sanitize-recover=all`: by default UBSan prints and exits 0),
  runs every suite against them, and routes reports to a log directory
  it checks at the end. Globs the sources so it can't rot. Clean on the
  current tree in ~7s; verified to fail — with ASan naming the exact
  function and line — on each of the three original use-after-free
  orderings.
- `tests/CMakeLists.txt`: registers `test_interpreter`, `module_checks`,
  and an opt-in `sanitizer_sweep` (`-DLUAPP_TEST_SANITIZERS=ON`).
  **Not exercised** — `cmake` isn't installed in the environment this
  part ran in (same as every earlier part); the wiring was checked by
  reading, and every script and binary was run directly.
- `docs/language-spec.md`: new **Modules** section; the stale
  `import "path"` limitation replaced by the real ones; ternary
  pitfall added.

### Corrections to earlier notes (Part 23)
- Part 22's `-Wswitch-enum` audit said dispatchers with a `default:`
  "already report unknown node kinds loudly via `ctx_warn`". Only true
  with `--verbose`: `main_luajit.c` prints transpiler warnings only
  when `vm->verbose` is set. In a normal run `emit_expr()`'s and
  `emit_stmt()`'s `default:` record a warning nobody sees and emit
  `nil` / nothing — the same silent-miscompile class as the
  `eval_node()` bug Part 22 fixed. Instances: `require(...)` in an
  expression (fixed above) and `await x` (unimplemented, Phase 3).
  Not changed: making them errors turns "silently wrong" into "won't
  build" for any program using an unimplemented construct, which is a
  policy call.
- Part 22's ternary use-after-free fix, as shipped, builds the node
  from `p->cur` *after* advancing past `?` — memory-safe, but the
  node's position is the first token of the true-branch, not the `?`
  (unlike `p_unary`/`p_binary`, which use the operator's own token).
  Harmless today; left alone, and deliberately not pinned by a test.

### Known gaps after Part 23 (tracked, not forgotten — none fixed this part; each needs a design decision)
- **[Fixed in Part 24 — see above. The `c ? (a) : (b)` claim below was
  wrong; see "Corrections".] The inline ternary `cond ? a : b` misparses
  when the false-branch starts with an identifier.** `p_postfix` reads `x : name` as a method
  call. Verified matrix (c = true): OK for `c ? 1 : 2`,
  `c ? "y" : "n"`, `c ? a : 0`, `c ? a : -1`, `c ? a : nil`,
  `c ? a : {}`, `c ? a : not c`; `Parse Error: expected '('` for
  `c ? a : b`, `c ? o.x : o.y`, `c ? a + 1 : b - 1`, `c ? 0 : b`;
  `expected ':'` for `c ? f(1) : g(2)`; and `c ? (a) : (b)`
  **compiles to `(c and (a) or (nil))` and silently drops the next
  statement**. The stdlib and the spec's own example only use forms
  that happen to work. Workaround: `IF c THEN a ELSE b END`. Options
  and a recommendation: `ROADMAP_TO_V2.md`, Phase 3.
- **Imported modules aren't isolated.** Top-level `func`/`Class`/`Enum`
  become Lua globals (only `var`/`const` are local): private helpers
  leak, and same-named helpers in two modules overwrite each other —
  including for calls made *inside* the earlier module. Verified: with
  a private `helper()` in each of two modules, `moda.runA()` returned
  `"B-helper"`. Options (hoisted locals vs. a module environment
  table) and their trade-offs: `ROADMAP_TO_V2.md`, Phase 2.
- Transpiler warnings are only shown with `--verbose` (see the
  correction above).
- No stdlib search path; the other 30 stdlib files still run
  unconditionally if imported; `.luapp-build/` isn't gitignored (hidden
  files weren't in the ZIP, so it couldn't be checked); depwalk stops
  silently at 512 modules (verified: 520 -> 512 built; unreachable from
  a single file since LuaJIT's 200-locals limit trips first).

### Fixed (Part 22 — compiler hardening: real bugs found by finally running the checks that were already configured)
Phase 1 of `ROADMAP_TO_V2.md`: nothing here was guesswork — every fix
below started from reproducing the bug against the real binary first.

- **`emit_var_decl()`'s empty-name fallback was permanently dead
  code, and there turned out to be a real bug underneath it.**
  `node->sval` is a fixed `char[512]`, not a pointer, so
  `node->sval ? node->sval : "_"` is a compile-time-constant-true
  comparison (`-Waddress`) — the `"_"` branch could never run.
  Fixed to `node->sval[0] ? node->sval : "_"`, matching the identical,
  already-correct idiom used elsewhere for this same field in
  `emit_class.c`. While reproducing the dead branch to confirm it was
  truly unreachable, found the real issue it was masking: `p_stmt_var()`
  never checked that the token after `var`/`const` was actually a
  name — a source file ending in a bare `var` (no name, e.g. a
  truncated file) let the parser consume the lexer's `"<EOF>"`
  placeholder token as the identifier, producing invalid Lua
  (`local <EOF>`) with no error anywhere. First fix attempt (require
  strict `TK_NAME`) was itself wrong — regression sweep caught it
  immediately (stdlib 53→45, breaking `event_system.lpp` and 7
  others), because this parser deliberately lets soft keywords like
  `on` act as identifiers elsewhere (`p_paramlist` does the same).
  Corrected to reuse the existing `p_at_end()` guard instead, which
  only rejects true end-of-input. Now produces a proper
  `Parse Error: expected variable name (got '<EOF>')`.
- **`-Wswitch-enum` audit (14 `switch` sites across
  lexer/parser/transpiler2/interpreter, checked individually, not
  assumed):** 13 have correct, intentional defaults (selective
  scan/optimizer passes that recurse into every child regardless of
  the switch, or dispatchers that already report unknown node kinds
  loudly via `ctx_warn`). One did not: the tree-walk interpreter's
  `eval_node()` returned `nil` silently for any unhandled expression
  `NodeType` — the same class of gap `NODE_GOTO`/`NODE_LABEL` fell
  into pre-Part-20, just not yet triggered by any current test. Fixed
  to report via `interp_error()`, matching the file's own convention
  (`Error on Line %d: ...`, surfaced through the existing
  `interp_has_error`/`interp_get_error` path both CLI entry points
  already check.
- **Three heap-use-after-free bugs in the parser, found by finally
  running `-fsanitize=address,undefined` against the full test suite
  (part of the compiler's own configured-but-never-run hardening).**
  `p_advance()` frees the token it moves away from. `p_unary()`,
  `p_binary()`, and the ternary branch of `p_expr()` each captured
  `p->cur` into a local, called `p_advance()`, and only *then* passed
  that now-freed pointer to `nd()` — which immediately dereferences it
  to read `->line`/`->col`. Silent under a normal allocator (freed
  memory usually isn't overwritten fast enough to notice), so this
  produced occasionally-wrong diagnostic/source-map positions with no
  test able to catch it (golden tests only check final output). The
  ternary case was the worst of the three: three full sub-expressions
  parsed (many token alloc/frees) between the free and the read.
  Fixed all three by building the node from the token *before*
  advancing, matching the order `p_primary()` already used correctly
  throughout; each site now has an inline comment explaining why the
  order matters, so it doesn't regress the next time someone
  "simplifies" it. After the fix: full suite (53 stdlib, 27 golden, 6
  REPL, all 4 unit binaries) is clean under ASan+UBSan with
  `detect_leaks=0`. (Leaks: this CLI never frees the AST, relying on
  process exit — normal for a transpile-and-exit tool, but worth
  revisiting if the parser is ever reused inside a long-running
  process, e.g. a future LSP per `ROADMAP_TO_V2.md` Phase 5.)
- Also cleaned up while `-Wall -Wextra` was on: a doc comment's
  literal `/*` read as a nested-comment start (`-Wcomment`), and two
  genuinely-unused parameters (`scope_temp_name` — currently
  dead/uncalled code kept for its declared header API; `emit_super`).

### Removed (Part 22 — legacy `src/transpiler/`, the pre-`transpiler2` code generator)
`docs/architecture.md` already documented this directory as
"first-generation... kept for historical reference only," but it was
never actually referenced by `CMakeLists.txt` or any other source
file (confirmed via a repo-wide grep before deleting) — 1,671 lines of
genuinely dead code. Deleted `src/transpiler/transpiler.c` and `.h`;
removed the now-stale paragraph from `docs/architecture.md`; also
found and fixed a second stale reference the same search missed the
first pass — `main_luajit.c`'s own header comment still described the
old one-file pipeline and a build command that hasn't worked since
`transpiler2` existed. Full regression re-run clean after each step.

### Added (Part 22 — module system: `import`/`require` now actually does something)
Phase 2 of `ROADMAP_TO_V2.md`. Previously: `import "x"` correctly
generated `local x = require("x")` (verified — the codegen was never
wrong), but nothing ever produced an `x.lua` for `require` to find, so
every multi-file program failed at runtime. Three pieces, each
verified against real LuaJIT (a standalone harness first, then the
real `lua++` CLI end-to-end), not just read over:

- **`emit_module()` module-mode export table.** When
  `TranspileOpts.module_mode` is set (previously declared but never
  read anywhere), every top-level `func`/`class`/`enum`/`var`/`const`
  is collected — from `root->body`, not `root` itself; `root` is the
  single `NODE_BLOCK` wrapper `p_block()` returns, a first attempt at
  this walked the wrong level and silently collected nothing — into a
  `return {["name"] = value, ...}` emitted at the end. Bracket-string
  keys throughout so a name that happens to collide with a Lua
  keyword is safe on both sides. The value reference matches
  whichever identifier each kind is *actually* declared under:
  `scope_mangle(name)` for `var`/`const` (which `emit_var_decl()`
  mangles) but the raw name for `func`/`class`/`enum` (which their
  emitters do not mangle) — using the wrong one for either would
  silently reference an undeclared Lua local.
- **`__MAIN__`**, emitted in every compiled file as
  `local __MAIN__ = (select('#', ...) == 0)`. This CLI calls the
  entry file's chunk with zero arguments; Lua/LuaJIT's default
  `require()` loader always calls a loaded chunk with at least the
  module name as its first vararg. That existing difference is
  sufficient — no new global, no C-driver changes, no save/restore
  logic needed. Verified directly (not just "should work"): the same
  compiled file prints `__MAIN__ = true` via `dofile()` and `= false`
  via `require()`.
- **`src/depwalk.c`/`.h`**, a new recursive dependency walker. Walks
  the entry file's AST (and every discovered dependency's, in turn)
  for `NODE_IMPORT`/`NODE_REQUIRE`, resolves each **relative to the
  entry file's own directory** — deliberately a single project root
  rather than per-importing-file, since `package.path` has no notion
  of "the calling file's directory" and per-file relative resolution
  would make the same module string mean different files depending on
  who imports it — transpiles each exactly once (`module_mode=true`)
  into `<entry-dir>/.luapp-build/<modname>.lua` (mirroring any `/` in
  the module name as real subdirectories, so plain
  `package.path .. ";DIR/?.lua"` finds it with no custom searcher),
  and extends `package.path` before the entry file runs. Verified with
  a real 2-file project (exports + values round-trip through
  `require()`) and a 3-file transitive chain (A imports B imports C).
- **The 23 stdlib files with real `assert()`-based self-tests**
  (`run_libraries.sh` already documented which 23, out of 53, actually
  have them) had their trailing bare self-test call wrapped:
  `xyz_run_tests()` → `if __MAIN__ then xyz_run_tests() end`. Each
  file's exact existing trailing call was checked programmatically
  before rewriting it (not assumed uniform — it isn't: some use
  `_run_tests()`, some `_test()`), so nothing was rewritten blind.
  Verified with a real stdlib file end-to-end: `quaternion.lpp` run
  directly still prints its full pass/fail suite; `import "quaternion"`
  from another file is now completely silent. The other 30 stdlib
  files (no real `assert()` checks — `run_libraries.sh`'s own comment
  is explicit that "PASS" for them only ever meant "didn't crash")
  were deliberately left alone: their trailing structure isn't
  uniform (some have no single guardable call at all; at least one,
  `vector.lpp`, runs checks inline at the top level throughout the
  file rather than from one callable function), and a scripted rewrite
  there would be a guess, not a verified fix.
- Full regression suite (53 stdlib / 27 golden / 6 REPL / benchmark)
  re-run clean after every step above, including the final one.

### Known gaps after Part 22 (tracked, not forgotten)
- **[closed in Part 23]** No unit/golden regression tests added yet for the "Fixed" items
  above (the 2 parser bugs, the 3 UAF fixes, the `eval_node` default) —
  each was verified manually against the real binary, but doesn't yet
  have a standing test guarding against it coming back.
- The 30 stdlib files without real self-tests still print/run
  unconditionally if ever `require()`'d (see above).
- Module resolution is single-root (entry file's directory) only —
  no stdlib search path yet, so `import`ing the shipped `src/libraries/`
  stdlib from an arbitrary project directory isn't wired up (only
  same-directory-tree project files are resolved right now).

### Added (Part 21 — real compiler feature: `Enum` declarations)
Unlike everything else in this part (all `.lpp` standard-library
files, which exercise the compiler but don't change it), this is new
capability added to the compiler itself — `lexer.c` already reserved
the `enum` keyword and `parser.h` already had a `NODE_ENUM` slot in
the AST's `NodeType` enum, but nothing had ever actually wired either
one up: writing `Enum Direction ... end` in real `.lpp` source
produced a hard parse error (`expected expression (got 'Enum')`)
before this. Investigated and closed end-to-end:

- **`src/parser/parser.c`**: added `p_enum_body()`/`p_stmt_enum()` and
  wired `TK_ENUM` into the main statement dispatcher. Members are
  represented as `NODE_VAR_DECL` (name + optional value expression) —
  deliberately the exact same AST shape class field defaults already
  use, so no new node-shape handling was needed on the codegen side.
- **`src/transpiler2/emitters/emit_class.c`**: added `emit_enum_def()`
  (the production codegen path — this is what real `.lpp` programs
  actually go through). Emits `EnumName.MEMBER = value` assignments
  plus a `EnumName._names[value] = "MEMBER"` reverse-lookup table and
  a `EnumName.nameOf(value)` helper function. Auto-increment starts at
  **1**, never 0 (an integer table key of 0 crashes this project's
  runtime — see the constraints list in `HANDOFF_PROMPT.md`), and
  resumes from an explicit value + 1 for later un-valued members;
  verified with a mixed auto/explicit/resume-after-explicit test case
  (`OK, CREATED, NOT_FOUND=404, SERVER_ERROR` → `1, 2, 404, 405`).
- **`src/interpreter/interpreter.c`**: added equivalent `NODE_ENUM`
  handling to the tree-walk debug backend (`--interp`) too, rather
  than leaving it as a silent gap the way `NODE_GOTO`/`NODE_LABEL`
  used to be in the transpiler before Part 20 — deliberately narrower
  in scope than the transpiler2 version (no synthesized `nameOf()`
  method; direct `_names[value]` indexing covers the same need without
  adding interpreter-internal native-function machinery), and clearly
  documented as such rather than silently incomplete.
  - **Caught a real off-by-one bug via differential testing between
    the two backends** — comparing transpiler2's and the
    interpreter's output on the same enum program is exactly the
    "two independent implementations as a free correctness oracle"
    technique this part's compiler-hardening research surfaced, and
    it worked on the very first try: `table_set_idx()` takes a
    **0-based** index (matching `NODE_INDEX`'s read path, which does
    `idx = key - 1` to implement Lua++'s 1-based indexing), but the
    first implementation passed the enum's own 1-based value directly
    — every `_names[N]` entry landed one slot off from where
    `Direction._names[1]` etc. would actually look for it. Fixed by
    subtracting 1 at the write site to match the read path's
    convention.
- Verified against the real binary throughout (not just "should
  work"): basic auto-increment, explicit values, mixed
  auto-then-explicit-then-resume, `nameOf()` reverse lookup,
  enum-valued comparisons (`if code == HttpStatus.OK`), and forward
  reference from a class defined before its enum. Added regression
  coverage at every layer: a parser unit test (AST shape), a
  transpiler2 codegen unit test (generated-Lua-text assertions for
  the auto-increment/resume case), and golden test case
  `27_enum_declaration` (full auto+explicit+nameOf+comparison
  end-to-end run). Confirmed via `-Wswitch-enum` that `NODE_ENUM` no
  longer appears in `emit_stmt.c`'s unhandled-enum-value list.
- Documented in `docs/language-spec.md`'s new "Enums" section
  (syntax, auto-increment/resume semantics, the literal-value
  limitation for resume-tracking, and that enums are plain tables
  under the hood so ordinary comparisons/table-key usage just works).

### Added (Part 21 — standard library expansion begins)
- **`utils/validation.lpp`** (432 lines, `SchemaField` + `Schema` +
  `Validator`, 35 embedded `assert()` self-checks, all passing — no
  bugs found on the first real test run): a data validation/schema
  system for checking save data, network payloads, or plain user
  input before trusting it.
  - `Schema:field(name)` returns a `SchemaField` for fluent chaining
    (`:ofType()`, `:range()`, `:length()`, `:oneOf()`, `:custom()`,
    `:optional()`), and `:validate(data)` collects EVERY failing
    field's errors in one pass rather than stopping at the first —
    verified by a dedicated test with two simultaneously-invalid
    fields — which is what a form or config-file validator actually
    wants (show the user every problem at once, not one per submit
    attempt).
  - Deliberately not a full JSON-Schema clone: no nested sub-schemas,
    no regex (this project's string surface has none), just the
    field-level rules that cover most real validation needs.
  - `Validator`: reusable predicate helpers (`isNonEmptyString`,
    `isPositiveNumber`, `isNonNegativeNumber`, a pragmatic non-regex
    `looksLikeEmail`) for direct use inside a field's `:custom()`.
- **`ai/perception.lpp`** (523 lines, `VisionSensor` + `HearingSensor`
  + `PerceptionMemory` + `AlertnessTracker` + `PerceptionSystem`, 34
  embedded `assert()` self-checks, all passing — including precise
  field-of-view-boundary trigonometry tests, correct on the first real
  test run): an NPC perception system — what actually feeds an
  FSM/behavior-tree/utility-AI brain the "can I see/hear the target
  right now" facts those decision systems reason over.
  - `VisionSensor`: range + field-of-view cone visibility, checked by
    comparing the *cosine* of the angle between facing direction and
    target direction against `cos(halfFov)` rather than computing
    angles directly — both the standard faster technique real game
    engines use for FOV checks, and a deliberate way to avoid needing
    `atan2`/`acos`, neither of which is on this project's available
    math surface (the same constraint `quaternion.lpp` worked around
    with its own fast-approximation functions; this file sidesteps
    needing them at all instead). Line-of-sight obstruction is an
    injected callback rather than internal raycasting, keeping the
    file self-contained per this stdlib's convention.
  - `PerceptionMemory`: tracks each target's last-known position with
    automatic decay after a configurable duration of not being
    re-perceived — verified that memory persists across ticks where a
    target briefly isn't perceived but hasn't decayed yet, distinct
    from "currently perceived this tick".
  - `AlertnessTracker`: a continuous 0..1 meter with the same "fast
    rise while triggered, slower fall while not" shape as
    `audio/dsp.lpp`'s `EnvelopeFollower` (the standard stealth-game
    alert-meter behavior — notice trouble quickly, calm down more
    gradually), with named `unaware`/`suspicious`/`alert` states
    derived from configurable thresholds.
- **`math/matrix4.lpp`** (443 lines, `Mat4`, 23 embedded `assert()`
  self-checks, all passing — every derivation (perspective,
  orthographic, lookAt, quaternion-to-matrix) checked out correct on
  the first real test run): the 3D transform/projection counterpart
  to `vector.lpp`'s more 2D-focused `Mat2`/`Mat3`.
  - Construction from translation/scaling/rotation-per-axis/a
    quaternion (`fromQuaternion()` accepts any table with x/y/z/w
    fields, so `quaternion.lpp`'s `Quaternion` instances work directly
    without this file taking a cross-file dependency on it — verified
    that a quaternion-derived 90° Z rotation matches
    `Mat4.rotationZ()`'s result directly), plus `perspective()`/
    `orthographic()` projection matrices and a right-handed
    `lookAt()` view matrix.
  - Row-major storage, points transformed as column vectors (`v' = M
    * v`), documented and tested explicitly so composing transforms
    via repeated `:multiply()` calls follows normal matrix-algebra
    rules — verified that `T:multiply(S)` applied to a point scales
    first and translates second (right-to-left application order),
    and that multiplying by the identity matrix is a no-op from
    either side.
  - Projection matrices verified against their actual invariants
    rather than just "doesn't crash": the near plane maps to NDC
    z=-1 and the far plane to z=+1 after the perspective divide, and
    `lookAt()` places the eye's own position at the view-space origin
    with the target directly down the camera's -Z axis.
- **`audio/dsp.lpp`** (676 lines, `ADSREnvelope` + `LFO` + `Oscillator`
  + `OnePoleFilter` + `DelayLine` + `SimpleCompressor` +
  `EnvelopeFollower`, 36 embedded `assert()` self-checks, all passing
  — no bugs found on the first real test run): real signal-processing
  building blocks, filling the gap neither `audio/sfx.lpp`
  (playback/mixing) nor `audio/spatial.lpp` (3D positioning) covers.
  - `ADSREnvelope`: releasing early (mid-attack or mid-decay) correctly
    ramps down from whatever the envelope's actual current value was
    at that moment, not always from the configured sustain level —
    verified by a dedicated test, since a naive implementation easily
    gets this wrong.
  - `LFO` (control-rate) and `Oscillator` (audio-rate, including
    whole-buffer rendering via `:renderBuffer()`) share one waveform
    function (`dsp_waveform`, sine/square/triangle/saw) so the actual
    waveform math lives in exactly one place rather than being
    duplicated across both classes.
  - `OnePoleFilter`: low-pass and high-pass each maintain fully
    independent internal state, so running both on the same instance
    doesn't cross-contaminate either one.
  - `DelayLine`: a real echo/feedback effect — verified that the
    delayed signal appears exactly `delaySamples` steps after the
    original impulse, not early or late.
  - `SimpleCompressor`: operates in the linear amplitude domain (0..1)
    rather than dB, deliberately, to keep it simple to reason about
    and test; verified it compresses by approximately the configured
    ratio and preserves the sign of negative samples.
  - `EnvelopeFollower`: verified its attack response is faster than
    its release response (the standard envelope-follower shape used
    for sidechain ducking, audio-reactive visuals, etc), not just that
    it tracks amplitude at all.
- **`physics/softbody.lpp`** (584 lines, `VPoint` + `DistanceLink` +
  `VerletBody` + `Rope` + `Cloth`, 26 embedded `assert()` self-checks,
  all passing after fixing one dot-call-instead-of-colon-call bug
  caught during the file's own self-test run — the same class of bug
  as `scene/inventory.lpp` earlier this part): Verlet-integration
  soft-body physics for rope/cloth/deformables, a different technique
  from `rigidbody.lpp`'s explicit velocity/force approach and the
  standard one for this use case, since it makes iterative distance
  constraints trivial and stays stable even with many connected points
  and a coarse timestep.
  - `DistanceLink`: a pinned endpoint contributes zero movement to
    constraint correction — ALL of it goes to the other (free)
    endpoint, verified by a dedicated test, which is what makes a rope
    actually hang from its anchor point instead of the anchor drifting
    toward the rope.
  - Optional tearing: a link can break once stretched past a
    configurable multiple of its rest length, after which it
    permanently stops applying any correction — verified both that it
    breaks at the right point and that a broken link's `:satisfy()`
    becomes a true no-op afterward.
  - `Rope`/`Cloth`: convenience builders on top of `VerletBody`,
    verified for correct point/link counts (including `Cloth`'s
    optional diagonal shear links) and correct pinning behavior (a
    rope pinned at both ends sags in the middle while both endpoints
    stay exactly fixed; a cloth's pinned top row stays fixed while
    lower rows sag under gravity).
- **`graphics/palette.lpp`** (474 lines, `PColor` + `GradientStop` +
  `Gradient` + `Palette` + `ColorRampStep` + `ColorRamp`, 35 embedded
  `assert()` self-checks, all passing — no bugs found on the first
  real test run): the first `graphics/` addition this part.
  - `PColor`: its own small RGBA-float color type, deliberately
    independent of `particle.lpp`'s `Color4` (self-contained
    convention), with `:toHex()`/`PColor.fromHex()` string conversion
    (verified round-trip-stable within rounding error) and `:lerp()`.
  - `Gradient`: continuous multi-stop color interpolation —
    `:addStop()` keeps stops sorted regardless of insertion order, so
    stops can be added in any sequence; `Gradient.fromColors()`
    auto-spaces N colors evenly across `[0,1]`.
  - `Palette`: a named color swatch set (`:set`/`:get`/`:has`/`:names`)
    for e.g. a UI theme or character outfit colors.
  - `ColorRamp`: threshold-BUCKETED (not blended) color selection —
    the complementary use case to `Gradient`, for things like a health
    bar that hard-switches to red below a threshold rather than
    smoothly fading; picks the highest-threshold step the sampled
    value has reached or passed.
- **`scene/quest.lpp`** (527 lines, `QuestObjective` + `Quest` +
  `QuestManager` + `Achievement` + `AchievementManager`, 34 embedded
  `assert()` self-checks, all passing — no bugs found on the first
  real test run): quest tracking and achievements as two related but
  independently-usable systems.
  - `Quest`: one or more `QuestObjective`s (each a simple count toward
    a target, clamped so over-reporting progress can't overshoot),
    gated by prerequisite quest ids. `QuestManager:canStart()` checks
    every prerequisite is in its completed set before allowing
    `:startQuest()`, and `:updateObjective(questId, objectiveId,
    amount)` auto-completes the quest — firing `onComplete` exactly
    once, verified by a dedicated test that a redundant call after
    completion doesn't re-fire it — once every objective is done,
    which immediately unlocks anything listing it as a prerequisite.
    A quest with zero objectives registered is deliberately never
    considered "complete" (avoids a surprise instant-complete before
    objectives have been added).
  - `Achievement`: deliberately simpler than `Quest` — no
    prerequisites, no multi-objective composition, just accumulated
    progress toward a target via `AchievementManager:addProgress(id,
    amount)` until it unlocks, firing `onUnlock` exactly once (further
    progress after unlocking is a harmless no-op, also verified).
- **`scene/dialogue.lpp`** (422 lines, `DialogueChoice` + `DialogueNode`
  + `DialogueTree` + `DialogueRunner`, 22 embedded `assert()`
  self-checks, all passing — no bugs found on the first real test
  run): a branching dialogue tree system for RPG/adventure-game
  conversations.
  - `DialogueNode`s connect either linearly (`:setAutoAdvance(nextId)`,
    driven by `:advance()`) or via `DialogueChoice`s (driven by
    `:choose(index)`), each choice optionally gated by a
    `condition(context)` predicate and/or carrying an
    `onSelect(context)` side effect (e.g. setting a quest flag).
    `:choose()` indexes into `:getAvailableChoices()` — the
    condition-filtered list — not a node's raw choice list, so UI code
    can enumerate exactly what's shown and index straight into it.
  - `DialogueRunner` walks a `DialogueTree` against a mutable
    `context` table shared by every condition/onSelect/onEnter/text
    interpolation, and records full visit `history`. Node text
    supports the same `{placeholder}` interpolation syntax as
    `utils/localization.lpp` (implemented independently here to keep
    this file self-contained, per this stdlib's convention).
- **`networking/rpc.lpp`** (372 lines, `RPCRegistry` + `RPCEndpoint`,
  23 embedded `assert()` self-checks, all passing — no bugs found on
  the first real test run): a request/response/notify RPC layer.
  - `RPCRegistry:call()` returns a uniform `{ok, result, error}`
    shape regardless of whether the failure was "unknown method" or
    an application-level error a handler itself returned via
    `{error=msg}` — callers don't need to special-case transport
    errors differently from application errors.
  - `RPCEndpoint`'s transport is an explicit two-step inbox/outbox
    model instead of a real socket, deliberately: `:request()` queues
    a message on the peer's inbox; nothing executes until the peer
    calls `:processInbox()` (which runs the handler and queues a
    response back on the *original caller's* inbox); nothing resolves
    the `onResult`/`onError` callback until the caller in turn calls
    its own `:processInbox()`. This makes the full contract — method
    dispatch, id-matching between concurrent in-flight calls,
    error propagation, fire-and-forget `:notify()` never invoking a
    callback — completely unit-testable with zero real network I/O,
    while using message shapes that carry directly onto a real
    transport (a `Packet` over `networking/tcp.lpp`'s
    `TCPConnection`, a WebSocket frame, etc) later.
- **`utils/localization.lpp`** (395 lines, `LocaleData` + `Localization`,
  25 embedded `assert()` self-checks, all passing — no bugs found on
  the first real test run, unlike several of this part's earlier
  files): a translation/i18n system.
  - `Localization:get(key, params)` resolves a key against the active
    locale, falls back to a designated fallback locale if the active
    one doesn't define it (or isn't registered at all), and finally
    falls back to a visible `[[missing:key]]` marker rather than
    silently returning `nil` or an empty string — deliberately loud
    about missing translations so they're easy to catch during QA.
    `{placeholder}` tokens are interpolated from `params`; an
    unmatched placeholder is left in the output untouched (also
    loud-by-default) rather than silently disappearing.
  - `Localization:getPlural(key, count, params)` picks between
    registered plural forms (`{one=..., other=...}` under the default
    English-style rule) via each locale's own `pluralRule` function,
    so a language needing more categories (zero/one/two/few/many/
    other) can supply a custom rule — verified with a 3-category toy
    rule in the tests.
- **`tools/console.lpp`** (477 lines, `ConsoleCommand` + `CVar` +
  `Console`, 28 embedded `assert()` self-checks, all passing): an
  in-game developer console.
  - `Console`: register named commands (handler + minimum arg count,
    validated before the handler ever runs) and typed `CVar`s
    (int/float/bool/string dev variables gettable/settable at
    runtime, e.g. `"god_mode 1"`), plus alias expansion (`tp` →
    `teleport`, with any trailing arguments still passed through
    correctly), input history with `:historyPrevious()`/
    `:historyNext()` for up/down-arrow-style browsing, prefix-based
    `:suggest()` for tab-completion, and an output log capped at
    `maxOutputLines` (oldest entries drop off first).
  - Its own hand-rolled tokenizer (`con_tokenize`) understands
    double-quoted arguments containing spaces (`say "hello there"`
    tokenizes to 2 tokens, not 3), built entirely from the guaranteed
    `strsub`/`strlen` string surface.
  - Caught and fixed one real bug during the file's own self-test run:
    alias resolution was discarding every argument after the alias
    name (`"tp spawn"` expanded to just `"teleport"`, losing
    `"spawn"`) — fixed by carrying the original line's trailing
    substring (from the first space onward) through into the
    expansion rather than replacing the whole line.
- **`scene/inventory.lpp`** (610 lines, `Item` + `ItemStack` +
  `Inventory` + `Equipment` + `CraftingRecipe`, 36 embedded `assert()`
  self-checks, all passing): a complete item/inventory/crafting system.
  - `Inventory`: a fixed-capacity slot array with auto-stacking
    `addItem`/`removeItem` — `addItem` tops up existing partial stacks
    of the same item before creating a new slot, `removeItem` drains
    across multiple stacks as needed and clears a slot once its count
    hits zero, and both correctly report a leftover/short amount when
    the inventory doesn't have enough room/stock rather than silently
    over/under-applying.
  - `Equipment`: named, category-checked equip slots — `:equip()`
    rejects a mismatched item category and returns whatever was
    previously equipped in that slot (so the caller can put it back
    into their `Inventory`).
  - `CraftingRecipe`: checks (`:canCraft()`) and applies (`:craft()`)
    an ingredient list against an `Inventory` — crafting either fully
    succeeds or has zero effect; a recipe never partially consumes
    ingredients when it fails partway (verified by a dedicated test
    that a short-on-ingredients craft leaves the inventory completely
    untouched).
  - Caught and fixed one dot-call-instead-of-colon-call bug
    (`item.isStackable()` → `item:isStackable()`) during the file's
    own self-test run — the same class of bug documented in this
    project's "known interpreter bugs to avoid" list, now with one
    more real instance on record.
- **`ai/utility_ai.lpp`** (466 lines, `Curve` + `Consideration` +
  `UtilityAction` + `UtilityAI`, 27 embedded `assert()` self-checks,
  all passing): a third AI decision-making paradigm alongside the
  existing `statemachine.lpp` (FSMs) and `behavior_tree.lpp`
  (priority trees) — the same scoring-based "utility AI" pattern used
  by e.g. The Sims and RimWorld. Each candidate `UtilityAction` scores
  itself against the current world state via one or more
  `Consideration`s (a getter function + a response `Curve` mapping a
  normalized input to a 0..1 score), and `UtilityAI:evaluate()` picks
  the highest-scoring action.
  - `Curve`: `linear`, `inverse`, `quadratic`/`quadraticInverse`,
    `power` (tunable exponent), `sigmoid` (tunable midpoint/steepness),
    `peak` (scores 1.0 at a target value, falls off on both sides —
    "prefer a medium distance" style scoring), `constant`.
  - `UtilityAction:score()` combines its considerations via geometric
    mean (not a weighted average) specifically so one badly-scoring
    consideration can't be compensated for by a good one — the
    standard utility-AI convention, verified by a dedicated test — and
    supports a per-action cooldown so a high-scoring action doesn't
    fire every single tick.
  - `UtilityAI` adds a tunable hysteresis bonus for whichever action
    was selected last time, so near-tied scores don't flip-flop every
    frame, plus a side-effect-free `rankAll()` for AI-debug-overlay
    style introspection.
- **`utils/save.lpp`** (527 lines, `SaveData` + `SaveManager`, 28
  embedded `assert()` self-checks, all passing): a versioned save-game
  system with tamper/corruption detection and schema migrations.
  - `SaveData`: a typed key/value bag (`setInt`/`getInt`,
    `setFloat`/`getFloat`, `setString`/`getString`, `setBool`/`getBool`,
    `hasKey`/`removeKey`/`keys`) plus `:serialize()`/
    `SaveData.deserialize(str)`. Deliberately NOT JSON — uses a
    length-prefixed encoding (`"<keyLen>:<key><type><valLen>:<val>"`,
    records back-to-back) specifically so string values never need
    escaping; quotes, colons, and embedded newlines all round-trip
    untouched, verified by a dedicated test.
  - `SaveManager`: multiple named in-memory slots, each stored with an
    embedded checksum (`sv_checksum`, an additive-rotating hash — not
    cryptographic, but sufficient to catch corruption/truncation and
    casual save-editing) so `:load()` returns `nil` rather than
    silently accepting a tampered save. `:registerMigration(from, to,
    fn)` + `:load()` walk a save forward one schema version at a time
    until it reaches `self.currentVersion`, verified with a two-step
    migration-chain test. Storage-backend agnostic by design —
    `:exportSlot()`/`:importSlot()` hand the raw checksummed string off
    to whatever actually persists it (disk via `utils/file.lpp`, a
    socket via `networking/tcp.lpp`, etc), so this file has no file-I/O
    dependency itself.
  - Self-contained (no cross-file `require`, matching this stdlib's
    convention) — even its own byte-value lookup (`strbyte_`, used by
    the checksum) is built from the guaranteed `strsub`/`strlen`
    surface rather than assuming `string.byte` is exposed.
- **`math/quaternion.lpp`** (436 lines, `Quaternion`, 21 embedded
  `assert()` self-checks, all passing): 3D rotation math — construction
  from axis+angle or Euler angles, Hamilton product (`multiply`),
  `conjugate`/`inverse`, `rotateVector`, `dot`, `normalized`, and both
  `nlerp` (cheap, real-time normalized-lerp) and true `slerp`
  (spherical linear interpolation). Self-contained by design (plain
  `{x=,y=,z=}` tables rather than importing `Vec3` from
  `vector.lpp`), matching this stdlib's existing convention of every
  file being independently runnable and testable on its own. Since
  `acos`/`asin` aren't in the available math surface, this file ships
  its own fast polynomial approximations (`q_facos`/`q_fasin`, max
  error ~6.8e-5 radians — the same rational-polynomial technique
  classic game engines use, e.g. Quake III's fast acos), which is what
  makes exact `slerp` possible here rather than only its `nlerp`
  substitute.
- **`math/random.lpp`** (507 lines, `Random` + `NoiseGen`, 16 embedded
  `assert()` self-checks, all passing): the first new library file
  toward the 150,000+ line v2.0.0 target (Parts 20–24 roadmap). Built
  specifically because LuaJIT's built-in `math.random()` is
  process-global and unseedable from Lua++ source, which makes it
  useless for anything needing reproducibility — replay systems,
  deterministic procedural generation, or netcode where peers must
  agree on the same sequence.
  - `Random`: a seedable xorshift32 stream (implemented arithmetically,
    without relying on bitwise operators on doubles, since that's not
    guaranteed available on this math surface) plus the derived
    operations games reach for most often: `nextFloat`, `nextInt`,
    `range`, `chance`, `sign`, `choice`, `shuffle` (Fisher-Yates,
    in-place), `weightedChoice`, `gaussian` (Irwin-Hall/3
    approximation — cheap, no log/sqrt-heavy Box-Muller needed),
    `insideUnitCircle`/`onUnitCircle`.
  - `NoiseGen`: seeded 1D/2D smoothed *value* noise (lattice-hash +
    smoothstep interpolation) plus multi-octave `fractal2D` — not
    gradient/Perlin noise (that needs interpolation machinery this
    math surface makes expensive to build correctly), but sufficient
    for terrain heightmaps, foliage/cloud scatter density, and other
    visual-only procedural uses.
- Updated `docs/stdlib-reference.md` for all sixteen new files and
  bumped `tests/integration/run_libraries.sh`'s `BASELINE_PASS` from
  37 to 53 across the sixteen additions (37 → 38 → 39 → 40 → 41 →
  42 → 43 → 44 → 45 → 46 → 47 → 48 → 49 → 50 → 51 → 52 → 53).

### Fixed (Part 20 — stdlib repair, 28/37 → 37/37, real compiler bugs)
- **`self:require(...)` failed to parse.** `require` is a lexer
  keyword (`TK_REQUIRE`), and `p_postfix()`'s colon-call allow-list
  (which lets keyword-identifiers like `:on`, `:once`, `:emit`, `:new`
  follow a `:` as a method name) didn't include it, so any class
  calling its own `require` method via `self:require(...)` failed to
  parse. Added `TK_REQUIRE` to the allow-list (fixes `ecs.lpp`).
- **Inheritance silently broke on almost every class.** `setmetatable()`
  *replaces* a table's whole metatable rather than merging into it.
  `emit_class_header()` set `setmetatable(Child, {__index = Parent})`
  early, and `emit_class_def()`'s final step later did a *separate*
  `setmetatable(Child, {__call = ...})` for the `ClassName()` shorthand
  — silently wiping out the `__index` link set moments before. Since
  the callable shorthand is added unconditionally to every class, this
  meant essentially every subclass lost access to its inherited
  methods. Fixed by combining both into one `setmetatable()` call in
  `emit_class_def()`'s final step; `emit_class_header()` no longer sets
  `__index` at all.
- **`FOR k,v IN table DO` skipped string-keyed hash tables entirely.**
  `emit_for_in()` always emitted `ipairs()`, which only visits
  contiguous integer keys starting at 1 — a common pattern like
  `self.pools["particles"] = p` iterated zero times with no error.
  Changed to `pairs()`, a strict superset that preserves the same
  1,2,3,... order for integer-keyed tables (verified against the
  vendored LuaJIT directly), so existing `Array()`/`ArrayList`
  iteration is unaffected.
- **A nested `or` inside a comparison could silently return the wrong
  value.** `emit_binary()`'s old paren-omission heuristic checked node
  *shape* ("left is a NAME, right is a NUMBER") with no regard for
  whether the node was nested inside a higher-precedence expression, so
  `holdTime >= (secs or 0.5)` emitted as `holdTime >= secs or 0.5` —
  which Lua regroups as `(holdTime >= secs) or 0.5` since `or` binds
  looser than `>=`, silently returning a *number* instead of a
  *boolean*. Replaced the heuristic with genuine operator-precedence
  logic (`lua_op_precedence()` + `child_needs_parens()`) so a child
  expression only skips parens when it's actually safe to. Generated
  Lua is slightly more verbose as a result (e.g. `(a + 1)` instead of
  `a + 1`) — a deliberate correctness-over-cosmetics tradeoff.
- **`^` and `..` were incorrectly left-associative.** `p_binary()`'s
  precedence-climbing recursion passed the same `prec` bound to every
  operator's right-operand recursion, making every operator
  left-associative — correct for `+ - * / % and or` and comparisons,
  but Lua defines `^` and `..` as *right*-associative. `2^3^2` parsed
  as `(2^3)^2 = 64` instead of the correct `2^(3^2) = 512`. Fixed by
  passing `prec - 1` (instead of `prec`) as the right-operand's minimum
  precedence specifically for `TK_CARET`/`TK_CONCAT`.
- **Raw `goto`/`::label::` syntax compiled to nothing.** `NODE_GOTO`
  and `NODE_LABEL` (the AST nodes for explicit `goto`/`::label::`,
  distinct from `continue`'s own auto-generated labels) had no case at
  all in `emit_stmt()`'s switch — they silently fell through to the
  no-op default branch. Any code using this pattern (e.g.
  `graphics/particle.lpp`'s dead-particle skip in `Emitter:update()`)
  silently lost both the jump and the label. Added proper emission for
  both node kinds.
- **Subclasses with their own constructor never got their ancestors'
  field defaults.** `Widget.new()`/`Button.new()`-style inheritance:
  when a subclass defines its *own* `constructor(...)`, only its own
  `var field = default` declarations were ever applied to the new
  instance — every ancestor class's field defaults were silently
  skipped, since `setmetatable()` only wires up method dispatch via
  `__index` and doesn't run any ancestor's field-init code, and a
  child's own constructor bypasses the existing "no own constructor →
  delegate to `Parent.new(...)`" fast path that would otherwise cover
  this transitively. Fixed by attaching each class's member list to
  its `ClassInfo` entry in the symbol table (`sym_set_class_fields()`)
  and having `emit_new_constructor()` walk the full ancestor chain
  (oldest first) applying each ancestor's field defaults before the
  class's own, whenever a class both has a parent and defines its own
  constructor. This was the last of the 9 originally-failing stdlib
  files (`ui_framework.lpp`) and brings the suite to **37/37 passing**
  (up from 28/37 at the start of this part).
- **`utils/event_system.lpp`**: 3 occurrences of `self._getList(ename)`
  (dot-call, silently passing the wrong `self`) corrected to
  `self:_getList(ename)`.
- **`utils/pool.lpp`**: removed a dead `self.stats[pool_name] = nil`
  line in `PoolManager:removePool()` — `self.stats` was never declared
  or initialized anywhere in the class (`getStats()` reads pool stats
  directly from the pool objects, not from `self.stats`), so this was
  orphaned code from an earlier design that crashed on first call.
- **`graphics/animation.lpp`**: 4 transition-condition closures (e.g.
  `func(p) return p["speed"] > 0.5 end`) crashed the first time they
  ran, before any `setParam("speed", ...)` call — `nil > 0.5` is a
  hard Lua error, not a soft-false. Added `or 0` fallbacks.
- **Missing `ArrayList`/`Array()` methods**: both runtime array
  implementations were missing `first()`, `last()`, and `sort()`,
  used by several stdlib files (`ai/statemachine.lpp`,
  `input/mouse.lpp`, `networking/sync.lpp`, `scene/gameloop.lpp`,
  `scene/scene.lpp`, `graphics/ui_framework.lpp`). Added to both.

### Added (Part 20 — test coverage for the above)
- 2 new parser unit tests (`test_parser.c`, 23 → 25) covering `^`'s
  right-associativity directly against the AST shape, contrasted with
  `-`'s left-associativity.
- 5 new transpiler2 codegen unit tests (`test_transpiler2.c`, 23 → 28):
  combined `__index`+`__call` setmetatable, `pairs()` vs `ipairs()` in
  `FOR..IN`, parens preserved around a nested `or` inside a comparison,
  raw `goto`/`::label::` emission, and a subclass's own constructor
  correctly inheriting every ancestor's field defaults.
- 5 new golden tests (`tests/golden/cases/22`–`26`, 21 → 26): a
  3-scenario inheritance/callable-class test, `FOR..IN` over a
  string-keyed hash table, the nested-`or`-in-comparison regression,
  a 7-expression operator precedence/associativity stress test, and
  the `goto`/`::label::` array-filter pattern.
- Updated `codegen_repeat_until_condition_is_not_nil`'s assertion from
  `until i >= 5` to `until (i >= 5)` to match the now-always-parenthesized
  binary-expression output from the `emit_binary()` fix above.
- `tests/integration/run_libraries.sh`'s `BASELINE_PASS` raised from
  28 to 37 — the whole standard library now passes.

### Added (Part 19 — compiler core hardening)
- **Source maps are now actually wired up.** `transpiler2`'s source-map
  infrastructure (`srcmap_record`/`srcmap_lookup`/`srcmap_translate_error`
  in `src/transpiler2/codegen/sourcemap.c`) was fully implemented but
  never called from the CLI — every LuaJIT load or runtime error
  reported a line number inside the *generated* Lua (which includes
  ~170 lines of runtime preamble ahead of a user's own code), making
  error messages essentially unusable without reading transpiler2's
  output by hand. `main_luajit.c` now threads the source map through
  `LuappVM` and translates every load/runtime error back to the
  original `.lpp` file and line before printing it. Also fixed:
  `vm->source_name` was read in three places but never actually *set*
  when running a real file, so error messages additionally always
  said `<stdin>` regardless of what file was being run.
- 6 new unit tests (`tests/unit/test_sourcemap.c`) covering the
  source-map module directly, plus a golden test
  (`20_sourcemap_error_line.lpp`) covering the full parse →
  transpile → LuaJIT-error → translated-message chain end to end.
- 7 new parser unit tests covering the statement-swallowing
  regression fix and the new source-line-context diagnostics, plus a
  golden test (`21_parse_error_source_context.lpp`) for the latter —
  `tests/unit/test_parser.c` grew from 18 to 23 tests this part.
- **REPL: variables and classes now persist across separate inputs.**
  Previously, `var x = 10` on one REPL line followed by `PRINT x` on
  the next always failed with `x is nil` — each REPL input compiles
  and runs as an independent Lua chunk against a persistent
  `lua_State`, and a Lua *local* (which is what every top-level `var`
  compiled to, REPL or not) doesn't survive past the chunk that
  declared it. Added a `repl_mode` option to `TranspileOpts` — false
  everywhere except the REPL — that makes `emit_var_decl()` and
  `emit_class_header()` emit a bare global assignment instead of
  `local`/`local ClassName = {}` specifically for *top-level*
  declarations, while `var`s declared inside a function or method body
  correctly keep normal local/closure semantics even in REPL mode
  (verified with a literal closure-over-a-local test). Top-level
  `func` declarations already worked this way and needed no change.
- **REPL: added `history` / `!N` and `:type <expr>`.** `history` lists
  every top-level command actually run so far, numbered; `!N`
  re-executes one by number. `:type <expr>` prints an expression's
  runtime type via the existing `typeof()` builtin. (Real arrow-key
  history navigation would need GNU readline/libedit as a new external
  dependency, or hand-rolled raw-terminal input handling — both out of
  scope here; see the comment above `ReplHistory` in `main_luajit.c`
  for the reasoning.)
- `tests/integration/run_repl_checks.sh` (6 checks, wired into CTest
  as `repl_checks`) exercises the REPL's actual interactive loop via
  piped stdin — persistence, closures, `history`, `!N`, and `:type`
  all verified against the real binary, not just at the codegen level.
  4 new `test_transpiler2.c` codegen tests cover `repl_mode` directly.

### Fixed
- **Parse errors now show source-line context.** `p_error()` in the
  parser previously produced only `Parse Error [Line N:C]: message`
  with no indication of what the actual offending code looked like.
  It now extracts the real source line and appends a `^` pointer at
  the exact column, matching the style of Rust/Clang diagnostics:
  ```
  Parse Error [Line 2:1]: expected expression (got 'var')
    var b = 2
    ^
  ```
  Also fixed a cosmetic-but-unprofessional doubled prefix
  (`Parse Error: Parse Error [Line N:C]: ...`) caused by
  `main_luajit.c` prepending its own `"Parse Error: "` in front of a
  message that already started with the same text.
- **A parser regression from Part 18 could silently corrupt the
  statement *after* a syntax error.** The fallback in `p_primary()`
  that allows certain keywords (`default`, `on`, `emit`, ...) to be
  used as bare identifier references was accidentally broad enough to
  also swallow *statement-starting* keywords like `var` when they
  appeared where an expression was expected — for example:
  ```
  var x = 1 +
  var y = 2
  ```
  silently compiled to `local x = (1 + var); y = 2` (note: no `local`
  on the second line, and a bogus `var` identifier reference on the
  first) with **no parse error at all**. Replaced the "any
  letter-starting token" fallback with an explicit, documented
  allow-list of exactly the keywords intentionally supported as
  identifiers, and made the remaining not-a-valid-expression case
  report a real parse error instead of silently consuming the
  unexpected token and returning `nil`. (With the source-line-context
  fix above, this exact bug's error message now reads as shown in
  that example — the two fixes compound nicely: not only is the
  corruption gone, but the resulting error message is genuinely
  informative.)
- **Floor division (`//`) previously produced invalid Lua.** The
  lexer treated `//` as a second single-line comment syntax (`--` is
  the only documented/used one), so `10 // 3` silently truncated to
  just `10`. After freeing `//` up as the floor-division operator,
  the emitter still passed it through as literal Lua text — but
  LuaJIT targets Lua 5.1, which has no `//` operator at all (that's
  Lua 5.3+ syntax). It now compiles to `math.floor(a / b)`.
- **`continue` inside any loop crashed at LuaJIT load time.**
  `emit_continue_stmt()` referenced a `static int continue_id` that
  was read but never incremented, and no loop emitter ever wrote the
  matching `::__continue_N::` label — every `continue` compiled to a
  `goto` targeting a label that didn't exist anywhere in the output.
  Fixed with a proper per-context loop-label stack (`FOR`, `WHILE`,
  `FOR..IN`, and `REPEAT..UNTIL` all now push/pop correctly, so
  nested loops target the *innermost* loop as expected); `continue`
  outside any loop is now a clean compile-time error instead of
  generating broken code.
- **`REPEAT ... UNTIL cond` ignored `cond` entirely.**
  `emit_repeat_stmt()` read `node->left` for the until-condition, but
  the parser stores it in `node->cond` (matching `IF`/`WHILE`) — every
  repeat loop compiled to `until nil`, which is always falsy in Lua
  and therefore never terminates.
- **`MATCH` statements produced no branches at all.**
  `emit_match_stmt()` read `node->left`/`node->body` for the subject
  expression and case list (the parser stores them in `node->cond` /
  `node->cases`), and `case->left` for each case's pattern (stored in
  `case->cond`) — every `MATCH` silently compiled to a single dead
  `local __tN = <subject>` with no `if`/`elseif` chain whatsoever.
  Separately, a `CASE` body's block parser didn't stop at a following
  `DEFAULT`, so `DEFAULT`'s statements were silently absorbed into the
  previous `CASE`'s body and the default branch was never reachable.
  Fixed both, and added `DEFAULT` as a first-class keyword alternative
  to the existing `CASE _` convention for the default arm.
- **`utils/string.lpp`'s `split()` and `titleCase()` were completely
  broken** — both called the runtime `ArrayList`'s `push`/`get`
  methods with dot-call syntax (`result.push(...)`) instead of the
  colon-call syntax those methods require (`result:push(...)`), which
  silently passes the wrong value as `self` and crashes on first use.
  This had gone unnoticed because `string.lpp` has zero embedded
  `assert()` checks — see "Standard library test coverage" below.

### Found: standard library test coverage is much thinner than assumed
- Auditing why the `string.lpp` bug above went undetected revealed
  that only **7 of the 37** files under `src/libraries/` contain any
  `assert()`-based self-checks at all (`particle.lpp`,
  `ui_framework.lpp`, `input.lpp`, `ecs.lpp`, `gameloop.lpp`,
  `scene.lpp`, `tween.lpp`). The "28/37 passing" figure quoted
  elsewhere in this project's history means "ran to completion without
  a runtime error," which is a much weaker guarantee than "produces
  correct output" — 30 of the 37 files have no assertions to catch
  the difference. Docs (`README.md`, `docs/stdlib-reference.md`,
  `docs/getting-started.md`) and `tests/integration/run_libraries.sh`
  have been updated to state this precisely rather than implying
  broader verification than actually exists. Expanding embedded test
  coverage is now an explicit roadmap item (Part 26).

### Added
- Repository scaffolding: CMake build, CI, docs, contribution guide (Part 18)
- `tests/unit/` — C unit tests for the lexer, parser AST shape, and
  transpiler2 codegen, run directly against the real pipeline
- `tests/integration/` — end-to-end `.lpp` test scripts plus a script
  that runs every stdlib file's embedded tests against a given binary
- `tests/golden/` — input/expected-output pairs pinning down exact
  runtime behavior for every historically tricky language feature
- `benchmarks/` — a small benchmark harness plus a CI performance
  regression gate

### Planned (Part 20+ roadmap)
- Part 19 (compiler core hardening) is now complete: source maps,
  the statement-swallowing parser regression fix, source-line-context
  diagnostics with a `^` pointer, and REPL persistence/history/`:type`
  are all done (see above). Static type hints were considered but
  deferred — no concrete design work done this part; may resurface as
  a later, separately-scoped item if there's real demand.
- Standard library expansion across all namespaces toward 150,000+
  total lines (Parts 20-24)
- Tooling: `lpp-fmt`, `lpp-lint`, editor extension (Part 25)
- Fuzzing, expanding embedded `assert()` test coverage beyond the
  current 7/37 files, and fixing both the 9 currently-crashing stdlib
  files and any further silent-logic-bug files that new tests surface
  (Part 26)

## [1.12.17] — Part 17 — Transpiler2 Integration

### Added
- `transpiler2`: a from-scratch, professionally structured code
  generator (`core/`, `emitters/`, `optimizer/`, `codegen/`) replacing
  the original single-file `transpiler.c`.
- `ArrayList` runtime type with `push`, `pop`, `get`, `set`, `clear`,
  `sum`, `forEach`, `map`, `filter`, `indexOf`, `remove`.
- `__call` metamethod on every emitted class, so `ClassName(...)` works
  as shorthand for `ClassName.new(...)`.
- `static var` field declarations inside classes.
- `IF cond THEN a ELSE b END` usable as an expression (in addition to
  the existing `cond ? a : b` ternary).
- Lua reserved words (`repeat`, `until`, `do`, `then`, …) may now be
  used as table keys, field names, and function parameter names; the
  emitter automatically falls back to `["key"]` bracket notation.

### Fixed
- Dozens of AST field-name mismatches between the parser and the new
  emitters (`node->op` vs `node->sval`, `node->params` vs `node->args`,
  `node->cond` vs `node->left`, class members living under
  `node->body->body`, parent class name in `node->sval2`, etc.) — see
  `docs/architecture.md` for the full list and the underlying lesson.
- Ternary expressions evaluated their condition from the wrong AST
  field, silently inverting results in some cases.
- F-string interpolation segments were emitted in the wrong order
  control flow (`is_expr` flag was ignored).
- `ELSE IF` (two tokens) in several standard library files was
  miscounted by the parser's IF/END balancing; all instances were
  normalized to `ELSEIF`.
- The `:` token in postfix position was greedily consumed as a
  method-call separator even inside ternary expressions
  (`cond ? a : b`); it is now only treated as a method call when
  followed by an identifier-like token.
- Lambda/anonymous function expressions (`func(x) ... end`) emitted
  with an empty parameter list.

### Performance
- 1,000,000-iteration loop: ~10 ms via `transpiler2` + LuaJIT, vs.
  ~2,500 ms via the legacy tree-walk interpreter (~250× speedup).

## [1.0.0] — Parts 01-16

Initial language implementation: lexer, parser, tree-walk interpreter,
first-generation transpiler, LuaJIT integration, hot reload, error
reporting, and the first 37 standard library modules across 10
namespaces (`ai`, `audio`, `graphics`, `input`, `math`, `networking`,
`physics`, `scene`, `tools`, `utils`), totaling ~38,300 lines with
820+ passing tests.
