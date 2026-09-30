#!/usr/bin/env python3
"""R205: no source file may define a private copy of a PUBLIC type.

The defect this exists to catch:

src/wb_sampler_inst.c did not include wbus/wbus_compositor.h. It defined its
own wb_piano_note, and the two had DRIFTED - in the private one the fields
`length` and `velocity` were swapped relative to the public header. Both structs
were 36 bytes and every field was 4 bytes, so:

  - the compiler never objected, and
  - sizeof matched, so nothing about the ABI looked wrong either, and
  - every cross-boundary access silently read the wrong field.

The visible symptom was wb_stutter_apply returning 0 for a note the caller had
given velocity = 1.0: the function read `length` (480) where it meant
`velocity`, 480 is not a 0..1 velocity, and the decay test failed on the very
first retrigger.

A gate that only runs the tests cannot find this class of bug, because the tests
compile fine. So this scans instead:

  1. collect every typedef'd struct name declared in the public headers
  2. for each source file, find typedef struct blocks whose NAME is one of those
  3. any hit is a private redefinition of a public type -> FAIL, named

Also reported, as information rather than failure: source files that define
functions declared in a public header but do not include any public header.
Those are the ones at risk of the next drift.

Run: python3 tests/mut/audit_private_type_dupes.py
Exit: 0 clean, 1 duplicates found, 2 the scan could not run.
"""
import os
import re
import sys

REPO = "/Users/waefrebeorn/Documents/big-mac"
INC  = os.path.join(REPO, "include")
SRC  = os.path.join(REPO, "src")

def public_typedefs():
    """Every 'typedef ... } NAME;' where NAME is a struct or union."""
    names = set()
    pat = re.compile(r'typedef\s+(?:struct|union)[^{;]*\{.*?\}\s*(wb_\w+)\s*;', re.S)
    for root, _dirs, files in os.walk(INC):
        for f in files:
            if not f.endswith(".h"):
                continue
            try:
                src = open(os.path.join(root, f), encoding="utf-8", errors="replace").read()
            except OSError:
                continue
            for m in pat.finditer(src):
                names.add(m.group(1))
    return names

def source_typedefs(path):
    try:
        src = open(path, encoding="utf-8", errors="replace").read()
    except OSError:
        return [], []
    pat = re.compile(r'typedef\s+(?:struct|union)[^{;]*\{.*?\}\s*(wb_\w+)\s*;', re.S)
    structs = [m.group(1) for m in pat.finditer(src)]
    return src, structs

def main():
    if not os.path.isdir(INC) or not os.path.isdir(SRC):
        print("cannot scan: include/ or src/ missing")
        return 2

    pub = public_typedefs()
    print(f"public struct types declared in headers: {len(pub)}")
    if len(pub) < 50:
        print("  suspiciously few - the scan is probably not working")
        return 2

    dupes = []
    no_header = []
    files = sorted(f for f in os.listdir(SRC) if f.endswith(".c"))
    for f in files:
        path = os.path.join(SRC, f)
        src, structs = source_typedefs(path)
        for name in structs:
            if name in pub:
                dupes.append((f, name))
        # Does it include any public header at all?
        if not re.search(r'#\s*include\s+[<"](?:wbus/|wbus\.h)', src):
            no_header.append(f)

    print(f"source files scanned: {len(files)}")
    print()
    print(f"=== private redefinition of a public type: {len(dupes)} ===")
    for f, name in dupes:
        print(f"  {f:28} redefines {name}")

    print()
    print(f"=== files with NO public header include (at risk): {len(no_header)} ===")
    print("  (informational - these are where the next drift would appear)")
    for f in no_header[:12]:
        print(f"    {f}")
    if len(no_header) > 12:
        print(f"    ... and {len(no_header) - 12} more")

    if dupes:
        print()
        print(f"FAIL: {len(dupes)} public type(s) redefined privately.")
        print("Each one is a silent ABI hazard: if the private copy's field order")
        print("ever drifts from the header, every cross-boundary access reads the")
        print("wrong field with no compiler or linker diagnostic.")
        return 1

    print()
    print("OK: no public type is redefined in any source file.")
    return 0

if __name__ == "__main__":
    sys.exit(main())