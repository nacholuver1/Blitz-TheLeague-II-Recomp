"""Find generated functions that read offsets 28, 32 and 36 from one base register
(the shop database field objects keep db name, SQL text and column name there)."""
import glob, os, re, sys
func_re = re.compile(r"DEFINE_REX_FUNC\((sub_[0-9A-F]+)\)")
load_re = re.compile(r"REX_LOAD_U32\(ctx\.r(\d+)\.u32 \+ (28|32|36)\)")
for path in sorted(glob.glob(os.path.join(sys.argv[1], "*recomp*.cpp"))):
    func, seen, lines = None, {}, 0
    def report():
        hits = [r for r, offs in seen.items() if offs >= {28, 32, 36}]
        if func and hits: print(func, os.path.basename(path), "regs", hits)
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = func_re.search(line)
            if m:
                report(); func, seen, lines = m.group(1), {}, 0; continue
            lines += 1
            if lines > 400: continue
            for r, off in load_re.findall(line):
                seen.setdefault(r, set()).add(int(off))
    report()
