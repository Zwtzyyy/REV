![REV](docs/rev.svg)

# REV · private developer preview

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

The preview archive includes rev.exe, Darkroom.exe and Studio.exe. Extract
the archive and run Studio.exe to try the native renderer. Choose GPU to
initialize OpenCL. The CPU path works without a GPU driver.

For compilation, install a MinGW-w64 GCC toolchain on PATH. The tested
version is GCC 16.2. Set REV_CC to select another compatible C compiler.
Run these commands from the extracted directory in PowerShell.

```powershell
.\rev.exe doctor
.\rev.exe new hello
.\rev.exe run hello/main.rev
.\rev.exe test hello/main.rev
.\rev.exe build --windowed examples/studio.rev -o MyStudio.exe
```

Building REV itself requires Rust and Cargo. From a source checkout, run
`cargo build --release` and use `target/release/rev.exe` in place of
`.\rev.exe`. Run `cargo test --release` for the language suites.

## Native creative software

![Darkroom in REV](docs/darkroom.png)

Open Darkroom.exe to try the built-in artwork or load an image.
Use Export PNG to keep your edits before closing or opening a new file.
[Image API and limitations](docs/DARKROOM.md)

## Explore the runtime

![Studio rendering the Islands preset with the Mint palette](docs/studio.png)

| Try | What it shows |
|---|---|
| `examples/darkroom.rev` | Photo adjustments, presets, undo and full-size PNG export |
| `examples/kernel.rev` | Freestanding page-pool bookkeeping and C platform hooks |
| `examples/firmware.rev` | An x64 UEFI console and memory map query |
| `examples/tour.rev` | Read, mutate and transfer ownership |
| `examples/todo.rev` | A command-line app |
| `examples/studio.rev` | Native Windows controls, a pixel canvas and CPU/GPU switching |
| `examples/compute.rev` | Compare CPU and OpenCL output byte for byte |

[OS development](docs/SYSTEMS.md) · [Native development](docs/NATIVE.md) · [Language draft](docs/SPEC.md) ·
[Compiler design](docs/ARCHITECTURE.md) · [Measurements](docs/PERFORMANCE.md)

For local VS Code highlighting and snippets, run
`code --extensionDevelopmentPath="$PWD/editors/vscode" .` in PowerShell.
The editor package is a development preview. It does not include a language server.

## Priorities

Measure time, shipped size and whole-app memory together. Keep checks unless
the compiler proves an operation safe. Focus on creative desktop applications and OS components. General GPU
kernels, a complete kernel environment and cross-platform desktop support
remain future work.

## License

Copyright (c) 2026 Zwtzy. [MIT](LICENSE). Keep the copyright and permission
notice with copies or substantial portions of REV, including modified copies.
