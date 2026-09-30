# R189 — TTS had never spoken, and its speed control was a no-op

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**`test_tts`:** 14 checks, 0 failures (was 14 checks, 6 failures)
**Mutation:** 3/3 — **FIX IS LOAD-BEARING**
**Full suite:** **166 pass / 10 fail of 176** (688s — TTS now runs the real engine three
times per gate, so the suite is honestly slower)

Second thread from R188. I said `test_tts` was a whole subsystem "reported as
working by exit code while emitting silence." The subsystem was genuinely dead,
but the cause was not what the symptom suggested, and one of the two defects
would have survived a casual fix.

---

## What the gate reported

```
sh: 71926 Done          cat '/tmp/test_tts.wav.txt'
    71927 Abort trap: 6 | 'third_party/piper/piper' --model ... > /dev/null 2>&1
wb_tts: piper tts failed (exit 134)
```

`Abort trap: 6` is SIGABRT. Six checks failed. The engine was crashing, not
failing quietly.

## Defect 1: the environment never reached the child

The vendored binary's rpaths point at `/tmp/piper-2023.11.14-2/build/*/lib` — a
build machine's temporary directory. Every dependency is vendored correctly at
`third_party/piper/lib/`, and the code sets:

```c
setenv("DYLD_LIBRARY_PATH", libdir, 1);
setenv("ESPEAK_DATA_PATH", datadir, 1);
/* ... */
system(cmd);
```

with a comment blaming SIP for stripping `DYLD_*`. **That diagnosis was wrong.**
Measured both ways with a minimal C probe:

| approach | result |
|---|---|
| `setenv()` then `system()` | `dyld: Library not loaded: @rpath/libespeak-ng.1.dylib`, SIGABRT |
| `execve()` with the vars in `envp` | piper runs, writes audio |

dyld resolves `DYLD_*` when an image is *loaded*, and `system()` launches a
shell that re-execs the target — so variables set in the parent's environment
are not in the child's initial environment. Passing `envp` explicitly to
`posix_spawn` fixes it, with no shell in the path at all.

## Defect 2: the rate flags were silently ignored

`wb_tts_set_rate()` had no effect. Piper's flags are **space-separated and
underscored**: `--length_scale 2.0`. The code passed `--length-scale=%.3f`.

Measured, because the wrong form is *accepted*:

```
--length-scale=1.000 -> 2.405896 s
--length-scale=0.667 -> 2.405896 s     <-- identical
--length-scale=2.000 -> 2.405896 s     <-- identical
```

Byte-identical output at every speed. Correct-looking audio, wrong speed, no
error. A caller using the wrong form would never learn.

**This is the defect that would have survived a casual fix.** Reverting only
the `setenv`→`posix_spawn` change would have made `test_tts` go from 6 failures
to 1, which reads like "one more small thing" and is exactly how a silent
no-op stays in a codebase.

## Result, measured end to end through the library

```
rate=1.00 -> 53050 frames, 2.406 s, peak=1.000 rms=0.1803
rate=1.50 -> 43066 frames, 1.953 s, peak=0.1622
rate=0.70 -> 70458 frames, 3.195 s, peak=0.1892
```

Real speech, bit-identical across repeated runs, correctly rate-controlled.

## Mutation, in `src/wb_tts.c`

| mutant | expected | result |
|---|---|---|
| clean source | PASS | **PASS** (14/0) |
| M1 revert to `setenv()` + `system()` | FAIL | **FAIL — caught** |
| M2 hyphen/equals flag form | FAIL | **FAIL — caught** |
| M3 rate forced to a constant | FAIL | **FAIL — caught** |

3/3. The gate distinguishes "the engine starts" from "the engine does what you
asked", which the original six failures could not have shown.

## The theme, eighteenth cycle

**A wrong argument that is accepted is worse than one that is rejected.**

R185's stale binary, R186's count-only assertion, R188's hardcoded gate list —
all were a value that was computed and believed. This one is a *command line*
that was accepted, produced plausible output, and did nothing.

Both defects here were found by *running the binary with the flag and reading
the duration*, not by reading the source. The source looked correct. The
comment confidently explained why the mechanism could not work, and was wrong
about the reason — which is a reminder that a plausible explanation in a
comment is worth less than a measurement, however confident its tone.
