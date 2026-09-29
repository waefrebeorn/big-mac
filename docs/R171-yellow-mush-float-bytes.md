# R171 — the "yellow mush": wb_px is 16 bytes and the exporter wrote it as 4

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors. `./build/wb_selftest` → **824 checks, 0 failures**.

---

## The finding

R170 ended with: *"The frames are still not viewable — a noisy pixel grid with a
vertical seam."* It named three candidate layers and said to probe them one at a
time rather than guess. That is what this cycle did.

### Layer 1 — the decoder: correct

`probe_l1` decodes one frame straight from `wb_video_decoder` and dumps a PPM.

```
duration=1.160   seek(0.300)=0   decode=0  out_w=160 out_h=120
ch0 mean=125.6 min=0 max=255     ch3 mean=255.0 min=255 max=255
```

Full 0–255 range, alpha opaque. The PPM, viewed: a clean, recognisable
**Family Guy** frame — Peter Griffin between two women at a party, Disney+ logo
top-right. The decoder and ffmpeg are fine.

### Layer 2 — the source node: correct

`probe_l2` pulls the same frame through `wb_node_source_video`.

```
ch0 mean=0.4924  ch1 mean=0.4105  ch2 mean=0.4251  ch3 mean=1.0000
```

`0.4924 × 255 = 125.6` — identical to layer 1 to four significant figures. The
uint8→float conversion is right, and **candidate 1 (a `/255` applied to data
already in float) is ruled out**: `wb_video_decoder_decode_frame` writes
`AV_PIX_FMT_RGBA` bytes, so the division belongs.

### Layer 3 — the exporter: the bug

Two candidates narrowed it: Metal active while frames stay CPU-authoritative,
or the raw-RGBA contract into ffmpeg. The second is it, and it is not subtle in
hindsight.

`wb_compositor_encode.c:384`:

```c
size_t frame_bytes = (size_t)w * h * 4;
size_t written = fwrite(f->px, 1, frame_bytes, pipe);
```

`wb_px` is `typedef struct { float r, g, b, a; }` — **16 bytes per pixel**.
`f->px` is a `wb_px*`, not a byte buffer. The stream is declared
`-pix_fmt rgba`, which is 4 bytes per pixel.

| | bytes |
|---|---|
| ffmpeg expects (480×480, 45 frames) | 41,472,000 |
| the code writes | 165,888,000 |
| | **4× too much** |

ffmpeg does not error on a short frame — it consumes 4 bytes per pixel and
treats the surplus as more frames. So each real pixel's **float bit pattern
became four pixels**:

```
0.4924f as bytes = da 1b fc 3e  ->  R218 G27 B252  = magenta
1.0f   as bytes = 00 00 80 3f  ->  R0   G0   B128  = blue
```

That is the whole "yellow mush": not a colour-space bug, not a decode bug, not
Metal — float bytes reinterpreted as pixels. It also explains the *seam*: at
exactly 4× the data, the last quarter of each intended frame boundary lands
mid-pixel, so the visual repeat interval divides oddly.

The compiler cannot see this. Both sides are pointer-sized, and
`w*h*4` is arithmetically valid C. It is a **unit mismatch** — the only kind
the type system does not catch.

---

## The fix

Convert per pixel, with saturation:

```c
float v = ch[c];
if (!(v >= 0.0f)) v = 0.0f;      /* also catches NaN */
if (v > 1.0f) v = 1.0f;
row[p * 4 + c] = (unsigned char)(v * 255.0f + 0.5f);
```

`!(v >= 0.0f)` rather than `v < 0.0f` so NaN takes the low branch — a NaN
channel otherwise converts to an undefined byte. Rounding (`+0.5`) rather than
truncating, so 0.5 → 128 and not 127. Saturation because additive blends can
overshoot 1.0, and an unclamped float wraps to garbage on conversion.

`grep -rn 'fwrite(.*->px'` across `src/ tools/ tests/` returns nothing else —
this was the only raw frame write.

---

## Verified end to end, not by assertion

```
$ ./build/wb_ytpmv_render /tmp/out2.mp4 --events ev.csv --duration 1.5
  3 events loaded
  sample library: 937 video clips indexed
$ ffprobe → h264,480,480,45
```

Extracted frame at t=0.7, viewed: a clean **SpongeBob SquarePants** "Boating
School" title card — legible yellow text with black outline over the bamboo
background. That is a real clip from the real library, correctly cut.

Frame means still differ across the timeline (943.8 at t=0.1, 1255.4 at t=1.3),
so the library is driving the render. The PNG grew from **20 KB (noise) to
243 KB (picture)** — the cheapest possible signal that pixels are real again.

---

## The gate, and a correction to it

`test_compositor_encode` — 24 checks.

**My first version was not load-bearing.** It tested the *converter function*,
so it passed even when the exporter was reverted to `fwrite(f->px, …)` — the
actual regression. Testing a helper proves the helper works, not that anyone
calls it. Reverted, it still reported 17/0.

Rewritten to drive `wb_compositor_export_graph` for real on a solid red source,
then **decode the result back and assert the channel**:

| Source under test | Decoded first pixel | Result |
|---|---|---|
| **Fixed** | `R253 G0 B0` | **24 checks, 0 failures** |
| **Mutant** — raw `fwrite` | `R7 G8 B71` | **2 failures** |

A red source arriving as blue-grey is exactly the float-bitstream signature, and
no file-size heuristic would have caught it.

**And the gate had its own bug, found by the gate.** It read the decoded pixel
into a `char` buffer, so 253 arrived as `-3` and a correct red frame failed.
`unsigned char`, with a comment, because the failure mode is a correct render
reporting as broken — the most expensive kind of test bug.

---

## Three things this cycle is evidence for

1. **Probing layer by layer beats reasoning about layers.** Both "obvious"
   candidates from R170 were wrong; the answer was a third thing in a function
   that had never been in question. Each probe cost one compile and printed
   numbers that either matched or didn't.

2. **A stale binary invalidates the history.** R170 established that
   `wb_ytpmv_render` had not linked since Sep 14. Every prior claim about "the C
   renderer's output" was about a different binary. This cycle could not have
   found the `fwrite` bug any earlier, because the code had not run.

3. **Unit mismatches are invisible to the compiler and to review.** `fwrite` of
   a struct array into a byte stream reads as ordinary code. The only thing that
   catches it is an assertion about the bytes on the other end.

---

## Gate results (R171)

| Gate | Result | | Gate | Result |
|---|---|---|---|---|
| `make` | 0 errors | | `test_ytpmv_renderer` | 24 / 24 |
| `wb_selftest` | 824 / 0 | | `test_ytp_combo` | 19 / 19 |
| `test_compositor_encode` | **24 / 0 (new)** | | `test_captions` | 14 / 0 |
| `test_samplelib` | 27 / 0 | | `test_transcript` | 32 / 0 |
| `test_toolpath` | 18 / 0 | | `test_export_e2e` | `E2E_EXPORT_OK` |
| `test_video` / `_tools` / `_node` | 28 / 10 / 26 | | `test_agent` | 17 / 0 |
| `test_compositor` | 291 / 0 | | `test_cgiexport` | 6 / 0 |
| `test_ytpmv_composite` | 37 / 0 | | `test_voice_polish` / `test_ofx` | 15 / 0, 13 / 0 |

**1425 checks, 0 failures across 18 gates.**

The two layer probes (`probe_l1`, `probe_l2`) stay in the tree as targets: they
are how the next person confirms a pixel regression is in the decoder, the node,
or the exporter, without re-deriving it.

---

## Next target

**The audio side.** The library indexes 20,028 audio samples (3,107 pitch-tagged)
and no renderer consumes them. A YTPMV is half sound: the engine, the MIDI
loader, the pitch-shift and formant path all exist and are gated, but nothing
joins them to the sample library the way `wb_slib_find` now joins video.

Concretely: the same `wb_slib_find(WB_SLIB_AUDIO, character, midi_note, nth)`
signature already works for OGG. What is missing is the assembly step —
load the clip's audio, place it at the event's musical moment, mix under the
track, and hand the result to `wb_compositor_export_graph_with_audio`, which
exists and is unwired.

That is the remaining half of "make a YTPMV", and the video half now genuinely
renders.
