/* wb_ytpmv_audio.c — YTPMV Audio Processing Module (R150b)
 *
 * Per-sample processing: LUFS/RMS normalisation, crossfades, declicker,
 * zero-crossing trim, phoneme bank. NOT the timeline assembler — that is
 * src/wbus_ytpmv_audio.c (wb_yta_*), added in R172. Both link; no shared symbols.
 *
 * High-level audio processing for YTPMV production:
 * 1. Loop point detection (zero-crossing + energy stability)
 * 2. Loudness normalization (LUFS targeting)
 * 3. Crossfade between samples
 * 4. Click/pop removal
 * 5. Sentence mixer (phoneme-level concatenation)
 *
 * Bridges the gap between raw samples and polished YTPMV output.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#ifndef M_PI
#define M_PI 3.14159265358979
#endif

/* ================================================================
 * LOOP POINT DETECTION
 * ================================================================ */

typedef struct {
    int loop_start;      /* Start of sustainable region (after attack) */
    int loop_end;        /* End of sustainable region (at zero crossing) */
    int loop_length;     /* loop_end - loop_start */
    float quality;       /* 0-1, how good this loop is */
} loop_points;

/* Find the best loop points in a sample.
 * Strategy:
 * 1. Find attack end (where energy stabilizes after initial transient)
 * 2. Find a zero-crossing near the end for seamless loop
 * 3. Verify the loop region has stable energy
 */
loop_points find_loop_points(const float *audio, int n_frames, int sample_rate) {
    loop_points lp = {0, n_frames, n_frames, 0};
    
    if (n_frames < sample_rate / 10) {
        /* Too short for meaningful loop */
        return lp;
    }
    
    /* Calculate energy envelope */
    int window = sample_rate / 100; /* 10ms windows */
    int n_windows = n_frames / window;
    if (n_windows < 3) return lp;
    
    float *energy = (float *)calloc(n_windows, sizeof(float));
    for (int w = 0; w < n_windows; w++) {
        float e = 0;
        for (int i = w * window; i < (w + 1) * window && i < n_frames; i++) {
            e += audio[i] * audio[i];
        }
        energy[w] = sqrtf(e / window);
    }
    
    /* Find attack end: where energy first reaches 80% of max */
    float max_energy = 0;
    for (int w = 0; w < n_windows; w++) {
        if (energy[w] > max_energy) max_energy = energy[w];
    }
    
    float threshold = max_energy * 0.8f;
    int attack_end_window = 0;
    for (int w = 0; w < n_windows; w++) {
        if (energy[w] >= threshold) {
            attack_end_window = w;
            break;
        }
    }
    
    /* Find loop start: first zero crossing after attack end */
    int loop_start = attack_end_window * window;
    for (int i = loop_start; i < n_frames - 1; i++) {
        if ((audio[i] >= 0 && audio[i + 1] < 0) ||
            (audio[i] < 0 && audio[i + 1] >= 0)) {
            loop_start = i;
            break;
        }
    }
    
    /* Find loop end: last zero crossing before end with similar energy */
    int loop_end = n_frames - 1;
    float target_energy = 0;
    
    /* Average energy in the loop region */
    int region_start = loop_start + window;
    int region_end = n_frames - window;
    if (region_start >= region_end) {
        free(energy);
        return lp;
    }
    
    for (int i = region_start; i < region_end; i++) {
        target_energy += audio[i] * audio[i];
    }
    target_energy = sqrtf(target_energy / (region_end - region_start));
    
    /* Find last zero crossing where energy is close to target */
    for (int i = n_frames - 2; i > loop_start + window; i--) {
        if ((audio[i] >= 0 && audio[i + 1] < 0) ||
            (audio[i] < 0 && audio[i + 1] >= 0)) {
            /* Check energy at this point */
            float local_e = 0;
            int check_len = window;
            if (i + check_len > n_frames) check_len = n_frames - i;
            for (int j = i; j < i + check_len; j++) {
                local_e += audio[j] * audio[j];
            }
            local_e = sqrtf(local_e / check_len);
            
            /* Accept if within 50% of target */
            if (local_e > target_energy * 0.5f && local_e < target_energy * 2.0f) {
                loop_end = i;
                break;
            }
        }
    }
    
    lp.loop_start = loop_start;
    lp.loop_end = loop_end;
    lp.loop_length = loop_end - loop_start;
    
    /* Quality score: based on loop length and energy stability */
    if (lp.loop_length > 0) {
        float length_score = (float)lp.loop_length / n_frames;
        if (length_score > 0.5f) length_score = 0.5f; /* cap at 50% */
        lp.quality = length_score * 2.0f; /* 0-1 range */
    }
    
    free(energy);
    return lp;
}

/* ================================================================
 * LOUDNESS NORMALIZATION
 * ================================================================ */

/* Calculate RMS energy in dB */
float calc_rms_db(const float *audio, int n_frames) {
    if (n_frames == 0) return -100.0f;
    float sum = 0;
    for (int i = 0; i < n_frames; i++) {
        sum += audio[i] * audio[i];
    }
    float rms = sqrtf(sum / n_frames);
    return 20.0f * log10f(rms + 1e-10f);
}

/* Normalize audio to target RMS dB */
void normalize_rms(float *audio, int n_frames, float target_db) {
    float current_db = calc_rms_db(audio, n_frames);
    float gain_db = target_db - current_db;
    float gain = powf(10.0f, gain_db / 20.0f);
    
    for (int i = 0; i < n_frames; i++) {
        audio[i] *= gain;
    }
}

/* Simple LUFS approximation (ITU-R BS.1770 simplified)
 * Uses K-weighting approximation: high-shelf + high-pass */
float calc_lufs_approx(const float *audio, int n_frames, int sample_rate) {
    if (n_frames == 0) return -70.0f;
    
    /* High-shelf filter approximation: boost highs by 4dB above 1kHz */
    /* Simple 1-pole high-shelf */
    float alpha = expf(-2.0f * M_PI * 1000.0f / sample_rate);
    float shelf_gain = 4.0f; /* dB */
    
    float filtered[44100]; /* max 1 second */
    int len = n_frames < 44100 ? n_frames : 44100;
    
    float prev = 0;
    for (int i = 0; i < len; i++) {
        /* High-pass */
        float hp = alpha * (prev + audio[i] - (i > 0 ? audio[i-1] : 0));
        prev = hp;
        /* Apply shelf gain to high frequencies */
        filtered[i] = audio[i] + hp * (powf(10.0f, shelf_gain / 20.0f) - 1.0f);
    }
    
    /* Calculate loudness */
    float sum = 0;
    for (int i = 0; i < len; i++) {
        sum += filtered[i] * filtered[i];
    }
    float rms = sqrtf(sum / len);
    
    /* Convert to LUFS (approximate offset) */
    return 20.0f * log10f(rms + 1e-10f) - 0.691f;
}

/* Normalize to target LUFS */
void normalize_lufs(float *audio, int n_frames, int sample_rate, float target_lufs) {
    float current = calc_lufs_approx(audio, n_frames, sample_rate);
    float gain_db = target_lufs - current;
    float gain = powf(10.0f, gain_db / 20.0f);
    
    for (int i = 0; i < n_frames; i++) {
        audio[i] *= gain;
    }
}

/* ================================================================
 * CROSSFADE
 * ================================================================ */

/* Apply crossfade between two audio segments */
void apply_crossfade(float *out, const float *seg1, int len1,
                     const float *seg2, int len2,
                     int fade_samples) {
    if (fade_samples <= 0) return;
    if (fade_samples > len1) fade_samples = len1;
    if (fade_samples > len2) fade_samples = len2;
    
    /* Overlap region: end of seg1 + start of seg2 */
    int overlap_start = len1 - fade_samples;
    
    for (int i = 0; i < fade_samples; i++) {
        float t = (float)i / fade_samples;
        /* Equal-power crossfade */
        float gain1 = cosf(t * M_PI / 2.0f);
        float gain2 = sinf(t * M_PI / 2.0f);
        
        out[overlap_start + i] = seg1[overlap_start + i] * gain1 + seg2[i] * gain2;
    }
}

/* ================================================================
 * CLICK/POP REMOVAL
 * ================================================================ */

/* Remove clicks at sample boundaries by finding zero crossings */
int find_zero_crossing(const float *audio, int n_frames, int direction) {
    if (direction > 0) {
        /* Search forward */
        for (int i = 1; i < n_frames; i++) {
            if ((audio[i-1] >= 0 && audio[i] < 0) ||
                (audio[i-1] < 0 && audio[i] >= 0)) {
                return i;
            }
        }
    } else {
        /* Search backward */
        for (int i = n_frames - 2; i >= 0; i--) {
            if ((audio[i] >= 0 && audio[i+1] < 0) ||
                (audio[i] < 0 && audio[i+1] >= 0)) {
                return i;
            }
        }
    }
    return 0;
}

/* Trim audio to start/end at zero crossings (removes DC offset clicks) */
int trim_to_zero_crossing(float *audio, int n_frames) {
    int start = find_zero_crossing(audio, n_frames, 1);
    int end = find_zero_crossing(audio, n_frames, -1);
    
    if (end <= start) return n_frames;
    
    int new_len = end - start;
    if (start > 0) {
        memmove(audio, audio + start, new_len * sizeof(float));
    }
    
    return new_len;
}

/* Apply declicker: smooth out sudden amplitude changes */
void apply_declicker(float *audio, int n_frames, int window_size) {
    if (window_size < 2) window_size = 2;
    if (window_size > n_frames / 4) window_size = n_frames / 4;
    
    float prev_avg = 0;
    for (int i = 0; i < n_frames; i++) {
        int start = i - window_size / 2;
        int end = i + window_size / 2;
        if (start < 0) start = 0;
        if (end >= n_frames) end = n_frames - 1;
        
        float avg = 0;
        for (int j = start; j <= end; j++) {
            avg += fabsf(audio[j]);
        }
        avg /= (end - start + 1);
        
        /* If this sample is much louder than neighbors, attenuate */
        if (avg > 0 && fabsf(audio[i]) > avg * 3.0f) {
            audio[i] = audio[i] * (avg * 3.0f / fabsf(audio[i]));
        }
        
        prev_avg = avg;
    }
}

/* ================================================================
 * SENTENCE MIXER (Phoneme Concatenation)
 * ================================================================ */

#define MAX_PHONEMES 64

typedef struct {
    float *audio;
    int frames;
    char phoneme[16];
    float pitch_hz;
    float energy;
} phoneme_clip;

typedef struct {
    phoneme_clip clips[MAX_PHONEMES];
    int n_clips;
} phoneme_bank;

void phoneme_bank_init(phoneme_bank *bank) {
    memset(bank, 0, sizeof(*bank));
}

int phoneme_bank_add(phoneme_bank *bank, const float *audio, int frames,
                     const char *phoneme, float pitch, float energy) {
    if (bank->n_clips >= MAX_PHONEMES) return -1;
    int idx = bank->n_clips++;
    
    bank->clips[idx].audio = (float *)malloc(frames * sizeof(float));
    memcpy(bank->clips[idx].audio, audio, frames * sizeof(float));
    bank->clips[idx].frames = frames;
    strncpy(bank->clips[idx].phoneme, phoneme, 15);
    bank->clips[idx].pitch_hz = pitch;
    bank->clips[idx].energy = energy;
    
    return idx;
}

/* Find best matching phoneme clip */
int phoneme_bank_find(phoneme_bank *bank, const char *phoneme, float target_pitch) {
    int best = -1;
    float best_score = 999;
    
    for (int i = 0; i < bank->n_clips; i++) {
        if (strcmp(bank->clips[i].phoneme, phoneme) == 0) {
            float pitch_diff = fabsf(bank->clips[i].pitch_hz - target_pitch);
            float score = pitch_diff;
            if (score < best_score) {
                best_score = score;
                best = i;
            }
        }
    }
    
    return best;
}

/* Concatenate phonemes into a sentence */
int phoneme_speak(phoneme_bank *bank, const char **phonemes, int n_phonemes,
                  float *output, int max_output_frames, int sample_rate) {
    int output_pos = 0;
    
    for (int i = 0; i < n_phonemes && output_pos < max_output_frames; i++) {
        int idx = phoneme_bank_find(bank, phonemes[i], 200.0f);
        if (idx < 0) continue;
        
        phoneme_clip *clip = &bank->clips[idx];
        
        /* Copy phoneme audio */
        int copy_len = clip->frames;
        if (output_pos + copy_len > max_output_frames) {
            copy_len = max_output_frames - output_pos;
        }
        
        /* Apply crossfade with previous phoneme */
        int fade_len = sample_rate / 50; /* 20ms crossfade */
        if (i > 0 && output_pos > fade_len && fade_len < copy_len) {
            for (int j = 0; j < fade_len; j++) {
                float t = (float)j / fade_len;
                float g1 = cosf(t * M_PI / 2.0f);
                float g2 = sinf(t * M_PI / 2.0f);
                output[output_pos - fade_len + j] = 
                    output[output_pos - fade_len + j] * g1 + 
                    clip->audio[j] * g2;
            }
            memcpy(output + output_pos, clip->audio + fade_len, 
                   (copy_len - fade_len) * sizeof(float));
        } else {
            memcpy(output + output_pos, clip->audio, copy_len * sizeof(float));
        }
        
        output_pos += copy_len;
    }
    
    return output_pos;
}

void phoneme_bank_free(phoneme_bank *bank) {
    for (int i = 0; i < bank->n_clips; i++) {
        free(bank->clips[i].audio);
    }
    bank->n_clips = 0;
}
