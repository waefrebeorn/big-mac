# R175 — the tempo callers actually receive

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**New gate:** `./build/wb_test_ytpmv_tempo` → **14 checks, 0 failures**

R174 built a beat grid and left two callers of the old, broken tempo code still
wired to it. This cycle fixes both. Neither was found by a test — both were
found by *reading* — which is why the gate checks reported values rather than
return codes.

---

## Defect 1 — a tempo made of averages

`wb_ytpmv_detect_beats()` ended with:

```c
out->bpm = 60.0f / (total_interval / n_intervals);
```

The mean of **every** inter-onset interval. A hi-hat and the kick beside it are
20 ms apart, so the mean sits between the eighth-notes rather than on the beat.

Measured on a 120 BPM groove built from the acquired `drum_kit`:

| | before | after |
|---|---|---|
| "beats" in 8 s | **73** | **16** |
| reported bpm | **202.2** | **120.2** |
| interval spread | onsets, uneven | 0.4992 – 0.4992 s |
| jitter | — | **0.0000 s** |

This was not latent. `wb_ytpmv_analyze()` does `plan->bpm = plan->beats->bpm`,
so the whole sync engine was quantizing to a tempo nobody wrote.

It now takes tempo **and** beat times from the R174 grid. The onsets are still
computed, because they are this function's own threshold API — but they no
longer define the tempo. When the grid refuses, `bpm` stays **0.0**.

## Defect 2 — a flag that did nothing

`mk_ytpmv --auto-bpm` is advertised in `--help`. The block:

- formatted two ffmpeg commands
- ran **one** of them, into `/tmp/wb_duration.txt`, which it never read
- never executed the other
- **never assigned `bpm`**
- printed `Auto-BPM: using beat detection (fallback to 120)`

So every run that asked for detection got 120 and believed it had asked. The
audio was already in memory as floats from `read_wav`, so no subprocess was
ever needed.

Verified on real media:

```
$ wb_mk_ytpmv drums120.wav clip.mp4 out.mp4 --auto-bpm
[mk_ytpmv] Auto-BPM: detected 120.2 (was 120)
[mk_ytpmv] Detected 25 phonemes
[mk_ytpmv] Quantized 25 phonemes to 120 BPM beat grid

$ wb_mk_ytpmv noise.wav clip.mp4 out.mp4 --auto-bpm
[mk_ytpmv] Auto-BPM: no usable tempo (WEAK); keeping 120

$ wb_mk_ytpmv drums120.wav clip.mp4 out.mp4 --bpm 140
[mk_ytpmv] Quantized 25 phonemes to 140 BPM beat grid
```

Detection works, a refusal keeps the caller's value rather than guessing, and
an explicit `--bpm` is untouched.

## The fixture that cost the cycle

The new gate failed 4 checks at first, and the failure was **in the gate, not
the code under test**. The detector reported `verdict NONE, comb 0.0000, bpm
0.00` for a groove that demonstrably has a 120 BPM pulse.

The WAV writer did:

```c
short v = (short)(clamp(buf[i]));   /* cast to short FIRST */
short s = (short)(v * 32767.0f);
```

Every sample in an exponential decay is below 1.0, so `(short)` truncated
**every one of them to 0**. The file was eight seconds of silence — correct
length, correct header, peak 0.0000. The detector was right to refuse it.

**A silent fixture is the most expensive kind of broken fixture**, because it
is indistinguishable from a broken fix. Two things came out of it:

- The gate now clamps in float and scales afterwards.
- The comment that diagnosed it as an unsigned-long header bug — my first,
  wrong guess — was corrected rather than left behind, since the next reader
  would have inherited it.

I also wasted a cycle on a probe reading a file the gate had already deleted,
which produced bpm 7e22 and verdict 1768042348. Uninitialised memory, from a
nonexistent path.

## Mutants

| Mutant | Caught by |
|---|---|
| M1 restore the mean-interval tempo | "the reported TEMPO is 120…" + the 100 BPM case |
| M2 fabricate a tempo when refused | "noise yields bpm == 0.0" |

Both fail on the assertion written for that specific defect.

## The gate

`test_ytpmv_tempo` builds kick+hat grooves at 120 and 100 BPM — deliberately
including eighth-note hats, because that structure is exactly what broke the
old estimator — plus noise, plus argument-safety cases.

- 120 BPM → 16 beats, 120.19 bpm, uniform intervals
- 100 BPM → 14 beats, 99.38 bpm (the tempo follows, it is not a constant)
- noise → `bpm == 0.0`, not a fabricated number
- NULL / 1-sample input → no crash, no garbage in `bpm`

## What this says about the last three cycles

R171, R172, R173 and R174 each found a defect by probing. R175 found two **by
reading**, and both were in code that had been in the tree for many cycles.

Both are the same species: a value that is computed, printed, and believed,
while nothing ever checks it against the audio. `plan->bpm` was quantizing to
202 because nothing compared it to the kick. `--auto-bpm` was 120 because
nothing compared it to a request.

A printed number is not a verified number. The gates in R172–R174 all assert
on *reported* values for this reason, and this cycle is the first time that
discipline caught something in the older code.
