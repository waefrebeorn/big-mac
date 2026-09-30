#!/usr/bin/env python3
"""R196 mutation: does test_anim2 catch an unwired camera?

The defect: wb_anim_render_frame sampled the keyed camera into
cam_rx/cam_ry/cam_dist and never handed any of it to the rasteriser.
cam_rx/cam_ry were consumed only by the BILLBOARD and LOOKCAM paths, and
cam_dist was not read at all. wb_rast_create() initialises r->dist to 6.0, so
every frame rendered from a fixed 6-unit camera.

Each mutant below removes or falsifies that wiring in a different way:

  M1  the set_camera call is deleted - the original defect, verbatim
  M2  the distance is hard-coded to 6.0, ignoring the sampled value
  M3  the distance is passed in the y_off slot instead
  M4  the distance is inverted, so dolly-in enlarges and dolly-out shrinks
  M5  a key_camera with a zero or negative distance is accepted instead of
      refused, so an invalid key silently pins the camera

Reported honestly. M1 and M2 are the real bug; M3-M5 are the ways a partial
wiring would look, and the gate should reject all of them.
"""
import os
import re
import subprocess
import sys

REPO = "/Users/waefrebeorn/Documents/big-mac"
SRC  = os.path.join(REPO, "src/wb_anim.c")
SCENE = os.path.join(REPO, "projects/flythrough.bmscene")

CALL = "    wb_rast_set_camera(r, cam_rx, cam_ry, 0.0f, cam_dist, 0.0f);"
GUARD = "    if (!a || t < 0 || a->ncam_keys >= WB_ANIM_MAX_KEYS || dist <= 0) return -1;"

MUTANTS = [
    ("M1 the set_camera call is deleted (the original defect)",
     CALL, ""),

    ("M2 the sampled distance is replaced with the old hard-coded 6.0",
     CALL,
     "    wb_rast_set_camera(r, cam_rx, cam_ry, 0.0f, 6.0f, 0.0f);   /* MUTANT */"),

    ("M3 the distance is passed in the y_off slot instead",
     CALL,
     "    wb_rast_set_camera(r, cam_rx, cam_ry, 0.0f, 0.0f, cam_dist);   /* MUTANT */"),

    ("M4 the distance is inverted, so dolly-in shrinks instead",
     CALL,
     "    wb_rast_set_camera(r, cam_rx, cam_ry, 0.0f, 1.0f/cam_dist, 0.0f); /* MUTANT */"),

    ("M5 key_camera accepts a non-positive distance",
     GUARD,
     "    if (!a || t < 0 || a->ncam_keys >= WB_ANIM_MAX_KEYS) return -1; /* MUTANT */"),
]

# The scene-format mutant is a different file and a different gate, so it is
# run separately: the scene is the fixture, and the compositor gate is what
# judges it.
SCENE_MUTANTS = [
    ("S1 the scene's camera keys are removed (the original camera-less scene)",
     "camera 0.0 0.30 0.50 20.0\ncamera 4.0 0.30 0.50 20.0\n\n", ""),
    ("S2 the rings are moved back behind the camera",
     "key 0 4.0 0 0 -10 1", "key 0 4.0 0 0 -60 1"),
]

def run_gate(target="test_anim2"):
    b = subprocess.run(["make", "-s", target],
                       cwd=REPO, capture_output=True, text=True, timeout=900)
    return b.returncode, b.stdout + b.stderr

def summary(out):
    """The LAST 'N checks, M failures' line, not the first.

    R196: this used re.search, which returns the FIRST match. Several gates in
    this tree print one summary per nested sub-harness and a total at the end -
    test_compositor emits lines for 149, 151, 153 ... 293 checks. Taking the
    first meant the harness read 149/0 as the result, and a scene mutant that
    genuinely failed was reported as CAUGHT with 0 failures, because the parse
    looked at a nested sub-suite that was itself fine.

    That is a false catch, which is worse than a miss: it inflates the score
    with a defect the gate never actually saw. The verdict is taken from the
    process exit code; the counts are only reported for context.
    """
    ms = re.findall(r"(\d+) checks, (\d+) failures", out)
    if not ms: return None
    return (int(ms[-1][0]), int(ms[-1][1]))

def main():
    rc, out = run_gate()
    base = summary(out)
    print(f"control (unmutated): rc={rc} {base}")
    if rc != 0 or base is None or base[1] != 0:
        print("CONTROL IS NOT CLEAN - fix the gate before trusting any mutant")
        return 2

    with open(SRC, "rb") as fh:
        orig = fh.read()
    text = orig.decode("utf-8", "replace")

    missing = [n for n, old, new in MUTANTS if old not in text]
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
                s = summary(out)
                kind = "caught" if rc != 0 else "missed"
                results.append((name, kind, s))
                print(f"  {kind.upper():8} {name}  -> gate {s}")
            finally:
                with open(SRC, "wb") as fh:
                    fh.write(orig)
                subprocess.run(["make", "-s", "-B", "test_anim2"],
                               cwd=REPO, capture_output=True, timeout=900)
    finally:
        with open(SRC, "wb") as fh:
            fh.write(orig)
        subprocess.run(["make", "-s", "-B", "test_anim2"],
                       cwd=REPO, capture_output=True, timeout=900)
        print("\n  tree restored from snapshot")

    # ---- the scene fixture, judged by the compositor gate ----
    rc, out = run_gate("test_compositor")
    base_c = summary(out)
    print(f"\ncompositor control: rc={rc} {base_c}")
    if rc != 0 or base_c is None or base_c[1] != 0:
        print("COMPOSITOR CONTROL IS NOT CLEAN - fix it before trusting scene mutants")
        return 2

    with open(SCENE, "rb") as fh:
        scene_orig = fh.read()
    scene_text = scene_orig.decode("utf-8", "replace")
    for name, old_s, new_s in SCENE_MUTANTS:
        if old_s not in scene_text:
            print(f"  {name}: ANCHOR MISSING -- skipped, not counted")
            results.append((name, "anchor-missing", None))
            continue
        with open(SCENE, "w") as fh:
            fh.write(scene_text.replace(old_s, new_s, 1))
        try:
            rc, out = run_gate("test_compositor")
            s_ = summary(out)
            kind = "caught" if rc != 0 else "missed"
            results.append((name, kind, s_))
            print(f"  {kind.upper():8} {name}  -> gate {s_}")
        finally:
            with open(SCENE, "wb") as fh:
                fh.write(scene_orig)
            subprocess.run(["make", "-s", "-B", "test_compositor"],
                           cwd=REPO, capture_output=True, timeout=900)

    caught = [r for r in results if r[1] == "caught"]
    missed = [r for r in results if r[1] != "caught"]
    print(f"\n{len(caught)}/{len(results)} caught")
    for name, kind, s_ in missed:
        print(f"  NOT a catch: {name} ({kind})")
    return 0 if not missed else 1

if __name__ == "__main__":
    sys.exit(main())
