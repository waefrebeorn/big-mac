# R152 — YTPMV Recursive Improvement Loop: Status & Lessons Learned

## What We Built

### Render Pipeline Versions
| Version | Approach | Audio Source | Result |
|---------|----------|-------------|--------|
| R151 | All samples, closest MIDI match | 1344 SpongeBob phrase samples | 98.8% non-silent, cacophony |
| R152 | 4 signature samples + rubberband shift | 4 Band Geeks clips | Repetitive but clearer |
| R152b | 4 sig + video background | Same | Video works, audio repetitive |
| R152c | mk_ytpmv_real.c (Edison→Newtone→Slicex) | Sweet Victory song | Better quality, wrong source |
| R152d | mk_ytpmv_real.c with voices | 14 voice clips concatenated | 162 slices, choppy |
| R152e | Chromatic instrument (Cantersoft method) | 1 voice sample → 25 pre-tuned notes | Cleanest approach |

### Critical Bugs Fixed
1. **WAV header parsing**: ffmpeg writes `LIST` chunk before `data` chunk. Old code assumed `data` at offset 36 → read only 13 frames. Fixed with chunk scanning.
2. **system() PATH**: `system()` uses `/bin/sh` without user PATH. Fixed with `FFMPEG_PATH` and `PYTHON_PATH` macros.
3. **Stack overflow**: `unique_videos[32]` with `< 32` check but array reduced to 8. Fixed bounds check.
4. **Per-sample RMS normalization**: Was crushing dynamics. Removed.

### The Fundamental Problem
**Our SpongeBob sample library contains only dialogue/narration clips — no sustained vowel sounds.** Pitch-shifting dialogue creates noise, not music. Real YTPMVs use:
- Sustained vowel sounds (ah, oh, ee) that can be pitch-shifted cleanly
- OR actual singing (like Sweet Victory)
- OR a single clean vocal chop tuned to a chromatic scale

### The Correct YTPMV Technique (from Cantersoft tutorial)
1. Take ONE clean vocal sample
2. In Melodyne/Newtone: correct pitch, create chromatic scale by duplicating + pitch-shifting each semitone
3. Export as single audio file
4. Import into Slicex → auto-detect pitch regions → map to keyboard
5. Feed MIDI → each note triggers pre-tuned sample

This is what R152e implements. The quality should be significantly better because there's NO real-time pitch shifting.

## What Still Needs Work

### Audio
- [ ] User feedback: does R152e actually sound like music?
- [ ] If not: need better source sample (sustained vowel, not dialogue)
- [ ] Sweet Victory singing clips (only 2 exist — need more)
- [ ] Phoneme-level editing (sentence mixer)

### Video
- [ ] Section-based switching works (R152e)
- [ ] Green screen chromakey for character overlays
- [ ] Beat-reactive effects (zoom, glitch, bounce)
- [ ] 3D matte FX (clone/stack effect)

### Wiki
- [ ] Update production checklist with actual implementation status
- [ ] Document the chromatic instrument technique
- [ ] Add troubleshooting guide for common issues

## Next Steps (Priority Order)
1. **Get user feedback** on R152e — does it sound like music?
2. If yes: add video FX, green screen, beat reactivity
3. If no: find/create better source samples (sustained vowels)
4. Update wiki with lessons learned
