"""Find code that builds an address in a range, following lis + addi chains (PPC flat image).

Usage: python find_refs2.py <default.bin> <lo> <hi>
Like find_refs.py, but a register set by lis + addi keeps its full value, so a later
`addi rX, rBase, off` from that register is resolved too. Values are forgotten at
branches' targets only by the 64-instruction window, so treat hits as leads.
"""
import struct
import sys

BASE = 0x82000000
TEXT_START, TEXT_END = 0x82160000, 0x827B0854
data = open(sys.argv[1], "rb").read()
lo, hi_ = int(sys.argv[2], 0), int(sys.argv[3], 0)


def word(a):
    return struct.unpack_from(">I", data, a - BASE)[0]


def s16(v):
    return v - 0x10000 if v & 0x8000 else v


DFORM = {14: "addi", 32: "lwz", 34: "lbz", 40: "lhz", 36: "stw", 38: "stb", 44: "sth",
         48: "lfs", 50: "lfd", 42: "lha", 52: "stfs", 54: "stfd"}
regs = {}  # reg -> (value, age)
for a in range(TEXT_START, TEXT_END, 4):
    w = word(a)
    op, rd, ra, imm = w >> 26, (w >> 21) & 31, (w >> 16) & 31, w & 0xFFFF
    regs = {r: (v, age + 1) for r, (v, age) in regs.items() if age < 64}
    if w == 0x7C0802A6:  # mflr r0: new function, forget
        regs = {}
    if op == 15 and ra == 0:
        regs[rd] = ((imm << 16) & 0xFFFFFFFF, 0)
        continue
    if op in DFORM and ra in regs and ra != 0:
        v = (regs[ra][0] + s16(imm)) & 0xFFFFFFFF
        if lo <= v < hi_:
            print(f"0x{a:08X} {DFORM[op]} r{rd}, r{ra} -> 0x{v:08X}")
        if op == 14:
            regs[rd] = (v, 0)
        elif rd in regs:
            regs.pop(rd)
        continue
    if op in (14, 15, 21, 24, 28, 31) and rd in regs:  # other writes to rd
        regs.pop(rd)
