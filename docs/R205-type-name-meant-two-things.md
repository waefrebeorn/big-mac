# R205 — a type name that meant two different things

**Date:** 2026-09-30
**Gate:** `test_sampler_inst` 34/35 → **43/43**
**Mutation:** 6/6, tree byte-verified
**Full suite:** 177 passed / 3 failed
**New audit:** `tests/mut/audit_type_collisions.py` — **19 collisions found**
**Chosen because:** `test_sampler_inst` had been failing on one assertion for
many cycles and had never been measured.

---

## The symptom

```
--- Stutter Retrigger ---
  FAIL: stutter: 4 retriggers
```

The test builds a note with `velocity = 1.0f`, sets `retrigger_count = 4` and
`velocity_decay = 0.8f`, calls `wb_stutter_apply`, and expects 4 retriggers.

Measured: **0 retriggers, 0 notes written.** Not 3, not a wrong pitch — the
function wrote *nothing at all*.

## Tracing it

The function's loop is straightforward and cannot produce 0 for those inputs:

```
r=0: vel=1.0000   r=1: vel=0.8000   r=2: vel=0.6400   r=3: vel=0.5120
```

None falls below the 0.05 floor, and `n_notes` starts at 0. So either the early
`if (!cfg || !source || !output) return 0;` fired, or the loop was never
entered. Probing the function's own branches (by encoding each one into the
return value, since the file has no `<stdio.h>`) gave:

```
-904   source->velocity * powf(cfg->velocity_decay, 0) < 0.05f
```

**The velocity test failed on the first iteration** — with the caller having set
`velocity = 1.0f`.

## The cause

`src/wb_sampler_inst.c` **does not include `wbus/wbus_compositor.h`.** It
defines its own `wb_piano_note`, and the two had drifted:

```c
/* public header */
typedef struct { int active, tick_position, note, length;
                 float velocity, fine_pitch, pan, shift; int clip_index; } wb_piano_note;

/* the private copy in the .c */
typedef struct {
    int active;      int tick_position;   int note;
    float velocity;  int length;          /* <-- SWAPPED */
    float fine_pitch; float pan; float shift; int clip_index;
} wb_piano_note;
```

Confirmed by compiling both and printing `offsetof`:

| field | public | private |
|---|---:|---:|
| `note` | 8 | 8 |
| **`length`** | **12** | **16** |
| **`velocity`** | **16** | **12** |
| `fine_pitch` | 20 | 20 |

Both structs are **36 bytes** and every field is 4 bytes. So:

- the compiler never objected,
- `sizeof` matched, so nothing looked wrong at the ABI level either,
- and every cross-boundary access silently read the wrong field.

The caller wrote `length = 480` at offset 12 and `velocity = 1.0f` at offset 16.
The function read offset 12 as the velocity: **480**, which is not a 0–1
velocity, so the decay floor rejected it and the loop broke immediately.

## The fix

Delete all ten private typedefs and include the public header. The file
compiled clean and `test_sampler_inst` went to **35/35** on the first attempt —
which is the strongest evidence that the public types were the intended ones
all along.

## The scan, and what it found beyond this one case

A test-only gate cannot find this class of bug, because everything compiles
cleanly. So `tests/mut/audit_type_collisions.py` **scans**: it collects every
struct type `typedef`'d in both a public header and a source file, and grades
the collisions.

It found **36 colliding names**, in three bands:

| band | count | meaning |
|---|---:|---|
| **UNRELATED** | 14 | the same name, **different things entirely** |
| **DRIFTED** | 5 | same fields, **different order or type** |
| SAME | 17 | identical field list — harmless today |

Verified by reading both definitions:

```c
/* wb_osc, header */   { double phase, phase_inc, last_out, detune }
/* wb_osc, wb_synth_simd.c */  { double phase, phase_inc, last_out }   <- detune missing

/* wb_cmd, header */   { uint32_t type; int64_t i0,i1,i2; double f0,f1; }  (a command packet)
/* wb_cmd, wb_chromakey.c */ { char *buf; size_t len, cap; }              (a growable buffer)
```

**`wb_cmd` is two unrelated types sharing one name.** So is `wb_stutter_minus`,
`wb_sampler_inst`, `wb_step_seq` and a dozen more. Every one is a silent ABI
hazard waiting for a file to exchange one of them.

### Two already fixed in this milestone

- **`wb_osc`** in `wb_synth_simd.c` — dropped, the public type is a safe
  superset (the file never reads `detune`).
- **`wb_env`** and **`wb_biquad`** in the same file. `wb_biquad` is the
  *same-size, wrong-order* case again: header `{sr, b0..a2, x1..y2}` vs source
  `{b0..a2, x1..y2, sr}`. Identical size, no diagnostic — the `wb_piano_note`
  mechanism a second time, in the same file.

Collisions went **19 → 16**. The remaining 16 are listed by the audit and left
for follow-up rather than attempted in one pass.

---

## Two survivors, and both were about what the gate did not look at

**M1 survived the first run** — reading `source->length` where the function
means `source->velocity`, which is the *exact* mechanism of the field-swap bug
this milestone fixed. It passed because the gate's only stutter assertion was
the **count** (4), and with `length = 480` as the velocity every retrigger is
still written (480 · 0.8^r stays above 0.05 for all four) and still comes to 4.

So the note *content* is now asserted: pitch carried through at 60, retriggers
spaced 120 ticks apart, velocities following `1.0 · 0.8^r`. Measured:

```
retrig 0: pitch=60 tick=0   len=60 vel=1.0000
retrig 1: pitch=60 tick=120 len=60 vel=0.8000
retrig 2: pitch=60 tick=240 len=60 vel=0.6400
retrig 3: pitch=60 tick=360 len=60 vel=0.5120
```

**M6 survived** — the 0.05 decay floor. It is only *reached* when the decay is
steep or the count high, and at 0.8 over 4 notes the last velocity is 0.512, so
the floor is never consulted. **A floor nobody can observe is not a floor.** A
deep case now reaches it: 32 retriggers at 0.7 decay ends at 0.7^31 = 1.1e-5,
so the loop must stop early — and it does, at **9 written, floor reached at
index 9**.

## A stale object bit again

After restoring byte-identical source, the gate reported **34/36**. The source
was correct; `build/src/wb_sampler_inst.o` was not. `rm -f` on the object and
the binary, then rebuild: **43/43**. This is the third time this has happened
(R197, R204, R205) and it is why the mutation harness now does an explicit
`rm -f` rather than trusting a byte comparison to imply a fresh build.

---

## Not done

- **16 collisions remain** — 12 unrelated and 4 drifted, listed in the audit
  output. `wb_anim_keyframe` (in `wb_anim.c`, a file this session already
  touched four times) is among them, and `wb_lut3d`, `wb_particle`,
  `wb_step_seq`, `wb_seq_track`, `wb_stutter_pattern`. Each needs its own
  before/after check that the file's own users do not depend on the private
  shape.
- **The audit grades by field name, not by compiled layout.** It catches the
  cases that matter here, but a private copy that differs only in a nested
  array bound would need a size check too.
- **44 source files still include no public header at all.** They are not
  necessarily wrong — most are self-contained — but they are where the next
  drift would appear. The audit lists them.
- The suite's **remaining failures** are still unmeasured:
  `test_autoreframe`, `test_youtube_upload`, plus `test_cloud` from R204 which
  remains an unexplained load-dependent transient.
