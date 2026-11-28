"""Find uses of guest addresses in the generated C++ (lis + addi pairs, one level of base tracking).

Usage: python gen_refs.py <generated_dir> <lo> <hi>
Prints function, line and resolved address for every lis/addi result in [lo, hi).
"""
import glob
import os
import re
import sys

gen_dir = sys.argv[1]
lo, hi = int(sys.argv[2], 0), int(sys.argv[3], 0)
# --loose: keep known base registers across labels (more hits, some false).
KEEP_ACROSS_LABELS = "--loose" in sys.argv[4:]

func_re = re.compile(r"DEFINE_REX_FUNC\((sub_[0-9A-F]+)\)")
lis_re = re.compile(r"ctx\.r(\d+)\.s64 = (-?\d+);")
addi_re = re.compile(r"ctx\.r(\d+)\.s64 = ctx\.r(\d+)\.s64 \+ (-?\d+);")
assign_re = re.compile(r"ctx\.r(\d+)\.(?:u64|s64|u32) =")

for path in sorted(glob.glob(os.path.join(gen_dir, "*recomp*.cpp"))):
    func = "?"
    known = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for n, line in enumerate(f, 1):
            m = func_re.search(line)
            if m:
                func, known = m.group(1), {}
                continue
            if line.lstrip().startswith("loc_"):
                if not KEEP_ACROSS_LABELS:
                    known = {}  # a label: values from straight-line code may not hold
                continue
            m = lis_re.search(line)
            if m:
                val = int(m.group(2)) & 0xFFFFFFFF
                if val & 0xFFFF == 0:
                    known[m.group(1)] = val
                else:
                    known.pop(m.group(1), None)
                continue
            m = addi_re.search(line)
            if m and m.group(2) in known:
                full = (known[m.group(2)] + int(m.group(3))) & 0xFFFFFFFF
                if lo <= full < hi:
                    print(f"{func} {os.path.basename(path)}:{n} r{m.group(1)} = 0x{full:08X}")
                known[m.group(1)] = full
                continue
            m = assign_re.search(line)
            if m:
                known.pop(m.group(1), None)
