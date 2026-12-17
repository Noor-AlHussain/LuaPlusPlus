# Lua++ language specification

This document describes Lua++ as it actually behaves — every example
below has been run against the real compiler
(`parser → transpiler2 → LuaJIT`) as part of writing this spec, not
just written by hand. If something here stops being true, the golden
tests in `tests/golden/cases/` should catch it.

## Contents

- [Lexical structure](#lexical-structure)
- [Types and values](#types-and-values)
- [Variables](#variables)
- [Operators](#operators)
- [Control flow](#control-flow)
- [Functions](#functions)
- [Classes](#classes)
- [Enums](#enums)
- [String interpolation](#string-interpolation)
- [Tables](#tables)
- [Modules](#modules)
- [Known pitfalls](#known-pitfalls)
- [Known limitations](#known-limitations)

---

## Lexical structure

**Keywords are case-insensitive.** `Class`, `CLASS`, `class`, and
`ClAsS` all tokenize identically. Most example code in this repo uses
`UPPERCASE` for control-flow keywords (`IF`/`THEN`/`END`) and
lowercase for declarations (`func`/`var`/`end`) — this is a style
convention, not a rule.

**Comments** start with `--` and run to end of line:

```lpp
-- this is a comment
PRINT "code"  -- so is this
```

There is no line-comment alternative — `//` is the floor-division
operator (see [Operators](#operators)), not a comment marker. Block
comments use `/* ... */`.

**Identifiers** start with a letter or underscore, followed by
letters, digits, or underscores. Lua's reserved words (`repeat`,
`until`, `do`, `then`, `end`, `local`, `in`, `not`, `and`, `or`,
`goto`) may be used as Lua++ identifiers — as variable names, function
parameter names, table keys, or field names — anywhere the grammar
expects an identifier; the transpiler automatically emits bracket
notation (`t["repeat"]`) where necessary:

```lpp
func getOrDefault(key, default)
    IF key == nil THEN return default END
    return key
end

var task = {repeat = true, delay = 1.0}
PRINT task["repeat"]
```

**Numbers** follow standard decimal notation: `42`, `3.14159`. There
is no separate integer/float type distinction visible at the language
level (this mirrors Lua 5.1/LuaJIT, where all numbers are doubles).

**Strings** use double quotes: `"hello"`. Standard escapes (`\n`,
`\t`, `\"`, `\\`) are supported.

---

## Types and values

Lua++ has the same runtime value types as the Lua it compiles to:
`nil`, `boolean`, `number`, `string`, `table` (including arrays,
objects, and functions-as-values), and `function`. Class instances are
tables with a metatable.

`nil` and `false` are the only falsy values; everything else
(including `0` and `""`) is truthy — this is inherited directly from
Lua and is a common source of bugs for people coming from C-like
languages.

---

## Variables

```lpp
var x = 42
var name = "Aria"
var nothing = nil
```

`var` declares a local. There is no separate `const`/`let` distinction
at the time of writing.

---

## Operators

| Category | Operators |
|---|---|
| Arithmetic | `+` `-` `*` `/` `%` `^` (power) `//` (floor division) |
| Comparison | `==` `!=` `<` `>` `<=` `>=` |
| Logical | `and` `or` `not` (also `&&` `\|\|` `!` as aliases) |
| Concatenation | `..` |
| Assignment | `=` `+=` `-=` `*=` `/=` |
| Null safety | `??` (null-coalescing) `?.` (safe navigation) |
| Other | `\|>` (pipeline) `?:` (ternary) |

```lpp
PRINT 2 + 3 * 4        --> 14   (standard precedence)
PRINT 10 // 3          --> 3    (floor division)
PRINT -7 // 2           --> -4   (rounds toward -infinity)
PRINT "a" .. "b" .. "c" --> abc

var a = nil
PRINT a ?? "default"    --> default

var t = nil
PRINT t?.field          --> nil  (no error, short-circuits)

var off = false
PRINT off ?? "default"  --> false  (only nil counts as missing)

PRINT 16 |> sqrt         --> 4    (pipes the LHS as the first arg to RHS)

PRINT 5 > 3 ? "yes" : "no"                       --> yes
PRINT IF 5 > 3 THEN "block-yes" ELSE "block-no" END --> block-yes
```

`??` and `?.` both short-circuit on `nil` without raising an error —
this is the main reason to reach for them over a manual `IF x == nil`
check.

Only `nil` counts as missing. `false ?? "default"` is `false`, and `cfg?.sound`
is `false` when the field holds `false`. The right side of `??` is evaluated
only when the left side is `nil`. `?.` is for fields: `obj?.method()` is read
as a dot-call and does not stop when `obj` is nil, and `?.` on a value that is
neither nil nor a table (a number, a `false`) is the error that `.` would give
(see [`KNOWN_LIMITATIONS.md`](../KNOWN_LIMITATIONS.md)).

**A note on `//`:** because LuaJIT targets the Lua 5.1 language
(not Lua 5.3+, which introduced `//` as a native operator), Lua++'s
`//` compiles to `math.floor(a / b)`, not a literal `//` in the
generated Lua.

### Ternary: two forms

Lua++ supports both an inline C-style ternary and a block form that
reads more like the rest of the language:

```lpp
var label = score > 50 ? "pass" : "fail"

var label2 = IF score > 50 THEN "pass" ELSE "fail" END
```

Both forms give the right answer when the true branch is `false` or
`nil`. They compile to `cond and true_val or false_val` only when
`true_val` is a literal that cannot be falsy (a number, a string, `true`
or a table constructor); in every other case they compile to a function
that is created and called each time, which is correct but much slower
in a loop that runs very often (see
[`KNOWN_LIMITATIONS.md`](../KNOWN_LIMITATIONS.md)). Use a regular `IF`
statement there.

**The `:` rule.** Write the ternary's `:` with whitespace after it
(`a ? b : c`). A method-call `:` must *touch* the name that follows it
(`obj:method()`). That one rule is how `c ? a : b` and `obj:method()`
are told apart, so either branch may be any expression — a name, a field
access, a call — and ternaries chain:

```lpp
var grade = n >= 90 ? "A" : n >= 80 ? "B" : n >= 70 ? "C" : "F"
var v = ready ? obj:value() : fallback.value
```

Consequences: `k : get()` and `k: get()` are parse errors, not method
calls; `c ? a:b` (no spaces) is ambiguous and is rejected with a hint;
`c ? a :b` is not a ternary. Splitting a method chain over lines with the
`:` at the start of each line is fine (`obj` / `:step()` / `:next()`).

---

## Control flow

### If / elseif / else

```lpp
IF x > 0 THEN
    PRINT "positive"
ELSEIF x < 0 THEN
    PRINT "negative"
ELSE
    PRINT "zero"
END
```

### While

```lpp
var i = 0
WHILE i < 5 DO
    i = i + 1
END
```

### Numeric for

```lpp
FOR i = 1, 10 DO       -- inclusive of both ends, step defaults to 1
    PRINT i
END

FOR i = 10, 1, -1 DO   -- explicit step (required to count down)
    PRINT i
END
```

### For-in

```lpp
var arr = Array(10, 20, 30)

FOR i IN arr DO            -- single variable binds the INDEX (like Lua's ipairs)
    PRINT i
END
-- 1  2  3

FOR i, v IN arr DO         -- two variables bind index AND value
    PRINT f"{i}: {v}"
END
-- 1: 10  2: 20  3: 30
```

`FOR..IN` compiles to Lua's `ipairs()`, so its single-variable form
follows `ipairs`' own iteration protocol (index first) rather than
yielding values directly — this trips people up coming from
`forEach`-style APIs. If you just want values, either use two loop
variables and ignore the index, or use `arr:forEach(func(v) ... end)`
instead.

### Repeat / until

```lpp
var i = 0
REPEAT
    i = i + 1
UNTIL i >= 5
```

Unlike `WHILE`, the body always runs at least once, and the condition
is checked *after* the body — matching Lua's own `repeat...until`.

### Break and continue

```lpp
FOR i = 1, 10 DO
    IF i == 5 THEN continue END
    IF i == 8 THEN break END
    PRINT i
END
```

`continue` is implemented via `goto` under the hood (LuaJIT supports
`goto`/labels); it always targets the innermost enclosing loop, so
nested loops behave as you'd expect:

```lpp
FOR i = 1, 2 DO
    FOR j = 1, 3 DO
        IF j == 2 THEN continue END  -- only skips the inner loop's j==2
        PRINT f"{i},{j}"
    END
END
-- 1,1  1,3  2,1  2,3
```

Using `continue` outside of any loop is a compile-time error, not a
silently-broken program.

### Match

```lpp
MATCH x
    CASE 1 PRINT "one"
    CASE 2 PRINT "two"
    DEFAULT PRINT "other"
END
```

The default arm can be written either as `DEFAULT` or as `CASE _`
(both are accepted and produce identical behavior — `DEFAULT` is
generally more readable). `MATCH` compiles to an `if`/`elseif`/`else`
chain comparing the subject with `==` against each case's value; it is
not (yet) a structural/destructuring pattern match.

---

## Functions

```lpp
func add(a, b)
    return a + b
end

var double = func(x) return x * 2 end   -- anonymous / lambda form
```

Functions are values and can be passed around, stored in tables, and
returned from other functions. Recursion works normally:

```lpp
func fib(n)
    IF n < 2 THEN return n END
    return fib(n - 1) + fib(n - 2)
end
```

Lua's reserved words are valid parameter names (`func f(default)` is
fine).

---

## Classes

```lpp
Class Animal
    var name = "?"
    func init(n) self.name = n end
    func speak() return self.name .. " makes a sound" end
end

Class Dog extends Animal
    func speak() return self.name .. " barks" end
end

var rex = new Dog("Rex")
PRINT rex:speak()          --> Rex barks

var generic = Animal("Cat")  -- `new` is optional: ClassName(...) works too
PRINT generic:speak()        --> Cat makes a sound
```

- `init(...)` is the constructor. A subclass that doesn't define its
  own `init` automatically delegates to its parent's.
- `extends` gives single inheritance; call the parent implementation
  explicitly with `super.methodName(...)`.
- Every class gets a `__call` metamethod, so `ClassName(...)` is
  shorthand for `ClassName.new(...)` — you don't have to write `new`.
- `self` refers to the instance inside methods, same as Lua's `:`
  method-call convention (which is exactly what it compiles to).

### Static members

```lpp
Class Counter
    static var total = 0
    static func increment()
        Counter.total = Counter.total + 1
        return Counter.total
    end
end

PRINT Counter.increment()  --> 1
PRINT Counter.increment()  --> 2
```

`static var` fields are attached directly to the class table (not to
instances) and are accessed as `ClassName.fieldName`.

### Enums

```lpp
Enum Direction
    NORTH
    SOUTH
    EAST
    WEST
end

PRINT Direction.NORTH          --> 1
PRINT Direction.WEST           --> 4
PRINT Direction.nameOf(1)      --> NORTH

Enum HttpStatus
    OK = 200
    CREATED = 201
    NOT_FOUND = 404
    SERVER_ERROR          -- no explicit value -> continues from 404 + 1 = 405
end

PRINT HttpStatus.NOT_FOUND        --> 404
PRINT HttpStatus.nameOf(200)      --> OK
```

- Members auto-increment starting at **1** (never 0 — an integer
  table key of `0` crashes this project's runtime; see
  [Known pitfalls](#known-pitfalls)). Giving a member an explicit
  `= value` resets the counter, and later un-valued members continue
  from `value + 1`.
- `EnumName.nameOf(value)` reverse-looks-up a member's name from its
  value; `EnumName._names` is the underlying `{value = "NAME", ...}`
  table it's backed by, if you need direct access.
- An explicit member value must be a literal number for auto-increment
  to correctly resume afterward — `NAME = SOME_CONST * 2` still emits
  correctly as that member's own value, but a later un-valued member
  resumes counting from the last *statically known* value rather than
  the actual runtime result of a non-literal expression (the same
  limitation C's `enum` has, and for the same reason).
- Enums are plain tables under the hood, so `enumValue == Enum.MEMBER`
  comparisons, using an enum value as a table key, and passing one
  around as an ordinary number all work exactly as you'd expect.

---

## String interpolation

```lpp
var name = "World"
var n = 42
PRINT f"Hello {name}!"          --> Hello World!
PRINT f"{n} + {n} = {n + n}"    --> 42 + 42 = 84
```

Any expression is allowed inside `{...}`, including method calls and
arithmetic. F-strings compile to `..` concatenation with `tostring()`
wrapping each interpolated expression.

---

## Tables

```lpp
var point = {x = 1, y = 2}
PRINT point.x

var arr = Array(10, 20, 30)   -- ordered/indexed
PRINT arr[1]                   -- 1-indexed, like Lua

var list = ArrayList()         -- growable list runtime type
list:push(1)
list:push(2)
PRINT list.size                --> 2
PRINT list:sum()                --> 3
list:forEach(func(v, i) PRINT f"{i}: {v}" end)
```

`ArrayList` (provided by the runtime, no import needed) supports
`push`, `pop`, `get`, `set`, `clear`, `sum`, `forEach`, `map`,
`filter`, `indexOf`, and `remove`.

---

## Modules

```lpp
-- helper.lpp
const X = 41
func bump(n)
    return n + 1
end

-- main.lpp
import "helper"
PRINT helper.bump(helper.X)     --> 42
```

`import "name"` loads `name.lpp` from the **project root** (the
directory of the file you run) — or, if it isn't there, from a
directory listed in the `LUAPP_PATH` environment variable (Part 24
checkpoint 7; see below) — and binds it to a local named after the
last path segment. Everything declared at the top level of a module —
`func`, `Class`, `Enum`, `var`, `const` — is a field of that table.
`var m = require("name")` does the same with a name of your choosing.

- **Names** follow Lua's own `require`: `.` and `/` both separate
  directories, so `import "sub/mod"` and `import "sub.mod"` are the
  same file (`sub/mod.lpp`) and both bind `mod`. A name can't contain
  `..`, start with `/`, or have an empty segment — it must stay inside
  the project.
- **`LUAPP_PATH`** is a colon-separated list of directories to search,
  in order, when a module isn't in the project root — the way to
  `import` the shipped `src/libraries/` stdlib (or any other shared
  modules) from a project that isn't sitting right next to them:
  `LUAPP_PATH=/path/to/src/libraries lua++ main.lpp`. The build output
  still goes to the *running* project's own `.luapp-build/`, not
  wherever the source was found.
- **Anything that isn't a project file is left to Lua.** With no
  `name.lpp` in the project root or on `LUAPP_PATH`, `import`/`require`
  falls through to Lua's own `require`, so LuaJIT built-ins (`ffi`,
  `bit`, `jit`, `string.buffer`), plain `.lua` files and C modules all
  still work. A name that resolves nowhere fails at run time with Lua's
  usual `module 'x' not found` error.
- **`__MAIN__`** is `true` when a file is run directly and `false` when
  it is imported, so `IF __MAIN__ THEN ... END` keeps a file's
  self-test or demo from running in every file that imports it.
- **Build output.** Each imported module is compiled once into
  `.luapp-build/` next to the file you run (created on demand — add it
  to `.gitignore`). Lua's normal `require` caching means a module
  imported from several files still loads once.

### Module isolation

Every top-level declaration in a module — `func`, `Class`, `Enum`, `var`,
`const` — is isolated from every other module, and from the real global
table. Two modules may freely reuse the same private helper name:

```lpp
-- moda.lpp
func helper() return "A" end
func runA() return helper() end

-- modb.lpp
func helper() return "B" end
func runB() return helper() end
```

`moda.runA()` and `modb.runB()` each call their own `helper` — neither sees
the other's, and `helper` itself is invisible outside either module
(`typeof(helper)` from an importer is `nil`). The same isolation covers a
stray global (an assignment to a name never declared with `var`/`const`)
and a `func` declared inside a nested block (e.g. inside a top-level `IF`)
— both used to leak into the shared global namespace too.

**How:** every module runs under its own environment (`setfenv`, with the
common built-ins pre-copied in so they don't cost an extra lookup), and a
module's top-level `func`/`Enum` names *also* become true Lua locals
whenever that's safe (a Lua local always resolves before the environment
is consulted, so the two never conflict) — giving ordinary module-internal
calls the speed of a local-variable read rather than a table lookup.
"Safe" is checked per module against LuaJIT's real limits (200 locals / 60
upvalues per function) with margin, so a module can grow arbitrarily large
without ever hitting a compile-time cap — past that margin, isolation is
unaffected; only the speed optimization is skipped for that one module.
`Class` was already local before this and is unaffected.

One consequence: a module function can no longer be called without its
`module.` prefix from outside the module (it never worked reliably — it
depended on which module last defined a same-named function), and a
module function can no longer be looked up by name via `_G["name"]`.

See [Known limitations](#known-limitations) for what modules still don't
do (a standard-library search path).

---

## Known pitfalls

These are documented rather than silently "fixed" because in most
cases the current behavior matches Lua's own semantics and changing it
would be a breaking change to the language, not a bug fix.

| Pitfall | Why | Workaround |
|---|---|---|
| `FOR i = N, 1 DO` does not count down | Numeric `for` defaults to step `+1` (same as Lua) | `FOR i = N, 1, -1 DO` or `WHILE i >= 1 DO` |
| `var a, b = func()` doesn't destructure multiple returns | Not currently supported at the language level | Have the function return a table: `return {x=..., y=...}` |
| Integer table key `0` or negative keys can crash the legacy interpreter | Historical `src/interpreter/` bug — does not affect `transpiler2` (the default LuaJIT path) | Use `transpiler2` (default), or keys ≥ 1 with the legacy interpreter |
| Closures capturing locals from an already-returned function | Can crash the legacy interpreter | Capture only globals, or use `transpiler2` (the default LuaJIT path) |
| A bare non-call expression used as its own statement does nothing | Lua has no statement form for a discarded value, so it's dropped — with a warning, as of Part 24 checkpoint 3 (previously invisible without `--verbose`). That includes `x \|> f` and `x ?? f()`: the tree-walk interpreter *runs* those, the JIT backend (the default) drops them, so any side effects in `f` are lost there | Assign the result if you need it to run (`var r = x \|> f`), or call something instead |
| `0` and `""` are truthy | Only `nil` and `false` are falsy (inherited from Lua) | Compare explicitly: `IF x != 0 THEN` |
| `FOR..IN` with one loop variable binds the index, not the value | Compiles to Lua's `ipairs()`, index-first | Use two loop variables (`FOR i, v IN arr`), or `arr:forEach(...)` |

---

## Known limitations

- **Cross-module class inheritance works, with one caveat.** `extends
  mod.Class` (Part 24 checkpoint 5) correctly inherits methods, static
  members, and — as long as the subclass doesn't define its own
  constructor — field defaults too, all via Lua's own metatable chain
  at runtime, with no compile-time knowledge of the other module
  needed. The one gap: if the subclass **does** define its own
  constructor, the cross-module ancestor's `var field = default`
  declarations can't be inlined into it (each module compiles in
  isolation, so there's no way to see across the boundary at compile
  time) — the transpiler warns when this happens, and the constructor
  needs to set those fields itself.
- **`MATCH` is value-equality only**, not structural/destructuring
  pattern matching (no matching on table shape, ranges, or guards).
- **`await` is a no-op stub, not real async yet.** `await expr`
  evaluates `expr` synchronously and yields it straight back — there's
  no coroutine or scheduling behind it, and `async func` declarations
  aren't parsed at all yet. Both backends agree on this stub (as of
  Part 24 checkpoint 3), so `.lpp` code that assumes real async will
  compile and run but won't actually suspend anything.
- There is no static type checker yet (see the Part 19 roadmap item in
  `CHANGELOG.md`); type annotations, where they appear in older
  example code, are not currently enforced.
