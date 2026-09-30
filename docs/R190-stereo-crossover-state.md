# R190 — one filter, two channels, and the right one was writing into the left

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**New:** `tools/test_stereo_isolation.c`, `make test_stereo_isolation`
**Mutation:** M1 caught (32.8% vs a 5% tolerance); M2 is a named coverage gap
**Full suite:** **168 pass / 9 fail of 177** (253s)
**Affected:** `src/wb_mastering_pro.c` **and** `src/wb_master_adv.c`

R189 left ten failing gates and I said `test_mastering_pro` was the one to take
next, because `ratio=1.00` between two bands "usually means one isn't being
applied at all."

**The ratio was a symptom of something else entirely.**

---

## What the gate reported

```
Test 6: bass mono makes bass channel equal
  [FAIL] no_mono=0.004437 bass_mono=0.004452 (ratio=1.00)
```

The test feeds L = 50 Hz at amplitude 1.0 and R at 0.3, then checks that
enabling bass-mono reduces the L/R difference. It did not — the two numbers were
within 0.3% of each other.

But look at the *magnitudes*: **both are ~0.0044**. The channels had already
been made nearly identical before bass-mono did anything. Something upstream had
collapsed the stereo difference entirely.

## The defect

```c
lr4_split split1;   /* 100 Hz  */
lr4_split split2;   /* 1000 Hz */
lr4_split split3;   /* 8000 Hz */
```

One `lr4_split` per frequency — and `lr4_biquad_tick()` mutates `x1,x2,y1,y2`
in place:

```c
static inline float lr4_biquad_tick(lr4_biquad *f, float x) {
    float y = f->b0 * x + f->b1 * f->x1 + f->b2 * f->x2
              - f->a1 * f->y1 - f->a2 * f->y2;
    f->x2 = f->x1; f->x1 = x;
    f->y2 = f->y1; f->y1 = y;
    return y;
}
```

All twelve call sites push L and R through the same state:

```c
float lo_l = lr4_split_low(&m->split1, in_l);
float lo_r = lr4_split_low(&m->split1, in_r);   /* same state, already advanced */
```

A stateful filter run twice per block does not process two channels — it
processes one interleaved stream. The right channel's content lands in the left
filter's delay line.

## Measured

A probe fed L a 50 Hz sine and checked how well the left output still matched
it, with R silent versus carrying an unrelated 3 kHz tone:

| state | R silent | R = 3 kHz | degradation |
|---|---|---|---|
| **shared** (the defect) | 0.919 | 0.617 | **32.8%** |
| **per-channel** (fixed) | 0.887 | 0.894 | **−0.8%** |

The right channel was destroying a third of the left channel's signal. Stereo
width, phase relationships, the bass-mono sum and the per-band compressor
inputs were all computed from contaminated data.

The gate uses a **phase sweep** rather than bit-comparison, because the chain
adds delay and delay is not the defect. The limiter and loudness meter are
*supposed* to see both channels, so requiring bit-identical output would be
wrong; measuring waveform fidelity isolates the crossover correctly.

## The same defect, twice

`src/wb_master_adv.c` has an identical `lr4_split` definition and the same
twelve un-indexed call sites. It was fixed the same way.

**The gate does not cover it** — M2 confirms that reverting `wb_master_adv.c`
alone leaves the gate green. That is reported as a named gap, not rounded into
the mutation score. `test_master_adv` passes 8/8, but it does not have an
isolation check.

## Two defects in the gate itself, found while fixing the first

`test_mastering_pro` reported **11/10 tests passed** after the fix — a count
above its own total. Two causes:

**GD1 — `FAIL()` never counted.**

```c
#define PASS() do { tests_passed++; printf("  [PASS]\n"); } while(0)
#define FAIL(msg) do { printf("  [FAIL] %s\n", msg); } while(0)   /* no count */
```

I first added a second counter, `tests_failed`. Mutation-testing then showed a
`FAIL()` that **increments** still reports `10/10` and exits 0 — a second
counter does not help, because the bug is in the increment, not the storage. The
second counter was removed. With **one** counter the fraction is correct by
construction, and the mutation below is what proves the design matters.

**GD2 — Test 6 had two near-identical assertions.** One at `< 0.5x` and one at
`< 0.7x` of the no-mono difference, so `PASS()` fired twice for a single
`TEST()`. A duplicated check is worse than none: the total exceeded the number
of tests, which is exactly the shape a reader learns to ignore. Collapsed to one
assertion against a measured threshold.

Both mutation-verified: the `FAIL()`-as-pass mutant still reports `10/10` and
exits 0 (caught), and restoring the duplicate reports `12/10` (visible).

## The theme, nineteenth cycle

**A filter with memory, called twice, is not two filters.**

This is the R177/R189 class again — a stateful primitive used as if it were
pure. R177 copied whole tracks into fixed stack buffers. R189 passed a
`setenv` that a shell discarded. Here a filter's delay line was shared by two
channels that each expected their own.

What made it findable is that the *symptom* (`ratio=1.00`) was two steps away
from the *cause* (shared filter state). The bass-mono check was measuring a
difference that had already been erased upstream, and would have kept failing
no matter how bass-mono was tuned. My guess in R189 — "a band is not being
applied" — was wrong, and the measurement corrected it in one cycle.
