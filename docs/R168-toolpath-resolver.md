# R168 — close the PITFALL 26 class in product code: one runtime path resolver

**Date:** 2026-09-29
**Machine:** Intel Core i5-4260U @ 1.40 GHz, 4 threads, 8 GB RAM, macOS 11.7.9
**Build gate:** `make` → 0 errors. `./build/wb_selftest` → **824 checks, 0 failures**.

---

## The finding

R167 named the next target with a count rather than a fix: **86 hardcoded
`"/Users/..."` paths across 27 files.** The same ffmpeg literal was re-declared
in five modules *and* in a public header, so any two of them could drift — and
two files already carried byte-identical hand-rolled resolvers, which is the
drift having happened.

Splitting the 86 by kind changed what the fix had to be:

| Kind | Count | Resolution |
|---|---|---|
| External tools (ffmpeg, ffprobe, whisper-cli, python3) | 51 | one `wb_tool_path()` |
| VST3 / user media scan dirs | 2 | `wb_vst3_user_dir()` |
| User asset roots (`ytpmv_assets`, sample dirs) | 40, all in `tools/` | next phase |

**Result: `src/` + `include/` now contain zero baked account paths.** The one
remaining grep hit is a comment in `wb_session.c` describing the R164 fix.

---

## What shipped

`include/wbus/wbus_toolpath.h` + `src/wb_toolpath.c`, in `CORE_SRCS`.
Resolution order, first hit wins:

1. `$WB_<TOOL>` — e.g. `WB_FFMPEG`
2. `$TOOL` — what the gates use
3. `$HOME`-relative locations this project has always used
4. common system paths
5. bare name, for the caller's `execvp` to resolve on `PATH`

Replaced:

- `FFmpeg_BIN` in the **public** header — was a baked literal every consumer
  inherited; now `wb_tool_path("ffmpeg")`
- 7 per-module shadowing defines (`WB_IMPORT_FFMPEG`, `WB_AGENT_FFMPEG`,
  `STT_FFMPEG`, `WHISPER_CLI`, `WHISPER_MODEL`, `WB_DELIVERY_FFMPEG`,
  `WB_CGI_FFMPEG`)
- 2 byte-identical hand-rolled `ffmpeg_path()` functions
- 5 inline ffmpeg command-string literals

### Two things the resolver deliberately does NOT do

**A model file is data, not a tool.** `wb_whisper_model()` returns `""` when
the model is absent rather than guessing a path — a wrong guess would silently
transcribe garbage. A tool falls back to `execvp`; a model has no such fallback.

**Homebrew's minimal ffmpeg is a last resort, not a peer.** The comment at each
old site stressed that the full-featured build is required for
blackdetect / silencedetect / select / concat / subtitles. The resolver keeps
`$HOME/.local/bin/ffmpeg` ahead of the homebrew candidates for that reason, and
records why.

---

## Three bugs found while building it

**1. Format/argument mismatch I introduced — a segfault.** Parameterizing a
command string means adding a `%s` *and* an argument. In `wb_compositor.c` and
`wb_delivery.c` I added the `%s` and missed the argument, so `fps` was consumed
as the tool path. `test_compositor` segfaulted. The compiler could not see it
(`-Wall` was already on) because the failure is at runtime. Found by running the
gate, not by reading the diff — and the same audit
(`clang -fsyntax-only -Wformat=2`) then found the second instance.

**2. Shared-static aliasing in my own resolver.** `wb_media_dir()`,
`wb_music_dir()`, `wb_documents_dir()`, `wb_desktop_dir()` and
`wb_vst3_user_dir()` all returned the *same* static buffer: the second call
overwrote the first caller's pointer, and every value still looked like a
plausible path. A debug print showed `media` returning the VST3 directory. Each
accessor now owns its buffer, and the gate asserts distinctness plus
post-call content.

**3. A pre-existing broken guard.** `wb_captions.c` had
`/* ---- config (override via -D) */#ifndef WHISPER_CLI` — the directive
swallowed by the comment on the same line, so the override never applied. (The
first comment I wrote to explain this contained `*/` and reproduced the same
bug one line down. Fixed.)

---

## The gate is load-bearing (PITFALL 16)

`tools/test_toolpath.c`, 18 checks. The assertions that matter are negative:
under a **different `HOME`**, no path may leak the original account. The old
hardcoded code cannot pass that under any circumstances.

Mutation-verified:

| Source under test | Result |
|---|---|
| **Fixed** | **18 checks, 0 failures** — child reports 0 leaks |
| **Mutant** — ffmpeg/ffprobe baked to an absolute account path | **1 failure**, child reports 2 leaks |

### A gate bug worth recording

The first version failed 2 checks on correct code. Not the resolver — the gate.
`fork()` copies the parent's memory, and the parent had already resolved
ffmpeg/ffprobe/whisper-cli, so the child inherited the populated cache and
reported the *parent's* answers. Three tools, three "leaks": the count matched
the number of tools the parent had touched, which is what gave it away.

Fix: the children `exec` instead of `fork`, giving a fresh cache. Two
consequences on macOS, both hit in practice:
- there is no `/proc/self/exe`, so the child locates itself by relative path
- a child writing to stdout gets interleaved with the gate's own output by
  `make`, so the count came back `-1`; results now go over a pipe fd passed in
  `argv`

**A negative test that shares process state with the parent measures the
parent.** The leak count has to come from a process that never saw the parent's
environment.

---

## Gate results (R168)

| Gate | Result |
|---|---|
| `make` | 0 errors |
| `wb_selftest` | 824 / 0 |
| `test_toolpath` | **18 / 0 (new)** |
| `test_compositor` | 291 / 0 |
| `test_video` | 28 / 0 |
| `test_video_tools` | 10 / 0 |
| `test_video_node` | 26 / 0 |
| `test_compositor_pro` | 8 / 8 |
| `test_ytpmv_composite` | 37 / 0 |
| `test_ytpmv_renderer` | 24 / 24 |
| `test_ytp_combo` | 19 / 19 |
| `test_captions` | 14 / 0 |
| `test_transcript` | 32 / 0 |
| `test_export_e2e` | `E2E_EXPORT_OK` |
| `test_voice_polish` | 15 / 0 |
| `test_ofx` | 13 / 0 |

**1359 checks, 0 failures across 15 gates.**

---

## Next target

**`tools/` still holds 84 occurrences across 24 files** — the `mk_ytpmv_*`
generators, `wb_daw.c`, and several gates. Two distinct problems there:

1. **Tools** (ffmpeg/ffprobe/python3 in generator command strings) — the same
   `wb_tool_path()` call applies. Straightforward.
2. **Asset roots** (`~/ytpmv_assets`, `~/Documents/ytpmv-samples`,
   `~/Documents/big-mac/test_media/...`) — these need
   `wb_asset_dir()` / `wb_samples_*_dir()`, which already exist, but each
   generator also hardcodes *specific filenames* inside those roots
   (`brian_09s.mov`, `ted_pizza_61s.mp4`). Those are a different question: a
   generator that names one file is not a generator, and the fix is a manifest
   or a directory scan, not a path resolver.

Recommend the tool half first (mechanical, gate-verifiable), then treat the
filename half as its own cycle with the manifests it implies.

Also still open from R167: `test_video_node` cannot exercise the `eof` latch,
because no input makes `wb_video_decoder_seek` fail. A truncated fixture or an
injected seek stub is needed before that fix is provable rather than merely
defensible.
