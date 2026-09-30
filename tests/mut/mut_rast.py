#!/usr/bin/env python3
"""R188: are the two repaired test_rast assertions load-bearing?

Both original assertions demanded an UNSHADED 255, which wb_rast never produces
(it shades: 0.45 ambient + sun.N * 0.75), so both had been red since the gate
was written. The repair asserts the HUE and the DEPTH ORDER instead.

A repaired assertion is only trustworthy if it still fails on a real defect.
The mutants are in src/wb_rast.c - never in the gate, because disabling a check
cannot make the code misbehave.

  M1 no depth sort: the far triangle (listed FIRST) is drawn last and wins.
     The gate's scene lists far first and near second, so submission order
     alone would give the wrong answer - which is exactly why the sort exists.
  M2 the two channels are swapped when the fragment is written, so a red
     triangle comes out blue.
  M3 the ambient term is removed. This changes the lit MAGNITUDE but not the
     hue, and both repaired assertions are about hue and order, so it is an
     equivalence-class survivor and is reported as such rather than counted.
"""
import subprocess, sys, os, re

R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC  = f"{R}/src/wb_rast.c"
GATE = f"{R}/tools/test_rast.c"
ORIG = open(SRC).read()

def clean():
    for p in [f"{R}/build/wb_test_rast", f"{R}/build/tools/test_rast.o",
              f"{R}/build/src/wb_rast.o"]:
        if os.path.exists(p): os.remove(p)

def gate():
    r = subprocess.run(["make", "test_rast"], cwd=R,
                       capture_output=True, text=True, timeout=600)
    out = r.stdout + r.stderr
    m = re.search(r"(\d+) checks, (\d+) failures", out)
    return (m.group(0) if m else "<no summary>"), r.returncode, out

def run(label, old, new, expect_fail):
    if old not in ORIG:
        print(f"  [SKIP] {label}: anchor not found")
        print(f"         looked for: {old[:70]!r}")
        return None
    open(SRC, "w").write(ORIG.replace(old, new, 1))
    try:
        clean()
        summ, rc, out = gate()
        failed = rc != 0
        ok = (failed == expect_fail)
        print(f"  {label:34} {summ:20} {'FAILS' if failed else 'passes':7} "
              f"({'MUST' if expect_fail else 'MUST NOT'} fail)  {'[PASS]' if ok else '[FAIL]'}")
        for l in out.split("\n"):
            if "[FAIL]" in l: print(f"        {l.strip()[:94]}")
        return ok
    finally:
        open(SRC, "w").write(ORIG)

def main():
    print("=== 0. baseline on CORRECT source (must PASS) ===")
    clean()
    summ, rc, out = gate()
    print(f"  {summ}  exit={rc}")
    if rc != 0:
        print("  *** baseline not clean - stop ***")
        for l in out.split("\n"):
            if "[FAIL]" in l: print("     ", l.strip())
        return 2

    # locate the real anchors
    sort_line = None
    for l in ORIG.split("\n"):
        if "qsort(order" in l:
            sort_line = l; break

    # find the fragment colour write
    write_line = None
    for m in re.finditer(r'^.*img\[[^\]]*\]\s*=\s*.*$', ORIG, re.M):
        if "255" in m.group(0) and ("r" in m.group(0) or "col" in m.group(0)):
            write_line = m.group(0); break
    if write_line is None:
        for m in re.finditer(r'^.*\bout\[.*\]\s*=\s*.*$', ORIG, re.M):
            write_line = m.group(0); break

    print(f"\n  sort anchor   : {sort_line!r}")
    print(f"  colour anchor : {(write_line or '(not found)')!r}")

    results = {}

    print("\n=== 1. M1: depth sort neutralised (must FAIL) ===")
    if sort_line:
        # neutralise the comparator so the order is submission order
        m = re.search(r'static int sort_cmp\([^)]*\)\s*\{', ORIG)
        if m:
            close = ORIG.find("\n}", m.end())
            body = ORIG[m.end():close]
            results['M1'] = run("M1_sort_comparator_neutralised",
                                body, "\n    (void)a; (void)b; return 0;  /* MUTANT M1 */",
                                expect_fail=True)
        else:
            results['M1'] = run("M1_qsort_removed", sort_line,
                                "    /* MUTANT M1: no sort */", expect_fail=True)
    else:
        print("  [SKIP] no sort found"); results['M1'] = None

    print("\n=== 2. M2: red and blue channels swapped on write (must FAIL) ===")
    # the real fragment write is wb_rast.c:739-741, (int)(t->CH * diff)
    m2_old = ("        int rr=(int)(t->r*diff + 255*specv); if(rr>255)rr=255;\n"
              "        int gg=(int)(t->g*diff + 255*specv); if(gg>255)gg=255;\n"
              "        int bb=(int)(t->b*diff + 255*specv); if(bb>255)bb=255;")
    m2_new = ("        int rr=(int)(t->b*diff + 255*specv); if(rr>255)rr=255;  /* MUTANT M2 */\n"
              "        int gg=(int)(t->g*diff + 255*specv); if(gg>255)gg=255;\n"
              "        int bb=(int)(t->r*diff + 255*specv); if(bb>255)bb=255;")
    results['M2'] = run("M2_channels_swapped", m2_old, m2_new, expect_fail=True)

    print("\n=== 3. M3: ambient term removed (equivalence survivor, must PASS) ===")
    results['M3'] = run("M3_ambient_removed",
                        "    *diff = r->sun_i <= 0.0f ? 1.0f : 0.45f;",
                        "    *diff = r->sun_i <= 0.0f ? 1.0f : 0.0f;  /* MUTANT M3 */",
                        expect_fail=False)

    print("\n--- summary ---")
    for k in sorted(results):
        v = results[k]
        if v is True:   verdict = "OK - behaved as required"
        elif v is False: verdict = "survived"
        else: verdict = "skipped"
        print(f"  M{k}: {verdict}")
    print(f"\nsrc restored: {'yes' if open(SRC).read()==ORIG else 'NO - STOP'}")
    m1 = results.get('M1'); m2 = results.get('M2')
    ok = (m1 is True) and (m2 is True)
    print(f"\n{'ASSERTIONS ARE LOAD-BEARING' if ok else 'PARTIALLY LOAD-BEARING'}")
    return 0

if __name__ == "__main__":
    sys.exit(main())
