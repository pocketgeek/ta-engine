"""Unicorn harness: WHEN TotalA.exe's reclaim pays (observe only).

1. Ground RECLAIM (feature) 0x404ad0, driven wake by wake from its work stage
   (3) to its removal (5) on a synthetic unit, mission and feature type. The
   reclaimer's energy / metal production (+0xbc / +0xd4) is printed after
   every wake: nothing moves while the countdown runs, the removal's 0x4237d0
   adds the feature type's whole energy (+0xec) and metal (+0xf0). A human's
   is the plain sum; a computer's x 0.5 (difficulty 0) / x 0.7 (1).
2. The kind-5 death credit 0x486c9e..0x486d24 (RECLAIMUNIT's only payout):
   (1 - remaining) x buildcostmetal to the last hitter's metal production.

Usage: reclaim_emu.py. Nothing from the binary is copied into engine source.
"""
import sys, struct
sys.path.insert(0, '/home/pocket_geek/TA/tools/re')
import pe
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import (UC_X86_REG_ESP, UC_X86_REG_ECX, UC_X86_REG_EAX, UC_X86_REG_EIP,
                               UC_X86_REG_ESI)

b = pe.Bin('/home/pocket_geek/ta_install/TotalA.exe')
HEAP, STACK, STOP = 0x11000000, 0x12000000, 0x14000000

u = Uc(UC_ARCH_X86, UC_MODE_32)
u.mem_map(b.base, (len(b.img) + 0xfff) & ~0xfff)
u.mem_write(b.base, bytes(b.img))
for a, n in ((HEAP, 0x200000), (STACK, 0x100000), (STOP, 0x1000)):
    u.mem_map(a, n)
u.mem_write(STOP, b'\xf4')
heap = [HEAP]


def alloc(n):
    a = heap[0]; heap[0] += (n + 0xff) & ~0xff
    u.mem_write(a, bytes(n)); return a
def w8(a, v): u.mem_write(a, bytes([v & 0xff]))
def w16(a, v): u.mem_write(a, struct.pack('<H', v & 0xffff))
def w32(a, v): u.mem_write(a, struct.pack('<I', v & 0xffffffff))
def wf(a, v): u.mem_write(a, struct.pack('<f', v))
def r32(a): return struct.unpack('<I', u.mem_read(a, 4))[0]
def rf(a): return struct.unpack('<f', u.mem_read(a, 4))[0]


# Callees stubbed out (callee-clean byte counts from their own `ret n`): the
# feature lookup 0x421da0 answers feature 0; the cell lookup 0x481550 a cell
# holding feature 0; speech, nano-piece, particles, removal, net mode. The
# sleep 0x439e80 runs (it sets the mission's timer +0xa from the game tick).
calls = []
cell = alloc(0x40)
STUBS = {0x421da0: (0xc, 0), 0x47f780: (0xc, 0), 0x43e400: (8, 0),
         0x485070: (4, 0), 0x472200: (0xc, 0), 0x481550: (8, cell), 0x423550: (0xc, 0),
         0x435100: (0, 1)}


def hook(uc, addr, size, _):
    if addr in STUBS:
        pop, ret = STUBS[addr]
        esp = uc.reg_read(UC_X86_REG_ESP)
        back = r32(esp)
        calls.append(addr)
        uc.reg_write(UC_X86_REG_EAX, ret)
        uc.reg_write(UC_X86_REG_ESP, esp + 4 + pop)
        uc.reg_write(UC_X86_REG_EIP, back)
u.hook_add(UC_HOOK_CODE, hook)


def call(fn, args, ecx=0):
    esp = STACK + 0xf0000
    for a in reversed(args):
        esp -= 4; w32(esp, a)
    esp -= 4; w32(esp, STOP)
    u.reg_write(UC_X86_REG_ESP, esp); u.reg_write(UC_X86_REG_ECX, ecx)
    u.emu_start(fn, STOP, count=200000)
    return u.reg_read(UC_X86_REG_EAX)


game = alloc(0x40000)
w32(0x511de8, game)
ftypes = alloc(0x400)
w32(game + 0x1426f, ftypes)     # feature types, 0x100 each
w32(game + 0x14253, 16)         # feature type count
w32(game + 0x14233, 64)         # map width in cells


def feature_reclaim(energy, metal, kind, difficulty):
    w8(ftypes + 0xfe, 0x80)     # reclaimable
    wf(ftypes + 0xec, energy); wf(ftypes + 0xf0, metal)
    w16(cell + 8, 0); w8(cell + 0xc, 0)
    w32(game + 0x37eee, difficulty)
    player = alloc(0x100); w32(player, 1); w8(player + 0x73, kind)
    unit = alloc(0x200); w32(unit + 0xec, player)
    mission = alloc(0x80)
    # The countdown stage 1 installs (0x404bba): ftol(15 - (E + M) x -0.5).
    count = int(15 + 0.5 * (energy + metal))
    w32(mission + 0x36, count)
    w8(mission + 5, 3)
    tick, log = 0, []
    while True:
        w32(game + 0x38a47, tick)
        st = mission + 5
        rc = call(0x404ad0, [unit, mission, 0])
        log.append((tick, u.mem_read(st, 1)[0], r32(mission + 0x36), rf(unit + 0xbc), rf(unit + 0xd4), rc))
        if rc == 5: break
        # 0x43b7c0: 1 steps the stage (0x43b897), 2 stays; either way the
        # next dispatch is the timer the wake set (0x439e80: mission +0xa).
        if rc == 1: w8(st, u.mem_read(st, 1)[0] + 1)
        tick = r32(mission + 0xa)
    return count, log


print('Ground RECLAIM 0x404ad0, stage 3 -> 5: the reclaimer\'s production after each wake')
for e, m, kind, diff, label in ((0.0, 25.0, 1, 2, 'rock 25 M, human'), (250.0, 0.0, 1, 2, 'tree 250 E, human'),
                                (40.0, 564.0, 2, 0, 'wreck 40 E 564 M, computer diff 0'),
                                (40.0, 564.0, 2, 1, 'wreck 40 E 564 M, computer diff 1')):
    count, log = feature_reclaim(e, m, kind, diff)
    paid = [(t, pe_, pm) for t, s, c, pe_, pm, rc in log if pe_ or pm]
    first = paid[0] if paid else None
    print(f'  {label}: countdown {count}, {len(log)} dispatches over {log[-1][0]} ticks')
    for t, s, c, pe_, pm, rc in log:
        if t in (0, 2) or rc != 2 or c <= 2:
            print(f'    tick {t:4d} stage {s} countdown {c:5d} prodE {pe_:8.2f} prodM {pm:8.2f} -> {rc}')
    unpaid = all(pe_ == 0 and pm == 0 for t, s, c, pe_, pm, rc in log[:-1])
    print(f'    paid only on the removal wake: {unpaid}; first payment {first}')

print('Death credit 0x486c9e..0x486d24 (record kind 5): the hitter\'s +0xd4')
rec = alloc(0x20)
for rem, bcm, kind, diff in ((0.0, 100.0, 1, 2), (0.4, 100.0, 1, 2), (1.0, 100.0, 1, 2),
                             (0.0, 2400.0, 2, 0), (0.0, 2400.0, 2, 1), (0.25, 55.0, 2, 1)):
    w32(game + 0x37eee, diff)
    player = alloc(0x100); w32(player, 1); w8(player + 0x73, kind)
    hitter = alloc(0x200); w32(hitter + 0xec, player); wf(hitter + 0xd4, 3.0)
    utype = alloc(0x260); wf(utype + 0x18a, bcm)
    dead = alloc(0x200); w32(dead + 0x92, utype); wf(dead + 0x104, rem); w32(dead + 0xf0, hitter)
    w8(rec + 0xa, 0x50)
    esp = STACK + 0xf0000
    w32(esp + 0x7c, rec)
    u.reg_write(UC_X86_REG_ESP, esp); u.reg_write(UC_X86_REG_ESI, dead)
    u.emu_start(0x486c9e, 0x486d24, count=1000)
    print(f'  remaining {rem:4.2f} bcm {bcm:7.1f} owner kind {kind} diff {diff}: +0xd4 3.0 -> {rf(hitter + 0xd4):9.3f}')
