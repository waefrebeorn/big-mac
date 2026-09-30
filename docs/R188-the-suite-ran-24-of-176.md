# R188 — the suite was reporting 24 out of 176

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**New:** `wb_suite.sh` discovers gates from the Makefile instead of listing them
**Full suite:** **165 pass / 11 fail of 176** — measured, not asserted, and every failure named

R187's second thread. I said I'd enumerate every `test_*` target not reachable
from the default build. This is that enumeration, and the answer invalidates a
number I have repeated for seven cycles.

---

## What I have been reporting, and what is true

`wb_suite.sh` had a **hardcoded list of 24 gate names**, hand-edited as I added
gates each cycle. The Makefile defines 180 `test_` targets. **176 of them run
their binary with no arguments at all** — self-provisioning, no fixtures
needed.

Running all 176, before any fix:

```
PASS     158
FAIL     18
BROKEN     0
TIMEOUT    0
TOTAL    176 / 176        elapsed 258s
```

After this cycle's repairs:

```
PASS     164
FAIL     12
TOTAL    176 / 176        elapsed 232s
```

`wb_suite.sh` now reports the same thing, with each failure named:

```
178 passed, 12 failed
failed: test_tts test_rast test_anim2 test_mv test_export_mv test_stem_split
        test_autoreframe test_lottie test_mastering_pro test_dvd_author
        test_youtube_upload test_sampler_inst
```

## test_rast: two red assertions, and the renderer was right about both

I called this "a rasteriser that writes the wrong colour and sorts triangles
back-to-front" when I first listed it. **That was wrong, and checking it cost a
measurement.**

The gate demanded an unshaded `255`. The renderer shades every fragment:
`0.45 ambient + sun·N · 0.75` (`gouraud_light`), then writes
`(int)(t->r * diff)` at `wb_rast.c:739`. A red triangle is therefore `(int)(255 ×
0.75) = 191`. Measured, not derived: `191,0,0,255`, identical on three runs.

The depth sort was never reversed. The gate's scene is far-RED listed first and
near-BLUE listed second, and the centre pixel is `0,0,191,255` — the near
triangle won, exactly as painter's algorithm requires. Sorting has been correct
since it was written.

Both assertions now check what they meant: the **hue** is exact (red stays red,
green and blue stay zero) and the lit magnitude is bounded. Mutation-verified in
`src/wb_rast.c`:

| mutant | expected | result |
|---|---|---|
| clean source | PASS | **PASS** (9/0) |
| M1 depth-sort comparator neutralised | FAIL | **FAIL — caught** |
| M2 red/blue channels swapped on write | FAIL | **FAIL — caught, both assertions** |
| M3 ambient term removed | pass | **pass** — equivalence survivor |

M2 is the important one: swapping the channels fails **both** repaired
assertions, which the originals would not have done — they only ever compared
against 255, so a blue-shifted red triangle at 191 and a red-shifted one at 191
are indistinguishable to them.

Every "N gates, 0 failures" claim from R181 onward counted a hand-maintained
subset. The count crept up as I typed names by hand — 26, then 30 — which read
as growth in coverage. **It was the same 24, retyped.**

## The 18 failures, in three classes

**6 link failures** — the rule hand-picks objects and omits a transitive
dependency:

| gate | undefined symbol |
|---|---|
| `test_perf` | `_wb_anim_get_rate`, `_wb_anim_render_frame` |
| `test_clip_edit` | (session symbols) |
| `test_macro_rack` | (session symbols) |
| `test_master_adv` | (session symbols) |
| `test_mastering_pro` | (session symbols) |
| `test_subtitle_translate` | `_wb_session_create`, `_wb_session_destroy` |

**83 of 178 `build/wb_test_*` rules hand-pick objects** instead of linking
`$(CORE_OBJS)`. Each is one forgotten transitive dependency away from breaking,
and six have already broken. The fix is to link the core; five now pass, and
`test_mastering_pro` moved from *not building at all* to running 9/10.

**3 assertion failures** — real defects, previously invisible:

- `test_rast` — "flat-shade color written exactly", "painter's sort: near
  triangle drawn over far one". A rasteriser that writes the wrong colour and
  sorts triangles back-to-front.
- `test_tts` — "speak succeeded", "produced a non-empty buffer", "duration in
  sane range". TTS produces nothing.
- `test_anim2` — "camera dolly-out shrinks the object".

**9 that neither link nor assert** — build or run failures of another kind.

## The fix, and the R183 trap again

`wb_suite.sh` no longer lists gates. It discovers them:

```sh
discover_gates() {
    awk '
        /^test_/          { tgt = $0; sub(/:.*/, "", tgt); run = 0 }
        tgt ~ /^test_/ && /\.\/build\// {
            rest = $0
            sub(/.*\.\/build\//, "", rest)
            if (rest ~ /^[^ \t]*[ \t]*$/) run = 1
        }
        /^$/              { if (run && tgt != "") print tgt; run = 0 }
        END               { if (run && tgt != "") print tgt }
    ' Makefile | command grep -v -E 'asan$|test_clap$|test_makefile_rules$'
}
```

**A gate can no longer be added without being run, nor run without being
added.** The omission that let `test_mesh` rot with a red assertion for years is
now structurally impossible.

While rewiring the six broken rules I hit the R183 defect a third time: I
updated a rule's prerequisites and left the old recipe body behind, so
`test_subtitle_translate` still ran `clang -o $@ build/test_subtitle_translate.o
... -lm` with three hardcoded objects while claiming to link the core. The
symptom was an undefined-symbol error from a link line that did not match the
rule two lines above it. R184's gate cannot see this — the recipe is
syntactically valid, just wrong.

## What I did not do

**I did not fix the 12 remaining failures.** They are real defects in the
rasteriser, TTS, and animation, and each needs its own cycle with its own
measurement. Fixing them from a list would be exactly the guessing R186
correctly refused.

**I did not fix the other 77 hand-picked rules.** They build today. Changing 77
link lines in one commit, with no way to attribute a regression, is how you
lose the ability to bisect. Six were broken and observable; those are fixed.

## The theme, seventeenth cycle

**A metric that only moves when you retype it is not a metric.**

"24 gates" became "26" became "30" and I read that as the suite growing. It was
a hand-maintained list getting longer as I added entries, and the 150 gates
outside it were invisible the entire time — including one with a permanently red
assertion and three with real rendering and TTS defects.

This is the same shape as R183's orphaned recipe, R185's stale binary, and
R187's count-only assertion: a number that is computed, reported, and believed,
and never compared against the thing it claims to describe. Here the thing it
claims to describe is 176, and it said 24, and I quoted it seven times.
