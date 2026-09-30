#!/usr/bin/env python3
"""R199 mutation: does the Lottie gate catch a parser that reads the wrong format?

The defect: every animatable Lottie property is an object {"a":<0|1>,"k":<value>}
with both keys required, and parse_layer() read them as bare values. So
find_key(ks,"o") returned the '{', strtof("{") is 0.0, and every layer rendered
with opacity 0 - a successful render of nothing. The old gate's single
"nonzero" assertion was too close to the bug to catch it.

Each mutant below restores one piece of the old behaviour, or a related
misreading, and the gate must reject all of them.

  M1  the property object is not unwrapped (the original defect, for opacity)
  M2  the property object is not unwrapped for POSITION
  M3  the property object is not unwrapped for SCALE, and the 2-element array
      is read as a single scalar
  M4  the layer list is not reset on load, so a second document keeps the first
      document's layers
  M5  a refused load returns 0 instead of -1

Reported honestly: a mutant that produces byte-identical output would be
equivalent and is reported as such, not counted.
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
    """The LAST summary line. Some gates print one per nested sub-harness plus a
    total; re.search returns the first, which produced a FALSE CATCH in R196.
    The verdict is the exit code regardless."""
    ms = re.findall(r"(\d+) checks?, (\d+) failures?", out)
    if not ms: return None
    return (int(ms[-1][0]), int(ms[-1][1]))

OPACITY = "            layer->opacity = (op > 1.0f) ? op / 100.0f : op;"
POSITION = "        if (pos) { parse_float_array(prop_value(pos), layer->position, 2); }"
SCALE_ARR = "            parse_float_array(prop_value(s), sc, 2);"
RESET = "    anim->num_layers = 0;\n\n    const char *layers = find_key(json_str, \"layers\");"
NULLRET = "    if (!anim || !json_str) return -1;"

MUTANTS = [
    ("M1 opacity is read without unwrapping the property object",
     OPACITY,
     "            layer->opacity = parse_float(o);   /* MUTANT: no unwrap */"),

    ("M2 position is read without unwrapping the property object",
     POSITION,
     "        if (pos) { parse_float_array(pos, layer->position, 2); }  /* MUTANT */"),

    ("M3 scale is read as a single scalar instead of the [sx, sy] array",
     SCALE_ARR,
     "            sc[0] = sc[1] = parse_float(prop_value(s));   /* MUTANT */"),

    ("M4 the layer list is not reset, so a reload keeps the old layers",
     RESET,
     "    const char *layers = find_key(json_str, \"layers\");   /* MUTANT: no reset */"),

    ("M5 a refused load returns 0 instead of -1",
     NULLRET,
     "    if (!anim || !json_str) return 0;   /* MUTANT */"),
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
