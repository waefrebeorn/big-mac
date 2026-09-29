# R174 — a beat grid you are allowed to cut on

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors. `./build/wb_test_ytpmv_beatmap` → **29 checks, 0 failures**
**Full suite:** 21 gates, all green

R173 made a YTPMV with sound. It has no *pulse* yet: event times come from the
CSV, and nothing checks them against the music. This is the grid that does.

---

## Five beat subsystems, and the measurement that separated them

The repo has five. Reading them is not the point — running them on the same
audio is:

| Subsystem | Gives | On a real 120 BPM drum loop |
|---|---|---|
| `wb_beat_analyze` (`wb_beatgrid.c`, R165) | bpm + a VERDICT | 120.2 bpm, **VALID** |
| `wb_ytpmv_detect_beats` (`wb_ytpmv_sync.c`) | beat times | **73 beats in 8 s, bpm 202.2** |
| `wb_beat_grid_quantize_*` (`wb_beat_grid.c`) | quantisation to a *given* bpm | needs a bpm you already have |
| `wb_beat_sync_zoom/flash` (`wb_beat_sync.c`) | visual FX from a map | FX only |
| `wb_beat_seq_*` | a step sequencer | unrelated |

The times API is the one a renderer wants and it is **unusable**: 73 beats in
8 seconds is 9/s. Those are energy-flux onsets — every hi-hat, plus the kick
and snare landing on the same instant. It reported 202.2 bpm for a 120 BPM
loop. Snapping cuts to that would cut on eighth-notes, to a tempo nobody wrote.

The estimator is trustworthy and gives no times. That is the gap.

## `wbus_ytpmv_beatmap`

`wb_ytpmv_beatgrid_build()` — take the tempo the comb estimator **verified**,
then find its phase by searching for the offset that puts the most onset energy
*on* the grid rather than between grid points, and emit real beat times.

Phase is the part that cannot be skipped. Same BPM, phase 0.0 vs 0.25, is a
completely different set of cuts.

## Two refusals worth their own section

### The phase test that refused a click track

A synthetic 120 BPM click train — the most periodic signal that exists — scores:

```
comb 0.855   (threshold 0.30)   pass
cmlt 0.947   (threshold 0.25)   pass
phase 0.958  (threshold 1.00)   FAIL  ->  verdict WEAK
```

Refused for one reason. The phase test evaluates `at = b * best_lag` with **no
phase-offset search** — `best_lag` is an integer frame count, so a correctly
phased grid is measured at a position that rounds off the true onset. Obedience
would have refused the most obviously beatable audio in existence.

### CMLt is phase-locked, and that is worse

A click train delayed by an eighth note — a perfectly valid grid, just not
anchored at zero:

```
bpm 120.19   comb 0.858   cmlt 0.000   phase 0.472   -> WEAK
```

`cmlt` is also computed over the `b = 0` lattice. It does not measure "are
these beats regular", it measures "are there onsets on a grid that starts at
zero". Any track whose downbeat is not at zero scores 0.0.

So the module gates on **`comb_peak` alone**, which is an autocorrelation peak
and therefore phase-independent: it says the tempo is real regardless of where
the downbeat falls. Everything phase-dependent is decided by the search that
actually looks for the offset.

Refusal discipline is unchanged: comb below threshold means no pulse at any
phase, and noise (0.198) and the talk-over track (0.073) both still fail it.

## The gate

29 checks against audio with **constructed ground truth** — a click track has
beats at exactly 0.0, 0.5, 1.0, so a correct grid is checkable to a millisecond.

| case | result |
|---|---|
| 120 BPM click train | 20 beats/10 s, **worst off-beat error 15.6 ms** |
| 100 BPM click train (detune guard) | 99.4 bpm, 17 beats — follows the audio |
| delayed by an eighth note | phase 0.265 vs true 0.250, usable |
| **clicks on the OFF-beat** | phase 0.265 vs true 0.250, usable |
| noise | **refused**, `times == NULL` |
| NULL / 10 samples / snap(NULL) / free(NULL) | all safe |

The off-beat case is the one that makes the phase search load-bearing: the
tempo is real, the grid exists, and only searching finds it.

## A check I deleted

An earlier version re-verified the on-beat/midpoint ratio after the search and
refused when it was ≤ 1. **Mutation testing showed it cannot fail.** Every
input reaching it had already passed `comb_peak`, and I could not construct a
signal that is periodic enough to pass comb yet has no energy peak for the
search to find. So it was removed, with the reason left in the source.

A branch that reads like a safety check but which no known input can falsify is
not protection. The comb gate is the single testable refusal, and mutant M4
proves it is load-bearing.

## Mutants

| Mutant | Caught by | |
|---|---|---|
| M1 phase search discards its own winner | delayed + off-beat cases | ✅ 2 |
| M4 comb gate removed | noise refusal (4 checks) | ✅ 4 |
| M5 continuity check disabled | — | ❌ **survived → deleted** |
| M6 hardcodes 120 BPM | the 100 BPM detune guard | ✅ 1 |
| M7 phase scan reduced to one step | delayed + off-beat cases | ✅ 2 |

M5 surviving is the useful result. It turned an unprovable branch into a
deletion, which is a better outcome than a green gate around dead code.

## On real acquired media

The synthetic cases prove the arithmetic. These are the actual kit
(`~/ytpmv_assets/drum_kit`, kick/snare/hihat) assembled into a real groove:

| file | verdict | grid |
|---|---|---|
| 120 BPM drum loop (8 s) | VALID 120.2 | **16 beats, phase 0.187** — on the kick grid |
| SpongeBob talk-over intro (30 s) | WEAK 184.6 | **refused** |
| smooth AM tone (no transients) | WEAK 120.2 | 20 beats, phase 0.250 — on its energy peaks |

16 beats in 8 seconds at 120 BPM is exactly right, and the talk-over track that
the estimator already disliked is still refused end to end.

## Two defects found in code I wrote earlier this session

**`src/wb_ytpmv_audio.c` vs `src/wbus_ytpmv_audio.c`.** R172's assembler landed
in a second file rather than noticing the first existed. Both are in
`CORE_SRCS`, both link, no symbol collides, and the older R150b module (LUFS,
crossfades, declicker, phoneme bank) is intact and still tested. Nothing was
broken — but two files with near-identical names and different jobs is a trap
for whoever reads it next, so each now states which module it is.

**A double free in the gate**, which surfaced as `Abort trap: 6` in the
"snapping" section. The cause was three sections up: `m` was already freed, and
`free()`ing it again aborted the process. The symptom pointed at the wrong
section entirely.

**One bug in a probe:** the verdict enum is `NONE, WEAK, VALID` and my probe's
label array read `{"NONE","VALID","WEAK"}` — reporting a VALID grid as WEAK and
a WEAK one as VALID, inverting the exact safety decision the check exists for.

## The convergent theme, third cycle running

**Two systems can each be correct and still not compose.** R170 video exported;
R172 audio assembled; neither knew the other existed. R171 and R173 wired them.
Now: a beat estimator that is right, and a beat-time API that is wrong, and
nothing connecting them. Every one of these is the same shape — correct,
complete, and unwired.

**The measurement is the deliverable.** "There are five beat subsystems" was
worth nothing. Running all five on the same 8-second loop is what identified
which one to trust, and the 73-beats-in-8-seconds number is the whole argument
for writing a new one.

## Next

The renderer still places events on a uniform grid from the CSV. The piece now
missing is a **cut scheduler**: given a beat grid and a list of clips, choose
cut points that land on beats, vary shot length so it does not read as a
metronome, and hold a clip across a beat boundary when the material demands it.
That is the difference between "video that plays" and "a YTPMV".

Also unresolved: `wb_ytpmv_detect_beats` is still wrong for anyone who calls it
directly, including `mk_ytpmv.c`. It should either be corrected or made to
delegate to the grid module. Left alone, it remains a trap.
