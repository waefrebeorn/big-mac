# R148 — YTPMV Depot Pipeline + MIDI-to-Video Trigger

## What was built

### 1. wb_ytpmv_trigger.c (R148) — MIDI-to-Video Trigger
**File**: `src/wb_ytpmv_trigger.c`
**Tests**: 18 new selftest checks (770 → 788 total)

Bridges the gap between Big Mac's audio engine and video compositor:
- `ytpmv_trigger_add_clip()` — Register video clips with MIDI note mapping
- `ytpmv_trigger_find_clip()` — Closest-root selection (same algorithm as audio bank)
- `ytpmv_trigger_bounce()` — Parabolic beat-synced bounce physics
- `ytpmv_trigger_set_clones()` — Clone/stacking for Pringles meme effect
- `ytpmv_trigger_set_camera()` — 3D camera positioning
- `ytpmv_trigger_generate_render_cmd()` — Full ffmpeg filter_complex generation
- `ytpmv_trigger_scan_dir()` — Auto-scan depot for clips

### 2. mk_ytpmv_depot.c — Depot Instrument Builder
**File**: `tools/mk_ytpmv_depot.c`

Scans `~/ytpmv_assets/samples_audio/` and builds a `wb_ytpmv_bank`:
- Scans 10,248 audio samples
- Found 211 SpongeBob samples → 16 pitched instrument samples
- MIDI range: 38-67 (73-392 Hz)

### 3. Python Tools (depot preprocessing)
**Files**: `~/ytpmv_assets/tools/`
- `cut_samples.py` — Silence/scene detection → 937 video + 11,807 audio samples
- `build_drumkit.py` — Percussion extraction → 21 drum samples
- `classify_samples.py` — YIN pitch + LPC vowel → SQLite index (pipeline.db)
- `ytpmv_pipeline.py` — Master pipeline (ingest/analyze/index/query/midi-map)

### 4. Sample Depot Organization
**Structure**: `~/ytpmv_assets/`
- `audio/` — 166 original OGG by character
- `samples_audio/` — 19,989+ cut audio samples (284MB)
- `samples_video/` — 937 cut video clips (97MB)
- `greenscreen/` — 318 GS clips (murdoink/memes/stock/characters)
- `drum_kit/` — 21 drum one-shots (81MB)
- `sfx/` — 33 meme sounds
- `video/` — 92 original sources
- **Total: 34,211 files, 6.6GB**

### 5. Pipeline Database
**File**: `~/ytpmv_assets/pipeline.db` (SQLite)
- 20,247 samples indexed
- Schema: samples, green_screen, midi_mapping
- Indexes: character, midi_note, vowel

## Test Status
- 788 checks, 0 failures
- All YTPMV tests pass: vowels, bank select, engine, character, trigger

## What's Next (R149+)
- [ ] Finish classifier (pitch/vowel for 20K samples)
- [ ] End-to-end render test (actual MP4 output)
- [ ] 3D matte painting integration (wb_3d_overlay → trigger)
- [ ] Sentence mixer (phoneme concatenation for new words)
- [ ] Project save/load (wb_ytpmv_project serialization)
