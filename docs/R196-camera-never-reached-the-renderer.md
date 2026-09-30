# R196 — the camera was implemented, sampled, interpolated, and thrown away

**Date:** 2026-09-30
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Gate:** `test_anim2` 8 → 14 checks / 0 failures
**Full suite:** 185 passed / 7 failed. `test_anim2` is the gate this
cycle fixed; the other 7 are the same 7 that failed at R195. No regressions.
**Mutation:** 7/7 caught (5 on the camera wiring, 2 on the scene fixture), tree
verified byte-identical by sha256 before and after.
**Chosen because:** the single remaining named assertion
(`camera dolly-out shrinks the object`) looked like the cheapest real win.

---

## The defect, in one line

`wb_anim_render_frame()` computed a camera and never gave it to the renderer.

The whole feature was built:

- `wb_anim_key_camera(a, t, rx, ry, dist)` stores a key and keeps the list
  sorted by time
- `render_frame` copies the camera key list into a local `wb_anim_obj` and runs
  the ordinary object sampler over it, so the camera **interpolates** with the
  same easing as everything else
- camera shake composes additively on top, deterministically
- the result lands in `cam_rx`, `cam_ry`, `cam_dist`

…and then:

```
cam_dist: assigned at the declaration, assigned again from the sampled key,
          and read NOWHERE ELSE in the file.
cam_rx / cam_ry: consumed only by the WB_ANIM_BILLBOARD and WB_ANIM_LOOKCAM paths.
```

Meanwhile the rasteriser had a complete, working perspective projection the
whole time:

```c
float zd = z2 + r->dist;
r->sx[i] = x3 * focal / zd + r->w * 0.5f;
r->sy[i] = y3 * focal / zd + r->h * 0.6f + r->y_off;
```

and a setter for it, `wb_rast_set_camera(r, rx, ry, rz, dist, y_off)`, declared
in `wbus_rast.h` since the API was written.

**`wb_anim.c` never called it.** Zero occurrences before this change.

So `wb_rast_create()` set `r->dist = 6.0` and nothing ever changed it. Every
frame in the entire animation subsystem rendered from a fixed 6-unit camera,
whatever the keys said.

## What it looked like

The gate's symptom was precise and, once measured, unmistakable:

```
cam near=14400 px  far=14400 px
```

**Identical.** A dolly from 5 units to 14 units produced a pixel-for-pixel
identical image.

The worst property of this bug is that its output is *perfectly well formed*.
Not a crash, not a NaN, not a wrong colour — a clean, correctly-shaded,
correctly-composited still frame of a stationary camera. Every other gate in the
tree passed, because every other gate tested a different subsystem.

## The fix

One call, placed immediately after the context is created:

```c
wb_rast_set_camera(r, cam_rx, cam_ry, 0.0f, cam_dist, 0.0f);
```

### Measured before and after

| | near (5 u) | far (14 u) | area ratio |
|---|---:|---:|---:|
| before | 14400 | 14400 | **1.000** |
| after | 23481 | 2908 | **0.1238** |

Perspective predicts `(5/14)² = 0.1276`. The measured 0.1238 is **97% of
prediction**; the shortfall is the far box clipping against the frame edge,
which is a framing consequence rather than a projection error.

This matters: the number is not merely "smaller", it is *the right amount
smaller*. A scale hack or a linear falloff would not land within 3%.

## Two hollow checks in the old gate

The old gate had:

```c
CHECK(wb_anim_key_camera(a, 0.0, 0.3f, 0.5f, 5.0f) == 0, "camera key near");
CHECK(wb_anim_key_camera(a, 2.0, 0.3f, 0.5f, 14.0f) == 0, "camera key far");
```

Both only assert a return code. They passed identically when the camera was
completely inert — which is why the subsystem could be broken for its entire
lifetime while contributing two green checks to the suite.

They are kept as argument-validation checks, and the state they create is now
verified: a zero distance, a negative time and a NULL anim are all refused. The
projection check is now a **quantitative band** (0.05 < ratio < 0.30) rather
than "greater than twice", because the old threshold would accept a fixed
camera at 1.0 only barely and would say nothing about whether the scaling law
was right.

A **reverse dolly** was added as well: dollying 14 → 5 must enlarge the object.
A one-directional camera would pass a shrink-only test, and the two frames now
come out symmetric (2908 / 23481, exactly the same pair).

---

## An audit that found nothing, which is also a result

Every file that creates a rasteriser context was checked, with comments stripped
so the counts mean something:

```
  wb_anim.c      create=1  set_camera=1
  wb_perf.c      create=1  set_camera=1
  wb_rast.c      create=1  set_camera=1
```

`wb_anim` was the only one that had a camera of its own to plumb, and it is now
wired. No sibling instance of this defect exists.

(An earlier pass at this audit reported `create=2 set_camera=2` for
`wb_anim.c`. That was wrong: the second "call" was a phrase inside the comment
I had just written. Comments stripped, the counts are 1 and 1. Counting a
comment as a call is the same error as counting a `CHECK(1, ...)` as a test.)

---

## What the fix broke, and the deeper defect under it

Enabling the camera turned out to be load-bearing in a way I did not expect:
`test_compositor` went from 291/0 to 291/1. Rather than assume the fix was
wrong, I stashed the one-line change and measured both sides.

### The demo scene had never rendered anything

`projects/flythrough.bmscene` places its rings at z = −30…−6 and −40…−16.
`wb_rast` computes `zd = z + dist`, so a ring is visible only when `z > −dist`.
It was behind the camera at **both** defaults the renderer has ever used — 6.0
from `wb_rast_create`, 9.0 from `wb_anim_render_frame`.

Measured, drawing every timestamp from 0.0 to 4.0:

```
pre-R196  (dist never set, 6.0):  0 0 0 0 0 0 0 0 54994   <- only t=4.0
post-R196 (cam_dist = 9.0):       0 0 0 0 0 0 0 0 0
```

**The scene has never drawn a pixel that was a ring.** The single 54,994-pixel
frame at t=4.0 was the degenerate near-plane divide smearing geometry across
95% of the frame.

### The gate had been green on that smear

```c
wb_anim_render_frame(fa, 3.9, buf);
CHECK(drawn > 50, "scenedemo: rings rasterize");
```

`> 50` cannot distinguish a rendered ring from a full-frame fill. It passed
because of the smear. The gate sampled the one instant where a ring crossed the
near plane, which is the worst possible moment — any distance degenerates there.

### The root cause: the scene format could not express a camera

`wb_scenedesc.c` understood `box`, `cone`, `sphere`, `torus`, `key`, `shake` and
`music`. There was no way to state a camera. Every `.bmscene` file was therefore
locked to whatever default the renderer happened to carry, and the scene author
had no way to place geometry in front of a known camera.

Fixed on three fronts:

1. **`camera <t> <rx> <ry> <dist>` added to the scene format**, forwarding to
   `wb_anim_key_camera`. A malformed camera line is a hard parse error with the
   line number, like every other malformed directive.
2. **The scene rewritten** to state its camera (`dist = 20`) and place its rings
   genuinely in front of it. The measured curve is now a clean ramp: 0 px until
   t=3.2, then 107 → 374 → 532 → 575. Real geometry, growing as it approaches.
3. **The gate strengthened** to sample t=4.0, assert the frame is *not* mostly
   filled (`drawn < 320*180/4`), and assert the scene actually animates
   (`drawn(t=4.0) > drawn(t=3.2)`).

Verified by reverting the scene to its original camera-less form: the gate now
**fails it** (0 px, two failures) where it previously passed.

---

## A tenth harness bug, and a false catch

The scene mutants were added to `mut_anim_camera.py` and the first run reported:

```
compositor control: rc=0 (149, 0)
  CAUGHT   S1 the scene's camera keys are removed  -> gate (149, 0)
```

**A "catch" with zero failures.** That is a false catch, and a false catch is
worse than a miss, because it inflates the score with a defect the gate never
saw.

The cause: `summary()` used `re.search`, which returns the **first** match.
`test_compositor` prints one `N checks, M failures` line per nested sub-harness
and a total at the end — **33 summary lines**, running 149, 151, 153 … up to
293. The harness read a nested sub-suite that was itself clean, concluded the
gate passed, and then classified the mutant as caught on the strength of the
exit code while printing a number that contradicted it.

Every other gate in the tree prints exactly one summary, so the bug was latent
everywhere else. It bit here only because `test_compositor` is the first gate
with nested sub-harnesses that I have driven through a mutation harness.

Fixed: `summary()` now takes the **last** match, and the verdict is documented
as coming from the process exit code, never from the parse. Audited all 13
harnesses: nine take their verdict from `returncode` already (harmless, though
two of them display a first-match count and now display the last); one
(`mut_audit_countonly.py`) is a static analyser with no gate verdict at all.

The lesson is R190's, one level up: an interrupted or mis-parsed run must not be
able to report success, and neither must a *failing* run be able to report a
catch it did not earn.

---

## Not done

- **`wb_anim_render_frame` sets `rz = 0` for the camera**, discarding any
  keyed roll. `wb_anim_key_camera` takes `rx, ry, dist` and has no roll
  parameter at all, so this is a missing feature rather than a dropped value.
- **Fog and the LOD distance threshold are computed in world space**, not
  camera space (`wb_anim.c` comments describe the camera as looking down −z).
  Now that the camera distance is live, a keyframed dolly will move geometry
  through the fog band in a way that was previously static. That is a real
  behavioural change and no gate covers the interaction.
- **`test_anim2` still has no coverage of camera shake**, which composes onto
  the same `cam_rx`/`cam_ry` this fix activated.
- **`flythrough.bmscene` is the only scene file in the tree**, so the new
  `camera` directive has exactly one consumer. No other project data was
  re-authored, because there is no other scene data.
- **A `camera` line with a malformed argument count is now a hard error**, which
  is correct, but it means an existing scene that happened to use the word
  `camera` as a label would now fail to load. None does.
