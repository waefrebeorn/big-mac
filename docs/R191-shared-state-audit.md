# R191 — the audit, and a bigger finding than the one I went looking for

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**New:** `tests/mut/audit_shared_filter_state.py`
**Full suite:** 177 gates

R190 ended by proposing an audit instead of another instance hunt. This is that
audit, and it found a structural problem larger than the three filters it was
looking for.

---

## The scan was wrong first

The first version matched process functions whose parameters were named like
`*_l` / `*_r`. `wb_mastering_process(void*, wb_sample *out_l, wb_sample *out_r,
uint32_t)` — the exact function R190 was about — **did not match**, and the scan
reported two candidates from a codebase where it should have found four.

A scan that misses its own motivating example proves nothing. The rewrite
matches on shape and is validated against both known cases before it reports
anything.

## Three candidates for shared filter state

| file | function | state |
|---|---|---|
| `wb_eq.c` | `wb_eq_process` | `biquad bq[4]` |
| `wb_eq.c` | `u_eq_process` | same |
| `wb_macro_rack.c` | `filter_process` | `wb_biquad` |

## Measured: the EQ's state is shared, but it is inert

```c
for (int b=0;b<4;b++){ l=biquad_tick(&e->bq[b],l); r=biquad_tick(&e->bq[b],r); }
```

`biquad_tick` mutates `x1,x2,y1,y2` in place — the R190 shape, exactly. But a
probe measuring the left channel's fidelity with R silent versus R carrying the
same tone reported **0.01% difference**, i.e. nothing.

The reason is one line further up:

```c
e->band[0].gain = 0; e->band[1].gain = 0; e->band[2].gain = 0; e->band[3].gain = 0;
```

All four bands default to zero gain, so the coefficients are a pass-through and
the delay line is never read. **The shared state is real and unreachable.** The
latent defect is genuine; it is simply dormant.

## The bigger finding: the whole insert-effect framework is inert

`wb_unit_vtable` provides three parameter callbacks:

```c
int   (*has_param)(const void *inst, const char *name);
void  (*set_param)(void *inst, const char *name, float v01);
float (*get_param)(void *inst, const char *name);
```

**All 8 registered units pass `0, 0, 0` for all three.** Not the EQ — every
unit: bitcrush, chorus, drums, eq, fm, sampler, clap.

There is also a *second, separate* EQ:

- `WB_AUDIO_FX_EQ` in `wb_audio_fx.c`, configured with real `low_gain`,
  `mid_gain`, `high_gain`, reachable from the agent via
  `edit-audio-fx <t> <c> <slot> eq <lo> <mid> <hi>`
- `wb_eq` in `wb_eq.c`, registered as a unit, with **no way to set any band**

So there are two EQs, one functional and one dead, and the dead one is what the
unit registry exposes. The parameter framework exists in the vtable and is
implemented by nobody.

## What I did not do

**I did not implement the parameter callbacks.** That is a design decision
affecting 8 units and a public ABI, not a fix. Doing it from an audit would mean
inventing the parameter names and ranges for every effect, which is exactly the
guessing R186 refused.

**I did not fix `wb_eq`'s shared state** — it is unreachable while the unit has
no parameters, and fixing it would change the struct for a path nothing calls.
The defect is recorded so that whoever makes the EQ settable knows the state is
already wrong.

**`wb_macro_rack.c` is unaudited.** It is the third candidate and I ran out of
this cycle before measuring it. Named, not counted.

## An unrelated regression, caught by R184's gate

Removing the temporary probe left a duplicated recipe line:

```
[FAIL] L1398: the recipe for `build/wb_test_subtitle_translate' contains 2 lines
       that each write `-o $@'; they all run and the last one silently clobbers
       the others
```

That duplicate was introduced by R188's rewiring and had been there since. R184's
gate caught it on the first build after my edit, and `test_subtitle_translate`
went from broken to **27/27**. The R190 gate is doing its job.

## The theme, twentieth cycle

**Inert code and dead configuration are the same failure as a wrong value: both
are computed, registered, and never exercised.**

The EQ is a working biquad implementation with a correct filter and a shared
delay line, registered in a framework that offers no way to reach it. Every part
is present. The unit has never done anything.

This is the R182 `wb_sample_slice` shape at a larger scale — a tool that reports
success while producing nothing — except here the emptiness is structural rather
than a threshold mistake, and it took an audit rather than a failing test to
see it, because nothing was failing.
