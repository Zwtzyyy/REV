![REV](docs/rev.svg)

# REV

REV is a native programming language created by **Zwtzy**. It uses explicit mutation,
checked integer arithmetic and ownership without lifetime annotations or a
garbage collector. It compiles through C. The compiler and safety checks
are experimental.

```rev
fn double(x: int) -> int {
    return x * 2
}

test "double" {
    assert(double(21) == 42)
}

fn main() {
    print("Hello from REV", double(21))
}
```

## Get started on Windows x64

Install Rust, Cargo and MinGW-w64 GCC on PATH. From the repository root
in PowerShell, build the compiler and run a starter project.

```powershell
cargo build --release
target/release/rev.exe doctor
target/release/rev.exe new hello
target/release/rev.exe run hello/main.rev
target/release/rev.exe test hello/main.rev
```

Run `cargo test --release` for the language suites. Set `REV_CC` to choose
a compatible C compiler. See [the language tour](examples/tour.rev) for
ownership, mutation and iteration.

## Language resources

[UI and animation](docs/UI.md) · [OS development](docs/SYSTEMS.md) · [Native development](docs/NATIVE.md) · [Language draft](docs/SPEC.md) ·
[Compiler design](docs/ARCHITECTURE.md) · [Measurements](docs/PERFORMANCE.md)

For local VS Code highlighting and snippets, run
`code --extensionDevelopmentPath="$PWD/editors/vscode" .` in PowerShell.
The editor package is a development preview. It does not include a language server.

## License

Copyright (c) 2026 Zwtzy. [MIT](LICENSE). Keep the copyright and permission
notice with copies or substantial portions of REV, including modified copies.

## Editor integration

`rev check --json main.rev` writes one JSON object with file, ok and diagnostics.
Lines and character columns start at one. Byte offsets start at zero and end is
exclusive. Import parse errors point to the import statement.
