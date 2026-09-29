# R167 — the compositor video source node: loop was a claim, not a feature

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors. Engine `./build/wb_selftest` → **824 checks, 0 failures**.

---

## The finding

R166 left an uncommitted change in `src/wb_video_node.c` replacing a clamp with
`fmod` — compositor time wraps inside the media instead of holding the last
frame. On its face that is a YTPMV loop feature. Reading the surrounding code
instead of the diff turned up four separate defects, one of which the `fmod`
change itself introduced a half-step toward.

### G1 — `fmod` with no `<math.h>` (latent, PITFALL 26 class)

`src/wb_video_node.c` included `stdlib/string/stdio` and two `wbus` headers, and
called `fmod`. It compiles today only because some header transitively pulls in
`math.h`. Any include reordering breaks it, and the failure mode is an implicit
declaration returning `int` — a wrap that silently computes garbage.
**Fix:** `#include <math.h>`.

### G2 — `eof` was a permanent latch (the real bug)

```c
if (seek_rc < 0) s->eof = 1;      /* set once... */
if (!s->eof) { ...decode... }      /* ...and NEVER cleared */
```

One failed seek blacked the node for every subsequent frame of the timeline. The
frame is still allocated (so the compositor does not tear down), but it is
transparent black forever after.

**This is precisely the failure mode looping is for.** A loop revisits `t = 0`
after every period; a transient seek failure at the wrap point would poison the
entire rest of the render.

**Honest scoping — measured, not assumed.** I probed `wb_video_decoder_seek`
across `t ∈ {-5, -0.001, 0, 1, 2.999, 3, 5, 100, 1e9}`: it returned `0` for
every input, and the node's own clamping means out-of-range values never reach
it. **The latch is currently unreachable.** It is a latent hazard, not a live
bug — recording it as a shipped defect would be wrong.
**Fix anyway:** `s->eof = 0` at the top of each pull, making it per-pull state.
**Status: fixed defensively, not proven by a failing test** (see G5).

### G3 — "loop enabled" was documented but did not exist

`src/wb_ytpmv_composite.c:78` reads:

> `/* We use wb_node_source_video with loop enabled, and transition_preset(0, 0.05) */`

There was no loop flag, no setter, nothing to enable. The comment described an
API that had never been written. Same for `start_in_source`: initialised to
`0.0` at construction and unreachable thereafter, so a clip could not be
trimmed-within-source at all.

**Fix:** `wb_node_source_video_set_loop(node, loop)` and
`wb_node_source_video_set_range(node, start, duration)` in
`src/wb_video_node.c` + `include/wbus/wbus_compositor.h`.
`set_range` rejects negatives and clamps an over-long duration to the media
length, so a caller cannot wrap past real content.

### G4 — the node had no gate at all

`grep -n 'video_node' Makefile` matched exactly one line: the `CORE_SRCS` entry.
No test target referenced it. R165 and R166 both passed while this file carried
an untested behaviour change — the module is on the compositor's hot path for
every YTPMV render.

---

## The gate is load-bearing (PITFALL 16)

A new gate is worthless if it passes against the defect it was written for. The
first version of `tools/test_video_node.c` **passed against the buggy code** —
it compared `t = 1.0` with `t = 1.0 + duration` on the *same* node, and that
node's decoder position had already advanced, so the comparison was vacuous.

Rewritten to pull each time from an independent node, then mutation-tested:

| Source under test | Result | Caught by |
|---|---|---|
| **Fixed** (loop branch honours the flag) | **26 checks, 0 failures** | — |
| **Mutant B** — loop branch disabled (`if (0)`) | **2 failures** | `loop wraps`, `loop is periodic` |
| **Mutant C** — loop always on, flag ignored (`if (1)`) | **1 failure** | `clamped source is stable` |

Both mutants die on exactly the assertion that describes their defect. The gate
has teeth.

Assertions are on **frame content** (mean green channel), not return codes: a
clamp implementation returns the final frame, which differs measurably from
`t = 1.0`. The periodicity check (`t = 1 + 2·duration`) rules out a coincidental
single-shot match.

The gate synthesises its own clip and removes its fixture directory on exit
(PITFALL 18), and discovers ffmpeg via `$WB_FFMPEG` → `$TOOL` → common paths →
`PATH` (PITFALL 26) rather than a hardcoded home path.

---

## Bonus: two pre-existing gates were not hermetic

Making the new gate hermetic exposed the same defect in two older ones. Verified
against pristine `HEAD`, not assumed:

| Gate | Pristine, `/tmp/vidtest` absent | Cause |
|---|---|---|
| `test_video` | **8 failures / 24 checks** | `ensure_test_clip()` ran ffmpeg without `mkdir -p`; the `changing.mp4` block ran *before* it and also lacked `mkdir` |
| `test_video_tools` | **fails** | depended on `/tmp/vidtest/src.mp4` produced by a *different binary* |

Both now self-provision and **assert their fixture landed**, so a fixture
failure is reported as a fixture failure rather than as five confusing
downstream duration/scene-detect failures. Verified twice from a wiped
`/tmp/vidtest`:

```
RUN 1:  test_video 28/0   test_video_tools 10/0   test_video_node 26/0
RUN 2:  test_video 28/0   test_video_tools 10/0   test_video_node 26/0
```

Note the ordering trap: the `changing.mp4` block precedes `ensure_test_clip`, so
fixing only the latter leaves scene-detect failing on a clean machine while
passing on the second run. Both sites needed the `mkdir`.

---

## Gate results (R167)

| Gate | Result |
|---|---|
| `make` | 0 errors |
| `wb_selftest` | 824 / 0 |
| `test_video` | 28 / 0 (was 8 failures from clean) |
| `test_video_tools` | 10 / 0 (was failing from clean) |
| `test_video_node` | **26 / 0 (new)** |
| `test_compositor` | 291 / 0 |
| `test_compositor_pro` | 8 / 8 |
| `test_ytpmv_composite` | 37 / 0 |
| `test_ytpmv_renderer` | 24 / 24 |
| `test_ytp_combo` | 19 / 19 |
| `test_captions` | 14 / 0 |
| `test_transcript` | 32 / 0 |

**1313 checks, 0 failures.**

---

## Next target

**The PITFALL 26 class is not closed — it is counted.** A repo-wide
`grep -rn '"/Users/' src/ tools/ include/ | wc -l` returns **86** hardcoded
user-home paths, including:

- `include/wbus/wbus_video.h:34` — `FFmpeg_BIN`, in a **public header**, so every
  consumer inherits it
- `src/wb_stt_caption.c:33,36` — whisper CLI and model paths
- `src/wb_video.c:35`, `src/wb_import.c:19`, `src/wb_agent.c:27` — the same
  ffmpeg literal re-declared per module
- `src/wb_ffmpeg_filters.c:221-222` — an `access()` probe against the literal

The same literal declared in five places is also a divergence hazard: they can
drift, and one already did (`wbus_video.h` vs `wb_video.c`).

**G5 — one shared resolver.** A single `wb_tool_path("ffmpeg")` in one module,
`$WB_FFMPEG` → `$TOOL` → common paths → `PATH`, with the public header
deferring to it. Then delete the 86 literals, not the 5 ffmpeg ones. Count the
class before and after, as the skill requires — fixing instances is not fixing
the class.

**Also open:** `test_video_node` asserts clamp-stability but cannot exercise the
`eof` latch (G2), because no input makes the seek fail. A negative test needs a
decoder that can be made to fail — a truncated fixture, or an injected seek
stub. Until then G2 is fixed-but-unproven, and the doc says so.
