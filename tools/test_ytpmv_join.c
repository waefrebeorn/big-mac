/* test_ytpmv_join.c — gate for the video+audio join.
 *
 * R171 fixed the video export, R172 built the audio track, and neither knew
 * about the other. This is the renderer that runs both from one event CSV and
 * muxes them — and the gate is the render itself, because the only meaningful
 * question is whether the two subsystems actually compose.
 *
 * The assertions are on the OUTPUT FILE, probed with ffprobe:
 *   - a render with audio has BOTH a video and an audio stream
 *   - the audio stream is not silent AFTER THE MUX
 *   - --no-audio produces a video-only file
 *   - a 4-column CSV (no note/gain) still works — backward compatibility
 *   - the output is a real MP4 (ftyp box at offset 4)
 *
 * A green "returns 0" from a renderer proves nothing: R170's renderer returned
 * 0 for two weeks while emitting unreadable noise.
 *
 * Every render writes its OWN output file. Sharing one path between checks
 * makes each assertion depend on every check before it, which is how a test
 * ends up reporting silence for a file that has audio.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "wbus/wbus_samplelib.h"
#include "wbus/wbus_toolpath.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)

/* Run a shell command, return its exit status. */
static int run(const char *fmt, ...) {
    char cmd[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cmd, sizeof cmd, fmt, ap);
    va_end(ap);
    return system(cmd);
}

/* Count streams of a codec_type in a file, via ffprobe. */
static int count_streams(const char *path, const char *codec_type) {
    char cmd[1024];
    snprintf(cmd, sizeof cmd,
             "%s -v error -select_streams %s -show_entries stream=index "
             "-of csv=p=0 \"%s\" 2>/dev/null | wc -l | tr -d ' '",
             wb_tool_path("ffprobe"), codec_type, path);
    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    char b[32] = {0};
    size_t n = fread(b, 1, sizeof(b) - 1, p);   /* drain: no newline guaranteed */
    b[n] = '\0';
    pclose(p);
    return atoi(b);
}

/* RMS of the audio in a file. Reads the WHOLE pipe: awk's printf emits no
 * trailing newline, so fgets() would block. */
static double audio_rms(const char *path) {
    char cmd[2048];
    /* The %% is load-bearing. This string is a printf FORMAT string, so a bare
     * %.6f inside awk's printf would consume a vararg that does not exist and
     * emit garbage ("0.000000"), which then parsed as genuine silence. Same
     * class as the R169 format bugs: the defect is invisible in review because
     * the code is correct C and correct shell — just in the wrong language. */
    snprintf(cmd, sizeof cmd,
             "%s -v error -i \"%s\" -vn -f f32le -ac 1 - 2>&1 "
             "| od -An -tf4 -v | awk '{for(i=1;i<=NF;i++){s+=$i*$i;n++}} "
             "END{if(n)printf \"%%.6f\", sqrt(s/n); else print \"0\"}'",
             wb_tool_path("ffmpeg"), path);
    FILE *p = popen(cmd, "r");
    if (!p) return 0.0;
    char b[64] = {0};
    size_t n = fread(b, 1, sizeof(b) - 1, p);
    b[n] = 0;
    pclose(p);
    return atof(b);
}

static void write_csv(const char *path, int with_note) {
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "# start,dur,character,effect");
    if (with_note) fprintf(f, ",note,gain");
    fprintf(f, "\n");
    if (with_note) {
        fprintf(f, "0.00,0.40,bart,normal,45,0.9\n");
        fprintf(f, "0.40,0.40,spongebob,normal,48,0.9\n");
        fprintf(f, "0.80,0.40,bart,normal,52,0.8\n");
        fprintf(f, "1.20,0.40,spongebob,glitch,55,0.8\n");
    } else {
        fprintf(f, "0.00,0.40,bart,normal\n");
        fprintf(f, "0.40,0.40,spongebob,normal\n");
        fprintf(f, "0.80,0.40,bart,normal\n");
        fprintf(f, "1.20,0.40,spongebob,normal\n");
    }
    fclose(f);
}

int main(void) {
    printf("=== YTPMV video+audio join gate ===\n\n");

    if (wb_slib_count(WB_SLIB_AUDIO) == 0 || wb_slib_count(WB_SLIB_VIDEO) == 0) {
        printf("  No sample library present - join checks skipped.\n");
        printf("  (Set $WB_YTPMV_ASSETS to a populated depot.)\n");
        printf("\n%d checks, %d failures\n", checks, failures);
        return failures ? 1 : 0;
    }

    const char *RENDER = "./build/wb_ytpmv_render";
    FILE *probe = fopen(RENDER, "rb");
    if (!probe) {
        printf("  [FAIL] renderer not built at %s (run: make build/wb_ytpmv_render)\n", RENDER);
        printf("\n%d checks, %d failures\n", checks + 1, failures + 1);
        return 1;
    }
    fclose(probe);

    const char *CSV  = "/tmp/wb_join_events.csv";
    const char *OUT  = "/tmp/wb_join_out.mp4";       /* full render: video+audio  */
    const char *OUT2 = "/tmp/wb_join_v.mp4";          /* --no-audio render         */
    const char *OUT3 = "/tmp/wb_join_4col.mp4";       /* 4-column render           */

    /* ---- the full join: 6-column CSV, video AND audio ---- */
    printf("  -- full render (note+gain columns) --\n");
    write_csv(CSV, 1);
    remove(OUT);
    int rc = run("%s \"%s\" --events \"%s\" --duration 1.7 >/dev/null 2>&1",
                 RENDER, OUT, CSV);
    printf("  render exit: %d\n", rc);
    CHECK(rc == 0, "the renderer exits 0 on a full render");

    FILE *f = fopen(OUT, "rb");
    CHECK(f != NULL, "the muxed output file exists");
    if (f) fclose(f);

    int nv = count_streams(OUT, "v");
    int na = count_streams(OUT, "a");
    printf("  streams: video=%d audio=%d\n", nv, na);
    CHECK(nv >= 1, "the output has a VIDEO stream");
    CHECK(na >= 1, "the output has an AUDIO stream (the muxer was actually called)");
    if (na >= 1) {
        double r = audio_rms(OUT);
        printf("  audio rms after the mux: %.5f\n", r);
        CHECK(r > 0.001, "the muxed audio is not silent (audio survived the mux)");
    }

    /* ftyp at offset 4: the file is a real MP4, not a renamed something. */
    {
        FILE *fa = fopen(OUT, "rb");
        CHECK(fa != NULL, "file present for the ftyp sanity check");
        if (fa) {
            unsigned char hdr[12] = {0};
            size_t got = fread(hdr, 1, 12, fa);
            fclose(fa);
            CHECK(got == 12, "could read a 12-byte header");
            CHECK(memcmp(hdr + 4, "ftyp", 4) == 0,
                  "the output is a real MP4 (ftyp box at offset 4)");
        }
    }

    /* ---- --no-audio must produce a video-only file ---- */
    printf("\n  -- --no-audio render --\n");
    remove(OUT2);
    rc = run("%s \"%s\" --events \"%s\" --duration 1.7 --no-audio >/dev/null 2>&1",
             RENDER, OUT2, CSV);
    CHECK(rc == 0, "--no-audio exits 0");
    FILE *f2 = fopen(OUT2, "rb");
    CHECK(f2 != NULL, "--no-audio still writes the video file");
    if (f2) fclose(f2);
    int nv2 = count_streams(OUT2, "v");
    int na2 = count_streams(OUT2, "a");
    printf("  streams: video=%d audio=%d\n", nv2, na2);
    CHECK(nv2 >= 1, "--no-audio output has a VIDEO stream");
    CHECK(na2 == 0, "--no-audio output has NO audio stream (the flag is honoured)");

    /* ---- backward compatibility: a 4-column CSV ---- */
    printf("\n  -- 4-column CSV (no note/gain) --\n");
    write_csv(CSV, 0);
    remove(OUT3);
    rc = run("%s \"%s\" --events \"%s\" --duration 1.7 >/dev/null 2>&1",
             RENDER, OUT3, CSV);
    CHECK(rc == 0, "a 4-column CSV (no note/gain) still renders");
    FILE *f3 = fopen(OUT3, "rb");
    CHECK(f3 != NULL, "the 4-column render produced a file");
    if (f3) fclose(f3);
    CHECK(count_streams(OUT3, "v") >= 1, "the 4-column render has video");
    CHECK(count_streams(OUT3, "a") >= 1,
          "a 4-column render still gets audio (default gain, any pitch)");

    remove(OUT); remove(OUT2); remove(OUT3); remove(CSV);
    printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
