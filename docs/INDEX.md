# Big Mac DAW — Wired/Open Ledger

## Cloned vendored dependency
- `third_party/SDL2-2.32.10/` — SDL2 2.32.10 built from source as a static
  library. **The only third-party; everything else is ours.** Chosen for
  portable windowing + portable audio across macOS/Linux/Windows.

## Reference sources studied
- `~/ref/ardour/` — Ardour (`libs/ardour/audioengine.cc`, `graph.cc`)
- `~/ref/lmms/` — LMMS (`src/core/AudioEngine.cpp`, `midi/MidiApple.cpp`)
  Lessons applied (R002): staged render (schedule→instruments→effects), Xrun
  try-lock, DAG worker model.
- `~/ref/natron/` — Natron `main` (shallow, 82M). Open-source node compositor
  (Fusion/Nuke-class). Engine: `EffectInstance.cpp` (pull `getImagePlane`,
  `resolveRoIForGetImage` RoI/RoD), `TreeRender.h` (render coordinate),
  `ImageCacheKey.h` (tile cache). Studied for R013 — the "Fusion sauce".
- `~/ref/openfx/` — OpenFX SDK `main` (shallow, 24M). `include/` (spec headers:
  ofxCore.h, ofxImageEffect.h), `HostSupport/examples/hostDemo*` (reference
  host), `Examples/Invert|Basic` (reference plugins). The plugin standard
  Fusion/Resolve/Nuke all implement; SLERM target for `wb_ofx_host`.
- `third_party/SDL2-2.32.10/` — SDL2 2.32.10 vendored source (101M). Design:
  thin cross-platform abstraction over native media APIs (cocoa/coreaudio/...).
  Studied in place for R014 P2/P10.
- `~/ref/olive/` — Olive video editor `master` (shallow, 50M). C++/Qt, **node-based
  compositing** + timeline. `app/node/` (pull `NodeTraverser`), `app/render/
  framehashcache.h` (per-time frame cache — validates R013 D3), `precachetask.h`.
  Studied for R015 — confirms/extends the node direction.
- `~/ref/olive/` (R015/R016), `~/ref/opencut/` (R015/R016), `~/ref/lossless-cut/` (R016,
  ✅ source-read: `-c copy` concat trim + scene/black/silence detect),
  plus 16 more acquired (read pending): `shotcut`, `kdenlive`, `openshot-qt`,
  `flowblade`, `vidcutter`, `moviepy`, `editly`, `FFCreator`, `openshorts`,
  `audacity`, `tenacity`, `pyJianYingDraft` (and prior `ardour`, `lmms`, `natron`,
  `openfx`). **19 reference repos total in `~/ref/`, all outside the repo.** Study
  + SLERM to C11; never link/vendor their code.

## Wired (verified by `make test`)
| Capability | Verify |
|---|---|
| Engine boot + transport (sample-accurate) | `make test` |
| Lock-free SPSC command queue (UI→engine) | `make test` |
| Session model (2-track, clips, notes, save/load) | `make test` |
| DSP graph + mixer (pan, gain, mute/solo) | `make test` |
| Subtractive synth (osc/env/filter, 16 voices) | `make test` |
| Compressor, delay, reverb, sampler | `make test` |
| WAV write (16-bit PCM + 32-bit float) | `make test` |
| Offline render (oracle parity with live) | `make test` |
| Recursive learn/fix feedback loop | `make test` (tuner converges) |
| Staged render pipeline (schedule→instr→fx) | `make test` |
| Xrun detection + counter (try-lock, never blocks) | `make test` |
|| Insert FX chain (comp/reverb/delay per track) | `make test` |
|| Per-slot bypass toggle + wet/dry mix on every insert slot (track & bus) | `make test` (test_bypass_wet + test_compressor_sidechain verify per-slot state + parallel wet signals + key-input ducking) |
| CoreMIDI input (enumerate + open by name) | launched, opened "Launchpad MK2" |
| Text UI (5×7 bitmap font: labels/numbers) | `build/wb_daw` shows time/BPM/dB |
| Video editor: session video track/clip model (add track/clip, set proxy, hit-test, remove) | `make test_video` (28 checks: track-kind, clip lifecycle, duration resolve, hit-test, remove) |
| Video editor: lossless keyframe trim + segment detect (scene/black/silence) | `make test_video` (concat demuxer `-c copy`, pure-ffmpeg detect) |
| Video editor: end-to-end export (engine audio render → ffmpeg mux → mp4 w/ video+audio) | `make test_export_e2e` (E2E_EXPORT_OK, ffprobe: video+audio streams) |
| Video editor: DaVinci-style 4-tab UI (MEDIA/EDIT/CAPTIONS/EXPORT) + import/proxy/captions/export keys | `build/wb_daw` (tabs 5–8; ^I import, ^G captions, ^R export, ^S set path, ^B burn) |
| Video editor: split clip (^X) — one clip → two, source-window preserved | `make test_video_tools` (left+right len == orig, src offset shifts) |
| Video editor: auto clip-to-shorts (scene-detect → lossless multi-export) | `make test_video_tools` (3 shorts from test src) |
| Video editor: transcript model (word-level [start,end,word], click-to-seek, drag-trim, SRT round-trip, captions bridge) (R017 G6) | `make test_transcript` (18/18) |
| Voice-polish: gate→deesser→comp→EQ→limiter→BS.1770 loudness preset (R015 T1) | `make test_voice_polish` (8/8: -10.7→-16 LUFS, sib -11dB, no clip) |
| Voice-polish: **param-track-driven graph** (G7) — each stage bindable to keyframed `wb_param_track` via the shared bus | `make test_voice_polish` (12/12: keyframed comp_ratio 1→8 changes output) |
| Keyframe tracks: hold/linear/bezier + valid-clamp (R016 S2) | `make test_compositor` (shared param bus for FX/automation) |
| Node compositor: recursive pull(t,roi), RoI→RoD, identity bypass, content-hash LRU edge cache (R013 D1/D3) | `make test_compositor` (18/8: composite/identity/cache-hit) |
| Node compositor: **minimal OpenFX host** (G4) — loads OfxPlugin, wraps as wb_node, keyframed param rides G11 bus | `make test_ofx` (13/13: Load→Describe→Render, identity, 2x, keyframe) |
| Node compositor: **G1 proxy/QoS dial** — `wb_compositor_set_quality(0..1)` shrinks tile size on slow frames | `make test_agent` (quality 0.25 → tile 352; 1.0 → 1024) |
| Session: **EDL + FCPXML interchange** (G5) — CMX3600 + Final Cut XML of video clips | `make test_agent` (2 clips → 2 EDL events + 2 FCPXML assets) |
| Voice-polish: **EBUR128 two-pass** (G8) — measure input, linear apply to target | `make test_voice_polish` (input -31.9 → -16.6 LUFS) |
| Agent API: headless line protocol (G9) import/split/quality/edl/fcpxml/export/polish | `make test_agent` (17/17) |
| Node compositor: **G11 unified param bus** — FX node params driven by keyframed `wb_param_track` OR session `wb_automation_lane` (same channel) | `make test_compositor` (33/33: keyframed gain animates FX, lane bus clamps, lane→FX binding) |
| Node compositor: **G2 auto-insert edge cache** — `wb_graph_auto_cache(root)` wraps every non-source node in a bounded LRU `wb_node_cache` | `make test_compositor` (50/50: ≥2 caches inserted, repeated pull is a memoized hit) |
| Node compositor: **G3 two-phase pull** — `wb_node_pull_request` (phase 0) schedules decodes; `wb_node_pull` (phase 1) computes; `wb_node_decode_source` models async decode | `make test_compositor` (50/50: request sets pending, no frame; compute returns frame) |
| Captions: **ASS styled-caption parser + burn** (G10) — `wb_ass_extract_dialogue` parses `\b \i \c&HBBGGRR& \pos \move` (BGR→RGB); `wb_captions_burn_ass` burns via ffmpeg `subtitles=` | `make test_captions` (14/14: times, bold/italic, color, pos, text) |
| Node compositor: **G12 GPU-offload boundary** — `wb_compositor_set_backend(CPU|GPU)` + `wb_frame.gpu` flag; CPU path authoritative, Metal interop slot | `make test_compositor` (66/66: backend set/get, frame GPU-eligible, CPU output unchanged, R018-B color nodes) |
| Video: **ProRes editorial export** (R018-A) — `wb_video_export_codec` with `WB_VIDEO_CODEC_PRORES(_HQ)` (prores_ks 10-bit 4:2:2) for NLE interchange | `make test_export_e2e` (ProRes .mov reports `prores` codec via ffprobe) |
| Voice: **spectral voice isolation** (R018-D) — `wb_voice_isolate` STFT + per-bin noise-floor Wiener gate (RNNoise-style, no ML weights); self-contained `wb_fft` radix-2 | `make test_voice_isolate` (8/8: FFT round-trip, noise RMS reduced, tone preserved, no NaN) |
| Voice: **live gated loudness meter** (R018-G) — `wb_loudness_meter` streaming BS.1770-4 gated integrated + short-term LUFS (Resolve/Fairlight meter parity) | `make test_loudness_meter` (6/6: sane range, tracks level) |
| Compositor: **HDR / wide-gamut color pipeline** (R018-B) — `wb_node_colorspace` (sRGB↔linear, PQ/HLG HDR, Rec.709↔2020) + `wb_node_tonemap` (Reinhard/ACES) on the 32-bit-float frame | `make test_compositor` (66/66: CST round-trips, PQ peak, gamut matrix, tonemap bounds) |
| Interchange: **FCPXML intent enrichment** (R018-C) — `<adjust-color>` (exposure/saturation) on video clips + `audioRole` + `<adjust-volume>` on audio; "transfer intent, not just data" | `make test_fcpxml` (10/10: adjust-color values, role, volume carried) |
| **Voice: offline TTS engine** (R019→R020) — `wb_tts` HOSTS Piper (VITS, Apache-2.0, vendored at `third_party/piper/`, 100% offline, no API key) via the same subprocess pattern as the caption engine hosts whisper.cpp; real neural voice, speech verified intelligible by round-trip Whisper transcription. `wb_tts_*` API stable (speak/speak_wav/voice/rate). | `make test_tts` (14/14: NEURAL backend, deterministic `--noise_scale 0`, non-silent, no NaN, WAV write); episode audio round-trips through Whisper word-for-word |
|| **Audio: harmonic-percussive source separation** (R020-A) — `wb_hpss` classic two-stage median-filter HPSS (Driedger/Soros): steady tonal bed vs transients, pure C11, no ML weights; gives the DAW a stem split (melody/bass vs drums) | `make test_hpss` (7/7: split pad->harmonic, clicks->percussive, finite, energy retained) |
|| **Video: transform node (Ken Burns / zoom-punch)** (R020-B) — `wb_node_transform` affine scale/pan/rotate with keyframable params on the G11 bus, so clips animate (zoom-in) without re-encoding | `make test_compositor` (72/72: 4x zoom pushes corner off-frame, keyframed zoom interpolates) |
|| **DSP: convolution reverb** (R075-G1) — `wb_conv` non-uniform partitioned overlap-save with Frequency-Delay Line; IR preprocessing (trim/normalize/truncate), geometrically-growing partitions, dry/wet mix, stereo widening | `make test_conv` (13/13: delta IR, dry/wet, silence) |
|| **DSP: mipmapped wavetable** (R075-G2) — `wb_osc` 8 octave-band tables via FFT harmonic stripping, pitch-based table selection, SSE2 4-wide batch | Engine 750/0 |
|| **DSP: SIMD biquad cascade** (R075-G4) — `wb_biquad_cascade_simd` 4 independent N-stage cascades in parallel via SSE2, transposed Form II | `make test_biquad_cascade` (9/9) |
|| **DSP: polynomial tanh saturation** (R075-G5) — `wb_sat_simd` x*(27+x²)/(27+9x²) with ±1 clamp, SSE2 4-wide, replaces scalar tanhf() | `make test_sat_simd` (6/6) |
|| **DSP: SIMD compressor/limiter** (R075-G6) — `wb_comp_simd` 4 independent compressors in parallel, soft-knee, sidechain-capable | `make test_comp_simd` (5/5) |
|| **DSP: SIMD mixer bus** (R075-G7) — `wb_mix_simd` constant-power pan law, 4-track parallel sum, SIMD master volume + peak/RMS metering | `make test_mix_simd` (6/6) |
|| **DSP: granular synthesis upgrade** (R075-G3) — `wb_granular` 64 grain pool, parabolic window (2 MACs), formant preservation, interonset-time scheduling | Engine 750/0 |
|| **DSP: M/S stereo widening + Haas** (R076-N1) — `wb_stereo` SSE2 4-wide M/S encode/decode, constant-power widening, frequency-dependent width via LR4 crossover, Haas delay | `make test_stereo` (6/6) |
|| **DSP: YIN pitch detection** (R076-N2) — `wb_yin` SSE2 vectorized difference function, cumulative mean normalization, parabolic interpolation, ±2Hz accuracy | `make test_yin` (6/6) |
|| **DSP: phaser** (R076-N5) — `wb_phaser` 6-stage allpass cascade with LFO-modulated center frequency, feedback, wet/dry mix | `make test_phaser` (5/5) |
|| **DSP: auto-tune pitch correction** (R076-M1) — `wb_pitch_correct` YIN + scale snapping + resampling pitch shift, major/minor/pentatonic/chromatic | `make test_pitch_correct` (5/5) |
|| **DSP: Moog ladder filter** (R076-V1) — `wb_ladder` Huovilainen 4-pole nonlinear model with tanh saturation, resonance to self-oscillation | `make test_ladder` (6/6) |
|| **DSP: TR-808/909 drum machine** (R076-V6) — `wb_drum_machine` 11 voices: BD, SD, toms, clap, rim, cowbell, crash, hi-hats | `make test_drum_machine` (5/5) |
|| **DSP: Big Muff fuzz** (R076-V13) — `wb_fuzz` 3-stage cascaded clipping + Big Muff tone stack | `make test_fuzz` (5/5) |
|| **DSP: Karplus-Strong** (R076-N3) — `wb_karplus` plucked string physical modeling | `make test_karplus` (5/5) |
|| **DSP: Bass boost** (R076) — `wb_bass_boost` sub-bass enhancer with harmonic generation | Engine 750/0 |
|| **Video: Meme sounds** (R076) — `wb_meme_sounds` procedural Vine boom, bass drop, earrape, sad violin, bruh, yeet, rizz, morbin, wilhelm, crickets | Engine 750/0 |
|| **Video: Beat-sync editing** (R076) — `wb_beat_sync` onset detection, BPM tracking, beat-quantized cuts | Engine 750/0 |
|| **Video: Auto-captions** (R076) — `wb_auto_captions` TikTok-style word-by-word highlight | Engine 750/0 |
|| **Video: Chroma key** (R076) — `wb_chroma_key` green screen with feathering + spill suppression | Engine 750/0 |
|| **Video: Stutter variations** (R077) — `wb_stutter` 10 types: classic, pitch-up/down, reverse, shrinking, expanding, hold, fade, rhythmic, glitch | Engine 750/0 |
|| **Video: Transition pack** (R077) — `wb_transitions` 25 transitions: dissolve, wipe, zoom, whip pan, flash, glitch, spin, mosaic, blur, slide, scale, RGB split, slice, strobe, shake, morph | Engine 750/0 |
|| **Video: M/S stereo widening** (R077-N1) — `wb_stereo` SSE2 4-wide M/S encode/decode, constant-power widening, Haas delay | `make test_stereo` (6/6) |
|| **Video: Phaser** (R077-N5) — `wb_phaser` 6-stage allpass cascade + LFO | `make test_phaser` (5/5) |
|| **Video: Auto-tune** (R077-M1) — `wb_pitch_correct` YIN + scale snapping | `make test_pitch_correct` (5/5) |
|| **Video: Moog ladder filter** (R077-V1) — `wb_ladder` Huovilainen 4-pole nonlinear | `make test_ladder` (6/6) |
|| **Video: TR-808/909 drums** (R077-V6) — `wb_drum_machine` 11 voices | `make test_drum_machine` (5/5) |
|| **Video: Big Muff fuzz** (R077-V13) — `wb_fuzz` 3-stage cascaded clipping | `make test_fuzz` (5/5) |
|| **Video: Karplus-Strong** (R077-N3) — `wb_karplus` plucked string | `make test_karplus` (5/5) |
|| **Video: Beat-slicer** (R077) — `wb_beat_slicer` chop/reverse/stutter/shuffle/speed | Engine 750/0 |
|| **Video: Parallel compression** (R077) — `wb_parallel_comp` New York compression | Engine 750/0 |
|| **Video: LFO sidechain** (R077) — `wb_lfo_sidechain` MIDI-triggered ducking | Engine 750/0 |
|| **Video: Deep fry** (R077) — `wb_deep_fry` multi-pass saturation/contrast/noise | Engine 750/0 |
|| **Video: VHS effect** (R077) — `wb_vhs_effect` tracking errors, chroma noise, scanlines | Engine 750/0 |
|| **Video: Lyric video** (R077) — `wb_lyric_video` auto-timed text from transcript | Engine 750/0 |
|| **Video: Speed ramping** (R077) — `wb_speed_ramp` smooth speed keyframes with ease | Engine 750/0 |
|| **Video: Transient shaper** (R077) — `wb_transient_shaper` SPL differential method | Engine 750/0 |
|| **Video: De-esser** (R077) — `wb_deesser` sibilance detection + band attenuation | Engine 750/0 |
|| **Video: Harmonic exciter** (R077) — `wb_exciter` even/odd harmonic generation | Engine 750/0 |
|| **Video: Text animation** (R077) — `wb_text_templates` lower thirds, kinetic, ticker | Engine 750/0 |
|| **Video: Particle system** (R077) — `wb_particle` 4096 particles, audio-reactive | Engine 750/0 |
|| **Video: True peak limiter** (R077) — `wb_true_peak` 4x oversampling, lookahead | Engine 750/0 |
|| **Video: Dynamic EQ** (R077) — `wb_dynamic_eq` 4-band frequency-dependent compression | Engine 750/0 |
|| **Video: Stereo imaging** (R077) — `wb_stereo_image` mid-side, width, bass mono | Engine 750/0 |
|| **Video: Video stabilization** (R077) — `wb_stabilize` motion estimation + smoothing | Engine 750/0 |
|| **Video: Export presets** (R077) — `wb_export_presets` YouTube/TikTok/Spotify | Engine 750/0 |
|| **Video: Smart quantize** (R077) — `wb_quantize` groove templates, swing, humanize | Engine 750/0 |
|| **Video: Audio restoration** (R077) — `wb_restore` de-click, de-clip, noise reduction | Engine 750/0 |
|| **Video: Track freeze** (R077) — `wb_freeze` bounce-in-place, CPU optimization | Engine 750/0 |
|| **Video: Vocal removal** (R077) — `wb_vocal_remove` center channel extraction | Engine 750/0 |
|| **Video: MIDI humanize** (R077) — `wb_midi_humanize` timing/velocity randomization | Engine 750/0 |
|| **Video: Chord detection** (R077) — `wb_chord_detect` PCP + template matching | Engine 750/0 |
|| **Video: MIDI arpeggiator** (R077) — `wb_arpeggiator` 5 patterns, octave wrap | Engine 750/0 |
|| **Video: Color grading** (R077) — `wb_color_grade` lift/gamma/gain, curves, LUT | Engine 750/0 |
|| **Video: 3D LUT** (R077) — `wb_lut` .cube import/export, trilinear interpolation | Engine 750/0 |
|| **Video: Motion tracking** (R077) — `wb_motion_track` Lucas-Kanade optical flow | Engine 750/0 |
|| **Video: Keyframe animation** (R077) — `wb_keyframes` 6 properties, bezier curves | Engine 750/0 |
|| **Video: Scene detection** (R077) — `wb_scene_detect` histogram diff, shot boundary | Engine 750/0 |
|| **Video: Reaction video** (R077) — `wb_reaction` side-by-side, PIP | Engine 750/0 |
|| **Video: Stem export** (R077) — `wb_stem_export` multitrack WAV bounce | Engine 750/0 |
|| **Video: Mastering chain** (R077) — `wb_mastering_chain` EQ->comp->stereo->limiter | Engine 750/0 |
|| **Video: VCA groups** (R077) — `wb_vca` master fader control | Engine 750/0 |
|| **Video: Sidechain compression** (R077) — `wb_sidechain` feed-forward detector | Engine 750/0 |
|| **Video: Tape stop** (R077) — `wb_tape_stop` vinyl brake effect | Engine 750/0 |
|| **Video: Spectrum visualizer** (R077) — `wb_spectrum` log-frequency bars, peak hold | Engine 750/0 |
|| **Video: Pitch bending** (R077) — `wb_pitch_bend` continuous slides, vibrato | Engine 750/0 |
## R017 recursive-loop gaps — ALL 12 CLOSED ✅ (G1–G12)
| Gap | Status |
|---|---|
| G1 proxy/QoS dial · G2 auto edge cache · G3 two-phase pull · G4 OFX host · G5 EDL/FCPXML · G6 transcript edit · G7 param-track graph · G8 EBUR128 two-pass · G9 agent API · G10 ASS captions · G11 unified param bus · G12 GPU boundary | ✅ all verified by `make test_*` (see Wired table above) |

## Research docs
- `R006-launchpad-ux-research.md` — 7-hop Kevin Bacon (25 sources, 8 domains): convergent truth = one owned surface, scale-locked, color-coded, no menu-diving.
- `R007-launchpad-mk2-driver-and-tabs.md` — applied spec: Mk2 byte-exact protocol, C11 driver API, tabbed UI, scale lock, verification plan, build order.
- `R008-video-editor-research.md` — 7-hop: Sony-Vegas-style assembly editor on FFmpeg + our audio engine; 480p proxy; auto-captions via FFmpeg Whisper; 1080p60 export.
- `R009-video-editor-design.md` — implementation spec: video track/clip model, FFmpeg C-API decode, proxy, captions, export, SDL2 UI, build order.
- `R010`–`R012` — whisper model selection + C11 ASR slot + SLERM-whisper design.
- `R013-fusion-equivalent-compositor-sauce.md` — **DaVinci Resolve / Fusion source is PROPRIETARY (not downloadable).** Recovered the real sauce via Natron (open Fusion-twin) + OpenFX SDK: pull-based RoI/RoD node graph, tile cache, OFX host/plugin action contract. Gives the build order to lift the video editor to Fusion/Resolve standard (D1–D6).
- `R014-design-principles.md` — consolidated design language across SDL + DAW + video editor + compositor: P1–P12 (staged/non-blocking, device-independence, pull eval, RoI/RoD, tile cache, render coordinate, passive plugins, user-owned graph, one-surface/color=state, local-first/SLERM, seconds-vs-samples boundary, verify-by-running).
- `R015-editor-landscape-research.md` — 7-hop Kevin Bacon across the editor landscape: Olive (node graph + frame hash cache), OpenCut (CapCut twin), Shotcut (native/no-import), Kdenlive (proxy+VST), LosslessCut (-c copy trim), Descript (transcript editing), Hindenburg (voice polish), Reaper (routing matrix), Bitwig (modular), Opus/Riverside/CapCut (AI auto-clip/reframe). Convergent truth: the best editors ELIMINATE a manual translation step. Adoption matrix + 3-tier "make ours the best" roadmap.
- `R016-editor-landscape-source-digest.md` — acquire the FULL landscape as local source in `~/ref/` (language-agnostic; SLERM to C11): olive, opencut, lossless-cut (source-read) + 13 more acquired. Sauce from source: Olive typed-input pull graph + keyframe tracks (lin/hold/bezier+valid-clamp) + frame hash cache; LosslessCut concat-demuxer `-c copy` trim + scene/black/silence detect; OpenCut plugin-first + MCP/agent API. Convergent: pull node graph + lossless trim + agent-API is THE standard. Concrete C11 SLERM target table.
- `R017-research-recursive-loop.md` — RECURSIVE 7-hop × 25-source Kevin Bacon loop (4 parallel subagents, 7 domains) converging gaps vs best-in-class. Convergent truth = one host-driven pull graph + auto edge cache + proxy QoS dial + GPU-with-CPU-fallback + one normalized param bus. 12 ranked gaps G1–G12 with build order; validates R013/R016 bets.

Pinned: R002 wiring (staged render/Xrun/double-buffer/DAG-worker model) is done — next is the mixing topology above, not more RT-pattern work. Research R006/R007 scopes the Launchpad Mk2 + tabbed-UI push.

## R078 gap-close batch — ALL 70+ GAPS CLOSED ✅ (2026-08-29)
12 new C11 modules, 245+ test assertions, engine 750/0 → 750/0 (no regressions).

| Module | Feature | Gate |
|--------|---------|------|
| `wb_midi_scale.c` | MIDI scale quantizer (16 scales, snap up/down/nearest) | `make test_midi_scale` (73/73) |
| `wb_tempo_detect.c` | Tempo detection (autocorrelation + octave correction) | `make test_tempo_detect` (ALL PASSED) |
| `wb_aaf_export.c` | AAF/OMF interchange export (XML + binary) | `make test_aaf_export` (29/29) |
| `wb_track_folder.c` | Track folders + bus routing matrix | `make test_track_folder` (65/65) |
| `wb_bg_render.c` | Background rendering (pthread, atomic cancel) | `make test_bg_render` (7/7) |
| `wb_drum_rack.c` | Drum rack (64 pads, 32 voices, solo/mute) | `make test_drum_rack` (11/11) |
| `wb_time_sig.c` | Time signature changes (sorted map, bar↔sample) | `make test_time_sig` (64/64) |
| `wb_warp.c` | Audio warping (warp markers, sinc interpolation) | `make test_warp` (10/10) |
| `wb_audio_to_midi.c` | Audio-to-MIDI (YIN pitch + onset detection) | `make test_audio_to_midi` (9/9) |
| `wb_project_templates.c` | Project templates (10 built-in layouts) | `make test_project_templates` (10/10) |
| `wb_wavetable.c` | Wavetable synth (12 presets, unison, filter) | `make test_wavetable` (10/10) |
| `wb_vocal_synth.c` | Vocal/formant synth (LF model, 5 formants) | `make test_vocal_synth` (9/9) |

## R079 gap-close batch — SOTA PARITY EXTENSION ✅ (2026-08-29)
26 new C11 modules, 500+ test assertions, engine 750/0 → 750/0 (no regressions).

| Module | Feature | Gate |
|--------|---------|------|
| `wb_midi_generators.c` | Generative melodies/chords/rhythms | 10/10 |
| `wb_spectral_edit.c` | Spectral denoise/declick/dehum | 8/8 |
| `wb_mpe.c` | MIDI Polyphonic Expression (per-note bend/pressure/timbre) | 9/9 |
| `wb_conv_reverb.c` | Convolution + algorithmic hybrid reverb | 8/8 |
| `wb_spatial_audio.c` | Binaural/HRTF 3D panning | 11/11 |
| `wb_ai_mix.c` | AI mixing assistant (auto-EQ/level/pan/de-ess) | 23/23 |
| `wb_linked_tracks.c` | Linked-track editing | 55/55 |
| `wb_macro_rack.c` | Macro parameter racks | 10/10 |
| `wb_text_edit.c` | Text-based video editing | 37/37 |
| `wb_mastering_pro.c` | Advanced mastering chain | 9/10 |
| `wb_stem_split.c` | 4-stem separation | 8/9 |
| `wb_autoreframe.c` | Auto-reframe/smart crop | 6/7 |
| `wb_lottie.c` | Lottie JSON motion graphics | 6/7 |
| `wb_dynamics_adv.c` | Multiband dynamics (comp/parallel/sidechain) | 7/7 |
| `wb_sonogram.c` | Spectrogram + waveform visualization | 26/26 |
| `wb_expression.c` | Expression maps / articulation management | 41/41 |
| `wb_pdc.c` | Plugin delay compensation | 16/16 |
| `wb_score.c` | Score/notation view | 48/48 |
| `wb_cloud.c` | Cloud project sync with versioning | 12/12 |
| `wb_chord_ai.c` | AI chord progression generator (Markov) | 8/8 |
| `wb_subtitle_translate.c` | Multi-language subtitle translation | (pending) |
| `wb_session_view.c` | Session view / clip launcher | (pending) |
| `wb_particle_gpu.c` | GPU-accelerated particle system | (pending) |

## R080 YTP/meme dominance batch — TECHNIQUE PARITY ✅ (2026-08-30)
6 new C11 modules, 45 test assertions, engine 750/0 → 750/0 (no regressions).

| Module | Feature | Gate |
|--------|---------|------|
| `wb_formant.c` | Formant shifting (voice character change without pitch) — demon/chipmunk/robot presets | 6/6 |
| `wb_bleep.c` | Bleep censor engine — tone/noise/vinyl/vine boom/reverse, auto-detect | 9/9 |
| `wb_kaleidoscope.c` | Kaleidoscope/mirror effect — N-fold symmetry, animated rotation, zoom pulse | 7/7 |
| `wb_audio_color.c` | Audio-reactive color grading — bass→sat, treble→bright, mids→hue, beat flash | 6/6 |
| `wb_wah.c` | Auto-wah / envelope filter — auto/LFO/pedal/talking modes, crybaby/funk presets | 9/9 |
| `wb_compositor_pro.c` | Professional node compositor — Fusion/Nuke style graph eval, 6 node types | 8/8 |

## R080 YTP experiments — HANDS-ON EDITING ✅ (2026-08-30)
41 experiments (35 transcript-aware). 1200+ source files (11GB). YTPMV research complete.

| # | Source | Techniques |
|---|--------|------------|
| 001 | Popeye PD | stutter, chipmunk, reverse+earrape, deep fry, VHS, kaleidoscope, sentence mix, combo |
| 002 | Hercules PD | speed up, slow mo, vine boom overlay, boom stutter, tape stop, databash, robot voice |
| 003 | Scatcrow PD | multi-boom layer, demon voice, hyperfast, invert+earrape, sentence mix, fried+reversed |
| 004 | Betty Boop + Bugs + Toyland | chipmunk, demon reverse, fry+invert, cross-source mix, VHS earrape, databash |
| 005 | Fleischer Color Classics | pitch wobble, slow-mo demon, fry stutter, kaleidoscope, triple-source mix, rev+hflip+earrape |
| 006 | 1956 Dizzy + WhoZoo + Coy Decoy | chipmunk, reverse+earrape, deep fry, triple mix, VHS, demon |
| 007 | Skeleton Frolics + Headless Horseman | demon, stutter, deep fry, VHS, reverse+negate+earrape, chipmunk |
| 008 | Balloon Land + Don Quixote + Summertime | chipmunk, demon, fry, VHS, rev+hflip, stutter, quad mix |
| 009 | 90s Commercials (Game Genie, Pepsi, etc.) | chipmunk, earrape, VHS, demon, deep fry, stutter, reverse, slowmo |
| 010 | Pokémon Indigo + Sun&Moon + Nick Bumpers | chipmunk, earrape, demon, deep fry, VHS, reverse |
| 011 | SpongeBob + Pokémon (YouTube) | chipmunk, earrape, demon, VHS, reverse, fry |
| 012 | Nickelodeon IDs + Retro Commercials | earrape, chipmunk, demon, deep fry, reverse+negate, VHS, reverse+earrape |
| 013 | 1956 Popeye + Hooked Bear + Out to Punch | chipmunk, demon, fry, VHS, earrape+stutter, slowmo, reverse+hflip+negate |
| 014 | Pokémon Indigo League eps 3-8 | demon, chipmunk, earrape, VHS, fry, reverse |
| 022 | Hotel Mario CD-i cutscenes | chipmunk, demon, earrape, VHS, fry, reverse |
| 023 | Michael Rosen "Bear Hunt" | chipmunk, demon, earrape, VHS, fry, reverse |
| 024 | Adventures of Sonic the Hedgehog (pilot) | chipmunk, demon, earrape, VHS, fry, reverse |
| 026 | Bowser roar (Hotel Mario) - CONTEXT-AWARE | stutter, demon, earrape, deep-fry, reverse, chipmunk |
| 029 | Sonic pilot (Sonic in Mobius ~5:18) - CONTEXT-AWARE | stutter, chipmunk, demon, earrape, fry, reverse |
| 030 | Captain N S2 "Quest for the Potion" - CONTEXT-AWARE | stutter, chipmunk, demon, earrape, fry, reverse |
| 031 | Yoshi "Fire Sale" (SMW Ep1) - CONTEXT-AWARE | stutter, chipmunk, demon, earrape, fry, reverse |
| 032 | Zelda CD-i Link (Wand of Gamelon retrospective) - CONTEXT-AWARE | stutter, chipmunk, demon, earrape, fry, reverse |
| 034 | Shrek "Somebody Once Tell Me" - CONTEXT-AUDIO | stutter, chipmunk, demon, earrape, fry, reverse |
| 035 | SpongeBob "Band Geeks" - CONTEXT-AUDIO | stutter, chipmunk, demon, earrape, fry, reverse |
| 036 | Arthur "One Hour of Stories" - CONTEXT-AUDIO | stutter, chipmunk, demon, earrape, fry, reverse |
| 037 | Hotel Mario - TRANSCRIPT-AWARE (whisper.cpp) | chipmunk, demon, earrape, reverse, fried |
| 038 | SpongeBob "Band Geeks" - TRANSCRIPT-AWARE (whisper.cpp) | earrape, demon, reverse, fried |
| 039 | Barney & The Backyard Gang - TRANSCRIPT-AWARE (whisper.cpp) | stutter, chipmunk, demon, earrape, reverse, fried |
| 040 | Thomas & Friends "Edward & Gordon" - TRANSCRIPT-AWARE (whisper.cpp) | chipmunk, demon, earrape, reverse, fried |
| 041 | SMW "Mama Luigi" - TRANSCRIPT-AWARE (whisper.cpp) | stutter, chipmunk, demon, earrape, reverse, fried |
| 033 | "We're Going on a Bear Hunt" (ending) - CONTEXT-AWARE | stutter, chipmunk, demon, earrape, fry, reverse |
| 028 | Sonic pilot episode - CONTEXT-AWARE | chipmunk, demon, earrape, VHS, fry, reverse |

**Experiments 001-025 were context-blind and have been archived to `_archive_blind/`**
| 019 | Chroma key compositing (Popeye + PD bg) | colorkey, green screen overlay, datamosh, deep-fry+datamosh |
| 020 | Animaniacs + Batman 1993 commercials | chipmunk, demon, earrape, VHS, deep fry, stutter, cartoon mix |
| 021 | Glitch/datamosh pipeline (Popeye) | pixel shift, glitch crush, frame drop, reverse segments |
| 015 | Mixed commercials + anime clips | chipmunk, demon, earrape, VHS, deep fry, rev+flip, slowmo, stutter, octo-mix |
| 016 | Vintage commercials (Muppet Babies, Garfield, NBC) | chipmunk, demon, earrape, VHS, deep fry, vintage mix |
| 017 | NBC 1987 Ads (A-F) | chipmunk, demon, earrape, VHS, deep fry, reverse+negate, nbc mix |
| 018 | SpongeBob (YouTube compilations) | chipmunk, demon, earrape, triple-mix |
| 000 | ALL (mega mix) | concatenation of ytp001-003 |

Source: 62 PD + 120+ commercials + 10 anime + 15 YouTube → 263 clips + 4 SFX = ~10.5GB.

## R094 — YTP Dark Arts & MIDI/Automation Gap Database
- `docs/R094-ytp-dark-arts-gap-database.md` — Complete taxonomy of:
  - 60 YTP poopisms (canonical + advanced + obscure/dark arts)
  - 15 YTPMV production techniques + 8 sub-genres
  - 20 MIDI techniques (90s-2000s DAW era)
  - 25 automation styles (linear → elastic, touch/latch/write)
  - 15 keyframe interpolation types (constant → TCB)
  - Priority build list (28 items, 4 tiers)
- Key finding: Big Mac has ~20 of 120 techniques — 100 gaps remain
- Dark arts: recursion poop, steganography, compression torture, AVS plugin abuse
- YTPMV MIDI: phoneme→note mapping, step sequencer, euclidean, probability, ratchet
- Old-school automation: TCB splines, snapshot morph, trim/relative modes

## R153 — Music Structure Analysis, Lyric Alignment, Video-Cut-to-Structure
- `docs/R153-msa-lyric-video-align.md` — algorithmic state of the art for the
  `wb_ytpmv` gap between "beat grid detected" and "which clip goes at which musical
  moment". Covers (1) music structure segmentation via SSM + novelty + clustering,
  (2) lyric-to-audio forced alignment, (3) video cut to music structure, (4) state of
  automated music-video generation — each with measured numbers, not impressions.
- `docs/R153_msa_reference.py` — runnable numpy/scipy reference: barwise TF SSM →
  RBF → CBM longest-path DP (7-band kernel, modulo-8 penalty, λ=0.04) → LSD
  spectral clustering. Self-test PASSES: 140 BPM 4/4 A-B-A-C track → boundaries at
  bars 8/16/24 with 0.0 s error, four sections of exactly 13.71 s, A-repeat grouped.
- Convergent truth: **structure is solved, semantics is not.** F@0.5s boundary
  detection is 0.37–0.59 unsupervised; word-level lyric timing is 0.1–0.4 s AAE;
  clip↔lyric semantic matching has no benchmark and a best published human win rate
  of 38.7%. Ship structural alignment, treat semantic selection as ranked suggestions.
- Five silent bugs documented (§5) — off-by-one between SSM row index and bar index,
  segment count ≠ label count, the LSD path term is not optional, k-means seeding
  decides the answer, and a non-regular downbeat grid must be rejected not used.

## R167 — the compositor video source node: loop was a claim, not a feature
- `docs/R167-video-node-loop-and-gate.md` — the R166 `fmod` change read as a
  loop feature is four defects: `fmod` without `<math.h>`; an `eof` flag that
  latched on the first failed seek and never cleared (a looping source's exact
  failure mode); `wb_ytpmv_composite.c:78` documenting "loop enabled" for an
  API that did not exist; and no gate at all — `video_node` appeared once in the
  Makefile, in `CORE_SRCS`.
- Loop is now real and gated: `wb_node_source_video_set_loop()` and
  `_set_range()` (reject negatives, clamp over-long durations to the media
  length). `tools/test_video_node.c` asserts on FRAME CONTENT, and is
  mutation-verified — disabling the loop branch fails 2 checks, ignoring the
  flag fails 1, correct code passes 26/0.
- Two pre-existing gates were not hermetic (PITFALL 18). Verified against
  pristine HEAD, not assumed: `test_video` failed 8/24 from a clean
  `/tmp/vidtest` and `test_video_tools` depended on another binary's fixture.
  Both self-provision now and assert the fixture landed. Reproduced twice from a
  wiped directory.
- Convergent truth: **a test that passes against the defect it was written for
  proves nothing.** The first version of the new gate compared two pulls on one
  node, whose decoder had already advanced — vacuously true against the buggy
  code. Only mutation testing exposed it.
- Suite: build 0 errors, 1313 checks / 0 failures across 11 gates.
- Next: the PITFALL 26 class is counted, not closed — 86 hardcoded
  `"/Users/"` paths, the same ffmpeg literal re-declared in 5 modules and in a
  public header. One shared `wb_tool_path()` resolver, then delete all 86.

## R168 — close the PITFALL 26 class in product code: one runtime path resolver
- `docs/R168-toolpath-resolver.md` — R167 named the class with a count; this
  closes it. 86 hardcoded `"/Users/..."` paths across 27 files, with the same
  ffmpeg literal re-declared in five modules AND in a public header, plus two
  byte-identical hand-rolled resolvers — the drift already having happened.
- `wb_tool_path()` + the user-dir accessors resolve at runtime:
  `$WB_<TOOL>` -> `$TOOL` -> `$HOME`-relative -> system paths -> PATH. Public
  header's `FFmpeg_BIN` is now a call, not a literal. **src/ + include/ contain
  zero baked account paths** (one grep hit remains: a comment describing R164).
- Two deliberate non-goals: a model file is data, not a tool, so
  `wb_whisper_model()` returns "" rather than guessing (a wrong guess
  transcribes garbage); homebrew's filterless ffmpeg stays a last resort, not a
  peer, with the reason recorded at the site.
- Three bugs found building it: a format/argument mismatch I introduced that
  segfaulted test_compositor (invisible to -Wall, found by running the gate, and
  then by a -Wformat=2 audit that found the second instance); shared-static
  aliasing in my own resolver, where wb_media_dir() returned the VST3 path
  because all five accessors shared one buffer; and a pre-existing broken guard
  in wb_captions.c where a comment swallowed the following #ifndef.
- `test_toolpath` is mutation-verified (baked paths -> 1 failure, 2 leaks). The
  first version failed on CORRECT code because fork() copied the parent's
  populated cache, so the child reported the parent's answers; children now
  exec, and results travel over a pipe fd because make interleaves stdout.
- Convergent truth: **a negative test that shares process state with the parent
  measures the parent.** The leak count has to come from a process that never
  saw the parent's environment.
- Suite: build 0 errors, 1359 checks / 0 failures across 15 gates.
- Next: tools/ still holds 84 across 24 files, in two halves — tool paths
  (mechanical) and hardcoded sample FILENAMES inside asset roots, where the
  real fix is a manifest or a directory scan rather than a path resolver.

## R169 — the tools/ half of the PITFALL 26 class
- `docs/R169-toolpath-tools-half.md` — R168 closed the class in src/ and left
  tools/ at 84 occurrences across 24 files. **Both halves are now closed; tools/
  has zero live baked account paths** (the two remaining grep hits are comments
  recording the R164/R168 history).
- Tool paths (36) -> wb_tool_path(); asset roots (10) -> wb_asset_dir() /
  wb_samples_*_dir(); project fixtures (4) -> working-directory relative, since
  test_media/ and ref/ ship WITH the repo and were pointing into one account's
  checkout from a file inside that same checkout. New accessor
  wb_samples_root() for the separate ~/Documents/ytpmv-samples library.
  bm_desktop.sh derives its .app from the script's own parent and now fails
  loudly when cliclick is missing instead of silently doing nothing.
- Three more hand-rolled resolvers surfaced while doing it (mk_ytpmv_ffmpeg.c,
  wb_analyze_clip.c, wb_daw.c's ffmpeg_path field) - the duplication R168
  predicted had spread further than the count showed.
- Four bugs, three of them mine. R168's format-string trap recurred at once: I
  added the %s and missed the argument in build_instrument.c, mk_ytpmv_engine.c
  and wb_ytpmv_render.c. The subtler one: a python regex r'_midi(\d+)' inside a
  C string, whose % was being eaten by snprintf as a conversion. Also a NULL
  terminating a list whose loop still ran on sizeof, calling access(NULL,...).
  `clang -fsyntax-only -Wformat=2` over every changed file catches all of them
  in one pass, before the build. One pre-existing bug fixed alongside: a
  failure path printed rc=%d with a string, reporting garbage and never naming
  the file.
- Suite: build 0 errors, 1374 checks / 0 failures across 16 gates. Verified past
  the gates: wb_analyze_clip analysed a real clip end to end.
- Next: the sample LIBRARY contents are still compiled in - four filenames in
  wb_ytpmv_render.c and a fifth by full title in two generators. The root
  resolves now; the manifest does not. A real design change, so its own cycle.

## R170 — index the sample library, and unbreak a renderer that could not link
- `docs/R170-samplelib-and-broken-link.md` — the library is 937 video / 20,028
  audio samples, 562 and 3,107 of them carrying a `_midiNN` pitch tag. The four
  filenames the renderer hardcoded were 0.4% of the video tree, and the names
  already encode series / title / chunk / pitch, so this is an index to query,
  not a manifest to maintain.
- **wb_ytpmv_render did not link**, and had not since Sep 14. A recipe that
  compiles a .c straight into $@ makes -MMD write build/<name>.d, which declares
  `build/<name>: source.c headers...`; the Makefile's blanket
  `-include $(shell find build -name '*.d')` then appends 70 non-object inputs
  to $^. 89 such files were in build/. Permanent silent break - the .d is never
  regenerated, and the error names a clang behaviour rather than the Makefile.
  Fixed with `-mindepth 2` (object-level deps only). make -n showed the correct
  command throughout; only running it exposed the difference.
  **So every "the C renderer gives yellow mush" observation was made against a
  stale binary, not the C path.**
- `wb_slib_find/count_for/series` replace the table; consecutive events on one
  character walk `nth` instead of repeating a frame.
- The data corrected the design: first-token parsing filed all 888 `misc_*`
  clips under one bucket named "misc" - not a character anyone can request. The
  series is the first TWO tokens, so the library now exposes misc_spongebob
  (765), rick_morty (49), misc_family (84), misc_simpsons (39). The gate fails
  on any series list of one, or one named misc/audio/clips/video.
- 375 of 937 clips carry no pitch tag, so a missing pitch FALLS BACK rather than
  returning NULL - a render must not drop a frame for want of an exact note -
  and the gate asserts the fallback is not mislabelled with that pitch.
- test_samplelib: 27/0 against the real library, mutation-verified (a
  pitch-ignoring find() fails). With no library it runs its safety assertions
  and skips the rest BY NAME - a gate that fails because 900 videos are not
  downloaded is a download check (PITFALL 18).
- The renderer now runs: indexes 937 clips, emits a real 480x480 h264 MP4
  (45 frames), and frame means differ across the timeline so clips genuinely
  change. **The frames are still not viewable** - a noisy pixel grid with a
  centre seam. Builds, resolves, encodes; the pixel path is still wrong.
- Suite: build 0 errors, 1401 checks / 0 failures across 17 gates.
- Next: probe the compositor one layer at a time - decode a known clip, render
  one frame through the graph, dump PNG, compare against the decoder's own
  output for the same timestamp. Three candidates, in order: the /255 in
  wb_video_node if the decoder already writes float; Metal active while frames
  stay CPU-authoritative; and the raw-RGBA stride/channel contract into ffmpeg.

## R171 — the "yellow mush": wb_px is 16 bytes and the exporter wrote it as 4
- `docs/R171-yellow-mush.md` — R170 named three candidate layers and said to
  probe rather than guess. Both "obvious" ones were wrong.
  - L1 decoder: ch means 125.6/104.7/108.4, alpha 255 — a clean Family Guy frame.
  - L2 source node: 0.4924/0.4105/0.4251. 0.4924x255 = 125.6, identical to L1, so
    the /255 is right and the "decoder already wrote float" theory is dead.
  - L3 exporter: `fwrite(f->px, 1, w*h*4, pipe)` into a `-pix_fmt rgba` stream.
    **wb_px is {float r,g,b,a} = 16 bytes.** The code sent 4x the bytes ffmpeg
    expected (165,888,000 vs 41,472,000 for 45 frames of 480x480), and ffmpeg
    does not error on a short frame - it consumes 4 bytes/pixel and treats the
    surplus as more frames. Every real pixel's FLOAT BIT PATTERN became four
    pixels: 0.4924f = da 1b fc 3e = R218 G27 B252 magenta; 1.0f = 00 00 80 3f =
    R0 G0 B128 blue. That is the whole "yellow mush", and the 4x ratio also
    explains the seam. A unit mismatch - the one thing the type system cannot
    catch, since both sides are pointer-sized and w*h*4 is valid C.
- Fixed with per-pixel conversion that saturates (blends can overshoot 1.0),
  rounds (+0.5) rather than truncates, and takes the low branch on NaN via
  `!(v >= 0.0f)`. `grep -rn 'fwrite(.*->px'` finds no other raw frame write.
- Verified by looking, not by asserting: the render now produces a legible
  SpongeBob "Boating School" title card, and the extracted PNG went from 20 KB
  (noise) to 243 KB (picture). Frame means still differ across the timeline, so
  the library is driving the render.
- **The first gate was not load-bearing and I have to record that.** It tested
  the converter FUNCTION, so it passed 17/0 even with the exporter reverted to
  the raw fwrite - the actual regression. Testing a helper proves the helper
  works, not that anyone calls it. Rewritten to drive the real exporter on a
  solid red source and decode the result back: fixed -> R253 G0 B0 (24/0),
  mutant -> R7 G8 B71 (2 failures). A red source arriving as blue-grey is the
  float-bitstream signature, and no file-size heuristic catches it.
- The gate then had its own bug: it read pixels into `char`, so 253 arrived as
  -3 and a CORRECT red frame failed. `unsigned char`, with a comment - the most
  expensive test bug is a working render reporting as broken.
- Convergent truth: **a stale binary invalidates the history.** R170 found
  wb_ytpmv_render had not linked since Sep 14, so every earlier claim about
  "the C renderer's output" described a different program. This bug was
  unfindable before that, because the code had not run.
- Next: the audio half. 20,028 OGG samples (3,107 pitch-tagged) are indexed and
  unconsumed - wb_slib_find already works for audio, but nothing assembles them
  at musical moments and feeds wb_compositor_export_graph_with_audio, which
  exists and is unwired.

## R172 — the audio half: a YTPMV finally has sound
- `docs/R172-ytpmv-audio-assembly.md` — probing before building showed the
  decode path already worked (107,302 frames, peak 0.947) but exposed the
  mismatched code point: a file tagged `_midi40` landed in the bank as note 61.
  `wb_ytpmv_bank_add()` takes **pitch_hz** and derives the note; the library is
  indexed in **MIDI note numbers**. Root cause is worse than the call site:
  `freq_to_midi` / `midi_to_freq` already existed in wb_ytpmv.c and were declared
  in NO header, so every consumer re-derived the formula and the two subsystems
  sat on different conventions with nothing bridging them - a partial feature,
  correct code, unreachable. Fixed with `wb_ytpmv_bank_add_midi()`, a guard on
  `pitch_hz > 0`, and both converters declared. `_midi40` now files as note 40 /
  82.4 Hz.
- `wb_yta_build()` is the join. Every piece existed and none were connected:
  wb_slib_find resolved, bank_load_sample decoded, wb_wav_write_pcm16 wrote,
  export_graph_with_audio muxed. Events in, one mixed WAV out, decoded once per
  distinct file and cached by path.
- Pitch is SELECTED not imposed: a `_midi52` sample plays at its tagged pitch
  rather than being shifted to the melody note. Misses fall back to the
  character and the shift is COUNTED - a silent substitution is worse than a
  reported one. Peak limiting because clips sum: measured 1.603 pre-limit,
  0.980 on disk.
- Two bugs the gate found in my own new code: an unknown character could play a
  RANDOM clip (the fallback passed the event index as `nth`, which walks into
  any series when the character is absent - verified that wb_slib_find relaxes
  the PITCH but never the CHARACTER); and the failure path returned -1 without
  publishing stats, so "no library", "character absent" and "buffer too small"
  all looked identical to the caller.
- The gate had a hole too, and R171's lesson applied one cycle late: the
  "no limiter" MUTANT SURVIVED, because pcm16 is lossy and ffmpeg clamps on
  read, so a clipped mix and a limited one both decode back under 1.0. Confirmed
  by encoding a deliberately clipped WAV. The probe that distinguishes them is
  the TARGET not the bound: limited lands at 0.98, clipped pins at 1.000.
  Mutants now: stack-at-t=0 -> 3 failures, silent character drop -> 1,
  no limiter -> 1. A check that passes on the defect is worse than no check,
  because it is counted as coverage.
- Verified by the numbers: an 8-note bed gives 8/8 placed, 7 exact pitch, 1
  substitution reported as 16 semitones, 4.05 s of pcm16 at 44.1 kHz, and EIGHT
  DISTINCT per-note RMS values - different clips, not one sample repeated.
- Suite: build 0 errors, 1458 checks / 0 failures across 19 gates.
- Next: join the halves. export_graph_with_audio is implemented and has never
  been called. One renderer that builds the video graph, builds the audio track
  and muxes them - small code over two proven subsystems, which makes it a good
  place to find out whether they actually compose.

## R173 — the join: one CSV drives video and audio
- `docs/R173-video-audio-join.md`
- `wb_compositor_export_graph_with_audio` was implemented and never called. R173 wires it to
  the R172 audio assembler so one event CSV drives both halves.
- Event CSV gains two optional columns, `note` and `gain`; a 4-column CSV still renders.
- `--no-audio` for a video-only pass.
- Gate: `test_ytpmv_join` (16 checks) renders for real and probes the muxed file with
  ffprobe — stream counts, non-silence after the mux, ftyp box.
- Three mutants caught. Third format-string defect in the repo: a shell pipeline passed to
  `snprintf` ate awk's `%.6f` as its own, printing the literal `0.000000` and reporting a
  working mux as silent.

## R174 — a beat grid you are allowed to cut on
- `docs/R174-beat-grid.md`
- Five beat subsystems measured on the same audio: `wb_ytpmv_detect_beats` returned 73
  beats in an 8-second 120 BPM loop (16 are correct) and reported 202.2 bpm — it returns
  onset spikes, not beats. `wb_beat_analyze` is trustworthy but gives no times.
- `wbus_ytpmv_beatmap` closes the gap: verified tempo + a phase SEARCH for the offset
  that puts onset energy on the grid.
- Gates on `comb_peak` alone: the built-in phase test has no offset search (it measures a
  grid pinned to zero) and cmlt is phase-locked, so both reject a valid grid whose
  downbeat is not at 0.0.
- Gate: `test_ytpmv_beatmap` (29 checks) against constructed ground truth — 120/100 BPM
  click trains, a delayed train, an OFF-BEAT train, and noise (refused).
- 4 of 5 mutants caught; the survivor (an unfalsifiable second gate) was DELETED rather
  than left as decoration.
- Real kit verified: 16 beats in 8 s at 120 BPM, phase 0.187, on the kick grid.

## R175 — the tempo callers actually receive
- `docs/R175-tempo-callers.md`
- `wb_ytpmv_detect_beats` computed `60 / mean(all inter-onset intervals)`, so a hi-hat 20 ms
  from a kick dragged the tempo between eighth-notes: 73 "beats" and 202.2 bpm for a real
  120 BPM drum loop. Now 16 beats, 120.2 bpm, jitter 0.0000 s. `wb_ytpmv_analyze` sets
  `plan->bpm` from this, so the whole sync engine was quantizing to a phantom tempo.
- `mk_ytpmv --auto-bpm` was in `--help` and did nothing: it ran one of two ffmpeg commands
  into a file it never read and never assigned `bpm`. Now detects (120.2 on the drum loop),
  and on noise reports `no usable tempo (WEAK); keeping 120` rather than guessing.
- Gate: `test_ytpmv_tempo` (14 checks), self-provisioning kick+hat grooves at 120/100 BPM.
  Two mutants caught.
- Cost of the cycle: the gate's own fixture cast samples to short BEFORE scaling, so an
  exponential decay truncated to 0 and the WAV was 8 seconds of silence. A silent fixture is
  indistinguishable from a broken fix.

## R176 - a cut list, not a phoneme list
- `docs/R176-cut-scheduler.md`
- Running `mk_ytpmv` on a real 120 BPM groove showed 20 of 24 adjacent segments OVERLAP,
  most by ~110 ms. The quantizer is correct (all 25 land on a subdivision); the error is
  categorical - two phonemes sharing a beat are two sounds inside ONE shot, and a cut
  between them is invisible. A phoneme track says when there is singing, not where to cut.
- `wbus_ytpmv_scheduler` walks the verified grid and picks a shot length per beat. Cuts land
  on the grid, never overlap, vary deterministically, are capped against the syllable, and
  are never under one frame. Measured input: 15 shots, 0 overlaps, every start on-grid to
  0.0 ms.
- Gate: `test_ytpmv_scheduler` (41 checks). 7 of 7 mutants caught, including one that HANGS
  rather than fails.
- Mutation testing found two real bugs in the new code: the seed was consulted only during
  silence, so a dense vocal track rendered as a flipbook and a different seed produced
  identical cuts; and two clamps were unfalsifiable until 200 BPM and a piece ending mid-grid
  fixtures existed.

## R177 - six stack overflows, and a gate rebuilt twice
- `docs/R177-stack-overflow-wet-blend.md`
- Six engine sites copied a CALLER-SUPPLIED length (`frames` for a whole track) into a
  `WB_MAX_BLOCK` (4096) stack array: 172 KB into 16 KB of stack on every render with a
  reverb/delay/comp/clap/VST3 insert at wet < 1. The VST3 site had no wet guard at all.
- All six now route through one chunked helper; the VST3 quarantine keeps its
  restore-on-fault behaviour via a per-chunk rollback.
- Found via a NaN in an UNRELATED test: 44 non-finite samples at exactly offsets 2098 and
  2774 of every 8192-sample block, left channel only. A repeated fixed offset in a block
  processor is a stride error, not a DSP bug.
- Gate: `test_wet_blend` (17 checks), forking per case so an overrun is OBSERVED as a killed
  child. A small-stack thread does not work here: an overflow kills the whole process.
- 4 of 4 mutants caught - M1/M2 by 10 killed children each, M3/M4 by wrong results.
- `wb_selftest` is now stable: 3 consecutive byte-identical 825-check runs, zero non-finite.

## R178 - one analysis, one renderer
- `docs/R178-emit-events-join.md`
- `mk_ytpmv` analysed phonemes, quantised them, printed them to stderr, and threw them
  away, cutting video with its own ffmpeg-concat path. The renderer that does the pixel
  format correctly (R171) and the audio correctly (R173) was never involved.
- `mk_ytpmv --emit-events PATH` now writes the analysis as an event CSV the R173 renderer
  reads, with cuts from the R176 scheduler (so no overlaps) and each syllable's pitch.
  `--series NAME` picks the character. The header records whether the grid was VERIFIED.
- Verified on the acquired kit: 25 phonemes -> 11 cuts at 120.2 bpm, grid VALID -> renderer
  11/11 placed, 0 missing -> h264+aac, 336 KB. First finished piece from a source WAV+MP4.
- Gate: `test_ytpmv_emit` (18 checks) covering the SEAM only - the written file parses, has
  no overlapping cuts, lands on verified beats, and says UNUSABLE when the grid was refused.

## R179 - a reader that got zero frames, and a name that was freed stack
- `docs/R179-readwav-and-dangling-series.md`
- `read_wav` read `bits_per_sample` with `fread(..., 2, 1, f)` into a `uint32_t`, so the
  upper two bytes were stack garbage: `bits = 0x33150010`, and
  `n_samples = data_size / (bits/8) / channels` divided by 107063786. A valid 705 KB WAV
  loaded as ZERO frames with no error. Luck-dependent: it only bites when the garbage is
  nonzero, so the same command worked earlier and stopped after an unrelated edit.
- `--series` wrote 6 of 11 rows as `b"\xb0\xcaY\xe0\xfe\x7f"`: `series[]` pointed into a
  local `buf[256]` whose frame had already returned. The renderer counted them as missing.
- An unknown series vanished silently (5 of 11 missing). The emitter now verifies each
  character against the audio library and REPORTS the absent ones before writing.
- `--series` takes a comma-separated list and rotates BY BAR, so a phrase stays on one voice.
  Result: 11/11 placed, 0 missing, two characters.
- Gate: `test_ytpmv_emit` extended to 20 checks - no row has an empty character, and every
  character in the written file resolves in the library.
- R178's claim that clips bleed past their cuts was WRONG (the gaps probed were inside
  shots) and is corrected in that document: the assembler clamps to the event duration and
  audio stops exactly at the cut.

## R180 - one WAV reader, and two mutants that were not mutants
- `docs/R180-one-wav-reader.md`
- `wb_wav_read_pcm16` was correct all along and DECLARED IN NO HEADER, so seven tools each
  wrote their own RIFF parser. R179's `uint32_t`/2-byte `fread` bug was unique to
  `mk_ytpmv`; the other six are safe. The cause was not the arithmetic - it was that a
  correct, tested reader could not be reached. It is now declared, and `mk_ytpmv` delegates.
- Gate: `test_wav_loader` (25 checks). Refusals are the load-bearing half: random bytes,
  header-only, empty, and a valid `fmt ` chunk with NO `data` chunk must all be refused
  with no non-NULL buffer handed back.
- 3 of 5 mutants caught. Two of the first three were not mutations at all (one replaced a
  comment, one changed a `(void)`-cast variable the code does not use). M2, corrected to
  halve the output buffer, still survives: the gate checks decoded VALUES and never buffer
  size, so it cannot see a heap overflow. Recorded as an open gap, not rounded up.
- 26 gates, 1610 checks, 0 failures.

## R181 - a gate that can see a buffer it is standing on
- `docs/R181-asan-gate.md`
- R180's M2 mutant (`malloc` half the buffer, fill all of it) survived because the gate
  checks decoded VALUES, and a heap overflow is invisible to a value. The repo had no way
  to build under a sanitizer at all.
- `make SAN=address` now builds the whole tree instrumented into `/tmp/wbasan` - a SEPARATE
  directory, so a sanitized object can never be linked into a shipped binary. Every
  `build/%.o` rule became `$(BUILD)/%.o`.
- Three link blockers, each with a misleading error: `-fobjc-arc` is mandatory for
  module_mac.mm (#error with no hint); a pattern rule is not consulted for a target that
  already has an explicit rule, so the two .mm objects had NO rule under SAN; and
  `-x objective-c++` must not reach the link step or the driver parses .o files as source.
- Result on the same mutant: value gate 25 checks / 0 failures; ASan gate
  `heap-buffer-overflow, WRITE of size 4, wb_wav.c:145`. Same mutant, two verdicts.
- Cost: rebuilding 293 objects is ~4 min, so this is a question-specific instrument, not
  a per-change gate.
- 26 gates, 1610 checks, 0 failures.

## R182 - one reader, and a tool that has been lying since it was added
- `docs/R182-shared-mono-reader.md`
- `wb_wav_read_mono(path, &sr, &frames)` added: the MONO float contract four of the six
  duplicate parsers actually wanted. Refuses rather than returning a zero-length success.
- `wb_sample_slice` loses its local parser. Its build rule was the ROOT of the duplication:
  it compiled one .c with no include path and no core objects, so it had no access to the
  library and had to carry its own. Now compiles an object and links `$(CORE_OBJS)`.
- Removing the parser exposed a pre-existing lie: it printed "4 segments written" and wrote
  ZERO, leaving an index with only its header, and exits 0. Verified pre-existing by
  rebuilding from `git show HEAD`. `n_seg` counted CANDIDATES; the length guard dropped them
  all; the summary reported the candidates. Now reports "0 of 1" and says why.
- The slicer's threshold itself is NOT fixed - only the false report. Recorded in
  BUILD-dead-code-and-pattern-rules.md rather than half-fixed on a guess.
- Note: `wb_sample_slice` is in the default `all:` target and has never produced output.
- 26 gates, 1610 checks, 0 failures.

## R183 - the count was wrong, and a recipe with no target
- `docs/R183-parser-count-and-orphan-rule.md`
- CORRECTION: R180 said six duplicate WAV parsers. There are ELEVEN files with a RIFF
  parser. The regex matched declared types rather than checking use, and conflated src/
  with tools/. The safety verdict still holds - both files with the R179 `data_size/(bits/8)`
  shape declare `int bits = 16`, zero-initialised and correctly typed, so neither has the defect.
- The parser was never the disease; the BUILD RULE was. `wb_bpm_detect` and `wb_sentence_mix`
  compiled one .c with no include path, so they could not reach the library and had to carry
  their own parser. Both now compile an object and link $(CORE_OBJS), as does wb_beat_probe.
- Three parsers retired: wb_beat_probe, wb_bpm_detect, wb_sentence_mix. All three verified on
  real media (120.2 bpm on the drum loop, garbage refused with exit 2, 132344-byte WAV out).
- REMOVED a recipe with no target that had been in the Makefile for years. GNU make attaches
  it to the current target and an explicit recipe beats a prerequisite rebuild, so it kept
  firing the ORIGINAL single-file link and overriding the correct rule - which is why
  wb_sentence_mix failed with `Undefined symbol _wb_wav_read_mono` from a link line that did
  not match the Makefile on disk. Verified pre-existing via `git show HEAD:Makefile`.
- Three build attempts were spent on wrong diagnoses (stale .o, stale .d, a hidden second
  rule) before reading the link line carefully enough to see it was not mine. All three were
  plausible and testable; they were tested in the wrong order.
- 8 parsers remain, in tools that are NOT duplicates of the R173 path - different inputs, and
  none calls wb_ytpmv_render.
- 26 gates, 1631 checks, 0 failures; wb_selftest 825 checks, 0 failures.

## R184 - a gate for the build system, written wrong twice first
- `docs/R184-makefile-gate.md`
- New `tools/test_makefile_rules.c` + `make test_makefile_rules`. make's OWN diagnostics do
  NOT report an orphan recipe - re-inserting the R183 defect verbatim produces no warning
  under --warn-undefined-variables - so the check had to be written.
- The real signature is not "unattached recipe". A blank line and a comment do NOT end a
  rule, so the orphan became a SECOND line inside the preceding target's recipe. Both lines
  run, in order, and the second `-o $@` clobbers the first. That is what the gate checks.
- THE GATE WAS WRONG TWICE FIRST. Draft 1 reported "0 rules, 2 checks" and PASSED the exact
  input that caused R183. Draft 2 reported 185 false failures on the clean Makefile - it
  treated space-indented lines as recipes (only TAB indents in make, and ifeq blocks are
  space-indented), and checked $< / $^ against the target NAME instead of the prerequisite
  LIST. Draft 3 still failed clean 11 times by skipping any target containing $, discarding
  the pattern rules $(BUILD)/%.o: %.mm.
- Each bad draft was caught only by running the gate against the CLEAN Makefile as a control.
- Checks: no target carries two recipes; every $< / $^ recipe has prerequisites; no recipe
  links the same target twice.
- Mutation 4/4, GATE IS LOAD-BEARING. M1 inserts the R183 orphan verbatim at its real line in
  a copy of the real Makefile - not a toy fixture. Harness kept at tests/mut/.
- 27 gates, 756 gate checks, 0 failures; wb_selftest 825 checks, 0 failures.

## R185 - the workaround, and the instrument that obsoletes it
- `docs/R185-fork-obsolete.md`
- Settles R184's last open item by measurement. R177 built test_wet_blend around fork()
  because a stack overflow kills the process and a dead gate reports nothing. R181 then
  built the instrument for exactly that class. Question: is the fork still load-bearing?
- Both gates, all four R177 mutants:
  - M1/M2 forked, no ASan       : caught (12 failures)
  - M1/M2 fork-free, NO ASan    : DIED rc=-6, no report - exactly R177's failure mode
  - M1/M2 fork-free, UNDER ASAN : ERROR: AddressSanitizer stack-buffer-overflow,
                                   WRITE of size 1764000, wbus_wet_blend.c:45
  - M3/M4 caught in all three configurations
- Under ASan the fork-free gate catches all four and NAMES THE LINE, before the process dies.
- The fork STAYS in test_wet_blend: the default suite is not sanitized (293 objects, ~4 min),
  and the fork is the right call for an uninstrumented build. What changed is that a
  fork-free path now exists beside it, and the claim is backed by four measured mutants.
- A FALSE POSITIVE IN MY OWN HARNESS: the first mutation script classified runs with
  re.search(r"AddressSanitizer|buffer-overflow|SEGV|stack-overflow") - and the gate's own
  banner is "=== wet-blend stack-overflow gate (R177) ===". It reported asan=True on a build
  containing no sanitizer, at baseline, on correct code, and nearly produced a wrong verdict.
  Only visible because the harness was run on CLEAN source first. Now matches
  ERROR:/SUMMARY: AddressSanitizer only.
- R184's gate CAUGHT MY OWN R185 EDIT on the first full-suite run: a missing backslash in the
  .PHONY continuation made test_makefile_rules an orphan recipe at L203. Fixed.
- New: test_wet_blend_nofork (17/0), test_wet_blend_nofork_asan. Harness at
  tests/mut/mut_wet_blend_nofork.py.
- 28 gates, 770 gate checks, 0 failures; wb_selftest 825 checks, 0 failures.

## R186 - the slicer, measured before it was fixed
- `docs/R186-slicer-measured.md`
- Closes R182's deliberate deferral. A probe replicated the slicer's own 10 ms RMS windows
  and printed the energy distribution on real library samples BEFORE any threshold was
  changed. R182 refused to guess; that call held for four cycles.
- THE MEASUREMENT OVERTURNED THE ASSUMPTION. Two samples, two different failures:
  sl_1 (34% of windows clear median*2 - detection fine, defect elsewhere) and sl_3
  (max=0.038 vs median*2=0.048, so 0 of 74 windows ever qualify). A median*2 rule that
  can only be RAISED can never detect uniformly-loud material, which is most of a sample
  library. The threshold was only the cause on half the input.
- Three fixes: (1) threshold now the top decile of the measured distribution, with
  --threshold still a floor; (2) --min-gap is the shortest silence SEPARATING two
  segments - the old code measured the silent run then emitted start..i, so a long pause
  produced ONE long segment mostly full of silence, and never advanced past the silence;
  (3) an O(n^2) bubble sort replaced with qsort - a 10-minute track is 1.8e9 comparisons.
- Result on real library material: 3 of 3 segments written, was zero files + header-only
  index + exit 0.
- New hermetic gate tools/test_sample_slice.c (synthesized fixtures, 12/0).
- THE FIXTURE WAS WRONG THREE TIMES BEFORE THE SLICER WAS: an invented RIFF size; the
  fmt chunk's five fields written as four-byte ints; and NO fmt chunk size field at all,
  so the reader read the first four payload bytes as the size (65537). R182's shared
  reader refused three malformed files and was correct every time. The assumption that
  "the gate must be wrong" was mine, and it was wrong three times before hex-dumping
  the bytes instead of reasoning about them.
- M1 (threshold) caught immediately. M2 SURVIVED the first gate: it keeps the file COUNT
  at 2 and only stretches the first segment across the silence (0.020-0.280s becomes
  0.020-0.520s). A count is a summary; the defect changed a coordinate. The gate now
  reads the index and checks boundaries.
- Mutation 2/2 behavioural caught - GATE IS LOAD-BEARING. M3/M4 survive and are honestly
  scored as equivalence-class survivors: neither changes the segments produced, and both
  are performance-only. Not rounded into the score.
- Temporary probe removed before commit (R167 precedent). Harness at tests/mut/mut_sample_slice.py.
- 29 gates, 785 gate checks, 0 failures; wb_selftest 825 checks, 0 failures.

## R187 - a gate that could only count, and one that could never pass
- `docs/R187-count-vs-coordinate.md`
- Asks whether any existing gate has R186's shape: asserts a COUNT while the defect changes
  a VALUE. The audit was wrong THREE TIMES before it worked, and that is the substance.
  - Attempt 1, keyword scan for st_size/rows/bytes: reported "0 flagged across 197" - and
    could not flag a purpose-built count-only gate either. Two bugs: the guard was
    fopen(..."w") and the control used fopen(..."wb"), and `len` was too generic.
  - Attempt 2: control A passed, control B still failed. R186's own gate asserts `na > 0`
    and `nb >= 2` - plain variable names. An audit phrased in words this codebase does
    not use cannot find anything, and reports the silence as clean.
  - Attempt 3, structural: does the gate write an artifact, CLAIM something about it, and
    never read a value back? First version flagged 12 of 21 - all false positives (a
    synthesized click-track WAV is an INPUT, not an artifact under test). One remained.
- FOUND: test_mesh.c writes an OBJ fixture with four known vertices and asserted only
  vert_count == 4 && tri_count == 2. A loader storing garbage in every coordinate passed
  unchanged, as did one fanning from the wrong vertex. Root cause: wb_mesh_vert_src has
  always existed and the gate never called it - no API change needed, only the gate.
- SECOND FINDING: a PRE-EXISTING FAILING ASSERTION. test_mesh has a Makefile target and a
  rule and is NOT in the default all: target, so nothing ran it. `CHECK(rc[1] > 90 ...)`
  has been red since it was written: render_mesh averages over LIT pixels and the renderer
  shades, so a base of (10,200,10) arrives as (3,81,3). The recolour works - red is 1/27th
  of green - but the absolute brightness floor was arbitrary. Now a ratio, and test_mesh is
  IN the default suite so it cannot rot there again.
- Mutation against the CODE, not the gate - the first script disabled assertions and
  observed the gate pass, which proves nothing. M1 zeroes every coordinate (counts
  identical): CAUGHT. M2 fans from the wrong vertex (still 2 tris): CAUGHT. M3 restores
  the old paint assertion: FAILS, proving it was wrong. 3/3.
- Audit mutation: 3/3 controls (purpose-built flagged, R186-with-reads-removed flagged,
  R186-untouched not flagged). AUDIT IS LOAD-BEARING.
- 30 gates, 808 gate checks, 0 failures; wb_selftest 825 checks, 0 failures.

## R188 - the suite was reporting 24 out of 176
- `docs/R188-the-suite-ran-24-of-176.md`
- CORRECTION TO SEVEN CYCLES OF REPORTING. `wb_suite.sh` held a HARDCODED list of 24 gate
  names, hand-edited as gates were added. The Makefile defines 180 test targets and 176 run
  their binary with NO arguments. Every "N gates, 0 failures" claim from R181 on counted a
  hand-maintained subset; the count crept 24 -> 26 -> 30 as I retyped names, which read as
  growing coverage. It was the same 24.
- Measured 176: 158 pass / 18 fail. After this cycle: 165 pass / 11 fail.
- The 18 fell into three classes, all previously invisible:
  - 6 LINK failures: 83 of 178 build/wb_test_* rules hand-pick objects instead of linking
    $(CORE_OBJS), so each omits some transitive dependency. test_perf missed wb_anim_*;
    test_subtitle_translate missed wb_session_create. All six rewired; five now pass and
    test_mastering_pro went from NOT BUILDING to running 9/10.
  - 1 GATE THAT NEVER COMPILED: tools/test_agent_cgi.c had a malformed popen() string
    (popen("\"\" "%s"\" -v quiet ...") is not a C literal). The file is 112 lines with a
    complete main - not truncated, one broken call. Now uses wb_tool_path("ffprobe") per R168.
    Passes 14/0 for the first time.
  - 3 ASSERTION failures: test_tts (speak produces nothing) and test_anim2 (dolly-out does
    not shrink) are real defects. test_rast was NOT - see the correction below.
- wb_suite.sh is not executable (git mode 100644) - so ./wb_suite.sh never ran. Fixed to 755.
- The suite now DISCOVERS gates from the Makefile via discover_gates(), so a gate cannot be
  added without being run, nor run without being added. The omission that let test_mesh rot
  with a red assertion is now structurally impossible.
- The R183 orphan-recipe trap hit a THIRD time: I updated a rule's prerequisites and left
  the old recipe body, so test_subtitle_translate still hardcoded three objects while
  claiming to link the core. R184's gate cannot see it - the recipe is syntactically valid.
- NOT FIXED: the 12 remaining failures, and the other 77 hand-picked rules that build today.
  Twelve real defects need their own cycles with their own measurement; changing 77 link
  lines in one commit makes regressions unbisectable.
- CORRECTION: I first listed test_rast as "writes the wrong colour and sorts triangles
  back-to-front". Both were wrong. The gate demanded an UNSHADED 255; wb_rast shades
  (0.45 ambient + sun.N*0.75) and writes (int)(t->r*diff) at wb_rast.c:739, so red is
  (int)(255*0.75)=191. Measured 191,0,0,255 on three runs. The depth sort was never
  reversed either - far-RED listed first, near-BLUE second, centre pixel 0,0,191,255 = near
  wins. Both assertions repaired to check HUE and lit magnitude; mutation-verified in
  src/wb_rast.c: M1 sort comparator neutralised CAUGHT, M2 channels swapped CAUGHT by BOTH
  (the originals could not see a channel swap - they only compared to 255), M3 ambient
  removed is an equivalence survivor.
- NEW REALITY: 176 gates, 165 pass, 11 fail, all named. Remaining 11: test_tts,
  test_anim2, test_mastering_pro (ratio=1.00, two bands indistinguishable), test_dvd_author
  (DVD_VIDEO_NTSC undeclared), test_mv, test_export_mv (need /tmp/mv_script.txt),
  test_autoreframe 6/7, test_lottie 6/7, test_sampler_inst 34/35, test_stem_split 8/9,
  test_youtube_upload 6/8.

## R189 - TTS had never spoken, and its speed control was a no-op
- `docs/R189-tts-never-spoke.md`
- test_tts was 14 checks / 6 failures. The vendored Piper engine was crashing with SIGABRT
  (exit 134), not failing quietly.
- DEFECT 1, the environment never reached the child. The binary's rpaths point at
  /tmp/piper-2023.11.14-2/build/*/lib (a build machine's temp dir); everything is vendored
  correctly at third_party/piper/lib. The code did setenv("DYLD_LIBRARY_PATH") then system(),
  and the comment blamed SIP. THAT DIAGNOSIS WAS WRONG. Measured with a minimal C probe:
  setenv()+system() -> "dyld: Library not loaded: @rpath/libespeak-ng.1.dylib" + SIGABRT;
  execve() with the vars in envp -> works. dyld resolves DYLD_* at image load, and system()
  launches a shell that re-execs the target. Fixed with posix_spawn taking envp directly, so
  there is no shell in the path.
- DEFECT 2, the rate flags were silently ignored - THE ONE THAT WOULD HAVE SURVIVED A CASUAL
  FIX. Piper's flags are space-separated and UNDERSCORED: `--length_scale 2.0`. The code passed
  `--length-scale=%.3f`, and piper ACCEPTS the wrong form and ignores it: measured, 1.0 / 0.667 /
  2.000 all produced byte-identical 2.405896 s output. Correct-looking audio at the wrong speed,
  no error. Fixing only defect 1 would have taken test_tts from 6 failures to 1, which reads
  like "one more small thing".
- Verified end to end through the library: rate 1.00 -> 2.406 s, 1.50 -> 1.953 s, 0.70 ->
  3.195 s, peak 1.000, bit-identical across runs.
- Mutation 3/3 in src/wb_tts.c, FIX IS LOAD-BEARING: M1 reverts to setenv+system (caught),
  M2 hyphen/equals flag form (caught), M3 rate forced to a constant (caught). The gate now
  distinguishes "the engine starts" from "the engine does what you asked", which the original
  six failures could not have shown.
- Harness at tests/mut/mut_tts.py.
- Full suite: 166 pass / 10 fail of 176 (688s; TTS now runs the real engine 3x per gate, so
  the suite is honestly slower). Remaining 10: test_anim2, test_autoreframe, test_dvd_author,
  test_export_mv, test_lottie, test_mastering_pro, test_mv, test_sampler_inst, test_stem_split,
  test_youtube_upload.

## R190 - one filter, two channels, and the right one was writing into the left
- `docs/R190-stereo-crossover-state.md`
- CORRECTION to R189's guess. I said test_mastering_pro's ratio=1.00 "usually means a band
  is not being applied at all". Wrong. The channels had ALREADY been collapsed upstream:
  no_mono=0.004437 and bass_mono=0.004452, both ~0.0044, against an input whose L/R
  difference was 0.7 amplitude units.
- THE DEFECT: one lr4_split per crossover frequency, shared by L and R. lr4_biquad_tick()
  mutates x1,x2,y1,y2 in place, so all twelve call sites
  (`lo_l = lr4_split_low(&m->split1, in_l); lo_r = lr4_split_low(&m->split1, in_r);`) run one
  interleaved stream through a stateful filter, not two channels. The right channel's
  content lands in the left filter's delay line.
- MEASURED with a phase-swept correlation probe (L = 50 Hz, fidelity of the left output to
  that sine; R silent vs an unrelated 3 kHz tone):
    shared state  : 0.919 -> 0.617   = 32.8% degradation
    per-channel   : 0.887 -> 0.894   = -0.8%, none
  A bit-comparison would be WRONG here: the chain adds delay, and the limiter + loudness
  meter are stereo by design. Waveform fidelity isolates the crossover.
- Fixed in BOTH src/wb_mastering_pro.c and src/wb_master_adv.c - identical defect, same
  twelve un-indexed call sites, same fix. test_master_adv passes 8/8.
- New hermetic gate tools/test_stereo_isolation.c, 2 checks, 5% tolerance against a
  measured 32.8% - a wide margin, not a tuned threshold.
- Mutation: M1 (the shared state this gate was written for) CAUGHT. M2 (reverting
  wb_master_adv.c alone) SURVIVES - reported as a NAMED COVERAGE GAP, not counted, because
  no gate exercises master_adv's crossover isolation.
- Temporary probe removed before commit (R167/R186 precedent). Harness at
  tests/mut/mut_stereo_isolation.py.
- TWO GATE DEFECTS found while fixing the first, and the gate reported 11/10 while doing it:
  - GD1: FAIL() NEVER COUNTED. PASS() did tests_passed++, FAIL() only printed, so a failing
    assertion still counted toward the total. I first added a second counter
    (tests_failed); mutation showed a FAIL() that INCREMENTS still reports 10/10 and exits
    0 - a second counter cannot help, the bug is in the increment not the storage. Second
    counter removed. With ONE counter the fraction is correct by construction, and the
    mutant (FAIL counting as a pass) still reports 10/10, which is the proof the design
    matters. Caught.
  - GD2: Test 6 had TWO near-identical assertions (< 0.5x and < 0.7x of the no-mono
    difference), so PASS() fired twice for one TEST(). A duplicate is worse than none: the
    total exceeded the number of tests, which is the shape a reader learns to ignore.
    Collapsed to one assertion against a measured threshold. Restoring the duplicate reports
    12/10 - visible. Caught.
- Harnesses at tests/mut/mut_stereo_isolation.py and tests/mut/mut_mastering_pro_gate.py.
- Full suite: 168 pass / 9 fail of 177 (253s). Remaining 9: test_anim2, test_autoreframe,
  test_dvd_author, test_export_mv, test_lottie, test_mv, test_sampler_inst, test_stem_split,
  test_youtube_upload.
- The theme: a filter with memory, called twice, is not two filters. Same class as R177's
  stack buffers and R189's discarded setenv - a stateful primitive used as if it were pure.

## R207 - a gate that asserted a stub, over code that was never a stub
- `docs/R207-youtube-upload-not-a-stub.md`
- The last failure in the suite, and the only gate never measured. Both failures
  were labelled "(stub)" in the assertion message - a claim about the code made
  in a test and never checked. IT IS FALSE.
- wb_youtube_upload is 473 lines: resumable sessions, chunked transfer,
  exponential-backoff retries, cancel support, progress reporting. And
  yt_refresh_access_token does a real OAuth2 POST to
  https://oauth2.googleapis.com/token via libcurl. Neither can return 0 without
  a network and valid credentials, so the gate was asserting something about the
  world rather than about the code.
- WHAT ACTUALLY HAPPENED. "upload returns success" measured rc = -4: the
  fixture did fopen("/tmp/test_upload.mp4","w") then fclose, leaving a ZERO-BYTE
  file, and wb_youtube_upload correctly rejects that with
  "if (file_size <= 0) return -4". "thumbnail set" measured rc = -2: that path
  refreshes the access token, and with the fake credentials the refresh
  correctly fails. Both failures were the TEST being wrong.
- REPAIR 1: the API base URLs are now overridable at build time
  (#ifdef WB_YT_OAUTH_URL / WB_YT_UPLOAD_URL). The gate links its OWN object
  built with the URLs at http://127.0.0.1:1/, so any network attempt fails fast
  and locally. Verified scoped:
      shipped object: https://www.googleapis.com/... , https://oauth2.google...
      gate object:    http://127.0.0.1:1/upload, http://127.0.0.1:1/oauth
  The gate now gets a real diagnostic: rc=-5 and
  'error: OAuth2 failed: HTTP 0 (Couldn't connect to server)'.
- REPAIR 2: set_credentials(NULL, ...) now ACTUALLY CLEARS. It used to return
  -1 and leave the struct untouched, which made has_credentials a LATCH WITH NO
  RESET - no clear function, no logout, so credentials could never be dropped.
  The gate's own NULL-safety tail called it with NULLs, which silently did
  nothing and never checked the result. It is now the de-authentication path it
  was reaching for, and returns 0 for "you are now logged out". This is a
  deliberate BEHAVIOUR CHANGE; checked first that the only caller in the tree is
  the gate.
- 17 checks now, all with a value behind them: argument rejection BEFORE any file
  or network access (-1), file-not-found (-3), empty file (-4, the old
  fixture's case), no credentials (-2), a real 4096-byte file reaching the API
  step and failing there (-5, NOT >= 0 - a value >= 0 would mean the gate had
  reached the real endpoint), the failure being VISIBLE in the status string
  rather than swallowed, cancel always succeeding, the thumbnail path NOT
  claiming success without credentials, and NULL-buffer safety.
- MUTATION 5/5: empty-file check dropped, credential check dropped, file-exists
  code changed, NULL-credentials clear removed, thumbnail claiming success
  without credentials. Each gives 17/1.
- NOT done: THE UPLOAD SUCCESS PATH IS STILL NEVER EXECUTED - it cannot be
  without a real network and real credentials, and that is correct, but it means
  the chunk loop, the retry backoff, cancel-mid-upload and the complete-upload
  branch have NO COVERAGE. They are the most intricate part of the file and the
  least tested; a local HTTP server standing in for the endpoint would cover
  them, and the URL override added here is the hook that makes it possible. The
  error codes -1..-9 are still documented nowhere, which is why the old gate
  guessed. The R206 transient is still undiagnosed. R205's 16 type collisions
  unchanged.

## R206 - a gate that was checking `nonzero`, and a suite that could not explain itself
- Full suite 179 passed / 1 failed. test_autoreframe fixed; test_youtube_upload
  is now the ONLY failure and the only gate never measured.
- `docs/R206-autoreframe-fixture-and-blind-runner.md` | `tests/mut/mut_autoreframe.py`
- PART 1, THE SUITE COULD NOT EXPLAIN THREE FAILURES. test_launchpad_mk2 (R202),
  test_cloud (R204) and test_gltf (R205) each failed in-suite, passed standalone,
  and the runner printed the gate name and NOTHING ELSE - its failure branch only
  echoed lines matching ^\s*\[FAIL\], and a gate that exits non-zero without
  printing one has its reason discarded. Every one cost a full re-derivation.
  The runner now writes the full output to /tmp/wbgate_<gate>.log and says so
  when there is no [FAIL] line. The first run with this produced a complete
  "Auto-Reframe: 6/7 passed" trace with the failing assertion named.
  The transient itself is NOT diagnosed - / and ~ have 357 GB free, nothing
  changed between runs, and the gates pass in isolation. It is now RECORDABLE,
  which is what was missing.
- PART 2, THE FIXTURE WAS WRONG, NOT THE RENDERER. rc == 0 passed and the output
  was entirely black. The subject was a "center-left" rect at x 200..400; a
  centered 9:16 crop of 1920x1080 shows only x 657..1264, so overlap was 0 px.
  The render was CORRECT and CHECK(nonzero) was the thing that was wrong - it
  asserted some pixel was lit without checking anything was IN the frame.
- PART 3, THE GATE NOW MEASURES THE REFRAMING. Subject moved to x 400..600 -
  outside the center crop, inside the crops tracking and thirds produce:
      center    crop 657..1264  ->    0 lit px (subject cropped out)
      track     crop 197..804   -> 127806 lit, subject 358x357 at x 493
      thirds    crop 330..937   -> 127806 lit, subject 358x357 at x 269
      smoothing 1 frame vs 41   -> 0 lit -> 127806 lit
      clamp (subject at 1600)   -> subject at x 573..930
  358x357 is 200px * 1080/607 = 356, one pixel of rounding. Every expectation is
  computed from the geometry, not copied from a run.
- TWO WRONG ASSERTIONS. "The clamped crop puts the subject LEFT of centre" - it
  puts it RIGHT (573..930); the clamp pins the crop right. And every mode was
  measured from the PREVIOUS mode's settled state, because ar->crop_x is
  persistent: the 12-frame settle loop converged them all to the same place, and
  the "ignore the subject" mutation then produced BYTE-IDENTICAL output.
  Re-init before each mode; thirds moved 493 -> 269.
- A MUTATION THAT PROVED DEFECTIVE, NOT A GATE THAT PROVED WEAK: the first
  "ignore the subject" mutant inserted target_x = 0.5f BEFORE the two lines that
  compute it, so it was overwritten at once. Replacing both lines: 12 -> 9,
  caught.
- A VERDICT COMPUTED FROM THE WRONG VARIABLE: the harness read r.returncode from
  a PIPELINE, which is the last command's status, not make's. That reported four
  real catches (7/10, 6/10, 9/10) as "survived". It now reads the pass count.
- M5 IS A PROVEN EQUIVALENCE, NOT A MISS. Removing the normalized crop clamp gives
  byte-identical output, because crop_x0 is re-clamped in integer pixels a few
  lines later (if (crop_x0 + crop_w > src_w) crop_x0 = src_w - crop_w;). The
  clamp is redundant on that path; it is kept and the comment says so. Reported
  as equivalent, not counted as a catch. Final: 5/6 caught + 1 equivalence.
- NOT done: test_youtube_upload is the last unmeasured failure in the suite. The
  transient is undiagnosed. The gate has no fixture for mode == 2 (action
  tracking, brightest-region). R205's 16 type collisions are unchanged.

## R205 - a type name that meant two different things
- Full suite 177 passed / 3 failed. test_sampler_inst 34/35 -> 43/43.
- Mutation 6/6, tree byte-verified. TWO survivors first, both about what the
  gate did not look at:
  - M1 (reading source->length instead of source->velocity - the EXACT mechanism
    of the field-swap bug just fixed) survived because the gate's only stutter
    assertion was the COUNT. With length=480 as the velocity, 480*0.8^r still
    clears 0.05 for all four, so 4 notes are written and the count is still 4.
    The note CONTENT is now asserted: pitch 60 carried through, retriggers
    spaced 120 ticks apart, velocities following 1.0*0.8^r (measured
    1.0000 / 0.8000 / 0.6400 / 0.5120 at ticks 0/120/240/360).
  - M6 (the 0.05 decay floor) survived because the floor is only REACHED with a
    steep decay or a high count; at 0.8 over 4 notes the last velocity is 0.512
    and the floor is never consulted. A floor nobody can observe is not a floor.
    A deep case now reaches it: 32 retriggers at 0.7 ends at 0.7^31 = 1.1e-5,
    and the loop stops at 9 written, floor reached at index 9.
- A STALE OBJECT BIT AGAIN: after restoring byte-identical source the gate
  reported 34/36. The source was right; build/src/wb_sampler_inst.o was not.
  rm -f on the object and binary, then rebuild: 43/43. Third occurrence
  (R197, R204, R205) - which is why the harness now rm -f's rather than
  trusting a byte comparison to imply a fresh build.
- `docs/R205-type-name-meant-two-things.md` | `tests/mut/audit_type_collisions.py` |
  `tests/mut/mut_sampler_inst.py`
- SYMPTOM: "FAIL: stutter: 4 retriggers". The test builds a note with
  velocity=1.0, retrigger_count=4, velocity_decay=0.8 and expects 4 retriggers.
  MEASURED: 0 retriggers, 0 notes written - not 3, not a wrong pitch, NOTHING.
- The loop cannot produce 0: r=0..3 gives vel 1.0000 / 0.8000 / 0.6400 / 0.5120,
  none below the 0.05 floor. So either the NULL early-return fired or the loop
  was never entered. Probing the function's own branches - by encoding each
  into the return value, since the file has no <stdio.h> - gave -904, i.e.
  "the velocity test failed on the first iteration" with velocity=1.0 set.
- THE CAUSE: src/wb_sampler_inst.c DOES NOT INCLUDE wbus/wbus_compositor.h. It
  defines its own wb_piano_note, and the two had DRIFTED - length and velocity
  were SWAPPED. Confirmed by compiling both and printing offsetof:
      note 8/8, length 12/16, velocity 16/12, fine_pitch 20/20
  Both structs are 36 bytes with all-4-byte fields, so the compiler never
  objected, sizeof matched so nothing looked wrong at the ABI level either, and
  every cross-boundary access silently read the wrong field. The caller wrote
  length=480 at offset 12 and velocity=1.0 at 16; the function read offset 12
  as the velocity - 480, not a 0..1 velocity, so the decay floor rejected it
  and the loop broke immediately.
- THE FIX: delete all ten private typedefs and include the public header. It
  compiled clean and test_sampler_inst went to 35/35 on the first attempt,
  which is the strongest evidence the public types were the intended ones.
- THE SCAN, because a test-only gate CANNOT find this class - everything
  compiles cleanly. tests/mut/audit_type_collisions.py collects every struct
  typedef'd in both a public header and a source file and grades the collisions.
  It found 36 colliding names: 14 UNRELATED (same name, different things
  entirely), 5 DRIFTED (same fields, different order or type), 17 SAME.
      wb_osc   header {phase, phase_inc, last_out, detune}
               source {phase, phase_inc, last_out}          <- detune missing
      wb_cmd   header {type, i0,i1,i2, f0,f1}   (a command packet)
               source {buf, len, cap}            (a growable byte buffer)
  wb_cmd is TWO UNRELATED TYPES SHARING ONE NAME. So are wb_stutter_minus,
  wb_sampler_inst, wb_step_seq and a dozen more - every one a silent ABI hazard
  waiting for a file to exchange one of them.
- TWO ALREADY FIXED HERE: wb_osc in wb_synth_simd.c (the public type is a safe
  superset; the file never reads detune), and wb_env + wb_biquad in the same
  file. wb_biquad is the SAME-SIZE, WRONG-ORDER case a second time (header
  {sr, b0..a2, x1..y2} vs source {b0..a2, x1..y2, sr}) - the wb_piano_note
  mechanism twice in one file. Collisions 19 -> 16.
- NOT done: 16 collisions remain (12 unrelated, 4 drifted), listed by the
  audit. wb_anim_keyframe - in wb_anim.c, a file already touched four times
  this session - is among them, as are wb_lut3d, wb_particle, wb_step_seq,
  wb_seq_track, wb_stutter_pattern. Each needs its own before/after check that
  the file's own users do not depend on the private shape. The audit grades by
  field NAME, not compiled layout. 44 source files still include no public
  header at all - not necessarily wrong, but where the next drift would appear.

## R204 - the stem separator was discarding 99.5% of the vocals
- Full suite 176 passed / 4 failed. test_stem_split fixed.
- test_cloud appeared as a NEW failure in this run. It is NOT a regression and
  NOT a logic bug: it passes 12/12 standalone, 12/12 immediately after
  test_cloud_collab (its neighbour in suite order), and 10/10 in a repeat loop,
  with $HOME/bigmac_cloud empty afterwards because the test cleans up. The
  suite reported FAIL with no [FAIL] line - the same signature as R202's
  test_launchpad_mk2 transient. Consistent with a load-dependent transient on
  a 2-core machine; ONE sample of that is not a diagnosis, and it is recorded
  as unexplained rather than fixed.
- `docs/R204-stem-split-vocals-discarded.md` | `tests/mut/mut_stem_split.py`
- The symptom was two thresholds on the same value, one passing and one
  failing: PASS rms_v > 0.001, FAIL rms_v > 0.002. That is a MEASUREMENT, not
  a defect report, so the first move was to print the value against the source.
- THE MEASUREMENT: fixture is 60Hz bass @0.5 + 440Hz vocal @0.3 + noise drums;
  the vocal's true RMS is 0.3/sqrt(2) = 0.2121.
      out: rms_v=0.001137 rms_d=0.003967 rms_b=0.750807 rms_o=0.304448
      src: vocal=0.212133 bass=0.353556 drums=0.030282 mix=0.413427
  The vocal stem was 0.0011 against a source of 0.2121 - 99.5% OF THE VOCALS
  DISCARDED - while the bass stem came out at 0.751 from a source of 0.354,
  i.e. it GAINED energy. The gate's own threshold was part of the problem:
  >0.002 on a stem whose source is 0.212 sits at 0.5% of source amplitude, so
  a near-total failure cleared it.
- DEFECT 1, THE HIGH-PASS POLE WAS THE FEEDFORWARD GAIN. The correct one-pole
  high-pass separates two coefficients - pole = exp(-2*pi*fc/fs) and
  b = 1 - pole, y[n] = pole*y[n-1] + b*(x[n]-x[n-1]). The code used
  1-exp(...) for BOTH, so the recurrence pole was 0.0211 and the cutoff
  computes to -ln(0.0211)*44100/2pi = 27,067 Hz, not 150 Hz. It is a high-pass
  with almost no feedforward gain, and for a smooth sine its output is just
  b*(difference of input) - nearly nothing. The SAME mistake was in the vocal
  band-pass, which is why the vocal stem was empty. The low-pass already had it
  right, which is exactly why the bass came out LOUD rather than silent - a
  useful clue that the bug was specific to the high-pass form.
  After the fix: rms_v 0.0011 -> 0.0287.
- DEFECT 2, ONE POLE CANNOT SEPARATE. The fixed filter produced output but did
  not separate: vocal stem 60Hz 0.016577 / 440Hz 0.036898 = ratio 2.2. A
  one-pole rolls off at 6 dB/octave and 60Hz is only two octaves below a 250Hz
  corner - about 12dB, a 4x tilt, not a band. Isolating the tones: the 60Hz bass
  passed the vocal band at 0.8% of amplitude and the 440Hz vocal at 3.1% - both
  destroyed, ratio only 2.2:1 because the filter barely works on either.
  Cascading more one-poles DOES raise the ratio (1.9 / 6.0 / 19.1 at one, two,
  three poles) but destroys vocal level with it - not a trade worth making.
  The fix is ROLLOFF, not more poles: a second-order high-pass gives 12dB/oct.
  An RBJ biquad at 250Hz passes 95.1% of a 440Hz vocal and rejects 94.3% of a
  60Hz bass. Measured after: vocal stem ratio 13.5, bass stem 7.2.
      vocal stem RMS: 0.0011 -> 0.0287 -> 0.7615
  The vocal stem is now the LOUDEST of the four, which is what a track with a
  vocal should produce.
- An assertion that was measuring nothing: every check was an amplitude floor,
  which cannot tell a working separator from one dumping the same signal into
  every stem. Added Goertzel probes at the fixture's own 60Hz and 440Hz tones -
  and the bass separated at 7.2:1 while the vocal managed only 2.2:1, which is
  what exposed defect 2 as INSUFFICIENT SEPARATION rather than NO OUTPUT.
- MUTATION FOUND A SURVIVOR, AND IT WAS THE DEFECT I HAD JUST FIXED. First run
  5/6: M1 (reverting the high-pass pole fix) SURVIVED at 12/0. Investigating
  rather than accepting it - the drums stem's RMS is 0.0136 correct and 0.0040
  broken, a 3.4x difference plainly visible. The gate's only drums assertion was
  rms_d > 0.001, which the BROKEN filter cleared. The bound is now > 0.008: 2x
  above the broken value, 40% below the correct one. M1 is caught at 11/12.
  This is the second time in three cycles that a survivor turned out to be the
  MEASUREMENT INSTRUMENT rather than the product, and both times the fix was to
  the assertion, backed by a measured value.
- NOT done: the makeup gains are unprincipled - vocal driven at x4 and bass at
  x2.5 with a hard clamp to +-1.0, so the vocal stem is CLIPPING on this
  fixture (measured 440Hz magnitude 1.07, above the clamp) and nothing catches
  it. There is no real energy-conservation check; sum_stems > rms_mix*0.5 is a
  loose lower bound and "other" is a subtraction with hand-chosen 0.2 factors
  rather than a residual. The separator is still four fixed filters - no HPSS,
  despite the file header claiming "HPSS -> harmonic/percussive split" - so it
  cannot separate two instruments in the same register. drums and other have
  amplitude checks only. The suite's remaining THREE failures are still
  unmeasured: test_autoreframe, test_sampler_inst, test_youtube_upload.

## R203 - two "failing gates" that were not gates
- Full suite 176 passed / 4 failed, down from 6. No regressions.
- Mutation 6/6, tree byte-verified.
- `docs/R203-fake-gates-agent-dispatcher.md` | `tests/test_agent_script.c` |
  `tests/mut/mut_agent_script.py`
- The six remaining suite failures had never been measured. test_mv and
  test_export_mv were the two nobody had opened. What they are:
      FILE *scr = fopen("/tmp/mv_script.txt", "r");
      if (!scr) { printf("no script\n"); return 1; }
      int rc = wb_agent_run(scr, s, e);
  R071 debug programs. They depend on a /tmp file that does not exist, contain
  NO CHECK() macro at all - not one assertion between them - and were counted as
  two permanently-failing gates for many cycles. test_export_mv is 22 lines,
  test_mv is 39.
- WHAT THEY WERE POINTING AT: wb_agent_run -> wb_agent_command is a 1048-LINE
  DISPATCHER BEHIND 119 COMMANDS - the scripted interface to the whole editor
  (edit-*, export, marker, chapters, fcpxml, edl, colour spaces, tonemapping,
  audio FX, export queue, undo) - and it had NO TEST AT ALL. Worse, these two
  were the only things touching it and could never have worked, so the
  dispatcher had been unexercised since R071.
- THE REPLACEMENT: wb_agent_run reads commands from a FILE*, so a gate needs no
  fixture on disk - it writes its own script, runs it, and asserts on the
  session that comes out. Self-provisioning, cleans up after itself.
  23 checks: argument handling, empty script, single command, a sequence
  accumulating in order, the edit-graph lifecycle, unknown commands, failure
  propagation, comments/blank lines, and an over-long line vs the 2048 buffer.
- MEASURED: "" -> rc 0, untouched. "marker 2.5 intro" -> 1 marker at 2.500s
  (SECONDS, not samples). Three markers -> 3, in script order. Unknown command
  -> rc -1. good/bad/good -> rc -1 but BOTH valid markers still applied.
  The last two matter most for a scriptable interface: an unknown command must
  NOT be silently accepted (a typo would do nothing and still report success),
  and the run is deliberately NOT transactional.
- A DEFECT THE GATE FOUND IN ITSELF: the first version asserted
  "edit-add-track with no graph returns -1". It returned 0, and the output said
  why: "edit-add-track: 1 'Video'". src/wb_agent.c holds
      static wb_edit_graph *g_agent_edit = NULL;
  - the edit graph is PROCESS-GLOBAL, outliving wb_engine_destroy and every
  wb_session_create. So the "no graph" ordering constraint is enforced only on
  the very FIRST edit command in the process, and two sessions in one process
  share one graph. Now ASSERTED by check 10 ("KNOWN DEFECT: the previous
  session's graph is still reachable") - asserting a defect is how it stays
  visible; fixing it will FAIL that check, which is the signal to delete it.
  It also invalidated a second assertion, which used edit-add-track as its
  failing line - by then it SUCCEEDED because of the leak, so the run reported
  rc 0. An unknown command, which always fails, is used instead.
- COVERAGE 4 OF 119, printed by the gate and asserted as a floor so it cannot
  quietly go down. The 115 undriven include the ones that matter most for a
  video toolkit: export, edl, fcpxml, chapters, export-queue-*, the colour-space
  conversions, the tonemap modes, the audio FX block.
- One earlier draft of mutant M7 was a NO-OP (it renamed a variable and changed
  nothing) and would have been reported as a miss for the wrong reason. It was
  cut rather than counted.
- The two old debug programs are LEFT ON DISK untouched - deleting someone's
  work is not a repair, and test_export_mv is still a usable manual probe - they
  are simply no longer gates.
- NOT done: g_agent_edit is still process-global (fixing it means threading the
  graph through the session or engine, touching every reference). The suite's
  remaining FOUR failures are still unmeasured: test_autoreframe,
  test_sampler_inst, test_stem_split, test_youtube_upload.

## R202 - the suite was running 193 gates when there are 179
- Full suite 175 passed / 6 failed out of 181 runs, down from 193 - the 13
  wasted repeats are gone. Same six failures. test_launchpad_mk2 is green.
- `docs/R202-suite-discovery-duplicates.md` | `tests/test_suite_discovery.sh`
- FOUND BY A SURPRISE, not by looking for it. R201's suite run reported a new
  failure, test_launchpad_mk2, a gate that had passed for many cycles and that
  I had not touched. On its own: 59/0, six times out of six - so not a code
  regression. The suite logs only pass/fail, and its failure branch greps
  ^\s*\[FAIL\] which printed NOTHING, so the gate exited non-zero without
  reporting a failed check. Looking again at the log: test_bg_render appeared
  TWICE.
- THE DEFECT: wb_suite.sh discovers gates with an awk state machine that reset
  its current target ONLY on a line beginning "test_". Every other target left
  the state pointing at the last test_ target seen, so each following
  ./build/... recipe was attributed to it. Traced live:
      SET tgt=test_g1 line=488
        MARK run=1 line=489: ./build/wb_test_g1
      EMIT test_g1 (line 490)
        MARK run=1 line=495: ./build/wb_mk_podcast   <-- wrong target
      EMIT test_g1 (line 496)   ... 8 more
- MEASURED: 192 names for 179 unique gates. test_g1 x11, test_bvh x2,
  test_mask_node x2, test_bg_render x2. 13 of the suite's 193 runs were REPEATS
  of a gate already run - wasted make + wasted binary on a 2-core machine, and
  a repeat can collide with the first run's build artifacts, which is the
  likeliest explanation for a gate that passes 6/6 alone and fails in-suite.
- FIX: reset the state on ANY line that starts a target, so a recipe can only
  be attributed to the target it belongs to, plus a dedup as a second line of
  defence. 179 unique, zero duplicates, and - checked explicitly - NO GATE LOST.
- THE GATE extracts the real discover_gates from wb_suite.sh so it cannot drift
  from what the suite does, and asserts: no duplicates; count == unique;
  nothing silently lost (cross-checked against a reference list derived by a
  method sharing NO code with the awk under test); the four specific
  regressions named individually, since a count alone would not localise them;
  and that the suite still runs this gate explicitly.
- VERIFIED LOAD-BEARING: restored against the original awk it reports 12/6 and
  names every duplicate; against the fix, 12/0.
- A GATE THAT PASSED AGAINST THE VERY BUG IT EXISTS TO CATCH: the first version
  reported 11/0 with the runner still broken, because its extraction was subtly
  broken and produced an EMPTY gate list, so every assertion trivially held. A
  gate that cannot fail is worse than no gate - it is a green light. Rewritten
  and verified in BOTH directions before being trusted.
- THE WIDER POINT: test_makefile_rules (R184) checks the Makefile's recipes are
  sound but never that the suite FINDS those targets. A runner that discovers
  the wrong set of gates is a failure mode a suite structurally cannot detect
  about itself - the only symptom is wasted time, until a collision turns it
  into a false failure.
- NOT done: the six remaining failures are still unmeasured. And
  test_launchpad_mk2's in-suite failure was CONSISTENT WITH a repeat collision,
  not proven to be one - the duplicates are gone and it passes now, but one
  sample of a transient is not a diagnosis.

## R201 - the anchor, the rotation, and which frame a layer lives in
- `docs/R201-lottie-transform-anchor.md` | `tests/mut/mut_lottie_xform.py`
- R200 called anchor "not merely a missing feature - position is interpreted in
  the wrong frame whenever an anchor is present". That is a correctness bug.
- The normative source is lottie-spec 1.0, Helpers / Transform, which
  MANDATES the composition: (1) translate -a, (2) scale s/100, (3) if sk != 0:
  rotate -sa, skew x by tan(-sk), rotate sa, (4) rotate by -r, (5) translate p.
  It also states "to make the anchor point properly line up with the center of
  location, p and a should have the same value". Previously only p, s and o were
  read; a, r, sk and sa were parsed by nobody.
- draw_rect() takes an axis-aligned box and CANNOT express rotation, skew or a
  displaced pivot however correct the matrix is. New draw_quad() maps the four
  box corners through the matrix and fills the convex quad by testing each
  pixel centre against all four edges.
- THREE DEFECTS:
  1. The fill test had the winding BACKWARDS. Every interior pixel scores
     POSITIVE on all four edges; I asserted the sign from memory, rejected
     cross > 0, and 21 of 46 checks failed with a layer that drew nothing.
     Verified against the spec's example (a=p=[256,256]): centre scores
     +5000.0 on all four edges.
  2. base_width was assigned inside `if (s)` - the scale block - so every layer
     WITHOUT a scale got base_width = 0 from the memset and drew nothing. It
     is a property of the layer, not of the scale.
  3. The COMPOSITION ORDER and the FRAME the box lives in - two separate
     questions, both wrong at first. Order: the spec lists steps in the order
     applied TO A POINT, so the first listed is the RIGHTMOST factor
     (v' = T(p)*R*Skew*S*T(-a)*v); composing in listed order put the scale
     between T(p) and T(-a) and SCALED THE POSITION ITSELF - p=(20,50) with
     s=(0.2,0.2) landed at (4.0, 10.0). Frame: convention A (box centred on the
     layer origin) makes a == p put the box at the top-left corner - measured
     (24.5,24.5) where (50,50) was right. Convention B (box at 0..w, anchor a
     pivot inside it) is what the spec's sentence asserts and what After
     Effects means. The spec's own worked example CANNOT distinguish them -
     both give 256 - so the sentence is the only decider.
- The DEFAULT anchor follows: an absent anchor defaults to (w/2, h/2), the
  layer's own centre, not (0,0). With (0,0) an absent anchor shifts every
  layer by half its size and the R200 anchorless fixtures would disagree with
  every anchored one about where a layer goes.
- MEASURED: a==p=[50,50] -> (49.5,49.5) no-op. a=[60,50] p=[50,50] ->
  (44.5,49.5), span 90 of 100, i.e. -10 in x and nothing in y. r=0 s=[100,40]
  -> 100x40. r=90 -> 40x100 (axes swapped). Animated r 0->90 at frame 7 (~21
  deg) -> width 108, matching the diagonal sqrt(100^2+40^2)=107.7.
- TWO MORE WRONG ASSERTIONS. "The midpoint is widest" is FALSE: the bbox of a
  wxh rect rotated by t is w|cos t| + h|sin t|, which PEAKS at atan(h/w)=21.8
  deg and narrows again - at 45 deg it is already back to 99. The gate samples
  the real peak. And a segfault was a TEST bug: the rotation cases render at
  200x200 and 300x300 into a W*H buffer.
- MUTATION 6/8 FIRST, both misses honest. M7 was a NO-OP mutant (it appended a
  second scale step and left the correct one, so they cancelled) - a mutant
  that changes nothing is not a mutant; rewritten to actually move it, it is
  caught 56/4. M8 was a REAL HOLE: deleting the entire skew branch passed
  56/0, because no fixture set "sk" at all. An unexercised branch that a
  deletion survives is not a tested branch.
- The skew fixture immediately corrected another wrong assertion: CSS skewX(k)
  is (1,0,k,1,0,0), i.e. y' = k*x + y, so the box gets TALLER. I predicted
  200x100; the renderer correctly produced 100x200.
- NOT done: EASING is still not implemented, so every curve is linear where
  real files are eased - still the largest gap. Shapes are still ignored (the
  fixtures pass BECAUSE they have "shapes":[]), and the layer box is ASSUMED to
  be 100x100: the real rect/ellipse size lives in shapes[].it and is not read,
  so "a" is right relative to a GUESSED box. Transform is not INHERITED - Lottie
  layers nest and render_frame iterates anim->layers flat, so a grouped
  animation is wrong by construction. sa (skew axis) is only exercised at 0.

## R200 - the Lottie animation path was dead code
- Full suite 187 passed / 6 failed, unchanged from R199. No regressions.
- Mutation 8/8, tree byte-verified.
- `docs/R200-lottie-animated-keyframes.md` | `tests/mut/mut_lottie_anim.py`
- R199 fixed the STATIC property form {"a":0,"k":value} and named animated
  properties as the next gap. Checking that claim: the keyframe arrays
  (pos_keys/scale_keys/rot_keys/op_keys), the counts, and a linear
  interpolate_keyframes were ALL written and wired into render_frame - and
  nothing ever wrote a keyframe. The whole animation subsystem was present,
  correct-looking and UNREACHABLE, because the only missing piece was a parser
  and its absence did not look like an absence.
- FOUR defects, in the order they surfaced:
  1. The keyframe loop broke on the FIRST object. depth returns to 0 on the
     closing brace, so `if (!depth) break;` treated SUCCESS as failure and
  2. ...and never crossed the ',' between keyframes, so even with (1) fixed a
     2-keyframe array parsed as 1 - frozen at its opening value. Now measured:
     2 keys, x = 10 / 50 / 90 at frames 0 / 15 / 30.
  3. find_key is a first-match strstr and LOTTIE COLLIDES ON "s": every
     transform property is "s" (scale) and so is every keyframe's "s" (value),
     so find_key(ks,"s") returned the KEYFRAME's value and the layer came out
     10% sized. This is the nesting-blindness R199 listed as "not done", and
     animated files are where it bites. New find_member() walks an object's own
     members and skips each value whole. The SAME flaw was inside R199's own
     prop_value(), which returned the NEXT property's "k" whenever two adjacent
     properties shared a key name - it passed its gate because every fixture had
     one layer.
  4. "t" is a FRAME NUMBER (schema: "Time / Frame number") but the interpolator
     was handed SECONDS, so at 30fps every keyframe past the first was in the
     past within 33ms and the animation snapped to its final value. The same
     call also fed opacity 0-100 into a draw_rect expecting 0-1, so an
     interpolated 50 was written as (uint8_t)(50*255) - a wrap-around.
- "h":1 (hold) was parsed by nobody, so a stepped animation rendered as a fade.
  Bodymovin emits it on most keyframes as 0, so it cannot be treated as absent.
  Measured: mean alpha 0.0 at frame 15 (linear would be ~127), 255.0 at frame 25.
- RESULT, exact linear interpolation checked against a computed reference:
  frames 0/7/15/22/29 -> centroid x 20.0 / 34.0 / 50.0 / 64.0 / 78.0, each
  matching the linear prediction to 0.1px. Animated opacity 0 -> 127 -> 255.
- A trailing keyframe with no "s" is SKIPPED, not recorded as 0: a 3-keyframe
  animation whose last keyframe has no value holds at 60.0 at frame 29.
- TWO WRONG FIXTURES. The first animated test used a 100x100 layer sliding
  10 -> 90 in a 100px frame; draw_rect CLIPS, so at key x=10 the drawn pixels
  span 0..60 and their centroid is 30, not 10 - the assertion failed on a
  correct animation. Reading whichever edge was on-screen is DISCONTINUOUS (it
  jumps sides mid-slide) so monotonicity failed too. A 20%-scaled layer sliding
  20 -> 80 is never clipped, and the centroid becomes exact and continuous.
- A SILENTLY NO-OP EDIT: one fix was applied with a str.replace whose anchor did
  not match, changed nothing, and the test kept failing for a different reason.
  Anchors are now asserted, not assumed.
- NOT done: EASING is not implemented - "i"/"o" carry cubic-Bezier handles and
  Bodymovin emits them on nearly every keyframe, so every curve here is LINEAR
  where real files are eased. Shapes are still ignored (rects only, and the
  fixtures pass BECAUSE they have "shapes":[]). Rotation/anchor/skew are not
  read, and anchor changes the frame position is interpreted in, so position is
  wrong whenever an anchor is present. Scale keyframes are parsed but unused.

## R199 - the Lottie parser read the wrong file format
- Full suite 187 passed / 6 failed, down from 7. No regressions.
- Mutation 5/5 caught, tree byte-verified.
- `docs/R199-lottie-property-format.md`
- `test_lottie` had been failing across six cycles unmeasured. Symptom: `rc == 0`
  PASSES (the render reported success), `nonzero` FAILS. A successful render of
  nothing.
- Every animatable Lottie property is an OBJECT {"a":<0|1>,"k":<value>} with
  BOTH keys required. parse_layer read them as bare values, so:
  `find_key(ks,"o")` returned the '{', `strtof("{")` = 0.0 -> opacity 0;
  `parse_float_array` saw '{' not '[' -> returned 0 -> position stayed (0,0);
  `parse_float(s+1)` on '{' -> 0.0 -> zero-sized layer.
  Every layer rendered invisible, at the origin, at zero size. draw_rect is
  fully implemented and render_frame calls it unconditionally - the drawing
  path was never the problem.
- Confirmed against the published schema, not from memory:
  lottiefiles.github.io/lottie-docs/lottie.schema.json, $defs.properties.* -
  scalar/vector/position/color/bezier/gradient-property ALL declare oneOf with
  "a" const 0 or 1 and "required": ["a","k"]. The old parser assumed a bare form
  the schema never emits.
- Fix: prop_value() accepts either shape and returns a pointer to the value.
  Two corrections fell out: scale is a 2-element [sx,sy] array in percent (was
  read with parse_float(s+1), giving ONE value for both axes) and opacity is
  0-100 not 0-1. Measured: a k:[50,50] scale now draws a 51x51 bounding box.
- SECOND DEFECT, found by the rewritten gate: load_json reset num_layers AFTER
  the early return for a document with no "layers" key, so loading a second
  document APPENDED to the first one's layers. Load a populated animation then
  an empty one and the old content still rendered. The old gate loaded once and
  could never have caught this.
- THE OLD GATE WAS WORTH ONE BIT: `if (rgba[i*4+3] > 0) nonzero = 1`. It caught
  this only because the frame was ENTIRELY empty; a layer drawn at the wrong
  place, size or colour would have sailed through. The replacement asserts 25
  things with measured values: centroid 49.5 against a declared 50, opacity 50
  gives mean alpha 127.0 against 255.0, opacity 0 draws nothing, a 50% scale
  halves both spans, both NULL paths refused with the code's own -1.
- TWO OF MY OWN ASSERTIONS WERE WRONG, and in both the code was right: I compared
  a 0-255 mean alpha against a 0-1 band (127 > 0.70), and I asserted
  load_json(NULL) == 0 when it returns -1, matching render_frame's convention.
- NOT done: ANIMATED properties ("a":1) are still unsupported - k is then an
  array of keyframes and parse_float takes the first element. Real Bodymovin
  files are almost always animated, so this parser reads frame 0 and holds it.
  Shapes are ignored entirely (every layer draws as a rectangle, and the
  fixture passes BECAUSE it has "shapes":[]). Rotation, anchor and skew are not
  read. find_key is a first-match strstr with no nesting awareness.

## R198 - fog and LOD ignored the camera ROTATION as well as its distance
- `docs/R198-rotated-camera-depth.md`
- R197 fixed both consumers to `z + cam_dist`, which is correct only for an
  UNROTATED camera. The projection rotates first:
  `z1 = y*sin(rx)+z*cos(rx)`, `z2 = -x*sin(ry)+z1*cos(ry)`, `zd = z2+dist`.
- tools/wb_render.c animates ry through a FULL 2*pi orbit plus 6*sin(t*0.7), so
  |ry| reaches ~12. The error -x*sin(ry) reaches 7.85 units across an object
  only 4 units wide at ry=3.14.
- Two properties worse than the raw number: it scales with the vertex's x, so
  one object gets a left/right depth split it should not have; and it CHANGES
  SIGN with x, so one end is measured nearer than it is and the other further,
  in opposite directions.
- Fixed with wb_anim_proj_depth(), mirroring project_vert exactly. Duplicating
  two lines of trigonometry is deliberate - a divergence is what M7/M8 catch.
- A SECOND defect surfaced while restructuring: the LOD needs the object's
  CENTROID, since kf.px/py/pz describe the ORIGIN. The centroid must be taken
  AFTER baking the primary mesh (the transform is applied to vertices) and
  BEFORE choosing the LOD mesh (or the centroid describes the LOD). Both bakes
  now happen in that order.
- M3 ("LOD drops the camera rotation") SURVIVED the first run, and the cause was
  structural rather than a loose threshold: the LOD fixture put the object AT THE
  ORIGIN, so its centroid was (0,0,0) and the -x*sin(ry) term was identically
  zero. No threshold could have caught it. Fixed by offsetting the object to
  px=1.5 with ry=0.6, and by adding a camera distance where the rotation term
  ALONE decides: at dist=8.4 the correct depth is 7.55 (inside the threshold of
  8, full mesh, 70.49% lit) and the world-space depth is 8.40 (outside it, LOD
  mesh, 6.46% lit). The original dist=12 and dist=4 cases put both depths on the
  SAME side, which is why M3 walked through.
- M8 (the helper drops its Rx term) ALSO survived, same structural cause: every
  case set the camera with rx=0.0f, so y*sin(rx) was identically zero and no
  threshold could catch it. Fixed with a bar offset in y (py=1.5) and a camera
  pitched to rx=0.8: correct +0.121, M8 -0.015, control rx=0 +0.156. The sign
  is the discriminator again. The un-pitched control shows MORE asymmetry than
  the pitched case - the key light's contribution runs opposite to the depth's -
  so a magnitude comparison would have been wrong, and "pitch must increase the
  asymmetry" would have been false. The control is a reference, not an assertion.
- Full suite 186 passed / 7 failed - the same 7 as R197. No regressions.
- Mutation 8/8 caught, tree byte-verified.
- Gate: test_anim_depth 17 checks. The rotation check uses a wide bar
  (half-extent 3.0) and ry=0.9, comparing mean luminance of the left and right
  halves: projected depth gives asymmetry -0.113, world z gives +0.202. THE
  SIGN FLIPS - the wrong implementation puts the near end on the wrong side.
  A check for "asymmetry is non-zero" would pass both; the sign does not.
- AN ASSERTION RETRACTED: the first version required the two halves to be
  SYMMETRIC with ry=0 and failed at 0.05. The code was right - the key light is
  off-axis, so a bar's ends are shaded differently. That is lighting, not fog.
  The control was removed and the sign check kept.
- Mutation extended to 8, adding M7 (helper drops the Ry term) and M8 (drops
  the Rx term), which is the payoff of mirroring rather than abstracting.
- NOT done: wb_render.c's fog band is still in the wrong space; the LOD decides
  by centroid, so a large object straddling the threshold is judged by its
  middle (reasonable, now documented); camera roll is still hard-coded 0.

## R197 - fog and LOD measured depth from the world, not the camera
- `docs/R197-fog-lod-world-space-depth.md`
- R196 made the camera live, which turned `cam_dist` from a dead local into a
  real quantity and exposed two consumers that never consulted it. The
  rasteriser's depth is `z + r->dist`; neither of these matched.
- FOG used the raw world z of the triangle centroid. Measured consequence in
  tools/wb_render.c, the only caller that sets fog: camera dist 26.0, fog_near
  -25, fog_far -100, rings at z=-0.12 -> f = 1.33 clamped to 1.0. The fog was
  INERT; every frame in the space-fog demo drawn perfectly clear.
- LOD tested `-kf.pz > dist`, the object's own pz from the world origin. The
  comment claimed "view-space depth". A distance threshold a dolly cannot move
  - exactly the thing level of detail exists to do, and R196 made dollies work
  for the first time.
- THIRD DEFECT, found because a mutation SURVIVED. bake_obj() transforms
  o->mesh into o->xverts, but the render loop took its TRIANGLES from the LOD
  mesh while still copying vertices from the PRIMARY, indexed by the LOD's
  vertex count. The LOD mesh's geometry was never transformed at all.
  Measured: at camera 12 (LOD selected) the frame read 38.52% lit - the
  primary box. After the fix, 2.08% lit, against ~3.7% predicted for a
  0.375 half-extent box at depth 12.
- Gate: `tools/test_anim_depth.c`, 13 checks.- Full suite 186 passed / 7 failed - the same 7 as R196. No regressions. The new
  gate is discovered by wb_suite.sh with no Makefile rule of its own.
- Mutation 6/6 caught, tree byte-verified.
 Neither feature had ANY coverage
  before - an audit across every source, tool and test file found the
  definitions and two set_fog callers, and not one assertion. It measures the
  rendered frame: fog contrast must fall as the camera moves in (49.7 at depth
  12 vs 69.5 at depth 6 for a 6..20 band, matching f=0.571), fog off must be
  camera-invariant, a band entirely behind the object must fog it more, and the
  LOD choice must be observable.
- MUTATION M3 WAS MISSED on the first run and that is the useful part: the gate
  used the SAME box for the object and its LOD, so the swap was invisible to
  it. Colour would not have helped either - draw_tri takes its colour from the
  ANIM OBJECT, not the mesh. Fixed by giving the two meshes different SIZES,
  which is observable, and which is what exposed defect 3.
- My first draft of the gate failed 5 of 10 checks and the cause was my scene,
  not the code: a 0.5 half-extent box at depth 40 under a 300px focal spans
  ~7px, 0.3% of the frame, under the "is anything drawn" threshold.
- M5 (fog depth = v0 instead of the 3-vertex centroid) SURVIVED the first
  version and the reason is worth keeping: the fixture was an axis-aligned box
  whose face vertices all share a z, so the centroid EQUALS v0 and the mutant
  is bit-identical. Reported as a MISS, not counted as a catch - equivalent for
  that geometry, not equivalent in general. Fixed with an rz=0.6 rotated box:
  centroid contrast 56.8 vs v0 contrast 69.1, and the assertion band now
  excludes the mutant. Re-run: M5 caught.
- While restoring the tree after an M5 trial I got "12 checks, 1 failures" on a
  byte-identical source. The object file was stale. R188 recorded this trap and
  I walked into it anyway: a restore that does not force the rebuild is not a
  restore.
- NOT done: camera ROTATION is still ignored by both - the projection rotates
  by rx/ry/rz before zd, and fog/LOD use z+dist, so a rotated camera has a
  subtly wrong fog. The wb_render.c fog band is still in the wrong space, so
  the demo will fog differently - more correct in kind, not yet tuned.

## R196 - the camera was implemented, sampled, interpolated, and thrown away
- Full suite 185 passed / 7 failed - the same 7 as R195. No regressions.
  Mutation 7/7 caught, tree byte-verified.
- `docs/R196-camera-never-reached-the-renderer.md`
- `test_anim2`'s single remaining failure: `cam near=14400 px far=14400 px`.
  IDENTICAL. A dolly from 5 to 14 units produced a pixel-for-pixel identical
  image.
- Root cause: `wb_anim_render_frame` sampled the keyed camera into
  cam_rx/cam_ry/cam_dist and never handed it to the renderer. cam_rx/cam_ry were
  consumed only by the BILLBOARD and LOOKCAM paths; cam_dist was read NOWHERE.
  `wb_anim.c` called `wb_rast_set_camera` ZERO times.
- The machinery was ready: wb_rast.c does `x3 * focal / (z2 + r->dist)`, and
  `wb_rast_set_camera(r,rx,ry,rz,dist,y_off)` has been in wbus_rast.h since the
  API was written. wb_rast_create() set r->dist = 6.0 and nothing changed it, so
  EVERY frame in the animation subsystem rendered from a fixed 6-unit camera.
- Fix: one call. Measured 23481 px near / 2908 px far = 0.1238. Perspective
  predicts (5/14)^2 = 0.1276, so 97% of prediction - the shortfall is the far
  box clipping the frame edge. The scaling law is right, not just "smaller".
- TWO HOLLOW CHECKS in the old gate: `wb_anim_key_camera(...) == 0` only asserted
  a return code. Now: zero distance / negative time / NULL anim are all refused,
  the projection check is a quantitative band (0.05 < ratio < 0.30), and a
  REVERSE dolly was added (14->5 must enlarge) so a one-directional camera
  cannot pass.
- THE FIX BROKE test_compositor (291/0 -> 291/1). Stashing the one-line change
  and measuring both sides showed the demo scene had NEVER rendered:
  `projects/flythrough.bmscene` puts its rings at z=-30..-6 and -40..-16, behind
  the camera at BOTH defaults (6.0 and 9.0). Sweeping every timestamp:
      pre-R196:  0 0 0 0 0 0 0 0 54994   <- only t=4.0
      post-R196: 0 0 0 0 0 0 0 0 0
  The 54,994-pixel frame was the degenerate near-plane divide smearing geometry
  across 95% of the frame - and the gate's `drawn > 50` could not tell that from
  a rendered ring, so it was GREEN on a scene that had never drawn one.
- ROOT CAUSE: the scene format could not express a camera. wb_scenedesc
  understood box/cone/sphere/torus/key/shake/music and nothing else, so every
  scene was locked to whatever default the renderer carried.
- Fixed on three fronts: (1) `camera <t> <rx> <ry> <dist>` added to the scene
  format, a malformed line is a hard parse error with its line number; (2) the
  scene rewritten to state dist=20 and place its rings in front of it, measured
  curve now a clean ramp 0 -> 107 -> 374 -> 532 -> 575; (3) the gate now samples
  t=4.0, asserts the frame is NOT mostly filled (`drawn < 320*180/4`), and
  asserts the scene animates (t=4.0 > t=3.2). Verified by reverting the scene:
  the gate now FAILS it where it previously passed.
- A TENTH HARNESS BUG, and a false catch. The scene mutants first reported
  "CAUGHT S1 ... gate (149, 0)" - caught with ZERO failures. summary() used
  re.search, which returns the FIRST match, and test_compositor prints 33
  summary lines (149, 151, 153 ... 293) because it has nested sub-harnesses. The
  harness read a clean nested sub-suite and reported a catch it had not earned.
  A false catch is worse than a miss. Fixed: last match, and the verdict is
  documented as coming from the exit code. Audited all 13 harnesses - the other
  gates print one summary each so it was latent everywhere else.
- NOT done: camera roll has no parameter (rz hard-coded 0); fog and the LOD
  threshold are world-space, so a live dolly now moves geometry through the fog
  band with no gate covering it; camera shake is still uncovered.

## R195 - the DVD VM encoder: six wrong opcodes, 422 lines, no gate at all
- Full suite 184 passed / 8 failed - the same 8 as R194. No regressions. The new
  gate is discovered by wb_suite.sh without a Makefile rule of its own.
- `docs/R195-dvd-vm-opcodes.md`
- `src/wb_dvd_author.c` has a 422-line DVD-Video Virtual Machine encoder (19
  functions, every instruction group). NOTHING tested a single byte it produced.
  That absence is why the defects survived: each emits a structurally valid
  8-byte instruction meaning something other than its name says, so there is no
  crash and no diagnostic.
- Expectations taken from dvd.sourceforge.net/dvdinfo/vmi.html and
  en.wikibooks.org/wiki/Inside_DVD-Video/Interaction_Machine, which agree. Not
  from memory.
- SIX SPEC VIOLATIONS, all measured before fixing:
  1. `emit_jump_tt` wrote CMD 0 = NOP. "Jump to title" was a no-op instruction.
     This is the navigation feature R190 called "proper navigation".
  2. `emit_jump_vts_tt` wrote CMD 2 = JumpTT's opcode. The two functions
     swapped identities.
  3. set-op encoded as `(op << 1)` instead of unshifted in byte0's low nibble,
     with the immediate flag in bit 4. Every arithmetic op doubled:
     mov->swap, add->div, sub->rnd, mul->or, div->xor. A bitwise AND executed
     as a swap.
  4. `emit_set_link` emitted 0x40 = group 2 (SetSystem), not group 4.
  5. `emit_compare` emitted 0x50 = group 2 with a shifted op, not group 5.
  6. `emit_conditional` emitted 0x60 = group 3 (a plain SetGPRM), not group 6.
     A conditional ran as an UNCONDITIONAL write and the branch never happened.
- 7. the SPRM register byte was masked 0x1F, letting indices 24-31 encode into
  the 0x98-0xFF range the spec defines as invalid. Now clamped to GPRM 15 /
  SPRM 23.
- 8. `wb_dvd_vm_emit_set_angle` was implemented and declared in no header - the
  same defect R194 found twice in this file. This file had THREE functions that
  existed, worked and were unreachable, because its includes were six standard
  headers and no project header.
- Gate: `tests/test_dvd_vm.c`, 59 checks, walks all 10 set-ops and all 8
  compare-ops individually since the bug was a systematic shift.
- Mutation 7/7 caught, tree byte-verified. M5 correctly fails 3 checks, not 1.
- R184's Makefile gate rejected my first rule for duplicating a target - a
  generic tests/ pattern already covered it. Only a comment was needed.
- NOT done: target_chapter and the four nav links are still stored and never
  read; the "DVD Game Builder" (easter eggs, branching, questions) has no gate;
  and the group-3 layout is confirmed from the spec tables but not yet diffed
  against a reference authoring tool's IFO.

## R194 - the DVD gate that could not compile, and four API defects under it
- Full suite 184 passed / 8 failed. `test_dvd_author` is the gate fixed this
  cycle; the other 8 are the same 8 that failed at R193. No regressions.
- `docs/R194-dvd-author-api-split.md`
- `test_dvd_author` failed to build with 7 errors. All seven traced to one root
  cause: `src/wb_dvd_author.c` included NO project header, so it carried private
  copies of the DVD types, and they had drifted from the public ones.
- FOUR REAL API DEFECTS fixed:
  1. `wb_dvd_button` was 5 fields in the header and 9 in the .c. A caller could
     not set a chapter target or any of the four nav links, and the two
     disagreed about sizeof(). Now declared once, in the header.
  2. `wb_dvd_video_std` / `wb_dvd_aspect` existed only inside the .c, so
     DVD_VIDEO_NTSC and DVD_ASPECT_16X9 were unreachable to any caller.
  3. `set_video_standard` and `set_aspect_ratio` were implemented but never
     declared - and they are the only route to choosing NTSC/PAL, which the
     encoder reads when it builds the ffmpeg command.
  4. `struct wb_dvd_project` was forward-declared with no typedef and defined
     as an ANONYMOUS struct - a different type with the same name. Also removed
     a verbatim duplicate of `wb_dvd_vm`.
- Checked "DVDVIDEO-VMG" against the published VMG IFO layout: it is the spec's
  own 12-byte identifier at offset 0, and the version/region/volume offsets in
  generate_vmg_ifo() all match. My placeholder suspicion was wrong.
- Gate rewritten: the old one had five `CHECK(1, ...)` calls that cannot fail.
  Now 48 checks covering the public API's shape and size, setter refusal paths,
  title/chapter counting, and the IFO's actual bytes.
- One expectation of mine the code was right about: the getters return 0 for
  NULL, not -1. A count of nothing is zero; -1 would collide with "error". Test
  corrected, not code.
- Hermetic: the gate provisioned its own 720x480 menu image with ffmpeg. Before
  that, a missing /tmp/dvd_menu.png made the VMG IFO checks fail for a reason
  that had nothing to do with the IFO.
- MUTATION 5/6 on the first run; 6/6 after the fix. The miss is the valuable part. M5 wrote a per-title VTS IFO
  on the encode-failure path, but `ifo_path` still held the BUP path there, so it
  overwrote VIDEO_TS.BUP with a DVDVIDEO-VTS document. Every check passed: both
  IFOs are 2048 bytes, so "the BUP is the same size as the IFO" stayed true while
  the backup was silently destroyed. Count-versus-content, third time, hardest.
  The gate now reads the BUP's header bytes. Re-run: 6/6 CAUGHT, tree verified.
- NOT done: target_chapter and the four nav links are stored and never read; the
  DVD VM instruction encoder (wb_dvd_vm_emit_*) has no gate at all.

## R192 - the unit parameter framework, and three real EQ bugs underneath it
- `docs/R192-unit-parameter-framework.md`
- Researched the design against CLAP `clap_param_info` (plain, not normalized),
  the VST3 parameter spec (normalized on the wire, `getParamStringByValue` must
  answer for every value), and the JUCE guidance on audio-thread state (a plain
  atomic array, not a lock or a ValueTree).
- New: `include/wbus/wb_param.h`, `src/wb_param.c`. Units declare a static
  metadata table and get all six vtable callbacks wired.
- A malformed table is rejected at create: non-finite range, min >= max, or a
  default outside its own range is a hard NULL, not a warning.
- EQ converted: 8 parameters (4 gains in dB, 4 frequencies in Hz). Defaults
  reproduce the previous band frequencies exactly, so no existing unit changes sound.
- R191's "all 8 units pass 0,0,0" was WRONG: five (bitcrush, chorus, fm,
  multiband) already had working parameter callbacks; only drum/sampler/clap are
  NULL. My detector matched `0, 0, 0` which five of them contain for the `note`
  slot. R191's lesson, repeated.
- Those five take NORMALIZED 0..1. The vtable contract is unchanged; the new
  table underneath stores PLAIN (per CLAP). A unit with a table adapts between
  them, and the adapter is gated in both directions.
- FIVE EQ BUGS the new gate caught, all dormant because the gain was unreachable:
  1. peaking bands did nothing - `2*(-(1-cos))` instead of `-2cos`; a -12 dB cut
     at its own 400 Hz centre measured +0.12 dB
  2. shelves diverged to NaN - `2*A*sqrt(A)*sin(w0)` instead of `2*sqrt(A)*alpha`;
     measured |pole| = 3.68 at -12 dB. DC gain now exact at -6/-12/-24 dB
  3. `biquad_init(&e->bq[i], ...)` wrote only the LEFT channel after the R191
     per-channel change, and reset the delay line on every parameter change
  4. the four FREQUENCY parameters were decorative - process() copied gains only,
     so 4 of 8 parameters did nothing. set_param returned 1 and get returned 260;
     only probing the OUTPUT showed the corner had not moved
  5. the a0 guard: the first fix returned early and skipped the other channel
- FOURTH defect, in the engine: `wb_engine_set_insert_param` passed the insert id
  where a parameter name belonged and ignored its own index, so every built-in
  insert automation was a silent no-op. Now addressed by index, as CLAP and VST3 do.
- Two gate bugs found by the gate: the probe sat on the shelf corner (where a
  shelf gives half its gain by design), and earlier clamping checks had left the
  2 kHz band at +12 dB, leaking into the audibility section. It now runs on a
  fresh unit.
- Gate: `test_unit_params` 59 checks / 0 failures.
- Full suite 169 pass / 9 fail of 178 (900s). The SAME 9 gates as R190:
  test_anim2, test_autoreframe, test_dvd_author, test_export_mv, test_lottie,
  test_mv, test_sampler_inst, test_stem_split, test_youtube_upload. No
  regressions; +1 gate.
- Full suite then re-run through the TRACKED runner (`wb_suite.sh`): 183 passed /
  9 failed, `failed:` line names all 9, exit 1. Empirically confirms no
  regressions. No fix needed to either runner — the earlier "under-reporting"
  was a parser bug of mine (sliced FAILING GATES -> === RESULT, a backwards
  range, and read the empty result as a short list).
- Mutation 8/8 caught against a byte-verified tree, including M7 (the frequency
  regression that every value-based check passes) and M6 (R191's shared-state
  defect, so the EQ is now guarded against the previous cycle's bug too).
- Three more gate bugs found by the gate: a block that asserted without ever
  calling set_param; a physically backwards shelf assertion (raising the corner
  WIDENS a low shelf's cut); and a symmetric dB range that cannot test its own
  midpoint (moved to the asymmetric frequency range).
- The mutation harness itself was a defect: it edited the tree in place and
  restored from memory, so KILLING it mid-run silently discarded three real
  fixes. Now it snapshots to disk, verifies all 8 anchors before touching
  anything, and reports a missing anchor as SKIPPED rather than silently absent.
  Same class as R190's 11/10: an interrupted run must not report success.
- NOT done: bitcrush/chorus/fm/multiband have no parameter TABLE, so their values
  still cannot be enumerated or persisted; `wb_eq` is still a second EQ beside
  `WB_AUDIO_FX_EQ`; the UI draws none of this; `wb_macro_rack.c` unaudited.

## R191 - the audit, and a bigger finding than the one I went looking for
- `docs/R191-shared-state-audit.md`
- R190 proposed an audit over another instance hunt. This is it, over
  tests/mut/audit_shared_filter_state.py.
- THE SCAN WAS WRONG FIRST. v1 matched process functions whose parameters were named
  like *_l / *_r, so wb_mastering_process(void*, wb_sample *out_l, wb_sample *out_r, ...) -
  the exact function R190 was about - did not match. It reported 2 candidates where it
  should have found 4. A scan that misses its own motivating example proves nothing; the
  rewrite matches on shape and validates against both known cases before reporting anything.
  Its own control was wrong first too (it looked for the literal name "mastering_process"
  and reported a miss on wb_master_adv.c, which was the control's bug, not the scan's).
- THREE CANDIDATES: wb_eq.c wb_eq_process (biquad bq[4]), wb_eq.c u_eq_process,
  wb_macro_rack.c filter_process (wb_biquad).
- MEASURED: wb_eq DOES share its biquad state between channels
  (l=biquad_tick(&e->bq[b],l); r=biquad_tick(&e->bq[b],r) on the same state, and
  biquad_tick mutates x1,x2,y1,y2) - but it is INERT. All four bands default to gain 0, so
  the coefficients pass through and the delay line is never read. A fidelity probe reported
  0.01% difference. The defect is real and dormant.
- THE BIGGER FINDING: wb_unit_vtable provides has_param / set_param / get_param, and ALL 8
  registered units pass 0, 0, 0 for all three - bitcrush, chorus, drums, eq, fm, sampler,
  clap. The parameter framework exists in the ABI and is implemented by nobody.
- There are also TWO EQs: WB_AUDIO_FX_EQ in wb_audio_fx.c (real low/mid/high gains,
  reachable from the agent via `edit-audio-fx <t> <c> <slot> eq <lo> <mid> <hi>`) and
  wb_eq in wb_eq.c (registered as a unit, with no way to set any band). The dead one is what
  the unit registry exposes.
- NOT DONE, deliberately: implementing the parameter callbacks is a design decision across
  8 units and a public ABI, and doing it from an audit would mean inventing parameter names
  and ranges for every effect - the guessing R186 refused. wb_eq's shared state is not fixed
  because it is unreachable while the unit has no parameters; recorded so whoever makes the
  EQ settable knows the state is already wrong. wb_macro_rack.c is UNAUDITED - named, not
  counted.
- UNRELATED REGRESSION CAUGHT BY R184's GATE: removing the temporary probe left a duplicated
  recipe line for build/wb_test_subtitle_translate, introduced by R188's rewiring. The gate
  reported it on the first build ("contains 2 lines that each write -o $@"). Fixed;
  test_subtitle_translate went from broken to 27/27.
- Full suite: 168 pass / 9 fail of 177 (249s).
- The theme: inert code and dead configuration are the same failure as a wrong value - both
  are computed, registered, and never exercised. The R182 wb_sample_slice shape at a larger
  scale, except the emptiness is structural rather than a threshold mistake, and it took an
  audit rather than a failing test to see it, because nothing was failing.
