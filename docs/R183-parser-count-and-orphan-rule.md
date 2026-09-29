# R183 — the count was wrong, and a recipe with no target

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**Full suite:** 26 gates, all green

R182 retired one WAV parser and named five more. This cycle: take the next
three, and correct the count, which was wrong.

---

## I was wrong about the number

R180 said six duplicate parsers. **There are eleven files with a RIFF
parser.** My regex matched declared types rather than checking use, and I
conflated `src/` with `tools/`.

The count was wrong. **The safety verdict was right.** I checked the two files
with the R179 defect shape — `data_size / (bits / 8)`:

```c
int channels = 1, sample_rate = 44100, bits = 16;   /* mk_ytpmv_ffmpeg.c */
int channels = 1, sample_rate = 44100, bits = 16;   /* mk_smb_ytpmv.c   */
```

Zero-initialised and correctly typed. Neither has R179's defect. R180's
conclusion holds; its arithmetic did not.

## The real cause was never the parser

`wb_beat_probe` already linked core objects. `wb_sample_slice` (R182) linked
nothing. `wb_bpm_detect` and `wb_sentence_mix` compiled one `.c` with no
include path.

```make
build/wb_bpm_detect: tools/wb_bpm_detect.c
	$(CC) $(CFLAGS) -o $@ $< -lm
```

A tool that cannot reach the library has to carry its own parser. **The parser
is a symptom. The build rule is the disease.** All three now compile an object
and link `$(CORE_OBJS)`.

## A recipe with no target, in the Makefile, for years

`wb_sentence_mix` still failed after its rule was correctly rewritten. The
error:

```
Undefined symbols for architecture x86_64:
  "_wb_wav_read_mono", referenced from:
      _main in wb_sentence_mix.o
```

But `nm build/src/wb_wav.o` exports `_wb_wav_read_mono` cleanly, and the
Makefile rule on disk said `$(CORE_OBJS)`. The link line in the output did
not match the Makefile I had just verified.

The Makefile carried a recipe whose target line had been lost:

```make
# ---- R154 YTPMV project model + video director ----
	$(CC) $(CFLAGS) -o $@ $< -lm          <- no target
```

GNU make does not reject an orphan. It attaches the recipe to whatever target
is current, and an explicit recipe beats a prerequisite-driven rebuild — so it
kept firing the **original single-file link**, ignoring my new rule entirely.
The linker error was accurate; the build system producing it was not the one on
disk.

**Verified pre-existing:** `git show HEAD:Makefile` has the same orphan.

I burned three build attempts on a wrong diagnosis — stale object, stale `.d`
file, a second hidden rule — before reading the actual link line carefully
enough to notice it wasn't mine. Each wrong diagnosis was plausible and each
was testable, and I tested them in the wrong order. Reading the rule and its
neighbours would have cost one look.

## What now works

```
$ ./build/wb_beat_probe /tmp/drums120.wav
bpm       : 120.2          (a real 120 BPM loop, read via the shared reader)

$ ./build/wb_beat_probe /tmp/junk.wav
/tmp/junk.wav: not a readable 16-bit PCM WAV     exit=2

$ ./build/wb_sentence_mix syl.csv pat.txt out.wav --bpm 120
  1 syllables loaded
    [ 1] again  /tmp/drums120.wav (352800 samples)
output: 132344 bytes
```

Three parsers retired. Eight remain, in tools that are not duplicates of the
R173 path — they take different inputs (`<character> <midi> <out>`,
`<sample.ogg> <midi> <out>`) and none of them calls `wb_ytpmv_render`.

## The theme, twelfth cycle

**A claim about the code that was never measured.** R180's "six" was a regex
result treated as an inventory. I then built on it for two cycles.

The correction cost one `grep -rln` that I should have run before writing the
number down. The count was the finding; I should have measured it the way I
measure everything else.

The same shape appears in `wb_sample_slice`'s "4 segments written" (R182) and
in the Makefile orphan: a value or a rule that is *believed* rather than
*checked*. The Makefile is the purest case — it is the thing every build
depends on, and it contained a recipe that had silently overridden a correct
rule for years without any tool complaining.
