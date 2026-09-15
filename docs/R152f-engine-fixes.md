# R152f — Big Mac Engine Fixes

## Gaps Fixed

### 1. MAX_SAMPLES too small (16 → 128)
**File**: `src/wb_ytpmv_engine.c`
**Problem**: Could only hold 16 samples — not enough for chromatic instruments
**Fix**: Increased to 128, matching header

### 2. MAX_NOTES too small (256 → 16384)
**File**: `src/wb_ytpmv_engine.c` + `include/wbus/wbus_compositor.h`
**Problem**: Gourmet Race has 1344 notes — old limit of 256 truncated the song
**Fix**: Increased to 16384 in both .c and .h

### 3. ZCR pitch detection → Autocorrelation
**File**: `src/wb_ytpmv_engine.c` (`wb_ytpmv_find_vowels`)
**Problem**: Zero-crossing rate measures noisiness, not pitch. Produced garbage vowel segments.
**Fix**: Replaced with autocorrelation pitch detection (finds fundamental frequency from signal periodicity)

### 4. Sample selection too few (3 → N across range)
**File**: `src/wb_ytpmv_engine.c` (`wb_ytpmv_select_samples`)
**Problem**: Only picked low/mid/high samples — not enough for chromatic instrument
**Fix**: Picks samples at regular MIDI intervals across the full detected range

### 5. No audio rendering
**File**: `src/wb_ytpmv_engine.c`
**Problem**: Engine planned (assigned samples) but never rendered audio
**Fix**: Added `wb_ytpmv_engine_render()` — mixes all notes into audio buffer with:
- Real sample audio playback (resampled for pitch shift)
- Fade envelopes to prevent clicks
- Velocity-based gain
- Normalization

### 6. No sample audio loading
**File**: `src/wb_ytpmv_engine.c`
**Problem**: Bank stored file paths but never loaded audio data
**Fix**: Added `wb_ytpmv_bank_load_sample()` — loads WAV/OGG (via ffmpeg conversion) into float buffer

### 7. No WAV export
**File**: `src/wb_ytpmv_engine.c`
**Problem**: Rendered audio stayed in memory, never written to disk
**Fix**: Added `wb_ytpmv_engine_write_wav()` — writes 16-bit PCM WAV

### 8. No end-to-end MP4 rendering
**File**: `src/wb_ytpmv_engine.c`
**Problem**: No single function to go from arrangement → MP4
**Fix**: Added `wb_ytpmv_engine_render_mp4()` — renders audio → writes WAV → composites video → MP4

### 9. Machine-gun effect (no debouncing)
**File**: `src/wb_ytpmv_engine.c`
**Problem**: Every MIDI note triggered a sample, even if same pitch played 10ms later
**Fix**: Added per-pitch debounce (50ms minimum between same-pitch triggers)

### 10. Sample struct too small
**File**: `include/wbus/wbus_compositor.h`
**Problem**: `wb_ytpmv_sample` had no audio data pointer
**Fix**: Added `float *audio_data` and `int audio_frames` fields

## Engine API (Complete)
```c
wb_ytpmv_engine_init(&engine);                    // Initialize
wb_ytpmv_bank_add(&engine.sample_bank, ...);      // Add samples (up to 128)
wb_ytpmv_bank_load_sample(&engine.sample_bank, i, ffmpeg_path);  // Load audio
// Load MIDI notes into engine.arrangement.notes
wb_ytpmv_engine_process(&engine);                 // Assign samples + debounce
wb_ytpmv_engine_render(&engine);                  // Mix audio
wb_ytpmv_engine_write_wav(&engine, "out.wav");    // Export WAV
wb_ytpmv_engine_render_mp4(&engine, "out.mp4", ffmpeg_path);  // Full MP4
```

## Test Results
**822 checks, 0 failures** (up from 807)

## Remaining Gaps
- Vowel-aware sample selection (library exists but not connected)
- FX pipeline (stutter, glitch, sidechain from wb_ytpmv_machine.c)
- Video clip matching (engine assigns clips but doesn't render them)
- Better source samples (data problem, not code)
