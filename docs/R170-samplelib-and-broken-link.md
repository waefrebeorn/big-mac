# R170 — index the sample library, and unbreak a renderer that could not link

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors. `./build/wb_selftest` → **824 checks, 0 failures**.

---

## The finding, in two parts

R169 closed the path half of the sample library and named the other half: the
library's *contents* were compiled into the renderers. `wb_ytpmv_render.c`
carried a four-entry table (`brian_09s.mov`, `monkey_woo_1s.mov`,
`ted_pizza_61s.mov`, `bottle_explosion_53s.mp4`).

Measuring the library before designing against it:

| Tree | Files | With a `_midiNN` pitch tag |
|---|---|---|
| `samples_video` | 937 | 562 |
| `samples_audio` | 20,028 | 3,107 |
| `greenscreen` | 318 | — |

**The four hardcoded names were 0.4% of the video library**, and the filenames
already encode everything a renderer needs:

```
misc_spongebob_<title>_0000_midi52.mp4     series, title, chunk index, pitch
bart_bart_game_0000_midi35.ogg
Band_Geeks_chunk_004_0001.ogg             (no pitch tag)
```

So this is a queryable index, not a manifest to maintain.

## The bug that was hiding behind it

`wb_ytpmv_render` **did not link.** Not because of anything in this cycle —
verified failing identically on pristine `HEAD`:

```
clang: error: cannot specify -o when generating multiple output files
make: *** [build/wb_ytpmv_render] Error 1
```

The renderer has been unbuildable, so the C compositor path that was supposed to
replace the Python ffmpeg pipeline was never running. The binary in `build/` was
dated **Sep 14** — two weeks stale, and every "the C renderer gives yellow mush"
observation since was made against a Python render instead.

**Cause** (PITFALL 2's cousin, one level up). Any target whose recipe compiles
a `.c` straight into `$@` rather than through its `.o` makes `-MMD` write
`build/<name>.d` instead of `build/<dir>/<name>.o.d`. That file declares
`build/<name>: source.c header1.h header2.h ...`. The Makefile's
`-include $(shell find build -name '*.d')` reads it, make appends the source and
every header to `$^`, and the link gets 70 non-object inputs. There were **89**
such stray files in `build/`.

It is a *permanent* silent break: the `.d` is never regenerated, so rebuilding
the objects does not clear it, and nothing in the build output points at the
cause — the error names a clang behaviour, not a Makefile.

**Fix:** `-include $(shell find build -mindepth 2 -name '*.d')` — object-level
deps only. `build/*.d` describes binaries, not objects, and never belonged in a
dependency include.

`make -n` showed the *correct* command throughout. Only running it revealed the
difference, because `-n` does not rebuild the `.o` and so never re-expands `$^`
with the poisoned list.

---

## What shipped

**`include/wbus/wbus_samplelib.h` + `src/wb_samplelib.c`** (in `CORE_SRCS`).
One `readdir` per tree, cached; answers:

- `wb_slib_find(kind, character, midi_note, nth)` — a clip for a character, at a
  pitch if one is requested, with `nth` walking that character's clips
- `wb_slib_count_for(kind, character, midi_note)` — how many exist, so a caller
  can report "3 clips at note 52" instead of silently getting one
- `wb_slib_series(kind, ...)` — the distinct characters, for a UI or picker

**`wb_ytpmv_render.c`** now asks the library instead of consulting a table, and
records the resolved path and pitch per event so consecutive events on one
character do not all show the same frame.

### The data corrected the design

The first parser took the **first** underscore token as the series. On the real
library that files all 888 `misc_*` clips under one bucket named `misc` — which
is not a character anyone can request, and collapses SpongeBob, Family Guy and
Simpsons together. The series is the first *two* tokens, so the library now
exposes `misc_spongebob` (765), `rick_morty` (49), `misc_family` (84),
`misc_simpsons` (39). Matching stays a substring test, so `"spongebob"` and
`"rick"` both resolve.

The gate asserts this directly: a series list of one, or any series named
`misc`/`audio`/`clips`/`video`, fails.

### Two deliberate non-guarantees

**A missing pitch falls back rather than returning NULL.** 375 of 937 clips
carry no pitch tag at all, and a render must not drop a frame because the
library lacks that exact note. The fallback clip is not mislabelled — the gate
asserts `midi != requested` for the fallback.

**The parser is not a grammar.** Library filenames are human-authored and
inconsistent. It takes what is reliably there (trailing index, optional
`_midiNN`) and keeps the rest verbatim, rather than rejecting names it does not
recognise.

---

## Gate results (R170)

`test_samplelib` — **27 checks, 0 failures, 0 skipped** against the real library
(937 video, 8,192 audio entries indexed). Mutation-verified: a pitch-ignoring
`find()` fails `find() by pitch returns a clip actually carrying that pitch`.

With no library present the same gate runs its safety assertions and *skips* the
library-dependent ones by name. A gate that fails because someone has not
downloaded 900 videos is a download check, not a gate (PITFALL 18).

| Gate | Result |
|---|---|
| `make` | 0 errors |
| `wb_selftest` | 824 / 0 |
| `test_samplelib` | **27 / 0 (new)** |
| `test_toolpath` | 18 / 0 |
| `test_compositor` | 291 / 0 |
| `test_video` / `_tools` / `_node` | 28 / 10 / 26 |
| `test_ytpmv_composite` | 37 / 0 |
| `test_ytpmv_renderer` | 24 / 24 |
| `test_ytp_combo` | 19 / 19 |
| `test_captions` / `test_transcript` | 14 / 0, 32 / 0 |
| `test_export_e2e` | `E2E_EXPORT_OK` |
| `test_agent` / `test_cgiexport` | 17 / 0, 6 / 0 |
| `test_voice_polish` / `test_ofx` | 15 / 0, 13 / 0 |

**1401 checks, 0 failures across 17 gates.**

### The renderer now actually runs

```
$ ./build/wb_ytpmv_render /tmp/out.mp4 --events ev.csv --duration 1.5
  3 events loaded
  sample library: 937 video clips indexed
$ ffprobe … → h264,480,480,45      # 385 KB, real MP4
```

Frame means differ across the timeline (1498.7 at t=0.1, 2073.8 at t=1.3), so
different clips are genuinely appearing — the library is driving the render.

**But the frames are not yet viewable.** A sampled frame is a noisy
pixel-grid with a vertical seam down the centre: not black, not recognisable
content. So the C compositor path builds, resolves real clips and produces a
real file, and its *pixel output* is still wrong. That is the next target, and
it is now reachable for the first time.

---

## Next target

**The compositor's pixel output.** The centre seam plus a uniform noise field
says the frames reaching the encoder are not what the node graph produced.
Candidate causes, in the order worth testing:

1. `wb_node_source_video` converts decoder RGBA → `wb_px` by dividing by 255 —
   verify against what `wb_video_decoder_decode_frame` actually writes (it may
   already be float, in which case every value is crushed to ~0).
2. The Metal path is active (`GPU (Metal) active` on HD 5000) while frames are
   CPU-authoritative (`wb_frame_set_gpu: flag refused`). A split between what
   the graph renders and what the encoder reads would produce exactly this.
3. The `-f image2pipe` RGBA contract between renderer and ffmpeg: width, stride
   and channel order.

Test each by probing one layer at a time — decode a known clip, render one
frame through the graph, dump it as PNG, and compare against the decoder's own
output for the same timestamp. That isolates the layer without guessing.

Also still open: `test_video_node` cannot exercise the `eof` latch (R167), and
the audio side of the library (20,028 samples, 3,107 tagged) is indexed but not
yet consumed by a renderer.
