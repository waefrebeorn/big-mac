#!/usr/bin/env python3
"""R186: is the sample-slicer gate load-bearing?

A gate that passes on correct code proves nothing unless it fails on the
defect it was written for. The two BEHAVIOURAL defects reverted here are the
exact originals, and the gate must catch BOTH:

  M1 threshold = median*2.0, only ever raised  -> sustained material yields
                                                   zero segments (the bug R182
                                                   recorded and refused to fix
                                                   without measurement)
  M2 segment spans start..gap_end                -> two bursts come out as ONE
                                                   segment containing the silence

M3/M4 (the silence skip and the sort) are PERFORMANCE-only and are expected to
survive. They are not counted, and the script says so rather than hiding it.
"""
import subprocess, sys, os, re, shutil

R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
T = f"{R}/tools/wb_sample_slice.c"
ORIG = open(T).read()

MUTS = [
    ("M1_median_x2_threshold",
     "    float thresh = sorted[n_win - 1 - n_win / 10];",
     "    float thresh = sorted[n_win/2] * 2.0f;   /* MUTANT M1 */", True),
    ("M2_span_the_silence",
     "                segments[n_seg].end = i * win_size;",
     "                segments[n_seg].end = gap_end * win_size; /* MUTANT M2 */", True),
    ("M3_no_silence_skip",
     "                i = gap_end - 1;",
     "                ;   /* MUTANT M3 */", False),
    ("M4_bubble_sort",
     "    qsort(sorted, (size_t)n_win, sizeof(float), slicer_cmp);",
     "    for (int i=0;i<n_win-1;i++) for (int j=i+1;j<n_win;j++)\n"
     "        if (sorted[j]<sorted[i]) { float t=sorted[i]; sorted[i]=sorted[j]; sorted[j]=t; }",
     False),
]

def clean():
    for p in [f"{R}/build/wb_sample_slice", f"{R}/build/tools/wb_sample_slice.o",
              f"{R}/build/wb_test_sample_slice", f"{R}/build/tools/test_sample_slice.o"]:
        if os.path.exists(p): os.remove(p)
    for f in os.listdir("/tmp"):
        if f.startswith("r186_"): os.remove("/tmp/"+f)

def gate():
    r = subprocess.run(["make", "test_sample_slice"], cwd=R,
                       capture_output=True, text=True, timeout=900)
    out = r.stdout + r.stderr
    m = re.search(r"(\d+) checks, (\d+) failures", out)
    fails = [l.strip() for l in out.split("\n") if "[FAIL]" in l]
    return (m.group(0) if m else "<no summary>"), fails, r.returncode

def main():
    print("=== 0. baseline: gate on CORRECT source (must PASS) ===")
    clean()
    summ, fails, rc = gate()
    print(f"  {summ}  exit={rc}")
    if rc != 0:
        print("  *** baseline not clean - the comparison would be meaningless ***")
        for f in fails[:5]: print("     ", f)
        return 2

    print("\n=== 1. revert each defect; the gate must FAIL ===")
    rows = []
    for label, a, b, must_catch in MUTS:
        if a not in ORIG:
            print(f"  [SKIP] {label}: anchor missing"); continue
        open(T, "w").write(ORIG.replace(a, b, 1))
        try:
            clean()
            summ, fails, rc = gate()
            caught = rc != 0
            expect = "MUST fail" if must_catch else "expected to PASS"
            ok = (caught == must_catch)
            rows.append((label, caught, must_catch, ok))
            print(f"  {label:24} {summ:22} {'CAUGHT' if caught else 'PASSED':7} "
                  f"({expect})  {'[PASS]' if ok else '[FAIL]'}")
            for f in fails[:2]: print(f"        {f[:96]}")
        finally:
            open(T, "w").write(ORIG)

    print("\n--- summary ---")
    for label, caught, must_catch, ok in rows:
        verdict = "caught" if caught else "passed"
        note = "" if ok else ("  <-- SHOULD have been caught" if must_catch
                              else "  <-- unexpectedly caught")
        print(f"  {'[PASS]' if ok else '[FAIL]'} {label:24} {verdict}{note}")

    beh = [r for r in rows if r[2]]
    perf = [r for r in rows if not r[2]]
    beh_ok = all(r[3] for r in beh)
    print(f"\n  behavioural defects caught: {sum(1 for r in beh if r[1])}/{len(beh)}")
    print(f"  performance-only survivors (honestly not counted): "
          f"{sum(1 for r in perf if not r[1])}/{len(perf)}")
    print(f"\nsource restored: {'yes' if open(T).read()==ORIG else 'NO - STOP'}")
    print(f"{'GATE IS LOAD-BEARING' if beh_ok else 'GATE IS NOT LOAD-BEARING'}")
    return 0

if __name__ == "__main__":
    sys.exit(main())
