# R178 — one analysis, one renderer

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**New gate:** `./build/wb_test_ytpmv_emit` → **18 checks, 0 failures**

R170–R177 each built or fixed a piece. This is the first cycle that connects
them: `mk_ytpmv`'s analysis now reaches the renderer that knows how to turn
pixels into video correctly.

---

## What was disconnected

`mk_ytpmv` did a complete analysis — phoneme detection, pitch tracking, beat
quantization — printed it all to stderr, and then **threw it away**, cutting
video with its own ffmpeg-concat path.

Two renderers existed. One (`wb_ytpmv_render`) had the correct pixel format
since R171, correct audio since R173, and a scheduler since R176. The other
was older, cut with ffmpeg `select`/`concat`, and had never learned anything
from the first — including the fact that its phoneme cut list had **20 of 24
adjacent segments overlapping**.

## The join

`mk_ytpmv --emit-events PATH` writes what the analysis found, in the format
`wb_ytpmv_render` already reads:

```
# start,dur,character,effect,note,gain
# 11 cuts from 25 phonemes; grid USABLE at 120.2 bpm
0.187,0.499,spongebob,normal,0,0.90
0.686,0.499,spongebob,normal,0,0.90
1.186,0.499,spongebob,normal,0,0.90
1.685,0.499,spongebob,normal,56,0.90
...
```

Cuts come from the R176 scheduler, not the raw phoneme times — that is what
removes the overlap. The pitch is the syllable's, so the renderer resolves a
clip at the pitch the analysis actually *heard*. `--series NAME` picks the
character.

The header records whether the grid was **verified** or merely assumed, so a
reader is never left wondering whether the pulse was real.

## Verified end to end, on the acquired kit

```
$ wb_mk_ytpmv drums120.wav clip.mp4 out.mp4 --auto-bpm --emit-events events.csv
[mk_ytpmv] Auto-BPM: detected 120.2 (was 120)
[mk_ytpmv] Detected 25 phonemes
[mk_ytpmv] Grid: 120.2 bpm, 16 beats, phase 0.187 (VALID)
[mk_ytpmv] Wrote 11 cuts to events.csv (shortest 0.499s, longest 0.998s)
[mk_ytpmv]   3 on downbeats, 8 on subdivisions, grid usable

$ wb_ytpmv_render joined.mp4 --events events.csv --duration 8.0
  11/11 placed, 3 exact pitch, 8 substituted, 0 missing
Done! joined.mp4 (with audio)

$ ffprobe joined.mp4
h264,video
aac,audio          336 KB
```

A source WAV and a source MP4 go in; a playable h264+aac file with music comes
out. That is the first time one command pair has produced a finished piece from
acquired material using the verified beat grid.

## The gate tests the seam, not the parts

`test_ytpmv_emit` deliberately does **not** re-test the scheduler (R176) or the
renderer (R173). What only it can check is the join:

- every cut reaches the written file
- every row has the 6 columns the renderer parses, no non-finite numbers
- **no overlapping cuts, verified on the file** — not on the in-memory result
  the scheduler returned, which is what the R176 gate already checks
- every start lands on a verified beat (worst 0.0 ms)
- the header says USABLE when it was, and **UNUSABLE when the grid was
  refused** — an honest file, not a silently assumed pulse

The writer format is duplicated in the gate on purpose. If the two ever drift,
the round-trip check fails — which is the point. A format only one side
believes in is not a format.

## One honest detail

The first three cuts carry `note=0`, which the CSV contract defines as "any
pitch". That is because real phoneme detection reports the first syllable
*after* the first beat, so no syllable is active at 0.187 s. The scheduler's
answer is correct for its input; the input is a detection boundary, not a
silence. The rendered audio is correspondingly continuous rather than
percussive (RMS 0.021–0.025 across the timeline) — which is what a YTPMV bed
sounds like, and is not a defect, but it is a limitation worth naming: the cut
list knows the beat, and the *clips* are sustaining samples rather than
one-shots.

## The theme, seventh cycle running

R171 pixel format. R172 audio join. R173 two halves. R174 five beat subsystems.
R175 a tempo made of averages. R176 a producer emitting the wrong kind of list.
R177 six stack overflows. R178 a producer and a renderer that never met.

Every one of these is the same thing: **a component that answers a different
question than the one being asked of it.** The grid knows when beats are. The
phoneme tracker knows when singing is. `mk_ytpmv` knew enough to answer "where
to cut" and asked nobody. `wb_ytpmv_render` knew how to render and was handed
nothing to render.

Eight cycles of building correct pieces, and the joins between them are where
all the defects lived.
