#!/usr/bin/env python3
"""R185: the four R177 mutants against the FORK-FREE gate UNDER ASAN.

This is the decisive experiment. The fork existed because a stack overflow
killed the process and a dead gate reports nothing. R181 built `make
SAN=address`, which reports the overrun BEFORE it happens and names the line.

If ASan catches M1 and M2 in a fork-free gate, the fork was a workaround for a
missing instrument and is obsolete. If the process still dies, R177's
measurement stands and the fork stays.

A catch is defined strictly: the gate must REPORT (non-zero exit, a summary
line printed). A process that dies with no summary is NOT a catch - that is the
exact failure mode the fork was added to prevent.
"""
import subprocess, sys, os, re

R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
T = f"{R}/src/wbus_wet_blend.c"
ORIG = open(T).read()
ASAN_BIN = "/tmp/wbasan/wb_asan_test_wet_blend_nofork"

MUTS = [
    ("M1_no_chunk_cap",
     "        uint32_t m = n - off;\n        if (m > chunk) m = chunk;\n        memcpy(dryL, L + off, m * sizeof(wb_sample));",
     "        uint32_t m = n - off;\n        memcpy(dryL, L + off, m * sizeof(wb_sample));"),
    ("M2_chunk_too_big",
     "    const uint32_t chunk = WB_MAX_BLOCK;",
     "    const uint32_t chunk = WB_MAX_BLOCK * 8;"),
    ("M3_no_dry_copy",
     "        memcpy(dryL, L + off, m * sizeof(wb_sample));\n        memcpy(dryR, R + off, m * sizeof(wb_sample));\n        process(inst, L + off, R + off, m);",
     "        process(inst, L + off, R + off, m);"),
    ("M4_wrong_blend_order",
     "            L[off + i] = dryL[i] * (1.0f - w) + L[off + i] * w;",
     "            L[off + i] = L[off + i] * (1.0f - w) + dryL[i] * w;"),
]

def clean():
    for o in ["build/src/wbus_wet_blend.o", "build/tools/test_wet_blend_nofork.o",
              f"{R}/build/wb_test_wet_blend_nofork", ASAN_BIN]:
        p = o if o.startswith("/") else os.path.join(R, o)
        if os.path.exists(p): os.remove(p)

def build_asan():
    r = subprocess.run(["make", "-s", "SAN=address", "wb_asan_test_wet_blend_nofork"],
                       cwd=R, capture_output=True, text=True, timeout=1800)
    if r.returncode != 0 or not os.path.exists(ASAN_BIN):
        print("  asan build failed:", r.stderr[-400:] or r.stdout[-400:]); return False
    return True

def run():
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0")
    r = subprocess.run([ASAN_BIN], cwd=R, capture_output=True,
                       text=True, timeout=300, env=env)
    out = r.stdout + r.stderr
    real_asan = bool(re.search(r"(ERROR|SUMMARY): AddressSanitizer", out))
    m = re.search(r"(\d+) checks, (\d+) failures", out)
    summary = m.group(0) if m else None
    kind = None
    if real_asan:
        t = re.search(r"AddressSanitizer: ([\w-]+)", out)
        l = re.search(r"in (wbus_wet_blend\.c:\d+)", out)
        kind = f"ASAN {t.group(1) if t else ''} at {l.group(1) if l else '?'}"
    elif summary is None:
        kind = f"DIED rc={r.returncode} (no report)"
    return r.returncode, real_asan, summary, kind

def main():
    print("=== 0. baseline: ASan fork-free gate on CORRECT source ===")
    clean()
    if not build_asan():
        print("stop"); return 2
    rc, asan, summ, kind = run()
    print(f"  exit={rc} asan={asan} summary={summ} :: {kind}")
    if rc != 0 or asan:
        print("  *** baseline not clean - stop ***"); return 2

    print("\n=== 1. each mutant under ASan, NO fork ===")
    rows = []
    for label, a, b in MUTS:
        if a not in ORIG:
            print(f"  [SKIP] {label}: anchor missing"); continue
        open(T, "w").write(ORIG.replace(a, b, 1))
        try:
            clean()
            if not build_asan(): rows.append((label, False, "build fail")); continue
            rc, asan, summ, kind = run()
            # a catch = the gate REPORTED. A dead process is not a catch.
            reported = (summ is not None) and (rc != 0)
            rows.append((label, reported or asan, kind))
            print(f"  {label:20} exit={rc:4} summary={str(summ):28} :: {kind}")
        finally:
            open(T, "w").write(ORIG)

    print("\n--- summary ---")
    for label, caught, kind in rows:
        print(f"  {'[PASS]' if caught else '[FAIL]'} {label:20} "
              f"{'CAUGHT' if caught else 'SURVIVED'}  ({kind})")
    allc = all(c for _, c, _ in rows)
    print(f"\n  ASan fork-free gate catches all 4: {allc}")
    print(f"  source restored: {'yes' if open(T).read()==ORIG else 'NO - STOP'}")
    if allc:
        print("\nVERDICT: the fork() is OBSOLETE under ASan. The instrument that did")
        print("         not exist when R177 needed it exists now.")
    else:
        print("\nVERDICT: the fork() is STILL LOAD-BEARING even under ASan. Keep it.")
    return 0

if __name__ == "__main__":
    sys.exit(main())
