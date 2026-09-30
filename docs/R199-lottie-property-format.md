# R199 — the Lottie parser read the wrong file format

**Date:** 2026-09-30
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Gate:** `test_lottie` 7 → **25 checks / 0 failures**
**Mutation:** 5/5 caught, tree byte-verified by sha256
**Full suite:** 187 passed / 6 failed — down from 7. No regressions.
**Chosen because:** it had sat failing across six cycles and I had never
measured it.

---

## The symptom

```
  PASS: lottie != NULL
  PASS: nl > 0
  PASS: dur > 0
  PASS: fps == 30
  PASS: rc == 0
  FAIL: nonzero
  PASS: rc == 0
Lottie: 6/7 passed
```

`rc == 0` **passes** — the render reported success. `nonzero` fails — the frame
was empty. A successful render of nothing.

## The cause

Every animatable property in a Lottie file is an **object**:

```json
"o": { "a": 0, "k": 100 }
"p": { "a": 0, "k": [50, 50] }
"s": { "a": 0, "k": [100, 100] }
```

`parse_layer()` read them as bare values. The chain:

| call | what it received | result |
|---|---|---|
| `find_key(ks, "o")` | `"{\"a\":0,\"k\":100}"` | points at `{` |
| `parse_float(o)` | `strtof("{")` | **0.0** → `opacity = 0` |
| `find_key(ks, "p")` | the same shape | — |
| `parse_float_array(p, …)` | sees `{`, not `[` | **returns 0** → position stays `(0,0)` |
| `find_key(ks, "s")` → `parse_float(s+1)` | `strtof("{\"a\"…")` | **0.0** → zero-sized layer |

Every layer rendered with opacity 0, at the origin, at zero size. `draw_rect` is
fully implemented and `render_frame` calls it unconditionally — the drawing
path was never the problem.

### Confirmed against the published schema, not from memory

`lottiefiles.github.io/lottie-docs/lottie.schema.json`, `$defs.properties.*`:
`scalar-property`, `vector-property`, `position-property`, `color-property`,
`bezier-property` and `gradient-property` all declare

```json
"oneOf": [
  { "$comment": "Not animated", "properties": { "a": {"const": 0}, "k": {"$ref": ".../values/vector"} } },
  { "$comment": "Animated",     "properties": { "a": {"const": 1}, "k": {"type": "array", "items": {...} } } }
],
"required": ["a", "k"]
```

**Both keys required, `a` const 0 or 1.** The old parser assumed the bare form
that the schema never emits.

## The fix

A resolver that accepts either shape and returns a pointer to the value:

```c
static const char *prop_value(const char *p) {
    if (!p) return NULL;
    p = skip_ws(p);
    if (*p != '{') return p;          /* already a bare value */
    const char *k = find_key(p, "k");
    return k ? k : p;
}
```

Every read in `parse_layer` now goes through it. Two further corrections fell
out of doing the work properly:

- **Scale is a 2-element array `[sx, sy]` in percent**, and was being read with
  `parse_float(s + 1)` — so even a correctly-unwrapped scale gave one value used
  for both axes. Now read as an array, and the drawn extent follows the scale.
- **Opacity is 0–100**, not 0–1. Normalised on the way in.

Measured, a `k: [50, 50]` scale: the drawn bounding box went from nothing to
**51×51 px**, against the ~50×50 a 100×100 layer halved should give.

## A second defect, found by the rewritten gate

`wb_lottie_load_json` reset `num_layers` *after* the early return for a document
with no `layers` key:

```c
const char *layers = find_key(json_str, "layers");
if (!layers) return 0;          /* <-- returns with the OLD layer list intact */
anim->num_layers = 0;          /* <-- too late */
```

Loading a second document therefore **appended to the first one's layers**:
load a populated animation, then an empty one, and the old content still
rendered. The reset now happens before anything can return early.

The old gate could not have caught this — it loaded once and never re-loaded.

## What the old gate was worth

```c
int nonzero = 0;
for (int i = 0; i < 100*100*4; i += 4)
    if (rgba[i+3] > 0) { nonzero = 1; break; }
CHECK(nonzero);
```

One bit of information about the whole frame. It happened to catch *this* bug
only because the bug made the frame **entirely** empty; a layer drawn at the
wrong place, the wrong size, or the wrong colour would have sailed through.

The replacement asserts 25 things with measured values behind them — the
centroid lands where `p` says (49.5 against a declared 50), opacity 50 gives a
mean alpha of 127.0 against 255.0, opacity 0 draws nothing at all, a 50% scale
halves both spans, and both NULL argument paths are refused with the code's own
`−1`.

## Two of my own assertions were wrong

Worth recording, because both failed and in both cases the **code** was right:

- I asserted a mean alpha of 127 sat in a band of `0.30 … 0.70`. The mean is on
  a **0–255 scale**; I compared 127 against 0.70. Corrected to a fraction of
  the opaque mean, where 127/255 = 0.498 is exactly half.
- I asserted `wb_lottie_load_json(NULL, …) == 0`. It returns **−1**, matching
  `render_frame`'s convention for a refused call. I had asserted a different
  API than the one that exists.

---

## Not done

- **Animated properties (`"a": 1`) are still unsupported.** The schema says `k`
  is then an *array of keyframes*; `prop_value` returns that array and
  `parse_float` takes its first element. Keyframe interpolation would need the
  `t`/`s`/`e`/`i`/`o` structure, and `interpolate_keyframes` exists but nothing
  populates the arrays. **Real Lottie files from Bodymovin are almost always
  animated**, so this parser will read a static frame and hold it.
- **Shapes are ignored entirely.** The renderer draws a rectangle per layer
  regardless of `"shapes"`, and the test fixture has `"shapes":[]` — it passes
  because of that, not in spite of it. Any real path, ellipse, or group layer
  renders as a rectangle.
- **Layer transforms beyond `o`/`p`/`s` are not read**: `r` (rotation),
  `a` (anchor), `sk` (skew). Anchor in particular changes the origin that
  position and scale are relative to.
- `find_key` is a first-match `strstr` with no nesting awareness, so a key inside
  an earlier object wins over the same key later. It works on the flat fixtures
  used here and would misparse nested real files.
