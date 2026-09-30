#!/usr/bin/env python3
"""R205 mutation: does the sampler gate catch the field-order drift?

The defect: src/wb_sampler_inst.c defined a private wb_piano_note whose
`length` and `velocity` were swapped relative to wbus/wbus_compositor.h. Both
were 36 bytes with all-4-byte fields, so the compiler and linker were both
happy. The only symptom was wb_stutter_apply returning 0 retriggers for a note
the caller had given velocity = 1.0 - it read `length` (480) as the velocity,
and 480 is not a 0..1 velocity, so the decay test failed on the first hit.

Fixed by including the public header and deleting the ten private typedefs.
These mutants verify the gate is load-bearing for that mechanism.

  M1  the private/source view of velocity and length is swapped again
  M2  the velocity floor is inverted, so a silent note is emitted
  M3  retrigger_count is ignored and exactly one retrigger is written
  M4  the retrigger spacing is wrong (all retriggers land on the same tick)
  M5  velocity decay is not applied (every retrigger is full velocity)
  M6  the decay floor is far too low, so notes are emitted to 40 octaves below
      the threshold of hearing
"""
import os
import re
import subprocess
import sys

REPO = "/Users/waefrebeorn/Documents/big-mac"
SRC  = os.path.join(REPO, "src/wb_sampler_inst.c")

def run_gate():
    b = subprocess.run(["make", "-s", "test_sampler_inst"],
                       cwd=REPO, capture_output=True, text=True, timeout=900)
    return b.returncode, b.stdout + b.stderr

def summary(out):
    ms = re.findall(r"Results: (\d+)/(\d+) passed", out)
    if not ms: return None
    return (int(ms[-1][0]), int(ms[-1][1]) - int(ms[-1][0]))

MUTANTS = [
    ("M1 the decay reads the wrong field (the original defect's mechanism)",
     "        float vel = source->velocity * powf(cfg->velocity_decay, r);",
     "        float vel = (float)source->length * powf(cfg->velocity_decay, r);   /* MUTANT */"),

    ("M2 the velocity floor is inverted, so a silent note is emitted",
     "        if (vel < 0.05f) break;",
     "        if (vel > 0.05f) break;   /* MUTANT */"),

    ("M3 retrigger_count is ignored",
     "    for (int r = 0; r < cfg->retrigger_count; r++) {",
     "    for (int r = 0; r < 1; r++) {   /* MUTANT: count ignored */"),

    ("M4 every retrigger lands on the same tick",
     "        int r_tick = tick_pos + r * sub_ticks;",
     "        int r_tick = tick_pos;   /* MUTANT: no spacing */"),

    ("M5 velocity decay is not applied",
     "        float vel = source->velocity * powf(cfg->velocity_decay, r);",
     "        float vel = source->velocity;   /* MUTANT: no decay */"),

    ("M6 the decay floor is far below audibility",
     "        if (vel < 0.05f) break;",
     "        if (vel < 0.0000001f) break;   /* MUTANT */"),
]

def main():
    rc, out = run_gate()
    base = summary(out)
    print(f"control (unmutated): rc={rc} passed/failed={base}")
    if rc != 0 or base is None or base[1] != 0:
        print("CONTROL IS NOT CLEAN - fix the gate before trusting any mutant")
        return 2

    with open(SRC, "rb") as fh:
        orig = fh.read()
    text = orig.decode("utf-8", "replace")

    missing = [n for n, old, _ in MUTANTS if old not in text]
    if missing:
        print(f"\n{len(missing)} ANCHOR(S) MISSING - refusing to run:")
        for n in missing:
            print(f"  {n}")
        return 2
    print(f"  all {len(MUTANTS)} anchors present")

    results = []
    try:
        for name, old, new in MUTANTS:
            with open(SRC, "w") as fh:
                fh.write(text.replace(old, new, 1))
            try:
                rc, out = run_gate()
                s_ = summary(out)
                kind = "caught" if rc != 0 else "missed"
                results.append((name, kind, s_))
                print(f"  {kind.upper():8} {name}  -> gate {s_}")
            finally:
                with open(SRC, "wb") as fh:
                    fh.write(orig)
                subprocess.run(["make", "-s", "-B", "test_sampler_inst"],
                               cwd=REPO, capture_output=True, timeout=900)
    finally:
        with open(SRC, "wb") as fh:
            fh.write(orig)
        subprocess.run(["make", "-s", "-B", "test_sampler_inst"],
                       cwd=REPO, capture_output=True, timeout=900)
        print("\n  tree restored from snapshot")

    caught = [r for r in results if r[1] == "caught"]
    missed = [r for r in results if r[1] != "caught"]
    print(f"\n{len(caught)}/{len(results)} caught")
    for name, kind, s_ in missed:
        print(f"  NOT a catch: {name} ({kind})")
    return 0 if not missed else 1

if __name__ == "__main__":
    sys.exit(main())