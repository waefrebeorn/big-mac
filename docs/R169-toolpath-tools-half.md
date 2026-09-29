# R169 — the tools/ half of the PITFALL 26 class

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors. `./build/wb_selftest` → **824 checks, 0 failures**.

---

## The finding

R168 closed the class in `src/` and left `tools/` at **84 occurrences across 24
files**, split into the two halves it predicted:

| Half | Count | Fix |
|---|---|---|
| External tool paths | 36 | `wb_tool_path()` — mechanical |
| Asset roots + sample filenames | 48 | `wb_asset_dir()` / `wb_samples_*_dir()`, or project-relative |

**Both are now closed. `tools/` contains zero live baked account paths** — the
two remaining grep hits are comments recording the R164/R168 history, which is
where they belong.

---

## What shipped

**Tool paths (36).** Six `#define` blocks, the inline command strings in
`wb_render.c`, `wb_daw.c`, `wb_analyze_clip.c`, and the four gate files. Three
more hand-rolled resolvers turned up while doing it — `mk_ytpmv_ffmpeg.c`,
`wb_analyze_clip.c`, and `wb_daw.c`'s own `ffmpeg_path` field — so the
duplication R168 predicted had spread further than the original count showed.

**Asset roots (10).** `wb_asset_dir()`, `wb_samples_audio_dir()`,
`wb_samples_video_dir()`, `wb_samples_oneshot_dir()` now back the depot defines
in `mk_ytpmv_{full,pro,v2,depot,e2e}.c` and `analyze_samples.c`.

**Project-relative (4).** `test_media/…`, `ref/amc2bvh/…` and
`assets/characters` ship *with the repo*, so they are anchored to the working
directory, not to `$HOME`. These were the worst of the lot: a path into one
account's checkout of the project, in a file that is itself in the project.

**A new accessor.** `wb_samples_root()` for `~/Documents/ytpmv-samples`,
overridable with `$WB_YTPMV_SAMPLE_ROOT`. It is separate from the asset depot
because they are different libraries, not two names for one.

**`bm_desktop.sh`.** The only non-C file. `$APP` now derives from the script's
own parent directory, so it works from any checkout; `cliclick` resolves via
`command -v` with a `$HOME` fallback, and the `click`/`type`/`key` cases now
fail loudly instead of silently doing nothing when it is missing.

---

## Four bugs, three of them mine

R168's format-string trap recurred immediately, because parameterizing a
command string means adding a `%s` *and* an argument, and I did the first half
three times before the audit caught it:

1. **`build_instrument.c`** — `"%s/%s"` with one argument.
2. **`mk_ytpmv_engine.c`** — two `%s`, one argument.
3. **`wb_ytpmv_render.c`** — I introduced an `SMP(...)` macro that does not
   exist, leaving `const char *paths[]` holding undeclared identifiers, and
   left two format strings short an argument. Rewritten with explicit buffers.
4. **Pre-existing:** `mk_ytpmv_engine.c:281` printed `rc=%d` with
   `output_path` — a pointer formatted as an integer, so a failure reported a
   garbage code and never named the file.

The audit that catches these is now a habit worth keeping: `clang
-fsyntax-only -Wformat=2` over every changed file, before the build. It found
all four in one pass, and it also found the subtler one:

**A Python regex inside a C string.** `mk_ytpmv_engine.c` builds a `python3 -c`
one-liner whose source contains `r'_midi(\d+)'`. That `%` was being consumed
by `snprintf` as a conversion, silently eating the `character` argument.
Escaping it to `%%` is the fix; the tell is that the format string and the
Python both "looked" correct.

**A NULL in a `sizeof` loop.** Rewriting `wb_analyze_clip.c`'s candidate list
to NULL-terminate it left `for (i = 0; i < sizeof c / sizeof *c; i++)` — which
now calls `access(NULL, X_OK)`. The loop bound has to test the pointer. The
whole function collapsed to two lines once it deferred to the shared resolver.

---

## Gate results (R169)

| Gate | Result |
|---|---|
| `make` | 0 errors |
| `wb_selftest` | 824 / 0 |
| `test_toolpath` | 18 / 0 |
| `test_compositor` | 291 / 0 |
| `test_video` / `_tools` / `_node` | 28 / 10 / 26 |
| `test_ytpmv_composite` | 37 / 0 |
| `test_ytpmv_renderer` | 24 / 24 |
| `test_ytp_combo` | 19 / 19 |
| `test_captions` / `test_transcript` | 14 / 0, 32 / 0 |
| `test_export_e2e` | `E2E_EXPORT_OK` |
| `test_agent` / `test_cgiexport` | 17 / 0, 6 / 0 |
| `test_voice_polish` / `test_ofx` | 15 / 0, 13 / 0 |

**1374 checks, 0 failures across 16 gates.**

Verified beyond the gates: `wb_analyze_clip` was run against a real clip
(`brian_09s.mov`) and returned a full analysis — 14 frames, 2 motion cuts, 2
onsets — so the rewritten resolver resolves a real tool in a real run, not
just at compile time.

---

## Next target

**The hardcoded sample manifest.** `wb_ytpmv_render.c` still names four files
(`brian_09s.mov`, `monkey_woo_1s.mov`, `ted_pizza_61s.mov`,
`bottle_explosion_53s.mp4`) and two generators name a fifth by its full title.
The *root* is resolved now, but the *contents* of the library are compiled in,
so adding a sample means editing C. `~/ytpmv_assets/INVENTORY.md` suggests an
index already exists — the natural fix is to have the renderers read a manifest
(or scan the directory) and map character → file at runtime.

That is a real design change rather than a path fix, so it is its own cycle.

Also still open from R167: `test_video_node` cannot exercise the `eof` latch,
because no input makes `wb_video_decoder_seek` fail.
