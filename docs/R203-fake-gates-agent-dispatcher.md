# R203 — two "failing gates" that were not gates

**Date:** 2026-09-30
**Gate:** new `test_agent_script`, **23 checks / 0 failures**
**Mutation:** 6/6, tree byte-verified
**Full suite:** 176 passed / 4 failed — down from 6. No regressions.
**Replaces:** `test_mv` and `test_export_mv` — both permanently failing
**Chosen because:** the six remaining suite failures had never been measured,
and these two were the ones nobody had opened.

---

## What they actually were

```c
FILE *scr = fopen("/tmp/mv_script.txt", "r");
if (!scr) { printf("no script\n"); return 1; }
int rc = wb_agent_run(scr, s, e);
```

That is the whole of both gates. R071 debug programs. They:

- depend on a file in `/tmp` that does not exist, so they printed `no script`
  and returned 1 on every run;
- contain **no `CHECK()` macro at all** — not one assertion between them;
- were counted by the suite as two permanently-failing gates for many cycles.

`test_export_mv` is 22 lines. `test_mv` is 39. Neither checks anything.

## What they were pointing at

`wb_agent_run` → `wb_agent_command` is a **1048-line dispatcher behind 119
commands** — the scripted interface to the whole editor: `edit-*`, `export`,
`marker`, `chapters`, `fcpxml`, `edl`, colour-space conversion, tonemapping,
audio FX, export queue, undo. It is the natural automation surface for a
toolkit like this, and it had **no test at all**.

Worse: these two were the only things touching it, and they could never have
worked, so the dispatcher had been effectively unexercised since R071.

## The replacement

`wb_agent_run` reads commands from a `FILE*`, so a gate needs no fixture on
disk at all — it writes its own script, runs it, and asserts on the session
that comes out. Everything is self-provisioning and cleans up after itself.

23 checks across: argument handling; an empty script; a single command; a
sequence accumulating in order; the edit-graph lifecycle; unknown commands;
failure propagation; comments and blank lines; and an over-long line against
the 2048-byte buffer.

Measured behaviour it pins down:

| script | result |
|---|---|
| `""` | rc=0, session untouched |
| `marker 2.5 intro` | 1 marker at **2.500s** (seconds, not samples) |
| three markers | 3 markers, **in script order** |
| `edit-add-track` before `edit-new` | rc=−1 (no graph) |
| unknown command | **rc=−1** |
| good / bad / good | rc=−1, but **both valid markers still applied** |

The last two matter most for a scriptable interface. An unknown command must
**not** be silently accepted — otherwise a typo in a production script does
nothing and still reports success. And the run is deliberately **not
transactional**: a caller that discarded its work on rc≠0 would lose the
commands that did work.

## A defect the gate found in itself

My first version asserted that `edit-add-track` with no graph returns −1. It
returned **0**, and the output said why:

```
edit-add-track: 1 'Video'
```

`src/wb_agent.c` holds

```c
static wb_edit_graph *g_agent_edit = NULL;
```

The edit graph is **process-global**. It outlives `wb_engine_destroy` and every
`wb_session_create`, so:

- the "no graph" ordering constraint is enforced only on the very *first* edit
  command in the process;
- two sessions in one process share one graph.

This is now **asserted by check 10** — `KNOWN DEFECT: the previous session's
graph is still reachable`. Asserting a defect is how it stays visible; if
`g_agent_edit` is ever made per-session that check **fails**, which is the
signal to delete it.

It also invalidated a second assertion: the "good / bad / good" script used
`edit-add-track` as its failing line, which by then *succeeded* because of the
leak, so the run reported rc=0. An unknown command — which always fails — is
used instead.

## Coverage: 4 of 119

```
commands in dispatcher : 119
exercised by the gate  : 4    marker, edit-new, edit-add-track, edit-add-clip
UNEXERCISED            : 115
```

That number is printed by the gate and asserted as a floor, so it cannot
quietly go down. A coverage figure nobody checks only ever gets worse.

## Mutation: 6/6

| mutant | gate |
|---|---|
| M1 dispatcher ignores the command | 19 / 4 |
| M2 a command's numeric argument dropped | caught |
| M3 unknown command accepted silently | caught |
| M4 a failing line does not affect the return value | caught |
| M5 the run aborts at the first failing line | caught |
| M6 `wb_agent_run`'s NULL checks removed | caught |

One earlier draft of M7 was a **no-op mutant** (it renamed a variable and
changed nothing) and would have been reported as a miss for the wrong reason.
It was cut rather than counted.

---

## Not done

- **115 of 119 commands are still undriven**, including the ones most likely
  to matter for a video toolkit: `export`, `edl`, `fcpxml`, `chapters`,
  `export-queue-*`, the colour-space conversions, the tonemap modes, and the
  audio FX block. This gate establishes that the dispatcher is *testable* and
  that the plumbing (argument handling, ordering, error propagation) is sound;
  it does not make the surface covered.
- **`g_agent_edit` is still process-global.** The defect is documented and
  asserted, not fixed. Making it per-session means threading the graph through
  the session or the engine, which touches every `g_agent_edit` reference.
- **The two old debug programs are left on disk.** `tools/test_mv.c` and
  `tools/test_export_mv.c` are untouched; deleting someone's work is not a
  repair, and `test_export_mv` is still a usable manual probe for the exporter
  if a script is ever supplied. They are simply no longer gates.
- The suite's **remaining four failures** are still unmeasured:
  `test_autoreframe`, `test_sampler_inst`, `test_stem_split`,
  `test_youtube_upload`.
