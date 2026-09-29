# R180 — one WAV reader, and two mutants that were not mutants

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**New gate:** `./build/wb_test_wav_loader` → **25 checks, 0 failures**
**Full suite:** 26 gates, all green

R179 fixed a WAV reader by hand. This cycle asks the better question: how many
WAV readers are there, and does the fix remove the class or just the instance?

---

## Seven readers, none exported

`wb_wav.c` has had a correct reader — `wb_wav_read_pcm16` — for the life of the
repo. It was **declared in no header.** So every tool that needed a WAV wrote
its own:

| file | verdict on the R179 defect |
|---|---|
| `mk_ytpmv.c` (R179) | **`uint32_t` read with a 2-byte `fread` — the bug** |
| `wb_wav.c` | safe (`uint16_t bits = 0`, and `bits` is unused anyway) |
| `mk_ytpmv_ffmpeg.c` | safe |
| `mk_ytpmv_bigmac.c` | safe |
| `test_vowels.c` | safe |
| `wb_sample_slice.c` | safe |
| `wb_beat_probe.c`, `wb_sentence_mix.c`, `wb_ytpmv_engine.c` | safe |

So the defect was **unique to `mk_ytpmv`**. That is worth knowing — but the
reason it existed is not the arithmetic. It is that a correct reader existed
and could not be reached.

**The fix is not repairing that parser.** `wb_wav_read_pcm16` is now declared
in `wbus.h`, and `mk_ytpmv`'s `read_wav` is a thin wrapper that delegates and
downmixes to mono. Six hand-rolled parsers remain; they are correct but
duplicated, and each is a place the next person edits instead of the library.

## The gate

25 checks, all self-provisioning. The refusal cases are the load-bearing half
— a loader that returns 0 frames for a bad file is the R179 failure with the
arithmetic removed.

- real mono WAV: **exact** frame count, audible RMS 0.2828, first sample round-trips
- stereo: accepted, both channels decode, frame count is per-channel
- random bytes: **refused**, rc=-1, 0 frames
- header-only and empty files: refused
- **a valid `fmt ` chunk and no `data` chunk: refused, non-NULL buffer not handed back**
- NULL path / NULL out / missing file: refused

Verified on the real tool as well: `mk_ytpmv` reads mono and stereo at 352,800
frames, detects 120.2 bpm on both, and refuses random bytes cleanly.

## Three of five mutants caught — and two of them were my fault

| mutant | result |
|---|---|
| M1 drop the validity guard | **caught** (2) — after I added the `fmt`-without-`data` case |
| M2 halve the output buffer | **survived** |
| M3 never set `found_data` | **caught** (8) |
| M4 always report mono | **caught** (2) |
| M5 drop the WAVE check | **survived** |

**M2 as first written was not a mutant.** I replaced a *comment* with a
different comment. Its "survival" measured nothing. Corrected to a real
mutation — `malloc(n_samples / 2)` while the fill loop still writes
`n_samples` — it still survives, and that is a genuine gap: **the gate checks
decoded values, never buffer size**, so it cannot see a heap overflow. It needs
an ASan or a length assertion.

**M5 is an equivalent mutant.** Dropping the `RIFF` check is redundant — the
`WAVE` check two lines later rejects the same files. My first version of M5
removed the *RIFF* check; removing the *WAVE* check instead should have been
falsifiable but is caught by the `fmt`/`data` guard downstream.

**The first mutant set was invalid for a third reason.** It began with "make
`bits` a `uint32_t`" — but `bits` is explicitly `(void)`-cast and
`n_samples = data_bytes / 2` is a constant, so the mutation changed nothing
observable. All three survived because none of them was a mutation.

That is the same lesson as R174 and R177: **an equivalent mutant surviving
tells you about the mutant, not the gate.** But M2 surviving after being
corrected *is* about the gate, and I am recording it as an open gap rather than
rounding the number up.

## The theme, ninth cycle running

R171 pixel format. R172 audio join. R173 two halves. R174 five beat
subsystems. R175 a tempo made of averages. R176 wrong kind of list. R177 six
stack overflows. R178 two renderers. R179 a freed pointer, and a 2-byte read
into a 4-byte slot. R180 seven readers where one would do.

**The class is duplication, and duplication hides in the gaps between
components.** `wb_wav_read_pcm16` was correct, tested by name, and used by
nobody — because it was not in a header. Six other parsers were written
instead, and one of them was wrong. The bug did not live in a file; it lived in
the fact that a function existed without a declaration.

**Known open gaps, named rather than hidden:**
- `test_wav_loader` cannot detect a buffer-size error (M2). Needs ASan.
- Six duplicate WAV parsers remain in `tools/`. Correct today, divergent
  tomorrow.
- The ffmpeg-concat path in `mk_ytpmv` still runs alongside the good one.
