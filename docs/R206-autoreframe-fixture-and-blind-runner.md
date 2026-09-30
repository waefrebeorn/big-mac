# R206 — a gate that was checking `nonzero`, and a suite that could not explain itself

**Date:** 2026-09-30
**Gate:** `test_autoreframe` 6/7 → **12/12**
**Mutation:** 5/6 caught + 1 proven equivalence
**Full suite:** 179 passed / 1 failed. `test_autoreframe` fixed;
`test_youtube_upload` is now the only failure, and the only one never measured.
**Chosen because:** the runner had logged `test_autoreframe` as failing for many
cycles, and R202–R205 had each hit a gate that failed in-suite, passed
standalone, and produced **no diagnostic at all**.

---

## Part 1: the suite could not explain three failures

Three separate gates — `test_launchpad_mk2` (R202), `test_cloud` (R204),
`test_gltf` (R205) — failed inside the suite, passed standalone, and the runner
printed the gate name and nothing else. Every one of them cost a full
re-derivation from scratch.

The runner's failure branch only echoed lines matching `^\s*\[FAIL\]`. If a gate
exits non-zero without printing one, the reason is discarded. So:

```sh
printf '%s\n' "$out" > "/tmp/wbgate_$t.log"
if ! printf '%s\n' "$out" | command grep -qE '^\s*\[FAIL\]'; then
    printf "        (no [FAIL] line - full output in /tmp/wbgate_%s.log)\n" "$t"
fi
```

The first suite run with this in place immediately produced a complete
`Auto-Reframe: 6/7 passed` trace with the failing assertion named, which is
where Part 2 begins.

**On the transient itself:** `test_gltf` and `test_cloud` both passed in the
next runs, and `test_launchpad_mk2` passed 6/6 in isolation. `/tmp` and `~` have
357 GB free, so it is not disk pressure. Nothing in the tree was changed between
those runs. **It is not diagnosed** — it is now at least *recordable*, which is
what was missing.

---

## Part 2: the fixture was wrong, not the renderer

```
  PASS: rc == 0
  FAIL: nonzero
Auto-Reframe: 6/7 passed
```

`rc == 0` — the render reported success — and the output was entirely black.
The subject was a "center-left" white rect at **x 200..400**.

A centered 9:16 crop of a 1920×1080 frame shows only the middle 31.6% of the
width:

```
src aspect 1.7778   dst aspect 0.5625
crop 607x1080 at (657,0) .. (1264,1080)
overlap with the subject: 0 px
```

**The subject was entirely outside the crop. The render was correct, and
`CHECK(nonzero)` was the thing that was wrong** — it asserted that some pixel
was lit without ever checking that anything was in the frame.

## Part 3: the gate now measures the reframing

The subject moved to **x 400..600**, which is outside the center crop but
inside the crops that tracking and thirds produce. That makes each mode's
behaviour observable:

| mode | crop window | measured result |
|---|---|---|
| center | x 657..1264 | **0 lit px** — subject cropped out |
| track | x 197..804 | **127806 lit, subject 358×357 at x 493** |
| thirds | x 330..937 | **127806 lit, subject 358×357 at x 269** |
| smoothing 0.9 | 1 frame vs 41 | **0 lit → 127806 lit** |
| clamp (subject at x 1600) | x 1313..1920 | subject at x 573..930 |

The 358×357 is `200 px × 1080/607 = 356` — one pixel of rounding. Every
expectation is computed from the geometry, not copied from a run.

## Two wrong assertions, and a gate reading the wrong variable

**"The clamped crop puts the subject left of centre."** It puts it *right* of
centre (573..930) — the clamp pins the crop right, so the subject appears at the
right of the output. Measured, then corrected.

**Every mode measured from the previous mode's settled state.** `ar->crop_x` is
persistent, so without a re-`init` before each block the 12-frame settle loop
converges every mode to the same place — and the "ignore the subject box"
mutation then produced **byte-identical output**. Re-initialising before each
mode fixed it, and thirds moved from 493 to **269**, a genuinely different crop.

**A mutation that proved defective, not a gate that proved weak.** The first
"ignore the subject" mutant inserted `target_x = 0.5f` *before* the two lines
that compute it, so it was overwritten immediately and changed nothing. Replacing
both lines instead: **12 → 9, caught.**

**A verdict computed from the wrong variable.** The first harness read
`r.returncode` from a *pipeline*, which is the status of the last command in the
pipe, not `make`'s. That reported four real catches (7/10, 6/10, 9/10) as
"survived". The harness now reads the pass count.

---

## M5 is a proven equivalence, not a miss

Removing the normalized crop clamp produces **byte-identical output**, because
`crop_x0` is re-clamped in integer pixels a few lines later:

```c
if (crop_x0 + crop_w > src_w) crop_x0 = src_w - crop_w;
```

The normalized clamp is redundant on that path. It is kept — it states the
intent and costs nothing — and the gate's comment says so. **Reported as
equivalent, not counted as a catch.**

---

## Not done

- **`test_youtube_upload` is the last unmeasured failure.** Everything else in
  the suite has now been measured at least once.
- **The transient is undiagnosed.** Three gates have shown it. The runner now
  captures the evidence, which is a precondition for diagnosing it, not a fix.
- **The gate has no coverage of `mode == 2` (action tracking)**, which finds
  the brightest region rather than using the subject box. It has no fixture of
  its own and is only exercised incidentally.
- `test_youtube_upload` and the transient are the two open items; the type
  collisions from R205 (16 outstanding) are still listed and unchanged.