# R197 — fog and LOD measured depth from the world, not the camera

**Date:** 2026-09-30
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Gate:** `test_anim_depth` 13 checks / 0 failures
**Full suite:** 186 passed / 7 failed, the same 7 as R196. No regressions, and
`wb_suite.sh` discovers the new gate with no Makefile rule of its own.
**Mutation:** 6/6 caught, tree byte-verified by sha256.
 — the first coverage either
feature has ever had
**Chosen because:** R196 ended by naming this as the live regression risk it had
just created.

---

## What R196 made true

R196 wired the animation camera into the rasteriser for the first time. That
turned `cam_dist` from a dead local into a real quantity: the distance from the
eye to the origin, sampled per frame, and the offset the projection actually
uses.

It also exposed two consumers that had never consulted it.

## The depth the renderer uses

```c
/* wb_rast.c, project_vert() */
float x = v->x, y = v->y, z = v->z;
... rotations ...
float zd = z2 + r->dist;
r->sx[i] = x3 * focal / zd + r->w * 0.5f;
```

**`z + dist`.** Depth is measured from the eye, not the origin.

## Defect 1 — fog used world z

```c
/* before */
float zc = (v0.z + v1.z + v2.z) / 3.0f;      /* raw world z */
float f  = (a->fog_far - zc) / (a->fog_far - a->fog_near);
```

The comment above it said *"fade by centroid depth (camera looks down -z;
xverts z is world z)"* — describing the coordinate it was using, not the one it
needed.

**Measured consequence, in the only code that sets fog.** `tools/wb_render.c`:

```c
wb_anim_set_fog(an, -25.0f, -100.0f, 10, 8, 30);
wb_anim_set_camera(an, 0.28f, 0.0f, 26.0f);
...rings at z = -0.12...
```

World-space: `f = (-100 + 0.12) / (-100 + 25) = 1.33`, clamped to **1.0**. The
fog was **inert** — every frame in the space-fog demo drawn perfectly clear.
The fog band `[-25, -100]` sits 25 to 100 units *behind* the origin, while the
camera is 26 units in front of it, so in camera terms the band is mostly behind
the eye.

Fixed to `zc + cam_dist`, the same expression the projection uses.

## Defect 2 — LOD used the object's own pz

```c
/* before */
if (a->lod[i].mesh && -kf.pz > a->lod[i].dist ...)
```

`kf.pz` is the object's sampled position, not its distance from the eye. The
comment claimed *"kf.pz is the baked view-space depth"* — it is not, and the
camera distance was not in the expression at all.

The consequence is worse than fog: **a distance threshold that a dolly cannot
move.** Level of detail exists to swap meshes as things recede; this one
measured from the world origin, so flying the camera from 4 to 40 units changed
nothing about which mesh was drawn. R196 made dollies work for the first time,
and this is the feature that should have responded to them.

Fixed to `-kf.pz + cam_dist`.

## Defect 3 — choosing an LOD changed nothing that was drawn

This one only surfaced because a mutation survived.

`bake_obj()` transforms **`o->mesh`** into the per-frame vertex buffer
`o->xverts`. The render loop then did:

```c
const wb_mesh *draw_mesh = o->mesh;          /* may become the LOD mesh */
...
int mv = wb_mesh_vert_count(draw_mesh);      /* the LOD's vertex count */
for (int v = 0; v < mv; v++)
    draw_vert(a, o->xverts[v].x, ...);       /* the PRIMARY's vertices */
```

The LOD selection picked a different mesh for its **triangles**, while the
**vertices** still came from the primary mesh, indexed by the LOD's vertex
count. **The LOD mesh's own geometry was never transformed.** Selecting a level
of detail changed a triangle list and a loop bound, and nothing visible.

Fixed by baking the mesh that is actually drawn: the bake is pointed at
`draw_mesh` before the vertex and fog reads happen.

Measured, threshold 8, object half-extent 1.5 (primary) vs 0.375 (LOD):

| camera | before | after |
|---|---:|---:|
| 12 (beyond threshold, LOD selected) | 38.52% lit | **2.08% lit** |
| 4 (inside threshold, no LOD) | 100% lit | 100% lit |

A 0.375 half-extent box at depth 12 under the 300 px default focal length
spans about 18.8 px, predicting roughly 3.7% of a 160×120 frame. The measured
2.08% is the small mesh genuinely being rasterised. Before the fix the same
case read 38.52% — the *primary* box, unchanged.

---

## The gate

`tools/test_anim_depth.c`, 10 checks. Neither feature had any coverage at all —
an audit for `wb_anim_set_fog` and `wb_anim_set_lod` across every source, tool
and test file found the definitions and two `set_fog` callers, and not one
assertion.

The gate measures the **rendered frame**, not stored state:

- **Fog responds to the camera.** A band of 6…20 with the object at depth 12
  gives `f = 0.571`; at depth 6, `f = 1.0`. Measured contrast **49.7 → 69.5**,
  a 29% drop for `f = 0.57`, which is the physics. Under the old world-space
  depth both cases used `z = 0` and produced **byte-identical frames**.
- **Fog off is camera-invariant.** Contrast is 64.4 at both distances — the
  camera must not affect a frame that is not fogged.
- **The band means what it says.** A band of −20…−6, entirely behind the object
  in camera terms, must fog it *more*, not less.
- **LOD follows the camera.** Threshold 8, camera 12 → LOD selected; camera 4 →
  not selected. Under the old test the depth was `-kf.pz` with no camera term,
  so both were `-0` and neither selected the LOD.
- **The depth is a centroid over three vertices, and the gate proves it.**
  This check exists because mutation **M5 survived the first version**. M5 uses
  `v0`'s depth instead of the 3-vertex centroid, and the fixture was an
  axis-aligned box — whose face vertices all share a z, so the centroid equals
  `v0` exactly. For that geometry M5 is **equivalent**, and it is reported as a
  miss rather than quietly counted as a catch.

  Fixed with a `rz = 0.6` rotated box, whose face vertices span a range of z.
  With the correct centroid the frame's contrast is **56.8**; with `v0`'s depth
  it is **69.1**, because `v0` sits at a nearer corner and fogs the face less.
  The assertion band is centred on the measured value and narrow enough to
  exclude the mutant. Re-run: M5 caught.
- **Argument handling.** `set_fog(NULL, …)` does not crash, and a degenerate
  band (`near == far`, a division by zero) produces no NaN.

`blue_frac` is measured and printed but the fog colour `(10, 8, 30)` is so dark
that no lit pixel qualifies as blue-dominant; that assertion is kept because it
is directionally correct and costs nothing, but it is the weakest check in the
file and the printed value says so.

## Honesty note on my own measurements

My first draft of the gate failed 5 of 10 checks, and the cause was my test
scene, not the code: a 0.5-radius box at depth 40 under a 300 px focal length
spans about 7 px, which is 0.3% of the frame — under the "is anything drawn"
threshold. Enlarging the box and shortening the distances made the object a
meaningful fraction of the frame at both ends. The `lit%` figures in the output
(38.5% fogged, 100% clear) are what made the failure legible rather than
mysterious.

I also initially asserted fog direction backwards in a comment — I wrote that a
band behind the object should fog it *less*, then measured that it fogs it more.
The measurement is what shipped.

And while restoring the tree after an M5 trial I got `12 checks, 1 failures` on
what should have been a clean rebuild. The source was byte-identical to the
snapshot; the object file was stale. `rm -f build/src/wb_anim.o` and a rebuild
gave 13/0. R188 recorded this trap and I walked into it anyway — a restore that
does not force the rebuild is not a restore.

---

## Not done

- **Camera rotation is still ignored by both.** The projection rotates by
  `rx, ry, rz` before computing `zd`; fog and LOD use `z + cam_dist` and so are
  correct only for an unrotated camera. R196 passes `rz = 0` deliberately, and
  the keyed camera has no roll parameter, but `rx`/`ry` are live and a rotated
  camera now has a subtly wrong fog. This is a named gap, not a fix.
- **The `wb_render.c` fog band is still in the wrong space.** Fixing the
  implementation does not fix the caller: `set_fog(an, -25, -100, …)` against a
  camera at 26 expresses a band that is behind the eye. The demo will now fog
  differently, which is more correct in kind but not yet a tuned look. Choosing
  the intended values is an art decision, not a defect repair.
- **LOD coverage is structural, not visual.** The gate confirms which mesh is
  selected by observing the frame change, but both meshes in the test are the
  same box, so it proves the *decision* moved, not that the right mesh landed.
