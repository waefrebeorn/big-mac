#!/usr/bin/env python3
"""R200 mutation: is the Lottie animation path load-bearing, or does the gate
just assert on static frames?

R199 made the STATIC property form work: {"a":0,"k":value}. Every animatable
property in a real Bodymovin export is {"a":1,"k":[keyframes]}, and that path
was dead - the keyframe arrays on lottie_layer_t existed, interpolate_keyframes
existed, render_frame already called it, and nothing ever populated the arrays.

Each mutant below breaks one piece of that path in a way a real file would
expose. The gate must reject all of them.

  M1  keyframes are not parsed at all (the R199 state: static read only)
  M2  the keyframe array stops after the first keyframe - a two-keyframe
      animation frozen at its opening value
  M3  time is passed to the interpolator in SECONDS instead of frames
  M4  the "h":1 hold flag is ignored, so a stepped animation fades
  M5  a keyframe with no "s" is recorded as a 0 instead of being skipped
  M6  interpolated opacity is not normalised from 0-100 to 0-1
  M7  find_member is not used for the transform scale, so a keyframe's own "s"
      shadows the layer's scale and the layer is drawn at the wrong size
  M8  the depth scan treats a closed object as a failure, so every animation
      parses as zero keyframes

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

POS_CALL = ('        if (pos) layer->num_pos_keys = parse_keyframes(prop_value(pos), '
            'layer->pos_keys, MAX_KEYFRAMES);')

MUTANTS = [
    ("M1 keyframes are never parsed",
     POS_CALL,
     "        /* MUTANT: no keyframe parsing */"),

    ("M2 the keyframe array stops after the first keyframe",
     "        cur = skip_ws(end);\n        if (*cur == ',') { cur++; continue; }\n        break;",
     "        break;   /* MUTANT: only the first keyframe */"),

    ("M3 the interpolator is given seconds where it expects frames",
     "        float time_frame = time_sec * (float)anim->fps;",
     "        float time_frame = time_sec;   /* MUTANT */"),

    ("M4 the h:1 hold flag is ignored",
     "            if (keys[i].hold) return keys[i].value[comp];",
     "            /* MUTANT: hold ignored */"),

    ("M5 a keyframe with no value is recorded as zero",
     "        const char *s = find_member(obj, \"s\");\n        if (!s) { cur = end; continue; }",
     "        const char *s = find_member(obj, \"s\");\n        if (!s) { static int once; if (!once++) fprintf(0, \"\"); memset(&keys[n], 0, sizeof(keys[n])); n++; cur = end; continue; }  /* MUTANT */"),

    ("M6 interpolated opacity is not normalised from 0-100",
     "            opacity = (op > 1.0f) ? op / 100.0f : op;",
     "            opacity = op;   /* MUTANT */"),

    ("M7 the transform scale is read with the collision-prone lookup",
     "        const char *s = find_member(ks, \"s\"); /* scale: [sx, sy] in percent */",
     "        const char *s = find_key(ks, \"s\"); /* MUTANT: strstr again */"),

    ("M8 a closed keyframe object is treated as a parse failure",
     "        if (!closed) break;",
     "        if (!depth) break;   /* MUTANT: 0 means success, not failure */"),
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
