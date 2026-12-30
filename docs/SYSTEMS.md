# OS development with REV

These experimental x86-64 targets build without the hosted REV runtime.
They support integers, booleans, fixed arrays, scalar structs, functions,
loops, assertions, literal ASCII printing and integer output. Use a
parameterless `fn main()` with no return value. The OS build checks
the subset. Ordinary `rev check` only performs source checking.
Heap containers, dynamic text, floats, threads and OS APIs are unavailable.
Unsupported calls can produce C toolchain errors. Use a small stack.
The examples were built with MinGW-w64 GCC 16.2 on Windows x64.

## Link a kernel component

```powershell
.\rev.exe build --freestanding examples/kernel.rev -o kernel.o
nm -u kernel.o
gcc examples/kernel_host.c kernel.o -o kernel-test.exe
.\kernel-test.exe
```

The object exports `void rev_entry(void)`. Supply an initialized stack,
the target C calling convention and any external functions declared by
the program. The example uses these symbols.

| Symbol | Contract |
|---|---|
| `void rev_console_write(const char *p, size_t n)` | Consume n bytes before returning. |
| `void rev_halt(int line, int column)` | Handle a panic and never return. |
| `int64_t platform_page_count(void)` | Report the host's available page count. |

The example manages the first 256 page indices of a simulated pool and
tests exhaustion and reuse. It does not change physical memory. The C
host is a test adapter. A kernel must supply its own platform hooks,
entry, stack, linker configuration and boot path. Inspect undefined
symbols on each build. Larger arrays may require compiler helpers such
as stack probes or memory copies. The object format follows REV_CC
(COFF for the included Windows example). Use `rev emit-c --freestanding`
to inspect the generated code. No red zone or floating-point register
use is requested for this object target.

## Run a firmware monitor in an emulator

```powershell
.\rev.exe build --uefi examples/firmware.rev -o monitor.efi
python -m pip install pefile unicorn
python tests/firmware_smoke.py monitor.efi
```

The emulator relocates the PE image and supplies simulated UEFI console,
keyboard and memory map services. M reports whole MiB of conventional
memory from a 64 KiB map buffer, T runs an arithmetic self-test, and Q
returns to the caller. A map that cannot fit returns -1. The emulator
uses synthetic values. The test does not boot real firmware or modify a
boot partition. The unsigned example is a UEFI application. It stays
inside boot services and returns to firmware. There is no standalone
operating system, scheduler, virtual memory manager or driver framework.

The firmware table follows the [EDK II UEFI definitions](https://github.com/tianocore/edk2/blob/master/MdePkg/Include/Uefi/UefiSpec.h).
The kernel and firmware files in the preview are build artifacts for
testing. You can try the emulator without changing any machine settings.
