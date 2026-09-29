# R172 — the audio half: a YTPMV finally has sound

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors. `./build/wb_selftest` → **824 checks, 0 failures**.

---

## The finding

R171 ended with: *"The audio side. 20,028 OGG samples (3,107 pitch-tagged) are
indexed and unconsumed."* Before building the join, I probed whether the pieces
it would be built from actually work.

### The decode path works

`probe_audio` resolves a clip through the library and loads it through the bank:

```
resolved: .../bart_bart_game_0349_midi40.ogg
  series=bart_bart index=349 midi=40
bank_add -> 0   n_samples=1 rate=44100
bank_load_sample -> 0
  frames=107302 dur=0.500 peak=0.947   (rms 0.193, not silent)
bank_select(midi 64) -> 0 ratio=4.0000
```

Real OGG, real audio, real pitch selection. Nothing needed building.

### But the file said `_midi40` and the bank said `midi_note=61`

**This is the "mismatched and partial code point" the goal keeps pointing at.**
`wb_ytpmv_bank_add()` takes `pitch_hz` and derives the note:

```c
s->midi_note = (int)(69.0f + 12.0f * log2f(pitch_hz / 440.0f) + 0.5f);
```

The library is indexed in **MIDI note numbers**; the bank speaks **Hz**. Passing
a note number where a frequency belongs files the sample under the wrong pitch —
40 Hz is note 28, and my probe passed `40`, landing at note 61.

The root cause is worse than the call site: `freq_to_midi()` and `midi_to_freq()`
already exist in `wb_ytpmv.c` and were **declared in no header at all**. Every
consumer re-derived the formula, the two subsystems ended up on different
conventions, and nothing bridged them. That is a partial feature: correct code,
unreachable to its callers.

**Fix:**
- `wb_ytpmv_bank_add_midi()` — adds a sample by note, deriving Hz. The entry
  point a library-tagged caller actually wants.
- `wb_ytpmv_bank_add()` now delegates to it and guards `pitch_hz > 0`
  (`log2f` of a non-positive frequency is undefined).
- `freq_to_midi` / `midi_to_freq` declared in the public header.

After: `_midi40` → `midi=40, pitch_hz=82.4` (was `midi=61, 270.6`).

---

## What shipped

`include/wbus/wbus_ytpmv_audio.h` + `src/wbus_ytpmv_audio.c` (in `CORE_SRCS`).

Every piece needed existed and none were connected: `wb_slib_find()` resolved
clips, `wb_ytpmv_bank_load_sample()` decoded them, `wb_wav_write_pcm16()` wrote
the track, `wb_compositor_export_graph_with_audio()` muxed it. This is the join —
events in, one mixed WAV out.

`wb_yta_build()` per event: resolve (exact pitch preferred) → decode (cached by
path, so a 20k library is not re-decoded per event) → place at `start_sec` →
accumulate with gain → peak-limit the finished mix → write pcm16 WAV.

**Two design decisions worth stating:**

*Pitch is selected, not imposed.* A sample tagged `_midi52` is placed at its
tagged pitch rather than pitch-shifted to the melody note. The tags exist so a
renderer can pick the take that already sounds right — cheaper and better than
stretching everything. When no tagged clip exists, the nearest character sample
is used and the shift is **counted** in `shifted_semitones`. A silent
substitution is worse than a reported one.

*Peak limiting, because clips sum.* Six overlapping clips at 0.9 peak reach 5.4,
which clips to distortion in pcm16. Measured: pre-limit peak **1.603**, on disk
**0.980**. One pass to a 0.98 target — the mix is short, and the alternative is
unusable output.

---

## Two bugs the gate found in my own new code

**1. An unknown character could play a random clip.** The fallback was
`wb_slib_find(..., character, 0, i)` — passing the event index as `nth`. When the
character is absent, `nth` walks into *any* series and returns a clip from a
different character entirely. A renderer that silently plays SpongeBob for a Bart
line is worse than one that drops it. Now `nth` is 0, and the comment says why the
`NULL` result is trustworthy: `wb_slib_find`'s fallback pass relaxes the *pitch*,
never the *character* — verified in `wbus_samplelib.c`, both passes filter on
`series_matches`.

**2. The failure path discarded the reason.** `if (used <= 0) return -1;` skipped
the `*out_stats = st` publish, so a caller receiving `-1` got a zeroed struct.
"No library", "character absent" and "buffer too small" are different problems
and all three looked identical. The gate's "an unknown character is reported as
missing" check is what exposed it: `missing=0, placed=0`.

---

## The gate, and a hole in it I had to close

`test_ytpmv_audio` — **33 checks**, run against the real library, asserting on the
WAV **decoded back** rather than on return codes.

The assertion that matters most is placement. A mixer that ignored `start_sec`
and stacked everything at t=0 would pass every "is it audible" check:

```
window RMS: before=0.00000  at-event=0.30668
```

**Mutation-verified, and the first attempt had a hole:**

| Mutant | Result |
|---|---|
| ignore `start_sec` (stack at t=0) | 3 failures |
| silently drop unknown characters | 1 failure |
| **no limiter** | **0 failures — SURVIVED** |

The limiter mutant survived because **pcm16 is lossy and ffmpeg clamps on read**:
a hard-clipped mix and a limited one both decode back under 1.0, so
`peak <= 1.0 on disk` is true either way. I confirmed this by encoding a
deliberately clipped WAV and reading it back.

The probe that does distinguish them is the *target*, not the bound: a limited
mix lands at 0.98, a clipped one pins at 1.000. Re-asserted, and the mutant now
fails on exactly that check.

**A check that passes on the defect is worse than no check**, because it is
counted as coverage. R171's lesson applied one cycle later.

---

## Verified end to end, by listening to the numbers

`mk_ytpmv_bed` builds a real 4-second bed over an 8-note progression, two
characters, drawing on the library's own pitch tags:

```
rc=0
  events=8 placed=8 exact=7 substituted=1 missing=0
  frames=178605 (4.05s)  pre-limit peak=0.800 rms=0.1363
  pitch substitutions totalled 16 semitones
```

`pcm_s16le, 44100 Hz, mono, 4.05 s`, 357 KB. Per-note RMS across the timeline:

```
t=0.1  0.2654    t=1.6  0.0828
t=0.6  0.0505    t=2.1  0.1195
t=1.1  0.1656    t=2.6  0.0703
               t=3.1  0.1720
               t=3.6  0.0743
```

Eight distinct values — genuinely different clips, not one sample repeated. Seven
of eight landed on their exact tagged pitch, and the one substitution is
**reported** (16 semitones) rather than hidden.

---

## Gate results (R172)

| Gate | Result | | Gate | Result |
|---|---|---|---|---|
| `make` | 0 errors | | `test_compositor` | 291 / 0 |
| `wb_selftest` | 824 / 0 | | `test_ytpmv_composite` | 37 / 0 |
| `test_ytpmv_audio` | **33 / 0 (new)** | | `test_ytpmv_renderer` | 24 / 24 |
| `test_compositor_encode` | 24 / 0 | | `test_ytp_combo` | 19 / 19 |
| `test_samplelib` | 27 / 0 | | `test_captions` / `test_transcript` | 14 / 0, 32 / 0 |
| `test_toolpath` | 18 / 0 | | `test_export_e2e` | `E2E_EXPORT_OK` |
| `test_video` / `_tools` / `_node` | 28 / 10 / 26 | | `test_agent` / `test_cgiexport` | 17 / 0, 6 / 0 |
| | | | `test_voice_polish` / `test_ofx` | 15 / 0, 13 / 0 |

**1458 checks, 0 failures across 19 gates.**

The three probes (`probe_l1`, `probe_l2`, `probe_audio`, `probe_find`) and the
bed builder stay as Makefile targets.

---

## Next target

**Join the two halves.** Video and audio now both work, and nothing runs them
together. `wb_compositor_export_graph_with_audio()` is implemented and has never
been called.

The remaining work is one renderer: read the event list, build the video graph
(R171's path), build the audio track (this cycle's), and mux. Then the event CSV
carries a note column and drives both.

That is a small amount of code over two subsystems that are each already proven,
which makes it a good place to find out whether they actually compose.

Also open: the `eof` latch in `wb_video_node.c` still has no failing test
(R167), and the audio bank decodes one sample at a time with no cache across
*builds* — fine for a 4-second bed, worth measuring on a 3-minute one.
