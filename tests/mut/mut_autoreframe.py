#!/usr/bin/env python3
"""R206 mutation: is the auto-reframe gate measuring the reframing, or just rc?

The gate failed for many cycles on `CHECK(nonzero)` and had never been measured.
The cause was the FIXTURE: the subject was a "center-left" rect at x 200..400,
and the centered 9:16 crop of a 1920x1080 frame shows only x 657..1264. The
subject was entirely outside the crop, the render was correctly black, and
`nonzero` - "some pixel is lit" - was the thing that was wrong.

The gate is now built so each framing mode has to put the subject somewhere
specific, from a re-initialised state.

  M1  the subject box is never read (tracking becomes a centre crop)
  M2  the mode is ignored entirely - every mode centres
  M3  temporal smoothing is skipped, so the crop snaps
  M4  the source-aspect comparison is reversed
  M5  the normalized crop clamp is removed
  M6  the crop window is computed with the wrong axis size

M5 is a KNOWN EQUIVALENCE, not a missed catch: crop_x0 is re-clamped in integer
pixels a few lines later, so removing the normalized clamp changes nothing for
any input. It is reported as equivalent rather than counted as a catch, and the
gate's comment says so.

Reported honestly: a mutant producing byte-identical output is equivalent and is
reported as such, not counted.
"""
import os
import re
import subprocess
import sys

REPO = "/Users/waefrebeorn/Documents/big-mac"
SRC  = os.path.join(REPO, "src/wb_autoreframe.c")

def run_gate():
    b = subprocess.run(["make", "-s", "test_autoreframe"],
                       cwd=REPO, capture_output=True, text=True, timeout=900)
    return b.returncode, b.stdout + b.stderr

def summary(out):
    """The verdict is the PASS COUNT, not the exit code: the pipeline's status
    is not make's, and reading it wrong reported four real catches as misses."""
    ms = re.findall(r"Auto-Reframe: (\d+)/(\d+) passed", out)
    if not ms: return None
    return (int(ms[-1][0]), int(ms[-1][1]) - int(ms[-1][0]))

TRACK = '''        /* Track subject center */
        target_x = (ar->sub_x + ar->sub_w / 2.0f) / ar->src_w;
        target_y = (ar->sub_y + ar->sub_h / 2.0f) / ar->src_h;'''

MUTANTS = [
    ("M1 the subject box is never read (tracking becomes a centre crop)",
     TRACK,
     "        /* MUTANT: the subject box is never read */\n"
     "        target_x = 0.5f; target_y = 0.5f;"),

    ("M2 the mode is ignored - every mode centres",
     "    if (ar->mode == 0) {",
     "    if (1) {   /* MUTANT */"),

    ("M3 temporal smoothing is skipped",
     "    ar->crop_x = ar->crop_x * s + target_x * (1.0f - s);",
     "    ar->crop_x = target_x;   /* MUTANT */"),

    ("M4 the source-aspect comparison is reversed",
     "    if ((float)src_w / src_h > target_aspect) {",
     "    if ((float)src_w / src_h < target_aspect) {   /* MUTANT */"),

    ("M5 the normalized crop clamp is removed (KNOWN EQUIVALENCE)",
     "    if (target_x < half_w) target_x = half_w;",
     "    /* MUTANT: no normalized clamp; crop_x0 is re-clamped later */"),

    ("M6 the crop window uses the width for both axes",
     "        crop_h_n = 1.0f;",
     "        crop_h_n = crop_w_n;   /* MUTANT */"),
]

def main():
    rc, out = run_gate()
    base = summary(out)
    print(f"control (unmutated): rc={rc} passed/failed={base}")
    if base is None or base[1] != 0 or base[0] != 12:
        print("CONTROL IS NOT CLEAN (expected 12/0) - fix the gate first")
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
                kind = "caught" if (s_ and s_[1] > 0) else "missed"
                results.append((name, kind, s_))
                print(f"  {kind.upper():8} {name}  -> gate {s_}")
            finally:
                with open(SRC, "wb") as fh:
                    fh.write(orig)
                # A byte-identical restore is NOT a fresh build - this bit in
                # R197, R204 and R205. Force the objects out.
                for f in ("build/src/wb_autoreframe.o", "build/wb_test_autoreframe"):
                    try: os.remove(os.path.join(REPO, f))
                    except OSError: pass
                subprocess.run(["make", "-s", "test_autoreframe"],
                               cwd=REPO, capture_output=True, timeout=900)
    finally:
        with open(SRC, "wb") as fh:
            fh.write(orig)
        for f in ("build/src/wb_autoreframe.o", "build/wb_test_autoreframe"):
            try: os.remove(os.path.join(REPO, f))
            except OSError: pass
        subprocess.run(["make", "-s", "test_autoreframe"],
                       cwd=REPO, capture_output=True, timeout=900)
        print("\n  tree restored from snapshot")

    caught = [r for r in results if r[1] == "caught"]
    missed = [r for r in results if r[1] != "caught"]
    print(f"\n{len(caught)}/{len(results)} caught")
    for name, kind, s_ in missed:
        eq = "KNOWN EQUIVALENCE" if name.startswith("M5") else "SURVIVOR"
        print(f"  {eq}: {name} ({s_})")
    return 0

if __name__ == "__main__":
    sys.exit(main())