# Dead-code triage + Makefile pattern-rule migration — research findings

All claims below were verified on this repo (big-mac, 288 `src/*.c`, 278 in `CORE_SRCS`).
Evidence commands are reproducible from the repo root.

---

## 0. The three tools that actually answer "dead vs. accidentally excluded"

**A. Undefined-symbol cross-reference (`nm -u` vs `nm -g --defined-only`).**
This is the highest signal/cost ratio and is what settles the current 10 orphans.
It is exact for *direct* calls and fully immune to grep false positives from comments,
strings, or the definition itself.

```sh
# 1. every symbol each orphan defines
nm -g --defined-only build/src/wb_atmos.o
# 2. which objects in the link reference it
for o in build/src/*.o; do nm -u "$o"; done | grep _wb_atmos_process
```

Result for the 10 orphans (`wb_3d_edit wb_analysis wb_atmos wb_expression wb_mpe
wb_pdc wb_podcast wb_restoration wb_saturation`): **zero** undefined references from
any of the 277 CORE objects, *except* `wb_saturation` whose 4 symbols are referenced
by `wb_unit.o` — because `wb_sat_simd.o` happens to satisfy them with the same names.
This is the trap: **a name reference is not a file reference.** `wb_sat_*` is reached
through a registration table (`UNIT("saturation", wb_sat_create, …)` in `src/wb_unit.c:67`),
so the *file* looks dead to grep but the *symbol* is live.

**B. Linker dead-strip as the ground truth (`-Wl,-dead_strip`, macOS; `--gc-sections` + 
`-ffunction-sections -fdata-sections` on ELF).** Measured on the real `wb_render` link:

| link | size | orphan symbols in binary |
|---|---|---|
| CORE only, `-dead_strip` | 2,787,232 B | 0 |
| CORE + 8 orphans, `-dead_strip` | 2,787,232 B | 0 |
| CORE only, no dead-strip | 27,344,736 B | — |
| CORE + 8 orphans, no dead-strip | 27,366,800 B | 48 |

Byte-identical ⇒ the 8 orphans contribute **nothing** to the shipped binary. `-dead_strip`
alone is coarse (one section per object without `-ffunction-sections`), so rebuild with
`-ffunction-sections -fdata-sections` for per-function granularity. On Mach-O the GC roots
are `-u`/`-e` symbols, symbols with `N_NO_DEAD_STRIP`/`ReferencedDynamically`, and
`S_ATTR_NO_DEAD_STRIP` sections (maskray.me/blog/linker-garbage-collection) — that is why
the current link has no dead-strip at all and ships 27 MB.

**C. `ld64 -map` / `ld -Map` / `--print-gc-sections`** answers "which archive members
were actually pulled in" and "which sections were discarded" without re-running anything.
Use it to diff the symbol table of the binary against the object list, which catches
reachability-only-via-registration cases that `nm -u` shows as reachable anyway.

**Tools that do *not* answer this question:**
- **ctags/cscope** — index-level navigation. `cscope -c -L` gives you "who calls X" fast
  over 288 files, but it has no notion of the link, so it reports the same false
  "zero callers" that grep does. Use it as the *input* filter, never as the verdict.
- **include-what-you-use / clang-tidy** — solve header hygiene and include ordering.
  Useless for TU-level deadness; it never sees the link.
- **LTO** (`-flto`, LLVM's `computeDeadSymbolsWithConstProp`) is the only tool that can
  *prove* deadness through function pointers, because it can see the actual pointer
  values. That is also why it is dangerous as a triage tool: it will delete your
  registration tables' targets if it can't prove they are stored. For an audit, prefer
  link-time dead-strip; for shipping, prefer adding `-ffunction-sections -fdata-sections`
  and keeping symbols.

---

## 1. Standard safe procedure for removing dead code

The order matters. Each step is a *reversible* filter; do not skip ahead.

1. **Establish the invariant first.** Before deleting anything, make sure the build
   reproduces from clean and that a test gate passes. In this repo: `make all` green,
   and record which `test_*` targets currently pass (`make -k test_*` one at a time —
   `make -k test_*` as a single goal does *not* run them all; each is its own target).
2. **Classify by reachability evidence, not by opinion.** For each candidate file produce
   one line: `nm -g --defined-only` symbol list + `nm -u` reverse-reference count across
   the *actual link line* (not the whole tree — this repo has `tests/` and `tools/` that
   reference the orphans and would flip the verdict).
3. **Enumerate the four "invisible reachability" channels explicitly** and prove each is
   closed for the file:
   - *function-pointer tables* → grep for the symbol inside a struct initializer /
     designated initializer. Here: `UNIT(...)` macro in `src/wb_unit.c`, plus
     `wb_unit_register()` calls. Also `wb_ofx_plugin_builtin.c` (OFX entry points) and
     VST3 `getFactory()`.
   - *weak symbols* → `grep -rn '__attribute__((weak))' src/ include/`; found
     `src/wb_agent.c:166 wb_agent_perf_target()`. A weak def is a legal *override* point;
     deleting it can silently demote a call to a stub rather than fail the link.
   - *constructors / init arrays* → `grep -rn '__attribute__((constructor))'` — zero hits
     here, so no `__attribute__((used))` escape hatch is being used either (only one
     `__attribute__((unused))`, `src/wb_ai_mix.c:137`).
   - *string-driven dispatch* → `grep -rn '"saturation"' src/`. The `wb_unit_find()` path
     resolves by **string id**, so a unit can be live with no C-level caller at all.
4. **Prove it with a throwaway link, not with reasoning.** Append the orphan objects to
   the real link line (`make -n build/wb_render | tail -1` gives the exact command) and
   link to `/tmp`. This is non-destructive and catches the duplicate-symbol case exactly:
   adding the 8 orphans links clean; adding `wb_saturation.o` fails with
   `4 duplicate symbols: _wb_sat_create/_wb_sat_destroy/_wb_sat_process/_wb_sat_set`.
5. **Measure the delta.** If the `-dead_strip` binary is byte-identical with and without
   the file, it is provably dead. If it *grows*, something reaches it and your analysis
   is incomplete — go back to step 3.
6. **Delete in a separate commit from any build change**, one file per commit, with the
   test-gate result in the message. If a later file turns out to be needed, reverting one
   commit is a 1-line diff.
7. **Do not delete the file — delete it from `CORE_SRCS` first, and keep the file.** An
   orphan removed from the build but still on disk and still passing its own `test_*`
   target is *recoverable* in one edit. `git rm` is not.

---

## 2. Delete-the-orphan vs. rename

**Delete the orphan when all of these hold:**
- the orphan's symbols are a strict subset (or identical set) of what the linked file
  already provides — i.e. it is a *superseded implementation*, not a *variant*;
- the linked file is the one with a passing test (`test_sat_simd` → 6/6 pass);
- the orphan has no test target of its own;
- the orphan's implementation is genuinely *older/worse*, not a scalar fallback worth keeping.

`wb_saturation.c` vs `wb_sat_simd.c` is exactly this: 50 lines of `tanhf()` scalar,
versus 128 lines of SSE2 polynomial tanh, same 4-symbol API, same struct layout, and the
SIMD one is the one in `CORE_SRCS`, referenced by `wb_unit.c`, and covered by
`tools/test_sat_simd.c` (which also asserts SIMD-vs-scalar agreement to 2.5e-2). →
**delete `wb_saturation.c`, do not rename.** Renaming to `wb_sat_scalar` would create a
second implementation nobody calls, i.e. exactly the dead code you're trying to remove.
Keep it only if you plan a runtime scalar/SIMD dispatch — and then it belongs behind
`#if !defined(__SSE2__)` in the *same* translation unit, not as a second exported symbol set.

**Rename when the two are semantically different** — different parameterization,
different algorithm class, or both are meant to be live (e.g. `wb_conv_reverb_*` FDN
reverb vs `wb_reverb_*` algorithmic reverb). Renaming a symbol that is *already
referenced* breaks callers silently in C (no mangling, no error). Rename only when you
have a `nm -u` reverse-reference list to update, and update the header decl in the same commit.

**Fix the build before touching the symbols.** Note `CORE_SRCS` contains
`src/wb_chromakey.c` **twice** (lines 39 and the tail block). Every target that links
`$(CORE_OBJS)` without deduplication is broken today: `make test_expression` fails with
`ld: 15 duplicate symbols … _wb_chromakey _wb_chromakey_pro _wb_keylight_pro …`.
`wb_daw`/`wb_render` survive only because their recipes use `$(filter %.o,$^)`-style or
explicit lists that happen to avoid it. That is a latent build bug, not a dead-code issue.

---

## 3. The 10 orphans, classified

| file | LOC | `nm -u` refs from CORE | own test target | verdict |
|---|---|---|---|---|
| wb_3d_edit | 355 | 0 | `test_3d_edit` 32/32 pass | **excluded on purpose** — a standalone-testable module, not dead. Add to `CORE_SRCS` only if the product is supposed to expose 3D edit nodes. |
| wb_analysis | 218 | 0 | `test_analysis` 9/9 pass | same |
| wb_atmos | 272 | 0 | `test_atmos` builds & runs | same |
| wb_podcast | 381 | 0 | `test_podcast` 22/22 pass | same |
| wb_restoration | 480 | 0 | `test_restoration` 6/6 pass | same |
| wb_mpe | 187 | 0 | `test_mpe` 9/9 pass | same |
| wb_pdc | 187 | 0 | `test_pdc` 16/16 pass | same |
| wb_expression | 103 | 0 | `test_expression` **link-fails** (the chromakey dup) | dead-or-unfinished; blocked by the `CORE_SRCS` dup fix |
| wb_saturation | 50 | 0 (names collide with sat_simd) | none | **delete** — superseded by wb_sat_simd |
| wb_conv_reverb | 255 | — | none | **broken source**: does not compile. `src/wb_conv_reverb.c:225` `uint3_t_chn_unused` typo, `error: use of undeclared identifier 'chn'`. Zero make references, zero test, zero callers. Delete or fix-then-wire. |

The dominant finding: **8 of the 10 are not dead code at all** — they are fully
implemented, fully tested modules that were deliberately kept out of the production
`CORE_SRCS` (probably to keep the 27 MB binary down), each reachable only from its own
`test_*` target. "Zero callers" was measuring against the wrong universe. The correct
question is not "is it dead" but "is it supposed to be in the product", and that is a
product decision, not a build fact. Only 2 of 10 are genuine build leftovers.

---

## 4. Migrating 190 hand-written targets to pattern rules

**The safe migration order (never rewrite a working build in one step):**

1. **Snapshot the dry-run.** `make -n all > /tmp/before.txt` and the same for every test
   target. After migration, `make -n` must be *byte-identical*. This is the only
   regression test that matters and it costs one command. (`make --warn-undefined-variables`
   and `make -d` for the noisy cases.)
2. **One pattern at a time, lowest-risk first.** Compile rules are already fine
   (`build/%.o: %.c`, `.cpp`, `.mm` at Makefile:33/37/45, plus 2 explicit double-extension
   rules at 41/50 — the classic `%` double-suffix case, correctly handled with explicit rules).
   Do those first: add a static pattern rule and diff `make -n`.
3. **Fix the dependency-file inclusion before touching anything else.** Line 1326 is
   `-include $(wildcard build/*/*.d) $(wildcard build/*.d)`. That wildcard is
   **depth-limited to 2**: 405 of 415 `.d` files are included, the 10 uncovered ones are
   all `build/third_party/vst3sdk/**/*.d` at depth 3+. So editing a VST3 SDK header does
   not rebuild its 12 objects — a real, currently-live incremental-build bug.
   Fix: `DEPS := $(shell find build -name '*.d')` or `$(shell cd build && find . -name '*.d')`,
   `-include $(DEPS)`. Note `-MP` is already in `CFLAGS`, so deleted headers are phony-tolerated.
4. **Add a guard target** before refactoring anything: a `make check-build` that
   diffs `make -n` output against a committed golden file. Enforce it in CI.
5. **Then convert the test binaries.** 101 rules match `build/wb_test_X: tests/test_X.c …`
   and 41 already use `$(filter %.o,$^)`. This is the bulk of the win and the lowest risk,
   because those rules are near-identical.

**Why the naive pattern rule does not work (verified):**

```make
build/%.o: %.c
build/wb_test_%: tests/test_%.c build/%.o     # ← FAILS
```
```
make: *** No rule to make target `build/wb_test_foo', needed by `all'.  Stop.
```
All `%` in one pattern rule share **one** stem, so the target stem is `foo`, and the
prerequisite `build/%.o` becomes `build/foo.o` — which needs `foo.c`, which does not
exist. The real object is `build/src/wb_foo.o`, and the stem→path mapping
(`wb_test_mpe` ⇒ `wb_mpe`) is not something `%` can express. This is *the* reason 190
hand-written rules exist in C projects, and it is a real constraint, not laziness.

**The two forms that do work:**

```make
# (a) static pattern rule — stem taken from the prerequisite list
OBJS := foo bar
$(OBJS): build/%.o: src/%.c ;   # works for the COMPILE step

# (b) eval-generated explicit rules — the standard escape hatch, keeps $@/$^ exact
define TEST_RULE
build/wb_test_$(1): tests/test_$(1).c build/src/$(1).o $$(CORE_OBJS)
	$$(CXX) $$(CXXFLAGS) $$(INC) -o $$@ $$< $$(filter %.o,$$^) -lm $$(LIBS)
endef
$(foreach m,$(TEST_MODULES),$(eval $(call TEST_RULE,$(m))))
test_%: build/wb_test_%
	./build/wb_test_$*
```

`$(eval)` collapses 190 rules to one `define` + a module list, keeps `make -n` output
identical, and — critically — leaves each generated rule *independently overridable* and
visible in `make -p`. Prefer this over a genuine `%` pattern rule for anything whose
target name is not derivable from its inputs.

**Other classic footguns, ranked by how often they bite here:**

- **`$^` vs `$<` vs `$(filter)`**: in the existing test rules `$^` is a prerequisite list
  containing *both* the `.c` and the `.o`s. `$(CXX) … $^` would pass the `.c` as a link
  input. The repo already gets this right with `$<` + `$(filter %.o,$^)` in 41 rules;
  the 14 rules that use `$(CORE_OBJS)` *literally* in the recipe (Makefile:136, 187, 213,
  232, 457, 570, 603, 806, 848, 897, 904, 1031, …) are the ones that will break the
  moment `CORE_SRCS` gains a duplicate — see §2.
- **Order-only prerequisites** `| $(dir $@)` + `mkdir -p`: never make the directory a
  normal prerequisite, or every object rebuilds when the dir mtime changes.
- **`-include` vs `include`**: a missing `.d` must not be fatal. `-include` is correct;
  keep it.
- **Pattern rules are only a *last resort*** in the search order; an explicit rule always
  wins. Adding a `%` rule can therefore silently change behaviour of a target you did not
  intend to touch. `make -p` diff is the detector.
- **`$(wildcard)` is evaluated at parse time.** A file that does not exist yet is not in
  the list. This is exactly why the 10 VST3 `.d` files are missing until they happen to
  exist — the list is fine, the *pattern* is too narrow. Use `$(shell find …)`.
- **Default goal**: the first rule in the file is `all:` — good, but any refactor that
  moves a rule above it silently changes the default target.
- **`.PHONY` list is 1,400 characters of hand-maintained names** (Makefile:154) and is
  already missing several `test_*` targets. Derive it: `TEST_MODULES := $(notdir $(wildcard tests/test_*.c))`,
  `.PHONY: all clean $(addprefix test_,$(TEST_MODULES))`.
- **`build/%.o: %.c` with `%` matching a slash** works (verified: `build/src/sub/x.o` from
  `src/sub/x.c` builds fine, stem `src/sub/x`), but the stem then contains a directory,
  which breaks any rule that does `$(patsubst %/,%,$(stem))`-style munging. Keep object
  paths a pure mirror of source paths.
- **Parallel make (`-j`)**: the `mkdir -p $(dir $@)` in each recipe is safe; a shared
  `build/` `mkdir` in a separate order-only target is also safe. Mixing
  `$(shell find …)` for `DEPS` is safe because it only *reads*.

## Format strings that carry another language (R169 x2, R173 x1)

Any string passed to `printf`-family that ALSO contains `%` escapes belonging
to a second language is a format string at the first level.

This has now bitten three times. The pattern:

```c
snprintf(cmd, sizeof cmd,
    "%s -i "%s" ... | awk '{... END{printf "%.6f", v}}'",
    tool, path);
```

`snprintf` sees `%.6f`, consumes a vararg that does not exist, and substitutes
garbage into the shell command. awk then prints the literal `0.000000`. The
rendered result is *text*, not a number, and it parses as a valid reading.

- R169: missing `%s` arguments in `tools/build_instrument.c` and `mk_ytpmv_engine.c`.
- R173: `%.6f` belonging to awk, eaten by `snprintf`.

Rules:
1. A shell pipeline carrying awk, sed, or a Python regex is a format string.
   Escape the inner language's `%` as `%%`.
2. An unescaped `%%d` that receives a string is visible at runtime only.
3. Why it survives review: the C is correct, the shell is correct, the awk is
   correct. Only the BOUNDARY is wrong, and no single-language reading shows it.
4. Symptom to recognise: a numeric probe returns a suspiciously round constant
   (0.000000, 0.100000) on a file that demonstrably has content.

## A count of candidates is not a count of results (R182)

`wb_sample_slice` printed "4 segments written" and wrote ZERO, leaving an index
file containing only its header. The loop had a length guard
(`if (len < sr/50) continue;`) and the summary reported `n_seg` - the number of
CANDIDATES - rather than the number actually written.

It is in the default `all:` target, so this has been wrong since it was added,
on every material tried (a real library sample and a synthetic 120 BPM loop).

Two rules:
- A summary that says "N written" must count the writes, not the intentions.
- A tool in the default build target that produces nothing is not working. It
  needs a gate like any other, and its output needs to be checked, not its exit
  code. `wb_sample_slice` exits 0 having written no files.

The underlying slicer (a median x 2.0 energy threshold) finds only short
candidates on sustained material. That is a separate defect and is NOT fixed
here - only the false report is. Recorded rather than half-fixed.

## An orphaned recipe silently overrides a real rule (R183)

The Makefile carried a recipe with no target, for years:

    # ---- R154 YTPMV project model + video director ----
        $(CC) $(CFLAGS) -o $@ $< -lm          <- no target line above it

GNU make does not reject it. It attaches the recipe to whatever target it
deemed current and, because a rule with an explicit recipe wins over a
prerequisite-driven rebuild, it kept firing the ORIGINAL single-file link for
`build/wb_sentence_mix` long after the rule was correctly rewritten to link
`$(CORE_OBJS)`. The symptom was `Undefined symbols: _wb_wav_read_mono` from a
link line that provably did not match the Makefile on disk.

Two rules:
- After editing a Makefile, read back the RULE you changed and the lines
  around it. A string replace that consumes a target line can orphan the body.
- A link error whose command line does not match the Makefile means the
  Makefile is not the thing running. Check for orphans before anything else.

`git show HEAD:Makefile` had the same orphan, so this predates R183. It is
removed. The R154 comment remains; the rule it belonged to was already gone.

## A workaround outlives the thing it worked around (R185)

R177 built `test_wet_blend` around `fork()` because a stack overflow on this
platform takes the whole process down with SIGILL, and a gate that dies reports
nothing. R181 then built `make SAN=address`, which reports the overrun BEFORE
it happens and names the line.

Measured, both gates, all four R177 mutants:

| mutant | forked, no ASan | fork-free, no ASan | fork-free, ASan |
|---|---|---|---|
| M1 no chunk cap | caught (12 fail) | **DIED rc=-6** | **ASan stack-buffer-overflow, wbus_wet_blend.c:45** |
| M2 chunk too big | caught (12 fail) | **DIED rc=-6** | **ASan stack-buffer-overflow** |
| M3 no dry copy | caught (14 fail) | caught (14 fail) | caught (14 fail) |
| M4 wrong blend order | caught (5 fail) | caught (5 fail) | caught (5 fail) |

The fork-free gate WITHOUT ASan still dies on M1/M2 - exactly the failure mode
R177 documented. Under ASan it catches all four and names the line, with no
fork. The fork was a workaround for a missing instrument, and the instrument
now exists.

The fork is KEPT in `test_wet_blend` because that gate must run in the default
suite, and the default suite is not sanitized (293 objects, ~4 min). The
fork-free gate is `test_wet_blend_nofork`, with `test_wet_blend_nofork_asan`
for the instrumented build. A workaround is not wrong for outliving its cause;
it is wrong to stop looking for the cause.

Two traps hit while wiring the ASan target, both the R183 trap again:
- passing `$(BUILD)/...` from the parent hands the sub-make a goal for the
  WRONG tree, because the parent expands BUILD to `build` and the sub-make
  sets it to /tmp/wbasan;
- a target named `build/asan-X` does not become `$(BUILD)/asan-X`, so make
  reports it "up to date" without ever building it.
