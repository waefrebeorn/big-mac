# R186 — the slicer, measured before it was fixed

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**New:** `tools/test_sample_slice.c`, `make test_sample_slice`
**Mutation:** 2/2 behavioural caught, 2/2 performance survivors honestly not counted
**Full suite:** 29 gates, all green

R182 fixed `wb_sample_slice`'s false report and deliberately left the slicer
alone:

> *Half-fixing it would have meant guessing at a threshold I had not measured.*

So this cycle measured it first.

---

## The measurement

A throwaway probe replicated the slicer's own 10 ms RMS windows and printed the
energy distribution, on real samples from the library:

```
sl_1.wav  0.30 s, 29 windows
  min=0.00206 p25=0.01520 med=0.04665 p75=0.10291 max=0.15613
  median*2.0 ->  10/ 29 windows over (34%)

sl_3.wav  0.74 s, 74 windows
  min=0.00042 p25=0.02136 med=0.02424 p75=0.02788 max=0.03824
  median*2.0 ->   0/ 74 windows over (0%)     <-- nothing is ever detected
```

**Two different failure modes, and neither was the one I had assumed.**

`sl_1`: the threshold clears 34% of windows, so detection is fine — the defect
is elsewhere. `sl_3`: `max` (0.038) is below `median*2` (0.048), so **not one
window qualifies**. A `median * 2.0` rule that can only be raised can never
detect material that is uniformly loud, which is most of a sample library.

I had said the threshold was the suspect. On one of the two files it is the
only problem; on the other it is not.

## Three fixes

**1. The threshold only ever went up.** `thresh = median*2.0`, then
`if (thresh < threshold) thresh = threshold` — the caller's floor. Replaced with
the top decile of the measured distribution, with `--threshold` still a floor
the caller can raise.

**2. The gap logic extended segments instead of closing them.**

```c
int gap_end = i;
while (gap_end < n_win && energy[gap_end] <= thresh) gap_end++;
if (gap_end - i >= min_gap_win || gap_end >= n_win) {
    segments[n_seg].end = i * win_size;      /* correct */
```

`--min-gap` is meant to be the shortest silence that *separates* two segments.
The old code measured the silent run and then emitted `start..i` — so a pause
longer than min-gap produced **one long segment mostly full of silence** rather
than two segments. It also never advanced past the silence, re-walking it every
step.

**3. An O(n²) bubble sort.** `n_win` is frames/441; a 10-minute track is 60,000
windows, which is 1.8 billion comparisons. Replaced with `qsort`.

## Result, on real library material

```
$ ./build/wb_sample_slice /tmp/sl_6.wav /tmp/rl
  [0] 0.170-0.230s (0.060s) -> /tmp/rl_0000.wav
  [1] 0.310-0.460s (0.150s) -> /tmp/rl_0001.wav
  [2] 1.530-1.570s (0.040s) -> /tmp/rl_0002.wav
Sliced /tmp/sl_6.wav: 3 of 3 segments written
```

Before: *nothing written, index containing only its header, exit 0.*

## The gate, and the two fixtures I got wrong first

`test_sample_slice` is hermetic — it synthesizes both fixtures. It took three
attempts, and **all three failures were in my fixture writer, not the slicer**:

1. `rn = SR*16 + 36` — I had invented a RIFF size rather than computing it.
2. The `fmt` chunk's five fields written as four-byte ints, shifting every field
   after `format`.
3. **No `fmt ` chunk size field at all.** I wrote the tag then went straight
   into the payload, so the reader consumed the first four payload bytes as the
   size: `65537`. The file was structurally invalid and the shared reader was
   right to refuse it.

Three times I "fixed the slicer" and the gate kept failing, and three times the
slicer was innocent. R182's shared reader had refused three malformed files and
was correct every time; the assumption that "the gate must be wrong" was mine,
and it was wrong three times before I hex-dumped the bytes instead of reasoning
about them.

## What the gate actually checks, and what it missed first

M1 — the threshold — was caught immediately. **M2 was not**, and the reason
matters:

M2 keeps the *file count* at 2. It stretches the first segment across the
silence. My first gate asserted `nb >= 2` and passed the defect. Only reading
the index and checking the boundaries catches it:

```
correct:   [0] 0.020-0.280s (0.260s)     M2:  [0] 0.020-0.520s (0.500s)
```

A count is a summary. The defect changed a coordinate. Had I shipped the count
check, the gate would have been green against a slicer that emits silence.

| mutant | expected | result |
|---|---|---|
| clean source | PASS | **PASS** (12/0) |
| M1 `median*2.0` threshold | FAIL | **FAIL** (3 failures) |
| M2 segment spans the silence | FAIL | **FAIL** (2 failures) |
| M3 no silence skip | pass | **pass** — performance only |
| M4 bubble sort | pass | **pass** — performance only |

**2/2 behavioural caught. GATE IS LOAD-BEARING.**

M3 and M4 survive, and that is the honest result. Neither changes the segments
produced: the `while` loop already scans each silence, and both sorts produce
the same array. They are real improvements — M4 removed 1.8×10⁹ comparisons on a
long track — with no observable effect on short inputs. They are recorded as
equivalence-class survivors, not rounded into the score.

## The theme, fifteenth cycle

**A threshold is a claim about a distribution you have not looked at.**

R182 declined to fix the slicer because the threshold was unmeasured. That was
the right call and it held for four cycles. But the reason it was hard to fix
was not that the fix was subtle — it was that the tool's *symptom* ("nothing
was written") has more than one possible cause, and the one I assumed was only
the cause on half the input.

Measuring first turned one vague suspicion into three specific defects with
three different signatures, two of which had nothing to do with the threshold I
had been staring at.
