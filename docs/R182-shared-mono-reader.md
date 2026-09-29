# R182 — one reader, and a tool that has been lying since it was added

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**Full suite:** 26 gates, all green

R180 named six duplicate WAV parsers as the last pure-duplication item left.
This cycle retires the first one — and in doing so found a tool in the default
build target that has never worked.

---

## `wb_wav_read_mono`

R180 declared the reader. This cycle adds the *contract* most callers actually
wanted:

```c
float *wb_wav_read_mono(const char *path, int *out_sr, uint32_t *out_frames);
```

MONO float, plus a sample rate and a frame count. Four of the six parsers
wanted exactly this and were hand-rolling it. It refuses rather than returning
a zero-length success, which was the R179 failure mode with the arithmetic
removed.

## `wb_sample_slice` loses its parser

Its local RIFF parser is gone; the call is now `wb_wav_read_mono`. That
required fixing its **build rule**, which was the actual root of the
duplication:

```make
build/wb_sample_slice: tools/wb_sample_slice.c
	$(CC) $(CFLAGS) -o $@ $< -lm          # no include path, no core objects
```

One `.c`, compiled standalone, linking nothing. That is *why* it carried its
own parser: it had no access to the library. It now compiles an object and
links `$(CORE_OBJS)`.

Five parsers remain in `tools/`. Correct today, divergent tomorrow, and each
one a place the next person edits instead of the library.

## What that exposed

Removing the parser made the tool buildable against the library — and running
it revealed the tool has never produced output:

```
$ ./build/wb_sample_slice /tmp/realsample.wav /tmp/rs --min-gap 0.05
Sliced /tmp/realsample.wav: 4 segments written     <- a lie
Index: /tmp/rs_index.csv                           <- header only, 0 rows
$ ls /tmp/rs_*.wav                                  <- nothing
```

**Verified pre-existing:** I rebuilt the file from `git show HEAD` and got the
identical result, so this is not something I introduced. And it reproduces on
a real library sample as well as a synthetic loop.

The cause is a count of intentions:

```c
for (int i = 0; i < n_seg; i++) {
    int len = segments[i].end - segments[i].start;
    if (len < sr / 50) continue;        /* every segment hits this */
    ... write ...
}
printf("Sliced %s: %d segments written\n", input, n_seg);   /* n_seg, not written */
```

`n_seg` counts candidates. The guard drops them all. The summary reports the
number that was *found*, the number that was *written* is never computed — and
the tool exits 0.

Now it says `0 of 1 segments written` and explains why: *"1 candidate(s) were
all shorter than 960 frames; lower --min-gap or --threshold."*

## What I did not fix

The slicer itself — a `median × 2.0` energy threshold that finds only short
candidates on sustained material — is a **separate defect and is not fixed
here.** Only the false report is. Both are recorded in
`docs/BUILD-dead-code-and-pattern-rules.md`.

Half-fixing it would have meant guessing at a threshold I had not measured, and
a slicer that "works" on the one file I tried would be worse than one that
reports honestly and stays broken.

**`wb_sample_slice` is in the default `all:` target.** A tool in the default
build that produces nothing has been sitting in that target since it was added.

## The theme, eleventh cycle running

R171 pixel format. R172 audio join. R173 two halves. R174 five beat subsystems.
R175 a tempo made of averages. R176 wrong kind of list. R177 six stack
overflows. R178 two renderers. R179 a freed pointer and a 2-byte read. R180
seven readers. R181 a gate that could not see a buffer. R182 one reader, and a
tool that has been lying.

**The class is a number that means something other than what it says.** `n_seg`
counted candidates and was reported as results. `bits` held stack garbage. A
frame count divided by 107063786. `plan->bpm` was an average of onsets. Every
one is a value that is *computed* and *printed* and believed, and never
compared against the thing it claims to describe.

The cheapest possible check for that class is not a test framework — it is
asking a tool to report what it *did* rather than what it *attempted*, and
then reading it.
