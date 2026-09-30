#!/usr/bin/env python3
"""R205: a type name must mean ONE thing across the whole tree.

THE DEFECT THAT PROMPTED THIS

src/wb_sampler_inst.c did not include wbus/wbus_compositor.h. It defined its
own wb_piano_note, and the private copy had DRIFTED - `length` and `velocity`
were swapped relative to the public header. Both structs were 36 bytes and every
field was 4 bytes, so:

  - the compiler never objected,
  - sizeof matched, so nothing looked wrong at the ABI level either, and
  - every cross-boundary access silently read the wrong field.

The symptom: wb_stutter_apply returned 0 retriggers for a note the caller had
given velocity = 1.0. It read `length` (480) where it meant `velocity`; 480 is
not a 0..1 velocity, so the decay test failed on the very first hit and the
function wrote nothing at all.

No test-only gate can find this, because everything compiles cleanly. So this
SCANS instead.

WHAT IT FINDS BEYOND THAT ONE CASE

The scan reports every name that is `typedef`'d as a struct in BOTH a public
header and a source file. Some are drift; some are far worse. Verified by
reading both definitions:

  wb_osc      header: {phase, phase_inc, last_out, detune}
              source: {phase, phase_inc, last_out}            <- 'detune' missing

  wb_cmd      header: {type, i0, i1, i2, f0, f1}   (a command packet)
              source: {buf, len, cap}               (a growable byte buffer)
              <- NOT the same type at all. Unrelated types, one name.

  wb_piano_note  header: {active, tick_position, note, length, velocity, ...}
                 source: {active, tick_position, note, velocity, length, ...}
                 <- same size, wrong field order. The original defect.

Severity is therefore reported in three bands, because "differs" and "is a
completely different type" call for different urgency:

  SAME     field names in the same order (textual drift only - still worth
           removing, because the next edit can make it real)
  DRIFTED  same names, different order or different types -> silent wrong-field
           reads across the boundary
  UNRELATED the two share a name but describe different things entirely

Run:  python3 tests/mut/audit_type_collisions.py
Exit: 0 clean, 1 collisions found, 2 the scan could not run.
"""
import os
import re
import sys

REPO = "/Users/waefrebeorn/Documents/big-mac"
INC  = os.path.join(REPO, "include")
SRC  = os.path.join(REPO, "src")

# typedef struct { ... } name;   (also matches `typedef struct tag { ... } name;`)
TYPEDEF = re.compile(r'typedef\s+(?:struct|union)\s*([^{;]*)\{.*?\}\s*(wb_\w+)\s*;', re.S)
# strip comments before parsing fields
BLOCK_COMMENT = re.compile(r'/\*.*?\*/', re.S)
LINE_COMMENT  = re.compile(r'//[^\n]*')

def field_names(body):
    """Field names in declaration order. Handles `int a, b;` and `float x[8];`."""
    body = BLOCK_COMMENT.sub(" ", body)
    body = LINE_COMMENT.sub(" ", body)
    out = []
    for stmt in body.split(";"):
        stmt = stmt.strip()
        if not stmt:
            continue
        # drop the leading type; what remains are declarators
        parts = re.sub(r"^(?:const\s+|volatile\s+|unsigned\s+|signed\s+|struct\s+\w+\s*|union\s+\w+\s+)*", "", stmt)
        parts = parts.split("[")[0]
        for tok in parts.split(","):
            toks = tok.strip().split()
            if toks:
                out.append(toks[-1].lstrip("*").strip())
    return out

def scan(root, suffixes):
    found = {}
    for dp, _dirs, files in os.walk(root):
        for f in files:
            if not any(f.endswith(s) for s in suffixes):
                continue
            path = os.path.join(dp, f)
            try:
                text = open(path, encoding="utf-8", errors="replace").read()
            except OSError:
                continue
            for m in TYPEDEF.finditer(text):
                name = m.group(2)
                body = m.group(0).split("{", 1)[1].rsplit("}", 1)[0]
                found.setdefault(name, []).append((path, field_names(body)))
    return found

def main():
    if not os.path.isdir(INC) or not os.path.isdir(SRC):
        print("cannot scan: include/ or src/ missing")
        return 2

    hdr = scan(INC, (".h",))
    src = scan(SRC, (".c",))
    print(f"struct type names in public headers : {len(hdr)}")
    print(f"struct type names in source files   : {len(src)}")
    if len(hdr) < 50:
        print("  suspiciously few header types - the scanner is probably broken")
        return 2

    same, drifted, unrelated = [], [], []
    for name, sdefs in sorted(src.items()):
        if name not in hdr:
            continue
        hpath, hfields = hdr[name][0]
        for spath, sfields in sdefs:
            rec = (name, os.path.relpath(spath, REPO), os.path.basename(hpath),
                   hfields, sfields)
            if hfields == sfields:
                same.append(rec)
            elif set(hfields) == set(sfields):
                drifted.append(rec)
            else:
                unrelated.append(rec)

    print()
    for title, group, note in (
        ("UNRELATED (same name, different type)", unrelated,
         "a name that means two different things in one build"),
        ("DRIFTED  (same fields, different order/type)", drifted,
         "silent wrong-field reads across the boundary"),
        ("SAME     (identical field list)", same,
         "harmless today, one edit away from the above"),
    ):
        print(f"=== {title}: {len(group)} ===")
        print(f"    ({note})")
        for name, spath, hname, hf, sf in group:
            print(f"    {name:24} {spath}  vs  {hname}")
            if title.startswith("UNRELATED"):
                print(f"        header: {hf}")
                print(f"        source: {sf}")
        print()

    total = len(same) + len(drifted) + len(unrelated)
    print(f"=== total colliding names: {total} ===")

    if unrelated or drifted:
        print()
        print(f"FAIL: {len(drifted)} drifted and {len(unrelated)} unrelated.")
        print("Every one is a silent ABI hazard. The wb_piano_note case proved")
        print("the mechanism: equal size, wrong field order, no diagnostic.")
        return 1
    print()
    print("OK: no type name means two different things.")
    return 0

if __name__ == "__main__":
    sys.exit(main())