# R139 — Kevin Bacon Research Iteration #1
**Date: 2026-09-06**
**Method: Multi-hop chained search following most valuable leads**

---

## TOPIC 1: Formant Preservation & Pitch-Shifting Algorithms

### Sources Found:
1. **zplane ELASTIQUE PITCH** (products.zplane.de) — Industry standard used in Ableton, Vegas, etc.
   - Key: Independent pitch AND formant shifting via "timbre factor"
   - Three modes: (a) Linked = pitch+formant shift together, (b) Formant Preservation = unlink, timbre=100%, (c) Formant Shifting = unlink, shift formants independently
   - Supports ±1 octave, MIDI control, phase-coherence for stereo
   - v2.5 adds Grain Freeze + Pitch Delay

2. **Rubber Band Library v4.0** (breakfastquay.com/rubberband) — Open source C++ GPL
   - `rubberband -t <timeratio> -p <semitones> infile.wav outfile.wav`
   - v4.0 (Oct 2024) has simplified pitch-shifting API
   - Has formant preservation option
   - This is what ffmpeg's `rubberband` filter wraps

3. **audiojs/shift** (GitHub) — JavaScript pitch-shift with formant preservation
   - Algorithms: granular, sample, delay, LPC, WSOLA, PSOLA, PVOC
   - Formant shift streams through FIFO with 2048-sample latency
   - Paulstretch = whole-signal (not streaming)

4. **DSP StackExchange consensus:** PSOLA better for vocals (preserves formant envelope in absolute Hz), WSOLA better for general material. Formant-aware shifters address the "chipmunk problem" by preserving vocal tract resonances independently of F0.

### Key Algorithm Insight:
- **Formant preservation** = detect spectral envelope (vocal tract resonances F1-F4), apply pitch shift, then re-apply original spectral envelope
- Methods: LPC envelope estimation + spectral envelope warping, or PSOLA-based grain manipulation
- For YTPMV: Elastique Pro's "Solo" mode is the gold standard for monophonic vocal pitch shifting

---

## TOPIC 2: Phoneme-Level Audio Segmentation

### Sources Found:
1. **Self-Supervised Phoneme Segmentation** (arXiv) — Transfer learning from wav2vec/HuBERT for unsupervised phoneme boundary detection
2. **Forced Alignment** (PMC) — HMM-based: recognize speech signal, align phoneme models to audio. Tools: Montreal Forced Aligner, Gentle, Penn Phonaligner
3. **Singing Voice Phoneme Segmentation** — Coarse duration-informed method, jointly learns syllable and phoneme onset detection functions
4. **Phoneme-Level Lyrics Alignment** (Telecom Paris) — Text-informed singing voice separation + alignment

### Practical Tools for YTPMV:
- **Montreal Forced Aligner** — Input audio + text transcript → phoneme-level timestamps
- **Gentle** (lower quality but simpler) — Forced aligner for speech
- **REAPER + ReaScript** — Can use onset detection + manual refinement
- **FL Studio Edison** — "Detect pitch regions" does automatic slice-to-pitch mapping

### Key Insight for Big Mac:
Phoneme segmentation for YTPMV doesn't need linguistic accuracy — it needs SONIC segmentation (vowel vs. consonant, sustained vs. percussive). Energy-based onset detection + spectral centroid tracking is sufficient.

---

## TOPIC 3: Video Compositing Blend Modes (W3C Spec)

### Sources Found:
1. **W3C Compositing and Blending Level 1** (w3.org/TR/compositing-1/) — CANONICAL spec with equations
2. **Wikipedia: Blend modes** — Complete catalog with formulas
3. **Adobe FCP/PP documentation** — Practical application of blend modes

### Complete Blend Mode Equations (from W3C spec):

**Separable (per-channel):**
- `multiply`: B = Cb × Cs
- `screen`: B = Cb + Cs - (Cb × Cs)
- `overlay`: if Cb ≤ 0.5: 2×Cb×Cs, else: 1-2×(1-Cb)×(1-Cs)
- `darken`: B = min(Cb, Cs)
- `lighten`: B = max(Cb, Cs)
- `color-dodge`: if Cb==0: 0, elif Cs==1: 1, else: min(1, Cb/(1-Cs))
- `color-burn`: if Cb==1: 1, elif Cs==0: 0, else: 1-min(1, (1-Cb)/Cs)
- `hard-light`: if Cs ≤ 0.5: Multiply(Cb, 2×Cs), else: Screen(Cb, 2×Cs-1)
- `soft-light`: complex (see spec — uses D(Cb) function with sqrt)
- `difference`: B = |Cb - Cs|
- `exclusion`: B = Cb + Cs - 2×Cb×Cs

**Non-separable (luminance-based):**
- Uses Lum(C) = 0.3×R + 0.59×G + 0.11×B
- `hue`: SetLum(SetSat(Cb, Sat(Cs)), Lum(Cs))
- `saturation`: SetLum(SetSat(Cs, Sat(Cb)), Lum(Cb))
- `color`: SetLum(Cb, Lum(Cs))
- `luminosity`: SetLum(Cs, Lum(Cb))

**Alpha Compositing (Porter-Duff):**
- `source-over`: Co = Cs + Cb×(1-αs)
- `source-in`: Co = Cs×αb
- `source-out`: Co = Cs×(1-αb)
- `source-atop`: Co = Cs×αb + Cb×(1-αs)
- `destination-over`: Co = Cb + Cs×(1-αb)
- etc.

### Implementation Priority for Big Mac:
1. Normal/Add/Multiply/Screen (90% of YTP use)
2. Overlay/Soft-light (stylized looks)
3. Alpha compositing modes (layering)
4. Non-separable (color grading)

---

## TOPIC 4: Granular Synthesis (Freeze/Glitch)

### Sources Found:
1. **Ross Bencina: Implementing Real-Time Granular Synthesis** (2001 PDF) — THE reference
   - Architecture: grain scheduling + synthesis + mixing unified
   - Grain envelope algorithms: Parabolic, Trapezoidal, Raised Cosine Bell
   - Two types: Asynchronous (stochastic density) vs. Pitch Synchronous (periodic)
   - Grain length: 10-100ms typical, minimum 13ms for pitched perception
   - Interonset time = 1/frequency for pitch-synchronous mode

2. **DSP Concepts Granular Module** — Production implementation details:
   - Window types: Rect, Blackman-Harris, etc.
   - Grain period vs. grain length are independent parameters
   - Freeze = loop single grain position indefinitely
   - Gain scaling prevents overload when grains overlap

3. **Open Source Implementations:**
   - VCV Rack voxglitch (C++) — granular module
   - SuperCollider — built-in granular UGens
   - Csound — classic granular opcodes

### Key Algorithm for "Granular Freeze":
1. Capture audio into buffer (delay line)
2. Select a single grain position (or small window)
3. Loop grain with crossfade at boundaries
4. Apply envelope (raised cosine recommended)
5. Output grain × N with overlap for continuous tone

---

## TOPIC 5: YTPMV Community & Tools 2026

### Sources Found:
1. **MMaker's YTPMV & 音MAD Document** (mmaker.moe/ytpmv/) — MOST COMPREHENSIVE community resource
   - Software ranked by popularity: Vegas Pro, REAPER, FL Studio, After Effects, AviUtl, Blender
   - Key insight: "shuric scan" plague (low-effort spam) has made community gatekeep
   - Source packs exist for popular characters
   - Vegas→After Effects equivalents documented

2. **YTPMVE (Cantersoft)** — Open source Vegas Pro scripting tool for auto-YTPMV from MIDI
   - Takes clips on separate tracks, links to MIDI channels
   - Auto pitch-matches clips to MIDI notes
   - Python engine available
   - 32 stars on GitHub

3. **FL Studio 2026** — New features relevant to YTPMV:
   - Transmitter plugin (split transient/sustain)
   - Chord detection in Piano Roll
   - Audio Logger (60-second retroactive capture)
   - Remix a Song tool (BPM + stem separation)
   - Gopher AI assistant (organize, route, generate scripts)

4. **2026 YTPMV Scene:**
   - "Best of YTPMV 2026" playlist exists
   - Jontron YTPMVs still being made
   - Community active on YouTube, Niconico, Bilibili
   - Knockout.chat has YTPMV threads

---

## TOPIC 6: Kaleidoscope / Mirror Video Effects

### Sources Found:
1. **Eskils/KaleidoscopeEngine** (GitHub) — **Metal compute shader implementation!**
   - Written in Metal (perfect for Big Mac's compositor_metal.mm)
   - Applies kaleidoscope to images and video
   - Uses compute shaders = GPU-accelerated

2. **Algorithm** (from Daniel Ilett tutorial):
   - Convert to polar coordinates (r, θ)
   - Apply angular thresholding (divide into N segments)
   - Mirror/flip within each segment
   - Convert back to cartesian
   - Fragment shader approach = per-pixel, trivially parallelizable

### Implementation Path for Big Mac:
Port the Metal compute shader approach to compositor_metal.mm. The algorithm is:
1. For each pixel, compute angle from center
2. Map angle to segment: `segment = floor(angle / segment_width)`
3. Mirror within segment: `local_angle = angle % segment_width`
4. If segment is odd, flip: `local_angle = segment_width - local_angle`
5. Sample source at `(r, base_angle_of_segment + local_angle)`

---

## TOPIC 7: Audio-Reactive Video Effects

### Sources Found:
1. **FFT-based audio analysis** — Standard approach:
   - Apply window function (Hann) to audio block
   2. FFT → magnitude spectrum
   3. Split into frequency bands (bass/mid/treble or log-spaced)
   4. Compute energy per band → drive visual parameters
   5. Apply smoothing (attack/release) for visual coherence

2. **Key parameters for audio reactivity:**
   - Bass energy (20-250Hz) → zoom, shake, scale
   - Mid energy (250-4000Hz) → color shift, rotation
   - Treble energy (4000-20000Hz) → brightness, particle emission
   - Overall RMS → master intensity

3. **Implementation notes:**
   - Use Accelerate framework vDSP on macOS for FFT
   - Overlap-add for smooth transitions
   - Beat detection via spectral flux (already have onset detector in Big Mac)

---

## RESEARCH GAPS STILL OPEN (next iteration):

1. **VocalShifter/Melodyne algorithm details** — How do they do per-note pitch + formant?
2. **AviUtl plugin architecture** — Japanese YTPMV community's tool of choice
3. **MIDI-controlled video effects** — How Vegas/After Effects link MIDI to VFX params
4. **Sample pack formats** — How YTPMV source libraries are organized
5. **Datamosh/pixel sorting algorithms** — Specific glitch art techniques
6. **VHS effect algorithm details** — Chroma shift, tracking errors, scanlines
7. **wah-wah / envelope filter DSP** — Auto-wah implementation
8. **Audio-reactive color mapping** — Specific algorithms for color-from-frequency

---

## CONVERGENT TRUTHS:

1. **Formant preservation is solved** — Elastique/Rubberband both do it well. For C11 implementation: LPC envelope estimation + spectral envelope reapplication after pitch shift.

2. **Phoneme segmentation for YTPMV is actually ONSET DETECTION** — We don't need linguistic phonemes, we need sonic boundaries (energy onsets). Big Mac already has onset detector (G27).

3. **Blend modes are simple pixel math** — All 12+ modes are single-line equations. Trivial to implement in Metal fragment shader.

4. **Granular freeze = looped grain with crossfade** — 10-50ms grain, raised cosine envelope, overlap-add for continuity.

5. **Kaleidoscope = polar coordinate transform** — Already have Metal GPU, can port existing shader code.

6. **Audio reactivity = FFT → band energy → parameter mapping** — vDSP on macOS, standard approach.
