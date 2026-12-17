# Hall of bugs

Bugs that got past the tests of the day, with what caught them and what pins them now. This page exists because a project should show its misses, not only its checks. To add yours, see [`CHALLENGE.md`](CHALLENGE.md).

## `false` came back as the default, and as nil, from `??` and `?.` (B-047)

**What it did.** On the JIT backend `cfg.sound ?? true` returned `true` when `cfg.sound` was `false`, and `cfg?.sound` returned `nil`. The interpreter was right. No message was printed, so a program that kept an off switch in a table and read it back through either operator turned it on, or lost it.

**What missed it.** Every suite passed on the code that had it: the unit tests, the golden tests, the run of the whole standard library, the command-line, module and documentation checks, and the sanitizer sweep. The tests written for these two operators (golden cases 08 and 44, `examples/features.lpp`, the checks in `tests/integration/run_cli.sh`) passed strings, numbers and `nil` through them, and never a `false`.

**What caught it.** A review of the project in November 2026. The program that shows it is short, and `scripts/diverge.sh` reports that the backends differ.

**The cause.** `a ?? b` was written as `a ~= nil and a or b`, and `a?.f` as `a ~= nil and a.f or nil`. Both end in `x and y or z`, which gives `z` whenever `y` is `false`. The forms used when the left side was not a plain name avoided that by creating and calling a function on every evaluation: correct, and slow in a loop.

**What pins it now.** Golden cases 45 to 49, eleven tests of the generated Lua in `tests/unit/test_transpiler2.c`, seven checks in `tests/integration/run_cli.sh`, and seven mutants that break the fix again (`tests/lppdb/mutation_check.py`). The same code had two more mistakes, which the same tests pin: `t[key()] ?? x` called `key()` twice, and `o?.end` was emitted as `o.end`, which is not Lua, so the program did not load.

**Fixed in** beta.3.

## A three-level `?.` chain returned nil (B-043)

**What it did.** On the JIT backend `a?.b?.c?.d` returned `nil`, and `x?.y ?? z` returned `z` even when `x?.y` had a value. The interpreter was right. No message was printed.

**What missed it.** The unit tests, the golden tests, the run of the whole standard library and the mutation check of the tests. Each of them used the construct once, or only on its nil path.

**What caught it.** The author, in November 2026, while writing the launch material: a program with a chain three deep gave `nil`, and the generated Lua (`lua++ emit`) tested a temporary variable that its function had never declared.

**The cause.** One helper returned a pointer to a buffer that every caller shared, so an expression nested inside another one overwrote the name of the outer one's temporary.

**What pins it now.** Golden case `44_safe_navigation_chains_and_null_coalescing`, two checks in `tests/integration/run_cli.sh`, `examples/features.lpp`, and mutants that bring the bug back.

**Fixed in** beta.2.

## Exports named like Lua keywords all took the last value (B-044)

**What it did.** In a module with `var local = 5`, `var until = 6` and `var repeat = 7`, importing code printed 7, 7, 7.

**What missed it.** Everything, for the reason above: no test exported two names that are Lua keywords but not Lua++ keywords.

**What caught it.** Reading the code for other uses of the buffer pattern after B-043.

**What pins it now.** A check in `tests/integration/run_modules.sh` and a mutant that brings it back. **Fixed in** beta.2.

## Two of the three shipped examples did not run (B-013)

`lppdb check` called both clean, and they failed on `lua++`: they called methods with a dot, so `self` was not bound. Found by running every example and comparing the output with a file, which is what `make examples` does now.

## A stray `end` ended the program silently (B-036, B-037)

`PRINT 1`, `end`, `PRINT 2` printed `1` and exited 0, and a `;` could drop the rest of a block. Found by running seeded mutants of the test files through both the old and the new compiler. The parser reports error LPP1007 now, and skips `;`.

## The docs said things that were not true

A clone command that fails on a case-sensitive system, a link to a page that did not exist, a table of timings that nobody had measured, a language specification that said the ternary operator gives the wrong answer when its first branch is `false` (it gives the right answer, slowly), and a README that promised no runtime overhead while every compiled file starts with a runtime preamble. Found by running the documentation: `tests/integration/run_docs.sh` runs every command and example in it.
