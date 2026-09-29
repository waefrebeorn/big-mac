# R173 — the join: one CSV drives video and audio

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors. `./build/wb_test_ytpmv_join` → **16 checks, 0 failures**
**Full suite:** 20 gates, all green

R170 made the video real. R171 fixed the pixel format. R172 gave it sound.
Each was a separate subsystem that knew nothing about the others. This is the
renderer that runs both from a single event CSV and muxes them.

---

## What was already there

The join was missing, but no *piece* of it was missing. That is the shape this
codebase keeps having: correct, complete, and unwired.

| Piece | Location | State before |
|---|---|---|
| event CSV parser | `tools/wb_ytpmv_render.c` | worked, 4 columns |
| video graph build | same | worked since R170 |
| audio assembly | `wb_yta_build` (R172) | worked, never called |
| WAV write | `wb_wav_write_pcm16` | worked |
| **mux** | `wb_compositor_export_graph_with_audio` | **implemented, never called** |

The last row is the whole of R173. Everything else was plumbing.

## The interface

The event CSV gained two optional columns:

```
# start,dur,character,effect,note,gain
0.00,0.40,bart,normal,45,0.9
0.40,0.40,spongebob,normal,48,0.9
0.80,0.40,bart,normal,52,0.8
1.20,0.40,spongebob,glitch,55,0.8
```

A 4-column CSV still works — note defaults to "any pitch", gain to 1.0. There is
no second file to keep in sync with the first, which is the point: one timeline,
one description of it.

`--no-audio` renders video only, for a quick look at the cut.

## Two mismatches found while wiring

**The `Done!` line lied.** The first version printed `(with audio)` based on
whether a track had been *built*, not whether the mux had *succeeded*. When the
mux fails and the code falls back to video-only, the file is silent and the log
says otherwise. Now a separate `muxed` flag reports what the delivered file
actually is.

**The video half ignored the note column.** Clip selection used the previous
event's pitch — a carry-over from when events were ordered by pitch rather than
by time. With a real melody that picked the wrong clip for every event after the
first. It now reads the event's own `want_midi`.

## The gate is the render

There is no unit under test here. The question "do these two subsystems
compose?" is only answerable by running both and probing the file, so the gate
renders and then asks `ffprobe` what came out:

- a full render has **both** a video and an audio stream
- the audio is **not silent after the mux** (rms read from the muxed file)
- `--no-audio` produces a video with **no** audio stream
- a 4-column CSV still produces audio
- the output is a real MP4 (`ftyp` at offset 4)

Every render writes its **own** output file. An earlier version reused one path
for all three, which makes each assertion depend on every check before it.

## The bug that ate an hour

The gate reported `rms = 0.000000` on a file that plainly had audio. Reading the
file by hand gave 0.170743. Same file, same command, same moment.

The cause:

```c
snprintf(cmd, sizeof cmd,
         "%s -v error -i \"%s\" ... "
         "| awk '... END{if(n)printf \"%.6f\", sqrt(s/n); ...}'",
         wb_tool_path("ffmpeg"), path);
```

`cmd` is a **printf format string**. The `%.6f` belongs to *awk*, but `snprintf`
sees it first, consumes a vararg that does not exist, and substitutes garbage —
`printf "0.000000"` — into the command it hands the shell. awk dutifully
printed the literal text `0.000000`, and the gate concluded the audio was silent.

It is the R169 bug class exactly: correct C, correct shell, correct awk, wrong
language boundary. The fix is `%%.6f`. It is invisible in review because nothing
about the line is *syntactically* wrong.

**This is now the third time a format-string defect has cost real time in this
repo** (R169 twice, R173 once). The rule that follows: any string that is passed
to `printf`-family and also contains a *second* language's `%` escapes must be
escaped at the first level. A shell pipeline carrying awk, sed, or a Python regex
is a format string.

## Mutants

| Mutant | Caught by |
|---|---|
| gate re-introduces `%.6f` | "the muxed audio is not silent" |
| renderer ignores `--no-audio` | "--no-audio output has NO audio stream" |
| renderer never calls the muxer | "the output has an AUDIO stream" + the 4-column check |

Two of three fail on the *specific* assertion for the defect, and the third is
caught twice — the audio-missing signal is not a single point of failure.

## Verified output

A 5-event CSV at 480x480/30fps renders to h264 + aac, 2.25 s, 117 KB, with five
distinct RMS values across the timeline (0.296, 0.093, 0.122, 0.274, 0.043) —
different clips per event, not one sample repeated. The audio rms survives the
mux at 0.17074.
