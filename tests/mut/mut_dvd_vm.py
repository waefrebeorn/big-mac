#!/usr/bin/env python3
"""R195 mutation: does the DVD VM gate catch wrong opcodes?

Six of the seven mutants below restore a bug that was actually in the tree
before R195. Every one of them produced a well-formed 8-byte instruction that
meant something other than the function name promised - the exact class of
defect that no output-only test can see, which is why this encoder had no gate
for its entire life.

  M1  JumpTT emitted CMD 0 (NOP) instead of CMD 2
  M2  JumpVTS_TT emitted CMD 2 (JumpTT's opcode) instead of CMD 3
  M3  set-op shifted left by one, doubling every arithmetic operation
  M4  set+link emitted in group 2 (SetSystem) instead of group 4
  M5  compare emitted in group 2 with a shifted op instead of group 5
  M6  conditional emitted in group 3 instead of group 6
  M7  SPRM mask widened to 0x1F, permitting the spec's invalid 0x98-0xFF range

Reported honestly. A mutant that still produces a valid instruction but the
wrong one is exactly the case this gate exists for, so those are reported as
caught on their merits.
"""
import os
import re
import subprocess
import sys

REPO = "/Users/waefrebeorn/Documents/big-mac"
SRC  = os.path.join(REPO, "src/wb_dvd_author.c")

def run_gate():
    b = subprocess.run(["make", "-s", "test_dvd_vm"],
                       cwd=REPO, capture_output=True, text=True, timeout=900)
    return b.returncode, b.stdout + b.stderr

def summary(out):
    ms = re.findall(r"(\d+) checks, (\d+) failures", out)
    if not ms: return None
    return (int(ms[-1][0]), int(ms[-1][1]))

MUTANTS = [
    ("M1 JumpTT emits CMD 0 (NOP) instead of 2",
     "    out[0] = 0x30;\n    out[1] = 0x02;               /* CMD = JumpTT */",
     "    out[0] = 0x30;\n    out[1] = 0x00;               /* MUTANT */"),

    ("M2 JumpVTS_TT emits CMD 2 (JumpTT's opcode) instead of 3",
     "    out[1] = 0x03;               /* CMD = JumpVTS_TT */",
     "    out[1] = 0x02;               /* MUTANT */"),

    ("M3 the set-op is shifted left by one again",
     "    out[0] = (uint8_t)(0x60 | (imm << 4) | (op & 0x0F));\n    out[1] = (uint8_t)(dst_reg & 0x0F);",
     "    out[0] = (uint8_t)(0x60 | (op << 1));   /* MUTANT */\n    out[1] = (uint8_t)(dst_reg & 0x0F);"),

    ("M4 set+link emitted as group 2 (SetSystem) instead of group 4",
     "    out[0] = (uint8_t)(0x80 | (imm << 4) | (op & 0x0F));",
     "    out[0] = (uint8_t)(0x40 | (op << 1));   /* MUTANT */"),

    ("M5 compare emitted as group 2 with a shifted op instead of group 5",
     "    out[0] = 0xA0;\n    out[1] = (uint8_t)((imm << 7) | ((cmp_op & 0x07) << 4) | (reg & 0x0F));",
     "    out[0] = (uint8_t)(0x50 | (cmp_op << 1));   /* MUTANT */\n    out[1] = (uint8_t)(reg & 0x0F);"),

    ("M6 conditional emitted as group 3 instead of group 6",
     "    out[0] = 0xC0;\n    out[1] = (uint8_t)((imm << 7) | ((cmp_op & 0x07) << 4) | (cmp_reg & 0x0F));",
     "    out[0] = (uint8_t)(0x60 | (cmp_op << 1));   /* MUTANT */\n    out[1] = (uint8_t)(cmp_reg & 0x0F);"),

    ("M7 the SPRM register byte is masked with 0x1F again",
     "        if (reg > 23) reg = 23;         /* VM_NUM_SPRM - 1 */",
     "        if (reg > 31) reg = 31;         /* MUTANT */"),
]

def main():
    rc, out = run_gate()
    base = summary(out)
    print(f"control (unmutated): rc={rc} {base}")
    if rc != 0 or base is None or base[1] != 0:
        print("CONTROL IS NOT CLEAN - fix the gate before trusting any mutant")
        return 2

    with open(SRC, "rb") as fh:
        orig = fh.read()

    missing = [n for n, old, new in MUTANTS
               if old not in orig.decode("utf-8", "replace")]
    if missing:
        print(f"\n{len(missing)} ANCHOR(S) MISSING - refusing to run:")
        for n in missing:
            print(f"  {n}")
        return 2
    print(f"  all {len(MUTANTS)} anchors present")

    results = []
    try:
        for name, old, new in MUTANTS:
            src = orig.decode("utf-8", "replace")
            with open(SRC, "w") as fh:
                fh.write(src.replace(old, new, 1))
            try:
                rc, out = run_gate()
                s = summary(out)
                kind = "caught" if rc != 0 else "missed"
                results.append((name, kind, s))
                print(f"  {kind.upper():8} {name}  -> gate {s}")
            finally:
                with open(SRC, "wb") as fh:
                    fh.write(orig)
                subprocess.run(["make", "-s", "-B", "test_dvd_vm"],
                               cwd=REPO, capture_output=True, timeout=900)
    finally:
        with open(SRC, "wb") as fh:
            fh.write(orig)
        subprocess.run(["make", "-s", "-B", "test_dvd_vm"],
                       cwd=REPO, capture_output=True, timeout=900)
        print("\n  tree restored from snapshot")

    caught = [r for r in results if r[1] == "caught"]
    missed = [r for r in results if r[1] != "caught"]
    print(f"\n{len(caught)}/{len(results)} caught")
    for name, kind, s in missed:
        print(f"  NOT a catch: {name} ({kind})")
    return 0 if not missed else 1

if __name__ == "__main__":
    sys.exit(main())
