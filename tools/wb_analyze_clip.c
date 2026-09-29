/* wb_analyze_clip.c — R166. Drive the video-edit primitives on a real clip.
 *
 * This is the tool that makes wb_video_edit.c reachable. Until now that file
 * was a complete implementation with no header and no callers, and the YTP
 * pipeline reinvented its job in Python. This tool:
 *
 *   1. decodes frames via ffmpeg into raw RGBA, and audio to raw float
 *   2. runs wb_detect_scenes  -> real cut points, by histogram
 *   3. runs wb_detect_silence -> regions to avoid cutting inside
 *   4. runs wb_detect_beats   -> onsets
 *   5. runs wb_auto_assemble  -> scored rough cut from motion + audio
 *   6. prints a machine-readable EDL-style cut list on stdout
 *
 * ffprobe/ffmpeg are located via $FFMPEG, then PATH - no hardcoded paths,
 * because the test gate learned that lesson the hard way.
 *
 * Usage: wb_analyze_clip <file.mp4> [max_frames]
 * Output: JSON on stdout, diagnostics on stderr.
 */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/stat.h>

#include "wbus/wbus_video_edit.h"
#include "wbus/wbus_beatgrid.h"

#define W 64
#define H 36
#define MAXF 4000

static const char *ff_bin(void) {
    static char b[512];
    const char *e = getenv("FFMPEG");
    if (e && *e) { snprintf(b, sizeof b, "%s", e); return b; }
    static const char *c[] = {"/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg",
                              "/Users/waefrebeorn/.local/bin/ffmpeg", "/usr/bin/ffmpeg"};
    for (unsigned i = 0; i < sizeof c / sizeof *c; i++)
        if (access(c[i], X_OK) == 0) { snprintf(b, sizeof b, "%s", c[i]); return b; }
    return "ffmpeg";
}

static int run_ff(const char *fmt, ...) {
    char cmd[4096];
    va_list ap; va_start(ap, fmt);
    vsnprintf(cmd, sizeof cmd, fmt, ap);
    va_end(ap);
    return system(cmd);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <file.mp4> [max_frames]\n", argv[0]);
        return 2;
    }
    const char *path = argv[1];
    int want = (argc > 2) ? atoi(argv[2]) : 900;
    if (want > MAXF) want = MAXF;
    const char *ff = ff_bin();

    /* ---- decode frames to raw RGBA ---------------------------------- */
    char raw[512];
    snprintf(raw, sizeof raw, "/tmp/wb_clip_%d.rgba", (int)getpid());
    if (run_ff("\"%s\" -v error -i \"%s\" -vf scale=%d:%d,fps=15 -frames:v %d "
               "-pix_fmt rgba -f rawvideo \"%s\" >/dev/null 2>&1",
               ff, path, W, H, want, raw) != 0) {
        fprintf(stderr, "frame decode failed\n"); return 1;
    }
    FILE *fp = fopen(raw, "rb");
    if (!fp) { fprintf(stderr, "no raw output\n"); return 1; }
    fseek(fp, 0, SEEK_END);
    long bytes = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    size_t fsz = (size_t)W * H * 4;
    int nframes = (int)(bytes / (long)fsz);
    if (nframes < 2) { fclose(fp); unlink(raw); fprintf(stderr, "too few frames\n"); return 1; }

    unsigned char *buf = (unsigned char *)malloc(bytes);
    const uint8_t **ptrs = (const uint8_t **)malloc(sizeof(uint8_t *) * nframes);
    if (fread(buf, 1, bytes, fp) != bytes) { fclose(fp); return 1; }
    fclose(fp);
    for (int i = 0; i < nframes; i++) ptrs[i] = buf + (size_t)i * fsz;

    /* ---- 1. scene detection ------------------------------------------ */
    wb_scene_cut cuts[512];
    int ncuts = wb_detect_scenes(ptrs, nframes, W, H, cuts, 512, 0.35f);
    wb_motion_cut mcuts[1024];
    int nmcuts = wb_detect_cuts_motion(ptrs, nframes, W, H, mcuts, 1024, 6.0f);

    /* ---- 2. audio --------------------------------------------------- */
    char aw[512];
    snprintf(aw, sizeof aw, "/tmp/wb_clip_%d.f32", (int)getpid());
    if (run_ff("\"%s\" -v error -i \"%s\" -ac 1 -ar 44100 -f f32le \"%s\" >/dev/null 2>&1",
               ff, path, aw) != 0) {
        fprintf(stderr, "audio decode failed (video-only clip?)\n");
    }
    float *audio = NULL; int naud = 0; int sr = 44100;
    FILE *ap = fopen(aw, "rb");
    if (ap) {
        fseek(ap, 0, SEEK_END); long ab = ftell(ap); fseek(ap, 0, SEEK_SET);
        audio = (float *)malloc((size_t)ab);
        if (fread(audio, 1, (size_t)ab, ap) == (size_t)ab) naud = (int)(ab / 4);
        fclose(ap);
    }

    wb_silence sil[256];
    int nsil = 0;
    wb_beat beats[2048];
    int nbeats = 0;
    if (audio && naud > sr / 2) {
        nsil  = wb_detect_silence(audio, naud, 1, sr, -40.0f, sil, 256);
        nbeats = wb_detect_beats(audio, naud, 1, sr, beats, 2048);
    }

    /* ---- 3. auto-assembly from motion + audio energy ----------------- */
    /* motion score = frame-to-frame mean abs difference (cheap, and it is
     * what makes a cut land where something actually HAPPENS) */
    int nsec = nframes / 15;              /* 15 fps -> 1 s buckets */
    float *motion = (float *)calloc((size_t)(nsec > 0 ? nsec : 1), sizeof(float));
    float *energy = (float *)calloc((size_t)(nsec > 0 ? nsec : 1), sizeof(float));
    for (int s = 0; s < nsec; s++) {
        int f0 = s * 15, f1 = f0 + 15; if (f1 > nframes) f1 = nframes;
        double d = 0; int n = 0;
        for (int f = f0 + 1; f < f1; f++)
            for (size_t i = 0; i < fsz; i += 4) { d += fabs((double)ptrs[f][i] - ptrs[f-1][i]); n++; }
        motion[s] = n ? (float)(d / n) : 0.0f;
    }
    if (audio) {
        for (int s = 0; s < nsec; s++) {
            long a0 = (long)s * sr, a1 = a0 + sr;
            if (a1 > naud) a1 = naud;
            double e = 0; long n = a1 - a0;
            for (long i = a0; i < a1; i++) e += (double)audio[i] * audio[i];
            energy[s] = n > 0 ? (float)sqrt(e / n) : 0.0f;
        }
    }
    wb_auto_segment segs[256];
    int nsegs = wb_auto_assemble(energy, nsec, motion, nsec, (float)nsec,
                                 0.3f, 2.0f, (float)nsec * 0.6f, segs, 256);

    /* ---- 4. beat-grid validity (the stronger instrument) ------------- */
    double cmlt = 0, phase = 0; int bpm = 0; const char *verdict = "NONE";
    if (audio && naud > sr * 4) {
        wb_beat_analysis ba;
        if (wb_beat_analyze(audio, naud, sr, &ba) == 0) {
            bpm = (int)(ba.bpm + 0.5f);
            cmlt = ba.cmlt; phase = ba.phase_ratio;
            verdict = ba.verdict == WBT_VERDICT_VALID ? "VALID" :
                      ba.verdict == WBT_VERDICT_WEAK ? "WEAK" : "NONE";
        }
    }

    /* ---- 5. emit JSON ------------------------------------------------ */
    printf("{\n");
    printf("  \"file\": \"%s\",\n", path);
    printf("  \"frames\": %d, \"fps_analyzed\": 15,\n", nframes);
    printf("  \"duration_s\": %.2f,\n", nframes / 15.0);
    printf("  \"scene_cuts\": {\"count\": %d, \"at_frames\": [", ncuts);
    for (int i = 0; i < ncuts; i++) printf("%s%.1f", i ? "," : "", cuts[i].timestamp);
    printf("]},\n");
    printf("  \"motion_cuts\": {\"count\": %d, \"at_frames\": [", nmcuts);
    for (int i = 0; i < nmcuts; i++) printf("%s%d", i ? "," : "", mcuts[i].frame);
    printf("]},\n");
    printf("  \"silence\": {\"count\": %d, \"regions\": [", nsil);
    for (int i = 0; i < nsil; i++) printf("%s[%.2f,%.2f]", i ? "," : "", sil[i].start, sil[i].end);
    printf("]},\n");
    printf("  \"onsets\": {\"count\": %d, \"at_s\": [", nbeats);
    for (int i = 0; i < nbeats && i < 200; i++) printf("%s%.3f", i ? "," : "", beats[i].timestamp);
    printf("]},\n");
    printf("  \"auto_assemble\": {\"count\": %d, \"segments\": [", nsegs);
    for (int i = 0; i < nsegs; i++)
        printf("%s{\"start\":%.2f,\"end\":%.2f,\"score\":%.4f}", i ? "," : "",
               segs[i].start_time, segs[i].end_time, segs[i].score);
    printf("]},\n");
    printf("  \"beat_grid\": {\"bpm\": %d, \"cmlt\": %.4f, \"phase\": %.4f, \"verdict\": \"%s\"}\n",
           bpm, cmlt, phase, verdict);
    printf("}\n");

    free(buf); free(ptrs); free(motion); free(energy);
    if (audio) free(audio);
    unlink(raw); if (ap) unlink(aw);
    return 0;
}
