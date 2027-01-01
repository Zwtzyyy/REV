# Comparing REV programs

Local Windows x64 sample, 30 December 2026. Median elapsed time over five runs,
including process startup. The harness rotates order, measures peak working
set on Windows and checks each program's printed result against the others.
These numbers apply to these implementations and this machine.

| Workload | REV | Previous REV (1b6330e) | Blood | C++ | Rust |
|---|---:|---:|---:|---:|---:|
| Single-byte replace | 23.10 ms | 235.29 ms | 26.50 ms | 58.87 ms | 50.63 ms |
| Collatz | 393.60 ms | 389.88 ms | 405.14 ms | 323.25 ms | 265.99 ms |

| Peak working set | REV | Previous REV | Blood | C++ | Rust |
|---|---:|---:|---:|---:|---:|
| Replace | 11.7 MB | 12.1 MB | 11.2 MB | 12.4 MB | 12.5 MB |
| Collatz | 4.3 MB | 4.3 MB | 4.4 MB | 4.3 MB | 4.4 MB |

The replacement program doubles a 13-byte path 18 times and processes it 24
times. REV and Blood use string replacement. C++ and Rust operate on cloned
byte storage. The checksum samples one byte per iteration plus length. It
does not check the entire result. Collatz searches starts below 3 million.
Small differences can be noise. The checks and runtime linkage differ.
REV's replace executable grew from 23,040 to 23,552 bytes.

## Reproduce from the source checkout

Use GCC and G++ 16.2, rustc 1.100.1, Python 3 and Cargo. Blood 0.0.28
requires a working Windows LLVM and MSVC environment. These commands use
PowerShell. Set BLOOD_CC to your Clang executable if necessary.

```powershell
cargo build --release
$env:BLOOD_CPU = 'generic'
Push-Location bench/blood
blood build collatz.main --offline --release --opt 3 -o ../../target/collatz.exe
blood build replace.main --offline --release --opt 3 -o ../../target/replace.exe
Pop-Location
python -B bench/compare.py --blood-dir target
```

Omit --blood-dir for the three-language run. Add --baseline followed by a
previous rev.exe to compare revisions. The harness uses ordinary REV release
builds, G++ -O3 with static linkage on Windows and rustc opt-level=3 with
symbols stripped. For the larger C++ suite use python bench/bench.py 5,
which reports the fastest run instead of the median.

Two runs of `python bench/bench.py 7` on 1 January 2027, on a Ryzen 9 7900X. Each line
is the better of the two for each language. A ratio below 1 means REV was faster:

```text
             Rev s   C++ s  ratio   Rev MB   C++ MB   Rev KB   C++ KB   (time, peak memory, file size)
collatz      0.339   0.304   1.12      4.3      4.3       20       46
fib          0.010   0.401   0.02      4.3      4.3       23       47
join         0.079   0.174   0.45     24.7     52.5       24      236
matmul       0.101   0.123   0.82     30.0     29.4       24      232
nbody        0.408   0.435   0.94      4.4      4.4       24      163
replace      0.021   0.050   0.42     11.7     12.6       24      231
sieve        0.163   0.177   0.92     53.8     72.0       20      231
strings      0.118   0.279   0.42    144.0    309.6       22      235
```

`python bench/compare.py` on the same day, median of five runs: replacing text took REV
22.85, C++ 53.37 and Rust 49.84 ms. Collatz took REV 341.49, C++ 304.41 and Rust 271.22 ms.

Do not count `fib`. Both programs make the same calls, but GCC happens to notice in
one of them that most of the calls repeat, and skips them. That is luck, not speed.

Collatz is behind because REV checks every addition for overflow and C++ does not.

These are small programs, written the ordinary way in both languages and built with
the same GCC. A C++ expert could make most of the C++ ones faster, for example by
asking for memory in advance or promising that two lists never overlap. What they
show is what each language gives you without that work.

Two things the compiler does for loops like these: a multiplication and addition
by constants is checked with one comparison, and a loop that adds up scaled rows
runs four rows at a time. REV can do the second because two lists never share
memory. The additions keep their order, so results are the same to the last bit.

## GPU measurement

Run `rev run examples/compute.rev`. The timer excludes device setup and
OpenCL kernel compilation. The GPU measurement includes dispatch and host
readback. CPU and GPU must produce identical bytes. On this RTX 5070 a
1,600 × 1,000 test took 67.95 ms on CPU and 10.91 ms on GPU in one run.

## Build time

The drawing engine is the same for every app, so REV compiles it once and keeps it
in `%LOCALAPPDATA%\rev\cache`, or in the folder named by `REV_CACHE`. It is compiled
again when the engine, the options or the C compiler change. On 31 December 2026
`examples/motion.rev` went from 5.6 to 0.85 seconds. `--checked` and `--native` still
compile everything together.

`rev run`, `rev test` and `rev inspect` also cut the program itself into
parts and compile only the parts that an edit changed. Time until the program is
ready to start, on the same day and computer:

| Change | `examples/motion.rev` | An app of 11 parts |
|---|---|---|
| Nothing | 2 ms | 6 ms |
| A line added at the top | 0.22 s | 0.23 s |
| One number in a view | 0.49 to 0.53 s | 0.51 to 0.59 s |

About 0.14 s of each compile is GCC starting, and linking takes about 0.15 s. Windows
took up to a further 1.3 s to start a program file it had not seen before.
A program built from parts can be slower, as GCC cannot optimise across them: from 0
to 60% in seven programs under `bench/`. Use `rev build` for programs you give to
others and for benchmarks. `REV_PARTS=1` shows what was compiled.

`rev run --live` took 1.6 to 1.8 s from saving to the new window in a music player of
1,100 lines, for changes of one number in a view.

## Windows UI memory budget

Target below 45,000,000 bytes for both peak private commit and summed
working sets of the entire application process tree. Use a disposable test
instance of a native REV window. Install psutil and pywin32, then run
`python bench/ui_memory.py path/to/app.exe` with optional numeric button IDs.
The harness starts the app suspended inside a Windows job, shows the window
offscreen, drives the specified buttons, resizes and closes it. An exit
code of 1 indicates an exceeded budget or a failed measurement.

Windows records peak job commit. Working sets are sampled about every 10 ms
with an additional peak counter for the root. Shared pages may be counted
multiple times and short helper-process peaks may be missed. GPU memory
and external services are outside the measurement. Test each real workload.
WebView2 and GPU compute are optional and exceed this target in local tests.
