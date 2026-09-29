# R177 — six stack overflows, and a gate that had to be rebuilt twice

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**New gate:** `./build/wb_test_wet_blend` → **17 checks, 0 failures**, 4/4 mutants

R176 built a cut scheduler. This cycle found the worst bug in the repo so far,
and it was not where the symptom pointed.

---

## The defect

Six sites in the engine copied a **caller-supplied length** — `frames` for a
whole track — into a `WB_MAX_BLOCK` (4096) stack array:

```c
wb_sample dryL[WB_MAX_BLOCK], dryR[WB_MAX_BLOCK];
memcpy(dryL, tr->bufL, frames * sizeof(wb_sample));
```

With `frames = 88200` that is **172 KB into 16 KB of stack**. It ran on every
render of a track carrying a reverb, delay, comp, clap, or VST3 insert with
`wet < 1`. The VST3 site had no `wet < 1.0f` guard at all, so it overflowed
**unconditionally**.

| site | file | before |
|---|---|---|
| comp / reverb / delay `*_inplace_wet` | `wb_comp.c`, `wb_reverb.c`, `wb_delay.c` | identical, unguarded |
| 2 unit insert chains + 2 `clap:` chains | `wb_core.c` | unguarded |
| VST3 quarantine | `wb_core.c` | unguarded, and unconditional |

All six now route through one chunked helper (`wbus_wet_blend.c`).

**The VST3 site needed care.** My first pass removed the overflow by deleting
the dry-signal copy — which also silently removed the *restore-on-fault*
behaviour the quarantine path exists to provide. That is a trade, not a fix, so
it got a chunked rollback instead: on a fault, the current chunk and every chunk
after it are restored to dry.

## How it was found: a NaN three steps from its cause

A flaky `wb_selftest` reported two failures in `test_automation`, with
`head_rms=nan` — a check about an **automation fade**, which was correct
throughout.

Instrumenting the buffer gave the answer:

```
44 non-finite samples of 176400
offsets 2098 and 2774 of EVERY 8192-sample block
left channel only, 22 blocks, identical every time
```

8192 samples = 4096 frames — a block size. Two fixed offsets repeating in every
block, in one channel, is a **buffer/stride error**, not a DSP bug. That
regularity is what pointed at a stack array rather than at the audio maths.
Chasing the fade would have been the wrong trail entirely.

## The gate took three attempts, and that is the useful part

**Attempt 1 — assert the render is finite.** Wrong signal. A stack overflow
scribbles into whatever is *above* the array; on the render path that is slack
space, so the output stays finite, the check passes, and **all three mutants
survived**. A memory fault is not an arithmetic fault.

**Attempt 2 — a thread with a 96 KB stack.** Plausible, and still wrong. On this
platform a stack overflow does not kill the thread — it takes down the **whole
process** with `SIGILL` (measured directly: a deliberate 1.7 MB copy into a
96 KB thread stack exits `-4`). A gate that dies is a gate the suite cannot
report.

**Attempt 3 — fork.** The crash now happens in a child, and the parent reads
the exit status. `WIFSIGNALED` means the stack was overrun. All four mutants
caught, each by the right signal:

| mutant | caught by |
|---|---|
| M1 chunk cap removed | 10 killed children — the overflow |
| M2 chunk larger than the buffer | 10 killed children |
| M3 dry copy dropped | 14 wrong results |
| M4 blend order reversed | 5 wrong results |

## Two more gates that lied

**The first wet-blend gate rendered 10 frames instead of 441,000** and passed
while exercising none of the code it existed to test. `wb_session_add_track`
had already allocated `clips`, so the hand-`calloc`'d assignments went into a
buffer nothing read. The gate now asserts the render is longer than
`WB_MAX_BLOCK` *before* claiming anything.

**It also aborted at first**, because I put the FX in insert slot 0 — slot 0 is
the *instrument*; FX slots start at 1. I initially misread a related line as a
pre-existing null-deref (`void *ins = tr->inserts[s]` on a `wb_plugin_slot`
struct). It is not: the runtime track has a separate `void *inserts[]`. My
reading was wrong and I did not "fix" it.

## Effect

12 of 12 `wb_selftest` runs clean under the original trigger, **zero**
non-finite events, where it was previously 1-in-6 to 1-in-10. `wb_selftest`
went from flaky to three consecutive byte-identical 825-check runs.

## The theme, sixth cycle running

R171 pixel format. R172 audio join. R173 two halves. R174 five beat subsystems.
R175 a tempo made of averages. R176 a producer emitting the wrong kind of list.
R177 a stack overflow reported as a NaN in an unrelated test.

**The common shape is a mismatch of scale.** A constant where a variable
belongs, every time: `wb_px` is 16 bytes written as 4; a stack array sized for
a block used for a track; onset intervals averaged into a tempo; phonemes used
as cuts. Each is invisible in review because nothing *locally* looks wrong —
the type is right, the arithmetic is right, the function is right. Only the
scale is wrong, and scale is precisely what a compiler does not check.

**And a printed symptom is not a located cause.** `head_rms=nan` is three steps
from a `memcpy`. Every step of that path — NaN, failed fade check, automation
test — pointed somewhere plausible and wrong. The offset pattern is what finally
said "memory, not maths."
