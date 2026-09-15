# R149 Gap Analysis — What Big Mac YTPMV Still Needs

## Current State: ~10% of world-class YTPMV

### ✅ WHAT EXISTS (and works, tested)
| Module | LOC | Status | Tests |
|--------|-----|--------|-------|
| wb_ytpmv_engine.c | 336 | Bank select, pitch match, vowel detect | ✅ 17 checks |
| wb_ytpmv_renderer.c | 258 | Beat-synced composite, phoneme timeline | ✅ |
| wb_ytpmv_vfx.c | 475 | Zoom/shake/flash/color effects | ✅ |
| wb_ytpmv_vfx_pipeline.c | 305 | Beat grid → ffmpeg filter generation | ✅ |
| wb_ytpmv_machine.c | 576 | Gross Beat stutter, sidechain, formant shift | ✅ |
| wb_ytpmv_lipsync.c | 337 | Viseme engine, phoneme-to-mouth mapping | ✅ |
| wb_ytpmv_composite.c | 315 | Multi-layer compositing, chromakey | ✅ |
| wb_ytpmv_trigger.c | R148 | MIDI→video trigger, bounce, clones | ✅ 18 checks |
| wb_chromakey_engine.c | 130 | Pixel-level green screen | ✅ |
| wb_3d_overlay.c | 679 | 3D mesh overlay, 60+ meta-layers | ✅ |
| wb_3d_camera.c | — | Full 3D camera with DOF | ✅ |
| wb_formant.c | 186 | Formant-preserving pitch shift | ✅ |
| wb_sampler.c | 102 | Sample playback instrument | ✅ |
| wb_smf.c | 255 | Standard MIDI File parser | ✅ |
| wb_yin.c | 155 | YIN pitch detection | ✅ |
| wb_pitch_correct.c | 202 | Scale-aware pitch correction | ✅ |
| wb_stutter.c | 214 | Stutter/retigger engine | ✅ |
| wb_sidechain.c | 205 | Sidechain compressor | ✅ |
| wb_beat_sync.c | 208 | Beat detection and sync | ✅ |
| **TOTAL** | **~7,000+** | | **788 checks, 0 failures** |

### ❌ WHAT'S MISSING (the 90%)

#### CRITICAL (blocks end-to-end production)
1. **No end-to-end render** — Engine produces data but never writes an MP4
2. **No MIDI→audio render** — MIDI + samples → audio file (WAV/OGG)
3. **No project save/load** — Can't save/load YTPMV projects
4. **No batch sample import** — Loading 20K samples one-by-one is impossible

#### HIGH PRIORITY (quality blockers)
5. **No sentence mixer** — Can't rearrange phonemes into new words
6. **No loop point detection** — Samples click/pop at boundaries
7. **No crossfade between samples** — Hard cuts between different characters
8. **No loudness normalization** — Some samples too quiet, others too loud
9. **No video speed matching** — Video duration must match audio duration
10. **No lip-sync accuracy** — Mouth doesn't match vowel shape

#### MEDIUM PRIORITY (pro features)
11. **No 3D matte painting background** — Static backgrounds only
12. **No parallax depth layers** — Everything is flat 2D
13. **No particle systems** — No bokeh, confetti, explosions
14. **No camera animation** — No pan/tilt/zoom keyframes
15. **No clone/stack effect** — Pringles meme needs N clones of same character
16. **No bounce physics** — Characters don't bounce to beat
17. **No audio-reactive effects** — Visuals don't react to audio level
18. **No transition effects** — Hard cuts between clips
19. **No text/caption overlay** — No lyrics or meme text
20. **No background music** — No backing track support

#### LOW PRIORITY (nice to have)
21. **No video export presets** — YouTube/TikTok/Twitter formats
22. **No undo/redo** — Can't undo mistakes
23. **No preview** — Must render to see result
24. **No batch processing** — Can't render multiple songs

## The 125-Aspect Checklist (from R145 wiki)

### Audio (40 aspects) — 8/40 implemented (20%)
✅ Phoneme detection, pitch detection, pitch correction, instrument mapping
✅ Formant preservation, sample rate consistency, fade in/out
❌ Loop point detection, sustain region, attack preservation
❌ Velocity sensitivity, per-note panning, timing offset
❌ Beat grid quantization, swing/groove, harmony generation
❌ Stutter/retigger, ADSR envelope, velocity variation
❌ Sentence mixing, crossfade, loudness normalization
❌ True peak limiting, dynamic compression, stereo width
❌ Reverb/delay, EQ per character

### Video (40 aspects) — 5/40 implemented (12.5%)
✅ Chromakey, video speed adjustment, scale/transform
✅ Beat-synced zoom, color grading
❌ Lip-sync accuracy, transition effects, picture-in-picture
❌ Overlay positioning, rotation/angle variation
❌ 3D camera perspective, depth of field, parallax
❌ Particle systems, audio-reactive effects, motion blur
❌ Strobe, RGB shift, deep fry, VHS/glitch
❌ Datamosh, pixel sorting, chromatic aberration
❌ Kaleidoscope, mirror/flip, time-remapping
❌ Impact frames, recursion, text overlay
❌ 3D matte stacking, bounce animation

### Motion & Compositing (25) — 3/25 implemented (12%)
✅ Beat grid, beat-synced effects, character positioning
❌ 3D matte painting background, animated nebula
❌ Mouth movement amplification, eye tracking
❌ Body bounce, background scroll, foreground elements
❌ Depth layering, camera pan/tilt/zoom
❌ Light flashes, shadow movement, reflection
❌ Fog, lens flare, bokeh particles
❌ Confetti/explosion, screen shake, letterboxing

### Production (20) — 2/20 implemented (10%)
✅ MIDI import, BPM detection
❌ Song selection, key transposition, time signature
❌ Arrangement structure, multi-character mixing
❌ Project save/load, preview, export presets

## Priority Order for R149+
1. **End-to-end render** (wire existing engine → ffmpeg → MP4)
2. **MIDI→audio render** (MIDI + samples → WAV)
3. **Batch sample import** (load 20K samples from depot)
4. **Project save/load** (serialize/deserialize)
5. **Loop point detection** (seamless sustain)
6. **Sentence mixer** (rearrange phonemes)
7. **Loudness normalization** (-14 LUFS target)
8. **Video speed matching** (setpts to match audio)
