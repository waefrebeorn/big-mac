# R185 — the workaround, and the instrument that obsoletes it

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**New:** `tools/test_wet_blend_nofork.c`, `test_wet_blend_nofork`, `test_wet_blend_nofork_asan`
**Mutation:** 4/4 under ASan — **the fork is obsolete**
**Full suite:** 28 gates, all green

R184's last open item was that `test_wet_blend` still carries R177's `fork()`
workaround, while R181 built an instrument for exactly the class it works
around. This cycle settles it by measurement rather than by argument.

---

## The question

R177 forked because a stack overflow on this platform takes the whole process
down with SIGILL, and **a gate that dies reports nothing**. R181 then built
`make SAN=address`, which reports the overrun *before* it happens and names the
line.

If the fork was a workaround for a missing instrument, and the instrument now
exists, the fork should be removable. That is a testable claim, so I tested it.

## Both gates, all four R177 mutants

| mutant | forked, no ASan | fork-free, no ASan | fork-free, **ASan** |
|---|---|---|---|
| M1 no chunk cap | caught (12 fail) | **DIED rc=-6** | **ASan `stack-buffer-overflow`** |
| M2 chunk too big | caught (12 fail) | **DIED rc=-6** | **ASan `stack-buffer-overflow`** |
| M3 no dry copy | caught (14 fail) | caught (14 fail) | caught (14 fail) |
| M4 wrong blend order | caught (5 fail) | caught (5 fail) | caught (5 fail) |

The fork-free gate **without** ASan still dies on M1/M2 — precisely the failure
mode R177 documented, and my first reading of this cycle said "the fork is
still load-bearing" and would have been right *for that build only*.

Under ASan it catches all four, and for the two overflows it says:

```
==45541==ERROR: AddressSanitizer: stack-buffer-overflow on address 0x7ffeeb0ab840
WRITE of size 1764000 at 0x7ffeeb0ab840 thread T0
    #1 0x104d505e5 in wb_wet_blend_inplace wbus_wet_blend.c:45
```

1,764,000 bytes into a 16 KB stack array, **named, at a line number, before the
process dies.** The fork existed to make a survivable observation of something
ASan now reports directly.

## What I did not do

**The fork stays in `test_wet_blend`.** That gate runs in the default suite,
and the default suite is not sanitized — 293 objects, roughly four minutes. The
fork is still the right call for the uninstrumented build, and it costs
nothing there.

What changed is that there is now a second gate with no fork at all, and an
ASan target that runs it with the instrument. So the workaround has a
non-workaround path beside it, and the claim that ASan makes the fork
unnecessary is backed by four measured mutants rather than by reasoning.

A workaround is not wrong for outliving its cause. It is wrong to stop looking
for the cause.

## A false positive in my own harness

Worth recording, because it is the R184 lesson again one cycle later. My first
mutation script classified a run as "ASan caught it" using:

```python
re.search(r"AddressSanitizer|buffer-overflow|SEGV|stack-overflow", out)
```

The gate's own banner is `=== wet-blend stack-overflow gate (R177) ===`, so the
regex matched **at baseline, on correct code, with no sanitizer involved**. I
had a detector reporting `asan=True` for a build containing no sanitizer, and
nearly concluded from it that the fork-free gate was viable when it was not.

It was only visible because I ran the harness on the *clean* source first. A
detector that is never checked against a known-negative will invent findings,
and then the findings will be believed because they come from a script.

Fixed to match `ERROR: AddressSanitizer` / `SUMMARY: AddressSanitizer` only.

## The R183 trap, twice more

Wiring the ASan target hit the same class of error R183 found, because it *is*
the same class — a target that looks right and does something else:

- Passing `$(BUILD)/...` from the parent hands the sub-make a goal for the
  **wrong tree**: the parent expands `BUILD` to `build`, the sub-make sets it
  to `/tmp/wbasan`.
- A target named `build/asan-X` does not become `$(BUILD)/asan-X`, so make
  reports it *"up to date"* **without ever building it**, and then the recipe
  fails on a file that does not exist.

Both produced a link line that provably did not match the Makefile. That is now
the second time that symptom has appeared, and the new gate from R184 would
have caught the recipe half of it.

## The theme, fourteenth cycle

**A workaround is a claim that the instrument does not exist.** When it starts
existing, the claim is usually not revisited, because the workaround works and
nothing is broken.

The fork worked. That is exactly why it survived eight cycles. Nothing failed,
so nothing prompted the question — until R181 happened to build the thing it
was substituting for.

R177's comment already said the right thing: *"A gate that dies is a gate the
suite cannot report."* That sentence described the *symptom*. The diagnosis was
one level down — the gate needed a way to observe an overrun, and the only
available observation point was a process boundary. Eight cycles later the
observation point moved inside the program, and the comment was still true of a
problem that no longer existed.
