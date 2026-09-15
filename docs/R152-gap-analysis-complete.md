# R152 — Complete YTPMV Pipeline Gap Analysis

## Current State
- Render produces 2:10 MP4 with 854x480 video and mono audio
- Audio is cacophonous: all samples overlap into noise
- Video has black gaps between 8 deduplicated clips
- Mean volume: -32.1 dB (too quiet)

## Critical Gaps Identified

### GAP 1: No Pitch Shifting (CRITICAL)
**Problem**: Samples are played at their recorded pitch. SpongeBob samples are MIDI 31-71, Gourmet Race needs MIDI 53-70. While there's overlap, the samples aren't musically tuned to the melody.
**Impact**: Notes sound wrong — a "Band Geeks" sample at MIDI 53 doesn't match when the melody needs MIDI 65.
**Fix**: Integrate wb_pitch_shift.c into the render pipeline. For each note, detect source pitch, calculate shift ratio, apply phase vocoder.

### GAP 2: No Sample Selection Strategy (CRITICAL)
**Problem**: Every MIDI note triggers a sample. 1344 notes × ~1s average = massive overlap. YTPMVs use 1-3 signature samples played as an instrument.
**Impact**: Cacophony — all samples play simultaneously.
**Fix**: Select 3-5 signature samples per character. Use ONLY those, pitch-shifted to match each note. This is how real YTPMV works.

### GAP 3: Samples Are Full Phrases, Not Phonemes (CRITICAL)
**Problem**: Median sample duration is 0.97s. These are full phrases ("Band Geeks", "Boating School"). YTPMVs use phonemes/syllables (50-200ms).
**Impact**: Samples overlap even at moderate tempos. Can't create clear melodies.
**Fix**: Either (a) slice existing samples into phonemes using transient detection, or (b) use the oneshot approach but with proper pitch-shifted sustained tones.

### GAP 4: No Sentence Mixer / Motif Builder (HIGH)
**Problem**: No ability to rearrange phonemes into new words/phrases. The sentence mixer (wb_ytpmv_audio.c) exists but isn't integrated into the render.
**Impact**: Can't create the "speak the melody" effect that defines YTPMV.
**Fix**: Integrate sentence mixer. Map MIDI notes to phoneme sequences that spell out words.

### GAP 5: Video Has Black Gaps (HIGH)
**Problem**: Only 8 unique video clips are overlaid. Between clips, the background is black. No continuous character presence.
**Impact**: Visual dead zones — screen is black for most of the song.
**Fix**: Use a looping background clip for the full duration, then overlay character clips on top.

### GAP 6: No Green Screen Compositing (MEDIUM)
**Problem**: 316+ green screen clips exist but aren't used. No chromakey in the render pipeline.
**Impact**: Can't composite characters onto backgrounds.
**Fix**: Integrate wb_chroma_key.c into the video render. Use green screen clips as overlays.

### GAP 7: No Time-Stretching (MEDIUM)
**Problem**: Samples play at their natural speed. Can't match note duration to sample duration.
**Impact**: Short notes get long samples (overlap) or long notes get short samples (gaps).
**Fix**: Use rubberband/WSOLA time-stretching to match sample duration to note duration.

### GAP 8: No Loudness Normalization (LOW)
**Problem**: Mean volume is -32.1 dB. No LUFS targeting.
**Impact**: Quiet output, inconsistent levels between samples.
**Fix**: Apply loudnorm filter at final output stage.

## Priority Order for Fixes

1. **GAP 2** → Select signature samples only (biggest impact)
2. **GAP 1** → Pitch shift signature samples to match notes
3. **GAP 3** → Use short samples or create sustained tones
4. **GAP 5** → Continuous video background
5. **GAP 7** → Time-stretching for duration matching
6. **GAP 4** → Sentence mixer for phoneme-level control
7. **GAP 6** → Green screen compositing
8. **GAP 8** → Loudness normalization

## Architecture Decision

The current `mk_ytpmv_full.c` approach (mix in C11, video with ffmpeg overlay) is fundamentally limited. The correct architecture:

```
MIDI → Note Selection (subset) → Sample Selection (signature) → Pitch Shift → Mix → Output
                                                                         ↑
Video → Background Loop + Character Overlays → Composite → Output ─────┘
```

Key insight: **Don't play a sample for each note. Play ONE signature sample, pitch-shifted to each note's pitch, for the note's duration.**
