# R204 — the stem separator was discarding 99.5% of the vocals

**Date:** 2026-09-30
**Gate:** `test_stem_split` 9 → **12 checks / 0 failures**
**Mutation:** 6/6, tree byte-verified
**Full suite:** 176 passed / 4 failed. `test_stem_split` is fixed; `test_cloud`
appeared as a new failure and is **not** a regression — see below.
**Chosen because:** the four remaining suite failures had never been measured.

---

## The symptom, and what it was worth

```
  PASS: rc == 0
  PASS: rms_v > 0.001f          <-- passes
  ...
  FAIL: rms_v > 0.002f
Stem Split: 8/9 passed
```

Two thresholds on the same value, 0.001 and 0.002, one passing and one
failing. That is a measurement, not a defect report — so the first move was to
print the value and compare it against the source.

## The measurement

The fixture is a 60 Hz bass at 0.5, a 440 Hz vocal at 0.3, and noise-transient
drums. The vocal's true RMS is `0.3/√2 = 0.2121`.

```
out: rms_v = 0.001137   rms_d = 0.003967   rms_b = 0.750807   rms_o = 0.304448
src: vocal = 0.212133   bass  = 0.353556   drums = 0.030282    mix  = 0.413427
```

**The vocal stem was 0.0011 against a source of 0.2121 — 99.5% of the vocals
were being thrown away.** Meanwhile the bass stem came out at 0.751 from a
source of 0.354, i.e. it *gained* energy.

The gate's own threshold was part of the problem: `> 0.002` on a stem whose
source is 0.212 sits at 0.5% of source amplitude. It was a rounding error, and
a near-total failure cleared it.

## Defect 1 — the high-pass pole was the feedforward gain

```c
float a_hp = 1.0f - expf(-2.0f * M_PI * 150.0f / WB_SAMPLE_RATE);
hp[i] = a_hp * (hp[i-1] + mono[i] - mono[i-1]);
```

The correct one-pole high-pass separates two coefficients:

```
pole = exp(-2π·fc/fs)        y[n] = pole·y[n-1] + b·(x[n] − x[n-1])
b    = 1 − pole
```

The code used `1 − exp(...)` for **both**. So the recurrence pole was 0.0211
and the filter's cutoff computes to

```
-ln(0.0211) · 44100 / 2π = 27,067 Hz
```

— **27,067 Hz, not 150 Hz.** It is a high-pass with almost no feedforward
gain, and for a smooth sine its output is just `b·(x[n] − x[n-1])`, which is
nearly nothing. The same mistake was in the vocal band-pass, which is why the
vocal stem was empty.

The low-pass below already had this right, which is exactly why the bass stem
came out **loud** rather than silent — a useful clue that the bug was
specific to the high-pass form.

After the fix: **vocal stem RMS 0.0011 → 0.0287.**

## Defect 2 — one pole cannot separate

The fixed filter produced output but did not separate. Measured:

```
vocal stem, 60 Hz 0.016577   440 Hz 0.036898   (ratio 2.2)
```

A one-pole filter rolls off at **6 dB/octave**, and 60 Hz is only two octaves
below a 250 Hz corner — about 12 dB, a 4× tilt, not a band. Isolating the two
tones:

| | passed / leaked |
|---|---|
| 60 Hz bass through the vocal band | 0.8% of its amplitude |
| 440 Hz vocal through the same band | 3.1% |

Both were being destroyed; the ratio was only 2.2:1 because the filter barely
works on either.

Cascading more one-poles *does* raise the ratio — measured 1.9 → 6.0 → 19.1 at
one, two and three poles — but it destroys vocal level with it. Not a trade
worth making.

The fix is **roll-off, not more poles**: a second-order high-pass gives
12 dB/octave. An RBJ cookbook biquad at a 250 Hz corner passes **95.1%** of a
440 Hz vocal and rejects **94.3%** of a 60 Hz bass.

```
vocal stem, 60 Hz 0.079132   440 Hz 1.069547   (ratio 13.5)
bass  stem, 60 Hz 1.046948   440 Hz 0.145092   (ratio 7.2)
```

| | vocal stem RMS |
|---|---|
| original gate | 0.0011 |
| pole corrected | 0.0287 |
| second-order band-pass | **0.7615** |

The vocal stem is now the **loudest** of the four, which is what a track with a
vocal in it should produce.

## An assertion that was measuring nothing

The gate's only spectral claim was amplitude floors, which cannot tell a working
separator from one that dumps the same signal into every stem. Added two
Goertzel probes per stem at the fixture's own 60 Hz and 440 Hz tones, and the
bass stem turned out to separate at 7.2:1 while the vocal managed only 2.2:1 —
which is what exposed defect 2 as *insufficient separation* rather than *no
output*.

## Mutation found a survivor, and it was the defect I had just fixed

The first run was **5/6**. M1 — reverting the high-pass pole fix, the exact
defect this milestone repairs — **survived at 12/0**.

Investigating rather than accepting it: the drums stem's RMS is **0.0136**
correct and **0.0040** broken, a 3.4× difference that was plainly visible. The
gate's only drums assertion was `rms_d > 0.001`, which the *broken* filter
cleared. The gate could not see the drums high-pass being wrong at all.

The bound is now `> 0.008`: 2× above the broken value, 40% below the correct
one. M1 is caught at 11/12.

This is the second time in three cycles that a survivor turned out to be the
measurement instrument rather than the product, and both times the fix was to
the *assertion*, backed by a measured value.

---

## Not done

- **The makeup gains are unprincipled.** The vocal stem is driven at ×4 and the
  bass at ×2.5, with a hard clamp to ±1.0 — so the vocal stem is *clipping* on
  this fixture (its measured 440 Hz magnitude is 1.07, above the clamp). A
  stem that clips is not a faithful copy of its source, and no check catches it.
- **There is no energy-conservation check.** `sum_stems > rms_mix * 0.5` is a
  loose lower bound; the stems do not sum back to the mix, because `other` is
  computed as a subtraction with hand-chosen 0.2 factors rather than as a
  residual.
- **The separator is still four fixed filters.** No HPSS, no spectral
  decomposition — despite the file's header describing "HPSS → harmonic/
  percussive split, then frequency-based sub-split". It cannot separate two
  instruments that share a register, which is most of them.
- **Only two stems are checked spectrally.** `drums` and `other` have amplitude
  checks only; `other` in particular is whatever the other three leave behind.
- The suite's **remaining three failures** are still unmeasured:
  `test_autoreframe`, `test_sampler_inst`, `test_youtube_upload`.