"""Rotate running order and verify every result. Usage: python bench/compare.py"""
import argparse
import statistics
import subprocess
import tempfile
from bench import HERE, EXE, REV, Path, run

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--baseline", type=Path, help="Older REV compiler")
    parser.add_argument("--blood-dir", type=Path, help="Folder containing equivalent prebuilt collatz and replace executables")
    args = parser.parse_args()
    if args.runs < 1:
        parser.error("--runs must be positive")
    with tempfile.TemporaryDirectory() as tmp:
        for name in ("replace", "collatz"):
            builds = {
                "REV": [REV, "build", HERE / (name+".rev")],
                "C++": ["g++", "-O3", "-s", *(["-static"] if EXE else []), HERE / (name+".cpp")],
                "Rust": ["rustc", "-C", "opt-level=3", "-C", "strip=symbols", HERE / (name+".rs")],
            }
            if args.baseline:
                builds["previous"] = [args.baseline.resolve(), "build", HERE / (name+".rev")]
            programs = {}
            for lang, command in builds.items():
                dest = Path(tmp) / (lang+EXE)
                subprocess.run([*command, "-o", dest], check=True)
                programs[lang] = dest
            if args.blood_dir:
                programs["Blood"] = args.blood_dir.resolve() / (name + EXE)
            rows = {k: [] for k in programs}
            keys = list(rows)
            expected = None
            for _ in range(args.runs):
                for key in keys:
                    t, mem, answer = run(programs[key])
                    if expected is None:
                        expected = answer
                    if not expected or answer != expected:
                        raise SystemExit(f"{name} {key} mismatch {answer!r} vs {expected!r}")
                    rows[key].append((1000*t, mem))
                keys = keys[1:]+keys[:1]
            print(name, "output", expected)
            for key, samples in rows.items():
                ms, mb = map(statistics.median, zip(*samples))
                print(f"{key:10s} {ms:8.2f} ms  {mb:6.1f} MB  {programs[key].stat().st_size:8d} bytes")

if __name__ == "__main__":
    main()
