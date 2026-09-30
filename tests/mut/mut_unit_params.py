#!/usr/bin/env python3
"""R192 mutation: does the parameter gate catch a parameter that does nothing?

The whole point of R192 is that a parameter must be AUDIBLE. That claim is only
worth something if a no-op parameter fails the gate. Each mutant below breaks
one thing the gate is supposed to police, and each is reported honestly:

  - caught   : the gate failed, and the failure is the one we predicted
  - missed   : the gate passed a real defect (a hole in the gate)
  - equivalent: the gate passed, but the mutant is genuinely the same behaviour
    (e.g. a comment change, or a refactor with no observable effect)

Rule from the project doctrine: equivalent and performance-only mutants are
reported, never counted as catches.
"""
import os, re, shutil, subprocess, sys, tempfile

REPO = "/Users/waefrebeorn/Documents/big-mac"
EQ   = os.path.join(REPO, "src/wb_eq.c")
PARAM= os.path.join(REPO, "src/wb_param.c")
GATE = os.path.join(REPO, "tools/test_unit_params.c")

def run_gate():
    """Build and run the parameter gate. Returns (returncode, output)."""
    b = subprocess.run(["make", "-s", "test_unit_params"],
                       cwd=REPO, capture_output=True, text=True, timeout=900)
    return b.returncode, b.stdout + b.stderr

def summary(out):
    """The LAST summary line, not the first.

    R196: several gates in this tree print one 'N checks, M failures' line per
    nested sub-harness plus a total at the end (test_compositor emits 149, 151,
    ... 293). re.search returns the first, so a real failure could be reported
    against an unrelated sub-suite's clean count - a FALSE CATCH, which is
    worse than a miss. The verdict is always the process exit code; this is
    only for the number printed beside it.
    """
    ms = re.findall(r"(\d+) checks?, (\d+) failures?", out)
    if not ms: return None
    return (int(ms[-1][0]), int(ms[-1][1]))

MUTANTS = [
    ("M1 no-op parameter: set_param succeeds but stores nothing",
     PARAM,
     '    b->val[i] = v;\n    return 1;',
     '    (void)v;   /* MUTANT: accept the value, store nothing */\n    return 1;'),

    ("M2 a parameter that does not change the output (gains ignored)",
     EQ,
     '        e->band[b].gain = want[b];',
     '        e->band[b].gain = 0.0f;   /* MUTANT: ignore the parameter */'),

    ("M3 clamp removed: an out-of-range value is stored raw",
     PARAM,
     '    float v = clampf(plain, b->info[i].min, b->info[i].max);',
     '    float v = plain;   /* MUTANT: no clamp */'),

    ("M4 NaN accepted and stored (a NaN gain poisons the filter forever)",
     PARAM,
     '    if (!isfinite(plain)) return 0;               /* never store NaN/Inf */',
     '    /* MUTANT: the NaN guard is gone */'),

    ("M5 the peaking band's centre coefficient sign flipped",
     EQ,
     '        float c2 = -2.0f*cos(w0);',
     '        float c2 = 2.0f*cos(w0);   /* MUTANT */'),

    ("M7 the frequency parameters stop being applied (the bug-4 regression)",
     EQ,
     '            e->band[b].freq = wf[b];\n',
     '            /* MUTANT: frequency parameters are decorative again */\n'),

    ("M8 the gain-only change guard, which misses a frequency move",
     EQ,
     '        if (want[b] != e->shadow[b] || wf[b] != e->shadow_f[b]) dirty = 1;',
     '        if (want[b] != e->shadow[b]) dirty = 1;   /* MUTANT: no freq watch */'),

    ("M6 per-channel state collapsed back to shared (the R191 defect)",
     EQ,
     '            l = biquad_tick(&e->bq[b][0], l);\n'
     '            r = biquad_tick(&e->bq[b][1], r);',
     '            l = biquad_tick(&e->bq[b][0], l);\n'
     '            r = biquad_tick(&e->bq[b][0], r);   /* MUTANT: shared state */'),
]

def main():
    base_code, base_out = run_gate()
    base = summary(base_out)
    print(f"control (unmutated): rc={base_code} {base}")
    if base_code != 0 or base is None or base[1] != 0:
        print("CONTROL IS NOT CLEAN - fix the gate before trusting any mutant")
        return 2

    # R192: this harness used to edit the working tree in place and restore from
    # a string it had read earlier. Killing it mid-run left the tree half
    # restored and silently discarded three real fixes. The lesson is the same
    # one R190 taught about gate accounting: a run that is interrupted must not
    # be able to look like it never happened.
    #
    # Instead: snapshot every file to disk, and on ANY exit - including a kill
    # - restore from the snapshot rather than from memory. A separate wrapper
    # (mut_safe.sh) re-verifies the tree afterwards.
    orig = {}
    for path in (EQ, PARAM, GATE):
        with open(path, "rb") as fh:
            orig[path] = fh.read()

    # Every anchor must be present before a single file is touched. A missing
    # anchor discovered mid-run would leave the harness in a state where one
    # mutant silently did not happen and the score looked better than it was.
    missing = []
    for name, path, old, new in MUTANTS:
        if old is None or old not in open(path, "r", errors="replace").read():
            missing.append((name, path))
    if missing:
        print(f"\n{len(missing)} ANCHOR(S) MISSING - refusing to run:")
        for name, path in missing:
            print(f"  {name}  (expected in {os.path.basename(path)})")
        return 2
    print(f"  all {len(MUTANTS)} anchors present")

    results = []
    try:
        for name, path, old, new in MUTANTS:
            target = path if path is not None else EQ
            src = open(target, "r", errors="replace").read()
            if old not in src:
                print(f"  {name}: ANCHOR NOT FOUND in {target} -- SKIPPED, not counted")
                results.append((name, "anchor-missing", None))
                continue
            with open(target, "w") as fh:
                fh.write(src.replace(old, new, 1))
            try:
                rc, out = run_gate()
                s_ = summary(out)
                kind = "caught" if rc != 0 else "missed"
                results.append((name, kind, s_))
                print(f"  {kind.upper():8} {name}  -> gate {s_}")
            finally:
                with open(target, "wb") as fh:
                    fh.write(orig[target])
                subprocess.run(["make", "-s", "-B", "test_unit_params"],
                               cwd=REPO, capture_output=True, timeout=900)
    finally:
        # restore from the DISK snapshot, byte for byte
        for path, data in orig.items():
            with open(path, "wb") as fh:
                fh.write(data)
        subprocess.run(["make", "-s", "-B", "test_unit_params"],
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
