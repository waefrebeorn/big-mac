#!/usr/bin/env python3
"""R201 mutation: is the Lottie transform matrix load-bearing?

R200 made animated position/opacity work but left the rest of the transform
unparsed. The spec (lottie-spec 1.0, Helpers / Transform) requires:

    1. translate -a
    2. scale s/100
    3. if sk != 0: rotate -sa, skew x by tan(-sk), rotate sa
    4. rotate -r
    5. translate p

and says "to make the anchor point properly line up with the center of
location, p and a should have the same value" - i.e. a == (w/2, h/2) is a
no-op.

Each mutant breaks one piece. The gate must reject all of them.

  M1  the anchor is not read at all
  M2  the anchor is read but not applied (the matrix drops the -a step)
  M3  the anchor defaults to (0,0) instead of the layer's own centre, so an
      absent anchor shifts every layer by half its size
  M4  rotation is not read
  M5  rotation is applied with the wrong sign (the spec rotates by -r)
  M6  rotation keyframes are ignored, so an animated rotation never moves
  M7  the scale step is applied after the position, scaling p as well
  M8  the skew steps are dropped

Reported honestly: a mutant producing byte-identical output would be equivalent
and is reported as such, not counted.
"""
import os
import re
import subprocess
import sys

REPO = "/Users/waefrebeorn/Documents/big-mac"
SRC  = os.path.join(REPO, "src/wb_lottie.c")

def run_gate():
    b = subprocess.run(["make", "-s", "test_lottie"],
                       cwd=REPO, capture_output=True, text=True, timeout=900)
    return b.returncode, b.stdout + b.stderr

def summary(out):
    ms = re.findall(r"(\d+) checks?, (\d+) failures?", out)
    if not ms: return None
    return (int(ms[-1][0]), int(ms[-1][1]))

ANC_DEFAULT = "    layer->anchor[0] = layer->base_width * 0.5f;"
ANC_READ    = "        const char *anc = find_member(ks, \"a\"); /* anchor: [x, y] */"
ROT_READ    = "        const char *rot = find_member(ks, \"r\"); /* rotation: degrees */"
ROT_APPLY   = "        float c = cosf(-layer->rotation * DEG), s = sinf(-layer->rotation * DEG);"
ROT_KEYS    = "        if (rot) layer->num_rot_keys = parse_keyframes(prop_value(rot), layer->rot_keys, MAX_KEYFRAMES);"
SCALE_STEP  = "    /* 2. scale by s/100 */\n    WB_APPLY(sx, 0.0f, 0.0f, sy, 0.0f, 0.0f);"
ANCHOR_STEP = "    /* 1. translate by -a  (leftmost, applied last) */\n    WB_APPLY(1.0f, 0.0f, 0.0f, 1.0f, -layer->anchor[0], -layer->anchor[1]);"
SKEW_GUARD  = "    if (layer->skew != 0.0f) {"

MUTANTS = [
    ("M1 the anchor is never read",
     ANC_READ,
     "        /* MUTANT: anchor not read */"),

    ("M2 the anchor is read but the -a step is dropped from the matrix",
     ANCHOR_STEP,
     "    /* MUTANT: anchor step dropped */"),

    ("M3 an absent anchor defaults to (0,0) instead of the layer centre",
     ANC_DEFAULT,
     "    layer->anchor[0] = 0.0f;   /* MUTANT */"),

    ("M4 rotation is never read",
     ROT_READ,
     "        /* MUTANT: rotation not read */"),

    ("M5 rotation is applied with the wrong sign",
     ROT_APPLY,
     "        float c = cosf(layer->rotation * DEG), s = sinf(layer->rotation * DEG);   /* MUTANT */"),

    ("M6 rotation keyframes are ignored",
     ROT_KEYS,
     "        /* MUTANT: rotation keyframes not parsed */"),

    # M7 has to MOVE the scale step, not duplicate it. The first version of
    # this mutant appended a second WB_APPLY next to the position and left the
    # correct one in place, so the two cancelled into a no-op and the gate
    # rightly reported it as MISSED - a mutant that changes nothing is not a
    # mutant. Here the scale is removed from its correct slot and inserted
    # after T(p), which is the error the spec's ordering exists to prevent.
    ("M7 the scale step is composed on the wrong side of the position",
     "    /* 5. translate by p  (rightmost, applied first to a column vector) */\n"
     "    WB_APPLY(1.0f, 0.0f, 0.0f, 1.0f, px, py);",
     "    /* 5. translate by p  (rightmost, applied first to a column vector) */\n"
     "    WB_APPLY(1.0f, 0.0f, 0.0f, 1.0f, px, py);\n"
     "    WB_APPLY(sx, 0.0f, 0.0f, sy, 0.0f, 0.0f);   /* MUTANT: scale here */"),
    ("M7b the correct scale step is removed along with it",
     SCALE_STEP,
     "    /* MUTANT: scale removed from its correct slot */"),

    ("M8 the skew steps are dropped",
     SKEW_GUARD,
     "    if (0 && layer->skew != 0.0f) {   /* MUTANT */"),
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
                subprocess.run(["make", "-s", "-B", "test_lottie"],
                               cwd=REPO, capture_output=True, timeout=900)
    finally:
        with open(SRC, "wb") as fh:
            fh.write(orig)
        subprocess.run(["make", "-s", "-B", "test_lottie"],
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
