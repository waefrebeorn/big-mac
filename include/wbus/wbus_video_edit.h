/* wbus_video_edit.h — agent-driven video editing primitives (R077 Phase 4).
 *
 * R166. src/wb_video_edit.c was a complete, working implementation with
 * ZERO callers and NO header declaring it: scene detection, silence
 * detection, beat detection, and auto-assembly (rough cut). The only way to
 * know it existed was to read the .c file. That is how 71% of the video
 * toolkit's exported API ended up looking unused - it is not unused, it is
 * unreachable.
 *
 * These are exactly the primitives a beat-synced edit needs: pick cut points
 * from detected scene changes, avoid silence, and score segments by motion
 * and audio energy. Promote them to a real API so tools can use them.
 */
#ifndef WBUS_VIDEO_EDIT_H
#define WBUS_VIDEO_EDIT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- scene detection ---------------------------------------------------
 * Compares consecutive frames by 16x16x16 RGB histogram with a
 * chi-squared distance. `threshold` is 0..1 (the implementation's own
 * normalised confidence; >0.5 is the documented "likely cut" point).
 *
 * frames: array of n_frames pointers, each w*h*4 bytes RGBA.
 * Returns the number of cuts written to cuts[], or -1 on bad input.
 * NOTE: cuts[].timestamp is a FRAME INDEX, not seconds.
 */
typedef struct {
    float timestamp;     /* frame index (see note above) */
    float confidence;    /* 0..1, how different this frame is */
} wb_scene_cut;

int wb_detect_scenes(const uint8_t **frames, int n_frames, int w, int h,
                     wb_scene_cut *cuts, int max_cuts, float threshold);

/* ---- motion-based cut detection (R166) ---------------------------------
 * wb_detect_scenes compares RGB HISTOGRAMS, so it is blind to a cut between
 * two shots sharing a palette. Measured: 1 cut on a Popeye cartoon where
 * frame-differencing found 39. This is the complement - a normalised MAD
 * between consecutive frames with a median+k*MAD threshold, so a hard cut
 * cannot set its own threshold. For a beat-synced edit this is usually the
 * better signal, because a cut that does not read as a CUT is not a cut.
 */
typedef struct {
    int   frame;      /* first frame of the new shot */
    float strength;   /* ratio over the threshold */
} wb_motion_cut;

/* sensitivity: multiplier on the MAD. Higher = fewer cuts. 0 -> default 6. */
int wb_detect_cuts_motion(const uint8_t **frames, int n_frames, int w, int h,
                          wb_motion_cut *cuts, int max_cuts, float sensitivity);

/* ---- silence detection -------------------------------------------------
 * RMS per 50 ms window against a dBFS threshold. Regions shorter than
 * 300 ms are ignored (the implementation's own minimum).
 */
typedef struct {
    float start, end;    /* seconds */
} wb_silence;

int wb_detect_silence(const float *samples, int n_frames, int n_channels,
                      float sample_rate, float threshold_db,
                      wb_silence *regions, int max_regions);

/* ---- onset / beat detection -------------------------------------------
 * Energy-flux onsets with an adaptive threshold (1.5x the mean positive
 * flux) and a 200 ms minimum gap. This is ONSET detection, not a tempo
 * grid: for a beat GRID with a validity metric use <wbus/wbus_beatgrid.h>,
 * which is the stronger instrument and supersedes this for cut placement.
 */
typedef struct {
    float timestamp;     /* seconds */
    float strength;      /* onset strength 0..1 */
} wb_beat;

int wb_detect_beats(const float *samples, int n_frames, int n_channels,
                    float sample_rate, wb_beat *beats, int max_beats);

/* ---- auto-assembly (rough cut) ----------------------------------------
 * Scores each second of footage by combining audio energy and motion, then
 * greedily selects segments to hit `target_duration` while respecting
 * min/max segment length. This is the "pick the interesting bits" step a
 * YTP/YTPMV edit needs instead of sampling the source uniformly.
 */
typedef struct {
    float start_time;    /* in source, seconds */
    float end_time;
    float score;         /* how interesting this segment is */
} wb_auto_segment;

int wb_auto_assemble(const float *audio_energy, int n_energy_frames,
                     const float *motion_scores, int n_motion_frames,
                     float total_duration, float min_segment_sec,
                     float max_segment_sec, float target_duration,
                     wb_auto_segment *segments, int max_segments);

#ifdef __cplusplus
}
#endif

#endif /* WBUS_VIDEO_EDIT_H */
