#!/usr/bin/env python3
"""R194 mutation: does the DVD gate catch a real API or IFO regression?

The gate exists because tests/test_dvd_author.c did not compile for seven
reasons, all of which traced to src/wb_dvd_author.c including no project header
and carrying private copies of types that had drifted from the public ones.

Each mutant below breaks one of the things the gate is supposed to police:

  M1  re-shrink wb_dvd_button in the header to the old 5-field shape. The gate
      asserts the header's size and sets a chapter and all four nav links, so
      this fails to COMPILE - which for this gate is the point: the original
      defect was a compile break, and the gate must reproduce it.
  M2  drop the struct tag from the project definition in the .c, restoring the
      anonymous-struct/forward-declaration mismatch.
  M3  remove the DVDVIDEO-VMG identifier from the generated IFO, leaving a
      correctly sized file of zeroes. Caught by the byte-level header check.
  M4  stop writing the BUP backup.
  M5  write the per-title VTS IFO even when the encode failed, which would
      satisfy a naive "the file exists" check but violate the ordering.
  M6  make add_title accept a NULL path.

Reported honestly: a mutant that fails to build is reported as caught with the
compiler's own message, because a build break IS the defect this gate exists to
catch. Equivalent mutants would be reported, not counted.
"""
import os
import re
import subprocess
import sys

REPO = "/Users/waefrebeorn/Documents/big-mac"
HDR  = os.path.join(REPO, "include/wbus/wbus_compositor.h")
SRC  = os.path.join(REPO, "src/wb_dvd_author.c")

def run_gate():
    b = subprocess.run(["make", "-s", "test_dvd_author"],
                       cwd=REPO, capture_output=True, text=True, timeout=900)
    return b.returncode, b.stdout + b.stderr

def summary(out):
    ms = re.findall(r"(\d+) checks, (\d+) failures", out)
    if not ms: return None
    return (int(ms[-1][0]), int(ms[-1][1]))

MUTANTS = [
    ("M1 header's wb_dvd_button shrinks back to 5 fields",
     HDR,
     "typedef struct {\n    float x, y, w, h;\n"
     "    int target_title;   /* 1-based title number, 0 = none */\n"
     "    int target_chapter; /* 1-based chapter, 0 = first */\n"
     "    int up, down, left, right; /* button group links, 0 = none */\n"
     "} wb_dvd_button;",
     "typedef struct { float x, y, w, h; int target_title; } wb_dvd_button;"),

    ("M2 the project struct loses its tag (anonymous again)",
     SRC,
     "struct wb_dvd_project {\n    wb_dvd_format format;",
     "typedef struct {\n    wb_dvd_format format;"),

    ("M3 the IFO loses its DVDVIDEO-VMG identifier",
     SRC,
     'memcpy(sector, "DVDVIDEO-VMG", 12);',
     "memset(sector, 0, 12);   /* MUTANT: no identifier */"),

    ("M4 the BUP backup is never written",
     SRC,
     'snprintf(ifo_path, sizeof(ifo_path), "%s/VIDEO_TS/VIDEO_TS.BUP", output_dir);\n'
     "    generate_vmg_ifo(p, ifo_path);",
     "/* MUTANT: no BUP */"),

    ("M5 a per-title IFO is written even when the encode failed",
     SRC,
     "            snprintf(p->error_msg, sizeof(p->error_msg),\n"
     '                "ffmpeg encode failed for title %d", i);\n'
     "            return -1;",
     "            snprintf(p->error_msg, sizeof(p->error_msg),\n"
     '                "ffmpeg encode failed for title %d", i);\n'
     "            generate_vts_ifo(p, i, ifo_path);   /* MUTANT: writes it anyway */\n"
     "            return -1;"),

    ("M6 add_title accepts a NULL video path",
     SRC,
     "    if (!p || !video_path) return -1;",
     "    if (!p) return -1;   /* MUTANT: accepts a NULL path */"),
]

def main():
    rc, out = run_gate()
    base = summary(out)
    print(f"control (unmutated): rc={rc} {base}")
    if rc != 0 or base is None or base[1] != 0:
        print("CONTROL IS NOT CLEAN - fix the gate before trusting any mutant")
        return 2

    orig = {}
    for path in (HDR, SRC):
        with open(path, "rb") as fh:
            orig[path] = fh.read()

    missing = []
    for name, path, old, new in MUTANTS:
        if old not in orig[path].decode("utf-8", "replace"):
            missing.append(name)
    if missing:
        print(f"\n{len(missing)} ANCHOR(S) MISSING - refusing to run:")
        for n in missing:
            print(f"  {n}")
        return 2
    print(f"  all {len(MUTANTS)} anchors present")

    results = []
    try:
        for name, path, old, new in MUTANTS:
            src = orig[path].decode("utf-8", "replace")
            with open(path, "w") as fh:
                fh.write(src.replace(old, new, 1))
            try:
                rc, out = run_gate()
                s = summary(out)
                if rc != 0:
                    # a build break is the defect class this gate exists for
                    first_err = next((l.strip() for l in out.split("\n")
                                      if "error:" in l), "")
                    results.append((name, "caught", s))
                    print(f"  CAUGHT   {name}")
                    if first_err:
                        print(f"             {first_err[:96]}")
                else:
                    results.append((name, "missed", s))
                    print(f"  MISSED   {name}  -> gate still passed {s}")
            finally:
                with open(path, "wb") as fh:
                    fh.write(orig[path])
                subprocess.run(["make", "-s", "-B", "test_dvd_author"],
                               cwd=REPO, capture_output=True, timeout=900)
    finally:
        for path, data in orig.items():
            with open(path, "wb") as fh:
                fh.write(data)
        subprocess.run(["make", "-s", "-B", "test_dvd_author"],
                       cwd=REPO, capture_output=True, timeout=900)
        print("\n  tree restored from snapshot")

    caught = [r for r in results if r[1] == "caught"]
    missed = [r for r in results if r[1] != "caught"]
    print(f"\n{len(caught)}/{len(results)} caught")
    for name, kind, s in missed:
        print(f"  NOT a catch: {name} ({kind})")
    return 0 if not missed else 1

if __name__ == "__main__":
    sys.exit(main())
