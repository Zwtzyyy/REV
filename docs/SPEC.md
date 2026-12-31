# The Rev language specification

Draft. This document covers the core language. See [native development](NATIVE.md)
for desktop, compute, byte packing and synchronization. The compiler is experimental.

## 1. Principles

1. **Safe by default.** Safe code cannot read freed memory, index out of
   bounds, or silently overflow an integer.
2. **No hidden runtime.** No garbage collector, no reference counting behind
   your back, no background threads. Memory is freed at a point you can see.
3. **One simple memory rule set.** No lifetime annotations, ever.
4. **Strict beats clever.** No implicit conversions, no shadowing, no unused
   expression values.
5. **Errors teach.** A compile error says what went wrong, where, and what to do.

## 2. Lexical structure

- Source is UTF-8. Identifiers are ASCII: `[A-Za-z_][A-Za-z0-9_]*`.
- `#` starts a comment that runs to the end of the line.
- A statement ends at the end of its line. Inside `( )` and `[ ]` line breaks
  are ignored. To continue a line elsewhere, end it with an operator or comma.
- Integers: `42`, `1_000_000`, `0xff`, `0b1010`. Floats: `1.5`, `2.0e-3`.
- Strings: `"text"` with escapes `\n \t \r \0 \\ \"`. `{expr}` interpolates;
  write `{{` and `}}` for literal braces.

Keywords: `and break continue else enum false fn for if in let match mut not or own
return struct true var while`

Reserved for later: `as async await const defer extern impl import pub trait
type unsafe`

## 3. Types

| Type | Meaning | On assignment |
|---|---|---|
| `int` | 64-bit signed; same type as `i64` | copied |
| `i8 i16 i32 i64`, `u8 u16 u32 u64` | sized integers | copied |
| `float`, `f32` | 64-bit and 32-bit IEEE floats | copied |
| `bool` | `true` or `false` | copied |
| `str` | UTF-8 text | moved |
| `[T]` | growable list | moved |
| `struct`, `enum` | user type | copied if everything inside is copied, else moved |
| `Option[T]` | `some(value)` or `none` | as `T` |
| `Result[T]` | `ok(value)` or `error(message)` | moved |
| `Result` | `ok()` or `error(message)` | moved |

An integer literal takes the number type its context needs (so `2 * x` works when
`x` is a float), otherwise `int`. A literal that does not fit is a compile error.
There are no implicit conversions; convert
by calling the type: `u8(n)`, `float(n)`, `int(x)`, `str(n)`.
Integer conversions panic if the value does not fit. Float to integer truncates
toward zero and panics on NaN or out-of-range values.

```
struct Player {
    name: str
    hp: int
}
let p = Player(name: "Ada", hp: 10)
```

Every field must be given.

```
enum Shape {
    circle(radius: float)
    box(width: float, height: float)
    empty
}
let s = Shape.box(2, 3.5)
```

An enum value is exactly one of its variants. Values are given in order. Enums
whose variants hold nothing can be compared with `==`.

A type cannot contain itself directly, but it can contain a list of itself.

## 4. Declarations and statements

```
let x = 1            # never changes
var y = 2            # can change
let xs: [int] = []   # annotation, needed only where nothing can be inferred

fn add(a: int, b: int) -> int {
    return a + b
}
```

Every variable is initialised when declared. A name cannot be redeclared while
it is still visible. Functions may be used before they are defined. Execution
starts at `fn main()`. A function with a return type must return on every path.

Statements: `if / else if / else`, `while cond { }`, `for i in a..b { }`
(excludes `b`), `for i in a..=b { }` (includes `b`), `for item in list { }`,
`break`, `continue`, `return`, assignment, compound assignment, calls, `match`.

```
match s {
    circle(r) { print(r) }
    box(w, _) { print(w) }
    empty { }
}
```

`match` works on enums, `Option`, `Result`, integers and `str`. Every case must
be handled, or there must be an `else`. Cases may share a block: `1, 2 { }`.

- Matching a variable **looks inside** it: names refer to parts of it, and while a
  case names a part that moves, the variable cannot be changed.
- Matching a fresh value, or `match own x`, **takes it apart**: names own the parts.

## 5. Expressions

Precedence, loosest first:

1. `or`
2. `and`
3. `not`
4. `== != < <= > >=` (cannot be chained)
5. `|`
6. `^`
7. `&`
8. `<< >>`
9. `+ - +% -%`
10. `* / % *%`
11. unary `- ~`
12. call, `.field`, `[index]`, `?`

- `+ - *` and unary `-` on integers **panic on overflow, in every build mode**.
  `+% -% *%` wrap instead.
- `/` truncates toward zero, `%` takes the sign of the left side. Dividing by
  zero panics, as does the smallest signed value divided by -1 (its remainder
  is 0).
- Shifts panic if the amount is negative or at least the bit width.
- `+` joins strings; `==`, `!=`, `<`, `<=`, `>` and `>=` compare them by content.
  Order goes by character number, so `"Z" < "a"`.
- `if cond { a } else { b }` is a value anywhere a value is needed, with one value of
  the same type on each side. Only that side is evaluated. `else if` works too. Put
  it in parentheses to use an operator on it.
- `and` / `or` evaluate the right side only when needed.
- `x.f(y)` means `f(x, y)`.

**Evaluation order** is defined. Operands and arguments are evaluated left to
right. Borrows (section 6) are taken after all of them have been evaluated, so
`xs.push(xs[0])` is fine. In `a = b` and `a += b`, `b` is evaluated first.

```
let label = if count == 1 { "song" } else { "{count} songs" }
songs.sort(by: [artist, -year, title])
```

`sort(mut list)` orders numbers, `bool` and `str`. A list of structs is sorted
`by` one field or several, the most important first. `-` puts the largest first, and
`at.x` is a field of a field. Items that are equal keep their order.

Built in: `print(...)`, `len(x)`, `push(mut list, v)`, `pop(mut list)`,
`remove(mut list, index)`, `clone(x)`, `assert(cond)`, `sqrt(x)`, and the library
in section 8. The length of a `str` is in bytes.

## 6. Memory

**Rule 1: one owner.** Each `str`, list, or struct holding one has exactly one
owner. It is freed when the owner's block ends or the owner is reassigned.
Variables are freed in reverse order of declaration.

**Rule 2: assigning moves.** `let b = a` hands the value to `b`; using `a`
afterwards is a compile error. Use `clone(a)` for a second copy. You cannot move
something out of a list element or a struct field.

**Rule 3: functions borrow.** The signature says what a function may do:

| Parameter | The function may | Call |
|---|---|---|
| `x: T` | read it | `f(x)` |
| `mut x: T` | read and change it | `f(mut x)` |
| `own x: T` | keep it | `f(x)`; the caller loses `x` |

`mut` is written at the call too, so changes are visible where they happen. The
one exception is method style: in `xs.push(1)`, `xs` is borrowed as `push` asks.

**Rule 4: a changer has exclusive access.** While a value is lent as `mut`, no
other argument of that call may borrow it or part of it. Different fields of one
struct count as separate; different elements of one list do not. While a `for`
loop walks a list, that list cannot be changed.

### Why no lifetimes are needed

A borrow exists only as a parameter, a `for` variable or a name in a `match` case. It cannot be stored in
a struct, put in a list, assigned to a variable or returned. So a borrow can
never outlive its owner, and checking needs only one function at a time.

The cost: you cannot return a reference into a data structure. Use an index, or
pass the work in as a function.

## 7. Errors

There is no null and there are no exceptions. Something that may be missing is an
`Option`; something that may fail is a `Result`, whose error is a message.

- `value?` gives the value inside. On `none` or `error` it leaves the function at
  once, returning that. The function must return the same kind of type.
- `value.get_or(fallback)` gives the value or the fallback, which is always
  evaluated.
- Ignoring a `Result` is a compile error.
- A function returning plain `Result` may simply end; that means `ok()`.
- `main` may return `Result`. An error is printed to stderr with exit code 1.

Use these for things that can go wrong in a correct program. Panics are for bugs.

### Panics

A failed runtime check prints a message with file, line and column to stderr and
ends the process with exit code 101. Panics cannot be caught; nothing is freed
first, as the operating system reclaims it.

## 8. Library

A program may define its own function with any of these names. Paths and text are
UTF-8 on every system.

| Call | Result |
|---|---|
| `input(prompt)` | `Option[str]`: one line, `none` at the end of input |
| `args()` | `[str]`: the command line, without the program name |
| `read_file(path)` | `Result[str]` |
| `write_file(path, text)` | `Result`; replaces the file |
| `file_exists(path)` | `bool`; also true for things that exist but cannot be opened |
| `file_append(path, text)`, `file_delete(path)` | `Result` |
| `list_dir(path)` | `Result[[str]]`: names of files and folders, in no fixed order |
| `is_dir(path)` | `bool` |
| `make_dir(path)` | `Result`; also makes the folders above it, and is fine if it exists |
| `env(name)` | `Option[str]` |
| `clock()` | `float`: seconds, for measuring elapsed time |
| `random(low, high)` | `int`, both ends included; not for secrets |
| `parse_int(s)`, `parse_float(s)` | `Option`; spaces around the number are fine |
| `split(s, separator)`, `lines(s)` | `[str]` |
| `join(list, separator)` | `str` |
| `trim(s)`, `replace(s, old, new)` | `str` |
| `lower(s)`, `upper(s)` | `str`; letters of every alphabet that change one to one, so not `ß` |
| `slice(s, from, to)` | `str`; byte positions, panics if out of range or inside a character |
| `strip_prefix(s, prefix)` | `Option[str]` |
| `contains`, `starts_with`, `ends_with` | `bool` |

### Packages

`rev add user/repo` fetches a package from GitHub into `packages/`, together with the
packages it needs. An https address or a folder with a git repository works too, and
`@v1` after it picks a tag, a branch or a commit. Then `import "name"` finds
`packages/name/name.rev` or `lib.rev`, in the folder of the file or one around it. A
file of that name next to it wins. The name is that of the repository, without a
leading `rev-`.

Each package keeps its names to itself, so two of them can define the same one. In a
program that imports `greet`, `greet.word()`, `greet.Item` and `style: greet.pill`
always mean those of the package. `word()` works as well if nothing else has that
name: your own names come first, then what is built in, then those of packages. If two
packages have it, REV asks which one you mean. In code a `-` in the name of a package
is written as `_`. Files imported by path are part of the same program or package and
share their names. `rev test` runs only your own tests.

`rev.packages` lists the exact commit of each. Keep it with your code: `rev add` alone
fetches those same versions on another computer. To publish a package, push a git
repository with a `lib.rev`. Adding a package runs nothing, but your program
runs its code with all your rights, so add only what you trust.

### Local networking

`tcp_listen_local(port: int) -> Result[int]` binds IPv4 loopback only
(`127.0.0.1`). The valid port range is 0 through 65535. Use `tcp_accept`
and `tcp_close` as with `tcp_listen`, which binds all IPv4 interfaces.
Other processes on the same machine can still connect.

## 9. Known gaps

- Unbounded recursion ends in an operating-system stack overflow. The guard page
  stops it, but there is no Rev error message.
- Closures remain incomplete.
- `Result` errors are plain text only.
- Hosted programs require a C library. [OS targets](SYSTEMS.md) use a reduced subset.

## 10. Design direction (not implemented)

- **Own error types**: `Result[T, E]`.
- **Traits** extending the current generic functions and structs.
- **Namespaced modules** and visibility.
- **Slices** as borrow-only parameters alongside fixed arrays `[T: N]`.
- **Shared data**: `Box[T]`, and `Shared[T]` with visible reference counting.
- **Low-level control** beyond current unsafe blocks and extern calls, including volatile access and struct layout control.
- **Kernel integration** with explicit allocator interfaces and driver support.
- **Concurrency** with typed synchronization handles and structured cancellation.

Open questions: how much borrow-only parameters restrict real iterator and
parser code; whether a stack-depth check is worth its cost.
