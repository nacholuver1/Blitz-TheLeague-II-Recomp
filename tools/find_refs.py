"""Find code that builds a given address with lis + addi/ori/load/store (PPC, flat XEX image dump).

Usage: python find_refs.py <default.bin> <addr> [<addr> ...]
Prints each instruction whose lis-high + low16 equals an address, with the enclosing
function start from a simple backwards scan for the nearest `mflr r12` / prologue.
"""
import struct
import sys

BASE = 0x82000000
TEXT_START, TEXT_END = 0x82160000, 0x827B0854

data = open(sys.argv[1], "rb").read()
targets = {int(a, 0) for a in sys.argv[2:]}


def word(addr):
    return struct.unpack_from(">I", data, addr - BASE)[0]


def sext16(v):
    return v - 0x10000 if v & 0x8000 else v


# D-form opcodes that take rA + simm16: addi(14) and loads/stores.
DFORM = {14: "addi", 32: "lwz", 34: "lbz", 40: "lhz", 36: "stw", 38: "stb", 44: "sth",
         48: "lfs", 50: "lfd", 42: "lha", 52: "stfs", 54: "stfd"}

hi = {}  # register -> (value, address of lis)
for addr in range(TEXT_START, TEXT_END, 4):
    w = word(addr)
    op = w >> 26
    rd = (w >> 21) & 31
    ra = (w >> 16) & 31
    imm = w & 0xFFFF
    if op == 15 and ra == 0:  # lis rd, imm
        hi[rd] = ((imm << 16) & 0xFFFFFFFF, addr)
        continue
    if op in DFORM and ra in hi:
        val, lis_at = hi[ra]
        if addr - lis_at <= 400:
            full = (val + sext16(imm)) & 0xFFFFFFFF
            if full in targets:
                print(f"0x{addr:08X} {DFORM[op]} r{rd}, r{ra}, -> 0x{full:08X}")
            # addi builds a base register that later addi/loads offset from.
            if op == 14 and rd != 0:
                hi[rd] = (full, lis_at)
                continue
    if op in DFORM and rd in hi and op not in (36, 38, 44, 52, 54):
        del hi[rd]  # register overwritten by a load
    elif op == 24 and ra in hi:  # ori
        pass
    # crude: forget hi on branches
    if op in (16, 18, 19):
        hi.clear()
