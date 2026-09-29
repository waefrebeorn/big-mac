/* mk_ytpmv.c — YTPMV Production CLI (R106).
 *
 * Usage: mk_ytpmv <source_audio.wav> <source_video.mp4> <output.mp4> [--bpm 120] [--scale major|minor|chromatic]
 *
 * Pipeline:
 * 1. Load source audio (WAV)
 * 2. Detect phonemes (energy-based segmentation)
 * 3. Detect pitch per phoneme (autocorrelation)
 * 4. Correct pitch to musical scale
 * 5. Render pitch-corrected audio (resampled phonemes at correct pitch)
 * 6. Extract video frames for each phoneme
 * 7. Composite video synced to audio timeline
 * 8. Output final MP4
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>

#include "wbus/wbus_compositor.h"
#include "wbus/wbus_ytpmv_beatmap.h"
#include "wbus/wbus_ytpmv_scheduler.h"
#include "wbus/wbus_samplelib.h"

/* WAV reading helper */
static float* read_wav(const char *path, int *out_frames, int *out_channels, int *out_rate) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "[mk_ytpmv] cannot open %s\n", path); return NULL; }
    
    /* Simple WAV header parse (16-bit PCM, mono/stereo) */
    char riff[4];
    fread(riff, 1, 4, f);
    if (memcmp(riff, "RIFF", 4) != 0) { fprintf(stderr, "[mk_ytpmv] not a RIFF file\n"); fclose(f); return NULL; }
    
    uint32_t size;
    fread(&size, 4, 1, f);
    char wave[4];
    fread(wave, 1, 4, f);
    
    /* Find fmt chunk */
    int channels = 1, sample_rate = 44100, bits = 16;
    int data_size = 0;
    
    while (!feof(f)) {
        char chunk_id[4];
        uint32_t chunk_size;
        if (fread(chunk_id, 1, 4, f) != 4) break;
        if (fread(&chunk_size, 4, 1, f) != 1) break;
        
        if (memcmp(chunk_id, "fmt ", 4) == 0) {
            /* R179: bits_per_sample was a uint32_t read with fread(..., 2, ...).
             * Two bytes were written; the other two were whatever the stack
             * held. Observed: bits = 0x33150010 - the low half is the correct
             * 16, the high half is junk - so
             *     n_samples = data_size / (bits/8) / channels
             * divided by 107063786 and the loader returned ZERO frames from a
             * perfectly valid 705 KB WAV. It reported no error, because
             * data_size was fine and only the divisor was wrong.
             *
             * The bug is luck-dependent: it only bites when the stack garbage
             * is nonzero, which is why the same command worked earlier in the
             * session and stopped working after an unrelated edit changed what
             * the stack contained. Read into the exact width. */
            uint16_t format = 0, ch = 0, bits_per_sample = 0;
            uint32_t rate = 0;
            if (fread(&format, 2, 1, f) != 1) break;
            if (fread(&ch, 2, 1, f) != 1) break;
            channels = ch;
            if (fread(&rate, 4, 1, f) != 1) break;
            sample_rate = rate;
            if (fseek(f, 6, SEEK_CUR) != 0) break;  /* byte rate + block align */
            if (fread(&bits_per_sample, 2, 1, f) != 1) break;
            bits = bits_per_sample;
            if (format != 1) {
                fprintf(stderr, "[mk_ytpmv] not PCM (format %u) - only 16-bit "
                                "PCM is supported\n", (unsigned)format);
                fclose(f); return NULL;
            }
            if (chunk_size > 16 && fseek(f, chunk_size - 16, SEEK_CUR) != 0) break;
        } else if (memcmp(chunk_id, "data", 4) == 0) {
            data_size = chunk_size;
            break;
        } else {
            fseek(f, chunk_size, SEEK_CUR);
        }
    }
    
    if (data_size == 0) { fprintf(stderr, "[mk_ytpmv] no data chunk found\n"); fclose(f); return NULL; }
    
    if (bits != 16) {
        fprintf(stderr, "[mk_ytpmv] %d-bit samples unsupported (need 16)\n", bits);
        fclose(f); return NULL;
    }
    if (channels < 1) channels = 1;
    int n_samples = data_size / 2 / channels;
    float *audio = (float *)malloc(n_samples * sizeof(float));
    if (!audio) { fclose(f); return NULL; }
    
    /* Read and convert to float mono */
    if (bits == 16) {
        int16_t *buf = (int16_t *)malloc(data_size);
        if (!buf) { free(audio); fclose(f); return NULL; }
        fread(buf, 1, data_size, f);
        for (int i = 0; i < n_samples; i++) {
            float s = 0;
            for (int c = 0; c < channels; c++)
                s += buf[i * channels + c] / 32768.0f;
            audio[i] = s / channels;
        }
        free(buf);
    } else {
        fseek(f, data_size, SEEK_CUR);
    }
    
    fclose(f);
    *out_frames = n_samples;
    *out_channels = channels;
    *out_rate = sample_rate;
    return audio;
}

/* WAV writing helper */
static int write_wav(const char *path, const float *audio, int n_frames, int sample_rate) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    
    int data_size = n_frames * 2; /* 16-bit mono */
    int file_size = 36 + data_size;
    
    /* RIFF header */
    fwrite("RIFF", 1, 4, f);
    uint32_t v = file_size;
    fwrite(&v, 4, 1, f);
    fwrite("WAVE", 1, 4, f);
    
    /* fmt chunk */
    fwrite("fmt ", 1, 4, f);
    v = 16; fwrite(&v, 4, 1, f);
    uint16_t fmt = 1; fwrite(&fmt, 2, 1, f); /* PCM */
    fmt = 1; fwrite(&fmt, 2, 1, f); /* mono */
    v = sample_rate; fwrite(&v, 4, 1, f);
    v = sample_rate * 2; fwrite(&v, 4, 1, f); /* byte rate */
    uint16_t block = 2; fwrite(&block, 2, 1, f);
    uint16_t bits = 16; fwrite(&bits, 2, 1, f);
    
    /* data chunk */
    fwrite("data", 1, 4, f);
    v = data_size; fwrite(&v, 4, 1, f);
    
    for (int i = 0; i < n_frames; i++) {
        float s = audio[i];
        if (s > 1.0f) s = 1.0f;
        if (s < -1.0f) s = -1.0f;
        int16_t s16 = (int16_t)(s * 32767.0f);
        fwrite(&s16, 2, 1, f);
    }
    
    fclose(f);
    return 0;
}

#define MAX_SERIES 8

/* R178: emit an event CSV the R173 renderer can consume.
 *
 * mk_ytpmv analysed phonemes, quantised them to the beat grid, printed the
 * result to stderr - and then threw it away, using its own ffmpeg-concat path
 * to cut the video. Two renderers, one of which never learned anything from the
 * other, and the good one (wb_ytpmv_render, which does the pixel conversion
 * correctly since R171) was not involved.
 *
 * This writes what the analysis actually found, in the format
 * wb_ytpmv_render reads: start,dur,character,effect[,note,gain].
 *
 * The cuts come from the R176 scheduler, not from the phoneme times directly:
 * measured on a real groove, the raw phoneme list had 20 of 24 adjacent
 * segments overlapping, so consecutive "cuts" were invisible. The scheduler
 * places them on the grid and apart. */
static int emit_events_csv(const char *path, const ytpmv_producer *prod,
                           int n_ph, const wb_ytpmv_beatgrid *grid,
                           float total_seconds, const char *series_list) {
    /* Build the scheduler's input from the producer's output. */
    wb_sched_syllable *syl = NULL;
    int n_syl = n_ph > 0 ? n_ph : 0;
    if (n_syl <= 0) return -1;
    syl = (wb_sched_syllable *)calloc((size_t)n_syl, sizeof *syl);
    if (!syl) return -1;
    for (int i = 0; i < n_syl; i++) {
        syl[i].start_sec = prod->start_times[i];
        syl[i].dur_sec   = prod->durations[i];
        syl[i].midi_note = prod->midi_notes[i];
    }

    wb_sched_cfg cfg = wb_sched_defaults();
    wb_sched_syllable *shots = NULL;
    wb_sched_result st;
    int n = wb_sched_build(&cfg, grid, syl, n_syl, total_seconds, 30.0f,
                           &shots, &st);
    free(syl);
    if (n <= 0) { fprintf(stderr, "[mk_ytpmv] scheduler produced no cuts\n"); return -1; }

    FILE *f = fopen(path, "w");
    if (!f) { wb_sched_free(shots); return -1; }
    fprintf(f, "# start,dur,character,effect,note,gain\n");
    fprintf(f, "# generated by mk_ytpmv --emit-events (R178)\n");
    /* R179: the character may be a COMMA-SEPARATED list, e.g.
     *   --series spongebob,rick_morty,misc_family
     * A single character for every cut means one voice for the whole piece,
     * which is not a duet. The library has four series indexed
     * (misc_spongebob, rick_morty, misc_simpsons, misc_family) and the
     * emitter was using exactly one of them.
     *
     * The rotation is by BAR, not by cut, so consecutive cuts inside a beat
     * stay on the same character and a phrase sounds like one voice rather
     * than a chord. The choice is deterministic: same CSV in, same CSV out. */
    /* R179: `buf` MUST live as long as `series`. The first version declared
     * it inside the tokenising block, so every `series[k]` was a pointer into
     * a frame that had already returned. The emitted CSV carried 6 rows of
     * b"\xb0\xcaY\xe0\xfe\x7f" where a character name belonged, and the
     * renderer counted them as missing - 6 of 11 events gone, with a garbage
     * filename as the only clue. A dangling pointer here is silent: the
     * pointers still read, they just read freed stack. */
    char buf[256];
    const char *series[MAX_SERIES];
    int n_series = 0;
    {
        snprintf(buf, sizeof buf, "%s", series_list ? series_list : "spongebob");
        char *save = NULL;
        for (char *tok = strtok_r(buf, ",", &save); tok && n_series < MAX_SERIES;
             tok = strtok_r(NULL, ",", &save))
            if (tok[0]) series[n_series++] = tok;
        if (n_series == 0) { series[0] = "spongebob"; n_series = 1; }
    }

    fprintf(f, "# %d cuts from %d phonemes; grid %s at %.1f bpm\n",
            n, n_syl,
            (grid && grid->usable) ? "USABLE" : "UNUSABLE (cut on the syllable grid)",
            (grid && grid->bpm > 0.0f) ? grid->bpm : 0.0f);
    if (n_series > 1)
        fprintf(f, "# %d characters, rotating by bar: ", n_series);
    for (int k = 0; k < n_series; k++) {
        fprintf(f, "%s", series[k]);
        if (k + 1 < n_series) fprintf(f, ",");
    }
    if (n_series > 1) fprintf(f, "\n");

    /* R179: verify every requested character against the AUDIO library, and
     * rewrite the ones that do not exist to one that does.
     *
     * Asking for --series spongebob,rick_morty,misc_family produced 5 of 11
     * events MISSING at render time, and the only clue was a count in the
     * renderer's summary. The audio library is SpongeBob source material, so
     * its series are filenames like `bart` and `Band_Geeks` - there is no
     * rick_morty AUDIO at all, whatever the VIDEO library has.
     *
     * Dropping a character silently is the same class of bug as R172's
     * unknown-character path: the event disappears and nothing says why. So
     * the substitution is REPORTED, with the counts, before anything is
     * written. */
    {
        int used[MAX_SERIES];
        int n_used = 0;
        const char *fallback = NULL;
        for (int k = 0; k < n_series; k++) {
            int c = wb_slib_count_for(WB_SLIB_AUDIO, series[k], 0);
            if (c > 0) {
                used[n_used++] = k;
            } else {
                fprintf(stderr, "[mk_ytpmv] series '%s' has NO audio samples",
                        series[k]);
            }
        }
        if (n_used == 0) {
            /* nothing the caller asked for exists. Report it plainly and use
             * the single most-populous series rather than writing a CSV that
             * is guaranteed to render silent. */
            const char *guess[] = { "spongebob", "bart", "Band_Geeks", NULL };
            for (int k = 0; guess[k]; k++) {
                if (wb_slib_count_for(WB_SLIB_AUDIO, guess[k], 0) > 0) {
                    fallback = guess[k];
                    fprintf(stderr, "[mk_ytpmv] falling back to '%s'\n", fallback);
                    break;
                }
            }
            if (!fallback) {
                fprintf(stderr, "[mk_ytpmv] no audio series found at all\n");
                fclose(f); wb_sched_free(shots);
                return -1;
            }
            used[n_used++] = -1;   /* -1 means "fallback" */
            series[0] = fallback;
            n_series = 1;
        } else if (n_used < n_series) {
            /* Compact onto a SECOND array. Compacting in place while reading
             * the source indices corrupted the list the first time: the
             * emitted CSV had 5 rows with an EMPTY character, which the
             * renderer counts as "no character" and drops. */
            const char *kept[MAX_SERIES];
            for (int k = 0; k < n_used; k++) kept[k] = series[used[k]];
            for (int k = 0; k < n_used; k++) series[k] = kept[k];
            n_series = n_used;
            fprintf(stderr, "[mk_ytpmv] using %d of the requested characters\n",
                    n_series);
        }
    }

    /* A "bar" is four beats; with no grid, four cuts. */
    for (int i = 0; i < n; i++) {
        /* The pitch is the syllable's, so the renderer resolves a clip at the
         * pitch the analysis actually heard. 0 means "any pitch" and is a
         * legitimate request, not a missing value. */
        int note = shots[i].midi_note;
        int group = 0;
        if (grid && grid->usable && grid->n > 0) {
            /* which beat slot does this cut start on? */
            for (int b = 0; b < grid->n; b++) {
                float d = grid->times[b] - shots[i].start_sec;
                if (d < 0) d = -d;
                if (d < 0.05f) { group = b / 4; break; }
            }
        } else {
            group = i / 4;
        }
        fprintf(f, "%.3f,%.3f,%s,normal,%d,0.90\n",
                shots[i].start_sec, shots[i].dur_sec,
                series[group % n_series], note);
    }
    fclose(f);
    fprintf(stderr, "[mk_ytpmv] Wrote %d cuts to %s (shortest %.3fs, longest %.3fs)\n",
            n, path, st.shortest, st.longest);
    if (n_series > 1)
        fprintf(stderr, "[mk_ytpmv]   %d characters, rotating by bar\n", n_series);
    fprintf(stderr, "[mk_ytpmv]   %d on downbeats, %d on subdivisions, grid %s\n",
            st.on_beat, st.subdivided,
            (grid && grid->usable) ? "usable" : "UNUSABLE - fell back to syllable times");
    wb_sched_free(shots);
    return n;
}

int main(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: %s <source_audio.wav> <source_video.mp4> <output.mp4> [--bpm N] [--scale major|minor|chromatic] [--auto-bpm]\n", argv[0]);
        fprintf(stderr, "\nProduces a YTPMV from source audio+video.\n");
        fprintf(stderr, "  --bpm N      Target BPM (default 120)\n");
        fprintf(stderr, "  --scale S    Musical scale: major, minor, chromatic (default chromatic)\n");
        fprintf(stderr, "  --auto-bpm   Auto-detect BPM from source audio\n");
        fprintf(stderr, "  --melody     Follow C major melody contour (vs scale snap)\n");
        fprintf(stderr, "  --emit-events PATH  Write an event CSV for wb_ytpmv_render (R178)\n");
        fprintf(stderr, "  --series NAME       Character series for the emitted CSV (default spongebob)\n");
        return 1;
    }
    
    const char *audio_path = argv[1];
    const char *video_path = argv[2];
    const char *output_path = argv[3];
    
    float bpm = 120.0f;
    int scale_type = 2; /* chromatic */
    int auto_bpm = 0;
    int melody_mode = 0; /* follow melody vs scale snap */
    const char *events_csv = NULL;   /* R178: emit the analysis as an event CSV */
    const char *series = "spongebob"; /* which character series to request   */
    
    /* Parse args */
    for (int i = 4; i < argc; i++) {
        if (strcmp(argv[i], "--bpm") == 0 && i + 1 < argc) {
            bpm = atof(argv[++i]);
        } else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
            i++;
            if (strcmp(argv[i], "major") == 0) scale_type = 0;
            else if (strcmp(argv[i], "minor") == 0) scale_type = 1;
            else scale_type = 2;
        } else if (strcmp(argv[i], "--auto-bpm") == 0) {
            auto_bpm = 1;
        } else if (strcmp(argv[i], "--melody") == 0) {
            melody_mode = 1;
        } else if (strcmp(argv[i], "--emit-events") == 0 && i + 1 < argc) {
            events_csv = argv[++i];
        } else if (strcmp(argv[i], "--series") == 0 && i + 1 < argc) {
            series = argv[++i];
        }
    }
    
    fprintf(stderr, "[mk_ytpmv] Loading source audio: %s\n", audio_path);
    
    /* Load source audio */
    int n_frames, channels, sample_rate;
    float *audio = read_wav(audio_path, &n_frames, &channels, &sample_rate);
    if (!audio) {
        fprintf(stderr, "[mk_ytpmv] Failed to load audio\n");
        return 1;
    }
    
    fprintf(stderr, "[mk_ytpmv] Audio: %d frames, %d channels, %d Hz\n", n_frames, channels, sample_rate);
    
    /* Auto-detect BPM if requested.
     *
     * R174: this block used to be a no-op wearing the costume of an
     * implementation. It formatted two ffmpeg commands, ran ONE of them into
     * a temp file it never read, never executed the second, and never assigned
     * `bpm` - while printing "Auto-BPM: using beat detection (fallback to
     * 120)". The flag is advertised in --help. So --auto-bpm silently meant
     * --bpm 120 for every run that asked for detection.
     *
     * The audio is already in memory as floats (read_wav above), so detection
     * needs no subprocess at all: the verified grid gives a tempo AND can
     * refuse. A refusal is reported and the caller's value is kept, because a
     * guessed tempo must not overwrite one the user chose deliberately. */
    if (auto_bpm) {
        float detected = 0.0f;
        const char *why = "refused";
        float *mono = audio;
        float *owned = NULL;
        if (channels > 1) {
            owned = (float *)malloc((size_t)n_frames * sizeof(float));
            if (owned) {
                for (int i2 = 0; i2 < n_frames; i2++) {
                    float acc = 0.0f;
                    for (int c = 0; c < channels; c++)
                        acc += audio[(size_t)i2 * channels + c];
                    owned[i2] = acc / (float)channels;
                }
                mono = owned;
            } else {
                why = "out of memory";
            }
        }
        if (mono && channels == 1) {
            wb_ytpmv_beatgrid g;
            if (wb_ytpmv_beatgrid_build(mono, n_frames, sample_rate, NULL, &g) == 0) {
                if (g.usable && g.bpm > 0.0f) detected = g.bpm;
                else why = wb_ytpmv_beatgrid_verdict_name(g.verdict);
            } else {
                why = "analysis failed";
            }
            wb_ytpmv_beatgrid_free(&g);
        }
        free(owned);
        if (detected > 0.0f) {
            fprintf(stderr, "[mk_ytpmv] Auto-BPM: detected %.1f (was %.0f)\n", detected, bpm);
            bpm = detected;
        } else {
            fprintf(stderr, "[mk_ytpmv] Auto-BPM: no usable tempo (%s); keeping %.0f\n", why, bpm);
        }
    }
    
    /* Analyze: detect phonemes + pitches */
    ytpmv_producer prod;
    ytpmv_prod_init(&prod, (float)sample_rate);
    prod.bpm = bpm;
    prod.scale_type = scale_type;
    
    int n_ph = ytpmv_prod_analyze(&prod, audio, n_frames, channels);
    fprintf(stderr, "[mk_ytpmv] Detected %d phonemes\n", n_ph);
    
    if (n_ph == 0) {
        fprintf(stderr, "[mk_ytpmv] No phonemes detected!\n");
        free(audio);
        return 1;
    }
    
    /* Print phoneme info */
    for (int i = 0; i < n_ph && i < 20; i++) {
        fprintf(stderr, "  [%d] t=%.3fs dur=%.3fs pitch=%.1fHz -> MIDI %d (%.0f cents)\n",
                i, prod.start_times[i], prod.durations[i],
                prod.pitches[i], prod.midi_notes[i], prod.corrections[i].cents_off);
    }
    if (n_ph > 20) fprintf(stderr, "  ... (%d more)\n", n_ph - 20);
    
    /* Quantize phoneme timing to beat grid */
    float duration_sec = (float)n_frames / sample_rate;
    wb_beat_grid bg;
    wb_beat_grid_init(&bg, bpm, (float)sample_rate, duration_sec);
    wb_beat_grid_quantize_phonemes(&bg, prod.start_times, prod.durations, n_ph);
    fprintf(stderr, "[mk_ytpmv] Quantized %d phonemes to %d BPM beat grid\n", n_ph, (int)bpm);
    
    /* Print quantized phoneme info */
    for (int i = 0; i < n_ph && i < 20; i++) {
        fprintf(stderr, "  [%d] t=%.3fs dur=%.3fs (quantized)\n",
                i, prod.start_times[i], prod.durations[i]);
    }

    /* R178: emit the analysis as an event CSV for the R173 renderer.
     *
     * The grid here is the VERIFIED one (wbus_ytpmv_beatmap), not the
     * wb_beat_grid above - that one quantises to a tempo the caller supplied,
     * and --auto-bpm only supplies a real tempo when detection succeeded. The
     * scheduler needs beat TIMES, and it must know whether they are trustworthy,
     * which is exactly what the verdict is for. A refused grid is reported to
     * the user rather than silently producing cuts on an assumed pulse. */
    if (events_csv) {
        wb_ytpmv_beatgrid vg;
        memset(&vg, 0, sizeof vg);
        const float *mono = audio;
        float *owned = NULL;
        if (channels > 1) {
            owned = (float *)malloc((size_t)n_frames * sizeof(float));
            if (owned) {
                for (int i = 0; i < n_frames; i++) {
                    float acc = 0.0f;
                    for (int c = 0; c < channels; c++)
                        acc += audio[(size_t)i * channels + c];
                    owned[i] = acc / (float)channels;
                }
                mono = owned;
            }
        }
        if (mono) {
            if (wb_ytpmv_beatgrid_build(mono, n_frames, sample_rate, NULL, &vg) == 0
                && vg.usable) {
                fprintf(stderr, "[mk_ytpmv] Grid: %.1f bpm, %d beats, phase %.3f (%s)\n",
                        vg.bpm, vg.n, vg.phase,
                        wb_ytpmv_beatgrid_verdict_name(vg.verdict));
            } else {
                fprintf(stderr, "[mk_ytpmv] Grid: %s - cuts will follow the "
                                "syllable times, not a beat\n",
                        wb_ytpmv_beatgrid_verdict_name(vg.verdict));
            }
        }
        int emitted = emit_events_csv(events_csv, &prod, n_ph, &vg,
                                      duration_sec, series);
        if (emitted <= 0)
            fprintf(stderr, "[mk_ytpmv] FAILED to emit %s\n", events_csv);
        free(owned);
        wb_ytpmv_beatgrid_free(&vg);
    }
    
    /* Melody-following mode: use melody mapper for pitch-corrected render */
    if (melody_mode) {
        wb_melody target;
        wb_melody_build_c_major(&target, bpm, n_ph / 4 + 1);
        
        wb_melody_mapper mm;
        wb_mapper_init(&mm, (float)sample_rate);
        mm.target = target;
        mm.source_audio = audio;
        mm.source_frames = n_frames;
        mm.source_channels = channels;
        
        wb_mapper_assign(&mm, prod.start_times, prod.durations, n_ph);
        
        int out_frames = n_frames;
        float *melody_output = (float *)calloc(out_frames, sizeof(float));
        int rendered = wb_mapper_render(&mm, melody_output, out_frames);
        fprintf(stderr, "[mk_ytpmv] Melody-follow render: %d frames\n", rendered);
        
        /* Write melody-follow audio */
        char audio_out[512];
        snprintf(audio_out, sizeof(audio_out), "/tmp/wb_ytpmv_audio.wav");
        write_wav(audio_out, melody_output, rendered > 0 ? rendered : out_frames, sample_rate);
        fprintf(stderr, "[mk_ytpmv] Wrote melody-follow audio: %s\n", audio_out);
        
        free(melody_output);
        wb_mapper_free(&mm);
    }
    
    /* Render pitch-corrected audio (skip if melody mode already wrote audio) */
    if (!melody_mode) {
    int out_frames = n_frames;
    float *output_audio = (float *)calloc(out_frames, sizeof(float));
    if (!output_audio) {
        fprintf(stderr, "[mk_ytpmv] Failed to allocate output buffer\n");
        free(audio);
        return 1;
    }
    
    int rendered = ytpmv_prod_render(&prod, output_audio, out_frames, 1);
    fprintf(stderr, "[mk_ytpmv] Rendered %d frames of pitch-corrected audio\n", rendered);
    
    /* Write intermediate audio */
    char audio_out[512];
    snprintf(audio_out, sizeof(audio_out), "/tmp/wb_ytpmv_audio.wav");
    write_wav(audio_out, output_audio, rendered, sample_rate);
    fprintf(stderr, "[mk_ytpmv] Wrote intermediate audio: %s\n", audio_out);
    
    free(output_audio);
    }
    
    /* Build video using ffmpeg */
    /* For each phoneme, extract the corresponding video segment and concat them */
    fprintf(stderr, "[mk_ytpmv] Building video from source: %s\n", video_path);
    
    /* Create a concat file for ffmpeg */
    char concat_path[512];
    snprintf(concat_path, sizeof(concat_path), "/tmp/wb_ytpmv_concat.txt");
    FILE *cf = fopen(concat_path, "w");
    if (!cf) {
        fprintf(stderr, "[mk_ytpmv] Failed to create concat file\n");
        free(audio);
        return 1;
    }
    
    /* Extract video segments for each phoneme using ffmpeg */
    char cmd[2048];
    for (int i = 0; i < n_ph; i++) {
        float start = prod.start_times[i];
        float dur = prod.durations[i];
        char seg_path[512];
        snprintf(seg_path, sizeof(seg_path), "/tmp/wb_ytpmv_seg_%04d.mp4", i);
        
        /* Extract segment from source video, speed-adjusted for pitch correction */
        float speed = prod.corrections[i].ratio;
        snprintf(cmd, sizeof(cmd),
            "ffmpeg -y -v error -ss %.4f -t %.4f -i \"%s\" "
            "-vf \"setpts=%.4f*PTS\" -af \"atempo=%.4f\" "
            "-c:v libx264 -preset fast -crf 23 -c:a aac \"%s\"",
            start, dur, video_path, 1.0f/speed, speed, seg_path);
        
        fprintf(stderr, "  Extracting segment %d: %.3fs-%.3fs (speed %.3f)\n", i, start, start+dur, speed);
        int rc = system(cmd);
        if (rc != 0) {
            fprintf(stderr, "    WARNING: ffmpeg failed for segment %d\n", i);
            continue;
        }
        
        fprintf(cf, "file '%s'\n", seg_path);
    }
    fclose(cf);
    
    /* Concatenate all segments */
    snprintf(cmd, sizeof(cmd),
        "ffmpeg -y -v error -f concat -safe 0 -i \"%s\" -c copy /tmp/wb_ytpmv_video.mp4",
        concat_path);
    fprintf(stderr, "[mk_ytpmv] Concatenating video segments...\n");
    system(cmd);
    
    /* Merge audio + video */
    snprintf(cmd, sizeof(cmd),
        "ffmpeg -y -v error -i /tmp/wb_ytpmv_video.mp4 -i \"/tmp/wb_ytpmv_audio.wav\" "
        "-c:v copy -c:a aac -shortest \"%s\"",
        output_path);
    fprintf(stderr, "[mk_ytpmv] Merging audio + video -> %s\n", output_path);
    int final_rc = system(cmd);
    
    if (final_rc == 0) {
        fprintf(stderr, "[mk_ytpmv] SUCCESS: Output written to %s\n", output_path);
    } else {
        fprintf(stderr, "[mk_ytpmv] FAILED: ffmpeg merge returned %d\n", final_rc);
    }
    
    /* Cleanup temp files */
    for (int i = 0; i < n_ph; i++) {
        char seg_path[512];
        snprintf(seg_path, sizeof(seg_path), "/tmp/wb_ytpmv_seg_%04d.mp4", i);
        unlink(seg_path);
    }
    unlink(concat_path);
    char audio_out[512];
    snprintf(audio_out, sizeof(audio_out), "/tmp/wb_ytpmv_audio.wav");
    unlink(audio_out);
    unlink("/tmp/wb_ytpmv_video.mp4");
    
    free(audio);
    
    return final_rc == 0 ? 0 : 1;
}
