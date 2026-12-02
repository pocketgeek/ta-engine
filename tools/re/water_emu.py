"""Unicorn harness: TotalA.exe's deadly water (observe only).

Runs the unit update's water block 0x48aed3..0x48af37 on a synthetic game, rules
and unit, and the damage record 0x489bb0 -> 0x489ce0 it calls, and prints what
they do next to src/sim/retaildeath.h's retailDeadlyWaterDamage and World's
taDamageRecord (docs/retail-water-damage.md). Nothing from the binary is copied
into engine source.
Usage: water_emu.py
"""
import sys, struct
sys.path.insert(0, '/home/pocket_geek/TA/tools/re')
import pe
from unicorn import Uc, UC_ARCH_X86, UC_MODE_32, UC_HOOK_CODE
from unicorn.x86_const import UC_X86_REG_ESP, UC_X86_REG_ESI

b = pe.Bin('/home/pocket_geek/ta_install/TotalA.exe')
HEAP, STACK, STOP = 0x11000000, 0x12000000, 0x14000000
G_PTR = 0x511de8

u = Uc(UC_ARCH_X86, UC_MODE_32)
u.mem_map(b.base, (len(b.img) + 0xfff) & ~0xfff)
u.mem_write(b.base, bytes(b.img))
for a, n in ((HEAP, 0x200000), (STACK, 0x100000), (STOP, 0x1000)):
    u.mem_map(a, n)
u.mem_write(STOP, b'\xf4')

G = HEAP            # the game record (0x40000 bytes)
M = HEAP + 0x40000  # the map rules (+0xd4c waterdoesdamage, +0xd50 waterdamage)
P = HEAP + 0x42000  # a player record (+0x73 type)
T = HEAP + 0x43000  # a UnitDef (+0x241 flags A, +0x1aa damagemodifier, +0x1fa maxdamage)
UNITS = HEAP + 0x44000  # the unit array (stride 0x118); unit id 1 below
UNIT = UNITS + 0x118


def w8(a, v): u.mem_write(a, struct.pack('<B', v & 0xff))
def w16(a, v): u.mem_write(a, struct.pack('<H', v & 0xffff))
def w32(a, v): u.mem_write(a, struct.pack('<I', v & 0xffffffff))
def r16s(a): return struct.unpack('<h', u.mem_read(a, 2))[0]
def r32(a): return struct.unpack('<I', u.mem_read(a, 4))[0]


def setup(tick, sea, height, hover, does, amount, hp=500, armored=False, modifier=0x10000, kills=0):
    u.mem_write(HEAP, bytes(0x44000 + 0x118 * 4))
    w32(G_PTR, G); w32(G + 0x391e9, M); w32(G + 0x38a47, tick); w8(G + 0x1427f, sea)
    w32(G + 0x14357, UNITS); w8(G + 0x2a42, 0)
    w32(M + 0xd4c, does); w32(M + 0xd50, amount)
    w32(P, 1); w8(P + 0x73, 1)
    w32(T + 0x241, 0x1000 if hover else 0); w32(T + 0x1aa, modifier); w32(T + 0x1fa, 1000)
    w16(UNIT + 0xa8, 1); w32(UNIT + 0x92, T); w32(UNIT + 0x96, P); w32(UNIT + 0x110, 0x10000000)
    w16(UNIT + 0x70, height); w16(UNIT + 0x108, hp); w8(UNIT + 0x10e, 2 if armored else 0); w16(UNIT + 0xb8, kills)
    w32(UNIT + 0xf0, 0x1234); w8(UNIT + 0xf4, 3)


calls = []


def hook(uc, address, size, user):
    if address == 0x489bb0:   # record its arguments, then let it run
        esp = uc.reg_read(UC_X86_REG_ESP)
        calls.append(tuple(r32(esp + 4 * i) for i in range(1, 6)))
    if address in (0x406f80, 0x4b0a70):   # hit response / a script: not expected for kind 11
        calls.append(('unexpected', hex(address)))
        uc.emu_stop()


u.hook_add(UC_HOOK_CODE, hook, begin=0x400000, end=0x500000)


def run_block():
    del calls[:]
    esp = STACK + 0xf0000
    u.reg_write(UC_X86_REG_ESP, esp); u.reg_write(UC_X86_REG_ESI, UNIT)
    u.emu_start(0x48aed3, 0x48af37, count=200000)
    return list(calls)


def model(tick, sea, height, hover, does, amount):
    if not does or not amount or tick % 30:
        return 0
    if height > sea or hover:
        return 0
    return amount


print('0x48aed3..0x48af37: who is hurt (record args attacker, unit, amount, kind, extra)')
ok = True
for tick, sea, height, hover, does, amount in (
        (30, 20, 20, 0, 1, 10), (31, 20, 20, 0, 1, 10), (60, 20, 21, 0, 1, 10), (60, 20, 19, 0, 1, 10),
        (60, 20, -3, 0, 1, 10), (60, 20, 20, 1, 1, 10), (60, 20, 20, 0, 0, 10), (60, 20, 20, 0, 1, 0),
        (0, 20, 5, 0, 1, 6), (90, 255, 200, 0, 1, 100)):
    setup(tick, sea, height, hover, does, amount)
    got = run_block()
    rec = [c for c in got if c[0] != 'unexpected']
    amt = rec[0][2] if rec else 0
    want = model(tick, sea, height, hover, does, amount)
    good = amt == want and all(c[0] != 'unexpected' for c in got) and \
        (not rec or (rec[0][0] == 0 and rec[0][1] == UNIT and rec[0][3] == 11 and rec[0][4] == 0))
    ok &= good
    print(f'  tick {tick:3d} sea {sea:3d} height {height:4d} hover {hover} does {does} amount {amount:3d}:'
          f' retail {amt:3d} model {want:3d}', 'ok' if good else f'MISMATCH {got}')

print('0x489bb0 -> 0x489ce0 (kind 11, no attacker): the HP word, the dying bit, the kind and hitter kept')
for hp, amount, armored, modifier, kills in ((500, 10, False, 0x10000, 0), (8, 10, False, 0x10000, 0),
                                             (10, 10, False, 0x10000, 0), (500, 10, True, 0x2666, 0),
                                             (500, 100, False, 0x10000, 12), (500, 100, True, 0x8000, 30)):
    setup(60, 20, 20, 0, 1, amount, hp=hp, armored=armored, modifier=modifier, kills=kills)
    run_block()
    a = amount
    if armored and a < 30000:
        a = (a * modifier) >> 16
    k = min(kills // 5, 5)
    a = int((25 - k) * a * 4 / 100)
    want_hp = hp - a
    got_hp = r16s(UNIT + 0x108)
    dying = bool(r32(UNIT + 0x110) & 0x4000)
    kept = r32(UNIT + 0xf0) == 0x1234 and u.mem_read(UNIT + 0xf4, 1)[0] == 3
    kind = u.mem_read(UNIT + 0xf5, 1)[0]
    blink = u.mem_read(UNIT + 0xfa, 1)[0]
    good = got_hp == want_hp and dying == (want_hp <= 0) and kept and kind == 11 and blink == 0xf0
    ok &= good
    print(f'  hp {hp:3d} amount {amount:3d} armored {int(armored)} mod {modifier:#07x} kills {kills:2d}:'
          f' retail hp {got_hp:4d} dying {int(dying)} kind {kind} hitter kept {int(kept)} blink {blink:#x};'
          f' model hp {want_hp:4d}', 'ok' if good else 'MISMATCH')
print('ALL OK' if ok else 'MISMATCHES')
