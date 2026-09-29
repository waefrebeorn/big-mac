#!/usr/bin/env python3
"""R184: mutation-test the Makefile structural gate.

A gate that cannot fail on the defect it names is not a gate. The R183 orphan
is re-inserted into the real Makefile, plus two more defects the gate claims to
catch. All three must FAIL the gate; the clean Makefile must PASS it.
"""
import subprocess, sys, os

import os
R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GATE = f"{R}/build/wb_test_makefile_rules"
REAL = f"{R}/Makefile"
real = open(REAL).read()

if not os.path.exists(GATE):
    print("gate binary missing; build it first"); sys.exit(2)

def run(path):
    r = subprocess.run([GATE, path], capture_output=True, text=True, timeout=60)
    fails = [l for l in r.stdout.split("\n") if "[FAIL]" in l]
    return r.returncode, fails, r.stdout

def write(name, text):
    p = f"/tmp/Mk184_{name}.txt"
    open(p, "w").write(text)
    return p

# ---- M0: the clean Makefile must PASS ----
rc, fails, out = run(REAL)
print("=== M0 clean Makefile (must PASS) ===")
if rc == 0:
    print("  [PASS] 0 failures")
    print("  " + out.strip().split("\n")[1].strip())
    print("  " + out.strip().split("\n")[-1].strip())
else:
    print(f"  [FAIL] clean Makefile reported {len(fails)} failures:")
    for l in fails[:6]: print("     ", l.strip())
M0 = (rc == 0)

# ---- M1: the R183 orphan, verbatim, under a comment line ----
orphan = ("# ---- R154 YTPMV project model + video director ----\n"
          "\t$(CC) $(CFLAGS) -o $@ $< -lm\n")
i = real.find("# ---- R157 Sentence mixer ----")
M1file = write("orphan", real[:i] + orphan + "\n" + real[i:])
rc, fails, _ = run(M1file)
print("\n=== M1 R183 orphan re-inserted (must FAIL) ===")
for l in fails[:3]: print("     ", l.strip())
M1 = (rc != 0 and any(("clobber" in l or "no target above" in l) for l in fails))

# ---- M2: a target defined twice, the second with a recipe ----
dup = "build/wb_dup_probe: build/tools/a.o\n\t$(CC) -o $@ $^\n"
dup2 = "build/wb_dup_probe: build/tools/b.o\n\t$(CC) -o $@ $^\n"
j = real.find("# ---- R157 Sentence mixer ----")
M2file = write("dup", real[:j] + dup + dup2 + "\n" + real[j:])
rc, fails, _ = run(M2file)
print("\n=== M2 duplicate target with two recipes (must FAIL) ===")
for l in fails[:3]: print("     ", l.strip())
M2 = (rc != 0 and any("silently overridden" in l for l in fails))

# ---- M3: $< used with no prerequisites ----
M3body = "build/wb_nopre_probe:\n\t$(CC) -o $@ $<\n"
M3file = write("nopre", real[:j] + M3body + "\n" + real[j:])
rc, fails, _ = run(M3file)
print("\n=== M3 $< with no prerequisites (must FAIL) ===")
for l in fails[:3]: print("     ", l.strip())
M3 = (rc != 0 and any("expand to nothing" in l for l in fails))

print("\n--- mutation results ---")
for name, ok in [("M0 clean passes", M0), ("M1 orphan caught", M1),
                 ("M2 duplicate caught", M2), ("M3 no-prereq caught", M3)]:
    print(f"  {'[PASS]' if ok else '[FAIL]'} {name}")

allok = M0 and M1 and M2 and M3
print(f"\n{'GATE IS LOAD-BEARING' if allok else 'GATE IS NOT LOAD-BEARING'}")
sys.exit(0 if allok else 1)
