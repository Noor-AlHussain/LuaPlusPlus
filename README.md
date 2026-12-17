# Lua++

<p align="center">
  <img src="https://img.shields.io/badge/version-0.1.0--beta.3-ff69b4?style=flat-square" alt="version">
  <img src="https://img.shields.io/badge/license-MIT-blue?style=flat-square" alt="license">
  <img src="https://img.shields.io/badge/backend-LuaJIT%202.1-8a2be2?style=flat-square" alt="LuaJIT">
  <img src="https://img.shields.io/badge/stdlib-included-success?style=flat-square" alt="stdlib">
</p>

<p align="center">
  <b>A Very High Level, game-focused language that transpiles to clean Lua 5.1 and runs on LuaJIT.</b>
</p>

Lua++ compiles `.lpp` files to Lua 5.1 and runs them on a LuaJIT that is linked into the binary. It adds classes, f-strings, `?.`, `??`, `|>` and a ternary operator to Lua. It is an experimental beta, tested on Linux x86-64 only: [`KNOWN_LIMITATIONS.md`](KNOWN_LIMITATIONS.md) lists what does not work yet.

Try it:

```bash
git clone https://github.com/Noor-AlHussain/LuaPlusPlus.git
cd LuaPlusPlus
make              # builds LuaJIT on the first run, then the project
build/lua++ examples/hello_world.lpp
build/lppdb check examples/hello_world.lpp
```

**Break it.** A slow tree-walk interpreter, `lppdb interp`, exists only to disagree with the compiler. If you find a program on which `scripts/diverge.sh prog.lpp` says the two backends differ, your name goes into the regression test: [`CHALLENGE.md`](CHALLENGE.md).

```lpp
-- player.lpp
Class Entity
    func die()
        PRINT "game over"
    end
end

Class Player extends Entity
    var health = 100
    var name   = "Hero"

    func init(n)
        self.name = n
    end

    func takeDamage(amount)
        self.health -= amount
        IF self.health <= 0 THEN
            self:die()
        END
    end

    func toString()
        return f"{self.name} ({self.health} HP)"
    end
end

var p = new Player("Aria")
p:takeDamage(30)
PRINT p:toString()
```

```
$ lua++ run player.lpp
Aria (70 HP)
```

---

## Why Lua++

Lua is a fantastic embeddable runtime — but writing large game systems
directly in it means giving up classes, real string interpolation, null
safety, and modern control flow. Lua++ gives you all of that as
*syntax sugar* that is resolved at compile time: every `.lpp` file
becomes Lua 5.1, which LuaJIT compiles and runs.

- **Compiled ahead of time.** The transpiler does its work once. There is
  no Lua++ virtual machine: the output is Lua 5.1, and LuaJIT runs it.
  Each compiled file starts with a runtime preamble of helper functions
  (`lua++ emit` prints it) followed by your code.
- **Real OOP.** Classes, single inheritance, static members, and a
  `__call` constructor shorthand (`Vec2()` ≡ `Vec2.new()`).
- **Modern expression syntax.** F-strings, `?.` safe navigation, `??`
  null-coalescing, `|>` pipelines, ternary `cond ? a : b` (and the
  block form `IF cond THEN a ELSE b END` as an expression).
- **A standard library** written in Lua++ itself: 2D/3D physics, an ECS,
  behavior trees, A\* pathfinding, particle systems, tweening, spatial
  audio, and more. See *Project status* for how well each part is tested.

`examples/features.lpp` uses every feature named above, and
`make examples` checks what it prints.

## Performance

One workload, measured so that you can repeat it: `benchmarks/loop.lpp`
adds up the numbers 1 to 1,000,000.

```bash
build/lua++ run benchmarks/loop.lpp
```

<!-- doctest: skip: about 3 s on a PC and much longer on a phone; the table below states its time -->
```bash
build/lppdb interp benchmarks/loop.lpp
```

| Command | Wall time (median of 7 runs) |
|---|---|
| `lua++ run` (LuaJIT compiles the loop) | about 3 ms |
| `lppdb interp` (the tree-walk interpreter we use as a test oracle) | about 3,100 ms |

That was one core of an x86-64 Linux machine; yours will differ. The
interpreter is not a runtime to build programs on, so the second line says
how much the JIT does for a simple loop, not how fast Lua++ is against
other languages. Not every construct gets that speed: a ternary whose first
branch is not a literal, and closures created inside a hot loop, are much
slower. See [`KNOWN_LIMITATIONS.md`](KNOWN_LIMITATIONS.md#speed).

## Quick start

The five commands at the top of this page build the project and run an example. Two more:

```bash
build/lua++ eval 'PRINT "hello, world"'
build/lua++       # interactive REPL
```

Requires a C11 compiler (GCC or Clang) and CMake ≥ 3.16. See
[`docs/getting-started.md`](docs/getting-started.md) for platform notes
and an editor setup guide.

## Documentation

| | |
|---|---|
| [Language specification](docs/language-spec.md) | Full grammar, types, semantics, and known pitfalls |
| [Standard library reference](docs/stdlib-reference.md) | The namespaces, classes, and functions in `src/libraries/` |
| [Architecture](docs/architecture.md) | How `transpiler2` turns an AST into Lua — for contributors |
| [Getting started](docs/getting-started.md) | Install, first program, editor setup |
| [Known limitations](KNOWN_LIMITATIONS.md) | What does not work yet, with a command that shows each one |

## Standard library

Lua++ ships a standard library, written in Lua++ and organized by namespace:

```
ai/          behavior trees, A* pathfinding, finite-state machines
audio/       sound effects, spatial/3D audio
graphics/    sprites, particles, camera, UI, animation, rendering
input/       keyboard, mouse
math/        vectors, matrices, quaternions, random numbers
networking/  TCP sockets, state sync
physics/     2D/3D collision, rigid bodies, gravity, world simulation
scene/       entity-component-system, game loop, scenes, tweening, dialogue, inventory, quests
tools/       console, profiler
utils/       arrays, JSON, strings, timers, files, events, data structures
```

See [`docs/stdlib-reference.md`](docs/stdlib-reference.md) for the full
API surface.

## Project status

Lua++ is an **experimental beta**. The syntax can still change before 1.0,
and every change is listed in [`CHANGELOG.md`](CHANGELOG.md).
[`KNOWN_LIMITATIONS.md`](KNOWN_LIMITATIONS.md) lists what does not work yet
and what has not been tested, with a command that shows each limitation.

**What is tested.** `make test` runs the unit tests, the golden tests (the
exact output for the tricky constructs), the integration checks of the
command line, of `lppdb` and of the examples, and a check that the commands
and examples in these docs do what the docs say. An AddressSanitizer and
UBSan sweep is opt-in: `tests/integration/run_sanitizers.sh`. The suites have
been run on Linux x86-64 only.

**The standard library is the least tested part.**
`tests/integration/run_libraries.sh build/lua++` runs each of the 53 files in
`src/libraries/` and fails if one stops running. 23 of them call `assert()`
to check their own logic; the others show only that they compile and run.
Bugs in code that no test reaches are expected.

## How it is tested

The compiler is checked by things that do not depend on anyone's word: unit and golden tests, an AddressSanitizer and UBSan sweep, a mutation check of the tests themselves (it injects bugs into the compiler and counts the ones the tests catch), a comparison with the previous build on thousands of programs, and documentation that is run as a test (`tests/integration/run_docs.sh`). They still miss things. [`HALL_OF_BUGS.md`](HALL_OF_BUGS.md) lists the bugs they missed, and [`CHALLENGE.md`](CHALLENGE.md) is how to find the next one.

## Contributing

Contributions are welcome — see [`CONTRIBUTING.md`](CONTRIBUTING.md)
for build instructions, code style, and PR expectations.

## License

MIT — see [`LICENSE`](LICENSE). Copyright (c) 2025-2026 Noor AlHussain.
