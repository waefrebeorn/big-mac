/* wbus_ytpmv_audio.h — assemble a YTPMV audio track from the sample library.
 *
 * The video half landed in R170/R171: the sample library is indexed and
 * wb_compositor_export_graph now produces real frames. The audio half was
 * indexed but unconsumed — 20,028 OGG samples, 3,107 of them pitch-tagged, and
 * nothing joined them to a timeline.
 *
 * The pieces all existed and none were connected:
 *   - wb_slib_find()            resolves a clip for (character, pitch)
 *   - wb_ytpmv_bank_load_sample() decodes an OGG to float PCM
 *   - wb_wav_write_pcm16()      writes the track the muxer wants
 *   - wb_compositor_export_graph_with_audio() muxes video + audio
 *
 * This module is the missing join: events in, one mixed WAV out.
 *
 * Pitch handling is deliberately conservative. A sample tagged _midiNN is
 * placed at its tagged pitch, NOT pitch-shifted to the melody note — the tags
 * exist so a renderer can pick the take that already sounds right, which is
 * both cheaper and better-sounding than stretching every sample. When no
 * tagged clip exists for a note, the nearest character sample is used and the
 * shift is reported in `out_shifts` so a caller can see the compromise.
 */

#ifndef WBUS_YTPMV_AUDIO_H
#define WBUS_YTPMV_AUDIO_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WB_YTA_MAX_EVENTS 4096
#define WB_YTA_MAX_AUDIO   65536   /* mixed frames; ~74 s at 44.1 kHz stereo */

/* One event, matching the video renderer's CSV row: a character, a musical
 * moment, and how long it sounds. */
typedef struct {
    char  character[64];
    float start_sec;      /* where it lands on the timeline */
    float dur_sec;        /* how long it plays */
    int   midi_note;      /* 0 = no pitch preference, take anything */
    float gain;           /* linear; 1.0 = unmodified */
} wb_yta_event;

typedef struct {
    int   events;            /* events requested */
    int   placed;            /* events that got a clip */
    int   exact_pitch;       /* placed at the requested note (tag matched) */
    int   substituted;       /* no clip at that note; nearest character used */
    int   missing;           /* character not in the library at all */
    int   shifted_semitones; /* total |shift| applied, for honest reporting */
    int   total_frames;      /* frames written */
    float peak;              /* peak abs sample in the mix */
    float rms;               /* rms of the mix */
} wb_yta_stats;

/* Build the audio track for a set of events and write it as 16-bit PCM WAV.
 *
 * out_wav_path is written with a mix buffer allocated internally and freed
 * before return; the caller only needs the file. Returns 0 on success, or a
 * negative value on failure (no samples placed, file could not be written).
 *
 * out_stats may be NULL. `max_out_frames` bounds the buffer; events past the
 * end are dropped and counted in out_stats->events vs ->placed, so a caller
 * that under-allocates finds out rather than overrunning.
 */
int wb_yta_build(const char *out_wav_path, const wb_yta_event *events, int n_events,
                 int sample_rate, int max_out_frames, wb_yta_stats *out_stats);

/* Peak/RMS of a float buffer — used by the gate and by callers who want to
 * check a mix before writing it. */
void wb_yta_analyze(const float *buf, int frames, int channels,
                    float *out_peak, float *out_rms);

#ifdef __cplusplus
}
#endif

#endif /* WBUS_YTPMV_AUDIO_H */
