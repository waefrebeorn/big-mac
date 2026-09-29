# R184 — a gate for the build system, written wrong twice first

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors
**New:** `tools/test_makefile_rules.c`, `make test_makefile_rules`
**Mutation:** 4/4 — **GATE IS LOAD-BEARING**
**Full suite:** 27 gates, all green

R183 ended with the Makefile holding a recipe with no target that had silently
overridden a correct rule for years, with no tool complaining. This cycle
builds the instrument that would have caught it.

---

## make does not report this

The obvious move is to ask make. I tried, and it does not help:

```
$ make --warn-undefined-variables -n test
Makefile:116: warning: overriding commands for target `.../module_mac.mm.o'
Makefile:24:  warning: undefined variable `SAN'
```

Re-inserting the R183 orphan verbatim produces **no warning at all**. make's own
diagnostics do not cover this class, so the check has to be written.

## What the orphan actually does

The important part is not that the recipe is unattached. It is what make does
with it. A blank line and a comment do **not** end a rule, so the orphan became
a second line *inside the preceding target's recipe*:

```make
build/wb_sentence_mix: build/tools/wb_sentence_mix.o $(CORE_OBJS)
	$(CXX) $(CXXFLAGS) $(INC) -o $@ $^ -lm $(LIBS)     <- correct
                        # a comment, which does not break the rule
	$(CC) $(CFLAGS) -o $@ $< -lm                      <- R183 orphan
```

**Both lines run, in order.** The second one writes the same `-o $@`, so the bad
single-file link clobbers the good one. That is the real signature, and it is
what the gate checks: *a recipe containing two lines that each write `-o $@`.*

## The gate was wrong twice before it was right

**Draft 1** reported `0 rules, 2 checks` and **passed the exact input that
caused R183**. I had reset the current target on comment lines — the very thing
that makes the orphan invisible.

**Draft 2** reported **185 false failures on the clean Makefile**. Two bugs:

- It treated *space*-indented lines as recipes. Only TAB indents a recipe in
  make; `ifeq` blocks are conventionally space-indented, so 15 variable
  assignments became "orphans".
- It checked `$<` / `$^` against the target *name* rather than the prerequisite
  *list*, so every single-prerequisite target looked like it had none.

**Draft 3** still failed the clean Makefile 11 times: it skipped any target
containing `$`, which threw away the pattern rules `$(BUILD)/%.o: %.mm` — real
rules with real recipes.

Each failure was caught by running the gate against the *clean* Makefile, which
is the only control that matters. A gate that cannot fail on the defect it names
is not a gate, and neither is one that fails on correct code.

## What it checks now

```
Makefile structural audit: Makefile
  1622 lines, 460 targets, 463 recipes, 35 continuations
  [PASS] no target carries two recipes
  [PASS] every $< / $^ recipe has prerequisites
  [PASS] no recipe links the same target twice
3 checks, 0 failures
```

| mutant | expected | result |
|---|---|---|
| clean Makefile | PASS | **PASS** |
| M1 — the R183 orphan, verbatim | FAIL | **FAIL** (`clobber`, L513) |
| M2 — target defined twice with recipes | FAIL | **FAIL** (`silently overridden`) |
| M3 — `$<` with no prerequisites | FAIL | **FAIL** (`expand to nothing`) |

**4/4. The gate is load-bearing.**

M1 is inserted at the real line it occupied in `HEAD`, in a copy of the real
Makefile, not into a toy fixture.

## The theme, thirteenth cycle

**An instrument is only an instrument once it has been shown to fail.**

R181's ASan gate was mutation-tested before I believed it. This one was not, and
the first version passed the exact defect it was written for. The second failed
on 185 pieces of correct code. Only the third — after being forced through the
clean Makefile as a control and through the real orphan as a mutant — is worth
anything.

The two bad drafts were not wasted work; they were the only reason draft 3 is
trustworthy. But the check that would have caught them is the one I did not write
first: **run the new gate against the thing it is meant to protect, and require
it to pass, before believing any of its output.**

Same shape as R183's own lesson, one level up. R183's Makefile defect was a
rule that looked right and did something else. My draft-1 gate looked right and
did nothing.
