# R202 — the suite was running 193 gates when there are 179

**Date:** 2026-09-30
**Gate:** new `test_suite_discovery`, 12 checks / 0 failures
**Full suite:** 175 passed / 6 failed, out of **181** runs (was 193). The same
six failures; `test_launchpad_mk2` is green again and the new gate is 12/0

---

## How this was found

R201's suite run reported **186 passed / 7 failed** with a new name:
`test_launchpad_mk2`, a gate that had passed for many cycles and that I had
not touched.

Run on its own: **59/0, six times out of six.** So it was not a code
regression. The suite logs only pass/fail, and its failure branch greps for
`^\s*\[FAIL\]` — which printed **nothing**, meaning the gate exited non-zero
without reporting a failed check.

Looking at the suite output more closely: `test_bg_render` appeared **twice**.

## The defect

`wb_suite.sh` discovers its gates with an awk state machine:

```awk
/^test_/          { tgt = $0; sub(/:.*/, "", tgt); run = 0 }
/^\t/ && /^test_/ { }
tgt ~ /^test_/ && /\.\/build\// { ... if (bare ./build/ path) run = 1 }
/^$/              { if (run && tgt != "") print tgt; run = 0 }
END               { if (run && tgt != "") print tgt }
```

`tgt` — the current target — was reset **only** on a line beginning with
`test_`. Every other target left the state pointing at the last `test_` target
seen, so each subsequent `./build/...` recipe was attributed to it:

```
SET tgt=test_g1 line=488
  MARK run=1 for test_g1 line=489:   ./build/wb_test_g1
EMIT test_g1 (line 490)
  MARK run=1 for test_g1 line=495:   ./build/wb_mk_podcast      <-- wrong
EMIT test_g1 (line 496)
  MARK run=1 for test_g1 line=501:   ./build/wb_mk_srt         <-- wrong
EMIT test_g1 (line 502)
  ... 8 more
EMIT test_g1 (line 664)
```

Measured:

```
discovered 192 names, 179 unique
  test_g1          x 11
  test_bvh         x  2
  test_mask_node   x  2
  test_bg_render   x  2
```

**13 of the suite's 193 runs were repeats of a gate already run.** Each repeat
is a wasted `make` plus a wasted binary execution on a 2-core machine, and a
repeat can collide with the first run's build artifacts — which is the likeliest
explanation for a gate that passes 6/6 alone and fails inside the suite.

The fix resets the state on **any** line that starts a target, so a recipe can
only ever be attributed to the target it belongs to, plus a `sort -u`-style
dedup as a second line of defence:

```awk
/^[^\t#]/ && /^[^=]*:/ { tgt = $0; sub(/:.*/, "", tgt); run = 0 }
```

**179 unique, zero duplicates, and — checked explicitly — no gate lost.**

## The gate

`tests/test_suite_discovery.sh` extracts the real `discover_gates` from
`wb_suite.sh` so it cannot drift from what the suite actually does, then
asserts five things:

1. no gate is discovered more than once;
2. the name count equals the unique count;
3. **nothing is silently lost** — cross-checked against a reference list
   derived by a method sharing no code with the awk under test;
4. the four specific regressions are named individually, because a count alone
   would not have localised them;
5. `wb_suite.sh` still runs this gate explicitly.

**Verified load-bearing:** restored against the original awk it reports
**12 checks / 6 failures** and names every duplicate; against the fix,
12/0.

### A gate that passed against the very bug it exists to catch

The first version of this test reported **11/0 while the runner was still
broken**. Its extraction was subtly broken — it produced an empty gate list, so
every assertion trivially held. A gate that cannot fail is worse than no gate,
because it is a green light. The extraction was rewritten and re-verified in
both directions before being trusted.

The test is a shell script with no `./build/` invocation, so the awk cannot
discover it; `wb_suite.sh` runs it explicitly, and check 5 exists so that
removing that explicit call cannot silently shrink the suite.

## The wider point

`test_makefile_rules` (R184) checks that the Makefile's *recipes* are sound.
It never checked that the suite **finds** those targets. A runner that
discovers the wrong set of gates is a failure mode a suite structurally cannot
detect about itself — the only symptom is wasted time, until a collision turns
it into a false failure.

---

## NOT done

- **The six remaining failures are still unmeasured**:
  `test_autoreframe`, `test_export_mv`, `test_mv`, `test_sampler_inst`,
  `test_stem_split`, `test_youtube_upload`. `test_mv` and `test_export_mv` are
  the natural next pair; both have sat failing for many cycles.
- `test_launchpad_mk2`'s in-suite failure was **consistent with** a repeat-run
  collision, not proven to be one. The duplicate runs are gone, and the gate
  passes in the suite now, but no one reproduced the original mechanism
  directly — a single sample of a transient is not a diagnosis.
- The suite still reports only pass/fail per gate. A failing gate's first three
  `[FAIL]` lines are shown, but not its check count, and there is no record of
  *which* check failed across runs — so a gate that goes 60 checks to 59
  without failing is invisible.
