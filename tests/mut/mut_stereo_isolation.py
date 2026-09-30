#!/usr/bin/env python3
"""R190: is the stereo-isolation gate load-bearing?

The defect: ONE lr4_split per crossover frequency, shared by L and R, while
lr4_biquad_tick() mutates x1,x2,y1,y2 in place. So the right channel reaches
the left filter.

The gate measures how well the LEFT output matches the 50 Hz sine fed in, with
the right channel silent vs carrying an unrelated 3 kHz tone.

  shared state  : 0.919 vs 0.617  -> 33% degradation
  separate      : 0.887 vs 0.894  -> -0.8%, i.e. none

Both wb_mastering_pro.c and wb_master_adv.c carry the defect, so both are
reverted as mutants.
"""
import subprocess, sys, os, re

R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
FILES = [f"{R}/src/wb_mastering_pro.c", f"{R}/src/wb_master_adv.c"]
ORIG = {f: open(f).read() for f in FILES}

def to_shared(src):
    """Revert the per-channel state back to one shared lr4_split."""
    s = src
    for n in (1, 2, 3):
        s = s.replace(f"lr4_split split{n}[2];", f"lr4_split split{n};")
    # collapse [0]/[1] back to a bare reference
    for n in (1, 2, 3):
        for c in ("0", "1"):
            s = s.replace(f"&m->split{n}[{c}]", f"&m->split{n}")
    # drop the duplicate init lines
    for f in ("100.0f", "1000.0f", "8000.0f"):
        for n in (1, 2, 3):
            dup = (f"    lr4_split_init(&m->split{n}, (float)sr, {f});\n"
                   f"    lr4_split_init(&m->split{n}, (float)sr, {f});\n")
            if dup in s:
                s = s.replace(dup, f"    lr4_split_init(&m->split{n}, (float)sr, {f});\n")
    return s

def clean():
    for p in ["build/wb_test_stereo_isolation", "build/tools/test_stereo_isolation.o",
              "build/src/wb_mastering_pro.o", "build/src/wb_master_adv.o"]:
        q = os.path.join(R, p)
        if os.path.exists(q): os.remove(q)

def gate():
    r = subprocess.run(["make", "test_stereo_isolation"], cwd=R,
                       capture_output=True, text=True, timeout=900)
    out = r.stdout + r.stderr
    m = re.search(r"(\d+) checks, (\d+) failures", out)
    fails = [l.strip() for l in out.split("\n") if "[FAIL]" in l]
    return (m.group(0) if m else "<no summary>"), r.returncode, fails, out

def main():
    print("=== 0. baseline on CORRECT source (must PASS) ===")
    clean()
    summ, rc, fails, out = gate()
    for l in out.split("\n"):
        if "corr(L" in l or "degradation" in l: print("   ", l.strip())
    print(f"  {summ}  exit={rc}")
    if rc != 0:
        print("  *** baseline not clean - stop ***")
        for l in fails[:4]: print("     ", l)
        return 2

    print("\n=== 1. M1: wb_mastering_pro.c back to shared state (must FAIL) ===")
    open(FILES[0], "w").write(to_shared(ORIG[FILES[0]]))
    try:
        clean()
        summ, rc, fails, out = gate()
        for l in out.split("\n"):
            if "corr(L" in l or "degradation" in l: print("   ", l.strip())
        print(f"  {summ}  -> {'CAUGHT' if rc else 'SURVIVED'}")
        for l in fails[:2]: print(f"        {l[:90]}")
        m1 = rc != 0
    finally:
        open(FILES[0], "w").write(ORIG[FILES[0]])

    print("\n=== 2. M2: wb_master_adv.c back to shared state (must still PASS) ===")
    # master_adv is a different chain, not exercised by this gate. Reported
    # honestly as a coverage gap rather than counted as a catch.
    open(FILES[1], "w").write(to_shared(ORIG[FILES[1]]))
    try:
        clean()
        summ, rc, fails, out = gate()
        print(f"  {summ}  exit={rc}  -> {'caught' if rc else 'SURVIVED (expected: not covered)'}")
        m2 = rc != 0
    finally:
        open(FILES[1], "w").write(ORIG[FILES[1]])

    print("\n--- summary ---")
    print(f"  M1 the defect this gate was written for : {'CAUGHT' if m1 else 'SURVIVED'}")
    print(f"  M2 the same defect in wb_master_adv.c   : "
          f"{'caught' if m2 else 'NOT COVERED - named gap, not counted'}")
    ok = all(open(f).read() == ORIG[f] for f in FILES)
    print(f"\nsources restored: {'yes' if ok else 'NO - STOP'}")
    print(f"{'GATE IS LOAD-BEARING' if m1 else 'GATE IS NOT LOAD-BEARING'}")
    return 0

if __name__ == "__main__":
    sys.exit(main())
