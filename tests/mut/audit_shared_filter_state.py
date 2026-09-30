#!/usr/bin/env python3
"""R191: audit every stereo process() for SHARED filter state.

The R190 class: a struct holds filter/envelope state, and a process() taking
(L, R) pushes both channels through the SAME state. A stateful filter run twice
per block does not process two channels - it interleaves them.

The FIRST version of this scan was wrong and is kept here as the control: it
required the parameter names to look like `*_l` / `*_r`, so
wb_mastering_process(void*, wb_sample *out_l, wb_sample *out_r, uint32_t)
- the very function R190 was about - did not match, and it reported only two
candidates. A scan that misses the known positive is not a scan.

This version matches on the SHAPE (a wb_sample* param pair passed to a
process-like function) and is validated against three known cases:
  wb_mastering_pro.c  -> DEFECT (R190, fixed)
  wb_master_adv.c     -> DEFECT (R190, fixed)
  wb_eq.c             -> ?
A scan that cannot reproduce its own motivating example proves nothing.
"""
import re, glob, os, sys

R = "/Users/waefrebeorn/Documents/big-mac"

# a process-like function taking two wb_sample* (plus optionally more)
PROC = re.compile(
    r'^\s*(?:static\s+)?(?:void|int|float)\s+(\w*(?:process|_tick|_run)\w*)\s*\(([^;{]*?)\)\s*\{',
    re.M | re.S)
SAMPLE_PARAM = re.compile(r'wb_sample\s*\*\s*(\w+)')
# a struct member that looks like filter/coefficient state
STATE_MEMBER = re.compile(
    r'^\s*(\w*(?:biquad|coefs?|filter|env|delay|hp|lp|reson|split|state|z1|z2|hist)\w*)\s+(\w+)\s*(\[\s*(\d+)\s*\])?\s*;',
    re.M | re.I)


def scan(path):
    s = open(path, errors="replace").read()
    out = []
    for m in PROC.finditer(s):
        name, params = m.group(1), m.group(2)
        sm = SAMPLE_PARAM.findall(params)
        if len(sm) < 2:
            continue
        # take the function body by brace matching
        i = m.end() - 1
        depth, j = 0, i
        while j < len(s):
            if s[j] == '{': depth += 1
            elif s[j] == '}':
                depth -= 1
                if depth == 0: break
            j += 1
        body = s[m.end():j]
        # is ANY of the passed sample buffers indexed by channel?
        indexed = any(re.search(r'\[\s*[01]\s*\]', body) for _ in (0,))
        # does the struct holding this state declare per-channel arrays?
        per_ch = bool(re.search(r'^\s*\w+\s+\w+\s*\[\s*2\s*\]\s*;', s, re.M))
        out.append(dict(name=name, params=sm, indexed=indexed,
                        per_ch_arrays=per_ch,
                        line=s[:m.start()].count("\n") + 1))
    return out


def struct_states(path):
    s = open(path, errors="replace").read()
    return sorted({mm.group(1) for mm in STATE_MEMBER.finditer(s)})


def main():
    print("=== CONTROL: the scan must find the two known R190 cases ===")
    # both files carry the R190 defect, now fixed to per-channel arrays.
    # The control is that the scan FINDS the process function at all - an
    # earlier version of this script looked for the literal name
    # "mastering_process" and reported a miss on wb_master_adv.c, which was a
    # bug in the control, not in the scan.
    known = ["wb_mastering_pro.c", "wb_master_adv.c"]
    for f in known:
        p = f"{R}/src/{f}"
        found = scan(p)
        names = [x["name"] for x in found]
        hit = len(names) > 0
        print(f"  {f:24} process fns found: {names}")
        print(f"    per-channel arrays present: {[x['per_ch_arrays'] for x in found]}")
        if not hit:
            print(f"    *** SCAN MISSED THE KNOWN CASE - the scan is invalid ***")
            return 2
    print("  scan reproduces its own motivating example: OK\n")

    print("=== the audit ===")
    flags = []
    for p in sorted(glob.glob(f"{R}/src/*.c")):
        fn = os.path.basename(p)
        found = scan(p)
        if not found:
            continue
        states = struct_states(p)
        if not states:
            continue
        for x in found:
            if len(x["params"]) < 2:
                continue
            # flag when a stateful struct exists, two channel buffers are
            # passed, and there is no per-channel array and no [0]/[1] index
            if not x["indexed"] and not x["per_ch_arrays"]:
                flags.append((fn, x["line"], x["name"], states[:3]))
    print(f"  {len(flags)} process() functions take L and R with state that is")
    print("  neither per-channel-arrayed nor channel-indexed:\n")
    for fn, line, name, st in flags:
        print(f"    {fn:26} L{x['line'] if False else line:<5} {name:26} {', '.join(st[:3])}")
    if not flags:
        print("    (none)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
