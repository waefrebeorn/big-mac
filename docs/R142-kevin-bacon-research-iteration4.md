# R142 — Kevin Bacon Research Iteration #4
**Date: 2026-09-06**
**Method: DSP deep-dive — reverb, modulation, dynamics, allpass filters**

---

## TOPIC 1: Reverb Algorithms — Schroeder → Moorer → FDN

### Sources:
1. **Christian Floisand** (wordpress.com) — Complete history + C++ implementation
2. **DSPRelated / Julius O. Smith** — FDN reverberation (canonical reference)
3. **Faust Libraries** — Production FDN code
4. **GitHub: gdalsanto/delay-network-reverbs** — Reference implementations

### Evolution:

**1. Schroeder (1962) — First Digital Reverb:**
```
Structure: 4 parallel comb filters → 2 series all-pass filters

Comb Filter:
  y[n] = x[n] + g * y[n - M]
  where M = delay length in samples, g = feedback gain
  g = 10^(-3 * M / RT60)  → RT60 = reverb time (-60dB)

Key insight: 4 comb filters with RELATELY PRIME delay times
  → prevents phasing/pumping artifacts

All-Pass Filter:
  y[n] = -g*x[n] + x[n-M] + g*y[n-M]
  → unity gain at all frequencies, but frequency-dependent phase
  → thickens/diffuses the echo density

Suggested values (concert hall):
  Comb delays: 29.7ms, 37.1ms, 41.1ms, 43.7ms
  All-pass delays: 5ms, 1.7ms
  RT60 ≈ 1.0-2.0s (user variable)
```

**2. Moorer (1979) — Improved Naturalness:**
- Added LOW-PASS FILTER inside comb feedback loop
  → simulates high-frequency absorption in air
  → comb filter: `y[n] = x[n] + g * LPF(y[n-M])`
- Early reflections via tapped delay line
- Late reverberation via comb/all-pass network

**3. FDN (Feedback Delay Network) — Modern Standard:**
```
Structure:
  N delay lines in parallel (typically 8-16)
  Feedback matrix A (N×N) couples all delay lines
  Input → [delay lines] → [mixing matrix] → [delay lines] → ... → Output

Key properties:
  - Orthogonal/Hadamard feedback matrix → maximally rich cross-coupling
  - Each delay line has different length (relatively prime)
  - Per-delay low-pass filter for frequency-dependent decay
  - Reverberation time set per frequency band

Stability: |eigenvalues of A| < 1 for all frequencies

Faust code (zita_rev_fdn — 8 delay lines):
  zita_rev_fdn(lo_cutoff, hi_cutoff, room_size, reverb_time, sr)

Jot's design methodology:
  - Independent RT60 per frequency band
  - Systematic placement of poles/zeros
  - Industry standard in high-end reverbs
```

### For Big Mac:
Already have `wb_reverb.c` (FDN-based). Key improvements from research:
1. Use Hadamard matrix for feedback coupling (better diffusion)
2. Per-delay low-pass filter (frequency-dependent decay)
3. Relatively prime delay lengths (avoid metallic ringing)

---

## TOPIC 2: Chorus / Flanger / Vibrato — Modulated Delay Effects

### Sources:
1. **AudioKit Pro** (audiokitpro.com) — Complete DSP documentation + source
2. **arXiv: Gradient-based Optimisation of Modulation Effects** (2026) — Academic analysis
3. **KVR Audio** — Delay time ranges

### All Three Share Same Core:
```
Input → [Delay Line with variable read position] → Wet output
          ↑
        LFO modulates delay time (min_delay ↔ max_delay)
```

### Delay Time Ranges:
| Effect | Min Delay | Max Delay | Feedback | LFO Wave | Rate |
|--------|-----------|-----------|----------|----------|------|
| Vibrato | 0ms | 5-10ms | None | Sine | 0.1-10Hz |
| Flanger | ~0ms | 7-10ms | -0.95 to +0.95 | Triangle | 0.1-10Hz |
| Chorus | 4-10ms | 20-40ms | 0 to 0.25 | Sine | 0.1-10Hz |

### Key Differences:

**Flanger:**
- Min delay ≈ 0 (creates deep notch at f = 1/(2*delay))
- Feedback creates resonant "jet engine" sound
- Negative feedback → smoother (avoids volume spike at zero delay)
- 50/50 wet/dry mix typical

**Chorus:**
- Mid delay fixed at ~14ms (AudioKit default)
- Depth controls deviation from midpoint (±10ms)
- No feedback (or very little)
- Simulates multiple performers playing slightly out of sync

**Vibrato:**
- Same structure as chorus/flanger
- 100% wet (no dry signal)
- Pitch variation from Doppler effect of changing delay

### Stereo Implementation:
- Duplicate DSP for L/R channels
- LFOs at same frequency but 90° out of phase (quadrature modulation)
- Creates width/depth in stereo field

### Pitch Shift from Delay Modulation:
```
When delay time decreases → sound plays faster → pitch RISES
When delay time increases → sound plays slower → pitch DROPS
Amount of pitch shift ∝ rate of delay change
```

---

## TOPIC 3: Phaser Effect — All-Pass Filter Cascade

### Sources:
1. **DSPRelated.com** — C implementation (Gabriel Rivas)
2. **WolfSound** — All-pass filter theory
3. **arXiv 2306.01332** — Differentiable phaser modeling
4. **GitHub: JDSherbert/Audio-DSP-Phaser** — C++ learning resource

### Algorithm:
```
1. Chain of N all-pass filters (typically 4-8 stages)
2. Each all-pass has unity gain but frequency-dependent phase shift
3. LFO modulates the break frequency of all stages simultaneously
4. Output = dry_mix * input + wet_mix * allpass_output
5. Phase cancellation between dry and wet creates sweeping notches
```

### All-Pass Filter (First-Order IIR):
```
H(z) = (a + z^-1) / (1 + a*z^-1)

where a controls break frequency:
  a = (tan(π*fc/fs) - 1) / (tan(π*fc/fs) + 1)

Implementation:
  y[n] = a*x[n] + x[n-1] - a*y[n-1]
```

### Phaser Process (from DSPRelated):
```c
double Phaser_process(double xin) {
    double yout = xin;
    for(int i = 0; i < PH_STAGES; i++) {
        yout = allpass_filter(yout, &stage[i]);
    }
    return dir_mix * xin + pha_mix * yout;
}

void Phaser_sweep(void) {
    // Triangle LFO sweeps center_freq between min_freq and max_freq
    center_freq += (direction ? +f_step : -f_step);
    if(center_freq > max_freq) direction = 0;
    if(center_freq < min_freq) direction = 1;
    
    for(int i = 0; i < PH_STAGES; i++) {
        allpass_setup(&stage[i], center_freq);
    }
}
```

### Notch Filter Variant:
- Some implementations use cascaded 2nd-order NOTCH filters
- Stronger phase shift near notch center frequency
- Q parameter controls notch width (lower Q = wider band)

### Key Parameters:
| Parameter | Range | Effect |
|-----------|-------|--------|
| Stages | 2-12 | More stages = more notches |
| Rate | 0.01-10Hz | Sweep speed |
| Depth | 0-1 | How far frequency sweeps |
| Feedback | -0.95 to +0.95 | Resonance of notches |
| Min Freq | 50-500Hz | Lower sweep bound |
| Max Freq | 1000-8000Hz | Upper sweep bound |

---

## TOPIC 4: Limiter / True-Peak / Clipper DSP

### Sources:
1. **FabFilter Pro-L 2** documentation — Industry standard
2. **Essentia** (UPF) — True peak detection algorithm
3. **EarLevel Engineering** — Inter-sample peak explanation
4. **Slate Digital** — Bus Clipper design

### True Peak vs Sample Peak:
```
Sample peak = max value of actual samples
True peak = max value of reconstructed analog signal
             (can be higher between samples!)

Problem: Two samples at +0.8 and +0.8 might reconstruct to +1.04
         (clipping that sample peak misses)
```

### True Peak Detection (ITU-R BS.1770):
```
Algorithm: Oversample → Low-Pass → Find peak

From Essentia:
  1. Oversample by 4x (using polyphase FIR)
  2. Low-pass filter at Nyquist
  3. Take absolute value
  4. Find maximum
  5. Convert to dB: 20*log10(max) + correction

Correction: +12.04dB for 4x oversampling
  (accounts for filter gain)
```

### Oversampling Methods:
| Method | Quality | CPU Cost |
|--------|---------|----------|
| 4x polyphase FIR | Good | Medium |
| 8x polyphase FIR | Better | High |
| 8x Lanczos | Excellent | Very High |
| 16x sinc | Transparent | Extreme |

### Limiter Algorithm:
```
1. Look-ahead buffer (delay main signal by N samples)
2. Detect peak on FUTURE samples (from look-ahead)
3. Compute gain reduction needed:
   gain_dB = min(0, threshold_dB - peak_dB)
4. Apply smoothing (attack/release envelope)
5. Apply gain to delayed main signal
```

### Clipper (Hard Limiter):
```
Soft clip: y = x / (1 + |x|^n)^(1/n)  (n=2-4 typical)
Hard clip: y = clamp(x, -threshold, +threshold)

Anti-aliasing: oversample BEFORE clipping, then downsample
  → prevents harsh aliasing artifacts
```

### For Big Mac:
Already have `wb_comp.c`. Need to add:
1. Look-ahead buffer (delay line)
2. Oversampling for true-peak mode
3. Soft-clip saturation curve

---

## TOPIC 5: Stereo Field Manipulation (M/S Processing)

### Sources:
1. **Standard audio engineering references**

### M/S (Mid/Side) Encoding:
```
Mid   = (Left + Right) / 2     → center content
Side  = (Left - Right) / 2     → stereo width content

Left  = Mid + Side
Right = Mid - Side
```

### Applications:
```
- Adjust stereo width: scale Side channel
- Mono compatibility: check Mid channel
- Bass mono: low-pass Mid, keep Side for highs
- M/S compression: compress Mid differently from Side
- M/S EQ: EQ center vs sides independently
```

### For Big Mac:
Simple add-on to mixer. Convert L/R → M/S → process → convert back. 4 operations per sample.

---

## TOPIC 6: MIDI Protocol Deep Dive

### Key Facts for Big Mac:

**MIDI Note Numbers:**
```
MIDI 60 = C4 (middle C)
MIDI 69 = A4 = 440Hz
Range: 0-127 (7-bit)
Formula: freq = 440 * 2^((note-69)/12) Hz
```

**MIDI Messages:**
```
Note On:  0x90 + channel | note | velocity
Note Off: 0x80 + channel | note | velocity
CC:       0xB0 + channel | controller | value
Pitch Bend: 0xE0 + channel | LSB | MSB (14-bit)
Clock:    0xF8 (24 per quarter note)
Start:    0xFA
Stop:     0xFC
```

**Running Status:**
- Status byte can be omitted if same as previous message
- Reduces bandwidth by ~33%

**For YTPMV MIDI Control:**
- Note On → trigger video clip + play audio sample
- CC#1 (mod wheel) → effect parameter
- CC#7 (volume) → clip volume
- Pitch Bend → fine pitch adjustment
- Clock → sync to external sequencer

---

## RESEARCH GAPS REMAINING:

1. **Video codec internals** — H.264 frame structure, P/B/I frames for datamosh
2. **Audio time-stretch quality comparison** — WSOLA vs Phase Vocoder vs Elastique benchmarks
3. **Convolution reverb** — FFT-based fast convolution, partitioned convolution
4. **Dynamic EQ / Multiband compression** — Crossover filter design
5. **Pitch correction (Auto-Tune)** — Autocorrelation + pitch snapping algorithm
6. **Audio fingerprinting** — How Shazam/ACR works (spectral peak hashing)
7. **Video color spaces** — YUV vs RGB, chroma subsampling, color range
8. **FFmpeg filter graph internals** — How filters chain and buffer

---

## CONVERGENT TRUTHS:

1. **Reverb evolution: Schroeder (4 comb + 2 AP) → Moorer (LPF in feedback) → FDN (matrix-coupled delays)** — FDN is modern standard.

2. **Chorus/flanger/vibrato = same core, different delay ranges** — Flanger: 0-10ms + feedback. Chorus: 5-40ms, no feedback. Vibrato: 100% wet.

3. **Phaser = cascaded all-pass filters with LFO-modulated break frequency** — Unity gain, frequency-dependent phase. Mix with dry → sweeping notches.

4. **True peak = oversample → LPF → find max** — 4x oversampling catches inter-sample peaks that sample peak misses.

5. **M/S processing = (L±R)/2** — Simple transform for width control, mono compatibility, independent center/side processing.

6. **MIDI note 60 = C4, 69 = A4** — 127 notes, running status reduces bandwidth. CC#1 = mod wheel for effects.
