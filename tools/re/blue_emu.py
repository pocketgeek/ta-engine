"""Unicorn harness: TotalA.exe's BLUE TABLE (observe only).

Runs the palette sort 0x4ba920 and the nearest-entry search 0x4ba9d0 on the
game palette for each entry's (r>>1, g>>1, (b>>1)+50), as 0x4baf30 fills the
table, and prints the 256 indices -- compared with src/client/retailwater.h by
tools/re/blue_emu_check.cpp. Nothing from the binary is copied into engine source.
Usage: blue_emu.py <palette.pal>
"""
import sys, struct
sys.path.insert(0, '/home/pocket_geek/TA/tools/re')
import pe
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32
from unicorn.x86_const import UC_X86_REG_ESP, UC_X86_REG_EAX

b = pe.Bin('/home/pocket_geek/ta_install/TotalA.exe')
HEAP, STACK, STOP = 0x11000000, 0x12000000, 0x14000000
u = Uc(UC_ARCH_X86, UC_MODE_32)
u.mem_map(b.base, (len(b.img) + 0xfff) & ~0xfff)
u.mem_write(b.base, bytes(b.img))
for a, n in ((HEAP, 0x10000), (STACK, 0x100000), (STOP, 0x1000)):
    u.mem_map(a, n)
u.mem_write(STOP, b'\xf4')
PAL, SUMS, ORDER = HEAP, HEAP + 0x1000, HEAP + 0x2000
pal = open(sys.argv[1], 'rb').read()[:1024]
u.mem_write(PAL, pal)


def call(fn, *args):
    esp = STACK + 0x80000 - 4 * (len(args) + 1)
    u.mem_write(esp, struct.pack('<%dI' % (len(args) + 1), STOP, *args))
    u.reg_write(UC_X86_REG_ESP, esp)
    u.emu_start(fn, STOP)
    return u.reg_read(UC_X86_REG_EAX) & 0xff


call(0x4ba920, PAL, SUMS, ORDER)
out = []
for i in range(256):
    r, g, bl = pal[4 * i], pal[4 * i + 1], pal[4 * i + 2]
    rgb = (r >> 1) | (g >> 1) << 8 | ((bl >> 1) + 50) << 16
    out.append(call(0x4ba9d0, PAL, SUMS, ORDER, rgb))
print(' '.join(map(str, out)))
