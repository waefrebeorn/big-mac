# R140 — Kevin Bacon Research Iteration #2
**Date: 2026-09-06**
**Method: Deep-chain from R139 gaps + new topic branches**

---

## TOPIC 1: Melodyne DNA — Polyphonic Pitch Detection

### Sources:
1. **Celemony Official Docs** (helpcenter.celemony.com) — Algorithm descriptions
2. **Reddit r/audioengineering** — Community reverse-engineering analysis

### Melodyne's 5 Algorithms:
1. **Melodic** — Singing, speech, sax, flute, monophonic bass. Separates pitched sounds, distinguishes unpitched noise-like components (breath, consonant attacks).
2. **Percussive** — Drums, noise, atmospheric. No pitch detected, all blobs at same height.
3. **Percussive Pitched** — 808 kicks, tabla, berimbau. Percussive attack BUT perceived pitch.
4. **Polyphonic Decay/Sustain** — Pianos, strings, organs, guitars. DNA separates individual notes within chords.
5. **Universal** — Complex signals (full mixes, loops). Fast, no per-note editing, best for time-stretch/transpose only.

### DNA Algorithm (Reverse-Engineered Consensus):
- **Step 1:** FFT analysis of entire recording → spectral frames
- **Step 2:** Identify attack points (transient detection via spectral flux)
- **Step 3:** For each attack, analyze harmonic series → group partials into "notes"
- **Step 4:** Track pitch continuity over time → assign blobs
- **Step 5:** For polyphonic: use Expectation Maximization or similar to separate overlapping harmonic series
- **Key insight:** DNA works by identifying which spectral partials "move together" when pitch changes — partials that track each other belong to the same note

### For Big Mac YTPMV:
We don't need full DNA. We need:
- Monophonic pitch detection (YTPMV sources are single-character vocals)
- Formant-preserving pitch shift (already covered in R139)
- Note onset detection (already have from G27)

---

## TOPIC 2: VHS Effect — Complete Algorithm Breakdown

### Sources:
1. **ntsc-rs** (GitHub, 2.6k stars, Rust, open source) — THE reference implementation
   - Written in Rust, multithreaded + SIMD
   - Port of ntscqt → ntsc (Python) → composite-video-simulator
   - Has After Effects, Premiere, OpenFX plugins
   - Real-time capable

2. **Max Kach: VHS Glitch Shader** (ProAndroidDev, Jan 2026) — Step-by-step shader tutorial
3. **Modulate VHS Reference** (modulate.to/effects/vhs/) — Every tape artifact explained

### VHS Artifacts (Complete List):

**Signal-Level (NTSC encoding):**
1. **Luma/Chroma separation** — NTSC encodes brightness (Y) and color (IQ) separately
2. **Color-under recording** — Chroma stored at FAR lower bandwidth than luma (~3.58MHz vs ~240 lines)
3. **Chroma phase error** — Phase noise in color subcarrier = color shifting
4. **Chroma delay** — Chroma arrives slightly late = color bleeding past edges

**Tape-Level (Mechanical):**
5. **Tracking errors** — Head misses center of stripe = horizontal tear at top
6. **Head switching noise** — Bottom of frame, brief interference band
7. **Tape wobble** — Mechanical instability = horizontal wave distortion
8. **Dropouts** — Magnetic coating wears away = missing lines (white/black flashes)

**Degradation Over Time:**
9. **Luma smear** — Brightness bleeds horizontally
10. **Chroma loss** — Color fades toward monochrome
11. **Noise floor** — Random grain increases (thermal + quantization noise)
12. **Scanline phase shift** — Alternating line intensity variation

### Shader Implementation (from Max Kach tutorial):

**Step 1: Static Wave Distortion**
```glsl
float wave = sin(uv.y * 40.0);
float amplitude = 0.01 * intensity;
uv.x += wave * amplitude;
```
Horizontal pixel displacement based on vertical position.

**Step 2: Animate Wave**
```glsl
float wave = sin(uv.y * 40.0 + time * 5.0);
```
Time-varying displacement = flowing distortion.

**Step 3: Horizontal Slices (THE CORE GLITCH)**
- Cut screen into horizontal bands (slices)
- Each band jerks randomly left/right
- Different random offset per slice per frame
- Creates the classic "tear" effect

**Step 4: Chromatic Aberration (RGB Split)**
```glsl
// Simple offset-based RGB split
vec2 direction = texCoord - center;
fragColor.r = texture(tex, texCoord + direction * redOffset).r;
fragColor.g = texture(tex, texCoord + direction * greenOffset).g;
fragColor.b = texture(tex, texCoord + direction * blueOffset).b;
```
Red offset ~0.009, green ~0.006, blue ~-0.006 (typical values).

**Step 5: Scanlines + Noise**
- Darken every other line: `color *= (sin(uv.y * PI * resolution.y) > 0) ? 0.9 : 1.0;`
- Add random noise per pixel per frame
- Optional: add "snow" (random white specks)

### For Big Mac Implementation:
Port to Metal fragment shader in compositor_metal.mm. All operations are per-pixel or per-line — trivially parallelizable on GPU.

---

## TOPIC 3: Datamosh & Glitch Art Algorithms

### Sources:
1. **Glitchology** (glitchology.com/pixel-sorting/) — Definitive pixel sorting guide
2. **Demien Rapp** (rappde.com/datamoshing/) — Datamosh technique explained
3. **Art Types** (arttypes.com) — Glitch art taxonomy

### Pixel Sorting Algorithm:
```
1. Choose direction (horizontal or vertical)
2. For each row/column:
   a. Define intervals (segments to sort)
      - Threshold-based: pixels within brightness range
      - Mask-based: restricted to mask region
      - Edge-aware: intervals at contrast boundaries
   b. For each interval:
      - Extract pixels as list
      - Compute sort key (luminance/hue/saturation)
      - Sort ascending or descending
      - Write back to same spatial interval
3. Optional: apply twice (vertical then horizontal) for cross-glitch
```
**Popularized by Kim Asendorf** (Processing implementation). High-contrast source images work best.

### Datamosh (Compression Exploitation):
Video codecs store:
- **I-frame (keyframe):** Complete picture
- **P-frame:** Only changes FROM previous frame
- **B-frame:** Changes based on past AND future frames

**Technique 1: I-frame removal** → New scene painted with old motion vectors = "melt"
**Technique 2: P-frame duplication** → Single motion pumps/blooms outward = "bloom"
**Technique 3: AVI byte manipulation** → Edit compressed bytes directly = same effect

**Tools:** Avidemux (free), ffmpeg, MOSH_Unit ($7.99 Windows), After Effects + plugin

### For Big Mac:
Pixel sorting is CPU-bound but simple (sort rows by luminance). Datamosh requires codec-level manipulation — better to do in ffmpeg/AVFoundation. Both are post-processing effects that can be GPU-accelerated.

---

## TOPIC 4: Auto-Wah / Envelope Filter DSP

### Sources:
1. **Chris Woodall** (cwoodall.com) — Python implementation with full block diagram
2. **Wikipedia: Auto-wah** — Theory and variations

### Algorithm:
```
Input → Envelope Follower → [maps to Fc] → Variable Filter → Output
```

**Envelope Follower:**
1. Take absolute value of input signal (full-wave rectify)
2. Low-pass filter at 20-30Hz (3rd order Butterworth)
3. Result = amplitude envelope (0.0 to 1.0)

**Mapping to Filter Cutoff:**
```
Fc = start_freq + (stop_freq - start_freq) * envelope * sensitivity
```
- `start_freq` = minimum cutoff (e.g. 200Hz)
- `stop_freq` = maximum cutoff (e.g. 4000Hz)
- `sensitivity` = gain on envelope (0.0 to 2.0+)

**Variable Filter:**
- 2nd order biquad (already have in wb_filter.c!)
- Low-pass OR band-pass mode
- Q controls resonance (>0.707 = peak at cutoff)
- Higher Q = more aggressive "quacking" wah sound

**Controls:**
| Parameter | Range | Effect |
|-----------|-------|--------|
| Q | 0.5-10 | Resonance at cutoff |
| Sensitivity | 0-2+ | How far envelope sweeps |
| Min Freq | 50-500Hz | Lower bound of sweep |
| Max Freq | 1000-8000Hz | Upper bound of sweep |
| Mix | 0-1 | Dry/wet blend |
| Filter Type | LP or BP | Low-pass or band-pass |

### For Big Mac:
Envelope follower is trivial (abs + biquad lowpass). Filter is already implemented. Just need the mapping logic between envelope and Fc. This is a 20-line effect.

---

## TOPIC 5: Chromatic Aberration (RGB Split)

### Sources:
1. **3D Game Shaders for Beginners** (lettier.github.io) — GLSL implementation
2. **GameDev StackExchange** — Multiple approaches catalogued

### Algorithm (Simple Offset):
```glsl
vec2 direction = texCoord - centerPoint;  // or mouse position
float redOffset   =  0.009;
float greenOffset =  0.006;
float blueOffset  = -0.006;

fragColor.r = texture(tex, texCoord + direction * redOffset).r;
fragColor.g = texture(tex, texCoord + direction * greenOffset).g;
fragColor.b = texture(tex, texCoord + direction * blueOffset).b;
```

**Key property:** Effect is invisible in solid color areas (all channels same) — only visible at edges where channels differ. This is exactly how real chromatic aberration works.

**Radial variant:** Scale offset by distance from center → stronger at edges (like real lens CA).

### For Big Mac:
Add as Metal shader pass. Direction can be uniform (horizontal split) or radial (from center point). Parameter: split amount in pixels.

---

## TOPIC 6: Audio Noise Reduction

### Sources:
1. **libspecbleach** (GitHub) — C library for spectral noise reduction
2. **Noisereduce** (Python, NIH paper) — Spectral gating with psychoacoustic masking
3. **iZotope RX Spectral De-noise docs** — Industry standard parameters

### Spectral Subtraction Algorithm:
```
1. FFT input frame (with windowing)
2. Estimate noise spectrum (from silent portion or adaptive)
3. Subtract noise magnitude from signal magnitude:
   |S_clean(f)| = max(|S_noisy(f)| - α*|N(f)|, β*|S_noisy(f)|)
   where α = oversubtraction factor, β = spectral floor
4. Reconstruct with original phase
5. IFFT → output frame
```

### Spectral Gating (Noisereduce approach):
```
1. Compute STFT of noise clip → noise statistics per frequency bin
2. Compute STFT of signal+noise
3. For each time-frequency bin:
   - If signal > threshold above noise → pass through
   - If signal ≤ threshold → attenuate (gate)
4. Smooth mask over time to reduce musical noise
5. IFFT → output
```

### Wiener Filter:
```
H(f) = |S(f)|² / (|S(f)|² + |N(f)|²)
Output(f) = Input(f) * H(f)
```
Optimal in MSE sense, requires noise estimate.

### For Big Mac:
libspecbleach is C, MIT licensed, and does spectral gating. Can be adapted. For YTPMV source cleanup: spectral subtraction with noise profile from silent sections.

---

## TOPIC 7: AviUtl — Japanese YTPMV Tool

### Sources:
1. **AviUtl Installer Script** (aviutl-installer.github.io) — English docs
2. **VideoHelp Forum** — Tips and tricks thread
3. **GIGAZINE** — Bakusoku plugin article

### Key Facts:
- Developed by KENくん since 1997, freeware
- Plugin architecture: .auf files extend functionality
- Three conversion modes: I2V (image→video), T2V (text→video), V2V (video→video)
- Japanese-only docs (mostly), English translation exists
- Bakusoku plugin = "overdrive" — adds advanced effects
- AviUtl 2 (64-bit rewrite) released 2021 after 6 years
- AviQtl-Plus = next-gen fork on GitHub

### What Big Mac Can Learn:
AviUtl's plugin system is its core strength — users write .auf plugins in C/C++. The Japanese YTPMV community has built hundreds of specialized plugins for glitch effects, color manipulation, and audio-reactive visuals. We should study their plugin API design for Big Mac's own plugin system.

---

## TOPIC 8: FL Studio 2026 — YTPMV-Relevant Features

### Sources:
1. **Image-Line Official** (image-line.com/fl-studio/release/2026)

### New Features for YTPMV:
1. **Transmitter plugin** — Split signal into Transient/Sustain → route to separate mixer tracks
2. **Audio Logger** — Retroactive capture (last 60 seconds of master output) → never lose a jam
3. **Instant Chord Detection** — Piano Roll shows detected chords in real-time
4. **Remix a Song** — BPM detection + stem separation in one click
5. **Gopher AI** — Can generate Piano Roll scripts, organize tracks, route audio
6. **Chord Stamp Tool** — Top-down/bottom-up voice-leading modes
7. **Audio Clip Gain Controls** — Normalize clips to consistent level

### Workflow Implication:
FL Studio 2026 is moving toward AI-assisted production. For Big Mac: the Transmitter plugin's transient/sustain split is useful for YTPMV (separate attack from sustain for different processing).

---

## RESEARCH GAPS REMAINING (next iteration):

1. **YTPMV source pack organization** — How are phoneme libraries structured?
2. **MIDI-controlled video effects** — Vegas/After Effects link MIDI to VFX params
3. **Deep fry effect algorithm** — Specific sharpen/saturate/contrast/noise parameters
4. **Tape stop/vinyl brake DSP** — Pitch+speed ramp to zero algorithm
5. **Bitcrush/sample rate reduction** — Specific DAC modeling algorithms
6. **Sidechain pumping** — Ducking compression routing and timing
7. **iZotope RX Spectral Repair** — How spectral editing works for audio restoration
8. **Motion tracking algorithm** — Feature point detection + tracking
9. **Particle system audio-reactivity** — How particles respond to audio features

---

## CONVERGENT TRUTHS:

1. **VHS is 6+ separate shader passes** — Wave distortion, RGB split, scanlines, noise, chroma delay, tracking errors. Each is simple; the combination creates the effect.

2. **Pixel sorting = row/column sort by luminance with threshold intervals** — Trivial to implement, high visual impact.

3. **Auto-wah = envelope follower → biquad cutoff mapping** — 20 lines of C with existing biquad filter.

4. **Melodyne DNA = harmonic series tracking + EM separation** — Overkill for YTPMV (monophonic only).

5. **Noise reduction = spectral subtraction with noise profile** — libspecbleach (C, MIT) is directly usable.

6. **Datamosh = codec frame manipulation** — Better handled at ffmpeg/AVFoundation level than in-engine.

7. **Chromatic aberration = per-channel UV offset** — 3 texture samples in fragment shader.
