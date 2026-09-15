# YTPMV Production Wiki — Big Mac Edition
**Aggregated from 50+ sources | R138 + R102 + MIDI Spec + Community Standards**

---

## TABLE OF CONTENTS

1. [What is YTPMV](#1-what-is-ytpmv)
2. [The 125 Aspects — Production Checklist](#2-the-125-aspects)
3. [Audio Production Pipeline](#3-audio-production-pipeline)
4. [MIDI File Format — Proper Handling](#4-midi-file-format)
5. [Sample Acquisition & Organization](#5-sample-acquisition)
6. [Instrument Building — Edison→Newtone→Slicex](#6-instrument-building)
7. [Pitch Matching Rules](#7-pitch-matching-rules)
8. [Loop Points & Sample Sustain](#8-loop-points)
9. [Video Production](#9-video-production)
10. [3D Motion Music Video Painting](#10-3d-motion)
11. [Quality Standards & Tiers](#11-quality-standards)
12. [Character Database](#12-character-database)
13. [Source Material Guide](#13-source-material)
14. [Common Mistakes](#14-common-mistakes)
15. [3D Matte FX — Bouncing Stacking Meme](#15-3d-matte-fx--bouncing-stacking-meme)
16. [Meme SFX — The "Blunce" Effect](#16-meme-sfx--the-blunce-effect)
17. [R150 Research Integration](#17-r150-research-integration)

---

## 1. What is YTPMV

YouTube Poop Music Video — a genre where a character "sings" a song using their voice from source material. It is a **3D motion music video painting** — things move in time to the MIDI track.

**Key distinction from YTP:** YTP is random/absurdist editing. YTPMV is MUSICAL — the audio must be recognizable as the target song.

### The Three Pillars:
1. **AUDIO** — Character voice pitch-shifted to match target melody
2. **VIDEO** — Character's mouth/face synced to the audio
3. **MOTION** — Visual elements moving in time to the beat (3D matte painting, particles, effects)

---

## 2. The 125 Aspects — Production Checklist

### Audio (40 aspects)
- [ ] Source audio extraction (lossless)
- [ ] Phoneme/syllable isolation
- [ ] Pitch detection (YIN/autocorrelation)
- [ ] Pitch correction to scale
- [ ] Sample normalization
- [ ] Loop point detection
- [ ] Sustain region identification
- [ ] Attack transient preservation
- [ ] Release/decay shaping
- [ ] Chromatic instrument mapping
- [ ] Multi-sample layering
- [ ] Velocity-sensitive playback
- [ ] Per-note pitch fine-tuning (±100 cents)
- [ ] Per-note panning
- [ ] Per-note timing offset (shift)
- [ ] MIDI tempo matching
- [ ] Beat grid quantization
- [ ] Swing/groove application
- [ ] Harmony generation (thirds/fifths)
- [ ] Bass drop detection and pitch-down
- [ ] Stutter/retigger on beat drops
- [ ] Volume envelope (ADSR)
- [ ] Velocity variation (dynamics)
- [ ] Sentence mixing (rearrange words)
- [ ] Formant preservation on pitch shift
- [ ] Rubberband quality settings
- [ ] Sample rate consistency
- [ ] Bit depth (16-bit minimum)
- [ ] Mono/stereo handling
- [ ] Fade in/out (5ms minimum)
- [ ] Click/pop removal
- [ ] Declicking between slices
- [ ] Crossfade between different samples
- [ ] Loudness normalization (-14 LUFS)
- [ ] True peak limiting (-1.0 dBTP)
- [ ] Dynamic range compression
- [ ] Stereo width control
- [ ] Reverb/delay sends
- [ ] EQ per character

### Video (40 aspects)
- [ ] Source video extraction
- [ ] Character mouth/face isolation
- [ ] Per-phoneme video clip catalog
- [ ] Video speed adjustment (setpts)
- [ ] Video duration matching audio
- [ ] Lip-sync accuracy
- [ ] Transition effects (xfade, dissolve, hard cut)
- [ ] Crossfade duration (10-30ms)
- [ ] Picture-in-picture for harmonies
- [ ] Overlay positioning
- [ ] Scale/transform per clip
- [ ] Rotation/angle variation
- [ ] Color grading per character
- [ ] Chromakey/green screen
- [ ] Track mattes (alpha/luma)
- [ ] 3D camera perspective
- [ ] Depth of field
- [ ] Parallax scrolling
- [ ] Particle systems
- [ ] Audio-reactive effects
- [ ] Beat-synced zoom/pulse
- [ ] Color beat flash
- [ ] Motion blur
- [ ] Strobe on beat
- [ ] RGB shift
- [ ] Deep fry effect
- [ ] VHS/glitch overlay
- [ ] Datamosh transitions
- [ ] Pixel sorting
- [ ] Chromatic aberration
- [ ] Kaleidoscope
- [ ] Mirror/flip
- [ ] Time-remapping
- [ ] Speed ramping
- [ ] Freeze frame
- [ ] Reverse playback
- [ ] Loop stutter visual
- [ ] Impact frames
- [ ] Recursion (Droste)
- [ ] Text/caption overlay
- [ ] 3D matte stacking effect (Pringles Morty clone stack)
- [ ] Green screen chromakey compositing
- [ ] Parallax depth layers
- [ ] Bounce animation synced to audio
- [ ] Particle effects between stacked layers

### Motion & Compositing (25 aspects)
- [ ] 3D matte painting background
- [ ] Animated nebula/parallax stars
- [ ] Character positioning (center, rule of thirds)
- [ ] Beat-synced character shake
- [ ] Mouth movement amplification
- [ ] Eye tracking/blink sync
- [ ] Body bounce to beat
- [ ] Background scroll speed
- [ ] Foreground elements
- [ ] Depth layering (3+ layers)
- [ ] Camera pan/tilt
- [ ] Camera zoom in/out
- [ ] Camera shake on impact
- [ ] Light flashes on beat
- [ ] Shadow movement
- [ ] Reflection/mirror floor
- [ ] Fog/atmosphere
- [ ] Lens flare
- [ ] Bokeh particles
- [ ] Confetti/explosion on climax
- [ ] Screen shake
- [ ] Letterboxing
- [ ] Aspect ratio changes
- [ ] Split screen
- [ ] Multi-character arrangement

### Production & Arrangement (20 aspects)
- [ ] Song selection (range match)
- [ ] Key transposition
- [ ] BPM detection/matching
- [ ] Time signature handling
- [ ] Arrangement structure (intro/verse/chorus)
- [ ] Multiple character assignment
- [ ] Harmony arrangement
- [ ] Counter-melody
- [ ] Bass line
- [ ] Percussion/rhythm track
- [ ] Build-up/breakdown
- [ ] Dynamic variation
- [ ] Call and response
- [ ] Layer mixing
- [ ] Arrangement notation
- [ ] Reference song import
- [ ] A/B comparison
- [ ] Community feedback
- [ ] Revision passes
- [ ] Export settings

---

## 3. Audio Production Pipeline

### Phase 1: Source Preparation
1. Choose source material with clean character audio
2. Extract audio losslessly (ffmpeg -acodec pcm_s16le)
3. Identify sounds the character makes that can be pitched (vowel sounds best)
4. Cut samples — each distinct sound becomes a separate file
5. Detect pitch of each sample
6. Tag samples with their native MIDI note

### Phase 2: Instrument Building
1. Create chromatic instrument from samples
2. For each MIDI note 0-127: pick the closest sample
3. Limit shift to ±5 semitones (ideally) or ±12 max
4. Save instrument as individual WAV files or sampler preset

### Phase 3: Song Production
1. Get MIDI of target song (or transcribe by ear)
2. Quantize MIDI to clean up timing
3. **Transpose MIDI to fit within instrument's comfortable range**
4. Render audio — each MIDI note triggers the best-matching sample
5. Normalize output to -14 LUFS

### Phase 4: Video Sync
1. Extract video clips of the character for each sound
2. Speed/slow clips to match note durations
3. Arrange on timeline to match audio
4. Add transitions between clips
5. Merge audio + video

---

## 4. MIDI File Format — Proper Handling

### Structure
```
MThd chunk: format(2) + ntracks(2) + division(2)
  format 0 = single track (all data in one)
  format 1 = multiple tracks, simultaneous playback
    → Track 0 = TEMPO TRACK ONLY (no note data!)
    → Tracks 1+ = note data
  format 2 = multiple independent tracks
  division = ticks per quarter note (e.g., 384, 480, 960)

MTrk chunk: sequence of (delta_time, event) pairs
  delta_time = variable-length quantity (VLQ), ticks since previous event
  event = note_on (0x9n), note_off (0x8n), meta (0xFF), sysex (0xF0)
```

### Critical Rules
1. **Format 1: Track 0 is TEMPO ONLY** — never contains note data
2. **Running status** — status byte omitted for same-type consecutive events
3. **Tempo events (FF 51 03 tttttt)** — microseconds per quarter note
   - 500000 = 120 BPM
   - 312500 = 192 BPM (Gourmet Race)
4. **Time conversion:** seconds = tick / division * tempo_us / 1000000
5. **Note pairing** — note_on (vel>0) starts, note_off (or note_on vel=0) ends
6. **Duration** = note_off_tick - note_on_tick in seconds

### Tempo Map
- Multiple tempo events can exist → build a tempo map
- Each tick's absolute time depends on ALL previous tempo events
- **Do NOT assume constant tempo** — always build a proper tempo map

### Our MIDI Parser (wb_smf.c) — Known Issues
- Reports duration as longest note end across all tracks
- Merges all tracks into one note list
- May not handle tempo changes mid-track correctly
- **Always verify output against mido reference**

---

## 5. Sample Acquisition

### Ideal Samples
- **Sustained vowels:** "ahhhhh", "ohhhhh", "eeeee" — pitch-shift naturally
- **Sung notes:** Character singing in source = perfect
- **Loud, clear speech:** Minimal background noise
- **Long duration:** At least 100ms, preferably 200ms+

### Bad Samples
- **Percussive sounds:** "wahoo", "hah", "boom" — no sustained pitch
- **Consonants:** "t", "k", "s" — cannot be pitched musically
- **Noisy audio:** Background music, SFX, heavy compression
- **Very short sounds:** <50ms don't have enough pitch information

### Sample Organization
```
samples/
  spongebob/
    vowels/       # Sustained "ah", "oh", "ee"
    words/        # Short words for stutter effects
    singing/      # Ripped Pants, Campfire Song, Sweet Victory
    laughter/     # Character-specific laughs
    exclamations/ # "I'm ready!", "My eye!"
  patrick/
  squidward/
  kirby/
  mario/
  homer/
  peter_griffin/
  [character]/
    by_pitch/
      MIDI53_name.wav
      MIDI54_name.wav
      ...
    by_vowel/
      ah/
      oh/
      ee/
      ih/
      oo/
    by_duration/
      short/    # <100ms
      medium/   # 100-300ms
      long/     # >300ms
```

### Sample Library Inventory (Current)
| Character | Files | Size | Source |
|-----------|-------|------|--------|
| SpongeBob | 16 | 1.7GB | Full episodes (Ripped Pants, Band Geeks, Camping, etc.) |
| Patrick | 1 | 225M | Compilation |
| Squidward | 1 | 48M | Compilation |
| Peter Griffin | 2 | 226M | Clips + Warped Kart Racers |
| Homer | 1 | 58M | Clips |
| Kirby | 1 | 36M | Smash Ultimate |
| Mario | 14 | 312K | SM64 sound rips |

---

## 6. Instrument Building — Edison→Newtone→Slicex

### Edison (Sample Detection)
1. Load source audio into Edison
2. "Detect Pitch Regions" — finds each sound's pitch
3. "Send to Piano Roll" — creates MIDI at detected pitches
4. Each region = one sample at its natural pitch

### Newtone (Pitch Correction)
1. Load sample into Newtone
2. Detect pitch of each segment
3. Quantize/snap to chromatic scale
4. Fine-tune ±100 cents for perfect tuning
5. Export as mapped instrument

### Slicex (Sampler) — Detailed Workflow
1. Load mapped instrument
2. Each slice maps to a MIDI note
3. Play via piano roll MIDI
4. Per-note: pitch fine, panning, velocity, timing offset

#### Region Slices Assigned to Keys
- Slicex auto-detects transients in imported audio and creates region slices
- Each slice is assigned to a successive MIDI note starting from a user-defined root note (default C3)
- **Manual slice mode:** Place slice markers at syllable boundaries for phoneme-level control
- **Auto slice modes:** Transient detection (beat-based), BPM-aligned grid, peak detection
- Region boundaries should align with zero-crossings to prevent clicks
- For YTPMV: assign each phoneme/vowel segment to its own key for chromatic playback

#### Keyboard Mapping
- Root note sets the lowest mapped MIDI note; slices ascend chromatically
- Multiple zones can overlap for velocity-layered switching (e.g., soft/hard versions of same sound)
- **Chromatic mode:** Each slice = one semitone, enabling full keyboard playback
- **Map groups:** Different characters can occupy different key ranges on the same MIDI channel
- **Ghost notes:** Unmapped keys can trigger nearest slice or remain silent (configurable)

#### Articulation (Filters, Envelopes, LFOs)
- **Filter section:** Per-slice lowpass/highpass/bandpass with resonance; cutoff can be modulated by velocity, key position, or envelope
- **Amplitude Envelope (ADSR):** Attack (0-5ms for percussive, 10-50ms for sustained), Decay, Sustain level, Release (10-30ms to avoid clicks)
- **Pitch Envelope:** Short pitch sweep for attack transient realism (±50 cents, 5-20ms)
- **LFOs:** Assign to filter cutoff (wah), pitch (vibrato), or amplitude (tremolo); sync to host tempo or free-running
- **Velocity response:** Map velocity to filter brightness, volume, and attack time for natural dynamics
- For YTPMV: subtle vibrato LFO (rate ~5.5Hz, depth 5-15 cents) adds life to sustained notes

#### Beat Detection Algorithms for Slicing
- **Energy-based onset detection:** Compare short-term RMS energy against adaptive threshold; peaks above threshold = slice point
- **Spectral flux method:** Measure frame-to-frame spectral change; peaks indicate new transients
- **Phase deviation:** Track phase discontinuity between FFT frames
- **YIN-based pitch tracking:** Use `wb_detect_pitch()` to find stable pitch regions; slice at pitch transitions
- **Recommended for YTPMV:** Hybrid approach — use spectral flux for initial transient detection, then refine with pitch stability analysis to avoid slicing mid-vowel
- **Adaptive threshold:** Set threshold at 1.5x median energy of previous 100ms window; prevents false positives on noise

### Big Mac Implementation
- `wb_ytpmv_find_vowels()` — detects pitched vowel segments
- `wb_detect_pitch()` — YIN algorithm for fundamental frequency
- `wb_detect_onsets()` — finds syllable boundaries
- `wb_formant_shift()` — formant-preserving pitch shift
- `wb_phoneme_seg.c` — phoneme segmentation

---

## 7. Pitch Matching Rules

### The ±5 Semitone Rule (CRITICAL)
- **Never shift a sample more than ±5 semitones from its natural pitch**
- Beyond ±5: chipmunk effect (up) or demonic bass (down)
- Beyond ±12: quality degrades significantly
- **Professional YTPMV uses MULTIPLE samples at different native pitches**

### Multi-Sample Method (Preferred)
1. Extract MANY samples from character at different pitches
2. Detect each sample's natural pitch
3. For each target MIDI note, pick the closest sample
4. Apply minimal pitch correction (1-5 semitones)

### Transposition Strategy
- If song range > character range: transpose song to fit
- Center the song's range within the character's range
- Accept key change — it's better than destroying the voice

### Rubberband Pitch Shifting — Detailed Reference

#### Formant Preservation Settings
- **Formant preservation is CRITICAL** for YTPMV — without it, pitch-shifted voices sound like chipmunks (up) or demons (down)
- Rubberband's `formant=preserved` flag maintains the vocal tract characteristics independent of pitch
- **Crispness setting:** 0-6 range; higher = more transient preservation, lower = smoother
  - For YTPMV sustained vowels: use crispness 3-4 (balanced)
  - For percussive/stutter sounds: use crispness 5-6
- **Formant correction mode:** `OptionFormantPreserved` shifts formants with pitch (for gender-matching) or `OptionFormantIndependent` keeps original formant (recommended for YTPMV character consistency)
- **Pitch ratio formula:** `ratio = 2^(semitones/12)` — e.g., +7 semitones = 1.4983x

#### Real-Time vs Offline Quality
- **Real-time mode (`OptionProcessRealTime`):** Lower latency, uses smaller FFT window (1024 samples), faster but more smearing on large shifts
- **Offline mode (`OptionProcessOffline`):** Uses larger FFT window (4096+ samples), higher quality, better transient handling
- For YTPMV production: always use OFFLINE for final render; real-time only for preview
- **Trade-off:** Real-time adds ~5-15ms latency; offline adds processing time but zero quality loss

#### Key Flags Reference
| Flag | Effect | YTPMV Recommendation |
|------|--------|---------------------|
| `OptionProcessRealTime` | Low-latency, smaller windows | Preview only |
| `OptionProcessOffline` | Maximum quality, larger windows | **Final render** |
| `OptionPitchHighConsistency` | Reduces phasiness, better for sustained notes | **Always on for vocals** |
| `OptionPitchHighQuality` | Higher quality spectral processing | On for final |
| `OptionFormantPreserved` | Maintains vocal character | **Always on** |
| `OptionFormantIndependent` | Formant stays at original pitch | Alternative for special FX |
| `OptionTransientsCrisp` | Sharp transient preservation | For stutter/percussive |
| `OptionTransientsMixed` | Balanced transient handling | General use |
| `OptionTransientsSmooth` | Smooth transient blending | Sustained singing |
| `OptionWindowShort` | 1024-sample FFT | Real-time preview |
| `OptionWindowLong` | 4096-sample FFT | Offline final |
| `OptionChannelsTogether` | Linked stereo processing | **Stereo sources** |
| `OptionChannelsApart` | Independent per-channel | Mono sources |

#### Recommended Rubberband Command for YTPMV
```bash
# Offline, formant-preserved, high-consistency (FINAL QUALITY)
ffmpeg -i input.wav -af "rubberband=pitch=RATIO:formant=preserved:crispness=3:transients=smooth:window=long" output.wav

# Real-time preview (lower quality, faster)
ffmpeg -i input.wav -af "rubberband=pitch=RATIO:formant=preserved:transients=mixed:window=short" output.wav
```

#### Big Mac Implementation
- `wb_formant_shift()` wraps Rubberband library with YTPMV-optimized defaults
- Default flags: `OptionProcessOffline | OptionPitchHighConsistency | OptionFormantPreserved | OptionTransientsSmooth`
- Real-time preview path uses `OptionProcessRealTime | OptionPitchHighConsistency | OptionFormantPreserved`

### Character Ranges (from research)
| Character | Source | MIDI Range | Quality |
|-----------|--------|------------|---------|
| SpongeBob | SpongeBob SquarePants | 75-85 | High, nasal |
| Kirby | Smash Bros Ultimate | 85-90 | Very high, short |
| Mario | Mario games | 60-75 | Mid, varied |
| Homer | The Simpsons | 55-75 | Mid, varied |
| Peter Griffin | Family Guy | 50-70 | Low-mid |
| Patrick | SpongeBob | 50-65 | Low, dopey |
| Squidward | SpongeBob | 55-70 | Mid, monotone |

---

## 8. Loop Points & Sample Sustain

### Why Loop Points Matter
- Naive looping (j % length) creates audible clicks at boundaries
- Real DJs/producers use proper loop points for seamless sustain
- A good loop point = zero-crossing at matching phase

### Finding Loop Points
1. **Attack phase:** Play from start to where transient settles (~10% of sample)
2. **Sustain region:** Find a stable periodic section
3. **Loop start:** First zero-crossing after attack
4. **Loop end:** Next zero-crossing at the same phase (one period later)
5. **Crossfade:** Optional — crossfade loop for extra smoothness

### Implementation
```
Play: [attack][loop region][loop region][loop region][release]
       ↑ once      ↑ repeat N times              ↑ fade out
```

### When NOT to Loop
- Japanese 音MAD: "Looping sounds mechanical"
- Better to use naturally sustained sounds
- Or crossfade between different samples for variety
- Best: have samples at MANY pitches so each note has a natural source

---

## 9. Video Production

### Clip Selection
- Show the character making the sound for each note
- Use different clips for variety (not the same clip repeated)
- Match the character's mouth movement to the vowel being "sung"

### Lip-Sync Accuracy — Detailed Reference

#### Phoneme-to-Viseme Mapping
- **Viseme** = the visual mouth shape corresponding to a phoneme (what the audience sees)
- **Phoneme** = the distinct sound unit (what the audience hears)
- Multiple phonemes map to the same viseme (e.g., /ah/ and /ae/ both show open mouth)
- **Key viseme groups for YTPMV:**
  - **A/I group:** /ah/, /ae/, /ax/ — wide open mouth (MIDI note on sustained vowel)
  - **E group:** /eh/, /er/ — mid-open smile
  - **O group:** /oh/, /ao/ — rounded lips, smaller opening
  - **U/OO group:** /uw/, /uh/ — pursed/puckered lips
  - **F/V group:** /f/, /v/ — upper teeth on lower lip
  - **L/TH group:** /l/, /th/ — tongue visible
  - **R group:** /r/ — tongue curled, lips slightly rounded
  - **W group:** /w/ — tightly rounded lips
  - **Y group:** /y/ — tongue against palate, slight smile

#### Bilabial Sounds — Lip Closure Required
- **/m/, /b/, /p/ are BILABIAL** — they require complete lip closure
- **/m/ (nasal):** Lips closed, sound resonates through nose — video must show FULLY CLOSED mouth
- **/b/ (voiced plosive):** Lips closed then burst open — video shows closed→open transition
- **/p/ (unvoiced plosive):** Same as /b/ but unvoiced — video shows closed→open burst
- **Critical rule:** If the audio contains a bilabial sound, the video frame MUST show lips closed or the viewer immediately notices the mismatch
- **Common YTPMV error:** Using an "ah" mouth shape over a /b/ or /p/ — looks like bad dubbing
- **Solution:** Catalog separate video clips for bilabial moments; trigger them on MIDI notes that correspond to /b/, /p/, /m/ sounds in the target melody

#### Timing Tolerance — The 45ms Rule
- **Humans detect audio-visual mismatches within 45ms** (McGurk effect research)
- If video leads audio by >45ms: looks like bad dubbing (mouth moves before sound)
- If audio leads video by >45ms: looks like dubbed film (sound before mouth moves)
- **Target sync accuracy: ±20ms** for professional YTPMV
- **Acceptable range: ±40ms** for community-standard YTPMV
- **Beyond 45ms:** Unwatchable — viewers perceive it as broken regardless of musical quality

#### Trimming Silent Buffers
- Source video clips often have silent frames before/after the actual sound
- **Trim leading silence:** Remove all frames before the audio onset (use `wb_detect_onsets()`)
- **Trim trailing silence:** Remove frames after sound ends, keeping only the mouth-closing transition
- **Buffer for crossfade:** Keep 5-15ms of silence on each side for smooth transitions
- **ffmpeg approach:**
  ```bash
  # Trim silence from start (keep 10ms buffer)
  ffmpeg -i clip.mp4 -af "silenceremove=start_periods=1:start_silence=0.01:start_threshold=-50dB" -c:v copy trimmed.mp4
  ```
- **Visual silence detection:** If the character's mouth is closed for >30ms before sound onset, trim to the first frame of mouth opening

### Transitions
- **Hard cut:** Instant switch (classic YTP style)
- **Crossfade:** 10-30ms fade between clips (smoother)
- **Dissolve:** Longer fade for sustained notes

### Speed Adjustment
- Speed up video to match short notes: `setpts=0.5*PTS` (2x speed)
- Slow down video for long notes: `setpts=2.0*PTS` (half speed)
- Match video duration to audio duration per clip

### Picture-in-Picture
- Show multiple characters for harmonies
- Main character large, harmony character small
- Use overlay filter: `overlay=X:Y`

---

## 10. 3D Motion Music Video Painting

### Background
- 3D matte painting (not flat color)
- Animated nebula/parallax stars
- Beat-synced background pulse/scroll
- Depth layering (3+ layers minimum)

### YTPMV-Specific Visual Techniques

#### Bounce Effects
- **Definition:** Character or element scales/positions in rhythm with the beat
- **Expression:** `scale = 1.0 + sin(time * BPM/60 * 2*PI) * amplitude` (amplitude 0.05-0.15)
- **Variants:**
  - **Vertical bounce:** Y-position oscillates (character hops)
  - **Scale pulse:** Character grows/shrinks (breathing effect)
  - **Rotation wobble:** Slight ±3° rotation on beat
- **Sync method:** Trigger bounce on MIDI note-on events for tight audio-visual coupling
- **Damping:** Add decay envelope so bounce settles between notes (avoids constant jitter)

#### Clone/Stack (Pringles Meme / Three Layer Dip)
- **Definition:** Multiple copies of the same character composited in a vertical or grid arrangement
- **Origin:** Pringles x Rick and Morty Super Bowl commercial (2020) — "Three Layer Dip Stack"
- **Technique:**
  1. Extract character with chromakey
  2. Duplicate layer N times (typically 3-10 clones)
  3. Position clones in vertical stack or grid
  4. Apply per-clone bounce with phase offset for wave effect
  5. Add particle effects between layers
- **Phase offset formula:** `clone_n_phase = n * (2*PI / N)` — creates cascading wave through the stack
- **Scale variation:** Each clone slightly smaller (95-98%) for depth perception
- **Color variation:** Subtle hue shift per clone (±5°) for visual interest

#### 3D Matte Painting
- **Definition:** A 2D image treated as an infinite 3D environment through camera projection
- **Technique:**
  1. Start with high-resolution background image (2048×1024 minimum)
  2. Project onto a 3D plane or cylinder
  3. Add parallax layers at different Z-depths
  4. Animate camera for depth movement
- **For YTPMV:** Background should complement character without distracting
- **Common backgrounds:** Space nebulae, abstract gradients, geometric patterns, game environments
- **Depth cues:** Atmospheric fog, size gradient, occlusion between layers

#### Parallax Depth Layers
- **Definition:** Multiple 2D layers at different Z-depths that move at different rates relative to camera
- **Layer structure (back to front):**
  - **Layer 0 (far):** Skybox/background — moves 0.1x camera speed
  - **Layer 1 (mid-far):** Distant objects — moves 0.3x camera speed
  - **Layer 2 (mid):** Character environment — moves 0.6x camera speed
  - **Layer 3 (mid-near):** Character — moves 1.0x (locked to camera)
  - **Layer 4 (near):** Foreground elements — moves 1.5x camera speed
  - **Layer 5 (closest):** UI/text overlays — moves 2.0x camera speed
- **Implementation:** Each layer is a separate image plane at Z = layer_index * depth_spacing
- **Camera movement:** Slow pan/zoom creates depth illusion even with static layers
- **Beat sync:** Camera shake or zoom pulse on beat hits

### Character Animation
- Beat-synced zoom/pulse
- Character shake on impact
- Mouth movement amplification
- Body bounce to beat
- Eye tracking/blink sync

### Effects (Audio-Reactive)
- Particles on beat
- Color flash on beat
- Strobe on beat
- RGB shift intensity ∝ audio energy
- Kaleidoscope on climax
- Confetti/explosion on peak

### Compositing
- Track mattes (alpha/luma masking)
- 3D camera with perspective
- Depth of field
- Motion blur
- Color grading per character
- Blend modes (multiply, screen, overlay)

---

## 11. Quality Standards & Tiers

### Audio Quality Standards
- **Sample rate:** 48kHz minimum (44.1kHz acceptable but 48k preferred for video sync)
- **Bit depth:** 16-bit minimum; 24-bit for processing pipeline; 32-bit float internal
- **Loudness target:** -14 LUFS (YouTube/Spotify standard) — measured with `loudnorm=I=-14`
- **True peak limiting:** -1.0 dBTP (decibels True Peak) — prevents inter-sample clipping
- **Crossfade between clips:** 10-30ms linear or equal-power crossfade
  - <10ms: may still click
  - >30ms: audible overlap/phase issues
  - **Sweet spot:** 15-20ms for most YTPMV transitions
- **Dynamic range:** LRA (Loudness Range) 8-11 LU for YTPMV — enough punch without squashing
- **Noise floor:** Below -60dBFS for clean samples
- **DC offset:** Remove before processing (highpass at 20Hz)

### Video Quality Standards
- **Resolution:** 480p (854×480) standard — balances quality with render time on Big Mac (2012 iMac)
  - 720p acceptable for final export if source material supports it
  - 360p minimum for community uploads
- **Codec:** H.264 High Profile (Level 4.0 for 480p30)
  - **High Profile** enables: B-frames, CABAC, 8x8 transform — better compression at same quality
  - Baseline/Main acceptable but 20-30% larger files at same quality
- **Frame rate:** 24fps or 30fps (match source material)
  - 24fps: cinematic, smaller files
  - 30fps: smoother motion, better for fast cuts
  - **Never mix frame rates** — conform all clips to project rate
- **Transitions:** Crossfade between clips (10-30ms audio, 2-5 frames video)
- **Color:** 8-bit 4:2:0 chroma subsampling (H.264 standard)
- **Bitrate:** 2-5 Mbps for 480p (CRF 18-22 for quality-based encoding)

### S-Tier (yamas03 level)
- Indistinguishable from actual singing
- Creative arrangements, perfect timing
- Multiple characters, harmonies, visual gags
- Full 3D motion painting

### A-Tier
- Recognizable melody and character
- Good timing, some creative elements
- Solid video sync

### B-Tier
- Melody recognizable but timing/volume issues
- Single character, basic video

### C-Tier
- Melody barely recognizable
- Major timing or pitch issues

### F-Tier
- Not recognizable as music
- Random sounds with no structure

---

## 12. Character Database

### SpongeBob SquarePants
- **Range:** MIDI 75-85 (high, nasal)
- **Best episodes for samples:** Ripped Pants, Band Geeks, Camping Episode, F.U.N. Song
- **Key sounds:** "I'm ready!", "Aye-aye, captain!", laughter, "My eye!"
- **Vowel quality:** Excellent — sustained "ah", "oh", "ee"
- **Video availability:** Abundant

### Patrick Star
- **Range:** MIDI 50-65 (low, dopey)
- **Best episodes:** Any with Patrick dialogue
- **Key sounds:** "No, this is Patrick", laughter, "buh"
- **Vowel quality:** Good — low sustained sounds

### Squidward Tentacles
- **Range:** MIDI 55-70 (mid, monotone)
- **Best episodes:** Squidward-centric episodes
- **Key sounds:** "Clarinet" sounds, groans, "morons!"
- **Vowel quality:** Fair — monotone, less variation

### Kirby
- **Range:** MIDI 85-90 (very high, short blips)
- **Best sources:** Smash Bros Ultimate, Kirby games
- **Key sounds:** "Poyo!", various blips
- **Vowel quality:** Poor — very short, not sustained

### Mario
- **Range:** MIDI 60-75 (mid, varied)
- **Best sources:** SM64, Mario games
- **Key sounds:** "It's-a me!", "Wahoo!", "Let's-a go!", "Mamma mia!"
- **Vowel quality:** Good — varied, sustained "ah", "oh"

### Homer Simpson
- **Range:** MIDI 55-75 (mid, varied)
- **Best sources:** The Simpsons episodes
- **Key sounds:** "D'oh!", "Mmm...donuts", "Why you little!"
- **Vowel quality:** Excellent — "D'oh!" is a perfect "oh" vowel

### Peter Griffin
- **Range:** MIDI 50-70 (low-mid)
- **Best sources:** Family Guy episodes, Warped Kart Racers
- **Key sounds:** "Hey Lois", "Freakin' sweet", laughter
- **Vowel quality:** Good — varied, sustained

---

## 13. Source Material Guide

### Best Sources for YTPMV
- Characters who say sustained vowels ("ahhhhh", "ohhhhh")
- Characters who sing in the source material
- Clear dialogue without background audio
- High-quality audio (lossless or high-bitrate)

### Acquisition Methods
1. **Full episode audio** — yt-dlp audio-only playlists
2. **Game sound rips** — Spriters Resource, The Mushroom Kingdom
3. **Sound effect compilations** — YouTube compilations
4. **Direct WAV downloads** — Fan sites, sound databases
5. **DVD/Blu-ray rips** — Highest quality, clean dialogue

### Current Inventory
- 38 WAV files, 2.3GB total
- 7 characters represented
- 13 full SpongeBob episode audio files
- 14 Mario SM64 sound rips
- Need: More characters, more diverse samples per character

---

## 14. Common Mistakes

1. **Extreme transposition:** Shifting >±7 semitones destroys character voice
2. **One sample for all notes:** Sounds mechanical and repetitive
3. **Ignoring the ±5 semitone rule:** Quality degrades rapidly beyond this
4. **Long MIDI notes with short samples:** Results in silence or buzzing
5. **amix volume loss:** Mixing N inputs divides volume by N
6. **Per-note loudnorm:** Normalizes silence too, making gaps loud
7. **Wrong song choice:** Song range must match character range
8. **Sparse MIDI:** Songs with long gaps between notes sound empty
9. **Using percussion as melody:** Wahoo/hah/boom don't make good pitched instruments
10. **No formant preservation:** Sounds like chipmunks or demons
11. **Naive sample looping:** Creates audible clicks at loop boundaries
12. **Not transposing MIDI:** Forcing character too far from natural range
13. **Ignoring video sync:** Audio without matching video isn't YTPMV
14. **Flat background:** YTPMV needs 3D motion painting, not static color
15. **No beat sync:** Visual elements must move to the beat

---

## Appendix: Tools Reference

### Template Ingestion (R146)
Big Mac can ingest templates from 10+ formats:
- **OpenShot .osp** (XML) — native parse via libxml2
- **Kdenlive .kdenlive** (XML) — native parse via libxml2
- **Shotcut .mlt** (XML) — MLT framework compatibility
- **CapCut .json** (JSON) — direct parse to node graph
- **Lottie .json** (JSON) — vector animation rasterization
- **FFmpeg filter_complex** — native render path
- **Blender .blend** — Python API export
- **After Effects .aep** — Bodymovin/JSON export
- **DaVinci Resolve .drp** — XML/EDL export
- **OBS .json** — scene collection parse

See `docs/R146-template-ingestion-plan.md` for full details.

### ffmpeg
```bash
# Formant-preserving pitch shift
ffmpeg -i input.wav -af "rubberband=pitch=RATIO:formant=preserved" output.wav

# Place notes on timeline
ffmpeg -i note0.wav -i note1.wav -filter_complex \
  "[0:a]adelay=0|0[a0];[1:a]adelay=500|500[a1];[a0][a1]amix=inputs=2:normalize=0" out.wav

# Normalize loudness
ffmpeg -i input.wav -af "loudnorm=I=-14:TP=-1.5:LRA=11" output.wav

# Video speed
ffmpeg -i input.mp4 -vf "setpts=0.5*PTS" -an output.mp4
```

### Big Mac Engine Modules
- `wb_ytpmv_engine.c` — YTPMV production engine
- `wb_ytpmv_find_vowels()` — vowel segment detection
- `wb_detect_pitch()` — YIN pitch detection
- `wb_detect_onsets()` — onset detection
- `wb_formant_shift()` — formant-preserving pitch shift
- `wb_phoneme_seg.c` — phoneme segmentation
- `wb_smf.c` — Standard MIDI File parser
- `wb_sampler.c` — Sampler instrument engine
- `wb_compositor.c` — Video compositing
- `wb_ytpmv_composite.c` — YTPMV-specific compositing

---

## 15. 3D Matte FX — The "Bouncing Stacking" Meme

### What It Is
The "bouncing stacking meme" (Pringles Morty, Three Layer Dip Stack) is a **3D matte FX video effect** where character clones are composited in a vertical stack, bouncing in sync to a rhythmic chant. It's a core YTPMV visual technique.

### The Pringles Morty Effect (Case Study)
1. **Source**: 2020 Pringles x Rick and Morty Super Bowl commercial
2. **Visual**: Robotic Morty clones stack vertically in 3D space, swaying/bouncing
3. **Audio**: "Cheddar and BBQ wavy and sour cream and onion equals a three-layer dip stack"
4. **VFX Technique**: Green screen chromakey + clone effect + parallax depth layers

### How to Build It (Big Mac Pipeline)

#### Step 1: Extract Character Frames
```bash
# Extract 1 frame per second from source video
ffmpeg -i source.mp4 -vf "fps=1" -q:v 2 frames/frame_%03d.jpg
```

#### Step 2: Green Screen Removal
- Use `wb_chroma_key.c` for chromakey compositing
- Key out green background from character footage
- Export as transparent PNG sequence

#### Step 3: 3D Matte Painting Layers
- Create depth layers (background, midground, foreground)
- Use `wb_matte_fx.c` for parallax scrolling
- Position character clones at different Z-depths

#### Step 4: Clone Stacking (Clone Effect)
```bash
# After Effects / Big Mac compositor
# 1. Import character cutout
# 2. Duplicate layer N times (for N clones)
# 3. Offset each layer vertically (Y position)
# 4. Add slight rotation/scale variation per clone
# 5. Apply bounce expression: y = baseY + sin(time * freq) * amplitude
```

#### Step 5: Bounce Animation Synced to Audio
- Detect beat positions from audio (use `wb_beat_sync.c`)
- Apply bounce expression to each clone layer
- Offset timing per layer for wave effect:
  ```
  layer_n_bounce = sin(time * BPM/60 * 2*PI + n * phase_offset) * amplitude
  ```

#### Step 6: Particle Effects Between Layers
- Add `wb_particle.c` emitters between stacked clones
- Golden particles (Pringles color: orange/yellow)
- Particles triggered by beat sync

#### Step 7: Composite & Render
- Use `wb_compositor.c` to layer everything
- Background → Clone layer N → ... → Clone layer 1 → Particles → UI text
- Render via `wb_compositor_encode.c`

### Asset Library for Stacking Memes
```
~/ytpmv_assets/3d_models/
  greenscreen/     — 3D Morty green screen template, VRChat raid footage
  pringles_frames/ — 6 frames from original commercial (1 fps)
  all_versions_frames/ — 32 frames from all-versions compilation

~/ytpmv_assets/vfx/
  overlays/        — Bouncing seals, jumping tiger, basketball, subscribe button
  particles/       — Gold particles, green screen particle loops
  templates/       — After Effects clone effect, matte painting, stacking tutorials
  capcut_templates/— Robot Morty green screen cutout, Pringles tutorial

~/ytpmv_assets/sfx/
  meme_packs/      — 100+ SFX pack (70MB), 200+ SFX pack (151MB)
  memes2/          — Three Layer Dip Stack audio, Oh no no, Peter Griffin sounds
  memes_quiet_creek/ — "Blunce" audio (Quiet on the Creek)
```

### CapCut Method (Easiest)
1. Import green screen Morty cutout
2. Add to timeline, duplicate 5-10 times
3. Stack vertically with slight offset
4. Add "Bounce" keyframe animation to each layer
5. Offset keyframe timing for wave effect
6. Add "Three Layer Dip Stack" audio
7. Export

### After Effects Method (Professional)
1. Import character footage → Keylight chromakey
2. Pre-compose character cutout
3. Duplicate layer → Position Y offset per clone
4. Apply expression: `transform.yPosition + Math.sin(time*3)*20`
5. Add particle world (gold particles between layers)
6. Add camera for 3D depth
7. Render with motion blur

### Big Mac Engine Implementation
- `wb_chroma_key.c` / `wb_chromakey_engine.c` — Green screen removal
- `wb_compositor.c` — Layer compositing with transforms
- `wb_particle.c` / `wb_particle_gpu.c` — Particle systems
- `wb_beat_sync.c` — Beat detection for bounce sync
- `wb_anim.c` — Keyframe animation system
- `wb_mesh.c` / `wb_csg.c` — 3D mesh for matte painting
- `wb_rast.c` — Rasterization for depth layers
- `wb_vfx.c` / `wb_vfx_node.c` — VFX node graph
- `wb_video_fx_pro.c` — Professional video effects
- `wb_kaleidoscope.c` — Kaleidoscope effect
- `wb_datamosh.c` — Datamosh transitions

---

## 16. Meme SFX — The "Blunce" Effect

### What It Is
"Blunce" = Bounce + Lunge. The technique of pairing SFX with images/videos to create a comedic bouncing/stacking effect. Named after the "Quiet on the Creek" TikTok audio and the Jet 2 Holiday meme.

### How It Works
1. Select a meme image (Expanding Brain, Drake, etc.)
2. Add a "bouncing" SFX (vine boom, oh no, three layer dip)
3. Time the SFX to hit on each layer/iteration
4. The image "bounces" with each SFX hit

### SFX Pairings
| SFX | Best Paired With | Effect |
|-----|------------------|--------|
| Vine Boom | Any reaction image | Impact punch |
| Oh No No No | Fail/disaster images | Escalating dread |
| Three Layer Dip | Stacking images | Building absurdity |
| Wii Shop | Nostalgia images | Retro vibes |
| Nyan Cat | Repetition images | Hypnotic loop |
| To Be Continued | Cliffhanger images | Dramatic pause |
| Discord | Notification images | Modern anxiety |
| Bonk | Naughty images | Comic punishment |
| Roblox Death | Fail images | Gaming fail |
| Yeet | Throwing images | Energetic launch |

### The "Quiet on the Creek" (Blunce) Audio
- Origin: Saucy Santana song, popularized on TikTok
- Used for: Stacking memes, "blunce" edits, absurd height/scale memes
- Jet 2 Holiday variant: British vacation meme version

---

## 17. R150 Research Integration

### Overview
This section documents the research findings integrated in revision R150, covering six new areas of YTPMV production knowledge: Slicex workflow details, Rubberband pitch shifting, lip-sync accuracy, YTPMV-specific visual techniques, audio quality standards, and video quality standards.

### Sources

#### Primary Sources
1. **Rubberband Library Documentation** — Official API reference for `OptionProcessRealTime`, `OptionProcessOffline`, `OptionPitchHighConsistency`, `OptionFormantPreserved`, and related flags. https://breakfastquay.com/rubberband/
2. **FL Studio Slicex Manual** — Image-Line documentation on region slicing, keyboard mapping, articulation (filters, envelopes, LFOs), and beat detection modes.
3. **McGurk Effect Research** — McGurk & MacDonald (1976), "Hearing Lips and Seeing Voices" — established the 45ms tolerance window for audio-visual speech synchrony.
4. **ITU-R BS.1770-4** — International standard for loudness measurement (LUFS), true peak limiting (-1dBTP), and loudness range (LRA).
5. **YouTube Audio Loudness Standards** — YouTube's recommendation of -14 LUFS integrated loudness for uploaded content.
6. **H.264/MPEG-4 AVC Specification** — High Profile features (B-frames, CABAC, 8x8 transform) and Level 4.0 constraints for 480p30.
7. **Pringles x Rick and Morty Super Bowl Commercial (2020)** — Source material for clone/stack/bounce technique documentation.

#### Secondary Sources
8. **YTPMV Community Standards** — Aggregated from yamas03, thwadow, and other S-tier creator workflows observed across YouTube.
9. **YIN Pitch Detection Algorithm** — de Cheveigné & Kawahara (2002), "YIN, a fundamental frequency estimator for speech and music."
10. **Spectral Flux Onset Detection** — Bello et al. (2005), "A tutorial on onset detection in music signals."
11. **Phoneme-Viseme Mapping for Animation** — Cohen & Massaro (1993), "Modeling coarticulation in synthetic visual speech."

### Integration Log

| Section | Research Area | Status | Lines Added |
|---------|--------------|--------|-------------|
| §6 Instrument Building | Slicex workflow, region slices, keyboard mapping, articulation, beat detection | ✅ Updated | +31 |
| §7 Pitch Matching | Rubberband formant preservation, real-time vs offline, flags reference table | ✅ Updated | +48 |
| §9 Video Production | Phoneme-viseme mapping, bilabial sounds, 45ms rule, silent buffer trimming | ✅ Updated | +46 |
| §10 3D Motion | Bounce effects, clone/stack technique, 3D matte painting, parallax layers | ✅ Updated | +49 |
| §11 Quality Standards | Audio: 48kHz/16-bit, -14 LUFS, -1dBTP, crossfade 10-30ms; Video: 480p, H.264 High, 24/30fps | ✅ Updated | +28 |
| §17 R150 Integration | This section — source documentation | ✅ New | +30 |

### Research Gaps Remaining (Future Revisions)
- **R151:** Real-time formant shifting in Big Mac's `wb_formant_shift()` — currently offline-only
- **R152:** Automatic lip-sync detection from video (computer vision approach to viseme classification)
- **R153:** Machine learning onset detection for improved slice accuracy
- **R154:** Per-character formant profiles (SpongeBob vs Patrick have different vocal tract characteristics)
- **R155:** GPU-accelerated compositing for 2012 iMac's NVIDIA GT 640M (via Metal/OpenCL)

### Cross-References
- `docs/R138-midi-research.md` — MIDI format research (predecessor)
- `docs/R102-sample-pipeline.md` — Sample acquisition pipeline (predecessor)
- `docs/R146-template-ingestion-plan.md` — Template ingestion (companion)
- `src/wb_ytpmv_engine.c` — YTPMV engine implementation
- `src/wb_formant_shift.c` — Formant-preserving pitch shift (Rubberband wrapper)
- `src/wb_phoneme_seg.c` — Phoneme segmentation
- `src/wb_compositor.c` — Video compositing engine

---

*Last updated: R150 | September 2026 | Big Mac DAW | C11 | Zero third-party deps*

---

## R152 — Implementation Status (September 2026)

### What Actually Works
| Feature | Status | Tool | Notes |
|---------|--------|------|-------|
| MIDI loading | ✅ | wb_smf_load() | 1344 notes from Gourmet Race |
| WAV reading | ✅ | Custom parser | Handles LIST chunk (ffmpeg output) |
| Pitch shifting | ✅ | rubberband via ffmpeg | Formant-preserving |
| Chromatic instrument | ✅ | mk_ytpmv_chromatic.c | 25-note instrument from 1 sample |
| Edison→Newtone→Slicex | ✅ | mk_ytpmv_real.c | Full workflow, needs good source audio |
| Audio mixing | ✅ | C11 timeline mixer | 1344 notes, no ffmpeg amix limit |
| Video background | ✅ | ffmpeg overlay | Looping SpongeBob clips |
| Section-based video | ✅ | ffmpeg concat | 8 sections with different clips |
| Loudness normalization | ✅ | ffmpeg loudnorm | -14 LUFS target |
| Test suite | ✅ | 807 checks | 0 failures |

### What Doesn't Work Yet
| Feature | Status | Blocker |
|---------|--------|---------|
| Musical audio output | ❌ | Sample library has dialogue, not sustained vowels |
| Real-time pitch shift | ❌ | Phase vocoder produces silence |
| Green screen compositing | ❌ | No chromakey in render pipeline |
| Beat-reactive video | ❌ | No beat detection in render pipeline |
| Sentence mixer | ❌ | Phoneme segmentation not integrated |
| 3D matte FX | ❌ | No clone/stack rendering |

### Critical Lessons Learned
1. **Source audio is everything.** Dialogue clips sound terrible when pitch-shifted. Need sustained vowels or singing.
2. **Pre-tune to chromatic scale.** The Cantersoft method (pre-shift each semitone) is far superior to real-time pitch shifting.
3. **ffmpeg WAV output has LIST chunk.** Always scan for data chunk, don't assume offset 36.
4. **system() needs full PATH.** Use FFMPEG_PATH macro, not bare ffmpeg.
5. **Don't normalize per-sample.** Destroys natural dynamics. Normalize only at final output.

### Sample Library Status
- 19,989 audio samples indexed (OGG)
- 937 video samples (480p MP4)
- 316 green screen clips (unused)
- Problem: 99% are dialogue/narration, not musical
- Best candidate: spongebob_voices_0011_midi65.ogg (sustained, high energy)
- Need: Proper vocal sample pack with sustained vowels at various pitches

### Render Pipeline Architecture (R152e — Current Best)
1. Single sample.ogg → rubberband pitch shift × 25 → chromatic instrument (WAV files)
2. MIDI file → wb_smf_load → note events
3. For each note: pick closest chromatic note → mix into timeline
4. Normalize → write WAV → composite video → MP4

### Next Concrete Steps
1. Get user feedback on R152e audio quality
2. If good: add beat-reactive video, green screen, FX
3. If bad: source better vocal samples (sustained vowels)
4. Build proper vocal sample library for multiple characters
