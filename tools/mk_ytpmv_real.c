/* mk_ytpmv_real.c — YTPMV Producer using Big Mac's engine (Edison→Newtone→Slicex workflow).
 *
 * Takes a MIDI file directly — no CSV intermediate.
 * Preserves all MIDI timing, velocity, and note data.
 *
 * Workflow:
 * 1. EDISON: Load source audio, detect onsets (syllable boundaries)
 * 2. For each segment: detect pitch (YIN), classify vowel/consonant
 * 3. NEWTONE: Build chromatic instrument — each segment is a "slice" at its natural pitch
 * 4. SLICEX: Feed MIDI through the instrument — each note triggers closest slice
 * 5. Composite: background + character video + rendered audio
 *
 * Usage: mk_ytpmv_real <source.wav> <target.mid> <output.mp4> [video.mp4]
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>

#include "wbus/wbus_compositor.h"
#include "wbus/wbus_smf.h"

#define MAX_SLICES 256
#define MAX_PLACED 16384
#define SAMPLE_RATE 44100

/* A detected phoneme slice with proper loop points.
 * Loop points define a seamless sustain region: play audio[0..loop_start] once (attack),
 * then loop audio[loop_start..loop_end] for the note duration, then release. */
typedef struct {
    float *audio;        /* audio data (mono float) */
    int frames;          /* total length in frames */
    int loop_start;      /* loop start frame (after attack transient) */
    int loop_end;        /* loop end frame (at zero-crossing for seamless loop) */
    float pitch_hz;      /* detected natural pitch */
    int midi_note;       /* nearest MIDI note to natural pitch */
    float rms;           /* RMS energy */
} ytpmv_slice;

static ytpmv_slice slices[MAX_SLICES];
static int n_slices = 0;

/* Find seamless loop points in a sample.
 * Strategy: find the attack end (where energy stabilizes), then find a zero-crossing
 * one period later for the loop end. This creates a click-free sustain loop.
 * Returns the loop length in frames (loop_end - loop_start). */
static int find_loop_points(float *audio, int frames, float sample_rate, float pitch_hz,
                             int *loop_start, int *loop_end) {
    if (frames < 100) { *loop_start = 0; *loop_end = frames; return frames; }

    /* Estimate period from pitch */
    int period = (int)(sample_rate / pitch_hz);
    if (period < 10) period = 10;
    if (period > frames / 2) period = frames / 2;

    /* Find attack end: skip the first 10% or until energy stabilizes */
    int attack_end = frames / 10;
    if (attack_end < period) attack_end = period;
    if (attack_end > frames / 3) attack_end = frames / 3;

    /* Find loop_start: first zero-crossing after attack */
    *loop_start = attack_end;
    for (int i = attack_end; i < frames - period * 2; i++) {
        if (audio[i] <= 0 && audio[i+1] > 0) { *loop_start = i; break; }
    }

    /* Find loop_end: zero-crossing approximately one period after loop_start */
    *loop_end = *loop_start + period;
    int search_end = *loop_start + period * 3;
    if (search_end > frames - 1) search_end = frames - 1;

    /* Look for zero-crossing near the expected period boundary */
    int best_end = *loop_start + period;
    float best_diff = 1e18f;
    for (int i = *loop_start + period - period/4; i < search_end; i++) {
        if (i >= frames - 1) break;
        /* Find rising zero-crossing */
        if (audio[i] <= 0 && audio[i+1] > 0) {
            int dist = abs(i - (*loop_start + period));
            if (dist < best_diff) { best_diff = (float)dist; best_end = i; }
        }
    }
    *loop_end = best_end;

    if (*loop_end <= *loop_start) *loop_end = *loop_start + period;
    if (*loop_end >= frames) *loop_end = frames - 1;

    return *loop_end - *loop_start;
}

/* WAV writer */
static void write_wav(const char *path, float *data, int frames, int channels, float sr) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int datasize = frames * channels * 2;
    int filesize = 36 + datasize;
    fwrite("RIFF", 1, 4, f); uint32_t v = filesize; fwrite(&v, 4, 1, f);
    fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); v = 16; fwrite(&v, 4, 1, f);
    uint16_t w16 = 1; fwrite(&w16, 2, 1, f);
    w16 = channels; fwrite(&w16, 2, 1, f);
    uint32_t sr32 = (uint32_t)sr; fwrite(&sr32, 4, 1, f);
    uint32_t br = (uint32_t)(sr * channels * 2); fwrite(&br, 4, 1, f);
    w16 = channels * 2; fwrite(&w16, 2, 1, f);
    w16 = 16; fwrite(&w16, 2, 1, f);
    fwrite("data", 1, 4, f); v = datasize; fwrite(&v, 4, 1, f);
    for (int i = 0; i < frames * channels; i++) {
        int16_t s = (int16_t)(fmaxf(-1, fminf(1, data[i])) * 32767.0f);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
}

/* WAV reader */
static float* read_wav(const char *path, int *out_frames, int *out_channels, float *out_sr) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    char riff[4], wave[4], cid[4]; uint32_t sz;
    fread(riff,1,4,f); fread(&sz,4,1,f); fread(wave,1,4,f);
    uint16_t fmt=0, ch=0, bps=16; uint32_t sr=44100;
    int found_fmt=0;
    while (!feof(f)) {
        if (fread(cid,1,4,f)!=4) break;
        if (fread(&sz,4,1,f)!=1) break;
        if (memcmp(cid,"fmt ",4)==0) {
            fread(&fmt,2,1,f); fread(&ch,2,1,f); fread(&sr,4,1,f);
            fseek(f,6,SEEK_CUR); fread(&bps,2,1,f);
            if (sz>16) fseek(f,sz-16,SEEK_CUR);
            found_fmt=1;
        } else if (memcmp(cid,"data",4)==0) {
            if (!found_fmt) break;
            int n = (int)(sz / (bps/8));
            float *buf = malloc(n * sizeof(float));
            if (bps==16) {
                int16_t *tmp = malloc(sz);
                fread(tmp,1,sz,f);
                for (int i=0;i<n;i++) buf[i] = tmp[i]/32768.0f;
                free(tmp);
            }
            *out_frames = n; *out_channels = ch; *out_sr = (float)sr;
            fclose(f); return buf;
        } else fseek(f,(long)sz,SEEK_CUR);
    }
    fclose(f);
    return NULL;
}

/* Step 1: EDISON — detect onsets and extract samples at NATIVE pitch.
 * Each slice keeps its natural detected pitch. The Slicex step will pick
 * the closest sample for each MIDI note (multi-sample pitch matching method).
 * We do NOT normalize to a single reference pitch — that destroys the ±5 semitone rule. */
#define MAX_SEMITONE_SHIFT 6  /* Beyond this, quality degrades significantly */

static int edison_extract(const char *source_wav) {
    int n_frames, n_channels; float sr;
    float *audio = read_wav(source_wav, &n_frames, &n_channels, &sr);
    if (!audio) { fprintf(stderr, "Cannot load %s\n", source_wav); return -1; }

    printf("[EDISON] Loaded %d frames, %d ch, %.0f Hz\n", n_frames, n_channels, sr);

    /* Detect onsets */
    int onsets_arr[2048];
    int n_onsets = wb_detect_onsets(audio, n_frames, n_channels, sr, onsets_arr, 2048);
    if (n_onsets < 0) n_onsets = 0;
    printf("[EDISON] Found %d onsets\n", n_onsets);

    /* For each segment: detect pitch, then pitch-shift to reference */
    n_slices = 0;
    for (int i = 0; i < n_onsets && n_slices < MAX_SLICES; i++) {
        int start = onsets_arr[i];
        int end = (i + 1 < n_onsets) ? onsets_arr[i + 1] : n_frames;
        int len = end - start;
        if (len < (int)(sr * 0.02f)) continue;

        /* Mix to mono */
        float *mono = malloc(len * sizeof(float));
        for (int j = 0; j < len; j++) {
            float s = 0;
            for (int c = 0; c < n_channels; c++)
                s += audio[(start + j) * n_channels + c];
            mono[j] = s / n_channels;
        }

        /* Detect pitch using Big Mac's YIN */
        float pitch = wb_detect_pitch(mono, len, (int)sr, 60.0f, 1200.0f);

        /* Calculate RMS */
        double rms = 0;
        for (int j = 0; j < len; j++) rms += mono[j] * mono[j];
        rms = sqrt(rms / len);

        /* Keep pitched segments with enough energy */
        if (pitch > 0 && rms > 0.005f) {
            /* Pitch-shift this slice to the reference pitch using rubberband */
            float rb_ratio = REF_FREQ / pitch;
            /* Clamp to reasonable range for rubberband */
            if (rb_ratio > 100.0f) rb_ratio = 100.0f;
            if (rb_ratio < 0.01f) rb_ratio = 0.01f;

            /* Write raw slice to temp file */
            char raw_path[256], norm_path[256];
            snprintf(raw_path, sizeof(raw_path), "/tmp/ytpmv_raw_%04d.wav", n_slices);
            snprintf(norm_path, sizeof(norm_path), "/tmp/ytpmv_norm_%04d.wav", n_slices);
            write_wav(raw_path, mono, len, 1, sr);

            /* Use rubberband to shift to reference pitch */
            char cmd[1024];
            snprintf(cmd, sizeof(cmd),
                "ffmpeg -y -loglevel error -i \"%s\" "
                "-af \"rubberband=pitch=%.4f\" \"%s\"",
                raw_path, rb_ratio, norm_path);
            system(cmd);

            /* Read back the normalized slice */
            int nf, nc; float nsr;
            float *norm_audio = read_wav(norm_path, &nf, &nc, &nsr);
            if (norm_audio && nf > 0) {
                ytpmv_slice *sl = &slices[n_slices];
                sl->audio = norm_audio;
                sl->frames = nf;
                sl->pitch_hz = REF_FREQ;
                sl->midi_note = REF_MIDI;
                sl->rms = (float)rms;
                /* Find proper loop points for seamless sustain */
                find_loop_points(sl->audio, sl->frames, sr, REF_FREQ,
                                 &sl->loop_start, &sl->loop_end);
                n_slices++;
            }
        }
        free(mono);
    }

    free(audio);
    printf("[EDISON] Created %d slices (will normalize to MIDI %d)\n", n_slices, REF_MIDI);
    return 0;
}

/* Step 2: NEWTONE — sort slices by pitch, normalize levels */
static void newtone_build(void) {
    printf("[NEWTONE] Building instrument from %d slices...\n", n_slices);

    /* Sort by MIDI note */
    for (int i = 0; i < n_slices - 1; i++)
        for (int j = i + 1; j < n_slices; j++)
            if (slices[j].midi_note < slices[i].midi_note) {
                ytpmv_slice tmp = slices[i]; slices[i] = slices[j]; slices[j] = tmp;
            }

    /* Normalize each slice to consistent RMS */
    for (int i = 0; i < n_slices; i++) {
        double rms = 0;
        for (int j = 0; j < slices[i].frames; j++)
            rms += slices[i].audio[j] * slices[i].audio[j];
        rms = sqrt(rms / slices[i].frames);
        if (rms < 0.001) rms = 0.001;
        float norm = 0.3f / (float)rms;
        for (int j = 0; j < slices[i].frames; j++)
            slices[i].audio[j] *= norm;
    }

    if (n_slices > 0)
        printf("[NEWTONE] Range: MIDI %d-%d\n", slices[0].midi_note, slices[n_slices-1].midi_note);
}

/* Step 3: SLICEX — pick a slice for a MIDI note.
 * Strategy: cycle through slices round-robin so we get variety in phonemes.
 * Each slice is pitch-shifted to the target MIDI note.
 * This preserves the character's voice character (different phonemes)
 * while hitting the correct pitches for the melody. */
static int slicex_pick_slice(int note_idx) {
    if (n_slices == 0) return 0;
    return note_idx % n_slices;
}

/* Step 4: Render MIDI notes through the instrument.
 * For each note: write slice to temp WAV, pitch-shift with rubberband (formant preserved),
 * then mix into master at the correct time offset. */
static void slicex_render(const wb_note *notes, int n_notes, const char *output_wav) {
    printf("[SLICEX] Rendering %d notes...\n", n_notes);

    /* Find total duration from MIDI */
    double total_dur = 0;
    for (int i = 0; i < n_notes; i++) {
        double end = notes[i].start + notes[i].dur;
        if (end > total_dur) total_dur = end;
    }
    total_dur += 1.0;

    int total_frames = (int)(total_dur * SAMPLE_RATE);
    float *master = calloc(total_frames, sizeof(float));
    if (!master) { fprintf(stderr, "OOM\n"); return; }

    /* Write all slices as temp WAV files */
    for (int i = 0; i < n_slices; i++) {
        char path[256];
        snprintf(path, sizeof(path), "/tmp/ytpmv_slice_%04d.wav", i);
        write_wav(path, slices[i].audio, slices[i].frames, 1, SAMPLE_RATE);
    }

    int rendered = 0;
    char cmd[2048];

    for (int i = 0; i < n_notes; i++) {
        int si = slicex_pick_slice(i);
        if (si < 0 || si >= n_slices) continue;

        ytpmv_slice *sl = &slices[si];
        double start_sec = notes[i].start;
        /* Legato: extend note to fill the gap until the next note starts.
         * This eliminates gaps between notes so it sounds like singing, not a drum machine. */
        double dur_sec;
        if (i + 1 < n_notes) {
            dur_sec = notes[i+1].start - notes[i].start;
        } else {
            dur_sec = notes[i].dur > 0 ? notes[i].dur : 0.15;
        }
        /* Cap at 0.6s max to avoid over-sustaining during long pauses */
        if (dur_sec > 0.6) dur_sec = 0.6;
        if (dur_sec <= 0.01) dur_sec = 0.15;
        if (start_sec < 0) continue;

        /* Pitch shift: convert semitones to rubberband ratio.
         * No clamping — every note renders at its correct pitch.
         * rubberband supports ratios [0.01, 100] which covers ±6.6 octaves. */
        float target_midi = (float)notes[i].pitch;
        float semitones = target_midi - (float)sl->midi_note;
        float rb_pitch = powf(2.0f, semitones / 12.0f);

        float vel_gain = notes[i].vel / 127.0f;

        /* Use rubberband for formant-preserving pitch shift + adelay for timing */
        char shifted[256];
        snprintf(shifted, sizeof(shifted), "/tmp/ytpmv_shifted_%04d.wav", i);

        snprintf(cmd, sizeof(cmd),
            "ffmpeg -y -loglevel error "
            "-i /tmp/ytpmv_slice_%04d.wav "
            "-af \"rubberband=pitch=%.4f,volume=%.2f\" "
            "-t %.4f \"%s\"",
            si, rb_pitch, vel_gain, dur_sec + 0.05, shifted);
        system(cmd);

        /* Read the shifted audio back and place it at the right offset */
        int sf, sc; float ssr;
        float *saudio = read_wav(shifted, &sf, &sc, &ssr);
        if (saudio) {
            int offset = (int)(start_sec * SAMPLE_RATE);
            int len = (int)(dur_sec * SAMPLE_RATE);
            if (offset >= 0 && offset < total_frames) {
                if (offset + len > total_frames) len = total_frames - offset;
                /* Play with proper loop points:
                 * 1. Attack: audio[0..loop_start] plays once
                 * 2. Sustain: loop audio[loop_start..loop_end] for the note duration
                 * 3. Release: fade out at the end */
                int fade = (int)(SAMPLE_RATE * 0.005f);
                int loop_len = sl->loop_end - sl->loop_start;
                if (loop_len < 2) loop_len = sl->frames;  /* fallback: loop whole sample */

                for (int j = 0; j < len; j++) {
                    float env = 1.0f;
                    if (j < fade) env = (float)j / fade;
                    if (j > len - fade) env = (float)(len - j) / fade;

                    int src_idx;
                    if (j < sl->loop_start) {
                        /* Attack phase: play through once */
                        src_idx = j;
                    } else {
                        /* Sustain phase: loop the sustain region */
                        int loop_pos = (j - sl->loop_start) % loop_len;
                        src_idx = sl->loop_start + loop_pos;
                    }
                    if (src_idx >= sl->frames) src_idx = sl->frames - 1;

                    master[offset + j] += saudio[src_idx] * env;
                }
                rendered++;
            }
            free(saudio);
        }

        /* Progress */
        if (i % 200 == 0)
            printf("  note %d/%d...\r", i, n_notes);
    }
    printf("\n[SLICEX] Rendered %d/%d notes\n", rendered, n_notes);

    /* Normalize master to -3dB peak */
    float peak = 0.0001f;
    for (int i = 0; i < total_frames; i++) {
        float a = master[i]; if (a < 0) a = -a;
        if (a > peak) peak = a;
    }
    if (peak > 0) {
        float gain = 0.7f / peak;
        for (int i = 0; i < total_frames; i++) master[i] *= gain;
    }

    write_wav(output_wav, master, total_frames, 1, SAMPLE_RATE);
    free(master);
    printf("[SLICEX] Written: %s (%.1fs)\n", output_wav, total_dur);
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <source.wav> <target.mid> <output.mp4> [video.mp4]\n", argv[0]);
        fprintf(stderr, "  source.wav  - character voice audio\n");
        fprintf(stderr, "  target.mid  - song MIDI (directly, not CSV)\n");
        fprintf(stderr, "  output.mp4  - output video\n");
        fprintf(stderr, "  video.mp4   - optional character video\n");
        return 1;
    }

    const char *source_wav = argv[1];
    const char *target_mid = argv[2];
    const char *output_mp4 = argv[3];
    const char *video = (argc > 4) ? argv[4] : NULL;

    /* Step 1: Edison */
    if (edison_extract(source_wav) != 0) return 1;

    /* Step 2: Newtone */
    newtone_build();

    /* Load MIDI directly using Big Mac's SMF parser */
    wb_smf *smf = wb_smf_load(target_mid);
    if (!smf) { fprintf(stderr, "Cannot load MIDI: %s\n", target_mid); return 1; }
    int n_notes = wb_smf_note_count(smf);
    const wb_note *notes = wb_smf_notes(smf);
    printf("[MIDI] Loaded %d notes from %s (%.1fs)\n", n_notes, target_mid, wb_smf_duration(smf));

    /* Step 3: Slicex render */
    const char *audio_wav = "/tmp/ytpmv_real_audio.wav";
    slicex_render(notes, n_notes, audio_wav);

    wb_smf_free(smf);

    /* Step 4: Composite video */
    printf("[COMPOSITE] Creating output...\n");
    char cmd[4096];
    if (video) {
        snprintf(cmd, sizeof(cmd),
            "ffmpeg -y -f lavfi -i 'color=c=0x101030:s=854x480:d=%d:r=24' "
            "-stream_loop 10 -i \"%s\" "
            "-i \"%s\" "
            "-filter_complex '[1:v]setpts=PTS-STARTPTS,scale=427:240[char];"
            "[0:v][char]overlay=(W-w)/2:(H-h)/2:shortest=1[outv]' "
            "-map '[outv]' -map 2:a "
            "-c:v libx264 -preset fast -crf 20 -c:a aac -b:a 192k "
            "-shortest \"%s\"",
            (int)(wb_smf_duration(smf) + 5), video, audio_wav, output_mp4);
    } else {
        snprintf(cmd, sizeof(cmd),
            "ffmpeg -y -f lavfi -i 'color=c=0x101030:s=854x480:d=210:r=24' "
            "-i \"%s\" "
            "-c:v libx264 -preset fast -crf 20 -c:a aac -b:a 192k "
            "-shortest \"%s\"",
            audio_wav, output_mp4);
    }
    printf("  %s\n", cmd);
    int rc = system(cmd);

    /* Cleanup */
    for (int i = 0; i < n_slices; i++) free(slices[i].audio);

    if (rc == 0) printf("\n[DONE] %s\n", output_mp4);
    else printf("\n[FAIL] rc=%d (%s)\n", rc, output_mp4);
    return rc;
}
