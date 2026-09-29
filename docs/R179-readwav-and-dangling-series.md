# R179 — a reader that got zero frames, and a name that was freed stack

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**Gate:** `./build/wb_test_ytpmv_emit` → **20 checks, 0 failures** (2 new)
**Full suite:** 25 gates, all green

R178 connected the analysis to the renderer. This cycle began by checking a
claim I had made in that document — and found the claim was wrong.

---

## First: a correction

R178 said the rendered audio was "continuous rather than percussive" because
"the clips are sustaining samples rather than one-shots," and named that as a
limitation worth fixing. **It was wrong.**

The measurement that seemed to support it was the mistake: the "gaps" I probed
(t=0.43, 0.94, 1.44 …) were all *inside* shots, not between them. Probed
properly, with 0.3 s clips separated by 0.5 s of silence:

```
inside a clip  (t=0.15, 0.95):  rms 0.02236, 0.02210
inside a gap   (t=0.65, 1.45):  rms 0.00000, 0.00000
```

The assembler clamps each clip to `ev->dur_sec`, so audio stops *exactly* at
the cut. The continuity was just consecutive shots butting together, which is
what a cut list does. The R178 doc and INDEX entry are corrected.

So the "one-shot selection" I proposed as next work was addressing a defect
that did not exist. The clamp was never the problem.

## What the cycle actually found: three real bugs

### 1. `read_wav` read 0 frames from a valid WAV

`mk_ytpmv` suddenly reported `Audio: 0 frames` on a 705 KB, 705,600-byte,
16-bit PCM file that ffmpeg and the beatmap probe both read fine.

```c
uint32_t rate, bits_per_sample;
...
fread(&bits_per_sample, 2, 1, f);   /* writes 2 bytes into 4 */
bits = bits_per_sample;
```

The upper two bytes of `bits_per_sample` were never initialised. Observed
`bits = 0x33150010` — the low half is the correct 16, the high half is stack
garbage — so

```c
n_samples = data_size / (bits / 8) / channels;   /* 705600 / 107063786 = 0 */
```

**The bug is luck-dependent.** It only bites when the stack garbage is
nonzero, which is why the identical command worked earlier in the session and
stopped working after an unrelated edit changed what the stack held. It
reported no error, because `data_size` was fine and only the divisor was
wrong.

Fixed: exact-width reads, every `fread` return checked, `format` validated as
PCM, `bits != 16` rejected explicitly.

### 2. A dangling pointer wrote 6 rows of freed stack

`--series a,b,c` produced a CSV with 6 of 11 rows carrying
`b"\xb0\xcaY\xe0\xfe\x7f"` where a character name belonged:

```c
const char *series[MAX_SERIES];
{
    char buf[256];                          /* <-- dies at the closing brace */
    ... series[n_series++] = tok;           /* pointers INTO buf */
}
/* series[] now points at a returned frame */
```

The renderer counted those as *missing* — 6 of 11 events gone, with a garbage
filename as the only clue. A dangling pointer here is silent: the pointers
still read, they just read freed stack. `buf` now lives as long as `series`.

### 3. An unknown series vanished silently

`--series spongebob,rick_morty,misc_family` gave **5 of 11 events missing** with
nothing but a count in the renderer's summary. The audio library is SpongeBob
source material, so its series are filenames like `bart` and `Band_Geeks` —
there is no `rick_morty` *audio* at all, whatever the video library has.

The emitter now verifies every requested character against the audio library
and **reports** the ones that do not exist, before writing anything:

```
[mk_ytpmv] series 'rick_morty' has NO audio samples
[mk_ytpmv] using 2 of the requested characters
[mk_ytpmv] Wrote 11 cuts (shortest 0.499s, longest 0.998s)
[mk_ytpmv]   2 characters, rotating by bar
```

Result: **11/11 placed, 0 missing**, across two characters.

## Multi-character rendering

`--series` now takes a comma-separated list and rotates **by bar** rather than
by cut, so consecutive cuts inside a beat stay on one character and a phrase
sounds like a voice rather than a chord. The rotation is deterministic: same
input, same CSV.

## The gate

Two checks added to `test_ytpmv_emit`, both about the seam:

- **no row has an empty character** — the dangling-pointer signature
- **every character resolves in the audio library** — the silent-drop signature

Both are properties of the *written file*, verified by re-reading it, which is
the only place either bug was visible.

## The theme, eighth cycle running

R171 pixel format. R172 audio join. R173 two halves. R174 five beat
subsystems. R175 a tempo made of averages. R176 wrong kind of list. R177 six
stack overflows. R178 two renderers. R179 a freed pointer and a divided-by-junk.

**The common shape is a value that is right in type and wrong in extent.**
`wb_px` 16 bytes written as 4. A block array used for a track. Onset
intervals averaged into a tempo. Now: 2 bytes read into a 4-byte slot, and
pointers into a frame that has returned. None of these is a logic error, and
none is visible to a compiler.

**And my own claim was the first thing to be wrong this cycle.** The R178
"limitation" I proposed to fix was a measurement artefact. Correcting a
documented claim is worth as much as fixing code — the next reader inherits
it either way.
