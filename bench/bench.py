"""Compares Rev with C++ (same GCC, same -O3). Usage: python bench/bench.py [runs]

Rev may eliminate checks when it proves operations safe. The C++ programs\nuse ordinary optimized builds. Times are the best of several runs, taken one at a time.
"""
import ctypes, os, subprocess, sys, tempfile, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
EXE = ".exe" if os.name == "nt" else ""
REV = HERE.parent / "target" / "release" / f"rev{EXE}"


def peak_memory(p):
    """Peak memory of a finished process in MB (Windows only)."""
    if os.name != "nt":
        return float("nan")
    info = (ctypes.c_size_t * 10)()
    ctypes.windll.psapi.GetProcessMemoryInfo(ctypes.c_void_p(int(p._handle)), info, ctypes.sizeof(info))
    return info[1] / 1e6


def run(exe):
    start = time.perf_counter()
    p = subprocess.Popen([exe], stdout=subprocess.PIPE, text=True)
    out = p.stdout.read().strip()
    p.wait()
    if p.returncode:
        sys.exit(f"{exe} exited with {p.returncode}")
    return time.perf_counter() - start, peak_memory(p), out


def main():
    runs = int(sys.argv[1]) if len(sys.argv) > 1 else 5
    print(f"{'':10}{'Rev s':>8}{'C++ s':>8}{'ratio':>7}{'Rev MB':>9}{'C++ MB':>9}{'Rev KB':>9}{'C++ KB':>9}   (time, peak memory, file size)")
    with tempfile.TemporaryDirectory() as d:
        for src in sorted(HERE.glob("*.rev")):
            a, b = Path(d) / f"{src.stem}_rev{EXE}", Path(d) / f"{src.stem}_cpp{EXE}"
            subprocess.run([REV, "build", src, "-o", a], check=True)
            static = ["-static"] if os.name == "nt" else []
            subprocess.run(["g++", "-O3", "-s", "-ffp-contract=off", "-fno-math-errno", *static, src.with_suffix(".cpp"), "-o", b], check=True)
            rs, cs = [], []
            for _ in range(runs):  # alternate, so slow moments hit both
                rs.append(run(a))
                cs.append(run(b))
                if rs[-1][2] != cs[-1][2]:
                    sys.exit(f"{src.stem}: different answers: {rs[-1][2]} / {cs[-1][2]}")
            r, c = min(rs), min(cs)
            print(f"{src.stem:10}{r[0]:8.3f}{c[0]:8.3f}{r[0] / c[0]:7.2f}{r[1]:9.1f}{c[1]:9.1f}{a.stat().st_size / 1e3:9.0f}{b.stat().st_size / 1e3:9.0f}", flush=True)


if __name__ == "__main__":
    main()
