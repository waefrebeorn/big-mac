#!/usr/bin/env python3
"""R197 mutation: does the depth gate catch world-space depth?

R196 made the camera live, which made cam_dist a meaningful quantity and
exposed two consumers that never consulted it:

  fog  computed depth as the raw world z of the triangle centroid
  LOD  tested -kf.pz, the object's own pz from the world origin

Both now use z + cam_dist, the same quantity the rasteriser projects with.

Each mutant below restores one of those, and the gate must reject all of them.
The critical property is that moving the camera changes the output, which is
what a world-space depth cannot do at all.

  M1  fog drops the camera offset (the original defect)
  M2  fog applies the offset twice
  M3  LOD drops the camera offset (the original defect)
  M4  LOD inverts the comparison, selecting the near mesh instead
  M5  fog's depth uses the vertex instead of the centroid

Reported honestly: a mutant that the gate cannot distinguish from correct
behaviour would be reported as equivalent, not counted.
"""
import os
import re
import subprocess
import sys

REPO = "/Users/waefrebeorn/Documents/big-mac"
SRC  = os.path.join(REPO, "src/wb_anim.c")

FOG_DEPTH = "                float depth = wb_anim_proj_depth(xc, yc, zc, cam_rx, cam_ry, cam_dist);"
LOD_DEPTH = "        float obj_depth = wb_anim_proj_depth(ox, oy, oz, cam_rx, cam_ry, cam_dist);"
LOD_TEST  = "        if (a->lod[i].mesh && obj_depth > a->lod[i].dist"

MUTANTS = [
    ("M1 fog drops the camera rotation (world-space depth again)",
     FOG_DEPTH,
     "                float depth = zc + cam_dist;   /* MUTANT: no rotation */"),

    ("M2 fog applies the camera offset twice",
     FOG_DEPTH,
     "                float depth = wb_anim_proj_depth(xc, yc, zc, cam_rx, cam_ry, cam_dist + cam_dist); /* MUTANT */"),

    ("M3 LOD drops the camera rotation (world-space depth again)",
     LOD_DEPTH,
     "        float obj_depth = oz + cam_dist;   /* MUTANT: no rotation */"),

    ("M4 LOD inverts the comparison",
     LOD_TEST,
     "        if (a->lod[i].mesh && obj_depth <= a->lod[i].dist   /* MUTANT */"),

    ("M6 the LOD mesh is chosen but the PRIMARY mesh is baked (the R197 defect)",
     "        bake_tmp.mesh = (wb_mesh *)draw_mesh;",
     "        /* MUTANT: bake the primary mesh, as before R197 */"),

    ("M5 fog's depth uses v0 only, not the centroid",
     "                float zc = (bake_tmp.xverts[src_tris[q].v0].z +\n"
     "                            bake_tmp.xverts[src_tris[q].v1].z +\n"
     "                            bake_tmp.xverts[src_tris[q].v2].z) / 3.0f;",
     "                float zc = bake_tmp.xverts[src_tris[q].v0].z;   /* MUTANT */"),

    ("M7 the projected-depth helper forgets the Ry term",
     "    float z2 = -x * sinf(ry) + z1 * cosf(ry);",
     "    float z2 = z1;   /* MUTANT: no Ry */"),

    ("M8 the projected-depth helper forgets the Rx term",
     "    float z1 = y * sinf(rx) + z * cosf(rx);",
     "    float z1 = z;   /* MUTANT: no Rx */"),
]

def run_gate():
    b = subprocess.run(["make", "-s", "test_anim_depth"],
                       cwd=REPO, capture_output=True, text=True, timeout=900)
    return b.returncode, b.stdout + b.stderr

def summary(out):
    """The LAST summary line. Several gates in this tree print one per nested
    sub-harness plus a total; re.search returns the first, which produced a
    FALSE CATCH in R196. The verdict is the exit code regardless."""
    ms = re.findall(r"(\d+) checks?, (\d+) failures?", out)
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
                s_ = summary(out)
                kind = "caught" if rc != 0 else "missed"
                results.append((name, kind, s_))
                print(f"  {kind.upper():8} {name}  -> gate {s_}")
            finally:
                with open(SRC, "wb") as fh:
                    fh.write(orig)
                subprocess.run(["make", "-s", "-B", "test_anim_depth"],
                               cwd=REPO, capture_output=True, timeout=900)
    finally:
        with open(SRC, "wb") as fh:
            fh.write(orig)
        subprocess.run(["make", "-s", "-B", "test_anim_depth"],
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
