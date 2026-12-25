# R208 — a non-finite sample in the render that I have not finished diagnosing

**Date:** 2026-09-30
**Status:** **INCOMPLETE.** The gate is measurably flaky; the cause is not
established. This document records what is known, what was ruled out, and
where I went wrong.

---

## What is known

`wb_selftest` fails intermittently on:

```
[FAIL] render produced only finite samples (fade test skipped)
```

A suite run on 2026-09-30 showed **179 passed / 1 failed** with this as the
only failure, immediately after R207 had left the suite at 179/0 with
`test_youtube_upload` as the sole long-standing failure.

Measured, repeatedly:

| property | value |
|---|---|
| non-finite samples | **44** out of 176,400 — the count is constant |
| position | **varies per run**: first=172758 in one, 174806 in the next, 175062 in a third |
| channel | **every one is an even index — LEFT channel only** |
| shape | isolated single samples, neighbours clean (≈ −0.026) |
| spread | throughout the song, at a repeating ~676-sample spacing |
| rate | **3 failures in 12 runs** on a pristine, uninstrumented binary |

A constant count with a variable position, and load-dependence, is the
signature of a fixed number of events landing somewhere unpredictable.

## The render under test

`tools/wb_selftest.c`, `test_automation()`: an 88200-frame (2 s) session with

- **track 0 "Lead"** — FM instrument + chorus insert
- **track 1 "Drums"** — drum instrument + EQ insert, 4 notes of `dur = 11025`
- a master-volume automation lane fading 1.0 → 0.0 over the song

The NaN sits near the end of the render, where the fade approaches zero and
the last drum note's decay has long since ended.

## Ruled out, with reasons

| candidate | how it was ruled out |
|---|---|
| the EQ | removing `inserts[1].id = "eq"` still shows the NaN |
| the drum synth | removing the drum insert still shows the NaN |
| the chorus | fully bounds-checked: `if (di >= bufsize) di = bufsize-1` before any index is used |
| the FM synth | writes `L[i] = out; R[i] = out;` — both channels |
| `wb_automation_value_at` | `span < 1e-12` is guarded, and the failing segment is linear |
| `wb_lufs_process` | takes `const float *in` — it only reads, never writes |
| the stream limiter | `peak > lm->ceiling` guards the divide; and the selftest never enables it |
| track buffers | instrumented `stage_mix`: `bufL`/`bufR` are finite when summed |
| the XRUN trylock early-return | a plausible mechanism for stale state, but a single-threaded offline render never contends that lock |

The one that remains live is therefore **after the track sum and before the
output** — the master-volume multiply, the limiter, or the LUFS pass — but my
instrumentation to localise it was itself wrong three times (below), so I do
not claim that.

## Three bugs I introduced while instrumenting, and how they were caught

This is the part worth keeping.

**1. `for (i = 0; i < n*2; i++) if (!isfinite(tr->bufL[i]))`** — `bufL` holds
**`n`** samples, not `n*2`. My probe read up to `n` floats past the end of the
buffer, which is an out-of-bounds read large enough to *create* the NaN it was
looking for. It produced the nonsense line `NATRACK: … pos=4096 n=0`.

**2. Probing an inactive track** — `tr->bufL` is unallocated for a track that
is not active, so the guard needs `tr->active && n > 0 && tr->bufL` before
reading anything.

**3. Reading `e->t.song_pos` / `n` in the diagnostic printf** printed
post-advance state, so the reported block position and length did not match the
values in force when the bad sample was found — which is why the reports said
`n=0` under a `n > 0` guard.

**A byte-identical source restore produced a different binary again** (the
`n=0` line kept appearing after the guard was added). Same trap as R197, R204
and R205: `rm -f build/src/wb_core.o build/wb_selftest` before trusting any
measurement. That is now four occurrences and the mutation harnesses all do it.

The lesson is the one that keeps recurring and it is worth stating plainly:
**an instrument that can itself corrupt the thing it measures must be
verified against a control before its output is believed.** I did not do that
for the first two probes, and it cost real time chasing a bug I had made.

## What was delivered anyway

The R206 runner change paid for itself here: on the first suite run with
per-gate output capture, this failure printed its assertion name instead of just
`wb_selftest FAIL`. Without it, "the selftest is flaky" would have been the
entire finding.

`tools/wb_selftest.c` now also reports, when it fires:

```
NAIVERBOSE: 44 runs, first=… last=… of 176,400 (…% through)
NANFRAME: first frame … of 88200 (block …)
          idx … (frame …, L/R) = nan      (the first 12 indices)
```

"44 non-finite samples" does not say where; indices, channel and block do.

## Not done

- **The cause is not established.** Every candidate I could test from the test
  side has been eliminated, and the remaining region is master-volume →
  limiter → LUFS, which needs a correct probe to localise.
- **A correct probe is the next step**: capture `n`, `song_pos` and the channel
  index into locals at the top of the suspect region, and verify the probe
  reports nothing on a known-clean run before trusting a positive.
- **The gate is still 3-in-12 flaky**, which makes it a poor regression signal
  until the cause is known.
- `tests/mut/bisect_nan_source.sh` is committed as the bisection scaffold, but
  it measured 0/8 throughout because the flakiness stopped during the run. It
  is not evidence and should not be cited as any.
- R207's YouTube work and R205's 16 type collisions are unaffected and still
  open.