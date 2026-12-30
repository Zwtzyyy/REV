"""Run the built PE in a CPU emulator with mock UEFI services. Requires pefile and unicorn."""
from pathlib import Path
import struct
import sys
import pefile
from unicorn import Uc, UC_ARCH_X86, UC_MODE_64, UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_RCX, UC_X86_REG_RDX, UC_X86_REG_R9, UC_X86_REG_RAX, UC_X86_REG_RSP, UC_X86_REG_RIP

pe = pefile.PE(str(Path(sys.argv[1])))
assert pe.OPTIONAL_HEADER.Subsystem == 10 and pe.FILE_HEADER.Machine == 0x8664
assert not hasattr(pe, 'DIRECTORY_ENTRY_IMPORT') and hasattr(pe, 'DIRECTORY_ENTRY_BASERELOC')
base = 0x400000
image = pe.get_memory_mapped_image(ImageBase=base)
cpu = Uc(UC_ARCH_X86, UC_MODE_64)
cpu.mem_map(base, (pe.OPTIONAL_HEADER.SizeOfImage+4095)&~4095)
cpu.mem_write(base, bytes(image))
cpu.mem_map(0x10000, 0x30000)

def put(addr, value):
    cpu.mem_write(addr, struct.pack('<Q', value))

put(0x10000+48, 0x11000)
put(0x10000+64, 0x12000)
put(0x10000+96, 0x13000)
put(0x11008, 0x14000)
put(0x11010, 0x777)
put(0x12008, 0x14010)
put(0x13000+56, 0x14020)
put(0x13000+96, 0x14030)
put(0x13000+216, 0x14040)
for offset in range(0, 0x50, 16):
    cpu.mem_write(0x14000+offset, b'\xc3')
keys = iter('mtq')
output = []

def service(uc, pc, size, data):
    cx, dx = uc.reg_read(UC_X86_REG_RCX), uc.reg_read(UC_X86_REG_RDX)
    if pc == 0x14000:
        uc.mem_write(dx, struct.pack('<HH', 0, ord(next(keys))))
    elif pc == 0x14010:
        for i in range(128):
            ch = int.from_bytes(uc.mem_read(dx+2*i, 2), 'little')
            if not ch:
                break
            output.append(chr(ch))
    elif pc == 0x14020:
        put(cx, 96)
        put(uc.reg_read(UC_X86_REG_R9), 48)
        put(dx, 7)
        put(dx+24, 2048*256)
        put(dx+48, 4)
        put(dx+72, 300)
    elif pc == 0x14030:
        assert cx == 1
    else:
        raise AssertionError('unexpected firmware exit')
    uc.reg_write(UC_X86_REG_RAX, 0)

cpu.hook_add(UC_HOOK_CODE, service, begin=0x14000, end=0x14040)
cpu.reg_write(UC_X86_REG_RCX, 1)
cpu.reg_write(UC_X86_REG_RDX, 0x10000)
cpu.reg_write(UC_X86_REG_RSP, 0x3ff08)
put(0x3ff08, 0x18000)
cpu.emu_start(base+pe.OPTIONAL_HEADER.AddressOfEntryPoint, 0x18000, count=500000)
assert cpu.reg_read(UC_X86_REG_RIP) == 0x18000 and cpu.reg_read(UC_X86_REG_RAX) == 0
text = ''.join(output)
print(text)
assert 'Conventional memory (MiB) 2048' in text and 'Self-test passed 5050' in text
