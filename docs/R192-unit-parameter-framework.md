# R192 — the unit parameter framework, and three real EQ bugs underneath it

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Gate:** `test_unit_params` 59 checks / 0 failures
**Full suite:** 169 pass / 9 fail of 178 (900 s) — the same 9 gates that failed
at R190, no regressions, +1 new gate
**Predecessor:** R191 found the framework unimplemented. This implements it.

---

## What R191 actually found, restated precisely

`wb_unit_vtable` declares three parameter callbacks:

```c
int   (*has_param)(const void *inst, const char *name);
void  (*set_param)(void *inst, const char *name, float v01);
float (*get_param)(const void *inst, const char *name);
```

**This claim was substantially wrong, and correcting it changed the work.**
Re-reading the vtables by hand rather than by pattern match:

| unit     | has_param | set_param | get_param |
|----------|:---------:|:---------:|:---------:|
| `bc` (bitcrush)  | `u_bc_has`  | `u_bc_set`  | `u_bc_get`  |
| `cc` (chorus)    | `u_cc_has`  | `u_cc_set`  | `u_cc_get`  |
| `eq`             | was 0      | was 0      | was 0      |
| `fm`             | `u_fm_has`  | `u_fm_set`  | `u_fm_get`  |
| `mb` (multiband) | `u_mb_has_param` | `u_mb_set_param` | `u_mb_get_param` |
| `drum`           | 0          | 0          | 0          |
| `sampler`        | 0          | 0          | 0          |
| `clap`           | 0          | 0          | 0          |

**Five of eight already had working parameter callbacks.** Only `drum`,
`sampler` and `clap` are NULL — and those are the three where a parameter is
least meaningful. The accurate statement is: *the EQ is one of three units with
no parameters, not one of eight.*

My detector said "all 8" because it matched the literal `0, 0, 0` and five of
them do contain it — for the `note` slot, not the parameter slots. R191's own
lesson, repeated.

### The correction that mattered: these five take NORMALIZED values

```c
static void u_bc_set(void *i, const char *name, float v){
    if (!strcmp(name,"decim"))  c->decim = 1 + (int)(v * 31.0f);   /* 0..1 -> 1..32 */
    else if (!strcmp(name,"bits")) ...
}
static void u_cc_set(void *i, const char *name, float v){
    if (!strcmp(name,"mix"))  c->mix = v;
    else if (!strcmp(name,"rate"))  c->rate_hz = 0.1f + v*4.9f;   /* 0..1 -> Hz */
}
```

I had already rewritten the vtable's documentation to say the value is PLAIN,
on the strength of the CLAP research. **That would have silently broken five
working units.** The vtable's parameter slots are a pre-existing *normalized*
interface and that contract is unchanged.

So the framework has two layers, and the distinction is deliberate:

- **the vtable's three slots** — normalized 0..1, unchanged, as it always was
- **the parameter TABLE** (`wb_param_block`) — plain, per CLAP, persistable,
  with its range, displayable, and the thing a session file can store

A unit that keeps a table adapts between them in its three callbacks. The EQ's
adapter is four lines and is itself gated in both directions.

**R191 overstated this, and the correction matters.** `wb_core.c` already
exported an engine-level `wb_unit_set_param(id, inst, pname, v01)` that forwards
to `vt->set_param`. So the *dispatch* existed; only the *per-unit* implementations
were absent. "A framework that has never done anything" was too strong. The
accurate statement is: the framework is reachable, and every leaf is `NULL`.

I also named mine `wb_unit_set_param` at first, colliding with the engine-level
entry point. They are now `wb_unit_param_*` (instance-level, takes the instance)
versus `wb_unit_set_param` (engine-level, looks the unit up by id). The header
says so.

---

## The design, decided by the standards rather than by taste

I researched this rather than picking a convention, and the research settled
three questions that taste would have gotten wrong.

### 1. Plain values, not normalized. CLAP is explicit.

```c
typedef struct clap_param_info {
   clap_id   id;              // the stable identifier
   clap_id   cookie;          // reserved, must be zero
   char      name[CLAP_NAME_SIZE];
   ...
   double    min_value;
   double    max_value;
   double    default_value;   // MUST be within [min_value, max_value]
   ...
} clap_param_info_t;
```

CLAP's own words: *"the plain value is the real value, used by the host and
persisted in the project"*. VST3 goes the other way — *"Parameter values are
always transmitted in a normalized floating point (64bit double) representation
[0.0, 1.0]"* — but its `getParamStringByValue` must produce a result for
**every** normalized value, which means the range must travel with the value.

**Decision: plain is the storage and API contract; normalized is a wrapper.**

- `wb_unit_param_set(inst, name, plain)` — plain
- `wb_unit_param_get(inst, name)` — plain
- `wb_unit_param_set_norm(...)` / `get_norm(...)` — explicit 0..1 wrappers

Reason a normalized store was rejected: a v01 cannot be written to a session
file or shown in a UI without the range that produced it, and a session saved
today would be unreadable after a range change.

### 2. A name, and a module suffix. From CLAP.

*"The name of the parameter. This is the unique identifier of the parameter
within a plugin... If the parameter is a module parameter, the name should be
`module-name:param-name`."*

**Decision:** plain unique names within a unit (`"Low"`), no suffix. A suffix
would be needed only if a plugin wrapped someone else's parameter, which no unit
here does. The rule is recorded in the header so a future wrapper unit follows it.

### 3. Store on the audio thread without allocating.

The JUCE forum's answer on `AudioProcessorValueTreeState` is the relevant one:
a plain `std::atomic<float>` is the right storage; a lock, a ValueTree, or a
hash lookup is not. The DSP path must not do a string comparison per block.

**Decision:** values live in a fixed `float val[WB_MAX_UNIT_PARAMS]` array.
`set_param` writes an index; the audio path reads by index. `wb_unit_param_values()`
returns a direct pointer to the array for the process loop. Name resolution is
main-thread only.

### R192-specific addition the standards do not dictate

`wb_param_block_init()` **rejects a malformed table at create time** — a
non-finite range, `min >= max`, or a default outside its own range is a hard
failure returning NULL, not a warning. VST3 says a default outside the range is
undefined behaviour; this makes it a loud one, at the one moment where the caller
can still do something about it.

---

## What the EQ looks like now

`src/wb_eq.c` is the reference unit. Eight parameters:

| name      | range      | default | unit |
|-----------|-----------:|--------:|------|
| `Low`     | −24 … +12  | 0       | dB   |
| `LowFreq` |  20 … 1000 | 100     | Hz   |
| `Mid`     | −24 … +12  | 0       | dB   |
| `MidFreq` | 100 … 8000 | 400     | Hz   |
| `High`    | −24 … +12  | 0       | dB   |
| `HighFreq`| 200 … 12000| 2000    | Hz   |
| `Air`     | −24 … +12  | 0       | dB   |
| `AirFreq` | 2000 … 16000| 8000   | Hz   |

Range choice: ±12 dB is the conventional cut range; −24 dB is deep enough to be
useful without being a novelty. The defaults reproduce the pre-existing band
frequencies exactly (100 / 400 / 2000 / 8000 Hz), so **no unit that existed
before R192 changes sound** — the difference is that they can now be moved.

---

## Three EQ bugs, found by the new gate

The gate's rule is the one that matters: **a registered parameter must be
audible.** Writing it caught three defects that had been there since the EQ was
written. None was visible from the outside, because the EQ's only knob was
"nothing".

### Bug 1 — the peaking bands did nothing at all

```c
b0=1.0f + alpha*A;  b1=2.0f*(-(1.0f-cos(w0)));  b2=1.0f-alpha*A;
a0=1.0f + alpha/A;  a1=2.0f*(-(1.0f-cos(w0)));  a2=1.0f-alpha/A;
```

`2*(-(1-cos(w0)))` is `2cos(w0) − 2`. The Audio EQ Cookbook eq. 27 specifies
`−2cos(w0)`. The mismatch cancelled at the centre frequency: **measured, a −12 dB
cut at its own 400 Hz centre produced +0.12 dB.** The band was inaudible at every
setting. Two of the four bands were decorative.

### Bug 2 — the shelf filters diverged to NaN

```c
a0 = (A+1) + (A-1)*c + 2*A*sqrtf(A)*s;   /* <-- 2*A*sqrt(A)*sin(w0) */
```

The Cookbook eq. 29 specifies `2*sqrt(A)*alpha`, where
`alpha = sin(w0)/(2*Q)`. The wrong term makes `a1` grow with the cut, and the
poles leave the unit circle:

| gain  | `a1`     | `a2`   | max &#124;pole&#124; | |
|------:|---------:|-------:|--------:|--|
|  −6 dB| −2.7913  | 0.9763 | 2.3813  | **unstable** |
| −12 dB| −3.9502  | 0.9800 | 3.6842  | **unstable** |
| −24 dB| −7.9040  | 0.9858 | 7.7772  | **unstable** |

Verified against the Cookbook's own property — a low shelf's DC gain is
`10^(g/20)` — after the fix:

| gain  | measured DC gain | expected |
|------:|-----------------:|---------:|
|  −6 dB| 0.5012 | 0.5012 |
| −12 dB| 0.2512 | 0.2512 |
| −24 dB| 0.0631 | 0.0631 |

All stable, all exact. **Any cut beyond about 3 dB previously produced NaN across
the whole output.** Dormant only because the gain was unreachable.

### Bug 3 — `a0` could reach zero, and only one channel was written

```c
biquad_init(&e->bq[i], b0*inv, ...);
```

After R191 made `bq` a per-channel array, `&e->bq[i]` decays to `&e->bq[i][0]`, so
the **right channel kept stale coefficients**. And `biquad_init` also zeroes the
delay line, so calling it from `process()` on every parameter change reset the
filter state and clicked. Now the coefficients are written to both channels and
the delay line is left alone; `create()` initialises state once.

### The measured response, after

Swept on the real code (20 settle + 1 measure, 8192 samples):

```
  probe Hz:            30     60    100    200    400   1000   4000   8000
  all bands 0 dB     0.2109 0.2114 0.2118 0.2119 0.2122 0.2121 0.2121 0.2121
  Low = -12 dB       0.0545 0.0654 0.1066 0.1898 0.2101 0.2120 0.2121 0.2121
  Mid = -12 dB       0.2086 0.2027 0.1886 0.1347 0.0544 0.1583 0.2084 0.2113
  Low = +12 dB       0.8232 0.6935 0.4337 0.2370 0.2149 0.2123 0.2121 0.2121
```

A textbook low shelf: full gain well below the corner, half AT the corner
(0.0545 → 0.1066 is exactly 2× at 100 Hz), transparent above. A textbook peaking
bell centred at 400 Hz. `0.0545/0.2109 = 0.2584 = −11.75 dB` for a −12 dB shelf.

### Bug 4 — the four frequency parameters were decorative

`process()` copied gains into `e->band[b].gain` and never touched
`e->band[b].freq`. All four frequency parameters were registered, enumerable,
settable, readable and **completely inert** — they sat at their `create()`
values forever. Four of the EQ's eight parameters did nothing at all.

This is the bug the "a parameter must be audible" rule was written to catch, and
it is the one a value-based gate misses completely: `set_param` returned 1 and
`get_param` returned 260. Everything looked right. Only probing the *output*
showed the corner had not moved.

Fixed by reading the four frequencies in `process()`, writing them into
`e->band[b].freq`, and extending the change-guard to watch them too — a
frequency move changes the coefficients exactly as a gain move does, so the
existing gain-only guard would have missed it.

### Bug 5 — `a0` guard was wrong, and the first fix caused a second failure

`a0` can legitimately approach zero for a deep shelf cut, and `1.0f/a0` was
unconditional. The first repair made `eq_update_band` return early, which skipped
writing the *other* channel and left uninitialised coefficients in play — the
NaN got worse before it got better. The working version guards the division,
writes both channels, and leaves the delay line alone.

---

## A sixth defect, in the engine, not the EQ

`wb_engine_set_insert_param()` called:

```c
wb_unit_set_param(id, e->rtracks[track].inserts[slot], id, value);
```

It passed the **insert id** (`"eq"`) where a parameter **name** belongs, and
ignored its own `param` index. No unit has a parameter named after its own id, so
**every built-in insert automation was a silent no-op** — the call returned
without complaint and the sound never moved.

Fixed to address by index, which is what CLAP (`clap_param_info.id`) and VST3
(`getParamIdByIndex`) both do:

```c
void *inst = e->rtracks[track].inserts[slot];
if (inst && wb_unit_param_set_at(inst, param, value)) return;
/* fall back to the name path for a unit with no parameter table */
```

The VST3 branch above it stays normalized, because the VST3 ABI requires that.
**The two are not interchangeable** and the code now says so at both sites. This
is a latent hazard that only became reachable once units had parameters at all.

---

## Two gate bugs, found by the gate itself

Worth recording, because both made the numbers lie in the direction of "the
filter is broken".

**The probe sat on the shelf corner.** A low shelf gives *half* its gain at the
corner by design. Probing at 100 Hz for a −12 dB shelf measured −5.5 dB, which
looks like a weak filter and is actually correct. Moved below the corner.

**Earlier assertions leaked into the audibility section.** The clamping and
normalized-wrapper checks deliberately pushed `High` to its declared maximum and
left it there. By the time the audibility probe ran, a 2 kHz peaking band sat at
+12 dB, boosting the 1 kHz probe to 0.59 against a flat 0.21 and partially
masking the low shelf. The audibility section now runs on a **freshly created
unit** — which is also the state a user actually gets, and is now itself a check
(`a freshly created unit starts at every declared default`).

I chased the 0.59 for several rounds with an analytic model before checking
whether the model or the code was wrong. The model was right about the filter and
wrong about the *conditions*; the gate's own state was the variable I had not
considered.

Two more, both in the adapter checks, both found by the gate:

**A block that printed and asserted without ever calling `set_param`.** The
`LowFreq` midpoint check read whatever value a preceding probe had left behind.
The 1.0 and 0.0 endpoint checks in the same block passed, because they *do* set
first — so only the midpoint failed, and it looked like a range problem rather
than a missing line.

**A physically backwards assertion.** "Moving the shelf corner up lets the bass
back in" is wrong: a low shelf attenuates everything *below* its corner, so
raising the corner *widens* the cut. Measured 0.1060 → 0.0547 is −5.9 dB →
−11.8 dB, which is exactly what a wider low shelf should do. The code was right
and the expectation was not.

**A symmetric range cannot test its own midpoint.** `Low` is −24…+24 dB, so
normalized 0.5 maps to 0.0 dB — the same number a naive pass-through adapter
would store. That check could not distinguish a converting adapter from a
broken one. The frequency parameters (20…500 Hz, midpoint 260) can, so the
check moved there.

---

## Mutation results — 8/8 caught, on a verified-clean tree

```
control (unmutated): rc=0 (59, 0)
  all 8 anchors present
  CAUGHT   M1 no-op parameter: set_param succeeds but stores nothing  -> gate (59, 13)
  CAUGHT   M2 a parameter that does not change the output (gains ignored)  -> gate (59, 4)
  CAUGHT   M3 clamp removed: an out-of-range value is stored raw  -> gate (59, 1)
  CAUGHT   M4 NaN accepted and stored (a NaN gain poisons the filter)  -> gate (59, 2)
  CAUGHT   M5 the peaking band's centre coefficient sign flipped  -> gate (59, 1)
  CAUGHT   M7 the frequency parameters stop being applied  -> gate (59, 1)
  CAUGHT   M8 the gain-only change guard, which misses a frequency move  -> gate (59, 1)
  CAUGHT   M6 per-channel state collapsed back to shared (the R191 defect)  -> gate (59, 2)
```

The two that matter most:

- **M7** re-creates the bug-4 regression — frequency parameters registered,
  settable, readable, and inert. `set_param` returns 1 and `get_param` returns
  260, so every value-based assertion in the gate still passes. Only the
  audibility probe catches it. This is the concrete argument for probing output
  rather than state.
- **M6** re-collapses the per-channel state, so the gate detects the *previous*
  cycle's bug rather than only the current one. The EQ is now guarded against
  R191's defect as well as R192's.

M3 and M5 each produce exactly one failure, which is the correct sensitivity: a
clamp removal and a sign flip are narrow defects, and a gate that reported a
dozen failures for either would be measuring something vaguer than the defect.

**Honest note on cost:** each mutant took ~2 minutes because the harness forces
`make -B`, which rebuilds the whole 250-file core twice per mutant on a
2-core/4-thread i5-4260U. The run is honest but slow; a narrower rebuild of
just `wb_eq.o` and `wb_param.o` would cut it to seconds, and that is a known
improvement, not done here.

---

## Full suite

**169 pass / 9 fail of 178 (900 s)** — the same nine gates that failed at R190,
no regressions, +1 new gate:

    test_anim2  test_autoreframe  test_dvd_author  test_export_mv  test_lottie
    test_mv  test_sampler_inst  test_stem_split  test_youtube_upload

**A scare that turned out to be my own bug, recorded because the method is the
point.** After the run I read the R190 and R192 reports side by side, concluded
that five gates had newly broken, and was one step from investigating five
non-existent regressions. Both reports name all nine. The RESULT block is printed
*before* the FAILING GATES block, and my parser sliced from "FAILING GATES" to
"=== RESULT" — a range that runs backwards, so it returned empty and I read the
emptiness as the runner under-reporting.

`wb_suite.sh` was then run end to end to check the same thing empirically rather
than by reading it: **183 passed, 9 failed**, with the `failed:` line naming all
nine, self-consistently, and `SUITE_EXIT=1`. (183 rather than 178 because that
runner also counts `wb_selftest` and a few helpers among its gates.) The nine are
the same nine. **No fix was needed to either runner**; the annotation added to
the /tmp copy is a comment only, and the tracked runner is unchanged.

The lesson is the one R186 and R188 already paid for: when a result is
surprising, the instrument is under suspicion before the product is. A "defect"
found in a report is a claim about the reading until the reading is checked.

---

## A note on the mutation harness itself

The first version of `tests/mut/mut_unit_params.py` edited the working tree in
place and restored it from a string it had read earlier. Killing it mid-run left
the tree half-restored and **silently discarded three real fixes** — the
frequency-parameter application, the vtable adapter, and the gate blocks covering
both. The `finally:` block was not a safety net; it was a claim about what
would happen if the run completed, and a kill skips it.

The harness now:
- snapshots every file **to disk** and restores from that snapshot on any exit
- verifies **all 8 mutation anchors exist before touching a single file**, so a
  stale anchor is a hard refusal rather than a mutant that quietly never ran
- reports an anchor that cannot be found as `SKIPPED, not counted` instead of
  letting the score look better than it is

The same class of error as R190's `11/10` gate accounting: an interrupted or
partial run must not be able to report success.

---

## What is NOT done

- **Bitcrush, chorus, fm and multiband still have no parameter TABLE.** They
  have working normalized setters, which is not the same thing: their values
  cannot be enumerated, described, displayed, or persisted, because there is no
  range or default anywhere. Converting them means giving each a table and an
  adapter, and inventing parameter names and ranges for four effects — a design
  decision, not a defect hunt.
- **`drum`, `sampler` and `clap` have no parameters at all.** Probably correct:
  a drum kit triggered by MIDI and a sample chooser have little a knob would
  honestly control. Left alone deliberately rather than by omission.
- **`wb_eq` is still a second, parallel EQ.** `WB_AUDIO_FX_EQ` in `wb_audio_fx.c`
  has working gain parameters and is reachable from the agent. The registry
  exposes the `wb_eq` unit. Both exist. Consolidating them is a separate decision.
- **The UI does not draw these parameters.** The VST3 editor has a slider loop
  that was always dead (`wb_vst3_param_name` on a non-plugin instance).
- **`wb_macro_rack.c` remains unaudited** for the R191 shared-state pattern.
