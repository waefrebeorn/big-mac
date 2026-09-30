# R198 — fog and LOD measured depth from the world, and from the wrong rotation

**Date:** 2026-09-30
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Gate:** `test_anim_depth` 17 checks / 0 failures
**Mutation:** 8/8 caught, tree byte-verified by sha256
**Full suite:** 186 passed / 7 failed — the same 7 as R197. No regressions.
**Chosen because:** R197 ended by naming camera rotation as the remaining half
of the depth work, and as live rather than latent.

---

## What R197 left

R197 fixed both consumers to use `z + cam_dist`. That is the correct depth for an
**unrotated** camera, and only for one. The projection rotates first:

```c
/* wb_rast.c, project_vert() */
float z1 = y*sinf(rx) + z*cosf(rx);      /* Rx */
float z2 = -x*sinf(ry) + z1*cosf(ry);    /* Ry */
float zd = z2 + r->dist;                 /* <- this is the real depth */
```

Fog and LOD were still using the raw `z`, which discards both rotations.

## The magnitude, measured

`tools/wb_render.c` animates the camera's `ry` through a **full 2π orbit** plus a
`6.0·sin(t·0.7)` term, so `|ry|` reaches about 12 radians. The error is
`−x·sin(ry)`:

| ry | worst error over a 4-unit-wide object |
|---:|---:|
| 0.0 | 0.16 |
| 1.0 | 3.61 |
| 3.14 | 7.85 |
| 9.4 | 7.89 |
| 12.0 | 1.83 |

The two properties that matter are worse than the raw number:

- **It is not a constant offset.** It scales with the vertex's `x`, so a single
  object gets a left/right depth split it should not have.
- **It changes sign with `x`.** One end of an object is measured nearer than it
  is and the other further, in opposite directions.

## The fix

A helper that mirrors `project_vert` exactly:

```c
static float wb_anim_proj_depth(float x, float y, float z,
                                float rx, float ry, float dist) {
    float z1 = y * sinf(rx) + z * cosf(rx);
    float z2 = -x * sinf(ry) + z1 * cosf(ry);
    return z2 + dist;
}
```

Duplicating two lines of trigonometry is deliberate. The alternative is a new
rasteriser entry point, and the projection is four lines that must stay in
lockstep with the renderer anyway. A divergence between the two is precisely
what M7 and M8 exist to catch.

### A second defect found while restructuring the LOD block

The LOD needed the object's *centroid* to compute a meaningful depth — `kf.px /
kf.py / kf.pz` describe the object's **origin**, which for any mesh with extent
is a different point. Restructuring exposed that the centroid must be taken
**after** baking the primary mesh (the transform has to be applied to vertices
first) and **before** choosing the LOD mesh (otherwise the centroid describes
the LOD rather than the object). Both bakes now happen in that order.

---

## The gate, and what it measures

The new check uses a **wide bar** (`hb = 3.0`) and a yawed camera
(`ry = 0.9`), and compares the mean luminance of the left and right halves:

| | left | right | asymmetry |
|---|---:|---:|---:|
| projected depth (correct) | 53.6 | 60.1 | **−0.113** |
| raw world z (defect) | 66.7 | 54.5 | **+0.202** |

**The sign flips.** That is the part that matters: it is not merely a different
magnitude, the wrong implementation puts the *near* end on the *wrong side*,
which is the direction the `-x·sin(ry)` error makes it. A gate that only checked
"the asymmetry is non-zero" would pass both; checking the sign does not.

### The LOD check was structurally blind, and M3 said so

The first mutation run caught six of eight and **missed M3** — "LOD drops the
camera rotation". The cause was not a loose threshold, it was a fixture that
could not express the thing: the LOD test put the object **at the origin**, so
its centroid was `(0,0,0)` and the `-x·sin(ry)` term was identically zero. The
gate could not see the LOD's rotation handling under any threshold.

Two changes made it falsifiable:

1. **Offset the object in x** (`px = 1.5`) and yaw the camera (`ry = 0.6`), so
   the rotation term is `1.5·sin(0.6) = 0.847` units rather than nothing.
2. **Add a camera distance where the rotation term alone decides.** The correct
   depth is `-px·sin(ry) + dist`; the world-space depth is `0 + dist`. With a
   threshold of 8, the two implementations only disagree when
   `8 < dist < 8 + 0.847`. The original cases at dist 12 and dist 4 put both
   depths on the *same* side of the threshold, which is why M3 walked through.

   At `dist = 8.4`: correct depth 7.55 → full-size mesh, **70.49% lit**.
   World-space depth 8.40 → LOD mesh, **6.46% lit**.

   Same scene, same threshold, same frame. The rotation term is the only
   difference, and it is now worth a factor of eleven in drawn pixels.

### Pitch, and the second structural blind spot

M8 — the helper dropping its **Rx** term — also survived the first run. Same
cause as M3 and just as structural: **every case in the gate set the camera with
`rx = 0.0f`**. With no pitch, `y·sin(rx)` is zero and the two implementations
are identical by construction. No threshold could have caught it.

Fixed with a bar offset in `y` (`py = 1.5`) and a camera pitched to
`rx = 0.8`, comparing the top and bottom halves:

| | top | bottom | asymmetry |
|---|---:|---:|---:|
| correct (Rx present) | 48.6 | 43.0 | **+0.121** |
| M8 (Rx dropped) | 52.4 | 53.2 | **−0.015** |
| control, rx = 0 | 59.6 | 51.0 | +0.156 |

Again the **sign** is the discriminator: a pitched camera puts the top half
nearer, so it fogs less and reads brighter. Without the term the depths collapse
and the key light's own shading takes over.

That control row is why a magnitude comparison would have been wrong: the
**un-pitched** case shows *more* asymmetry (0.156) than the pitched one (0.121).
The lighting contribution runs the other way from the depth contribution, and
only the sign survives both. The control is printed as a reference, not asserted
as "pitch must increase asymmetry" — which would have been false.

### An assertion I had to retract

The first version of this check asserted that with `ry = 0` the two halves are
*symmetric*. It failed at a 0.05 relative difference — and the code was right.
The key light is off-axis, so a bar's two ends are shaded differently. That is
**lighting, not fog**, and asserting symmetry was asserting something false about
the renderer. The control was removed and the sign check kept, which is the
signal that actually distinguishes the two implementations.

---

## Not done

- **`wb_render.c`'s fog band is still in the wrong space** (R197's finding, still
  open). `set_fog(an, -25, -100)` against a camera at 26 expresses a band behind
  the eye. The demo now fogs *differently* — more correct in kind, not a tuned
  look. Choosing the values is an art decision.
- **The LOD still cannot see a rotated object's true depth at the vertex level** —
  it uses the object centroid, which is correct for a distance *threshold* but
  means a large object straddling the threshold is decided by its middle. That
  is a reasonable approximation and is now documented rather than accidental.
- **Camera roll is still hard-coded to 0** in the `wb_rast_set_camera` call. A
  roll would rotate `x` and `y` without changing `z2`, so it does not affect
  depth — but it is still an unimplemented feature, not a decision.
