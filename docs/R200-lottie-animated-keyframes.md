# R200 — the Lottie animation path was dead code

**Date:** 2026-09-30
**Gate:** `test_lottie` 25 → **46 checks / 0 failures**
**Mutation:** 8/8, tree byte-verified
**Full suite:** 187 passed / 6 failed — unchanged from R199. No regressions.
**Chosen because:** R199 fixed the *static* property form and explicitly left
animated properties as the next gap. Real Bodymovin exports are almost entirely
`"a": 1`.

---

## What was already there, and unused

R199's notes ended with: *"Animated properties (`"a": 1`) are still unsupported
… `interpolate_keyframes` exists but nothing populates the arrays."*

Checking that claim:

```c
typedef struct {
    float time;
    float value[4];
} lottie_keyframe_t;

    /* Animation */
    lottie_keyframe_t pos_keys[MAX_KEYFRAMES];   int num_pos_keys;
    lottie_keyframe_t scale_keys[MAX_KEYFRAMES]; int num_scale_keys;
    lottie_keyframe_t rot_keys[MAX_KEYFRAMES];   int num_rot_keys;
    lottie_keyframe_t op_keys[MAX_KEYFRAMES];    int num_op_keys;
```

The arrays, the counts, and a linear interpolator were all written and wired
into `render_frame`. **Nothing ever wrote a keyframe.** The entire animation
subsystem was present, correct-looking, and unreachable — the only missing piece
was a parser, and its absence did not look like an absence.

## The keyframe format

From the published schema, `$defs.properties.base-keyframe` +
`vector-keyframe`:

```json
{ "t": <frame number, REQUIRED>,
  "s": [<value components>],
  "h": <1 = hold, do not interpolate>,
  "i": { "x": [...], "y": [...] },
  "o": { "x": [...], "y": [...] } }
```

and the `"a": 1` branch of `position-property` confirms `k` is then an array of
these. `"t"` is titled **"Time / Frame number"** — which matters below.

## Four defects, found in that order

### 1. The keyframe loop broke on the first object

```c
int depth = 0;
const char *end = obj;
while (*end) {
    if (*end == '{') depth++;
    else if (*end == '}') { depth--; if (!depth) { end++; break; } }
    end++;
}
if (!depth) break;              /* <-- */
```

`depth` returns to **0 on the object's closing brace**. So `0` is *success*, and
the guard treated it as failure and broke out of the loop on the first keyframe
of every animation. The `closed` flag now distinguishes a closed object from a
truncated one.

### 2. The loop never crossed the separator

With that fixed, a two-keyframe array still parsed as one. `end` points just
past the closing brace, leaving `cur` sitting on the `,` between keyframes; the
next iteration saw a non-`{` and stopped. The loop now advances past the comma
and breaks only on `]`.

Measured after both fixes, on a 2-keyframe slide:

```
parse_keyframes -> 2
  [0] t=0  v=(10,50)
  [1] t=30 v=(90,50)
  frame  0 -> x=10     frame 15 -> x=50     frame 30 -> x=90
```

### 3. `find_key` is a first-match `strstr`, and Lottie collides on `"s"`

This is the defect R199 listed as "not done" — *"find_key is a first-match
strstr with no nesting awareness"* — and animated files are where it bites.

**Every transform property is `"s"` (scale), and so is every keyframe's `"s"`
(value).** Given

```json
"p": { "a":1, "k":[ { "t":0, "s":[10,50], … } ] }
```

`find_key(ks, "s")` returns the **keyframe's** value, not the layer's scale. The
layer came out 10% sized. A small `find_member()` walks an object's own members
and skips each value whole, so only keys at that level can match.

The same flaw was in `prop_value` itself, which R199 had written:

```c
prop_value in = {"a":0,"k":100},"p":{"a":0,"k":[50,50]}…
prop_value k  = [50,50]          <-- the NEXT property's "k"
```

So R199's own fix returned the following property's value whenever two adjacent
properties shared a key name. It passed its gate because every fixture had a
single layer and a unique-enough layout.

### 4. Time is frames, not seconds

```c
float time_frame = time_sec * (float)anim->fps;
```

`"t"` is a frame number; the interpolator was being handed seconds and
comparing them directly. At 30fps every keyframe past the first was already in
the past within 33ms, so the animation snapped to its final value and held it.

The same call also returned opacity on the **0–100** scale into a `draw_rect`
that multiplies into an 8-bit alpha expecting **0–1** — an interpolated 50 was
written as `(uint8_t)(50 * 255)`, a wrap-around, not half brightness.

## `h: 1` — the hold flag

A stepped animation (0 for 20 frames, then 100) rendered as a fade, because
`"h"` was parsed by nobody. The schema types it as `int-boolean` and Bodymovin
emits it on most keyframes as `0`, so it cannot be treated as absent.

```c
if (keys[i].hold) return keys[i].value[comp];
```

Measured: mean alpha **0.0** at frame 15 (linear would be ~127), **255.0** at
frame 25.

## The result

Exact linear interpolation on every sample, checked against a computed
reference rather than hand-copied endpoints:

```
frame  0 -> centroid x  20.0  (linear predicts  20.0)
frame  7 -> centroid x  34.0  (linear predicts  34.0)
frame 15 -> centroid x  50.0  (linear predicts  50.0)
frame 22 -> centroid x  64.0  (linear predicts  64.0)
frame 29 -> centroid x  78.0  (linear predicts  78.0)
```

Animated opacity: **0.0 → 127.0 → 255.0** across frames 0, 15, 30.

## A keyframe with no `"s"`

Bodymovin frequently ends a curve with a keyframe carrying only its time.
Recorded as a value of 0, it drags the last third of the slide into the corner.
Such keyframes are now skipped: a 3-keyframe animation whose last keyframe has
no value holds at **60.0** at frame 29, which is what the previous keyframe
said.

## Two wrong assertions, and one that hid a real bug

**The fixture was wrong twice.** The first animated test used a 100×100 layer
sliding 10 → 90 in a 100px frame. `draw_rect` clips to the frame, so at key x=10
the drawn pixels span 0..60 and their **centroid is 30, not 10** — the
assertion failed on a correct animation. The first fix read whichever edge was
on-screen, but that observable is *discontinuous*: it jumps between the left and
right edge mid-slide, so monotonicity failed even with exact interpolation. A
20%-scaled layer sliding 20 → 80 is never clipped, and the centroid becomes a
single continuous exact observable.

**A silently no-op edit.** One of those fixes was applied with a `str.replace`
whose anchor did not match the file. It changed nothing, and the test kept
failing for a different reason. A later targeted replacement *did* apply, and
the failure resolved — the two were being conflated until I read the file
rather than the intent. The lesson is the one that has kept holding: **a
replacement that silently matches nothing is indistinguishable from a fix that
did not work**, so anchors are asserted, not assumed.

## NOT done

- **Easing is not implemented.** `i` and `o` carry cubic-Bezier handles and
  Bodymovin emits them on essentially every keyframe. Every curve here is
  **linear**, where real files are eased. This is the largest remaining gap and
  it affects how every real animation *looks* — a linear fade and an eased fade
  are both plausible, and only one of them is what the author drew.
- **Shapes are still ignored.** The renderer draws a rectangle per layer
  regardless of `"shapes"`, and the fixtures pass *because* they have
  `"shapes":[]`. Any real path, ellipse or group still renders as a rectangle.
- **Rotation, anchor and skew are not read** (`r`, `a`, `sk`). Anchor changes
  the origin that position and scale are relative to, so their absence is not
  merely a missing feature — position is currently interpreted in the wrong
  frame whenever an anchor is present.
- **Scale keyframes are parsed but not used.** `num_scale_keys` is populated
  and nothing reads it.
- `find_key` is still `strstr` and is still used for the top-level composition
  properties (`fr`, `ip`, `op`, `w`, `h`) and for locating `"ty"`. Those work
  on well-formed documents but remain nesting-blind.
- `load_json` locates layers by `strstr("\"ty\"")` and walking **backwards** to
  the nearest `{`. It happens to be right for the two-layer case (verified), but
  it is not a structural parse and would misbehave on a layer whose nested
  object contained a `"ty"` key.
