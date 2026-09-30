# R201 — the anchor, the rotation, and which frame a layer lives in

**Date:** 2026-09-30
**Gate:** `test_lottie` 46 → **60 checks / 0 failures**
**Mutation:** 9/9, tree byte-verified
**Full suite:** see R202 — the run surfaced a defect in the suite runner itself
**Chosen because:** R200 listed anchor support as *"not merely a missing
feature — position is interpreted in the wrong frame whenever an anchor is
present."* That is a correctness bug, not a missing one.

---

## The spec

From **lottie-spec 1.0, Helpers / Transform** — the normative document, not a
blog post:

| attr | meaning |
|---|---|
| `a` | Anchor point: a position (relative to its parent) around which transformations are applied |
| `p` | Position / Translation |
| `r` | Rotation, degrees, clockwise |
| `s` | Scale, `[100, 100]` for none |
| `o` | Opacity |
| `sk` | Skew, degrees |
| `sa` | Skew axis, degrees |

> To make the anchor point properly line up with the center of location, `p`
> and `a` should have the same value.

And the mandated composition:

> 1. Translate by −a
> 2. Scale by s/100
> 3. If sk≠0: Rotate by −sa, Skew x by tan(−sk), Rotate by sa
> 4. Rotate by −r
> 5. Translate by p

Previously only `p`, `s` and `o` were read. `a`, `r`, `sk` and `sa` were
parsed by nobody.

## The rasterizer had to change

`draw_rect()` takes an axis-aligned box, so it **cannot express rotation, skew,
or a displaced pivot** — no matter how correct the matrix is. `draw_quad()`
maps the four corners of the layer's box through the matrix and fills the
resulting convex quadrilateral by testing each pixel centre against all four
edges.

## Three defects, in the order they surfaced

### 1. The fill test had the winding backwards

```c
float cross = ex * (py - ys[e]) - ey * (px - xs[e]);
if (cross > 0.0f) { inside = 0; break; }      /* rejects everything */
```

Every interior pixel scores **positive** on every edge. I asserted the sign
from memory, got it backwards, and **21 of 46 checks failed** with a layer that
drew nothing at all. Checked against the spec's own example (`a = p = [256,256]`,
`s = [100,100]`, no rotation): the rect's centre scores **+5000.0 on all four
edges**.

### 2. `base_width` was set in the wrong place

The local rect size was assigned inside `if (s)` — the scale block — so every
layer **without** a scale property got `base_width = 0` from the `memset` and
drew nothing. It is a property of the layer, not of the scale.

### 3. The composition order, and the frame the rect lives in

These are two separate questions and I got both wrong before settling them.

**Order.** The spec lists the steps in the order they are applied **to a
point**, so with a column vector the *first listed step is the rightmost
factor*:

```
v' = T(p) · R · Skew · S · T(−a) · v
```

Composing them in the listed order instead put the scale between `T(p)` and
`T(−a)`, so **the position itself got scaled**. Measured: a layer with
`p = (20,50)` and `s = (0.2, 0.2)` landed at **(4.0, 10.0)** — every position
wrong by exactly the scale factor.

**Frame.** Which frame is the layer's box drawn in?

- **A** — the box is centred on the layer's origin. Then `a == p` puts the box's
  *origin* at (0,0), and a layer that should sit in the middle of a 100px
  composition lands in the top-left corner. Measured **(24.5, 24.5)** where
  (50, 50) was correct.
- **B** — the box occupies `(0,0)..(w,h)` and `a` is a pivot *inside* it. Then
  `a == (w/2, h/2)` is a no-op, which is precisely what the spec's sentence
  asserts.

The spec's own worked example (`a = p = 256` in a 512 composition) **cannot
tell the two apart** — both give 256. The sentence is the only thing that
decides it, and it picks **B**. After Effects agrees: *"position is responsible
for where your shape in the composition is placed; the anchor point is a center
of layer."*

**The default anchor follows from it.** An absent anchor defaults to
`(w/2, h/2)` — the layer's own centre — not `(0,0)`. With `(0,0)`, an absent
anchor shifts every layer by half its size. This matters for internal
consistency: the R200 anchorless fixtures would otherwise disagree with every
anchored one about where a layer goes.

## Measured behaviour

| case | expected | measured |
|---|---|---|
| `a == p == [50,50]` | no-op | **(49.5, 49.5)** |
| `a = [60,50]`, `p = [50,50]` | shift −10 in x only | **(44.5, 49.5)**, span 90 of 100 |
| `r = 0`, `s = [100,40]` | wide, short | **100 × 40** |
| `r = 90`, `s = [100,40]` | axes swapped | **40 × 100** |
| animated `r` 0→90, frame 7 (≈21°) | diagonal √(100²+40²) = 107.7 | **108** |
| animated `r`, frame 29 (≈87°) | narrow | **45** |

## Two more wrong assertions

**"The midpoint is widest."** The bounding box of a `w × h` rect rotated by `t`
is `w·|cos t| + h·|sin t|`, which **peaks at `atan(h/w) = 21.8°`** and then
narrows again — at 45° it is already back to 99. Monotonic widening is false,
and an assertion built on it fails against a correct renderer. The gate samples
the actual peak instead and checks it against the diagonal.

**A segfault that was a test bug, not a renderer bug.** The rotation cases
render at 200×200 and 300×300 into a buffer sized `W*H` (100×100). "The gate
crashed" is not a measurement; the buffer is now sized to the largest case.

---

## Skew: found unexercised by mutation, not by reading

The first mutation run reported **6/8**, and both misses were honest:

- **M7 was a no-op mutant.** It appended a second scale step next to the
  position and left the correct one in place, so the two cancelled and the
  source was effectively unchanged. A mutant that changes nothing is not a
  mutant. Rewritten to actually *move* the step, it is caught **56/4**.
- **M8 was a real hole.** Deleting the entire skew branch from `compose_matrix`
  passed the gate **56/0** — no fixture set `sk`, so the skew steps were
  composed and never once observed. An unexercised branch that a deletion
  survives is not a tested branch.

A skew fixture now exists, and it immediately corrected another wrong
assertion. The spec's step 3 is *"skew x by tan(−sk)"*, and CSS `skewX(k)` is
the matrix `(1, 0, k, 1, 0, 0)` — `c = k`, i.e. `y' = k·x + y`. So the shear
makes the box **taller**, not wider. I predicted 200 × 100; the renderer
correctly produced **100 × 200**.

---

## NOT done

- **Easing is still not implemented** — `"i"`/`"o"` cubic-Bezier handles are
  parsed only as far as being skipped. Every curve remains **linear** where
  real files are eased. This is still the largest remaining gap and it affects
  how every real animation *looks*.
- **Shapes are still ignored.** Every layer draws as a rectangle regardless of
  `"shapes"`; the fixtures pass *because* they have `"shapes":[]`. A real
  Bodymovin file puts its geometry there, so a real file renders as boxes.
- **The layer box is assumed to be 100×100.** The actual rectangle, ellipse or
  path size lives in `shapes[].it` (`"s"` for a rect), which is not read. So
  `a` is right relative to a *guessed* box, and the box is wrong.
- **Transform is not inherited.** Lottie layers nest — a child layer's `p` is
  relative to its parent, not the composition. `render_frame` iterates
  `anim->layers` flat, with no parent chain, so a grouped animation is wrong by
  construction.
- `sa` (skew axis) is composed but only exercised at `sa = 0`. A skew at a
  non-zero axis takes a different branch through the rotate-skew-rotate
  sandwich, and nothing covers it.
- `find_key` is still `strstr` and still used for the top-level composition
  properties and for locating `"ty"`.
