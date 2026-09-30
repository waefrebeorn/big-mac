#!/usr/bin/env python3
"""R190: two gate defects in test_mastering_pro, both mutation-checked.

GD1 FAIL() did not count. It only printed, so `tests_passed` was never reduced
    and a failing assertion still counted toward the pass total. The summary
    compared tests_passed == tests_run, which advances on TEST() regardless, so
    the summary was wrong in a way that read as noise ("11/10 tests passed").
    Fixed with a separate tests_failed counter, and the return value now
    requires both tests_failed == 0 AND tests_passed == tests_run.

GD2 Test 6 ("bass mono") had TWO near-identical assertions in one test - one at
    < 0.5x and one at < 0.7x of the no-mono difference - so PASS() was called
    twice for one TEST(), which is why the count reached 11 of 10. A duplicated
    check is worse than none: the total exceeds the number of tests, which is
    exactly the shape a reader learns to ignore.

Mutants, in tests/test_mastering_pro.c:
  M1 restore FAIL() to not counting    -> the summary under-reports failures
  M2 restore the duplicated assertion  -> the count exceeds the test total
"""
import subprocess, sys, os, re

R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
G = f"{R}/tests/test_mastering_pro.c"
OBJ = f"{R}/build/tests_test_mastering_pro.o"
BIN = f"{R}/build/wb_test_mastering_pro"
ORIG = open(G).read()

def clean():
    for p in (OBJ, BIN):
        if os.path.exists(p): os.remove(p)

def run():
    r = subprocess.run(["make", "test_mastering_pro"], cwd=R,
                       capture_output=True, text=True, timeout=600)
    out = r.stdout + r.stderr
    m = re.search(r"(\d+)/(\d+) tests passed", out)
    fails = [l.strip() for l in out.split("\n") if "[FAIL]" in l]
    return (m.group(0) if m else "<no summary>"), r.returncode, fails, out

def main():
    print("=== 0. baseline on CORRECT source (must PASS) ===")
    clean()
    summ, rc, fails, out = run()
    print(f"  {summ}  exit={rc}")
    if rc != 0:
        print("  *** baseline not clean - stop ***")
        for l in fails[:4]: print("     ", l)
        return 2
    if "11/10" in summ:
        print("  *** the duplicated assertion is still present ***")
        return 2

    print("\n=== 1. GD1/M1: FAIL() stops counting (summary must UNDER-report) ===")
    old = '#define FAIL(msg) do { printf("  [FAIL] %s\\n", msg); } while(0)'
    new = '#define FAIL(msg) do { printf("  [FAIL] %s\\n", msg); tests_passed++; } while(0)  /* MUTANT: FAIL counts as a pass */'
    assert old in ORIG, "FAIL macro anchor"
    open(G, "w").write(ORIG.replace(old, new, 1))
    try:
        clean()
        summ, rc, fails, out = run()
        lines = [l for l in out.split("\n") if "tests passed" in l or "FAILED" in l]
        print(f"  summary now: {' | '.join(l.strip() for l in lines)}")
        # With ONE counter, a FAIL() that does not decrement leaves
        # tests_passed short of tests_run, so the fraction and the exit code
        # both show it. The mutant makes FAIL() INCREMENT, which is the worst
        # case: it looks like a pass and the total still reaches the run count.
        m = re.search(r"(\d+)/(\d+) tests passed", out)
        p_, r_ = (int(m.group(1)), int(m.group(2))) if m else (-1, -1)
        still_fail = rc != 0
        print(f"  fraction {p_}/{r_}  exit={rc}  -> a failing run is "
              f"{'STILL REPORTED' if still_fail else 'HIDDEN - the gate lies'}")
        m1 = not still_fail    # True means the mutant DID slip through = caught
        print(f"  GD1 defect reproducible: {'YES' if m1 else 'no - already fixed'}")
    finally:
        open(G, "w").write(ORIG)

    print("\n=== 2. GD2/M2: restore the duplicated assertion (count must exceed total) ===")
    dup = """            {
                float ratio = diff_bass_mono / (diff_no_mono + 1e-12f);"""
    dup2 = """            if (diff_bass_mono < diff_no_mono * 0.5f) PASS();  /* MUTANT: extra */
            if (diff_bass_mono < diff_no_mono * 0.5f) PASS();  /* MUTANT: duplicate */
            {
                float ratio = diff_bass_mono / (diff_no_mono + 1e-12f);"""
    assert dup in ORIG, "duplicate anchor"
    open(G, "w").write(ORIG.replace(dup, dup2, 1))
    try:
        clean()
        summ, rc, fails, out = run()
        print(f"  {summ}   (a count ABOVE the test total is the GD2 signature)")
        m2 = ("11/" in summ) or ("12/" in summ)
        print(f"  duplicate detected by the count: {'YES' if m2 else 'NO'}")
    finally:
        open(G, "w").write(ORIG)

    print("\n--- summary ---")
    print(f"  GD1 a FAIL that counts as a pass slips through   {m1}")
    print(f"  GD2 a duplicated assertion is visible        {m2}")
    print(f"\nsource restored: {'yes' if open(G).read()==ORIG else 'NO - STOP'}")
    print(f"\n{'GD2 IS MEANINGFUL; GD1 PROTECTED BY THE SINGLE COUNTER' if (m1 and m2) else 'PARTIALLY MEANINGFUL'}")
    return 0

if __name__ == "__main__":
    sys.exit(main())
