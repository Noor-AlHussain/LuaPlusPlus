# Contributing to Lua++

Lua++ is an experimental beta. The syntax can still change before 1.0 (every
change is listed in [`CHANGELOG.md`](CHANGELOG.md)), and
[`KNOWN_LIMITATIONS.md`](KNOWN_LIMITATIONS.md) lists what does not work yet.
Bug reports, small fixes and corrections to the documentation are the most
useful contributions right now.

## Reporting a bug

Open an issue and include:

- the output of `lua++ version` and `lppdb version`, and your OS and CPU
- the smallest `.lpp` file that shows the problem
- what you expected and what happened (for a compile error, paste the output
  of `lppdb check file.lpp`)

A security problem (a crash or a hang in `lppdb check` or `lua++ emit` on a
hostile file, for example) goes to the address in [`SECURITY.md`](SECURITY.md),
not to a public issue.

## Building and testing

You need a C11 compiler (GCC or Clang), CMake 3.16 or newer, and `make`.

```bash
make        # builds the LuaJIT library on first use, then lua++ and lppdb into build/
make test   # builds if needed, then runs every test through CTest
```

`make test` runs the unit tests, the golden tests, the integration checks of
the command line, of `lppdb` and of the standard library, and the docs check
described below. Which platforms are known to pass it is listed in
`KNOWN_LIMITATIONS.md`; if you run it somewhere else, please say how it went.

## Pull requests

- Keep a change small and about one thing.
- A bug fix comes with a regression test that fails without the fix: a unit
  test in `tests/unit/`, a golden case in `tests/golden/cases/` (an `.lpp`
  file and its `.expected` output), or a check in `tests/integration/`.
- Do not edit a golden `.expected` file just to make a test pass. Say in the
  pull request why the output is supposed to change.
- Keep the build free of new warnings, and run `make test` before you push.
- A change to the syntax, to what a program does, or to the output formats
  (`lppdb check --format=json|sarif`, the rule ids) gets an entry in
  `CHANGELOG.md`, marked **Breaking** if it can break an existing program or
  tool.

## Documentation

`tests/integration/run_docs.sh` runs every `lua++` and `lppdb` command and
every `lpp` block that the README and `docs/` show, so a page that shows
output the program does not print fails the test. A block that shows a
mistake on purpose is marked with `<!-- doctest: error -->` on the line
before it.

## Claims

A number or a claim in the README, the docs or an announcement needs a
command that reproduces it. If you add one, add the command.

## License

By contributing you agree that your contribution is licensed under the MIT
License, like the rest of the project (see [`LICENSE`](LICENSE)).
