![REV](docs/rev.svg)

# REV

REV is a programming language for small, fast desktop apps, created by **Zwtzy**.
Windows, text, animation and pictures are part of the language. There is no
browser inside, no UI library to pick and no garbage collector.

```rev
fn main() {
    var n = 0
    app("Counter", width: 420, height: 260, pad: 24, gap: 16) {
        text("{n}", size: 48)
        button("Add", animate: 200) {
            hover(scale: 1.04)
            on click { n += 1 }
        }
    }
}
```

That is the whole program. It becomes one exe of about 330 KB that needs nothing
installed. The same code makes a Linux app of about
the same size. REV is experimental.

## What is different

**Apps are small.** Peak memory on one Windows 11 PC. *Own* is what the app itself
uses. *Total* also counts Windows' parts: an empty window already takes about 7 MB.

| | Exe | Own | Total |
|---|---:|---:|---:|
| The counter above | 330 KB | 2.0 MB | 9.1 MB |
| The task list from `rev new --app` | 330 KB | 2.5 MB | 13.7 MB |
| `examples/motion.rev`, animated, with live 3D | 350 KB | 2.6 MB | 13.7 MB |

A window where nothing moves uses no CPU. Measure your own with
`bench/view_window.ps1 -Exe app.exe`.

**You can test an app without looking at it.** `rev inspect` runs it with simulated
time, so a script, a test or an AI agent can use it and always gets the same answer:

```powershell
rev inspect main.rev --click Add --click Add --shot after.png
```

```text
app at 0,0 size 420x260
  text "2" at 24,24 size 372x64
  button "Add" at 24,104 size 372x36 scale 1.04 focused
```

**Edits show up in the open app.** `rev run --live main.rev` updates the window each
time you save and keeps its variables. If the edit has a mistake, the old version
stays open.

**Mistakes stop, they do not spread.** Overflow, bad indexes and use after a move
are caught, by the compiler where it can prove them and by a check where it cannot.
There are no lifetimes to write.

**It is fast anyway.** With those checks on, REV beats ordinary C++ in six of the seven
benchmarks below.

## Compared with C++

The same small programs in both languages, built with the same GCC 16.2 at `-O3` on a
Ryzen 9 7900X with Windows 11. Best of 14 runs on 1 January 2027, lower is better:

| | REV | C++ | | REV memory | C++ memory |
|---|---:|---:|---|---:|---:|
| Replace text | **21 ms** | 50 ms | 2.4× faster | **11.7 MB** | 12.6 MB |
| Build 3 million strings | **118 ms** | 279 ms | 2.4× faster | **144 MB** | 310 MB |
| Join 500,000 names | **79 ms** | 174 ms | 2.2× faster | **24.7 MB** | 52.5 MB |
| Multiply matrices | **101 ms** | 123 ms | 1.2× faster | 30.0 MB | **29.4 MB** |
| Find primes (sieve) | **163 ms** | 177 ms | 1.1× faster | **53.8 MB** | 72.0 MB |
| Simulate planets (n-body) | **408 ms** | 435 ms | 1.1× faster | 4.4 MB | 4.4 MB |
| Collatz (whole numbers) | 339 ms | **304 ms** | 12% slower | 4.3 MB | 4.3 MB |

REV loses Collatz because it checks every addition for overflow and C++ does not.

The REV programs are 20 to 24 KB. The C++ ones are 46 to 236 KB, as they carry the C++
library inside so that they also run on any PC.

Here is the join benchmark in full. REV:

```rev
fn main() {
    var names: [str] = []
    for i in 0..500000 { names.push("track-{i}.flac") }
    var total = 0
    for i in 0..24 {
        let catalog = join(names, "\n")
        total += len(catalog)
    }
    print(total)
}
```

C++:

```cpp
#include <cstdio>
#include <string>
#include <vector>

int main() {
    std::vector<std::string> names;
    for (int i = 0; i < 500000; ++i)
        names.push_back("track-" + std::to_string(i) + ".flac");
    long long total = 0;
    for (int i = 0; i < 24; ++i) {
        size_t bytes = names.size() - 1;
        for (const auto& name : names) bytes += name.size();
        std::string catalog;
        catalog.reserve(bytes);
        for (const auto& name : names) {
            if (!catalog.empty()) catalog += '\n';
            catalog += name;
        }
        total += catalog.size();
    }
    std::printf("%lld\n", total);
}
```

What you get without adding anything:

| | REV | C++ |
|---|---|---|
| Number overflow | Stops with the line | Undefined for signed numbers |
| Bad list index | Stops with the line | Undefined with `[]` |
| Use after a move | Does not compile | Compiles |
| Windows, text and animation | In the language | Pick a library |
| Tests | In the language | Pick a library |
| Libraries, tools and experts | Very few, it is new | Decades of them |
| Platforms | Windows and Linux on x64 | Nearly everything |

**Be fair to C++.** These are small programs written the ordinary way, and a C++ expert
could make most of the C++ ones faster. They show what each language gives you without
that work, not that REV wins everywhere. Rust is also faster than REV on Collatz (271
against 341 ms) and slower on replacing text (50 against 23 ms).

Run them yourself with `python bench/bench.py 7`. The code is in [`bench/`](bench), and
[the performance notes](docs/PERFORMANCE.md) explain the one result we leave out.

## Try it on Windows x64

You need Rust and MinGW-w64 GCC on PATH to build REV itself:

```powershell
cargo build --release
target/release/rev.exe new hello --app
target/release/rev.exe run hello/main.rev
target/release/rev.exe test hello/main.rev
```

The first app takes several seconds to build. After that `rev build` takes about one
second, and `rev run` compiles only the parts you changed, in about half a second.

`python tools/portable.py` packs REV and the parts of GCC it needs into a folder of
about 95 MB that runs on a PC with nothing installed.

`rev add user/repo` adds [a package](docs/SPEC.md#packages) from GitHub, at a fixed version.

Without `--app`, `rev new` makes a console program. `rev doctor` checks your setup,
and `cargo test --release` runs REV's own tests. Set `REV_CC` to choose a C compiler.
[The language tour](examples/tour.rev) shows the rest of the language.

## On Linux

You need Rust and GCC, and then `cargo build --release`. There are no other packages to
install: a built app finds the desktop's X11 and font libraries when it starts, and it
runs on Wayland through XWayland. Playing sound and `--live` are Windows only for now.
Linux is new and has been tested on one Arch system, so expect rough edges.

## Not there yet

Apps on macOS, screen readers on Linux, and a language
server for editors other than VS Code. The syntax can still change. Do not trust REV with anything important yet.

## Language resources

[UI and animation](docs/UI.md) · [OS development](docs/SYSTEMS.md) · [Native development](docs/NATIVE.md) · [Language draft](docs/SPEC.md) ·
[Compiler design](docs/ARCHITECTURE.md) · [Measurements](docs/PERFORMANCE.md)

The [VS Code extension](editors/vscode/README.md) shows errors while you type,
suggestions, and buttons to run, test and look at an app. To install it, run
`python tools/vsix.py` and then `code --install-extension target/rev-vscode.vsix`.

## License

Copyright (c) 2026 Zwtzy. [MIT](LICENSE). Keep the copyright and permission
notice with copies or substantial portions of REV, including modified copies.

## Editor integration

`rev check --json main.rev` writes one JSON object with file, ok and diagnostics.
Lines and character columns start at one. Byte offsets start at zero and end is
exclusive. Import parse errors point to the import statement.
