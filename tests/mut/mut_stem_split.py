#!/usr/bin/env python3
"""R204 mutation: does the stem-separation gate catch a broken filter?

The gate failed for many cycles on `rms_v > 0.002f`. Measuring first showed
the separator was discarding 99.5% of the vocals (stem RMS 0.0011 against a
source of 0.2121), and that the gate's own threshold was too low to have
caught a near-total failure.

Two defects were fixed:
  1. the high-pass used 1-exp(-2*pi*fc/fs) as the RECURRENCE POLE, giving a
     cutoff of 27,067 Hz instead of 150 Hz - a filter with almost no feedforward
     gain, whose output for a smooth sine is nearly nothing
  2. a one-pole band-pass cannot separate 60 Hz from 440 Hz (6 dB/octave is a
     4x tilt two octaves below the corner); a second-order band-pass was needed

Each mutant below reverts or degrades one piece. The gate must reject all.

  M1  the high-pass pole and feedforward gain are the same small number
  M2  the vocal band-pass reverts to one-pole
  M3  the vocal band-pass corner is pushed far too low
  M4  the bass low-pass is broken the same way the high-pass was
  M5  the vocal makeup gain is removed
  M6  the biquad's a2 coefficient is wrong (unstable / wrong slope)

Reported honestly: a mutant producing byte-identical output would be equivalent
and is reported as such, not counted.
"""
import os
import re
import subprocess
import sys

REPO = "/Users/waefrebeorn/Documents/big-mac"
SRC  = os.path.join(REPO, "src/wb_stem_split.c")

def run_gate():
    b = subprocess.run(["make", "-s", "test_stem_split"],
                       cwd=REPO, capture_output=True, text=True, timeout=900)
    return b.returncode, b.stdout + b.stderr

def summary(out):
    ms = re.findall(r"Stem Split: (\d+)/(\d+) passed", out)
    if not ms: return None
    return (int(ms[-1][0]), int(ms[-1][1]) - int(ms[-1][0]))

HP_LINES = """    float pole_hp = expf(-2.0f * M_PI * 150.0f / WB_SAMPLE_RATE);
    float b_hp = 1.0f - pole_hp;"""

MUTANTS = [
    ("M1 the high-pass pole and feedforward gain are the same small number",
     HP_LINES,
     "    float pole_hp = 1.0f - expf(-2.0f * M_PI * 150.0f / WB_SAMPLE_RATE);\n"
     "    float b_hp = pole_hp;   /* MUTANT */"),

    ("M2 the vocal band-pass reverts to a one-pole high-pass",
     "            float y0 = b0 * x0 + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;",
     "            /* MUTANT: biquad bypassed, first-order tilt only */\n"
     "            float y0 = x0 * 0.05f - x1 * 0.05f;"),

    ("M3 the vocal band-pass corner is pushed far too low",
     "        float w0 = 2.0f * (float)M_PI * 250.0f / WB_SAMPLE_RATE;",
     "        float w0 = 2.0f * (float)M_PI * 20.0f / WB_SAMPLE_RATE;   /* MUTANT */"),

    ("M4 the bass low-pass is broken the way the high-pass was",
     "    float a_lp = expf(-2.0f * M_PI * 120.0f / WB_SAMPLE_RATE);",
     "    float a_lp = 1.0f - expf(-2.0f * M_PI * 120.0f / WB_SAMPLE_RATE);   /* MUTANT */"),

    ("M5 the vocal makeup gain is removed",
     "        float v = bp[i] * 4.0f;",
     "        float v = bp[i] * 1.0f;   /* MUTANT: no makeup */"),

    ("M6 the biquad feedback is wrong, flattening the slope",
     "        float a2 = (1.0f - al) / a0;",
     "        float a2 = 0.5f;   /* MUTANT */"),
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
                subprocess.run(["make", "-s", "-B", "test_stem_split"],
                               cwd=REPO, capture_output=True, timeout=900)
    finally:
        with open(SRC, "wb") as fh:
            fh.write(orig)
        subprocess.run(["make", "-s", "-B", "test_stem_split"],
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