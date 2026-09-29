#define MAX_VIDEO_CLIPS 32
/* wb_ytpmv_engine.c — YTPMV Production Engine (R124).
 *
 * The core engine that ties together:
 * - Sample management (multi-sample, pitch-matched)
 * - MIDI-driven pitch mapping
 * - Volume envelope generation
 * - Video segment timing calculation
 * - Timeline composition
 *
 * This is the engine behind the YTPMV production pipeline.
 * It generates the data that ffmpeg CLI tools consume.
 */

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "wbus/wbus_compositor.h"

#ifndef M_PI
#define M_PI 3.14159265358979
#endif

/* ================================================================
 * SAMPLE MANAGEMENT
 * ================================================================ */

#define MAX_SAMPLES 128
#define MAX_NOTES 16384

void wb_ytpmv_arr_init(wb_ytpmv_arrangement *arr) {
    if (!arr) return;
    memset(arr, 0, sizeof(*arr));
    arr->bpm = 120.0f;
}

void wb_ytpmv_bank_init(wb_ytpmv_bank *bank) {
    if (!bank) return;
    memset(bank, 0, sizeof(*bank));
    bank->sample_rate = 44100.0f;
}

int wb_ytpmv_bank_add_midi(wb_ytpmv_bank *bank, const char *name, float start,
                           float dur, int midi_note) {
    if (!bank || bank->n_samples >= MAX_SAMPLES) return -1;
    wb_ytpmv_sample *s = &bank->samples[bank->n_samples];
    strncpy(s->name, name, 511);
    s->name[511] = '\0';
    s->start_time = start;
    s->duration = dur;
    /* The library indexes by MIDI note; this bank stores Hz. Converting here
     * keeps the two conventions from being confused at every call site —
     * passing a note number as pitch_hz silently produced a sample filed
     * under the wrong note (a _midi40 file landed as note 61). */
    if (midi_note < 0) midi_note = 0;
    if (midi_note > 127) midi_note = 127;
    s->midi_note = midi_note;
    s->pitch_hz = 440.0f * powf(2.0f, (float)(midi_note - 69) / 12.0f);
    s->usable_range_semitones = 5.0f;
    s->audio_data = NULL;
    s->audio_frames = 0;
    bank->n_samples++;
    return bank->n_samples - 1;
}

int wb_ytpmv_bank_add(wb_ytpmv_bank *bank, const char *name, float start,
                       float dur, float pitch_hz) {
    if (!bank || bank->n_samples >= MAX_SAMPLES) return -1;
    /* Guard the conversion: log2f of a non-positive frequency is undefined,
     * and a bad pitch used to land as note 0 with no indication why. */
    if (!(pitch_hz > 0.0f)) pitch_hz = 440.0f;
    return wb_ytpmv_bank_add_midi(bank, name, start, dur,
                                  (int)(69.0f + 12.0f * log2f(pitch_hz / 440.0f) + 0.5f));
}


int wb_ytpmv_bank_select(wb_ytpmv_bank *bank, int target_midi, float *out_ratio) {
    if (!bank || bank->n_samples == 0) return -1;
    
    /* First pass: find closest sample WITH audio loaded, within ±5 semitones */
    int best = -1;
    float best_dist = 999.0f;
    for (int i = 0; i < bank->n_samples; i++) {
        if (!bank->samples[i].audio_data) continue;
        float dist = fabsf((float)(target_midi - bank->samples[i].midi_note));
        if (dist < best_dist && dist <= 5.0f) { best_dist = dist; best = i; }
    }
    
    /* Second pass: if nothing in range with audio, try any within range */
    if (best < 0) {
        for (int i = 0; i < bank->n_samples; i++) {
            float dist = fabsf((float)(target_midi - bank->samples[i].midi_note));
            if (dist < best_dist && dist <= 5.0f) { best_dist = dist; best = i; }
        }
    }
    
    /* Third pass: closest overall */
    if (best < 0) {
        for (int i = 0; i < bank->n_samples; i++) {
            float dist = fabsf((float)(target_midi - bank->samples[i].midi_note));
            if (dist < best_dist) { best_dist = dist; best = i; }
        }
    }
    
    if (best >= 0 && out_ratio) {
        float target_freq = 440.0f * powf(2.0f, (target_midi - 69) / 12.0f);
        *out_ratio = target_freq / bank->samples[best].pitch_hz;
    }
    return best;
}

/* Detect dominant pitch via normalized autocorrelation.
 * Returns Hz or 0 if unvoiced/noise. */
static float detect_pitch_autocorr(float *audio, int n_frames, int sr) {
    if (!audio || n_frames < 512) return 0;
    /* Analyze middle section (most stable) */
    int len = n_frames;
    if (len > 4096) len = 4096;
    int start = (n_frames - len) / 2;
    float *buf = &audio[start];
    int min_lag = sr / 800, max_lag = sr / 60;
    if (max_lag > len/2) max_lag = len/2;
    float best_corr = 0; int best_lag = 0;
    for (int lag = min_lag; lag <= max_lag; lag++) {
        float corr=0, n1=0, n2=0;
        for (int i = 0; i < len - lag; i++) {
            corr += buf[i]*buf[i+lag]; n1 += buf[i]*buf[i]; n2 += buf[i+lag]*buf[i+lag];
        }
        float norm = sqrtf(n1*n2);
        if (norm > 0) { corr /= norm; if (corr > best_corr) { best_corr = corr; best_lag = lag; } }
    }
    if (best_corr > 0.4f && best_lag > 0)
        return (float)sr / best_lag;
    return 0;
}

/* Load audio data for a sample from disk (WAV or OGG via ffmpeg conversion) */
/* Auto-detects pitch using autocorrelation so pitch_ratio is meaningful */
int wb_ytpmv_bank_load_sample(wb_ytpmv_bank *bank, int idx, const char *ffmpeg_path) {
    if (!bank || idx < 0 || idx >= bank->n_samples) return -1;
    wb_ytpmv_sample *s = &bank->samples[idx];
    
    /* Free existing audio data */
    if (s->audio_data) { free(s->audio_data); s->audio_data = NULL; s->audio_frames = 0; }
    
    /* Check if name is a WAV file */
    const char *ext = strrchr(s->name, '.');
    char wav_path[512];
    
    if (ext && strcmp(ext, ".wav") == 0) {
        strncpy(wav_path, s->name, 511);
    } else {
        /* Convert OGG to WAV using ffmpeg */
        snprintf(wav_path, sizeof(wav_path), "/tmp/ytpmv_bank_%d.wav", idx);
        char cmd[2048];
        snprintf(cmd, sizeof(cmd),
            "%s -y -i \"%s\" -ar 44100 -ac 1 -c:a pcm_s16le \"%s\" 2>/dev/null",
            ffmpeg_path, s->name, wav_path);
        int sysret = system(cmd);
        if (sysret != 0) return -1;
    }
    
    /* Read WAV file */
    FILE *f = fopen(wav_path, "rb");
    if (!f) return -1;
    
    char hdr[44];
    if (fread(hdr, 1, 44, f) != 44) { fclose(f); return -1; }
    if (memcmp(hdr, "RIFF", 4) != 0) { fclose(f); return -1; }
    
    /* Find data chunk (skip LIST, etc.) */
    int data_size = 0, offset = 36;
    while (1) {
        fseek(f, offset, SEEK_SET);
        char chunk_hdr[8];
        if (fread(chunk_hdr, 1, 8, f) != 8) break;
        int chunk_size = *(int*)(chunk_hdr + 4);
        if (memcmp(chunk_hdr, "data", 4) == 0) { data_size = chunk_size; offset += 8; break; }
        offset += 8 + chunk_size + (chunk_size & 1);
        if (offset > 1024) break;
    }
    if (data_size <= 0) { fclose(f); return -1; }
    
    fseek(f, offset, SEEK_SET);
    int16_t *raw = malloc(data_size);
    if (!raw) { fclose(f); return -1; }
    int n_read = fread(raw, 1, data_size, f);
    fclose(f);
    
    int n_frames = n_read / 2;
    s->audio_data = calloc(n_frames, sizeof(float));
    s->audio_frames = n_frames;
    for (int i = 0; i < n_frames; i++) {
        s->audio_data[i] = (float)raw[i] / 32768.0f;
    }
    free(raw);
    
    /* Auto-detect pitch if not set or unrealistic */
    if (s->pitch_hz < 60.0f || s->pitch_hz > 2000.0f) {
        float detected = detect_pitch_autocorr(s->audio_data, n_frames, 44100);
        if (detected > 0) {
            s->pitch_hz = detected;
            s->midi_note = (int)roundf(69 + 12 * log2f(detected / 440.0f));
        }
    }
    
    return 0;
}


void wb_ytpmv_engine_init(wb_ytpmv_engine *proj) {
    if (!proj) return;
    memset(proj, 0, sizeof(*proj));
    proj->sample_rate = 44100.0f;
    proj->audio_channels = 1;
    proj->video_width = 854.0f;
    proj->video_height = 480.0f;
    proj->video_fps = 24.0f;
    proj->min_clip_duration = 0.05f;
    proj->fade_duration = 0.015f;
    proj->max_pitch_shift = 5.0f;
    wb_ytpmv_arr_init(&proj->arrangement);
    wb_ytpmv_bank_init(&proj->sample_bank);
}

/* Process MIDI notes: assign samples, compute pitch ratios, debounce, legato */
void wb_ytpmv_engine_process(wb_ytpmv_engine *proj) {
    if (!proj) return;
    
    wb_ytpmv_arrangement *arr = &proj->arrangement;
    wb_ytpmv_bank *bank = &proj->sample_bank;
    
    float last_trigger[128];
    for (int p = 0; p < 128; p++) last_trigger[p] = -1.0f;
    float debounce_time = 0.05f;
    
    for (int i = 0; i < arr->n_notes; i++) {
        wb_ytpmv_note *note = &arr->notes[i];
        
        /* Debounce: skip if same pitch triggered too recently */
        int pitch = note->midi_note;
        if (pitch >= 0 && pitch < 128) {
            if (last_trigger[pitch] >= 0) {
                float elapsed = note->start_time - last_trigger[pitch];
                if (elapsed < debounce_time) {
                    note->sample_index = -1;
                    continue;
                }
            }
            last_trigger[pitch] = note->start_time;
        }
        
        /* Select best sample */
        float ratio = 1.0f;
        int sample_idx = wb_ytpmv_bank_select(bank, note->midi_note, &ratio);
        note->sample_index = sample_idx;
        note->pitch_ratio = ratio;
        
        /* Legato: extend note duration to overlap with next note */
        /* This creates a continuous vocal line instead of staccato */
        float note_dur = note->duration;
        if (i + 1 < arr->n_notes) {
            float gap = arr->notes[i + 1].start_time - note->start_time;
            if (gap > 0.01f && gap < 0.5f) {
                note_dur = gap; /* extend to fill the gap */
            }
        }
        if (note_dur < proj->min_clip_duration)
            note_dur = proj->min_clip_duration;
        if (note_dur > 0.8f)
            note_dur = 0.8f; /* cap to avoid over-sustaining */
        
        note->duration = note_dur;
        
        /* Cycle through video clips */
        note->video_clip_index = i % MAX_VIDEO_CLIPS;
        
        /* Video speed = source_duration / note_duration */
        float src_dur = 0.4f;
        note->video_speed = src_dur / note_dur;
        
        /* Clamp speed */
        if (note->video_speed > 4.0f) note->video_speed = 4.0f;
        if (note->video_speed < 0.25f) note->video_speed = 0.25f;
    }
}

/* Calculate total output duration */
float wb_ytpmv_engine_duration(wb_ytpmv_engine *proj) {
    if (!proj) return 0;
    
    float total = 0;
    for (int i = 0; i < proj->arrangement.n_notes; i++) {
        wb_ytpmv_note *note = &proj->arrangement.notes[i];
        float end = note->start_time + note->duration;
        if (end > total) total = end;
    }
    proj->arrangement.total_duration = total;
    return total;
}

/* Render audio: mix all notes into the engine's audio buffer.
 * Call wb_ytpmv_engine_process() first to assign samples.
 * Call wb_ytpmv_bank_load_sample() for each sample before rendering.
 * After this, engine.audio_buffer contains the mixed audio.
 * engine.audio_frames contains the total frame count. */
void wb_ytpmv_engine_render(wb_ytpmv_engine *proj) {
    if (!proj) return;
    
    float duration = wb_ytpmv_engine_duration(proj);
    int total_frames = (int)(duration * proj->sample_rate);
    if (total_frames <= 0) return;
    
    /* Free old buffer if any */
    if (proj->audio_buffer) {
        free(proj->audio_buffer);
        proj->audio_buffer = NULL;
    }
    
    /* Allocate output buffer */
    proj->audio_buffer = calloc(total_frames, sizeof(float) * proj->audio_channels);
    proj->audio_frames = total_frames;
    
    float *buf = proj->audio_buffer;
    int ch = proj->audio_channels;
    
    /* Mix each note (skip debounced notes with sample_index == -1) */
    for (int i = 0; i < proj->arrangement.n_notes; i++) {
        wb_ytpmv_note *note = &proj->arrangement.notes[i];
        if (note->sample_index < 0) continue;
        
        int sample_idx = note->sample_index;
        if (sample_idx >= proj->sample_bank.n_samples) continue;
        
        wb_ytpmv_sample *sample = &proj->sample_bank.samples[sample_idx];
        
        /* Calculate note timing */
        int start_frame = (int)(note->start_time * proj->sample_rate);
        int note_frames = (int)(note->duration * proj->sample_rate);
        if (note_frames < 1) note_frames = 1;
        if (start_frame >= total_frames) continue;
        if (start_frame + note_frames > total_frames)
            note_frames = total_frames - start_frame;
        
        float vel_gain = (float)note->velocity / 127.0f;
        if (vel_gain < 0.1f) vel_gain = 0.5f;
        
        int fade_frames = (int)(proj->fade_duration * proj->sample_rate);
        if (fade_frames < 1) fade_frames = 1;
        
        if (sample->audio_data && sample->audio_frames > 0) {
            /* Play real sample audio with resampling for pitch shift */
            float ratio = note->pitch_ratio;
            int sample_len = sample->audio_frames;
            
            for (int j = 0; j < note_frames; j++) {
                /* Resample with linear interpolation for pitch shift */
                float src_pos = j * ratio;
                int src_idx = (int)src_pos;
                float frac = src_pos - src_idx;
                
                if (src_idx >= sample_len) break;
                
                float sample_val = 0;
                if (src_idx + 1 < sample_len) {
                    sample_val = sample->audio_data[src_idx] * (1.0f - frac) + sample->audio_data[src_idx + 1] * frac;
                } else {
                    sample_val = sample->audio_data[src_idx];
                }
                
                /* Apply fade envelope */
                float env = 1.0f;
                if (j < fade_frames) env = (float)j / fade_frames;
                else if (j > note_frames - fade_frames) env = (float)(note_frames - j) / fade_frames;
                
                sample_val *= vel_gain * env;
                
                /* Mix into buffer */
                for (int c = 0; c < ch; c++) {
                    buf[(start_frame + j) * ch + c] += sample_val;
                }
            }
        } else {
            /* Fallback: generate sine tone if no audio data loaded */
            float target_freq = 440.0f * powf(2.0f, (note->midi_note - 69) / 12.0f);
            
            for (int j = 0; j < note_frames; j++) {
                float t = (float)(start_frame + j) / proj->sample_rate;
                float sample_val = sinf(2.0f * M_PI * target_freq * t) * vel_gain;
                
                float env = 1.0f;
                if (j < fade_frames) env = (float)j / fade_frames;
                else if (j > note_frames - fade_frames) env = (float)(note_frames - j) / fade_frames;
                
                for (int c = 0; c < ch; c++) {
                    buf[(start_frame + j) * ch + c] += sample_val * env;
                }
            }
        }
    }
    
    /* Normalize to prevent clipping */
    float peak = 0.0001f;
    for (int i = 0; i < total_frames * ch; i++) {
        float a = fabsf(buf[i]);
        if (a > peak) peak = a;
    }
    if (peak > 0) {
        float scale = 0.7f / peak;
        for (int i = 0; i < total_frames * ch; i++) buf[i] *= scale;
    }
}

/* Write rendered audio to WAV file */
int wb_ytpmv_engine_write_wav(wb_ytpmv_engine *proj, const char *path) {
    if (!proj || !proj->audio_buffer || proj->audio_frames <= 0) return -1;
    
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    
    int data_size = proj->audio_frames * proj->audio_channels * 2;
    int file_size = 36 + data_size;
    
    fwrite("RIFF", 1, 4, f);
    int32_t v = file_size; fwrite(&v, 4, 1, f);
    fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f);
    v = 16; fwrite(&v, 4, 1, f);
    int16_t w = 1; fwrite(&w, 2, 1, f);
    w = (int16_t)proj->audio_channels; fwrite(&w, 2, 1, f);
    v = (int32_t)proj->sample_rate; fwrite(&v, 4, 1, f);
    v = (int32_t)(proj->sample_rate * proj->audio_channels * 2); fwrite(&v, 4, 1, f);
    w = (int16_t)(proj->audio_channels * 2); fwrite(&w, 2, 1, f);
    w = 16; fwrite(&w, 2, 1, f);
    fwrite("data", 1, 4, f);
    v = data_size; fwrite(&v, 4, 1, f);
    
    for (int i = 0; i < proj->audio_frames * proj->audio_channels; i++) {
        float sample = proj->audio_buffer[i];
        if (sample > 1.0f) sample = 1.0f;
        if (sample < -1.0f) sample = -1.0f;
        int16_t s = (int16_t)(sample * 32767.0f);
        fwrite(&s, 2, 1, f);
    }
    
    fclose(f);
    return 0;
}

/* Render complete MP4: audio + video compositing.
 * This is the main entry point for YTPMV production.
 * Steps: render audio → write WAV → composite video → output MP4.
 * video_overlay_path: optional background video (NULL = solid color bg)
 * Returns 0 on success. */
int wb_ytpmv_engine_render_mp4(wb_ytpmv_engine *proj, const char *output_path,
                                const char *ffmpeg_path, const char *video_overlay_path) {
    if (!proj || !output_path || !ffmpeg_path) return -1;
    
    /* Step 1: Render audio */
    wb_ytpmv_engine_render(proj);
    if (!proj->audio_buffer || proj->audio_frames <= 0) return -1;
    
    /* Step 2: Write WAV */
    const char *wav_path = "/tmp/ytpmv_engine_render.wav";
    if (wb_ytpmv_engine_write_wav(proj, wav_path) != 0) return -1;
    
    /* Step 3: Composite video + audio into MP4 */
    float duration = wb_ytpmv_engine_duration(proj);
    
    char cmd[8192];
    if (video_overlay_path) {
        /* Use a looping video background */
        snprintf(cmd, sizeof(cmd),
            "%s -y "
            "-stream_loop 100 -i \"%s\" "
            "-i \"%s\" "
            "-filter_complex \""
            "[0:v]scale=%.0f:%.0f,setsar=1,fps=%.0f[bg]; "
            "[1:a]loudnorm=I=-14:TP=-1:LRA=11[audio]; "
            "[bg][audio]concat=n=1:v=1:a=1[outv][outa]\" "
            "-map \"[outv]\" -map \"[outa]\" "
            "-c:v libx264 -preset fast -crf 23 -pix_fmt yuv420p "
            "-c:a aac -b:a 128k "
            "-shortest \"%s\"",
            ffmpeg_path,
            video_overlay_path, wav_path,
            proj->video_width, proj->video_height, proj->video_fps,
            output_path);
    } else {
        /* Use a solid color background */
        snprintf(cmd, sizeof(cmd),
            "%s -y "
            "-f lavfi -i \"color=c=0x101030:s=%.0fx%.0f:r=%.0f:d=%.1f\" "
            "-i \"%s\" "
            "-filter_complex \""
            "[1:a]loudnorm=I=-14:TP=-1:LRA=11[audio]; "
            "[0:v][audio]concat=n=1:v=1:a=1[outv][outa]\" "
            "-map \"[outv]\" -map \"[outa]\" "
            "-c:v libx264 -preset fast -crf 23 -pix_fmt yuv420p "
            "-c:a aac -b:a 128k "
            "-shortest \"%s\"",
            ffmpeg_path,
            proj->video_width, proj->video_height, proj->video_fps, duration + 1.0f,
            wav_path, output_path);
    }
    
    int ret = system(cmd);
    return ret == 0 ? 0 : -1;
}

/* Generate volume envelope for a note */
void wb_ytpmv_generate_envelope(float *buffer, int n_frames, float sample_rate,
                                  float fade_dur) {
    if (!buffer || n_frames <= 0) return;
    
    int fade_frames = (int)(fade_dur * sample_rate);
    if (fade_frames < 1) fade_frames = 1;
    if (fade_frames > n_frames / 2) fade_frames = n_frames / 2;
    
    for (int i = 0; i < n_frames; i++) {
        float env = 1.0f;
        if (i < fade_frames) {
            env = (float)i / fade_frames; /* Fade in */
        } else if (i > n_frames - fade_frames) {
            env = (float)(n_frames - i) / fade_frames; /* Fade out */
        }
        buffer[i] *= env;
    }
}

/* Pick a clean vowel segment from audio using energy + autocorrelation pitch.
 * Uses autocorrelation (NOT ZCR) for verifiable pitch detection.
 * ZCR is wrong for pitch — it measures noisiness, not fundamental frequency. */

int wb_ytpmv_find_vowels(const float *audio, int n_frames, int n_channels,
                           float sample_rate, wb_ytpmv_vowel_segment *segments,
                           int max_segments) {
    if (!audio || !segments || n_frames <= 0) return 0;

    int window_ms = 40;  /* 40ms windows for reliable pitch detection */
    int window_size = (int)(sample_rate * window_ms / 1000.0f);
    if (window_size < 256) window_size = 256;
    int hop = window_size / 2;

    typedef struct {
        float time;
        float energy;
        float pitch_hz;
        float confidence;
    } candidate_t;

    candidate_t *candidates = (candidate_t *)calloc(n_frames / hop, sizeof(candidate_t));
    int n_candidates = 0;

    for (int i = 0; i < n_frames - window_size; i += hop) {
        /* Mix to mono */
        float mono[window_size];
        for (int j = 0; j < window_size; j++) {
            float s = 0;
            for (int c = 0; c < n_channels; c++)
                s += audio[(i + j) * n_channels + c];
            mono[j] = s / n_channels;
        }

        /* Calculate energy */
        double energy = 0;
        for (int j = 0; j < window_size; j++) energy += mono[j] * mono[j];
        energy /= window_size;

        if (energy < 0.0001f) continue;  /* skip silence */

        /* Autocorrelation pitch detection */
        int min_lag = (int)(sample_rate / 800.0f);  /* 800 Hz max */
        int max_lag = (int)(sample_rate / 80.0f);   /* 80 Hz min */
        if (max_lag > window_size / 2) max_lag = window_size / 2;

        int best_lag = 0;
        float best_corr = 0;

        for (int lag = min_lag; lag < max_lag; lag++) {
            float corr = 0;
            float norm = 0;
            for (int j = 0; j < window_size - lag; j++) {
                corr += mono[j] * mono[j + lag];
                norm += mono[j] * mono[j];
            }
            if (norm > 0) corr /= norm;

            if (corr > best_corr) {
                best_corr = corr;
                best_lag = lag;
            }
        }

        /* Only accept if correlation is strong enough (clear pitch) */
        if (best_corr > 0.3f && best_lag > 0) {
            float pitch = sample_rate / best_lag;

            candidates[n_candidates].time = (float)i / sample_rate;
            candidates[n_candidates].energy = (float)energy;
            candidates[n_candidates].pitch_hz = pitch;
            candidates[n_candidates].confidence = best_corr;
            n_candidates++;
        }
    }

    /* Merge adjacent candidates into segments */
    int n_segments = 0;
    int i = 0;
    while (i < n_candidates && n_segments < max_segments) {
        float start = candidates[i].time;
        float end = start + window_ms / 1000.0f;
        double total_pitch = candidates[i].pitch_hz * candidates[i].confidence;
        double total_energy = candidates[i].energy * candidates[i].confidence;
        double total_conf = candidates[i].confidence;
        int count = 1;

        int j = i + 1;
        while (j < n_candidates && candidates[j].time - end < 0.05f) {
            end = candidates[j].time + window_ms / 1000.0f;
            total_pitch += candidates[j].pitch_hz * candidates[j].confidence;
            total_energy += candidates[j].energy * candidates[j].confidence;
            total_conf += candidates[j].confidence;
            count++;
            j++;
        }

        float dur = end - start;
        if (dur > 0.05f) {
            float avg_pitch = (float)(total_pitch / total_conf);
            float avg_energy = (float)(total_energy / total_conf);
            int midi = (int)(69.0f + 12.0f * log2f(avg_pitch / 440.0f) + 0.5f);

            segments[n_segments].start_time = start;
            segments[n_segments].duration = dur;
            segments[n_segments].pitch_hz = avg_pitch;
            segments[n_segments].midi_note = midi;

            /* Quality: weighted by confidence and energy */
            float conf_norm = fminf((float)total_conf / count / 0.5f, 1.0f);
            float energy_norm = fminf(avg_energy / 0.01f, 1.0f);
            segments[n_segments].quality = conf_norm * energy_norm;

            n_segments++;
        }

        i = j;
    }

    free(candidates);
    return n_segments;
}

/* Select best N samples covering different pitch ranges.
 * Picks samples at regular intervals across the full MIDI range
 * for proper chromatic instrument coverage. */
int wb_ytpmv_select_samples(wb_ytpmv_vowel_segment *segments, int n_segments,
                              wb_ytpmv_sample *samples, int n_samples) {
    if (!segments || !samples || n_segments == 0 || n_samples == 0) return 0;

    /* Sort by pitch */
    for (int i = 0; i < n_segments - 1; i++) {
        for (int j = i + 1; j < n_segments; j++) {
            if (segments[j].pitch_hz < segments[i].pitch_hz) {
                wb_ytpmv_vowel_segment tmp = segments[i];
                segments[i] = segments[j];
                segments[j] = tmp;
            }
        }
    }

    /* Find MIDI range */
    int min_midi = segments[0].midi_note;
    int max_midi = segments[n_segments - 1].midi_note;
    if (max_midi <= min_midi) max_midi = min_midi + 12;

    /* Pick samples at regular intervals */
    int count = 0;
    int range = max_midi - min_midi;
    int step = range / (n_samples - 1);
    if (step < 1) step = 1;

    for (int target = min_midi; target <= max_midi && count < n_samples; target += step) {
        /* Find best quality segment near this MIDI note */
        float best_quality = 0;
        int best_idx = -1;
        for (int i = 0; i < n_segments; i++) {
            int dist = abs(segments[i].midi_note - target);
            if (dist <= 2 && segments[i].quality > best_quality) {
                best_quality = segments[i].quality;
                best_idx = i;
            }
        }

        if (best_idx >= 0) {
            samples[count].start_time = segments[best_idx].start_time;
            samples[count].duration = segments[best_idx].duration;
            samples[count].pitch_hz = segments[best_idx].pitch_hz;
            samples[count].midi_note = segments[best_idx].midi_note;
            samples[count].usable_range_semitones = 5.0f;
            snprintf(samples[count].name, 511, "note_%d", segments[best_idx].midi_note);
            count++;
        }
    }

    return count;
}
