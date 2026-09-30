# R187 — a gate that could only count, and one that could never pass

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**New:** `tests/mut/mut_audit_countonly.py`, `tests/mut/mut_mesh.py`
**Mutation:** audit 3/3 controls; `test_mesh` 3/3
**Full suite:** 30 gates, all green

R186 ended with M2 — a defect invisible to a count assertion. The file count
stayed at 2; only the coordinates changed. This cycle asks whether any existing
gate has that shape.

---

## The audit was wrong three times before it worked

This is the substance of the cycle, not the preamble.

**Attempt 1 — keyword scan.** Looked for `CHECK(... st_size|rows|bytes ...)`.
Reported **0 gates flagged across 197**. Control A, a purpose-built count-only
gate, was *also* not flagged. Two bugs: the guard was `fopen(..."w")` and the
control used `fopen(..."wb")`, so the audit skipped its own test case; and
`len` was so generic it matched unrelated identifiers.

**Attempt 2 — controls still failing.** With the guard fixed, control A passed
and control B (R186's real gate, value assertions removed) still failed. The
reason was the same class of error: R186's gate asserts `na > 0` and `nb >= 2`
— plain variable names. **There is no keyword to match.** An audit phrased in
terms this codebase does not use cannot find anything, and reports the silence
as a clean bill of health.

**Attempt 3 — a structural question.** Instead of matching words, ask:

> does the gate write an artifact, *claim* something about it, and never read a
> value back?

First structural version flagged **12 of 21** — all false positives. Those
gates write a synthesized click-track WAV that is an *input* to the function
under test, not an artifact they claim to verify. Writing a file is not checking
it. Adding that distinction left **one**: `test_mesh.c`.

## What it found

`test_mesh` writes an OBJ fixture with four known vertices and asserted:

```c
CHECK(obj && wb_mesh_vert_count(obj) == 4 && wb_mesh_tri_count(obj) == 2,
      "obj loader: quad f-line fan-triangulated to 2 tris");
```

**A loader that stored garbage in every coordinate passed unchanged.** So did
one that emitted the fan from the wrong vertex — still two triangles.

The root cause is mundane: `wb_mesh_vert_src` has always existed and the gate
simply never called it. No API change was needed; only the gate did.

Now it asserts every coordinate against the fixture exactly, and checks the
triangle indices:

```c
CHECK(ts[0].v0 == 0 && ts[0].v1 == 1 && ts[0].v2 == 2, ...)
CHECK(ts[1].v0 == 0 && ts[1].v1 == 2 && ts[1].v2 == 3, ...)
```

## The second finding: a gate that could never pass

Strengthening the gate exposed a **pre-existing failure**:

```
[FAIL] paint recolors the merged mesh
```

Confirmed pre-existing by stashing my change and running `HEAD`:
`18 checks, 1 failures`. It has been red since before anyone ran it, because
`test_mesh` has a Makefile target and a rule and is **not in the default
`all:` target** — nothing invoked it.

The assertion:

```c
CHECK(rc[1] > 90 && rc[0] < rc[1] / 4, "paint recolors the merged mesh");
```

`render_mesh` averages over lit pixels and the renderer applies its own
shading. A base colour of `(10, 200, 10)` arrives as **`(3, 81, 3)`**. The
recolour plainly works — red is 1/27th of green — but `rc[1] > 90` demands an
absolute brightness the shading never produces. The red/green *ratio* half of
the assertion was always right; the brightness floor was arbitrary and wrong.

It is now a ratio with a shading-tolerant floor, and `test_mesh` is in the
default suite so it cannot rot there again.

## Mutation, against the code rather than the gate

My first mutation script disabled assertions in the *gate* and observed that
the gate passed. That proves nothing — disabling a check cannot make the code
misbehave. The mutants belong in `src/wb_mesh.c`:

| mutant | expected | result |
|---|---|---|
| clean source | PASS | **PASS** (23/0) |
| M1 loader zeroes every coordinate | FAIL | **FAIL — caught** |
| M2 fan emitted from the wrong vertex | FAIL | **FAIL — caught** |
| M3 old absolute paint assertion restored | FAIL | **FAIL** — proves the old assertion was wrong |

M1 and M2 keep every count identical. That is the R186 shape exactly, and the
new assertions catch it. 3/3.

## The theme, sixteenth cycle

**A negative result needs a control, or it is not a result.**

"0 gates flagged across 197" was the answer I wanted. It was also the answer
produced by an audit that could not flag a purpose-built counterexample — a
control it was never run against. Had I stopped there, R187 would have been a
clean-looking cycle that found nothing because it could not find anything.

The three failed attempts were not wasted. They are the only reason the fourth
is worth anything, and the only reason I can say the negative result is real.

The same shape as R184's gate, one cycle further from it: a check that cannot
fail is not a check. A scan that cannot match is not a scan.
