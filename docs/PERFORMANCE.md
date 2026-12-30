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

## GPU measurement

Run `rev run examples/compute.rev`. The timer excludes device setup and
OpenCL kernel compilation. The GPU measurement includes dispatch and host
readback. CPU and GPU must produce identical bytes. On this RTX 5070 a
1,600 × 1,000 test took 67.95 ms on CPU and 10.91 ms on GPU in one run.
Studio's working set was about 15 MB before OpenCL and 149 MB after loading
the GPU driver. Switching back to CPU leaves the OpenCL context cached.
