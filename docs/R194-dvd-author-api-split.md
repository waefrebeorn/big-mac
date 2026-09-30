# R194 — the DVD gate that could not compile, and four API defects under it

**Date:** 2026-09-30
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Gate:** `test_dvd_author` 48 checks / 0 failures (was: 7 compile errors, never ran)
**Chosen because:** a build break is unambiguous, unlike a wrong assertion value.
**Full suite:** 184 passed / 8 failed. `test_dvd_author` is the one gate this
cycle fixed; the other 8 are the same 8 that failed at R193. No regressions.

---

## One build break, four real defects

`tests/test_dvd_author.c` did not compile. Seven errors:

```
use of undeclared identifier 'DVD_VIDEO_NTSC'
use of undeclared identifier 'DVD_ASPECT_16X9'
excess elements in struct initializer            (x3)
use of undeclared identifier 'DVD_FORMAT_DVD5'; did you mean 'WB_DVD_FORMAT_DVD5'?
variable has incomplete type 'struct stat'
```

Every one of them traced to a single root cause: **`src/wb_dvd_author.c` included
no project header at all.** Its include list was six standard headers and
nothing else. So the public declarations were invisible to it, and it carried
private copies of the DVD types. Those copies had drifted.

### 1. `wb_dvd_button` was two different structs

| | fields |
|---|---|
| `wbus_compositor.h` | `x, y, w, h, target_title` — 5 |
| `wb_dvd_author.c` | `x, y, w, h, target_title, target_chapter, up, down, left, right` — 9 |

Same name, same typedef, different layout. The header's version was what every
caller saw, so **a caller could not set a chapter target or any of the four
navigation links** — and the two disagreed about `sizeof()` the type. The
implementation only ever read `target_title`, so the extra fields were stored and
never used, which is why nothing had ever noticed.

Fixed: the nine-field definition now lives once, in the header, and the `.c`
includes it. The unused nav fields are declared because the struct is written to
disk; the missing consumer is recorded rather than papered over by deleting them.

### 2. `wb_dvd_video_std` and `wb_dvd_aspect` were unreachable

`DVD_VIDEO_NTSC` and `DVD_ASPECT_16X9` existed only inside the `.c`. A caller
could not name them, so the only way to choose NTSC vs PAL or 4:3 vs 16:9 was to
redeclare the enum by hand. Both are now in the header.

### 3. Two implemented functions were never declared

`wb_dvd_author_set_video_standard()` and `wb_dvd_author_set_aspect_ratio()` have
been in the `.c` all along. They appear in no header, so nothing outside the
translation unit could call them. The encoder *reads* `p->video_std` when it
builds the ffmpeg command line, so this is the only route to choosing a video
standard. Both are now declared.

### 4. `struct wb_dvd_project` was a forward declaration with no typedef, and the definition was anonymous

The header forward-declared `struct wb_dvd_project;` and declared every function
as `struct wb_dvd_project *`. The `.c` defined it as `typedef struct { ... }
wb_dvd_project;` — **anonymous**, so it was a different type with the same name
than the one the API spoke in. Even with the include added, every function came
back as a conflicting type.

Fixed: the struct carries its tag, and the header provides the typedef, so the
implementation's type and the API's type are one type. The `.c` also had a
verbatim second copy of `wb_dvd_vm` (same fields, sized by `VM_NUM_GPRM`/
`VM_NUM_SPRM` rather than the header's literals `16`/`24`); they agree today, but
two definitions of one type is a divergence waiting to happen, so the duplicate
is gone.

---

## What the DVD IFO code actually is

I suspected `"DVDVIDEO-VMG"` was a placeholder string standing in for real
binary fields. **I was wrong.** The published DVD-Video VMG IFO layout puts the
12-byte identifier `DVDVIDEO-VMG` at offset 0, the version at 0x0C, the VMG
category (region mask) at 0x22, volume count at 0x26, title-set count at 0x3E,
and audio/subpicture stream counts at 0x102 and 0x154. Every one of those
offsets in `generate_vmg_ifo()` matches. The "placeholder" is the spec's own
identifier field.

I only established that by looking it up rather than reasoning from the hexdump,
which is the fourth time this session that a plausible-sounding suspicion turned
out to be the code being right.

---

## The gate rewritten, and what it now proves

The old gate had five `CHECK(1, ...)` calls — assertions that cannot fail,
written to pad the count. All are gone; every check states something that could
be false. The gate now covers:

- **the public API is reachable** — a `wb_dvd_button` built from the *header*
  can carry a chapter target and all four nav links, and its size is asserted
  exactly (`4 * sizeof(float) + 6 * sizeof(int)`). This is the regression that
  matters: if the header drifts from the `.c` again, this stops compiling.
- **the setters** accept valid input and reject `NULL` projects
- **titles and chapters** count correctly and refuse out-of-range indices
- **the IFO is a real IFO** — the gate opens `VIDEO_TS.IFO` and checks bytes 0–11
  are `DVDVIDEO-VMG` and bytes 12–13 are `01 10`. A correctly *sized* file of
  zeroes would pass a size check and fail this one, which is the same
  count-versus-content lesson R187 established for mesh vertices.
- **ordering** — no per-title `VTS_01_0.IFO` exists when the encode failed,
  which proves the VMG IFO is written first rather than assuming it
- **refusal paths** — `NULL` project, `NULL` directory, and a project with no
  titles (which must not create a directory)

### One expectation of mine that the code was right about

I asserted `wb_dvd_author_get_title_count(NULL) == -1`. It returns `0`. The
implementation is right: a count of no project is zero, and `-1` would collide
with "an error occurred", which these getters cannot report. The test was
corrected, not the code.

### Hermeticity

The gate used to point the menu at `/tmp/dvd_menu.png` and hope it existed. When
it didn't, `encode_menu_mpeg()` failed on the missing background, export returned
early, and the VMG IFO assertions failed **for a reason that had nothing to do
with the IFO**. The gate now provisions a real 720×480 image with ffmpeg before
setting the menu, and skips the export-structure block with a printed `[SKIP]`
if ffmpeg is unavailable. Verified by deleting the old fixture and re-running.

This is the R186/R188 lesson again: a gate that depends on ambient state reports
on the state, not on the code.

---

## Where export actually stops

Measured, in the order `wb_dvd_author_export` performs it:

```
  1  mkdir VIDEO_TS (+ 5 more)
  2  encode_menu_mpeg()      <- fails here if the menu background is unreadable
  3  subpicture mux
  4  write VIDEO_TS.IFO      <- the VMG, 2048 bytes
  5  write VIDEO_TS.BUP
  6  per-title ffmpeg        <- fails here when a title's input is missing
  7  write VTS_XX_0.IFO
```

So the VMG IFO and its BUP are produced **even when every title fails to
encode** — which is what lets the gate test the structural output without
needing a real video file. That is a property of the implementation, not
something the old test was entitled to assume; the new gate asserts it.

## The mutation that mattered: M5, and what it exposed

Six mutants. Five caught on the first run. **One missed**, and it was the
interesting one — the miss is the finding:

```
  CAUGHT   M1  header's wb_dvd_button shrinks back to 5 fields
              tests/test_dvd_author.c:61: error: excess elements in struct initializer
  CAUGHT   M2  the project struct loses its tag (anonymous again)
              src/wb_dvd_author.c:272: error: sizeof applied to an incomplete type
  CAUGHT   M3  the IFO loses its DVDVIDEO-VMG identifier
  CAUGHT   M4  the BUP backup is never written
  MISSED   M5  a per-title IFO is written even when the encode failed
  CAUGHT   M6  add_title accepts a NULL video path
```

Re-run after the fix below:

```
control (unmutated): rc=0 (48, 0)
  all 6 anchors present
  CAUGHT   M1 ... M2 ... M3 ... M4 ...
  CAUGHT   M5 a per-title IFO is written even when the encode failed
  CAUGHT   M6 add_title accepts a NULL video path
  tree restored from snapshot
6/6 caught
```

M1's compiler error is the *original* defect, reproduced exactly — the gate now
fails the same way the old one did, which is the point.

### Why M5 slipped through, and what it was really doing

The mutant added `generate_vts_ifo(p, i, ifo_path)` to the encode-failure path.
My gate asserted "no `VTS_01_0.IFO` exists" — and that assertion was **correct
and still passed**, because the mutant never created that file.

`ifo_path` at that point in `export()` still holds the **BUP** path, assigned at
line 82. So the mutant wrote a per-title VTS IFO **over `VIDEO_TS.BUP`**. The
resulting directory:

```
VIDEO_TS.BUP   2048 bytes   starts "DVDVIDEO-VTS"   <- was DVDVIDEO-VMG
VIDEO_TS.IFO   2048 bytes   starts "DVDVIDEO-VMG"
```

A corrupt DVD, produced by a defect that passed every check I had written. My
gate said "the BUP is the same size as the IFO" — and both are 2048 bytes, so
that stayed true while the backup was destroyed.

**This is R187's count-versus-content lesson, arriving a third time and landing
hardest.** A size assertion on a binary artifact is close to worthless: every
DVD IFO on the planet is a 2048-byte sector. The VMG IFO check had already
learned this (it reads the identifier bytes); the BUP check had not.

Fixed: the gate now opens `VIDEO_TS.BUP` and asserts its first 12 bytes are
`DVDVIDEO-VMG`, printing what it actually found when they are not. **48 checks,
6/6 caught, tree verified byte-identical before and after.**

The M5 mutant is also a latent bug in the product, not only in the gate: the
encode-failure path returns -1 without a diagnostic naming the file it was
working on, and `ifo_path` is a single reused buffer whose contents at any point
depend on how far the function got. Reusing one path buffer across six writes is
what made the bug possible. The mutant writes through it deliberately, but
nothing in the code stops a future edit doing the same by accident.

---

## Not done

- **`target_chapter` and the four nav links are still stored and never read.**
  The PGC command table in `generate_vmg_ifo()` only emits `target_title`. Real
  DVD navigation would emit `JUMP` commands for chapter and directional links.
  Declaring the fields was necessary (the struct is written to disk and callers
  must be able to set them); consuming them is a feature, not a repair.
- **No gate covers the DVD VM instruction encoder** (`wb_dvd_vm_emit_*`). The
  file is full of GPRM/SPRM opcodes and nothing tests them.
- The VTS per-title IFO path is only reached with real encoded video, so it
  remains unexercised.
