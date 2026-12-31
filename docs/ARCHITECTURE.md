# Compiler architecture

The compiler is written in Rust with no third-party crates.

```
source -> lexer -> parser -> check -> own -> prove -> codegen -> C -> GCC/Clang -> exe
                    AST       HIR     HIR
```

| File | Job |
|---|---|
| `src/diag.rs` | Error type and rendering |
| `src/lexer.rs` | Text to tokens; decides which line ends matter |
| `src/ast.rs`, `src/parser.rs` | Tokens to syntax tree; recovers to report several errors |
| `src/ui.rs`, `runtime/view.h` | `app`, `view` and `style`: rewritten into plain calls while parsing; layout, motion and drawing |
| `runtime/picture.h` | pictures, ASCII art, icons and bundled files for `app` |
| `runtime/paint.h` | shapes: edges, rounded boxes, shadows, gradients. No Windows calls |
| `runtime/font.h` | reads TrueType, OpenType, variable and colour fonts |
| `runtime/shape.h` | text: picks fonts, joins and orders letters, breaks lines |
| `runtime/decode.h` | PNG and JPEG, a row at a time |
| `runtime/sound.h`, `runtime/tags.h`, `runtime/pick.h` | playing songs, reading their tags and covers, choosing a folder |
| `runtime/uia.h` | Windows: tells screen readers about the elements, and does what they ask |
| `runtime/unix.h`, `runtime/x11.h` | Linux: files and fonts, the window. Both libraries are loaded at run time |
| `runtime/typing.h`, `runtime/emoji.h` | Linux: the typing box, and emoji fonts made of pictures |
| `src/starter.rev` | the app that `rev new --app` makes |
| `tools/portable.py` | packs REV with the parts of GCC it needs |
| `src/font.rs` | unpacks WOFF and WOFF2 while building |
| `src/hir.rs`, `src/check.rs` | Names, types, mutability; produces a fully typed tree |
| `src/own.rs` | Moves, exclusive access, frozen loops |
| `src/prove.rs` | Range analysis for eliminating redundant checks |
| `src/codegen.rs` | Typed tree to C, including where values are freed |
| `src/parts.rs` | Compiles only what an edit changed, for `run`, `test` and `inspect` |
| `src/live.rs`, `runtime/live.h` | `rev run --live`: swaps in the new program and passes on its variables |
| `src/names.rs` | Gives every package names of its own, before they are looked up |
| `src/packages.rs` | `rev add`: fetches packages with git and finds them for `import` |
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

- `tests/debug.rs`: a debugger follows a real program (needs Node and gdb, else skipped)
- `tests/live.rs`: real windows that take edits, and damaged saved variables
- `tests/packages.rs`: packages from git repositories on the same computer
- `tests/parts.rs`: edits must never give an old result, nor compile too much
- `tests/reader.rs`: reads and uses a real, off-screen window through UI Automation
- `tests/run`: must print exactly its `# expect:` lines
- `tests/panic`: must exit with 101 and the `# panic:` text
- `tests/fail`: must produce exactly its `# error: CODE @ LINE` list

Programs that run are built with `--checked`: UBSan traps, freed memory is
overwritten, and any leaked allocation fails the test.

`python bench/bench.py` compares speed, memory and size against C++.

## Debugging

With `--debug`, codegen writes a `#line` for every line of a function, so gdb knows the
`.rev` file and line, and leaves out what reorders or merges steps. `rev build --map
out.json` does the same for an editor and also writes which C names stand for which
variables and types. `editors/vscode/debug.js` reads that map and drives gdb.

## Native backends and measurements

The C emitter includes the Win32 drawing helpers from `runtime/desktop.h`
for UI programs and `runtime/compute.h` for compute programs. Programs
without these operations do not initialize the desktop or GPU runtime.
See [native APIs](NATIVE.md) and [benchmarks](PERFORMANCE.md).

## Next steps

- Extend regression coverage for bounds proofs and profile checked arithmetic.
- Separate UI state per window and support more layout needs and screen readers on Linux.
- Generalize the fixed compute kernel with typed buffers and explicit dispatch.
- Expand the freestanding ABI with platform allocator interfaces. See [OS targets](SYSTEMS.md).
