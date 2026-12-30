# Compiler architecture

The compiler is written in Rust with no third-party crates.

```
source -> lexer -> parser -> check -> own -> codegen -> C -> GCC/Clang -> exe
                    AST       HIR     HIR
```

| File | Job |
|---|---|
| `src/diag.rs` | Error type and rendering |
| `src/lexer.rs` | Text to tokens; decides which line ends matter |
| `src/ast.rs`, `src/parser.rs` | Tokens to syntax tree; recovers to report several errors |
| `src/hir.rs`, `src/check.rs` | Names, types, mutability; produces a fully typed tree |
| `src/own.rs` | Moves, exclusive access, frozen loops |
| `src/codegen.rs` | Typed tree to C, including where values are freed |
| `src/builtins.rs` | Table of library functions written in C |
| `runtime/rev_rt.h` | Small runtime included in each program |
| `src/main.rs` | Command line, runs the C compiler |

## Decisions

**C as the first backend.** It gives mature optimisation and wide platform reach
without a multi-gigabyte LLVM install. Codegen consumes only the typed tree, so
another backend can be added beside it. The cost is that users need a C compiler.

**Generated C must have no undefined behaviour.** Arithmetic uses
`__builtin_*_overflow` or unsigned maths, and every index is checked. Tests build
with UBSan in trap mode.

**Every step goes into a temporary.** C does not define argument evaluation
order; Rev does. Codegen stores each intermediate value in its own C variable, in
order. The optimiser removes them.

**Two-phase arguments.** Values are evaluated first, then borrows are resolved.
`own.rs` and `codegen.rs` must follow the same two phases: that agreement is what
makes the exclusivity check sound. Both use one `Op(kind, args)` node for it.

**Moved means zeroed.** Moving out of a variable zeroes it, and freeing an
all-zero value does nothing. No separate drop flags are needed for values moved on
only some paths. Every future type must keep an all-zero state that is safe to
free.

**Leaving early with `?`.** At that point three sets of values exist: variables,
temporaries, and values evaluated but not yet handed over (such as the first
argument when the second one fails). Codegen tracks all three and frees them.

**`match` becomes `if`/`else`,** not a C `switch`, so `break` still leaves the
loop around it. Enum tags start at 1, because 0 is the moved-out state.

**`restrict` for free.** Exclusive access is proven, so pointer parameters are
marked `restrict`, which C++ code rarely does.

**Internal errors are reported as such.** If the C compiler rejects our output,
that is a Rev bug and the message says so.

## Error codes

`E00xx` syntax, `E01xx` names and types, `E03xx` ownership and mutability.

## Testing

`cargo test` runs every file in:

- `tests/run`: must print exactly its `# expect:` lines
- `tests/panic`: must exit with 101 and the `# panic:` text
- `tests/fail`: must produce exactly its `# error: CODE @ LINE` list

Programs that run are built with `--checked`: UBSan traps, freed memory is
overwritten, and any leaked allocation fails the test.

`python bench/bench.py` compares speed, memory and size against C++.

## Benchmarks

Rev time divided by C++ time, both GCC 16 `-O3` on Windows, best of 3. Rev checks
every index and integer operation; the C++ checks nothing.

| nbody | sieve | strings | collatz | matmul |
|---|---|---|---|---|
| 0.94 | 1.30 | 1.33 | 1.42 | 3.41 |

- Peak memory is within about 3% of C++. Programs are 21 to 24 KB.
- **matmul** is the real weakness. Index and overflow checks inside the inner loop
  stop GCC from vectorising it; with both removed it matches C++.
- **fib** is left out of the table on purpose. Its time swings over 100x with
  optimiser luck (Rev 0.01 s, C++ 0.39 s), so it proves nothing.

## Roadmap

Each stage ends with tests, benchmarks and an updated spec.

1. **Core and ownership.** Done.
   Next on speed: prove loop indexes in range in the compiler and drop those
   checks. This is the fix for matmul.
2. **Enums, `match`, errors, input, files, text.** Done. Speed is unchanged.
3. **Generics, maps, sorting, modules.** What programs past a few hundred lines need.
4. **Calling C libraries.** Opens up windows, graphics and games.
5. **Networking and tasks.** Servers.
6. **`unsafe`, fixed arrays, freestanding mode.** First driver-style code.
7. **A formatter and editor support.**
8. **A direct backend**, if compile time or the C dependency proves a problem.
