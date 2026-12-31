"""Builds a REV folder that needs nothing installed: python tools/portable.py

Copies rev.exe and the few files of the local MinGW-w64 GCC that REV uses into
target/portable/rev, then zips it. Windows only. The headers are the ones that
the programs in this repository open, so C libraries of your own still need a
full GCC. Nothing is published by this script.
"""
import concurrent.futures, os, re, shutil, subprocess, sys, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
REV = ROOT / "target/release/rev.exe"
OUT = ROOT / "target/portable/rev"
TARGET = "x86_64-w64-mingw32"
# What a plain C program links, then what REV asks for by name.
LIBS = """mingw32 moldname mingwex msvcrt ucrt ucrtbase pthread winpthread kernel32 advapi32 shell32 user32
gdi32 gdiplus msimg32 winmm ws2_32 ole32 oleaut32 uuid windowscodecs comdlg32 comctl32 shlwapi dwmapi
bcrypt crypt32 winhttp iphlpapi psapi version setupapi imm32 opengl32 m""".split()
NOTICE = """This folder contains parts of other projects, unchanged:

GCC {gcc} and its libraries GMP, MPFR, MPC and ISL   https://gcc.gnu.org   GPL-3.0 with the GCC Runtime Library Exception; LGPL-3.0; MIT (ISL)
GNU Binutils                                       https://sourceware.org/binutils   GPL-3.0
MinGW-w64                                          https://www.mingw-w64.org   ZPL-2.1 and others
libiconv, zlib, zstd                               LGPL-2.1, Zlib, BSD-3-Clause

They come from the WinLibs build described in toolchain/version_info.txt,
https://winlibs.com, which also links to the source code of each part.
Programs you build with REV are yours: the runtime exception covers them.
If you pass this folder on, the GPL asks you to offer that source code too.
"""


def used_headers(gcc: Path):
    """Every header that REV's own programs open."""
    skip = {"kernel.rev", "firmware.rev", "webview.rev"}
    sources = [p for d in ("tests", "tests/run", "examples", "bench") for p in (ROOT / d).glob("*.rev") if p.name not in skip]

    def one(p):
        code = subprocess.run([REV, "emit-c", p], capture_output=True, check=True, cwd=ROOT).stdout
        found = subprocess.run([gcc, "-M", "-std=gnu11", "-w", "-x", "c", "-"], input=code, capture_output=True, check=True).stdout.decode()
        return {Path(x).resolve() for x in re.findall(r"\S+\.(?:h|inl|c)\b", found)}

    with concurrent.futures.ThreadPoolExecutor(8) as pool:
        return set().union(*pool.map(one, sources))


def dlls(exe: Path, bins):
    """The DLLs next to GCC that a program needs, and those that they need."""
    left, seen = [exe], {}
    while left:
        text = subprocess.run(["objdump", "-p", left.pop()], capture_output=True, text=True).stdout
        for name in re.findall(r"DLL Name: (\S+)", text):
            at = next((b / name for b in bins if (b / name).is_file()), None)
            if at and name not in seen:
                seen[name] = at
                left.append(at)
    return seen


def main():
    if os.name != "nt":
        sys.exit("this only works on Windows")
    found = shutil.which("gcc")
    if not found or not REV.is_file():
        sys.exit("needs MinGW-w64 GCC on PATH and `cargo build --release` first")
    gcc = Path(found).resolve()
    top = gcc.parent.parent
    version = subprocess.run([gcc, "-dumpfullversion"], capture_output=True, text=True, check=True).stdout.strip()
    shutil.rmtree(OUT.parent, ignore_errors=True)
    tools = OUT / "toolchain"

    def copy(p: Path, to: Path | None = None):
        dest = to or tools / p.relative_to(top)
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(p, dest)

    exec_dir, lib_dir, bin_dir = top / f"libexec/gcc/{TARGET}/{version}", top / f"lib/gcc/{TARGET}/{version}", top / TARGET / "bin"
    for exe in [gcc, exec_dir / "cc1.exe", exec_dir / "collect2.exe", exec_dir / "liblto_plugin.dll", bin_dir / "as.exe", bin_dir / "ld.exe"]:
        copy(exe)
        for name, at in dlls(exe, [exe.parent, top / "bin"]).items():
            copy(at, tools / exe.parent.relative_to(top) / name)
    for p in used_headers(gcc):
        if p.is_relative_to(top):
            copy(p)
    for name in ["crtbegin.o", "crtend.o", "crtfastmath.o", "libgcc.a", "libgcc_eh.a"]:
        copy(lib_dir / name)
    copy(lib_dir / "include/stdint-gcc.h")  # for --freestanding and --uefi
    libs = top / TARGET / "lib"
    for name in ["crt2.o", "default-manifest.o", *[f"lib{x}.a" for x in LIBS]]:
        if (libs / name).is_file():
            copy(libs / name)
    if (top / "version_info.txt").is_file():
        copy(top / "version_info.txt")
    copy(REV, OUT / "rev.exe")
    # The drawing engine, ready compiled: with and without typing, to run and to inspect.
    typing = 'fn main() {\n    var s = ""\n    app("a") { input(mut s) }\n}\n'
    for i, code in enumerate([typing, 'fn main() {\n    app("a") { text("a") }\n}\n']):
        source = OUT.parent / f"warm{i}.rev"
        source.write_text(code)
        env = {**os.environ, "REV_CACHE": str(OUT / "engine")}
        env.pop("REV_CC", None)
        for command in [["build", source, "-o", OUT.parent / "warm.exe"], ["inspect", source]]:
            subprocess.run([OUT / "rev.exe", *command], env=env, check=True, capture_output=True)
        # The same for `rev run`, without opening the window.
        for live in [[], ["--live"]]:
            subprocess.run([OUT / "rev.exe", "run", *live, source], env={**env, "REV_PARTS": "only"}, check=True, capture_output=True)
        source.unlink()
    shutil.rmtree(OUT / "engine/apps")
    for p in (OUT / "engine").glob("gcc-*.txt"):
        p.unlink()
    (OUT.parent / "warm.exe").unlink()
    for name in ["LICENSE", "README.md", "docs/UI.md", "docs/SPEC.md", "examples/tour.rev", "examples/motion.rev"]:
        copy(ROOT / name, OUT / name)
    (OUT / "THIRD-PARTY.txt").write_text(NOTICE.format(gcc=version), encoding="utf-8")
    files = [p for p in OUT.rglob("*") if p.is_file()]
    package = OUT.parent / "rev-windows-x64.zip"
    with zipfile.ZipFile(package, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in files:
            z.write(p, p.relative_to(OUT.parent))
    print(f"{len(files)} files, {sum(p.stat().st_size for p in files) / 1e6:.0f} MB, zip {package.stat().st_size / 1e6:.0f} MB: {package}")


if __name__ == "__main__":
    main()
