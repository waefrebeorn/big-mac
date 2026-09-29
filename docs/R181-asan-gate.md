# R181 — a gate that can see a buffer it is standing on

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**New:** `make SAN=address test_wav_loader_asan` → **25 checks, 0 failures, no sanitizer errors**
**Full suite:** 26 gates, all green

R180 closed with a named gap: mutant M2 (`malloc` half the buffer, fill all of
it) survived, because the gate checked decoded *values* and a heap overflow is
not visible to a value. It needed a sanitizer — and the repo had no way to
build one.

---

## The gap, restated

```c
float *buf = malloc((size_t)(n_samples / 2) * sizeof(float));
for (uint32_t i = 0; i < n_samples; i++) buf[i] = ...;   /* writes twice as far */
```

Every sample the gate reads back is correct. The first half of the buffer holds
the right values, so all 25 checks pass. The overflow is entirely invisible to
a value assertion — by construction.

## `SAN=address`

The Makefile now takes `SAN=address` and builds the whole tree instrumented
into a **separate directory**, `/tmp/wbasan`. Not `build/`, deliberately: a
sanitized object must never be linkable into a shipped binary by accident.

```make
ifeq ($(SAN),address)
  SAN_FLAGS := -fsanitize=address -fno-omit-frame-pointer -g
  CFLAGS   := -std=c11 -O1 ... $(SAN_FLAGS)
  BUILD    := /tmp/wbasan
  LINK_EXTRA := $(SAN_FLAGS) -fobjc-arc
  LINKER   := clang++
else
  BUILD ?= build
endif
```

Every `build/%.o` rule became `$(BUILD)/%.o`, and `CORE_OBJS`, `CXX_SRCS` and
`MM_OBJS` all follow it.

**Three things had to be found to make it link**, and each is worth recording
because the error message points somewhere else:

1. **`-fobjc-arc` is mandatory.** `module_mac.mm` contains
   `#error this file needs to be compiled with automatic reference counting
   enabled`. Without the flag the error is a `^` under line 22 with no hint.
2. **A pattern rule is not consulted for a target that already has an explicit
   rule.** The stock tree has explicit rules for the two `.mm` objects, so
   under `SAN=address` the sanitized paths had *no* rule at all and make stopped
   with "No rule to make target". Adding a `$(BUILD)`-parameterised explicit
   rule fixed it.
3. **`-x objective-c++` must not be applied to `.o` files.** Passing it to the
   *link* step makes the driver try to parse the objects as source, producing
   20 errors inside binary garbage. A response file is the clean way.

## The result

```
baseline (asan)      25 checks, 0 failures   asan_report=False
M2_half_buffer       caught    value_checks_failed=0   asan_report=True

ERROR: AddressSanitizer: heap-buffer-overflow
WRITE of size 4 at 0x00010d5b4914 thread T0
    #0 in wb_wav_read_pcm16 wb_wav.c:145
```

**Same mutant, same gate, two verdicts.** The value gate says 25/0 — clean. The
sanitized gate says `heap-buffer-overflow ... wb_wav.c:145`, naming the file
and the line.

That is the whole argument for this cycle: *a passing assertion is a statement
about what was checked, not about what is true.* The value gate was not wrong;
it was silent about a class of defect it structurally cannot observe.

## Cost, honestly

`SAN=address` rebuilds all 293 objects — roughly four minutes on this machine,
versus seconds for a normal gate. So this is **not** something to run on every
change. It is the instrument for the specific question "does this code write
outside what it allocated", and now that question is answerable in one command
rather than by hand-assembling objects.

## The theme, tenth cycle running

R171 pixel format. R172 audio join. R173 two halves. R174 five beat subsystems.
R175 a tempo made of averages. R176 wrong kind of list. R177 six stack
overflows. R178 two renderers. R179 a freed pointer and a 2-byte read. R180
seven readers. R181 a tool that could not see a buffer overflow.

**The class this cycle is not a bug at all — it is a missing instrument.**
R177 found a stack overflow that no existing gate could detect, and worked
around it with a small-stack thread. R180 found a heap overflow its own gate
could not detect, and worked around it by writing down the gap. Both times the
defect was real and the *tooling* was the thing that had to grow.

**Knowing what a check cannot see is worth as much as passing it.** M2 did not
survive because the gate was bad. It survived because the gate was doing
exactly what it was built to do, and that was not enough. R181 closes it
without pretending the original gate was ever wrong.
