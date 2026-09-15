# R141 — Kevin Bacon Research Iteration #3
**Date: 2026-09-06**
**Method: Deep-chain from R140 gaps + new DSP/effect topics**

---

## TOPIC 1: Deep Fry Effect — Algorithm & Parameters

### Sources:
1. **Aesthetics Wiki** (aesthetics.fandom.com/wiki/Deep_Fried_Meme) — Definitive description
2. **Cleanor / SketchValley** — Online deep fry tools (reverse-engineered parameters)
3. **Wolfram Function Repository** — `DeepFryImage` implementation

### Algorithm (Layered Destruction):
```
Layer 1: EXTREME SATURATION (+100-200% from baseline)
  - Convert to HSV, multiply S channel by 2-3x
  - Skin tones → chaotic yellow/orange

Layer 2: EXTREME CONTRAST (+50-100%)
  - S-curve or levels adjustment
  - Crushes blacks, blows highlights

Layer 3: HDR SHARPING (unsharp mask, radius 1-3, amount 200-500%)
  - Creates halos around edges
  - Multiple passes compound the effect

Layer 4: NOISE/GRAIN (add 5-15% random noise per channel)
  - Per-pixel random value added
  - Simulates sensor noise / heavy compression

Layer 5: JPEG RE-RENCODING (quality 5-15%)
  - Save as JPEG at very low quality
  - Re-open, repeat 2-5 times
  - Each pass adds 8x8 block artifacts

Layer 6 (optional): POSTERIZATION (reduce to 8-16 colors)
  - Reduces color depth for extra "fried" look
```

### For Big Mac Implementation:
Layers 1-4 are real-time shader-friendly (per-pixel math). Layer 5 (JPEG re-encoding) requires actual codec round-trip — do as offline pass. Layer 6 is trivial color quantization.

**Shader pseudocode:**
```glsl
// Deep fry fragment shader
vec3 deepfry(vec3 color, float intensity) {
    // Saturation boost
    float lum = dot(color, vec3(0.299, 0.587, 0.114));
    color = mix(vec3(lum), color, 1.0 + intensity);
    
    // Contrast (S-curve)
    color = smoothstep(0.0, 1.0, color);  // soft S-curve
    color = pow(color, vec3(1.0 - 0.3 * intensity));
    
    // Sharpening (needs neighbor samples — do as separate pass)
    
    // Noise
    float n = random(gl_FragCoord.xy + time) * 0.15 * intensity;
    color += n;
    
    return clamp(color, 0.0, 1.0);
}
```

---

## TOPIC 2: Tape Stop / Vinyl Brake DSP Algorithm

### Sources:
1. **Daisy Community** (community.daisy.audio) — Embedded DSP discussion
2. **Reddit r/DSP** — Algorithm analysis
3. **Studio One / Ableton tutorials** — Commercial implementations

### The Algorithm:
Tape stop = pitch and time slow down TOGETHER (unlike time-stretch which preserves pitch).

**Method: Variable Delay Line with Ramp**
```
1. Write audio into circular buffer (delay line)
2. Read pointer moves at variable speed:
   - Normal: read_speed = 1.0 (real-time)
   - Tape stop: read_speed ramps 1.0 → 0.0 over N seconds
3. Output = buffer[read_pointer]
4. read_pointer += read_speed per sample

Ramp curve: QUADRATIC (x^2) for natural feel
  - speed(t) = 1.0 - (t/duration)^2
  - Slow at first, then rapidly decelerates
```

**Pitch follows automatically:** As read speed drops, pitch drops proportionally (just like a real tape/vinyl).

**Volume ramp:** Simultaneously fade volume to 0 as speed → 0 to avoid click at stop.

**Tape Start (reverse):** speed ramps 0.0 → 1.0 (quadratic ease-out).

### Implementation:
```c
// Tape stop DSP
float tape_stop_process(float input) {
    // Write to delay line
    delay_write(&dl, input);
    
    // Quadratic ramp: speed = 1 - (pos/dur)^2
    float progress = (float)sample_pos / total_samples;
    float speed = 1.0f - progress * progress;
    
    // Advance read pointer
    dl.read_pos += speed;
    
    // Volume fade (linear to 0)
    float volume = 1.0f - progress;
    
    return delay_read(&dl) * volume;
}
```

### Key Parameters:
| Parameter | Range | Effect |
|-----------|-------|--------|
| Duration | 0.5-4s | How long the stop takes |
| Curve | linear/quadratic/cubic | Feel of deceleration |
| Mute at stop | bool | Whether to silence at end |

---

## TOPIC 3: Bitcrush / Sample Rate Reduction DSP

### Sources:
1. **Wikipedia: Bitcrusher** — Definitive reference
2. **Hackaday** — Bit depth vs sample rate distinction
3. **AudioNodes** — Web Audio implementation

### Two Independent Axes:

**Axis 1: Sample Rate Reduction (Decimation)**
```
Algorithm: Sample-and-hold (zero-order hold)
  - Keep every Nth sample, discard rest
  - Output = last_kept_sample for N samples
  - New_sr = original_sr / N
  
  Example: N=20 at 44100Hz → effective 2205Hz
  Result: Aliasing, "crunchy" digital sound
  
  IMPORTANT: Should low-pass filter BEFORE decimation
  to reduce aliasing (but most bitcrushers skip this
  for the "lo-fi" sound)
```

**Axis 2: Bit Depth Reduction (Quantization)**
```
Algorithm: Quantize to N bits
  - Map float [-1,1] to integer [0, 2^N - 1]
  - Map back to float
  - Result: Quantization noise + harmonic distortion
  
  Formula: output = round(input * (2^(bits-1)-1)) / (2^(bits-1)-1)
  
  At 1 bit: output = sign(input) (square wave)
  At 4 bit: 16 possible levels
  At 8 bit: 256 levels (still audible quantization)
```

### Combined Effect:
```
For each sample:
  1. If sample_counter % decimation_factor == 0:
     - Keep sample, quantize to N bits
  2. Else:
     - Output last quantized value (hold)
```

### Key Insight from Hackaday:
"It's actually the SAMPLE RATE that makes music sound like 8-bit Nintendo. Reducing bit depth just makes it louder and noisier." For authentic retro sound, decimate sample rate first.

### For Big Mac:
Both effects are trivial per-sample operations. No FFT needed. Just a counter + quantization step.

---

## TOPIC 4: Sidechain Compression / DSP

### Sources:
1. **Joel Löf** (joellof.com/compressor-plugin/) — Full compressor implementation with source code
2. **ACE Studio** — Sidechain compression guide
3. **VCV Community** — Envelope following vs sidechaining

### Compressor Signal Flow:
```
Main signal → [Level Detection] → [Gain Computer] → [Gain Apply] → Output
                    ↑
Sidechain signal ───┘ (optional)
```

### Level Detection (Envelope Follower):
```
Method 1: Peak detector
  - Track max absolute value over window
  - Attack: how fast to rise to new peak
  - Release: how fast to fall when signal drops

Method 2: RMS detector
  - Compute RMS over window (smoother)
  - More "musical" sounding

Digital envelope follower (from Joel Löf):
  - Convert to dB: level_dB = 20*log10(|sample|)
  - Attack/release smoothing:
    if level_dB > envelope_dB:
      envelope_dB += (level_dB - envelope_dB) * attack_coeff
    else:
      envelope_dB += (level_dB - envelope_dB) * release_coeff
```

### Gain Computer:
```
1. If level_dB < threshold_dB:
     gain_reduction_dB = 0
2. Else:
     overshoot = level_dB - threshold_dB
     gain_reduction_dB = overshoot * (1 - 1/ratio)
   
   With soft knee: smooth transition around threshold

3. Apply makeup_gain_dB to compensate
```

### Sidechain Specifics:
```
- Sidechain signal feeds the level detector (not the main signal)
- Main signal gets the gain reduction
- Example: Kick drum sidechain → duck bass track when kick hits
- Optional: HP filter on sidechain (ignore sub-bass triggering)
```

### For Big Mac:
Already have compressor (wb_comp.c). Need to add:
1. Sidechain input routing (external signal drives detection)
2. Filtered sidechain (HP/LP on detection path)
3. Look-ahead (delay main signal by N samples, detect on future)

---

## TOPIC 5: Motion Tracking — KLT Algorithm

### Sources:
1. **LearnOpenCV** — Complete guide to object tracking
2. **MathWorks** — KLT face tracking example (MATLAB pseudocode)
3. **CMU** — IMU-aided KLT for moving cameras

### KLT (Kanade-Lucas-Tomasi) Algorithm:

**Step 1: Feature Detection**
```
- Harris Corner Detection or Shi-Tomasi
- Find points with high gradient in BOTH x and y directions
- These are "trackable" features (corners, texture)
```

**Step 2: Optical Flow (per feature point)**
```
- For each feature point, define small window (e.g. 15x15 pixels)
- Assume constant motion between frames
- Solve: sum over window of [I(x,y,t) - I(x+dx, y+dy, t+1)]^2 = min
- Uses image gradient matrix (structure tensor):
  G = [ΣIx²  ΣIxIy]
      [ΣIxIy ΣIy²]
- Solution: d = G⁻¹ * b (where b is temporal gradient)
- Iterative refinement (pyramid for large motions)
```

**Step 3: Track Management**
```
- Track points across frames
- Remove lost points (tracking failure detected by error threshold)
- Add new points periodically
- Estimate geometric transform (similarity/affine) from point correspondences
```

### For Big Mac:
KLT is CPU-intensive but well-suited for tracking faces/objects in YTPMV. OpenCV has it built in. For real-time on dual-core i5: limit to 50-100 feature points at 480p.

---

## TOPIC 6: Audio-Reactive GPU Particle Systems

### Sources:
1. **AudioReactiveVisuals.com** — Complete Three.js implementation
2. **GDC Vault** — "Beyond Emitters" GPU particle techniques
3. **GitHub: artef4kt** — Ferrofluid-inspired music visualizer (GLSL)

### Architecture:
```
Audio → FFT → [bass, mid, high] → Uniforms → GPU Particle Shader
```

### Vertex Shader (from audioreactivevisuals.com):
```glsl
// Audio drives particle behavior
uniform float bassLevel;   // 20-250Hz energy
uniform float midLevel;    // 250-4000Hz energy
uniform float highLevel;   // 4000-20000Hz energy

// Bass → radial expansion
pos.xy *= 1.0 + bassLevel * 0.4;

// Mids → vertical wave displacement
pos.z += sin(dist * 0.5 + time) * midLevel * 3.0;

// Highs → rotation speed
float angle = time * (1.0 + highLevel * 2.0);
pos.xz = rot_matrix(angle) * pos.xz;

// Size responds to overall energy
gl_PointSize = baseSize * (1.0 + audioLevel) * (300.0 / -mvPosition.z);
```

### Fragment Shader:
```glsl
// Soft circle with audio-reactive color
float dist = length(gl_PointCoord - vec2(0.5));
if (dist > 0.5) discard;
float alpha = 1.0 - smoothstep(0.3, 0.5, dist);

// Color shifts with frequency content
vec3 color = baseColor;
color.r += bassLevel * 0.5;
color.g += midLevel * 0.5;
color.b += highLevel * 0.5;
```

### For Big Mac:
Port to Metal compute shader. Particle state (position, velocity) stored in MTLBuffer. Compute kernel updates positions each frame. Vertex shader renders points. Audio uniforms from FFT analysis (already have wb_spectrum.c).

---

## TOPIC 7: YTPMV Source Pack Organization

### Sources:
1. **VI-Control** — Sample naming conventions
2. **Reddit r/edmProduction** — File naming best practices
3. **YTPMVE (Cantersoft)** — How clips are organized for MIDI triggering

### Standard Naming Convention:
```
{character}_{source}_{phoneme}_{pitch}.{ext}

Examples:
  spongebob_s01e03_ah_C4.wav
  kirby_smash_oh_G5.wav
  homer_s05e12_burst_E3.wav
```

### Directory Structure:
```
sources/
  spongebob/
    vowels/
      ah/, oh/, ee/, eh/, ih/
    consonants/
      b/, d/, f/, g/, h/, k/, l/, m/, n/, p/, r/, s/, t/, v/, w/, z/
    words/
      im_ready/, lotsa_spaghetti/, dinner/
    metadata.json  → {pitch, duration, phoneme_type, source_episode}
  kirby/
    ...
```

### metadata.json Format:
```json
{
  "file": "spongebob_s01e03_ah_C4.wav",
  "character": "spongebob",
  "source": "S01E03",
  "phoneme": "ah",
  "vowel_type": "open_back",
  "native_midi_note": 60,
  "native_freq_hz": 261.63,
  "duration_ms": 340,
  "peak_db": -6.2,
  "rms_db": -14.1,
  "quality_rating": 4,
  "tags": ["sustained", "loud", "clear"]
}
```

### Key Insight:
Japanese 音MAD community organizes by **vowel type** (a/i/u/e/o) AND **pitch range** (high/mid/low). This maps directly to chromatic instrument creation — each vowel at each pitch = one sampler channel.

---

## RESEARCH GAPS REMAINING (next iteration):

1. **Spectral editing (iZotope RX)** — How to paint/select sounds in spectrogram for removal
2. **Reverb algorithms** — FDN (Feedback Delay Network) vs convolution, Schroeder/Moorer models
3. **Delay/echo DSP** — Tape delay modeling, ping-pong, multi-tap
4. **Chorus/flanger/phaser** — Modulation effect algorithms
5. **Limiter/clipper** — True-peak limiting, oversampling
6. **Stereo field manipulation** — M/S processing, stereo width
7. **Audio time-stretching comparison** — WSOLA vs Phase Vocoder vs Elastique
8. **MIDI protocol deep dive** — Running status, clock sync, SysEx
9. **Video codec internals** — H.264/H.265 frame structure for datamosh

---

## CONVERGENT TRUTHS:

1. **Deep fry = saturation + contrast + sharpen + noise + JPEG re-encode** — 4 of 5 layers are real-time shader-friendly.

2. **Tape stop = variable read speed on delay line with quadratic ramp** — Pitch follows speed automatically. 10 lines of C.

3. **Bitcrush = sample-and-hold decimation + quantization** — Two independent knobs (sample rate, bit depth). Per-sample, no buffer needed.

4. **Sidechain = envelope follower on external signal → gain reduction on main signal** — Already have compressor, just need routing.

5. **KLT tracking = corner detection + optical flow + geometric transform** — OpenCV has it, limit points for real-time.

6. **Audio-reactive particles = FFT bands → shader uniforms → vertex displacement** — Standard approach, well-documented.

7. **YTPMV source packs = character/vowel/pitch/file organization** — Japanese community standardizes on a/i/u/e/o vowel categories.
