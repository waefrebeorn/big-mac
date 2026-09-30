#!/usr/bin/env python3
"""R187: is the strengthened test_mesh gate load-bearing?

The first version of this script mutated the GATE, disabling assertions and
then observing that the gate passed. That proves nothing: disabling a check
cannot make the code under test misbehave. The mutants belong in the CODE.

  M1  wb_mesh_load_obj zeroes every coordinate it reads. vert_count stays 4,
      tri_count stays 2. This is the R186 shape exactly: the counts do not
      move, only the values do.
  M2  the loader emits the fan from the WRONG vertex - still 2 triangles,
      wrong indices, so the count cannot see it.
  M3  restore the old absolute paint assertion (rc[1] > 90). This MUST fail,
      which is the point: it demonstrates the old assertion could not pass on
      correct code, rather than being evidence of a defect.
"""
import subprocess, sys, os, re

R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GATE = f"{R}/tools/test_mesh.c"
SRC  = f"{R}/src/wb_mesh.c"
GSRC = open(GATE).read()
SSRC = open(SRC).read()

# --- the anchors, taken from the real source ---
a1 = None
m = re.search(r'(if \(line\[0\] == \'v\'.*?)m->nverts', SSRC, re.S)
if m:
    a1 = m.group(1)

# M1: zero the parsed coordinates right after they are read
M1_OLD = '            if (sscanf(line + 2, "%f %f %f", &x, &y, &z) == 3)\n                mesh_add_vert(m, x, y, z);'
M1_NEW = '            if (sscanf(line + 2, "%f %f %f", &x, &y, &z) == 3) {\n                x = y = z = 0.0f;   /* MUTANT M1: counts unchanged, values garbage */\n                mesh_add_vert(m, x, y, z);\n            }'
M2_OLD = '            for (int i = 1; i + 1 < ni; i++)\n                mesh_add_tri(m, idx[0], idx[i], idx[i+1], 200, 200, 200);'
M2_NEW = '            for (int i = 1; i + 1 < ni; i++)\n                mesh_add_tri(m, idx[i], idx[0], idx[i+1], 200, 200, 200); /* MUTANT M2 */'

def clean():
    for p in [f"{R}/build/wb_test_mesh", f"{R}/build/tools/test_mesh.o",
              f"{R}/build/src/wb_mesh.o"]:
        if os.path.exists(p): os.remove(p)

def gate():
    r = subprocess.run(["make", "test_mesh"], cwd=R,
                       capture_output=True, text=True, timeout=600)
    out = r.stdout + r.stderr
    m = re.search(r"(\d+) checks, (\d+) failures", out)
    return (m.group(0) if m else "<no summary>"), r.returncode

def main():
    print("=== 0. baseline on CORRECT source (must PASS) ===")
    clean(); summ, rc = gate()
    print(f"  {summ}  exit={rc}")
    if rc != 0:
        print("  *** baseline not clean - stop ***"); return 2

    print("\n=== 1. M1: the OBJ loader zeroes every coordinate (must FAIL) ===")
    if M1_OLD not in SSRC:
        print("  M1 anchor missing - stop"); return 2
    open(SRC, "w").write(SSRC.replace(M1_OLD, M1_NEW, 1))
    try:
        clean(); summ, rc = gate()
        print(f"  {summ}  exit={rc}  -> {'CAUGHT' if rc else 'SURVIVED'}")
        m1_ok = rc != 0
    finally:
        open(SRC, "w").write(SSRC)

    print("\n=== 2. M2: the fan is emitted from the wrong vertex (must FAIL) ===")
    if M2_OLD not in SSRC:
        print("  M2 anchor missing - stop"); return 2
    open(SRC, "w").write(SSRC.replace(M2_OLD, M2_NEW, 1))
    try:
        clean(); summ, rc = gate()
        print(f"  {summ}  exit={rc}  -> {'CAUGHT' if rc else 'SURVIVED'}")
        m2_ok = rc != 0
    finally:
        open(SRC, "w").write(SSRC)

    print("\n=== 3. M3: restore the OLD absolute paint assertion (must FAIL) ===")
    M3_OLD = 'CHECK(rc[1] > 20 && rc[0] * 8 < rc[1],'
    M3_NEW = 'CHECK(rc[1] > 90 && rc[0] * 8 < rc[1],'
    open(GATE, "w").write(GSRC.replace(M3_OLD, M3_NEW, 1))
    try:
        clean(); summ, rc = gate()
        print(f"  {summ}  exit={rc}  -> the old assertion {'FAILS' if rc else 'passes'}"
              f" on correct code (this is the defect it found)")
        m3_ok = rc != 0
    finally:
        open(GATE, "w").write(GSRC)

    print("\n--- summary ---")
    print(f"  M1 the OBJ loader garbage-ising every coordinate is CAUGHT   {m1_ok}")
    print(f"  M2 a fan from the wrong vertex is CAUGHT                     {m2_ok}")
    print(f"  M3 the old absolute paint assertion is shown to be WRONG     {m3_ok}")
    ok = m1_ok and m2_ok and m3_ok
    print(f"\nsrc restored:  {'yes' if open(SRC).read()==SSRC else 'NO - STOP'}")
    print(f"gate restored:{'yes' if open(GATE).read()==GSRC else 'NO - STOP'}")
    print(f"\n{'GATE IS LOAD-BEARING' if ok else 'GATE IS PARTIALLY LOAD-BEARING'}")
    return 0

if __name__ == "__main__":
    sys.exit(main())
