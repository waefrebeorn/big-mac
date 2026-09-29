# R176 — a cut list, not a phoneme list

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**New gate:** `./build/wb_test_ytpmv_scheduler` → **41 checks, 0 failures**

R174 built a verified beat grid. R175 made the tempo callers receive real
numbers. Neither was *used* at render time: the renderer still takes event
times from a hand-written CSV. This cycle is the connection — and finding the
defect required actually running the producer.

---

## What the producer emits today

`mk_ytpmv` does a full analysis — phoneme detection, pitch tracking, beat
quantization — and then hands the result to ffmpeg as a cut list. Run on a real
120 BPM groove from the acquired `drum_kit`, it reported 25 segments:

```
0.000-0.125   0.008-0.125   0.116-0.125   0.128-0.125   0.238-0.124
0.244-0.124   0.364-0.124   0.378-0.124   0.491-0.125   0.621-0.125
...
2.257-3.256   3.256-7.999
```

**20 of the 24 adjacent pairs overlap**, most by ~110 ms.

My first hypothesis was wrong. I assumed the quantizer had missed the beat
grid, and checked: every one of the 25 lands on a 1/16 subdivision. The
quantizer is working correctly.

The real problem is a category error. Two phonemes that share a beat are two
sounds *inside one shot*, and a cut drawn between them is a cut you cannot
see. A phoneme track says **when there is singing**. It does not say **where to
cut**. Nothing in the repo was making that second decision.

(Secondary, also visible above: two segments run 1.0 s and 4.7 s, covering 72%
of the timeline, while the other 23 phonemes are crammed into the first 3.3 s.)

## `wbus_ytpmv_scheduler`

`wb_sched_build()` walks the verified grid and chooses a shot length per beat:

1. **Cuts land on the grid.** A shot ends at the first beat at or after its
   target length, so alignment and non-overlap fall out of the same operation.
2. **Shots do not overlap.** The measured defect, directly.
3. **Length varies**, deterministically — a constant shot is a flipbook, and a
   random one makes renders incomparable.
4. **A held shot is capped** at `max_shot`. When material outlasts a shot, the
   shot ends before it; the cut still respects the syllable.
5. **No shot is under one frame.** A zero-length shot is a dropped frame.

Given the measured syllable track: **15 shots, 0 overlaps** (was 20 of 24), every
start on-grid to 0.0 ms, full 10.0 s coverage.

## Two defects the mutation testing found in my own code

**The seed was ignored in practice.** Variation was consulted only in the
silence branch. A track with singing in every beat never reaches it, so every
long syllable pinned its shot to exactly `max_shot` — a flipbook, and a
*different seed produced byte-identical cuts*. A new check (different seed must
change the cuts) caught it immediately. The clamp now varies within
`[min_shot, max_shot]`, which still ends before the syllable does.

**Two clamps were unfalsifiable** at the tempos I had fixtures for. The
end-clamp and the frame-floor both survived mutation at 120 BPM. Adding a 200
BPM grid and a piece that ends mid-grid killed the first; a piece ending 10 ms
after a beat (under one frame at 30 fps) killed the second. A guard that only
matters for inputs you never construct is a guard nobody has tested.

## Mutants — 7 of 7 caught

| Mutant | Result |
|---|---|
| M1 no grid snapping | caught (4) |
| M2 shots may overlap — *the original defect* | caught (2) |
| M3 constant shot length (flipbook) | caught (1) |
| M3b seed ignored | caught (1) |
| M5 no frame floor | caught (**hangs** — infinite loop) |
| M6 ignore `total_seconds` | caught (2) |
| M7 no advance guard | caught (2), after the degenerate-config case |

M5 is worth noting: with the frame floor removed the scheduler **does not fail,
it hangs**. A test that only checks outputs would have waited forever.

## The recurring shape, fifth cycle running

R171 pixel format. R172 the audio join. R173 two halves that never met. R174
five beat subsystems, the usable one giving no times. R175 a tempo made of
averages and a flag that did nothing. R176 a producer that emits the wrong kind
of list.

**Every one of these is a correct component that answers a different question
than the one being asked of it.** The grid knows when beats are. The phoneme
tracker knows when singing is. `mk_ytpmv` knew enough to answer "where to cut"
and never asked.

## One process note

The mutant sweep timed out mid-run and **left a mutant in the source** — the
gate then hung, which is exactly what M5 does. I nearly read that hang as a
new defect. Restoring the file was the first thing I checked. The sweep now
runs one mutant per process, so a hang cannot take the run with it.

## Next

The scheduler exists and is tested; nothing calls it yet. The remaining wiring
is `mk_ytpmv` → scheduler → the R173 renderer's event CSV, which would let one
analysis drive both halves of the pipeline. That also retires the ffmpeg-concat
path, which is a second, older renderer that never learned anything from the
first.
