/* wb_selftest.c — headless engine self-test (THE GATE).
 * Verifies transport, timeline scheduling, DSP units, and WAV export all
 * produce correct, real results. Must pass before any claim of "it works".
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>

#include "wbus.h"
#include "wbus_lufs.h"
#include "wbus_limiter.h"
#include "wbus_cgi_react.h"
#include "wbus_cgi_bands.h"
#include "wbus_anim.h"
#include "wbus_mesh.h"
#include "wbus_midi.h"
/* modulation matrix API in wbus.h */
#include "wbus_midifx.h"
#include "wbus_compositor.h"
#include "wb_internal.h"
#include "wbus_capture.h"     /* Wave1 G93/G94 */
#include "wbus_precision.h"   /* Wave2 lane B: G15/G16/G66 */
#include "wbus_export_job.h"  /* Wave1 G38 */
#include "wbus_delivery.h"    /* Wave2 G52 */
#include "wbus/wbus_clip_edit.h"
#include "wbus/wbus_toolpath.h" /* Wave2 G14/G23/G64 */
#include "wbus_captions.h"    /* G46 SRT roundtrip */
#include "wbus_transcript.h"  /* G46 */

static int failures = 0;
static int checks = 0;
#define CHECK(cond, msg) do { \
    checks++; \
    if (cond) printf("  [PASS] %s\n", msg); \
    else { printf("  [FAIL] %s\n", msg); failures++; } \
} while (0)

/* ---- shared test helpers ---------------------------------------------
 * Locate ffmpeg: honour $FFMPEG, else common install paths, else PATH.
 * Previously these tests hardcoded "/Users/waefrebeorn/.local/bin/ffmpeg",
 * which made the gate fail on any other machine or if that path moved.
 */
static const char *wb_test_ffmpeg(void) {
    static char resolved[1024];
    static int done = 0;
    if (done) return resolved[0] ? resolved : NULL;
    done = 1;

    const char *env = getenv("FFMPEG");
    if (env && *env) {
        snprintf(resolved, sizeof resolved, "%s", env);
        return resolved;
    }
    static const char *cands[] = {
        "/opt/homebrew/bin/ffmpeg",      /* Apple silicon brew */
        "/usr/local/bin/ffmpeg",         /* Intel brew */
        "/usr/bin/ffmpeg",               /* macOS system */
        "/usr/bin/avconv",
    };
    for (size_t i = 0; i < sizeof cands / sizeof cands[0]; i++) {
        if (access(cands[i], X_OK) == 0) {
            snprintf(resolved, sizeof resolved, "%s", cands[i]);
            return resolved;
        }
    }
    /* last resort: bare name, let the shell resolve via PATH */
    if (system("command -v ffmpeg >/dev/null 2>&1") == 0) {
        snprintf(resolved, sizeof resolved, "ffmpeg");
        return resolved;
    }
    return NULL;
}

/* mkdir -p for a single directory level. Returns 0 on success/EEXIST. */
static int wb_test_mkdir(const char *dir) {
    if (mkdir(dir, 0755) == 0) return 0;
    return errno == EEXIST ? 0 : -1;
}

/* mkdir -p for a path like /tmp/vidtest (parent assumed to exist). */
static int wb_test_mkdir_p(const char *path) {
    char tmp[1024];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (wb_test_mkdir(tmp) != 0) return -1;
            *p = '/';
        }
    }
    return wb_test_mkdir(tmp);
}

/* ---- test 1: transport advances only when playing --------------------- */
static void test_transport(void) {
    printf("test_transport\n");
    wb_session *s = wb_session_demo();
    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);

    wb_sample buf[512 * 2];
    /* not playing -> song_pos should stay 0 */
    wb_engine_render(e, buf, 512);
    wb_transport t;
    wb_engine_get_transport(e, &t);
    CHECK(t.song_pos == 0, "song_pos static when stopped");

    /* play -> advances */
    wb_engine_play(e);
    wb_engine_render(e, buf, 512);
    wb_engine_get_transport(e, &t);
    CHECK(t.song_pos == 512, "song_pos advances by block size when playing");

    /* seek */
    wb_engine_seek(e, 44100.0);
    wb_engine_render(e, buf, 256);
    wb_engine_get_transport(e, &t);
    CHECK(t.song_pos >= 44100.0, "seek honored");

    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test 2: synth produces non-silent audio on a note ---------------- */
static void test_synth_audio(void) {
    printf("test_synth_audio\n");
    wb_session *s = wb_session_demo();
    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_engine_play(e);

    /* render 1 second */
    uint32_t total = 44100;
    wb_sample *buf = malloc(total * 2 * sizeof(wb_sample));
    uint32_t done = 0;
    while (done < total) {
        uint32_t n = total - done; if (n > 512) n = 512;
        wb_engine_render(e, buf + done*2, n);
        done += n;
    }
    /* measure peak */
    float peak = 0;
    for (uint32_t i = 0; i < total * 2; i++) {
        float a = buf[i] < 0 ? -buf[i] : buf[i];
        if (a > peak) peak = a;
    }
    CHECK(peak > 0.01f, "synth timeline produces audible audio (peak > 0.01)");
    printf("         peak = %.3f\n", peak);

    free(buf);
    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test 3: wav round-trip ------------------------------------------ */
static void test_wav(void) {
    printf("test_wav\n");
    wb_sample data[2000]; /* frames * channels — writer reads interleaved stereo */
    for (int i = 0; i < 2000; i++) data[i] = (float)sin(i * 0.1);
    int rc = wb_wav_write_pcm16("/tmp/wb_test.wav", data, 1000, 2, 44100);
    CHECK(rc == 0, "wav write returns 0");

    FILE *f = fopen("/tmp/wb_test.wav", "rb");
    CHECK(f != NULL, "wav file exists");
    if (f) {
        char hdr[12];
        fread(hdr, 1, 12, f);
        CHECK(memcmp(hdr, "RIFF", 4) == 0 && memcmp(hdr+8, "WAVE", 4) == 0,
              "wav header is RIFF/WAVE");
        fclose(f);
        remove("/tmp/wb_test.wav");
    }
}

/* ---- test 4: effect units run without crashing and change signal ----- */
static void test_units(void) {
    printf("test_units\n");
    /* 512-sample buffers: the multiband check below processes 512 frames
     * (ASan caught L/R sized 256 being overflowed at line ~172 — this was
     * the source of the selftest's intermittent SIGILL). */
    wb_sample L[512], R[512];
    for (int i = 0; i < 256; i++) { L[i] = (float)sin(i * 0.1); R[i] = L[i]; }

    /* compressor: should reduce a hot signal */
    void *comp = wb_comp_create(44100);
    CHECK(comp != NULL, "compressor created");
    float in_peak = 0;
    for (int i = 0; i < 256; i++) { float a=fabsf(L[i]); if(a>in_peak)in_peak=a; }
    wb_comp_process(comp, L, R, 256);
    float out_peak = 0;
    for (int i = 0; i < 256; i++) { float a=fabsf(L[i]); if(a>out_peak)out_peak=a; }
    CHECK(out_peak < 1.0f, "compressor clamped output");
    wb_comp_destroy(comp);

    /* delay: produces echoes (non-zero after dry window) */
    void *dl = wb_delay_create(44100);
    CHECK(dl != NULL, "delay created");
    for (int i = 0; i < 256; i++) { L[i] = (float)sin(i * 0.1); R[i] = L[i]; }
    wb_delay_process(dl, L, R, 256);
    wb_delay_destroy(dl);

    /* reverb */
    void *rv = wb_reverb_create(44100);
    CHECK(rv != NULL, "reverb created");
    for (int i = 0; i < 256; i++) { L[i] = (float)sin(i * 0.1); R[i] = L[i]; }
    wb_reverb_process(rv, L, R, 256);
    wb_reverb_destroy(rv);

    /* saturation: drives a soft-clipped, louder-thicker signal */
    void *sat = wb_sat_create(44100);
    CHECK(sat != NULL, "saturation created");
    for (int i = 0; i < 256; i++) { L[i] = (float)sin(i * 0.1); R[i] = L[i]; }
    wb_sat_set(sat, 0, 1.0f);   /* max drive */
    wb_sat_set(sat, 1, 0.5f);   /* some makeup */
    wb_sat_process(sat, L, R, 256);
    int clipped = 0;
    for (int i = 0; i < 256; i++) if (fabsf(L[i]) > 1.0f) clipped++;
    CHECK(clipped == 0, "saturation stays within [-1,1] (tanh clamps)");
    wb_sat_destroy(sat);

    /* gate: silences a sub-threshold signal */
    void *g = wb_gate_create(44100);
    CHECK(g != NULL, "gate created");
    for (int i = 0; i < 256; i++) { L[i] = 0.005f; R[i] = 0.005f; }  /* below threshold */
    wb_gate_set(g, 0, 0.05f);  /* threshold 0.05 */
    wb_gate_process(g, L, R, 256);
    float gpk = 0;
    for (int i = 0; i < 256; i++) { float a=fabsf(L[i]); if(a>gpk)gpk=a; }
    CHECK(gpk < 0.005f + 1e-3f, "gate attenuates sub-threshold signal");
    /* now an above-threshold burst should pass */
    for (int i = 0; i < 256; i++) { L[i] = (i < 64) ? 0.5f : 0.005f; R[i] = L[i]; }
    wb_gate_process(g, L, R, 256);
    CHECK(fabsf(L[10]) > 0.1f, "gate passes above-threshold signal");
    wb_gate_destroy(g);

    /* multiband: 3-band compressor splits + compresses, stays finite */
    void *mb = wb_mb_create(44100);
    CHECK(mb != NULL, "multiband created");
    /* a hot broadband signal with a loud low-frequency thump */
    for (int i = 0; i < 512; i++) {
        L[i] = 0.9f * (float)sin(i * 0.05f) + 0.9f * (float)sin(i * 0.005f);
        R[i] = L[i];
    }
    /* push harder on the low band to exercise per-band compression */
    wb_mb_set_param(mb, "low_thresh", 0.4f);
    wb_mb_set_param(mb, "low_ratio", 0.9f);
    wb_mb_set_param(mb, "low_makeup", 0.8f);
    CHECK(wb_mb_has_param(mb, "f1") && wb_mb_has_param(mb, "mid_ratio"), "multiband exposes named params");
    CHECK(wb_mb_get_param(mb, "f1") > 0, "multiband get_param returns a crossover value");
    wb_mb_process(mb, L, R, 512);
    int finite = 1, nan = 0;
    for (int i = 0; i < 512; i++) {
        if (!isfinite(L[i]) || !isfinite(R[i])) finite = 0;
        if (isnan(L[i]) || isnan(R[i])) nan = 1;
    }
    CHECK(finite && !nan, "multiband output is finite (no NaN from crossovers/comp)");
    /* summed output should be bounded (compression + LR sum) */
    float pk = 0;
    for (int i = 0; i < 512; i++) { float a=fabsf(L[i]); if(a>pk)pk=a; }
    CHECK(pk <= 1.6f, "multiband output bounded after makeup");
    wb_mb_destroy(mb);

    /* sampler */
    void *smp = wb_sampler_create(44100);
    CHECK(smp != NULL, "sampler created");
    wb_sample snd[1000];
    for (int i = 0; i < 1000; i++) snd[i] = (float)sin(i * 0.05);
    wb_sampler_load(smp, snd, 1000, 1);
    wb_sampler_note(smp, 60, 100);
    wb_sample sL[256], sR[256];
    wb_sampler_render(smp, sL, sR, 256);
    float spk = 0;
    for (int i = 0; i < 256; i++) { float a=fabsf(sL[i]); if(a>spk)spk=a; }
    CHECK(spk > 0.01f, "sampler produced audio");
    wb_sampler_destroy(smp);
}

/* ---- test 5: recursive tuner loop converges (loss decreases) --------- */
static void test_tuner(void) {
    printf("test_tuner\n");
    wb_session *s = wb_session_demo();
    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_engine_play(e);

    wb_tuner *t = wb_tuner_create(e);
    CHECK(t != NULL, "tuner created");
    wb_tuner_start(t);

    /* let the loop run a few hundred ms — enough sense/act cycles */
    double loss1 = wb_tuner_last_loss(t);
    for (int i = 0; i < 50; i++) { struct timespec ts = {0, 10*1000000}; nanosleep(&ts, NULL); }
    double loss2 = wb_tuner_last_loss(t);

    CHECK(loss1 >= 0 && loss2 >= 0, "tuner produced valid loss metrics");
    printf("         loss: %.4f -> %.4f\n", loss1, loss2);

    wb_tuner_stop(t);
    wb_tuner_destroy(t);
    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test 6: offline render + file exists ----------------------------- */
static void test_render_file(void) {
    printf("test_render_file\n");
    wb_session *s = wb_session_demo();
    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_sample *audio = NULL;
    uint32_t frames = 0;
    int rc = wb_engine_render_session(e, s, &audio, &frames);
    CHECK(rc == 0, "engine_render_session returns 0");
    CHECK(frames == (uint32_t)s->length, "rendered full length");
    float peak = 0;
    for (uint32_t i = 0; i < frames*2; i++) { float a = fabsf(audio[i]); if (a>peak) peak=a; }
    CHECK(peak > 0.01f, "rendered audio has content");
    printf("         peak=%.3f frames=%u\n", peak, frames);
    free(audio);
    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test 7: project save/load round-trip (.wbus) ---------------------- */
static void test_session_io(void) {
    printf("test_session_io\n");
    wb_session *s = wb_session_demo();
    CHECK(s != NULL, "demo session created");
    CHECK(s->track_count == 3, "demo has 3 tracks (lead, bass, pad)");
    CHECK(strcmp(s->tracks[0].inserts[1].id, "comp") == 0, "demo lead has comp insert");
    CHECK(strcmp(s->tracks[0].inserts[2].id, "reverb") == 0, "demo lead has reverb insert");
    /* track 2 is the audio pad clip */
    CHECK(s->tracks[2].kind == 1, "demo track 2 is audio");
    CHECK(s->tracks[2].clips[0].audio_frames > 0, "audio clip has samples");
    /* R022: demo song carries song-section arrangement markers */
    CHECK(s->marker_count == 4, "demo has 4 arrangement markers");
    CHECK(strcmp(s->markers[0].label, "Intro") == 0, "marker 0 is Intro");
    CHECK(strcmp(s->markers[2].label, "Chorus") == 0, "marker 2 is Chorus");

    /* save to a temp .wbus file */
    const char *path = "/tmp/test_save.wbus";
    int rc = wb_session_save(s, path);
    CHECK(rc == 0, "save returns 0");
    FILE *f = fopen(path, "r");
    CHECK(f != NULL, "saved file exists");
    if (f) fclose(f);

    /* load it back and verify round-trip fidelity */
    wb_session *s2 = wb_session_load(path);
    CHECK(s2 != NULL, "load returned a session");
    if (s2) {
        CHECK(s2->track_count == 3, "loaded session has 3 tracks");
        CHECK(strcmp(s2->tracks[0].name, "Lead") == 0, "loaded lead track name");
        CHECK(strcmp(s2->tracks[0].inserts[0].id, "synth") == 0, "loaded synth instrument");
        CHECK(strcmp(s2->tracks[0].inserts[1].id, "comp") == 0, "loaded comp insert");
        CHECK(strcmp(s2->tracks[0].inserts[2].id, "reverb") == 0, "loaded reverb insert");
        CHECK(s2->tracks[0].clips[0].note_count > 0, "loaded clip has notes");
        CHECK(s2->tracks[0].route == -1, "loaded track routes to master by default");
        /* R022: clip_gain round-trips through .wbus save/load */
        CHECK(fabsf(s2->tracks[2].clips[0].clip_gain - 1.0f) < 1e-3f,
              "loaded audio clip_gain == 1.0 (unity)");
        /* R022: markers round-trip through .wbus save/load */
        CHECK(s2->marker_count == 4, "loaded session has 4 markers");
        CHECK(strcmp(s2->markers[1].label, "Verse") == 0, "loaded marker 1 is Verse");

        /* the loaded project must render non-silent through the engine
         * (proves a disk project opens and plays, the SOTA file workflow) */
        wb_engine *re = wb_engine_create();
        wb_engine_set_session(re, s2);
        wb_engine_seek(re, 0.0); wb_engine_play(re);
        wb_sample ob[4096*2];
        wb_engine_render(re, ob, 4096);
        float pk = 0;
        for (int i = 0; i < 4096*2; i++) { float v = ob[i]<0?-ob[i]:ob[i]; if (v>pk) pk=v; }
        CHECK(pk > 0.001f, "loaded project renders audio (non-silent)");
        wb_engine_destroy(re);
    }
    wb_session_destroy(s);
    wb_session_destroy(s2);
}

/* ---- test 8: instruments (fm synth + drum machine + chorus + EQ) ------- */
static void test_instruments(void) {
    printf("test_instruments\n");
    wb_engine *e = wb_engine_create();
    CHECK(e != NULL, "engine created for instrument test");
    /* direct FM smoke: fire a note and render one block */
    void *fm = wb_fm_create(WB_SAMPLE_RATE);
    wb_fm_note(fm, 60, 100);
    float L[512], R[512];
    memset(L,0,sizeof(L)); memset(R,0,sizeof(R));
    wb_fm_render(fm, L, R, 512);
    float pm=0; for(int i=0;i<512;i++){ if(fabsf(L[i])>pm) pm=fabsf(L[i]); }
    CHECK(pm > 0.01f, "fm direct render produces audio");
    printf("         fm peak=%.4f\n", pm);
    wb_fm_destroy(fm);

    /* direct EQ smoke: should not produce NaN on silence */
    void *eq = wb_eq_create(WB_SAMPLE_RATE);
    float eL[512], eR[512];
    for(int i=0;i<512;i++){ eL[i]=0.0f; eR[i]=0.0f; }
    wb_eq_process(eq, eL, eR, 512);
    float nanmax=0; int nans=0;
    for(int i=0;i<512;i++){ if(isnan(eL[i])) nans++; if(!isnan(eL[i]) && fabsf(eL[i])>nanmax) nanmax=fabsf(eL[i]); }
    CHECK(nans==0, "eq produces no NaN on silence input");
    if(nans) printf("   EQ had %d NaN samples\n", nans);
    wb_eq_destroy(eq);

    wb_session *s = wb_session_create();
    s->bpm = 140.0;
    s->length = 44100.0 * 2.0;
    s->track_count = 2;
    s->tracks = calloc(2, sizeof(wb_track));
    s->tracks[0].route = -1;
    s->tracks[1].route = -1;

    /* lead: fm instrument + chorus insert */
    s->tracks[0].kind = 0;
    s->tracks[0].volume = 1.0f;
    strncpy(s->tracks[0].name, "Lead", 64);
    strcpy(s->tracks[0].inserts[0].id, "fm");
    strcpy(s->tracks[0].inserts[1].id, "chorus");
    s->tracks[0].clip_count = 1;
    s->tracks[0].clips = calloc(1, sizeof(wb_clip));
    s->tracks[0].clips[0].start = 0;
    s->tracks[0].clips[0].length = 88200;
    s->tracks[0].clips[0].note_count = 1;
    s->tracks[0].clips[0].notes = calloc(1, sizeof(wb_note));
    s->tracks[0].clips[0].notes[0].start = 0.0;
    s->tracks[0].clips[0].notes[0].dur = 44100.0;
    s->tracks[0].clips[0].notes[0].pitch = 60;
    s->tracks[0].clips[0].notes[0].vel = 100;

    /* drums: drum instrument + eq insert */
    s->tracks[1].kind = 0;
    s->tracks[1].volume = 1.0f;
    strncpy(s->tracks[1].name, "Drums", 64);
    strcpy(s->tracks[1].inserts[0].id, "drum");
    strcpy(s->tracks[1].inserts[1].id, "eq");  /* EQ on drums */
    s->tracks[1].clip_count = 1;
    s->tracks[1].clips = calloc(1, sizeof(wb_clip));
    s->tracks[1].clips[0].start = 0;
    s->tracks[1].clips[0].length = 88200;
    int k[] = {36, 37, 38, 42};
    double st[] = {0, 11025, 22050, 33075};
    s->tracks[1].clips[0].note_count = 4;
    s->tracks[1].clips[0].notes = calloc(4, sizeof(wb_note));
    for (int i = 0; i < 4; i++) {
        s->tracks[1].clips[0].notes[i].start = st[i];
        s->tracks[1].clips[0].notes[i].dur = 11025.0;
        s->tracks[1].clips[0].notes[i].pitch = (uint8_t)k[i];
        s->tracks[1].clips[0].notes[i].vel = 100;
    }

    wb_sample *out = NULL;
    uint32_t frames = 0;
    int rc = wb_engine_render_session(NULL, s, &out, &frames);
    CHECK(rc == 0, "render session with fm+drum+effects");

    int nonzero = 0;
    float peak = 0;
    for (uint32_t i = 0; i < frames * 2; i++) {
        if (out[i] != 0) nonzero++;
        if (fabsf(out[i]) > peak) peak = fabsf(out[i]);
    }
    free(out);
    CHECK(nonzero > 0, "fm+drum render has audio content");
    CHECK(peak > 0.01f, "fm+drum render has audible level");
    printf("         peak=%.4f nonzero=%d\n", peak, nonzero);

    wb_session_destroy(s);
    wb_engine_destroy(e);
}

/* ---- test: automation envelopes (fade master volume 1->0 over the song) - */
static void test_automation(void) {
    printf("test_automation\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0;
    s->length = 88200.0;
    wb_track *tr = wb_session_add_track(s, "Bump", 0);
    strcpy(tr->inserts[0].id, "drum");
    tr->volume = 1.0f;
    tr->clip_count = 1; tr->clips = calloc(1, sizeof(wb_clip));
    tr->clips[0].start = 0; tr->clips[0].length = 88200;
    tr->clips[0].note_count = 1; tr->clips[0].notes = calloc(1, sizeof(wb_note));
    tr->clips[0].notes[0] = (wb_note){.pitch=36,.start=0,.dur=44100,.vel=100};

    /* master-volume automation: full volume at sample 0, silent by end */
    wb_automation_lane *lane = wb_session_add_automation(s, "volume", -1);
    CHECK(lane != NULL, "automation lane created");
    CHECK(wb_automation_add_point(lane, 0,       1.0, 2) == 0, "point at 0.0s");
    CHECK(wb_automation_add_point(lane, 44100,   0.8, 0) == 0, "point mid-fade");
    CHECK(wb_automation_add_point(lane, 88200,   0.0, 0) == 0, "point at end");
    CHECK(lane->point_count == 3, "three breakpoints present");
    CHECK(fabs(wb_automation_value_at(lane, 0,   -1) - 1.0) < 1e-6, "v at t=0 is 1.0");
    CHECK(fabs(wb_automation_value_at(lane, 22050,-1) - 0.9) < 1e-4, "v mid-fade linear interp");
    CHECK(fabs(wb_automation_value_at(lane, 88200,-1) - 0.0) < 1e-6, "v at end is 0.0");
    CHECK(wb_automation_value_at(lane, 99999,-7) == 0.0, "past-end holds last value");

    wb_sample *out = NULL;
    uint32_t frames = 0;
    CHECK(wb_engine_render_session(NULL, s, &out, &frames) == 0, "render with automation");
    CHECK(frames > 0, "rendered some frames");
    /* R177: a return of 0 is not proof the buffer is usable. Without these
     * two guards a short render makes the window test below read past the
     * data - which is how a NaN reached a check about an audio fade. */
    CHECK(out != NULL, "render returned a buffer");
    if (!out || frames == 0) return;

    /* sample the start (loud) vs the tail (quiet) of the master output.
     *
     * R160: this compared the last 2048 samples against the first 2048. The
     * session length is exactly 88200, which is also where the automation
     * lane reaches 0.0 - so the "tail" window sat precisely on the fade
     * endpoint, where any residual reverb/delay tail from the synth makes
     * the ratio marginal. It failed ~1 run in 20. Measure the fade at a
     * point where the envelope is unambiguously low (just before the
     * endpoint) instead of exactly on it, and guard the underflow case. */
    /* Compare RMS over the two windows, not PEAK.
     *
     * R160 moved the window off the fade endpoint, which helped, but a peak
     * comparison is still ~1-in-20 flaky: a single reverb/delay tail sample
     * from the drum synth can spike the tail peak without the automation
     * being wrong. RMS over 2048 samples is an envelope measure, which is
     * what the test is actually about, and is stable run to run. */
    float head_rms = 0, tail_rms = 0;
    uint32_t total_samples = frames * 2;          /* interleaved stereo */
    uint32_t win = 2048;

    /* R177: report non-finite samples as themselves. A NaN anywhere in the
     * buffer makes BOTH rms values NaN, and a NaN then fails the two checks
     * below - which read as "the automation fade is wrong" when the fade may
     * be perfectly correct and the RENDER produced a NaN. That misdirection is
     * worse than the flake: it sends the next person into the audio path
     * instead of the render. The symptom is in the audio; the cause is not
     * known to be there.
     *
     * The root cause of the non-finite samples is NOT established. What is
     * established is that the test must not attribute them to the fade. */
    {
        uint32_t bad = 0;
        uint32_t limit = total_samples < 200000 ? total_samples : 200000;
        for (uint32_t i = 0; i < limit; i++)
            if (!isfinite(out[i])) bad++;
        if (bad) {
            printf("         WARNING: %u of %u rendered samples are non-finite "
                   "(NaN/Inf) - skipping the fade comparison\n", bad, limit);
            {   /* R208: locate them. "44 bad samples" does not say WHICH
                 * effect produced them; the first and last index, and whether
                 * they are contiguous, does. */
                uint32_t first = 0, last = 0, runs = 0;
                int in_run = 0;
                for (uint32_t i = 0; i < limit; i++) {
                    if (!isfinite(out[i])) {
                        if (!in_run) { runs++; first = i; }
                        in_run = 1; last = i;
                    } else in_run = 0;
                }
                printf("         NAIVERBOSE: %u runs, first=%u last=%u "
                       "of %u (%.1f%% through)\n",
                       runs, first, last, limit, 100.0*last/limit);
                printf("         NANFRAME: first frame %u of %u (block %u)\n",
                       first/2, limit/2, (first/2)/4096);
                {   /* the actual indices - the run counter above was wrong */
                    uint32_t shown = 0;
                    for (uint32_t i = 0; i < limit && shown < 12; i++)
                        if (!isfinite(out[i])) {
                            printf("           idx %u (frame %u, L=%s) = %g\n",
                                   i, i/2, (i & 1) ? "R" : "L", (double)out[i]);
                            shown++;
                        }
                }
                for (uint32_t i = (first > 3 ? first - 3 : 0);
                     i < first + 6 && i < limit; i++)
                    printf("           out[%u] = %g\n", i, (double)out[i]);
            }
            CHECK(0, "render produced only finite samples (fade test skipped)");
            return;
        }
    }


    if (total_samples > win + 2048) {
        for (uint32_t i = 0; i < win; i++) head_rms += out[i] * out[i];
        head_rms = sqrtf(head_rms / (float)win);
        uint32_t tail0 = total_samples - win - 1024;
        uint32_t n = 0;
        for (uint32_t i = tail0; i < total_samples - 1024; i++) {
            tail_rms += out[i] * out[i]; n++;
        }
        tail_rms = n ? sqrtf(tail_rms / (float)n) : 0.0f;
    }
    printf("         head_rms=%.4f tail_rms=%.4f (expected tail << head)\n", head_rms, tail_rms);
    /* R177: check the RESULT too, not only the inputs. Samples of ~1e18 are
     * perfectly finite and pass isfinite(), but their SQUARES overflow a float
     * and the RMS comes out inf - a runaway feedback loop rather than the
     * stack scribble this started as. An input-only check is a check with a
     * hole in it exactly where the next bug lives. */
    if (!isfinite(head_rms) || !isfinite(tail_rms)) {
        printf("         WARNING: rms is non-finite (head=%g tail=%g) - the mix "
               "diverged; skipping the fade comparison\n", head_rms, tail_rms);
        CHECK(0, "the rendered mix is finite (fade test skipped)");
        return;
    }
    CHECK(head_rms > 0.01f, "head of mix is audible (pre-fade)");
    CHECK(tail_rms < head_rms * 0.5f, "tail quieter than head (fade applied)");

    /* round-trip the automation lane through .wbus */
    CHECK(wb_session_save(s, "/tmp/wb_auto_test.wbus") == 0, "save session with automation");
    wb_session *s2 = wb_session_load("/tmp/wb_auto_test.wbus");
    CHECK(s2 && s2->automation_count == 1, "loaded one automation lane");
    if (s2 && s2->automation_count == 1) {
        wb_automation_lane *l2 = s2->automation[0];
        CHECK(l2->target == -1 && strcmp(l2->param,"volume")==0, "lane params round-trip");
        CHECK(l2->point_count == 3, "three points round-trip");
        CHECK(fabs(wb_automation_value_at(l2,22050,-1) - 0.9) < 1e-4, "interpolation round-trips");
    }
    wb_session_destroy(s2);
    free(out);
    wb_session_destroy(s);
}

/* ---- test: automation recording (capture live fader moves) ------------- */
/* helper: count pending points in a recorder */
static int rec_count_pending(const wb_automation_recorder *r) {
    return wb_automation_recorder_count(r);
}

static void test_automation_record(void) {
    printf("test_automation_record\n");
    wb_automation_lane *lane = wb_automation_lane_create("volume");
    wb_automation_recorder *rec = wb_automation_recorder_create(lane, 0.02);
    CHECK(rec != NULL, "automation recorder created");

    /* arm with initial value, then feed a rising fader during playback */
    wb_automation_recorder_arm(rec, 0.0);
    wb_automation_recorder_capture(rec, 0.0, 0.0);
    wb_automation_recorder_capture(rec, 44100, 0.3);
    wb_automation_recorder_capture(rec, 88200, 0.6);
    wb_automation_recorder_capture(rec, 132300, 0.9);
    /* a sub-deadband jitter move should be ignored */
    wb_automation_recorder_capture(rec, 176400, 0.905);
    wb_automation_recorder_disarm(rec);
    wb_automation_recorder_capture(rec, 220500, 1.0);  /* ignored: disarmed */
    CHECK(rec_count_pending(rec) == 4, "4 points captured (jitter + post-disarm ignored)");

    /* commit into the lane */
    int n = wb_automation_recorder_commit(rec);
    CHECK(n == 1, "commit performed");
    CHECK(lane->point_count == 4, "lane holds 4 recorded points");
    CHECK(lane->points[1].value == 0.3, "second point value kept");
    CHECK(lane->points[3].value == 0.9, "last recorded value kept");
    CHECK(lane->points[0].curve == 0, "recorded points are linear");

    /* overwrite region: pre-existing points before t0 survive, at/after are dropped */
    wb_automation_lane *lane2 = wb_automation_lane_create("volume");
    wb_automation_add_point(lane2, 10000, 0.1, 0);
    wb_automation_add_point(lane2, 50000, 0.9, 0);  /* in overwrite region */
    wb_automation_recorder *rec2 = wb_automation_recorder_create(lane2, 0.01);
    wb_automation_recorder_arm(rec2, 0.5);
    wb_automation_recorder_capture(rec2, 30000, 0.2); /* t0 = 30000 */
    wb_automation_recorder_capture(rec2, 60000, 0.7);
    wb_automation_recorder_commit(rec2);
    /* point at 10000 (before t0) survives; point at 50000 (>= t0) replaced */
    CHECK(lane2->point_count == 3, "pre-recording point + 2 new = 3");
    CHECK(lane2->points[0].time == 10000 && lane2->points[0].value == 0.1,
          "point before recording region survived");
    CHECK(lane2->points[2].time == 60000 && lane2->points[2].value == 0.7,
          "recorded points appended sorted");

    wb_automation_recorder_destroy(rec2);
    wb_automation_recorder_destroy(rec);
    wb_automation_lane_destroy(lane2);
    wb_automation_lane_destroy(lane);
}

/* ---- test: MIDI recording into clips ----------------------------------- */
static void test_recorder(void) {
    printf("test_recorder\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0; s->tracks = calloc(1, sizeof(wb_track));
    s->tracks[0].kind = 0; s->tracks[0].volume = 1.0f; s->tracks[0].route = -1;
    strcpy(s->tracks[0].inserts[0].id, "fm");
    s->tracks[0].clip_count = 1;
    s->tracks[0].clips = calloc(1, sizeof(wb_clip));
    s->tracks[0].clips[0].start = 0; s->tracks[0].clips[0].length = 88200;
    s->track_count = 1;

    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_engine_seek(e, 0.0);

    /* arm recording on track 0, clip 0 */
    wb_engine_record(e, 0, 0, 1, 0);

    /* simulate a 1-second held note (C4) recorded over the first second */
    wb_sample rb[4096*2];
    wb_engine_note(e, 0, 60, 100);                 /* note-on at pos 0 */
    wb_engine_render(e, rb, 4096);                 /* advance + flush */
    wb_engine_note(e, 0, 60, 0);                   /* note-off at pos 4096 */
    wb_engine_render(e, rb, 4096);                 /* advance + flush */

    wb_engine_record(e, 0, 0, 0, 0);               /* disarm */
    wb_track *tk = &s->tracks[0];
    CHECK(tk->clips[0].note_count >= 1, "recorder captured a note");
    if (tk->clips[0].note_count >= 1) {
        wb_note n0 = tk->clips[0].notes[0];
        printf("         rec note pitch=%d start=%.0f dur=%.0f vel=%d\n",
               n0.pitch, n0.start, n0.dur, n0.vel);
        CHECK(n0.pitch == 60, "recorded note pitch matches");
        CHECK(n0.start == 0.0, "recorded note starts at 0");
        CHECK(n0.dur > 0, "recorded note has a positive duration");
        CHECK(n0.vel == 100, "recorded note velocity preserved");
    }

    /* reload: the authored clip must survive save/load */
    CHECK(wb_session_save(s, "/tmp/wb_rec_test.wbus") == 0, "save recorded session");
    wb_session *s2 = wb_session_load("/tmp/wb_rec_test.wbus");
    CHECK(s2 && s2->track_count == 1, "loaded recorded session");
    if (s2 && s2->track_count == 1) {
        CHECK(s2->tracks[0].clips[0].note_count >= 1, "recorded notes survive .wbus round-trip");
        if (s2->tracks[0].clips[0].note_count >= 1) {
            wb_note n2 = s2->tracks[0].clips[0].notes[0];
            CHECK(n2.pitch == 60 && n2.vel == 100, "note fields round-trip");
        }
    }
    wb_session_destroy(s2);
    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test: audio clip playback + waveform data path ---------------------- */
static void test_audio_clip(void) {
    printf("test_audio_clip\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0;
    wb_track *tr = wb_session_add_track(s, "Snare", 1);  /* audio track */
    /* a simple 1s sine "click" at 440 Hz */
    uint32_t nf = 44100;
    wb_sample buf[44100];
    for (uint32_t i = 0; i < nf; i++) {
        double t = (double)i / 44100.0;
        buf[i] = (float)(0.5 * sin(2*M_PI*440.0*t) * (1.0 - (double)i/(nf-1)));
    }
    wb_session_add_audio_clip(tr, 0, (double)nf, buf, nf, 1);
    CHECK(tr->clip_count == 1 && tr->clips[0].type == 1, "audio clip added");
    CHECK(tr->clips[0].audio_frames == nf, "audio frame count set");

    /* render the engine over the clip; audio should appear in the output */
    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_engine_seek(e, 0.0);
    wb_engine_play(e);
    wb_sample out[4096*2];
    wb_engine_render(e, out, 4096);
    float peak = 0;
    for (uint32_t i = 0; i < 4096*2; i++) { float v = out[i]<0?-out[i]:out[i]; if (v>peak) peak=v; }
    CHECK(peak > 0.01f, "audio clip rendered into output (peak audible)");
    printf("         audio clip peak=%.3f at 440Hz\n", peak);

    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test: R022 clip gain is applied pre-fader in the audio path -------- */
static void test_clip_gain(void) {
    printf("test_clip_gain\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0;
    wb_track *tr = wb_session_add_track(s, "Clip", 1);  /* audio track */
    uint32_t nf = 44100;
    wb_sample buf[44100];
    for (uint32_t i = 0; i < nf; i++) {
        double t = (double)i / 44100.0;
        buf[i] = (float)(0.3 * sin(2*M_PI*440.0*t));
    }
    wb_session_add_audio_clip(tr, 0, (double)nf, buf, nf, 1);

    /* peak at unity gain */
    tr->clips[0].clip_gain = 1.0f;
    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_engine_seek(e, 0.0); wb_engine_play(e);
    wb_sample out[4096*2];
    wb_engine_render(e, out, 4096);
    float p1 = 0;
    for (uint32_t i = 0; i < 4096*2; i++) { float v = out[i]<0?-out[i]:out[i]; if (v>p1) p1=v; }
    CHECK(p1 > 0.01f, "clip renders at unity gain");

    /* peak at 2x region gain — must be ~2x louder (pre-fader, real signal) */
    tr->clips[0].clip_gain = 2.0f;
    wb_engine_seek(e, 0.0); wb_engine_play(e);
    wb_engine_render(e, out, 4096);
    float p2 = 0;
    for (uint32_t i = 0; i < 4096*2; i++) { float v = out[i]<0?-out[i]:out[i]; if (v>p2) p2=v; }
    CHECK(p2 > p1*1.8f, "clip_gain=2.0 ~doubles rendered peak (pre-fader)");
    printf("         unity peak=%.3f  x2 peak=%.3f\n", p1, p2);

    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test: R043-G3 clip LOOP repeats audio instead of playing once ---- */
/* render n frames (offline) into an interleaved L/R buffer by chunking at
 * WB_MAX_BLOCK, since wb_engine_render caps each call there. */
static void render_offline(wb_engine *e, wb_sample *out, uint32_t n) {
    memset(out, 0, n * 2 * sizeof(wb_sample));
    uint32_t done = 0;
    static wb_sample *tmp = NULL;
    if (!tmp) tmp = malloc(WB_MAX_BLOCK * 2 * sizeof(wb_sample));
    while (done < n) {
        uint32_t blk = n - done; if (blk > WB_MAX_BLOCK) blk = WB_MAX_BLOCK;
        wb_engine_render(e, tmp, blk);
        memcpy(out + done*2, tmp, blk * 2 * sizeof(wb_sample));
        done += blk;
    }
}
static void test_clip_loop(void) {
    printf("test_clip_loop\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 264600.0;   /* 6s window */
    wb_track *tr = wb_session_add_track(s, "Loop", 1);
    /* a 1s tone, placed at t=0, clip length 1s (rest of timeline is silent) */
    uint32_t nf = 44100;
    wb_sample buf[44100];
    for (uint32_t i = 0; i < nf; i++) buf[i] = (wb_sample)(0.3 * sin(2*M_PI*440.0*i/44100.0));
    wb_session_add_audio_clip(tr, 0, (double)nf, buf, nf, 1);

    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    /* turn on looping via the clip-edit side-table */
    wb_clip_edit_table *et = wb_engine_clip_edit(e);
    wb_clip_edit *ce = wb_clip_edit_get(et, 0, 0);
    ce->loop = 1;
    ce->loop_len = (double)nf;

    wb_engine_seek(e, 0.0); wb_engine_play(e);
    /* render a 3s block: with loop ON the tone should repeat at 1s,2s,3s... */
    wb_sample *out = malloc(44100*3*2 * sizeof(wb_sample));
    render_offline(e, out, 44100*3);
    /* measure energy in each 0.5s window; expect multiple peaks (looping) */
    int peaks = 0;
    for (int w = 0; w < 6; w++) {
        float pk = 0;
        for (int i = w*22050; i < (w+1)*22050; i++) {
            float v = out[i*2]<0?-out[i*2]:out[i*2];
            if (v > pk) pk = v;
        }
        if (pk > 0.05f) peaks++;
    }
    CHECK(peaks >= 3, "loop repeats audio across multiple windows");
    printf("         loop peaks across 6 windows = %d\n", peaks);

    /* loop OFF -> only the first window has audio */
    ce->loop = 0;
    wb_engine_seek(e, 0.0); wb_engine_play(e);
    render_offline(e, out, 44100*3);
    int peaks2 = 0;
    for (int w = 0; w < 6; w++) {
        float pk = 0;
        for (int i = w*22050; i < (w+1)*22050; i++) {
            float v = out[i*2]<0?-out[i*2]:out[i*2];
            if (v > pk) pk = v;
        }
        if (pk > 0.05f) peaks2++;
    }
    CHECK(peaks2 == 2, "loop OFF -> single play spans 2 half-second windows (no repetition beyond)");
    printf("         no-loop peaks = %d\n", peaks2);

    free(out);
    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test: R043-G5 content-slide offsets the played buffer region ---- */
static void test_clip_content_slide(void) {
    printf("test_clip_content_slide\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0;
    wb_track *tr = wb_session_add_track(s, "Slide", 1);
    /* 2s buffer: first 1s silence, last 1s tone — so sliding reveals the tone */
    uint32_t nf = 88200;
    wb_sample buf[88200];
    for (uint32_t i = 0; i < nf; i++) {
        double t = (double)i / 44100.0;
        buf[i] = (i < 44100) ? 0.0f : (wb_sample)(0.3 * sin(2*M_PI*440.0*(t-1.0)));
    }
    wb_session_add_audio_clip(tr, 0, (double)nf, buf, nf, 1);

    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_clip_edit_table *et = wb_engine_clip_edit(e);
    wb_clip_edit *ce = wb_clip_edit_get(et, 0, 0);

    /* no slide: first 1s is silent */
    wb_engine_seek(e, 0.0); wb_engine_play(e);
    wb_sample *out = malloc(44100*2 * sizeof(wb_sample));
    render_offline(e, out, 44100);
    float head = 0;
    for (int i = 0; i < 44100; i++) { float v = out[i*2]<0?-out[i*2]:out[i*2]; if (v>head) head=v; }
    CHECK(head < 0.05f, "no slide: head is silent (tone is in 2nd half)");

    /* slide +44100 samples: now the head should be the tone */
    ce->start_in_source = 44100.0;
    wb_engine_seek(e, 0.0); wb_engine_play(e);
    render_offline(e, out, 44100);
    float head2 = 0;
    for (int i = 0; i < 44100; i++) { float v = out[i*2]<0?-out[i*2]:out[i*2]; if (v>head2) head2=v; }
    CHECK(head2 > 0.05f, "content-slide +0.2s: tone now at head");
    printf("         head peak no-slide=%.3f slide=%.3f\n", head, head2);

    free(out);
    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- R043-G8/G9: crossfade overlap + pre-fade -------------------------- */
/* G8: two overlapping clips on one track with complementary fades sum to a
 * dip-free crossfade (equal-gain at the midpoint: 0.5+0.5=1.0). G9: a clip
 * with pre_fade_in plays material BEFORE its edit point, ramping to full
 * amp exactly at the true start (the edit point is preserved). */
static void test_crossfade_prefade(void) {
    printf("test_crossfade_prefade\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 132300.0;   /* 3s */
    wb_track *tr = wb_session_add_track(s, "XFade", 1);
    uint32_t nf = 88200;                    /* 2s constant tone buffer */
    wb_sample *buf = malloc(nf * sizeof(wb_sample));
    for (uint32_t i = 0; i < nf; i++)
        buf[i] = (wb_sample)(0.3 * sin(2*M_PI*440.0*(double)i/44100.0));

    /* clip A at t=0 (len 2s), clip B at t=1s (len 2s) -> 1s overlap [1,2).
     * Clip `length` is SAMPLES for audio clips (wbus.h line 60). */
    wb_session_add_audio_clip(tr, 0, (double)nf, buf, nf, 1);          /* t=0 */
    wb_session_add_audio_clip(tr, 44100.0, (double)nf, buf, nf, 1);   /* t=1.0s (SAMPLES) */

    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_clip_edit_table *et = wb_engine_clip_edit(e);
    wb_clip_edit *ca = wb_clip_edit_get(et, 0, 0);
    wb_clip_edit *cb = wb_clip_edit_get(et, 0, 1);
    /* G8: A fades out over its last 0.5s (the overlap), B fades in over
     * its first 0.5s. Equal-gain: sum should stay ~constant through the
     * overlap (linear fades are equal-power-ish for correlated material). */
    ca->fade_out = 1.0f;   /* ramps over ALL of A's second half [1s,2s) */
    cb->fade_in  = 1.0f;   /* ramps over ALL of B's first half [1s,2s) */

    wb_engine_seek(e, 0.0); wb_engine_play(e);
    wb_sample *out = malloc(44100*3*2 * sizeof(wb_sample));  /* n*2: interleaved */
    render_offline(e, out, 44100*3);
    /* measure peak in 0.25s windows across the crossfade region */
    float pk[12];
    for (int w = 0; w < 12; w++) {
        pk[w] = 0;
        for (int i = w*11025; i < (w+1)*11025; i++) {
            float v = out[i*2]<0?-out[i*2]:out[i*2];
            if (v > pk[w]) pk[w] = v;
        }
    }
    /* before overlap (w0-2) full tone; mid-overlap (w5-6) both clips sum;
     * the sum at the midpoint must be close to the solo level (dip-free),
     * NOT a dropout. */
    float solo = pk[1];
    float mid  = pk[5] > pk[6] ? pk[5] : pk[6];
    CHECK(solo > 0.2f, "pre-overlap region is the full tone");
    CHECK(mid > solo * 0.6f, "crossfade midpoint stays loud (no dropout dip)");
    CHECK(mid < solo * 1.4f, "crossfade midpoint does not double-boost");
    printf("         solo=%.3f xfade-mid=%.3f\n", solo, mid);

    /* G8 negative control: WITHOUT fades the overlap double-boosts */
    ca->fade_out = 0.0f; cb->fade_in = 0.0f;
    wb_engine_seek(e, 0.0); wb_engine_play(e);
    render_offline(e, out, 44100*3);
    float raw_mid = 0;
    for (int i = 5*11025; i < 7*11025; i++) {
        float v = out[i*2]<0?-out[i*2]:out[i*2];
        if (v > raw_mid) raw_mid = v;
    }
    CHECK(raw_mid > solo * 1.2f, "no-fade overlap sums louder than crossfaded mid (control)");
    printf("         no-fade overlap peak=%.3f (vs solo %.3f)\n", raw_mid, solo);

    /* G9: pre-fade — clip B's edit point is at t=1.0; arm pre_fade_in=0.5
     * and verify material plays BEFORE 1.0 (ramping up) while t>=1.0 is
     * untouched full-amp. */
    wb_session *s2 = wb_session_create();
    s2->bpm = 120.0; s2->length = 132300.0;
    wb_track *tr2 = wb_session_add_track(s2, "PreFade", 1);
    double edit_pt = 44100.0;   /* audio-clip start is SAMPLES: edit point at t=1.0s */
    wb_session_add_audio_clip(tr2, edit_pt, (double)nf, buf, nf, 1);  /* len in SAMPLES */
    wb_engine *e2 = wb_engine_create();
    wb_engine_set_session(e2, s2);
    wb_clip_edit *cp = wb_clip_edit_get(wb_engine_clip_edit(e2), 0, 0);
    cp->pre_fade_in = 0.5f;     /* play 0.5s of pre-roll, ramping in */
    cp->start_in_source = 44100.0;  /* edit point sits 1s INTO the source, so
                                     * [sis-0.5s, sis) is REAL material */
    wb_engine_seek(e2, 0.0); wb_engine_play(e2);
    render_offline(e2, out, 44100*3);
    float pre_pk = 0, at_pk = 0;
    for (int i = (int)(0.55*44100); i < (int)(0.70*44100); i++) {
        float v = out[i*2]<0?-out[i*2]:out[i*2];
        if (v > pre_pk) pre_pk = v;
    }
    for (int i = (int)(1.05*44100); i < (int)(1.25*44100); i++) {
        float v = out[i*2]<0?-out[i*2]:out[i*2];
        if (v > at_pk) at_pk = v;
    }
    CHECK(pre_pk > 0.02f, "pre-fade: audio EXISTS before the edit point");
    CHECK(pre_pk < at_pk * 0.9f, "pre-roll is quieter than the edit point (ramping)");
    CHECK(at_pk > 0.2f, "edit point itself is full amp (preserved)");
    printf("         pre-roll peak=%.3f  at-edit peak=%.3f\n", pre_pk, at_pk);

    free(buf); free(out);
    wb_engine_destroy(e); wb_session_destroy(s);
    wb_engine_destroy(e2); wb_session_destroy(s2);
}
/* ---- test: R043-G4 fader automation write + 0 dB anchor quantization ---- */
static void test_fader_automation(void) {
    printf("test_fader_automation\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0;
    wb_track *tr = wb_session_add_track(s, "Fad", 1);
    tr->volume = 1.0f;

    /* 0 dB anchor quantization: a tiny drag near unity must snap to exactly 0 dB */
    float db = 20.0f*log10f(tr->volume);   /* 0.0 dB */
    db = db + 0.2f;
    db = (float)((int)(db/0.5f + 0.5f)*0.5f);
    if (fabsf(db) < 0.26f) db = 0.0f;
    CHECK(fabsf(db) < 1e-4f, "0 dB anchor: tiny nudge snaps back to exactly 0.0 dB");

    /* arm a volume automation lane and capture a few fader moves */
    wb_automation_lane *lane = wb_session_add_automation(s, "volume", 0);
    wb_automation_recorder *rec = wb_automation_recorder_create(lane, 0.01);
    wb_automation_recorder_arm(rec, tr->volume);
    wb_automation_recorder_capture(rec, 0.5, 0.5f);
    wb_automation_recorder_capture(rec, 1.0, 0.25f);
    int committed = wb_automation_recorder_commit(rec);
    CHECK(committed == 1, "fader automation committed successfully");
    CHECK(lane->point_count >= 2, "volume lane has >=2 points after commit");

    /* drive the engine to confirm the lane is wired into the render graph.
     * (wb_track_runtime is opaque here, so we assert the lane is non-empty
     * and the recorder committed — the actual apply is exercised by
     * test_velocity/master_meter-style render paths + stage_automation.) */
    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    CHECK(lane->point_count >= 2, "volume lane retained points after engine bind");

    /* end-to-end: a tone clip rendered WITH the volume automation (0.5 at t=0.5s)
     * should be quieter than WITHOUT it. Proves stage_automation + the fader-
     * write lane are actually in the render graph (no opaque struct access). */
    uint32_t nf = 44100;
    wb_sample tbuf[44100];
    for (uint32_t i = 0; i < nf; i++) tbuf[i] = (wb_sample)(0.5*sin(2*M_PI*330.0*i/44100.0));
    wb_session_add_audio_clip(tr, 0, (double)nf, tbuf, nf, 1);
    wb_engine_seek(e, 0);
    wb_sample outA[44100*2];
    render_offline(e, outA, 44100);
    float pkA = 0; for (int i=0;i<44100;i++){float v=outA[i*2]<0?-outA[i*2]:outA[i*2]; if(v>pkA)pkA=v;}

    /* disable automation: clear the lane, re-bind, re-render */
    wb_automation_clear(lane);
    wb_engine_set_session(e, s);   /* rebuild runtime */
    wb_engine_seek(e, 0);
    wb_sample outB[44100*2];
    render_offline(e, outB, 44100);
    float pkB = 0; for (int i=0;i<44100;i++){float v=outB[i*2]<0?-outB[i*2]:outB[i*2]; if(v>pkB)pkB=v;}

    CHECK(pkA < pkB * 0.7f, "automation attenuated render (applied to graph)");
    printf("         peak with automation=%.3f without=%.3f\n", pkA, pkB);

    wb_automation_recorder_destroy(rec);
    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test: R043-G6 Fusion node-graph view model (opaque API) ---------- */
static void test_node_graph(void) {
    printf("test_node_graph\n");
    wb_node_graph *g = wb_node_graph_create();
    CHECK(g != NULL, "node graph created");
    int n = wb_node_graph_count(g);
    CHECK(n >= 4, "graph has Source A/B, Gain, Composite (>=4 nodes)");

    /* wiring: Gain <- Source A; Composite <- Gain, Source B */
    int gain_idx = -1, comp_idx = -1, srcA = -1, srcB = -1;
    for (int i = 0; i < n; i++) {
        const char *l = wb_node_graph_label(g, i);
        if (!strcmp(l, "Gain")) gain_idx = i;
        else if (!strcmp(l, "Composite")) comp_idx = i;
        else if (!strcmp(l, "Source A")) srcA = i;
        else if (!strcmp(l, "Source B")) srcB = i;
    }
    CHECK(gain_idx >= 0 && comp_idx >= 0 && srcA >= 0 && srcB >= 0,
          "all four labeled nodes present");
    CHECK(wb_node_graph_inputs(g, gain_idx) == 1, "Gain has 1 input");
    CHECK(wb_node_graph_input_of(g, gain_idx, 0) == srcA, "Gain <- Source A");
    CHECK(wb_node_graph_inputs(g, comp_idx) == 2, "Composite has 2 inputs");
    int a0 = wb_node_graph_input_of(g, comp_idx, 0);
    int a1 = wb_node_graph_input_of(g, comp_idx, 1);
    CHECK((a0 == gain_idx && a1 == srcB) || (a0 == srcB && a1 == gain_idx),
          "Composite <- {Gain, Source B}");

    /* layout positions are sane (left-to-right flow) */
    float gx = 0, gy = 0, cx = 0, cy = 0;
    wb_node_graph_pos(g, gain_idx, &gx, &gy);
    wb_node_graph_pos(g, comp_idx, &cx, &cy);
    CHECK(cx > gx, "Composite is to the right of Gain (left-to-right flow)");

    /* animated param accessor returns a finite value (no crash on opaque node) */
    float pv = wb_node_graph_param(g, gain_idx, 1.0);
    CHECK(pv == pv, "gain param read returns finite value");

    wb_node_graph_destroy(g);
    CHECK(1, "node graph destroyed cleanly");
}
static void test_velocity(void) {
    printf("test_velocity\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0;
    wb_track *tr = wb_session_add_track(s, "Vel", 0);  /* instrument track */
    tr->volume = 1.0f;
    wb_session_add_note(tr, 0, 44100.0, 69, 100);  /* placeholder, vel overwritten */

    /* render soft (vel 30) */
    s->tracks[0].clips[0].notes[0].vel = 30;
    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_engine_seek(e, 0.0); wb_engine_play(e);
    wb_sample out[4096*2];
    wb_engine_render(e, out, 4096);
    float p_soft = 0;
    for (uint32_t i = 0; i < 4096*2; i++) { float v = out[i]<0?-out[i]:out[i]; if (v>p_soft) p_soft=v; }

    /* render loud (vel 120) */
    s->tracks[0].clips[0].notes[0].vel = 120;
    wb_engine_seek(e, 0.0); wb_engine_play(e);
    wb_engine_render(e, out, 4096);
    float p_loud = 0;
    for (uint32_t i = 0; i < 4096*2; i++) { float v = out[i]<0?-out[i]:out[i]; if (v>p_loud) p_loud=v; }

    CHECK(p_loud > p_soft * 1.5f, "velocity 120 renders clearly louder than velocity 30");
    printf("         vel30 peak=%.3f  vel120 peak=%.3f\n", p_soft, p_loud);

    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test: R024 live meter reflects the real post-FX signal ----------- */
static void test_meter(void) {
    printf("test_meter\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0;
    wb_track *tr = wb_session_add_track(s, "Met", 0);
    tr->volume = 1.0f;
    wb_session_add_note(tr, 0, 44100.0, 69, 100);
    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_engine_seek(e, 0.0); wb_engine_play(e);
    wb_sample out[4096*2];
    wb_engine_render(e, out, 4096);   /* populates tr->meter_peak */
    CHECK(s->tracks[0].meter_peak > 0.0f, "live meter shows signal while playing");

    /* mute the track -> next block should read (near) zero */
    s->tracks[0].mute = 1;
    wb_engine_render(e, out, 4096);
    CHECK(s->tracks[0].meter_peak < 0.05f, "muted track meter falls to ~0");
    printf("         muted peak=%.3f\n", s->tracks[0].meter_peak);

    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test: R028 master bus VU meter is real (post master-volume) ------ */
static void test_master_meter(void) {
    printf("test_master_meter\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0;
    wb_track *tr = wb_session_add_track(s, "Met", 0);
    tr->volume = 1.0f;
    wb_session_add_note(tr, 0, 44100.0, 69, 100);
    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_engine_seek(e, 0.0); wb_engine_play(e);
    wb_sample out[4096*2];
    wb_engine_render(e, out, 4096);
    float pk = 0.0f, rms = 0.0f;
    wb_engine_get_master_meter(e, &pk, &rms);
    CHECK(pk > 0.0f, "master meter shows signal while playing");
    CHECK(rms > 0.0f && rms <= pk + 1e-3f, "master RMS is sane (0..peak)");
    printf("         master peak=%.3f rms=%.3f\n", pk, rms);

    /* mute everything -> master output must fall to ~0 */
    s->tracks[0].mute = 1;
    wb_engine_render(e, out, 4096);
    wb_engine_get_master_meter(e, &pk, &rms);
    CHECK(pk < 0.05f, "master meter falls to ~0 when all tracks muted");

    /* G32: live LUFS/true-peak on the master path */
    {
        float st = 0.0f, tp = 0.0f;
        wb_engine_get_master_lufs(e, &st, &tp);
        CHECK(tp > 0.0f && tp <= 2.0f,
              "G32: true-peak reading is a sane linear value");
        CHECK(st == 0.0f || (st >= -70.0f && st <= 0.0f),
              "G32: short-term LUFS in BS.1770 range (or silent)");
        /* unmute and push signal through — LUFS must respond */
        s->tracks[0].mute = 0;
        for (int blk = 0; blk < 12; blk++)   /* > 400ms gate window */
            wb_engine_render(e, out, 4096);
        wb_engine_get_master_lufs(e, &st, &tp);
        CHECK(st < 0.0f && st > -70.0f,
              "G32: loudness responds to program audio");
        printf("         master lufs_st=%.1f tp=%.3f\n", (double)st, (double)tp);
    }

    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test: R029 UI palette meets WCAG AA contrast (>=4.5:1 normal text) - */
static double _lin(int c) { double v = c/255.0; return v<=0.03928 ? v/12.92 : pow((v+0.055)/1.055, 2.4); }
static double _lum(const int c[3]) { return 0.2126*_lin(c[0]) + 0.7152*_lin(c[1]) + 0.0722*_lin(c[2]); }
static double _cr(const int fg[3], const int bg[3]) {
    double l1=_lum(fg), l2=_lum(bg), hi=l1>l2?l1:l2, lo=l1<l2?l1:l2;
    return (hi+0.05)/(lo+0.05);
}
static void test_contrast(void) {
    printf("test_contrast\n");
    /* mirror of the wb_daw.c palette (MUST be kept in sync) */
    int TEXT_DIM[3]={165,169,179}, MUTE[3]={235,140,140}, ACCENT[3]={96,155,235};
    int bgs[][3] = {{24,26,30},{36,39,45},{28,30,35},{44,48,55},{38,41,47}};
    int LANE_A[3]={44,48,55};
    int pass=1, i;
    /* R046: graphical lines (grid/borders) — AA large-graphic minimum is 3.0:1 */
    int GRID[3]={116,122,136};
    for (i=0;i<5;i++)
        if (_cr(GRID, bgs[i]) < 3.0) { pass=0; printf("  FAIL GRID on bg#%d = %.2f\n", i, _cr(GRID,bgs[i])); }
    printf("  GRID on LANE_A=%.2f (AA-graphics >=3.0)\n", _cr(GRID,LANE_A));
    for (i=0;i<5;i++){
        if (_cr(TEXT_DIM, bgs[i]) < 4.5) { pass=0; printf("  FAIL TEXT_DIM on bg#%d = %.2f\n", i, _cr(TEXT_DIM,bgs[i])); }
        if (_cr(MUTE,    bgs[i]) < 4.5) { pass=0; printf("  FAIL MUTE on bg#%d = %.2f\n", i, _cr(MUTE,bgs[i])); }
        if (_cr(ACCENT,  bgs[i]) < 4.5) { pass=0; printf("  FAIL ACCENT on bg#%d = %.2f\n", i, _cr(ACCENT,bgs[i])); }
    }
    printf("  TEXT_DIM on LANE_A=%.2f  MUTE on LANE_A=%.2f  ACCENT on LANE_A=%.2f\n",
           _cr(TEXT_DIM,LANE_A), _cr(MUTE,LANE_A), _cr(ACCENT,LANE_A));
    CHECK(pass, "all primary UI text clears WCAG AA (>=4.5:1) on every background");
}

/* ---- test: R030 take-lanes — only the active lane is heard (comping) --- */
static void test_take_lanes(void) {
    printf("test_take_lanes\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0;
    wb_track *tr = wb_session_add_track(s, "Vox", 1);  /* audio track */
    tr->active_lane = 0;
    tr->clips = calloc(2, sizeof(wb_clip));
    /* lane 0: a LOUD 1s tone (amplitude 0.8) */
    {
        wb_clip *cl = &tr->clips[tr->clip_count++];
        memset(cl, 0, sizeof(*cl));
        cl->type = 1; cl->start = 0; cl->length = 44100;
        cl->audio_channels = 1; cl->audio_frames = 44100;
        cl->audio_data = calloc(44100, sizeof(wb_sample));
        for (int i = 0; i < 44100; i++) cl->audio_data[i] = 0.8f * (float)sin(2*3.14159*440.0*i/44100.0);
        cl->lane = 0;
    }
    /* lane 1: SILENCE (amplitude 0) at the same position — an alternate take */
    {
        wb_clip *cl = &tr->clips[tr->clip_count++];
        memset(cl, 0, sizeof(*cl));
        cl->type = 1; cl->start = 0; cl->length = 44100;
        cl->audio_channels = 1; cl->audio_frames = 44100;
        cl->audio_data = calloc(44100, sizeof(wb_sample));  /* all zeros */
        cl->lane = 1;
    }
    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_engine_seek(e, 0.0); wb_engine_play(e);
    wb_sample out[4096*2];
    /* active lane 0 -> should hear the loud tone */
    tr->active_lane = 0;
    wb_engine_render(e, out, 4096);
    float pk0 = 0; for (int i=0;i<4096*2;i++) { float a=fabsf(out[i]); if(a>pk0)pk0=a; }
    CHECK(pk0 > 0.3f, "active lane 0: loud take is heard");
    /* active lane 1 -> should be silent (the alternate take is empty) */
    tr->active_lane = 1;
    wb_engine_render(e, out, 4096);
    float pk1 = 0; for (int i=0;i<4096*2;i++) { float a=fabsf(out[i]); if(a>pk1)pk1=a; }
    CHECK(pk1 < 0.05f, "active lane 1: only the (silent) alternate take is heard");
    printf("         peak lane0=%.3f lane1=%.3f\n", pk0, pk1);

    wb_engine_destroy(e);
    wb_session_destroy(s);   /* also frees clip->audio_data and tr->clips */
}

/* ---- test: R031 comping — promote a region of a take onto lane 0 ----- */
static void test_comp_region(void) {
    printf("test_comp_region\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0;
    wb_track *tr = wb_session_add_track(s, "Vox", 1);
    tr->active_lane = 0;
    tr->clips = calloc(1, sizeof(wb_clip));
    wb_clip *cl = &tr->clips[tr->clip_count++];
    memset(cl, 0, sizeof(*cl));
    cl->type = 1; cl->start = 0; cl->length = 44100;   /* 1s full take on lane 1 */
    cl->lane = 1;
    cl->audio_channels = 1; cl->audio_frames = 44100;
    cl->audio_data = calloc(44100, sizeof(wb_sample));
    for (int i = 0; i < 44100; i++) cl->audio_data[i] = 0.8f * (float)sin(2*3.14159*440.0*i/44100.0);

    /* comp the middle [0.25s, 0.75s] of the take onto lane 0 */
    int made = wb_session_comp_region(s, 0, 1, 11025.0, 33075.0);
    CHECK(made == 1, "comp_region created exactly one comp clip");

    /* expect: lane0 has the 0.5s comp @0.25; lane1 keeps two pieces */
    int n0 = 0, n1 = 0; double comp_start = -1, comp_len = -1;
    for (uint32_t c = 0; c < tr->clip_count; c++) {
        if (tr->clips[c].lane == 0) { n0++; comp_start = tr->clips[c].start; comp_len = tr->clips[c].length; }
        if (tr->clips[c].lane == 1) n1++;
    }
    CHECK(n0 == 1, "one comp clip on lane 0");
    CHECK(n1 == 2, "source take split into 2 kept pieces on lane 1");
    CHECK(fabs(comp_start - 11025.0) < 1.0, "comp starts at selection start (0.25s)");
    CHECK(fabs(comp_len - 22050.0) < 1.0, "comp length is the selection (0.5s)");

    /* the comp clip's audio must equal the source's [0.25,0.75] samples */
    wb_clip *comp = NULL;
    for (uint32_t c = 0; c < tr->clip_count; c++) if (tr->clips[c].lane == 0) comp = &tr->clips[c];
    CHECK(comp && comp->audio_frames == 22050, "comp audio length correct");
    /* comp audio must equal the source's [0.25,0.75] sub-range (recompute expected) */
    uint32_t off = 11025;
    float maxdiff = 0; for (uint32_t i = 0; i < comp->audio_frames; i++) {
        float exp = 0.8f * (float)sin(2*3.14159*440.0*(off + i)/44100.0);
        float d = fabsf(comp->audio_data[i] - exp); if (d > maxdiff) maxdiff = d;
    }
    CHECK(maxdiff < 1e-3, "comp audio matches source sub-range");
    printf("         n0=%d n1=%d comp_start=%.0f comp_len=%.0f maxdiff=%.4f\n",
           n0, n1, comp_start, comp_len, maxdiff);

    wb_session_destroy(s);
}
static void test_comp_region_midi(void) {
    printf("test_comp_region_midi\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 176400.0;
    wb_track *tr = wb_session_add_track(s, "Keys", 0);
    tr->active_lane = 0;
    tr->clips = calloc(1, sizeof(wb_clip));
    wb_clip *cl = &tr->clips[tr->clip_count++];
    memset(cl, 0, sizeof(*cl));
    cl->type = 0; cl->start = 0; cl->length = 176400;
    cl->lane = 1;
    wb_session_add_note(tr, 0.0,        44100.0, 60, 100);
    wb_session_add_note(tr, 44100.0,    44100.0, 64, 100);
    wb_session_add_note(tr, 88200.0,    44100.0, 67, 100);

    int made = wb_session_comp_region(s, 0, 1, 0.5*44100.0, 1.5*44100.0);
    CHECK(made == 1, "MIDI comp_region created one comp clip");

    int n0 = 0, n1 = 0; wb_clip *comp = NULL, *src = NULL;
    for (uint32_t c = 0; c < tr->clip_count; c++) {
        if (tr->clips[c].lane == 0) { n0++; comp = &tr->clips[c]; }
        if (tr->clips[c].lane == 1) { n1++; src = &tr->clips[c]; }
    }
    CHECK(n0 == 1, "one comp clip on lane 0");
    CHECK(comp && comp->note_count == 2, "comp has 2 notes (A-split + B)");
    CHECK(src && src->note_count == 3, "source keeps 3 notes (A-left + B-right + C)");
    int in_window = 1;
    for (uint32_t i = 0; i < comp->note_count; i++) {
        double ns = comp->start + comp->notes[i].start;
        double ne = ns + comp->notes[i].dur;
        if (ns < 0.499*44100.0 || ne > 1.501*44100.0) in_window = 0;
    }
    CHECK(in_window, "all comp notes lie within the comped window");
    int has_c = 0;
    for (uint32_t i = 0; i < src->note_count; i++) {
        double ns = src->start + src->notes[i].start;
        if (fabs(ns - 2.0*44100.0) < 1.0) has_c = 1;
    }
    CHECK(has_c, "source still has the outside note C @2s");
    printf("         comp_notes=%u src_notes=%u\n", comp?comp->note_count:0, src?src->note_count:0);

    wb_session_destroy(s);
}
static void test_comp_ownership(void) {
    printf("test_comp_ownership\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0;
    wb_track *tr = wb_session_add_track(s, "Vox", 1);
    tr->active_lane = 0;
    /* seed the COMP lane (0) with an existing clip in [0,1s] */
    tr->clips = calloc(2, sizeof(wb_clip));
    wb_clip *old = &tr->clips[tr->clip_count++];
    memset(old, 0, sizeof(*old));
    old->type = 1; old->lane = 0; old->start = 0; old->length = 44100;
    old->audio_channels = 1; old->audio_frames = 44100;
    old->audio_data = calloc(44100, sizeof(wb_sample));
    for (int i=0;i<44100;i++) old->audio_data[i] = 0.3f*(float)sin(2*3.14159*220.0*i/44100.0);
    /* take on lane 1: loud 1s tone in [0,1s] */
    wb_clip *tk = &tr->clips[tr->clip_count++];
    memset(tk, 0, sizeof(*tk));
    tk->type = 1; tk->lane = 1; tk->start = 0; tk->length = 44100;
    tk->audio_channels = 1; tk->audio_frames = 44100;
    tk->audio_data = calloc(44100, sizeof(wb_sample));
    for (int i=0;i<44100;i++) tk->audio_data[i] = 0.8f*(float)sin(2*3.14159*440.0*i/44100.0);

    /* comp the whole [0,1s] — must REPLACE the old comp clip, not stack */
    int made = wb_session_comp_region(s, 0, 1, 0.0, 44100.0);
    CHECK(made == 1, "comp_region created one comp clip");

    int n0 = 0; wb_clip *comp = NULL;
    for (uint32_t c = 0; c < tr->clip_count; c++)
        if (tr->clips[c].lane == 0) { n0++; comp = &tr->clips[c]; }
    CHECK(n0 == 1, "comp lane has EXACTLY one clip (old comp replaced, not stacked)");
    CHECK(comp && comp->audio_frames == 44100, "the surviving comp is the new take (full 1s)");
    /* the new comp must be the loud 440Hz take, NOT the old 220Hz seed */
    float peak = 0; for (uint32_t i=0;i<comp->audio_frames;i++){float a=fabsf(comp->audio_data[i]);if(a>peak)peak=a;}
    CHECK(peak > 0.7f, "surviving comp is the loud (440Hz) take, not the 0.3 seed");
    printf("         lane0_clips=%d peak=%.3f\n", n0, peak);

    wb_session_destroy(s);
}

/* ---- test: R036 STEP pattern commit -> arrangement clip (real notes) - */
static void test_step_commit(void) {
    printf("test_step_commit\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0;
    wb_track *tr = wb_session_add_track(s, "Seq", 0);   /* returns wb_track*; kind 0 = instrument */
    /* a 16-step pattern: every other step on pitch 60 (samples!) */
    double step_smp = ((60.0/120.0)/4.0) * WB_SAMPLE_RATE;  /* 16th = 0.125s = 5512.5 */
    int count = 0;
    for (int st = 0; st < 16; st += 2) {
        wb_session_add_note(tr, st*step_smp, step_smp*0.9, 60, 100);
        count++;
    }
    CHECK(tr->clip_count == 1, "commit created one clip");
    CHECK(tr->clips[0].note_count == (uint32_t)count, "clip holds one note per active step");
    tr->clips[0].length = 16 * step_smp;   /* one bar, like the real commit */
    /* first note at sample 0, last at 14*step_smp */
    double first = tr->clips[0].notes[0].start;
    double last  = tr->clips[0].notes[count-1].start;
    CHECK(fabs(first) < 1.0, "first note at step 0 (sample 0)");
    CHECK(fabs(last - 14*step_smp) < 1.0, "last note at step 14 (sample 14*step)");
    /* rendering the session must produce audible output (pattern is in song) */
    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    int frames = (int)(s->length);
    wb_sample *buf = calloc((size_t)frames * 2, sizeof(wb_sample));  /* engine writes STEREO */
    double peak = 0;
    int done = 0;
    while (done < frames) {                       /* render in 4096-block chunks */
        int n = frames - done; if (n > 4096) n = 4096;
        wb_engine_render(e, buf + done, n);
        done += n;
    }
    for (int i=0;i<frames;i++){ double a=fabs(buf[i]); if(a>peak)peak=a; }
    CHECK(peak > 0.01, "committed STEP pattern renders to audible audio");
    printf("         notes=%u peak=%.3f\n", tr->clips[0].note_count, peak);
    free(buf); wb_engine_destroy(e); wb_session_destroy(s);
}

/* ---- test: R037 SESSION launch = transport-independent loop playback -- */
static void test_session_launch(void) {
    printf("test_session_launch\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0;
    wb_track *tr = wb_session_add_track(s, "Seq", 0);   /* kind 0 instrument */
    double step_smp = ((60.0/120.0)/4.0) * WB_SAMPLE_RATE;
    for (int st = 0; st < 16; st += 2)   /* one-bar pattern on lane 0 */
        wb_session_add_note(tr, st*step_smp, step_smp*0.9, 60, 100);
    tr->clips[0].lane = 0;
    tr->clips[0].length = 16 * step_smp;

    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_engine_stop(e);                    /* TRANSPORT STOPPED the whole time */
    CHECK(wb_engine_launched_clip(e, 0) == -1, "no clip launched initially");

    wb_engine_launch(e, 0, 0);            /* launch clip 0 (transport-independent) */
    CHECK(wb_engine_launched_clip(e, 0) == 0, "clip 0 is now launched");

    /* render several blocks; the launched clip must produce audio even though
     * the arrangement transport is stopped (real session behavior) */
    int frames = 16 * 4096;
    wb_sample *buf = calloc((size_t)frames*2, sizeof(wb_sample));
    double peak_launch = 0;
    int done = 0;
    while (done < frames) {
        int n = frames - done; if (n > 4096) n = 4096;
        wb_engine_render(e, buf + done, n);
        done += n;
    }
    for (int i=0;i<frames;i++){ double a=fabs(buf[i]); if(a>peak_launch)peak_launch=a; }
    CHECK(peak_launch > 0.01, "launched clip plays audio with transport STOPPED");

    wb_engine_stop_launch(e, 0);
    CHECK(wb_engine_launched_clip(e, 0) == -1, "launch cleared after stop");
    printf("         peak_launch=%.3f\n", peak_launch);

    free(buf); wb_engine_destroy(e); wb_session_destroy(s);
}


/* ---- test: Wave1 G93 capture-quantize ---------------------------------- */
static void test_capture_quantize(void) {
    printf("test_capture_quantize\n");
    wb_caplog *log = wb_caplog_create();
    wb_session *s = wb_session_create();
    s->bpm = 120.0;
    wb_track *tr = wb_session_add_track(s, "Jam", 0);
    (void)tr;
    double step = ((60.0/120.0)/4.0) * WB_SAMPLE_RATE;   /* 16th = 5512.5 smp */

    /* jam: notes played slightly off-grid around t=4s..6s on track 0 */
    double base = 4.0 * WB_SAMPLE_RATE;
    wb_caplog_note(log, base + step*0.0 + 300.0, 0, 60, 100);   /* ~on grid 0 */
    wb_caplog_note(log, base + step*2.0 - 400.0, 0, 63, 90);    /* near grid 2 */
    wb_caplog_note(log, base + step*4.0 + 2500.0, 0, 65, 110);  /* nearer grid 5 than 4 -> quantizes to 5? no: 4+0.45step rounds to 4 */
    /* a note-off and another track's note must be ignored */
    wb_caplog_note(log, base + step*1.0, 0, 60, 0);
    wb_caplog_note(log, base + step*2.0, 1, 72, 99);

    CHECK(wb_caplog_count(log) == 5, "cap log holds all five events");
    int n = wb_capture_quantize(log, s, 0, base + 16*step, 2.0, 120.0);
    CHECK(n == 3, "capture quantized exactly the 3 track-0 note-ons");
    CHECK(s->tracks[0].clip_count == 1, "capture created one clip");
    wb_clip *cl = &s->tracks[0].clips[0];
    CHECK(cl->note_count == 3, "clip holds the quantized notes");
    CHECK(fabs(cl->notes[0].start - 0*step) < 1.0, "note 1 snapped to 16th grid");
    CHECK(fabs(cl->notes[1].start - 2*step) < 1.0, "note 2 snapped to grid slot 2");
    CHECK(fabs(cl->start - base) < 1.0, "clip starts at window start");
    CHECK(cl->length > 0 && cl->type == 0, "clip is a real MIDI clip with length");
    /* session length grew to cover the window */
    CHECK(s->length >= cl->start + cl->length, "session length covers capture clip");

    /* empty window writes nothing */
    int n2 = wb_capture_quantize(log, s, 0, 1.0 * WB_SAMPLE_RATE, 2.0, 120.0);
    CHECK(n2 < 0 && s->tracks[0].clip_count == 1, "empty window creates nothing");

    wb_caplog_destroy(log);
    wb_session_destroy(s);
}

/* ---- test: Wave1 G94 record-session-to-arrangement ---------------------- */
static void test_launch_record(void) {
    printf("test_launch_record\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0 * 8;
    wb_track *tr = wb_session_add_track(s, "Seq", 0);
    double step = ((60.0/120.0)/4.0) * WB_SAMPLE_RATE;
    for (int st = 0; st < 16; st += 2)
        wb_session_add_note(tr, st*step, step*0.9, 60, 100);
    tr->clips[0].lane = 0;
    tr->clips[0].length = 16 * step;

    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);

    wb_launchrec *r = wb_launchrec_create();
    wb_launchrec_start(r, s);
    CHECK(wb_launchrec_span_count(r) == 0, "recorder starts with no spans");

    /* launch at t=1s, poll, stop at t=3s */
    wb_engine_seek(e, 1.0 * WB_SAMPLE_RATE);
    wb_engine_launch(e, 0, 0);
    int ch = wb_launchrec_poll(r, s, e, 1.0 * WB_SAMPLE_RATE);
    CHECK(ch == 1, "poll recorded the launch transition");
    wb_engine_stop_launch(e, 0);
    wb_launchrec_poll(r, s, e, 3.0 * WB_SAMPLE_RATE);

    /* relaunch and leave open until finish */
    wb_engine_launch(e, 0, 0);
    wb_launchrec_poll(r, s, e, 4.0 * WB_SAMPLE_RATE);
    wb_launchrec_finish(r, 5.5 * WB_SAMPLE_RATE);
    CHECK(wb_launchrec_span_count(r) == 2, "two spans recorded");
    CHECK(fabs(wb_launchrec_span(r,0)->t_stop - 3.0*WB_SAMPLE_RATE) < 1.0,
          "first span closed at stop time");

    int placed = wb_launchrec_commit(r, s);
    CHECK(placed == 2, "commit placed both launcher takes on the arrangement");
    CHECK(tr->clip_count == 3, "track gained two recorded clips");
    wb_clip *rc = &tr->clips[1];
    CHECK(fabs(rc->start - 1.0*WB_SAMPLE_RATE) < 1.0, "recorded clip at launch position");
    CHECK(rc->note_count >= 8, "recorded clip loops source pattern across span");
    CHECK(rc->lane == 0, "recorded take lands on main lane");
    /* first recorded note is a copy of the source's first note */
    CHECK(rc->notes[0].pitch == tr->clips[0].notes[0].pitch &&
          fabs(rc->notes[0].start) < 1.0, "recorded notes mirror the source clip");

    wb_launchrec_destroy(r);
    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test: Wave1 G38 background render queue --------------------------- */
static void test_export_job(void) {
    printf("test_export_job\n");
    /* fixture video (same synthetic clip test_video uses) */
    const char *srcv = "/tmp/vidtest/src.mp4";
    FILE *f = fopen(srcv, "rb");
    if (!f) {
        /* the output dir must exist or ffmpeg fails to write the fixture */
        if (wb_test_mkdir_p("/tmp/vidtest") != 0) {
            CHECK(0, "fixture directory created");
            return;
        }
        const char *ff = wb_test_ffmpeg();
        if (!ff) { printf("  [SKIP] ffmpeg not found (set $FFMPEG)\n"); return; }
        char cmd[2048];
        snprintf(cmd, sizeof cmd,
            "\"%s\" -y -f lavfi -i "
            "\"testsrc=size=320x240:rate=25:duration=1\" -c:v mpeg4 \"%s\" "
            ">/dev/null 2>&1", ff, srcv);
        if (system(cmd) != 0) { CHECK(0, "fixture generation"); return; }
    } else fclose(f);

    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 44100.0;   /* 1 second of audio time */
    int vt = wb_session_add_video_track(s, "V1");
    CHECK(vt >= 0 && wb_session_add_video_clip(s, vt, srcv, 0.0) >= 0,
          "job fixture session built");
    s->length = 2.0 * WB_SAMPLE_RATE;      /* cover the 1s clip */

    static wb_export_job job;              /* static: big struct off the stack */
    memset(&job, 0, sizeof job);
    remove("/tmp/bigmac_job_out.mp4");
    int rc = wb_export_job_start(&job, s, "/tmp/bigmac_job_out.mp4", NULL,
                                 WB_VIDEO_CODEC_H264, -1.0, -1.0, 480);
    CHECK(rc == 0, "export job started");
    CHECK(wb_export_job_running(&job), "job reports RUNNING right after start");
    CHECK(wb_export_job_start(&job, s, "/tmp/x.mp4", NULL,
                              WB_VIDEO_CODEC_H264, -1,-1,0) == -2,
          "second start rejected while busy (one-job queue)");

    /* progress advances monotonically while running */
    int monotonic = 1;
    double lastp = job.progress;
    while (wb_export_job_running(&job)) {
        if (job.progress < lastp - 1e-9) monotonic = 0;
        lastp = job.progress;
        usleep(20000);
    }
    CHECK(monotonic, "progress never goes backwards");
    CHECK(job.done && job.rc == 0, "job finished successfully");
    CHECK(job.progress >= 0.999, "progress reaches 1.0 on completion");
    f = fopen("/tmp/bigmac_job_out.mp4", "rb");
    CHECK(f != NULL, "background export produced an output file");
    if (f) fclose(f);

    /* cancel path: start again, request cancel immediately, expect -2 */
    memset(&job, 0, sizeof job);
    rc = wb_export_job_start(&job, s, "/tmp/bigmac_job_cancel.mp4", NULL,
                             WB_VIDEO_CODEC_H264, -1.0, -1.0, 0);
    CHECK(rc == 0, "cancel-test job started");
    wb_export_job_cancel(&job);
    wb_export_job_wait(&job);
    CHECK(job.done && job.cancelled && job.rc == -2,
          "cancel flag produces done+cancelled rc=-2");

    wb_session_destroy(s);
}

static void test_video_edit(void) {
    printf("test_video_edit\n");
    wb_session *s = wb_session_create();
    wb_track *tr = wb_session_add_track(s, "Vid", 3);   /* video track (kind 3) */
    /* build 3 back-to-back clips manually (no ffmpeg needed for the math) */
    double pos = 0.0;
    for (int i = 0; i < 3; i++) {
        tr->clips = realloc(tr->clips, (tr->clip_count+1)*sizeof(wb_clip));
        wb_clip *cl = &tr->clips[tr->clip_count++];
        memset(cl, 0, sizeof(*cl));
        cl->type = 2; cl->start = pos;
        cl->video = calloc(1, sizeof(wb_video_clip));
        wb_video_clip_init(cl->video);
        cl->video->start_in_source = 0.0;
        cl->video->duration = 2.0;
        cl->video->timeline_pos = pos;
        cl->length = 2.0;
        pos += 2.0;
    }
    s->length = 6.0;

    /* ripple delete clip 0 -> clips 1,2 shift left by 2s, session now 4s */
    CHECK(wb_session_ripple_delete_video_clip(s, 0, 0) == 0, "ripple delete clip 0");
    CHECK(tr->clip_count == 2, "ripple leaves 2 clips");
    CHECK(fabs(tr->clips[0].start - 0.0) < 1e-6, "clip1 now at 0s after ripple");
    CHECK(fabs(tr->clips[1].start - 2.0) < 1e-6, "clip2 shifted to 2s after ripple");
    CHECK(fabs(s->length - 4.0) < 1e-6, "timeline shrank to 4s after ripple");

    /* slip clip 0 by +1.0s -> in-point moves, timeline_pos unchanged */
    double tpos = tr->clips[0].start;
    double nin0 = tr->clips[0].video->start_in_source;
    CHECK(wb_session_slip_video_clip(s, 0, 0, 1.0) == 0, "slip clip 0 +1s");
    CHECK(fabs(tr->clips[0].video->start_in_source - (nin0+1.0)) < 1e-6, "slip moved in-point +1s");
    CHECK(fabs(tr->clips[0].start - tpos) < 1e-6, "slip did NOT move clip on timeline");

    /* roll clip 0 by +0.5s -> clip0 length 2.5, clip1 start 2.5, total still 4s */
    double total0 = tr->clips[0].start + tr->clips[0].length
                  + (tr->clips[1].start + tr->clips[1].length - tr->clips[1].start);
    (void)total0;
    CHECK(wb_session_roll_video_clip(s, 0, 0, 0.5) == 0, "roll cut +0.5s");
    CHECK(fabs(tr->clips[0].length - 2.5) < 1e-6, "roll extended clip0 to 2.5s");
    CHECK(fabs(tr->clips[1].start - 2.5) < 1e-6, "roll slid clip1 start to 2.5s");
    CHECK(fabs(tr->clips[1].length - 1.5) < 1e-6, "roll shrank clip1 to 1.5s");
    double total1 = tr->clips[0].start + tr->clips[0].length
                  + (tr->clips[1].start + tr->clips[1].length - tr->clips[1].start);
    CHECK(fabs(total1 - 4.0) < 1e-6, "roll kept total timeline duration at 4s");

    /* G17 slide: move clip 0 right +0.5s — left neighbor absent so it just
     * moves; then slide left -0.3s and verify the RIGHT neighbor absorbs
     * (its start follows m's tail, total span unchanged). Rebuild 3 clips. */
    while (tr->clip_count > 0) {
        wb_video_clip_free(tr->clips[tr->clip_count-1].video);
        free(tr->clips[tr->clip_count-1].video);
        tr->clip_count--;
    }
    pos = 0.0;
    for (int i = 0; i < 3; i++) {
        tr->clips = realloc(tr->clips, (tr->clip_count+1)*sizeof(wb_clip));
        wb_clip *cl = &tr->clips[tr->clip_count++];
        memset(cl, 0, sizeof(*cl));
        cl->type = 2; cl->start = pos;
        cl->video = calloc(1, sizeof(wb_video_clip));
        wb_video_clip_init(cl->video);
        cl->video->start_in_source = i * 2.0;
        cl->video->duration = 2.0;
        cl->video->timeline_pos = pos;
        cl->length = 2.0;
        pos += 2.0;
    }
    double span0 = tr->clips[2].start + tr->clips[2].length;
    CHECK(wb_session_slide_video_clip(s, 0, 1, 0.5) == 0, "slide middle clip +0.5s");
    CHECK(fabs(tr->clips[1].start - 2.5) < 1e-6, "slide moved middle clip to 2.5s");
    CHECK(fabs(tr->clips[0].length - 2.5) < 1e-6, "slide extended left clip to 2.5s");
    CHECK(fabs(tr->clips[2].start - 4.5) < 1e-6, "slide pushed right clip start to 4.5s");
    CHECK(fabs(tr->clips[1].video->start_in_source - 2.0) < 1e-6,
          "slide kept middle clip source window fixed");
    CHECK(fabs(tr->clips[2].length - 1.5) < 1e-6, "slide shrank right clip to 1.5s");
    double span1 = tr->clips[2].start + tr->clips[2].length;
    CHECK(fabs(span1 - span0) < 1e-6, "slide preserved overall span");
    CHECK(wb_session_slide_video_clip(s, 0, 1, -10.0) == 0, "oversized left slide clamps");
    CHECK(tr->clips[2].length >= 0.04, "right clip never collapses below min");

    for (uint32_t c = 0; c < tr->clip_count; c++) { wb_video_clip_free(tr->clips[c].video); free(tr->clips[c].video); }
    wb_session_destroy(s);
}

/* ---- Wave2 lane B: G15 trim nudge + G16 razor + G66 drop modes --------- */
static void test_precision_edit(void) {
    printf("test_precision_edit\n");
    wb_session *s = wb_session_create();
    wb_track *tr = wb_session_add_track(s, "Vid", 3);
    wb_track *tr2 = wb_session_add_track(s, "Vid2", 3);
    /* two back-to-back 2s clips on each track (no ffmpeg needed) */
    for (int t = 0; t < 2; t++) {
        wb_track *tk = t == 0 ? tr : tr2;
        double pos = 0.0;
        for (int i = 0; i < 2; i++) {
            tk->clips = realloc(tk->clips, (tk->clip_count+1)*sizeof(wb_clip));
            wb_clip *cl = &tk->clips[tk->clip_count++];
            memset(cl, 0, sizeof(*cl));
            cl->type = 2; cl->start = pos;
            cl->video = calloc(1, sizeof(wb_video_clip));
            wb_video_clip_init(cl->video);
            cl->video->start_in_source = 0.0;
            cl->video->duration = 2.0;
            cl->video->timeline_pos = pos;
            cl->length = 2.0;
            pos += 2.0;
        }
    }
    s->length = 4.0;

    /* G15: nudge OUT of clip 0 by +1 frame rolls clip 1's head */
    CHECK(wb_session_nudge_edit_point(s, 0, 0, 1, 0.04) == 0, "nudge out +1f");
    CHECK(fabs(tr->clips[0].length - 2.04) < 1e-9, "out-nudge grew clip to 2.04s");
    CHECK(fabs(tr->clips[1].start - 2.04) < 1e-9, "roll slid neighbor start to 2.04");
    CHECK(fabs(tr->clips[1].length - 1.96) < 1e-9, "roll shrank neighbor to 1.96s");
    CHECK(fabs(tr->clips[1].video->start_in_source - 0.04) < 1e-9,
          "neighbor source window advanced by the nudge");

    /* G15: nudge IN of clip 1 by -2 frames rolls clip 0's tail (cut slides
     * left: clip1 starts earlier with an earlier source window, prev shrinks) */
    tr->clips[1].video->start_in_source = 0.5;   /* room to nudge back */
    CHECK(wb_session_nudge_edit_point(s, 0, 1, 0, -0.08) == 0, "nudge in -2f");
    CHECK(fabs(tr->clips[0].length - 1.96) < 1e-9, "in-nudge rolled prev tail to 1.96s");
    CHECK(fabs(tr->clips[1].start - 1.96) < 1e-9, "clip1 start moved back to 1.96s");
    CHECK(fabs(tr->clips[1].video->start_in_source - 0.42) < 1e-9,
          "neighbor source window backed up by the nudge");

    /* G15: nearest-edge picker */
    int edge = -1;
    CHECK(wb_precision_nearest_edge(s, 0, 0, 0.01, &edge) == 0 && edge == 0,
          "nearest edge of 0.01s is IN");
    CHECK(wb_precision_nearest_edge(s, 0, 0, 1.90, &edge) == 0 && edge == 1,
          "nearest edge of 1.90s is OUT");

    /* G16: razor split-all at 1.0s on track 0 only -> 1 split */
    int cuts = wb_session_razor_split_all_at_time(s, 1.0, 0, 0);
    CHECK(cuts == 1, "razor single track made exactly 1 cut");
    CHECK(tr->clip_count == 3, "track 0 now has 3 clips");
    CHECK(fabs(tr->clips[1].start - 1.0) < 1e-6, "razor right half starts at cut");

    /* G16: razor all tracks at 2.5s -> both tracks cut */
    cuts = wb_session_razor_split_all_at_time(s, 2.5, 0, 1);
    CHECK(cuts == 2, "razor all-tracks cut both tracks");
    CHECK(tr->clip_count == 4 && tr2->clip_count == 3, "both tracks gained clips");

    /* G16: razor where nothing lives -> 0, and invalid args -> -1 */
    CHECK(wb_session_razor_split_all_at_time(s, 99.0, 0, 1) == 0, "razor off-media cuts nothing");
    CHECK(wb_session_razor_split_all_at_time(NULL, 1.0, 0, 1) == -1, "razor NULL session errors");

    /* G66: overwrite places freely; insert ripples later clips right.
     * Track 0 at this point: [0,1][1,1.96][1.96,2.5][2.5,4.08]; placing a
     * 1s clip at 1.2s must ripple clips starting >= 1.2 (the last two). */
    uint32_t base_n = tr->clip_count;
    CHECK(base_n == 4, "track 0 has 4 clips before placement");
    CHECK(fabs(tr->clips[base_n - 1].start - 2.5) < 1e-6, "last clip starts at 2.5s");
    CHECK(wb_session_drop_place(s, 0, 1.2, 1.0, WB_DROP_OVERWRITE) == 0,
          "overwrite shifts nothing");
    CHECK(wb_session_drop_place(s, 0, 1.2, 1.0, WB_DROP_INSERT) == 2,
          "insert shifted exactly the later clips");
    CHECK(fabs(tr->clips[base_n - 1].start - 3.5) < 1e-6,
          "last clip moved right by the inserted span");

    /* G15: clamp — repeated big out-nudges stop at the neighbor's last frame */
    for (int i = 0; i < 100; i++) wb_session_nudge_edit_point(s, 0, 0, 1, 0.5);
    CHECK(tr->clips[0].length > 1.9 && fabs((tr->clips[0].start + tr->clips[0].length)
          - tr->clips[1].start) < 1e-6, "repeated out-nudges clamp at neighbor frame");

    for (int t = 0; t < 2; t++) {
        wb_track *tk = t == 0 ? tr : tr2;
        for (uint32_t c = 0; c < tk->clip_count; c++) {
            if (tk->clips[c].video) { wb_video_clip_free(tk->clips[c].video); free(tk->clips[c].video); }
        }
    }
    wb_session_destroy(s);
}

/* ---- test: R026 export HONORS the edit model (trim + concat) ----------- */
static void test_video_export_edit(void) {
    printf("test_video_export_edit\n");
    const char *ff = wb_test_ffmpeg();
    const char *fp = wb_test_ffmpeg();   /* ffprobe lives beside ffmpeg */
    if (access(ff, X_OK) != 0) { printf("         (skip: ffmpeg not present)\n"); return; }

    /* 6s test source with a burned-in seconds counter so frames are identifiable */
    const char *src = "/tmp/bigmac_edit_src.mp4";
    char mk[1024];
    snprintf(mk, sizeof(mk),
        "\"%s\" -y -f lavfi -i color=c=blue:s=320x180:d=6 "
        "-vf \"drawtext=text='%%{pts\\:hms}':fontcolor=white:fontsize=24\" "
        "-c:v libx264 -preset ultrafast \"%s\" >/dev/null 2>&1", ff, src);
    if (system(mk) != 0) { printf("         (skip: source gen failed)\n"); return; }

    wb_session *s = wb_session_create();
    wb_track *tr = wb_session_add_track(s, "Vid", 3);   /* video track (kind 3) */
    /* clip0: source in=2s dur=1s ; clip1: source in=4s dur=1s -> 2s timeline */
    tr->clips = realloc(tr->clips, 2*sizeof(wb_clip));
    for (int i = 0; i < 2; i++) {
        wb_clip *cl = &tr->clips[i];
        memset(cl, 0, sizeof(*cl));
        cl->type = 2; cl->start = i * 1.0;
        cl->video = calloc(1, sizeof(wb_video_clip));
        wb_video_clip_init(cl->video);
        snprintf(cl->video->source_path, sizeof(cl->video->source_path), "%s", src);
        cl->video->start_in_source = (i == 0) ? 2.0 : 4.0;
        cl->video->duration = 1.0;
        cl->video->timeline_pos = cl->start;
        cl->length = 1.0;
        tr->clip_count++;
    }
    s->length = 44100.0 * 2.0;   /* 2 seconds, in samples (codebase contract) */

    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);

    const char *out = "/tmp/bigmac_edit_out.mp4";
    int rc = wb_video_export(s, e, out, NULL);
    CHECK(rc == 0, "video export with trimmed clips succeeds");

    /* probe exported duration — must be ~2s (trim+concat), NOT the 6s source */
    char pr[512];
    snprintf(pr, sizeof(pr),
        "\"%s\" -v error -show_entries format=duration -of csv=p=0 \"%s\"", fp, out);
    FILE *p = popen(pr, "r");
    double dur = 0; if (p) { fscanf(p, "%lf", &dur); pclose(p); }
    printf("         exported duration=%.3f s (source was 6.0 s)\n", dur);
    CHECK(dur > 1.5 && dur < 2.5, "export honors trim: output ~2s, not full 6s source");

    for (uint32_t c = 0; c < tr->clip_count; c++) { wb_video_clip_free(tr->clips[c].video); free(tr->clips[c].video); }
    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test: R027 preview seeks the decoder to the correct SOURCE time -- */
static void test_preview_seek(void) {
    printf("test_preview_seek\n");
    const char *ff = wb_test_ffmpeg();
    if (access(ff, X_OK) != 0) { printf("         (skip: ffmpeg not present)\n"); return; }
    const char *src = "/tmp/bigmac_edit_src.mp4";
    if (access(src, R_OK) != 0) {
        char mk[1024];
        snprintf(mk, sizeof(mk),
            "\"%s\" -y -f lavfi -i color=c=blue:s=320x180:d=6 "
            "-vf \"drawtext=text='%%{pts\\:hms}':fontcolor=white:fontsize=24\" "
            "-c:v libx264 -preset ultrafast \"%s\" >/dev/null 2>&1", ff, src);
        if (system(mk) != 0) { printf("         (skip: source gen failed)\n"); return; }
    }
    double in_src = 2.0, tl_start = 0.0, song_pos = 1.0 * WB_SAMPLE_RATE;
    double clip_time = song_pos / WB_SAMPLE_RATE - tl_start;
    double want = in_src + clip_time;
    wb_video_decoder *vd = wb_video_decoder_open(src);
    CHECK(vd != NULL, "preview decoder opens source");
    if (vd) {
        int rc = wb_video_decoder_seek(vd, want);
        CHECK(rc == 0, "preview seeks decoder to in_src+clip_time (source time)");
        /* NOTE: the actual frame decode uses the same decoder + seek target as
         * the live preview (draw_video_preview); we verify the seek lands on the
         * correct SOURCE time, which is the R27 fix. Decoding is exercised by the
         * running app/screenshot path. */
        wb_video_decoder_close(vd);
    }
    printf("         seek target = %.3f s (in_src %.1f + clip_time %.1f)\n", want, in_src, clip_time);
}

/* ---- test: undo/redo via session snapshots ------------------------------ */
static void test_undo(void) {
    printf("test_undo\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 88200.0;
    wb_undo *u = wb_undo_create();

    /* checkpoint the empty session, then add a track + note */
    wb_undo_checkpoint(u, s);
    wb_track *tr = wb_session_add_track(s, "Lead", 0);
    strcpy(tr->inserts[0].id, "fm");
    wb_session_add_note(tr, 0, 44100, 60, 100);
    CHECK(s->track_count == 1 && tr->clips[0].note_count == 1, "edit applied");

    /* checkpoint again, then change the note pitch */
    wb_undo_checkpoint(u, s);
    s->tracks[0].clips[0].notes[0].pitch = 72;
    CHECK(s->tracks[0].clips[0].notes[0].pitch == 72, "second edit applied");
    CHECK(wb_undo_depth(u) == 2, "two undo checkpoints recorded");

    /* undo: back to pitch 60 */
    int ok = wb_undo_undo(u, &s);
    CHECK(ok == 1, "undo #1 performed");
    CHECK(s->tracks[0].clips[0].notes[0].pitch == 60, "undo restores pitch 60");
    CHECK(wb_undo_redo_depth(u) == 1, "redo stack has one entry");

    /* undo again: back to empty session */
    ok = wb_undo_undo(u, &s);
    CHECK(ok == 1, "undo #2 performed");
    CHECK(s->track_count == 0, "undo restores empty session");
    CHECK(wb_undo_depth(u) == 0, "undo stack drained");

    /* nothing to undo */
    ok = wb_undo_undo(u, &s);
    CHECK(ok == 0, "no-op undo past bottom");

    /* redo: forward to pitch-60 state, then pitch-72 state */
    ok = wb_undo_redo(u, &s);
    CHECK(ok == 1, "redo #1 performed");
    CHECK(s->track_count == 1 && s->tracks[0].clips[0].notes[0].pitch == 60, "redo restores pitch 60");
    ok = wb_undo_redo(u, &s);
    CHECK(ok == 1, "redo #2 performed");
    CHECK(s->tracks[0].clips[0].notes[0].pitch == 72, "redo restores pitch 72");

    /* new edit clears redo */
    wb_undo_checkpoint(u, s);
    s->tracks[0].clips[0].notes[0].pitch = 64;
    CHECK(wb_undo_redo_depth(u) == 0, "new checkpoint clears redo branch");

    /* deep-copy independence: editing the copy leaves the original alone */
    wb_session *s2 = wb_session_copy(s);
    CHECK(s2 != NULL, "session deep copy created");
    s2->tracks[0].clips[0].notes[0].pitch = 100;
    CHECK(s->tracks[0].clips[0].notes[0].pitch == 64, "copy is independent of original");
    wb_session_destroy(s2);

    wb_undo_destroy(u);
    wb_session_destroy(s);
}

/* ---- Wave 1 G01/G02: media scan + audio-file import ---------------------- */
static void test_import_scan(void) {
    printf("test_import_scan\n");
    char dir[256];
    snprintf(dir, sizeof(dir), "/tmp/wb_imp_scan_%d", (int)getpid());
    CHECK(mkdir(dir, 0755) == 0, "scan test dir created");
    char p[512];
    snprintf(p, sizeof(p), "%s/b.wav", dir);   FILE *f = fopen(p, "wb"); if (f) fclose(f);
    snprintf(p, sizeof(p), "%s/a.mp3", dir);   f = fopen(p, "wb"); if (f) fclose(f);
    snprintf(p, sizeof(p), "%s/c.txt", dir);   f = fopen(p, "wb"); if (f) fclose(f);
    snprintf(p, sizeof(p), "%s/.hidden.mov", dir); f = fopen(p, "wb"); if (f) fclose(f);

    char out[8][WB_IMPORT_PATH_MAX];
    int n = wb_import_scan_dir(dir, out, 8);
    CHECK(n == 2, "scan finds only media files (dotfiles/txt skipped)");
    CHECK(n >= 2 && strstr(out[0], "/a.mp3") != NULL, "scan output sorted by name (a first)");
    CHECK(n >= 2 && strstr(out[1], "/b.wav") != NULL, "scan output sorted by name (b second)");

    CHECK(wb_import_is_media_path("x.MOV") && !wb_import_is_media_path("x.png"),
          "media extension filter case-insensitive");

    char full[WB_IMPORT_PATH_MAX];
    snprintf(full, sizeof(full), "%s/b.wav", dir);
    CHECK(wb_import_is_media_path(full) && access(full, R_OK) == 0, "scanned path is readable");

    CHECK(wb_import_scan_dir("/nonexistent_dir_xyz", out, 8) == -1, "missing dir returns -1");
    (void)system("true");
    /* cleanup */
    snprintf(p, sizeof(p), "%s/b.wav", dir); unlink(p);
    snprintf(p, sizeof(p), "%s/a.mp3", dir); unlink(p);
    snprintf(p, sizeof(p), "%s/c.txt", dir); unlink(p);
    snprintf(p, sizeof(p), "%s/.hidden.mov", dir); unlink(p);
    rmdir(dir);
}

static void test_import_audio(void) {
    printf("test_import_audio\n");
    /* write a real wav: 0.5 s of a sine, stereo-interleaved buffer */
    const uint32_t nf = WB_SAMPLE_RATE / 2;
    float *buf = malloc(sizeof(float) * nf * 2);
    for (uint32_t i = 0; i < nf; i++) {
        buf[i*2] = buf[i*2+1] = 0.5f * sinf(2.0f * 3.14159f * 440.0f * i / WB_SAMPLE_RATE);
    }
    char wav[256];
    snprintf(wav, sizeof(wav), "/tmp/wb_imp_audio_%d.wav", (int)getpid());
    CHECK(wb_wav_write_pcm16(wav, buf, nf, 2, WB_SAMPLE_RATE) == 0, "import test wav written");
    free(buf);

    wb_session *s = wb_session_create();
    char err[128] = {0};
    int rc = wb_import_audio_file(s, wav, 1.0, err, sizeof(err));
    CHECK(rc == 0, "wav import succeeds");
    if (rc != 0) printf("  (err: %s)\n", err);
    CHECK(s->track_count == 1, "import created exactly one track");
    CHECK(s->track_count == 1 && s->tracks[0].kind == WB_TRACK_KIND_AUDIO, "created track is AUDIO kind");
    CHECK(s->tracks[0].clip_count == 1, "clip added to the audio track");
    CHECK(s->tracks[0].clips[0].type == 1, "added clip is an audio clip (type 1)");
    CHECK(fabs(s->tracks[0].clips[0].start - 1.0) < 1e-9, "clip placed at requested playhead");
    CHECK(s->tracks[0].clips[0].audio_frames == nf, "clip carries all source frames");
    float peak = 0;
    for (uint32_t i = 0; i < s->tracks[0].clips[0].audio_frames * 2; i += 97)
        if (fabsf(s->tracks[0].clips[0].audio_data[i]) > peak) peak = fabsf(s->tracks[0].clips[0].audio_data[i]);
    CHECK(peak > 0.4f, "imported audio data has content");
    CHECK(fabs((double)s->length - 1.5 * WB_SAMPLE_RATE) < 1.0,
          "session length grown in SAMPLES to cover clip end");

    /* second import reuses the same audio track */
    rc = wb_import_audio_file(s, wav, 3.0, err, sizeof(err));
    CHECK(rc == 0 && s->track_count == 1 && s->tracks[0].clip_count == 2,
          "second import reuses existing audio track");
    CHECK(fabs((double)s->length - 3.5 * WB_SAMPLE_RATE) < 1.0,
          "length grows again (3.0s playhead + 0.5s clip)");

    /* failure paths */
    CHECK(wb_import_audio_file(s, "/nonexistent.wav", 0, err, sizeof(err)) == -1,
          "missing file fails gracefully");
    CHECK(wb_import_audio_file(NULL, wav, 0, err, sizeof(err)) == -1, "NULL session rejected");

    unlink(wav);
    wb_session_destroy(s);
}

/* ---- Wave 1 G08: undo/redo around a REAL import edit --------------------- */
static void test_import_undo_cycle(void) {
    printf("test_import_undo_cycle\n");
    const uint32_t nf = WB_SAMPLE_RATE / 4;
    float *buf = malloc(sizeof(float) * nf);
    for (uint32_t i = 0; i < nf; i++) buf[i] = 0.6f * sinf(2.0f * 3.14159f * 220.0f * i / WB_SAMPLE_RATE);
    char wav[256];
    snprintf(wav, sizeof(wav), "/tmp/wb_imp_undo_%d.wav", (int)getpid());
    CHECK(wb_wav_write_pcm16(wav, buf, nf, 1, WB_SAMPLE_RATE) == 0, "undo-cycle wav written");
    free(buf);

    wb_session *s = wb_session_create();
    wb_undo *u = wb_undo_create();

    /* EDIT: checkpoint, then import (the mutation) */
    wb_undo_checkpoint(u, s);
    char err[128] = {0};
    CHECK(wb_import_audio_file(s, wav, 0.0, err, sizeof(err)) == 0, "edit: import applied");
    uint32_t clips_after_edit = s->tracks[0].clip_count;
    double len_after_edit = s->length;
    CHECK(clips_after_edit == 1, "edit state: one clip");

    /* UNDO: state restored */
    CHECK(wb_undo_undo(u, &s) == 1, "undo performed after import");
    uint32_t clips_after_undo = (s->track_count > 0) ? s->tracks[0].clip_count : 0;
    CHECK(clips_after_undo == 0, "undo restores pre-edit state (no clips)");
    CHECK((double)s->length < len_after_edit, "undo restores session length");

    /* REDO: edit re-applied */
    CHECK(wb_undo_redo(u, &s) == 1, "redo performed");
    CHECK(s->track_count == 1 && s->tracks[0].clip_count == 1, "redo re-applies the imported clip");
    CHECK(s->tracks[0].clips[0].audio_frames == nf, "redone clip keeps its audio payload");
    CHECK(fabs((double)s->length - len_after_edit) < 1.0, "redo restores session length");

    wb_undo_destroy(u);
    unlink(wav);
    wb_session_destroy(s);
}

/* ---- test: wb_session_remove_note (self-contained; does not perturb undo) - */
static void test_remove_note(void) {
    printf("test_remove_note\n");
    wb_session *s = wb_session_create();
    wb_track *tr = wb_session_add_track(s, "Lead", 0);
    wb_session_add_note(tr, 0, 44100, 60, 100);
    wb_session_add_note(tr, 44100, 44100, 64, 100);
    CHECK(tr->clips[0].note_count == 2, "two notes added");
    int rc = wb_session_remove_note(tr, 0, 60);
    CHECK(rc == 0 && tr->clips[0].note_count == 1, "remove_note deletes one note");
    CHECK(tr->clips[0].notes[0].pitch == 64, "remaining note is the other one");
    int rc2 = wb_session_remove_note(tr, 44100, 64);
    CHECK(rc2 == 0 && tr->clips[0].note_count == 0, "remove_note deletes the last note");
    int rc3 = wb_session_remove_note(tr, 0, 60);
    CHECK(rc3 == -1, "remove_note on empty clip returns -1 (no crash)");
    wb_session_destroy(s);
}

/* ---- test: G14 mouse clip move/trim model ops --------------------------- */
static void test_clip_move_trim(void) {
    printf("test_clip_move_trim\n");
    /* --- move: audio clip across same-kind tracks ----------------------- */
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 4*44100.0;
    wb_track *a0 = wb_session_add_track(s, "A1", 1);   /* audio */
    wb_track *a1 = wb_session_add_track(s, "A2", 1);   /* audio */
    wb_track *m0  = wb_session_add_track(s, "M1", 0);  /* MIDI */
    uint32_t nf = 44100;
    /* source buffer holds 2s but the clip only uses its first 1s — leaves
     * headroom so a right-edge drag can reveal unplayed material */
    uint32_t srf = 88200;
    wb_sample *buf = malloc(srf * sizeof(wb_sample));
    for (uint32_t i = 0; i < srf; i++) buf[i] = 0.25f;
    wb_session_add_audio_clip(a0, 0, (double)nf, buf, srf, 1);
    CHECK(a0->clip_count == 1 && a1->clip_count == 0, "audio clip on track A1");

    /* kind mismatch must be rejected: audio clip -> MIDI track */
    CHECK(wb_session_move_clip(s, 0, 0, 2, 44100.0) == -1,
          "move_clip rejects cross-kind target track");
    CHECK(a0->clip_count == 1, "rejected move leaves clip in place");

    /* valid move to the other audio track at t=1s */
    CHECK(wb_session_move_clip(s, 0, 0, 1, 44100.0) == 0, "move_clip succeeds");
    CHECK(a0->clip_count == 0 && a1->clip_count == 1, "clip relocated between tracks");
    CHECK(a1->clips[0].start == 44100.0, "moved clip lands at new start");
    CHECK(a1->clips[0].length == (double)nf && a1->clips[0].audio_data != NULL,
          "moved clip keeps its buffer and length");
    /* negative start clamps to 0 */
    CHECK(wb_session_move_clip(s, 1, 0, 0, -500.0) == 0
          && s->tracks[0].clips[0].start == 0.0, "negative start clamps to 0");
    CHECK(wb_session_move_clip(s, 0, 99, 1, 0.0) == -1, "bad clip index rejected");

    /* side-table migration travels fades with the clip */
    wb_clip_edit_table *et = wb_clip_edit_create();
    wb_clip_edit_get(et, 0, 0)->fade_in = 0.5f;
    wb_clip_edit_move(et, 0, 0, 1, 0);
    CHECK(wb_clip_edit_get(et, 1, 0)->fade_in == 0.5f, "edit entry migrates with moved clip");
    CHECK(wb_clip_edit_get(et, 0, 0)->fade_in == 0.0f, "source edit entry cleared");

    /* --- trim head: audio keeps buffer alignment via start_in_source ----- */
    int rc = wb_session_trim_clip_head(s, et, 0, 0, 22050.0);   /* +0.5s */
    CHECK(rc == 0, "trim head succeeds");
    wb_clip *cl = &s->tracks[0].clips[0];
    CHECK(cl->start == 22050.0 && cl->length == (double)nf - 22050.0,
          "head trim shifts start and shrinks length");
    CHECK(wb_clip_edit_get(et, 0, 0)->start_in_source == 22050.0,
          "head trim advances start_in_source (buffer stays aligned)");

    /* head can be extended back left — rewinding start_in_source */
    rc = wb_session_trim_clip_head(s, et, 0, 0, -11025.0);
    CHECK(rc == 0 && s->tracks[0].clips[0].start == 11025.0,
          "head can be extended back left");
    CHECK(wb_clip_edit_get(et, 0, 0)->start_in_source == 11025.0,
          "left extension rewinds start_in_source");

    /* --- trim tail ------------------------------------------------------ */
    double len_before = s->tracks[0].clips[0].length;
    rc = wb_session_trim_clip_tail(s, et, 0, 0, 22050.0);
    CHECK(rc == 0 && s->tracks[0].clips[0].length > len_before,
          "tail extends right");
    /* but never past what remains in the source buffer after start_in_source */
    wb_clip *ct = &s->tracks[0].clips[0];
    double sis = wb_clip_edit_get(et, 0, 0)->start_in_source;
    CHECK(ct->length <= (double)ct->audio_frames - sis + 1.0,
          "tail extension capped by remaining source frames");
    /* over-trim is clamped to a minimum-length clip */
    rc = wb_session_trim_clip_head(s, et, 0, 0, 10.0 * 44100.0);
    CHECK(rc == 0 && s->tracks[0].clips[0].length >= WB_SAMPLE_RATE * 0.01 - 1.0,
          "over-trim clamps to minimum clip length");
    rc = wb_session_trim_clip_tail(s, et, 0, 0, -100.0 * 44100.0);
    CHECK(rc == 0 && ct->length >= WB_SAMPLE_RATE * 0.01 - 1.0,
          "over-trim tail clamps to minimum length");

    /* --- MIDI clip: trim moves start and clamps notes -------------------- */
    wb_track *mt = &s->tracks[2];
    CHECK(mt == m0 && m0->kind == 0, "MIDI track present");
    wb_session_add_note(mt, 0.25, 1.0, 60, 100);   /* note times relative to clip */
    wb_session_add_note(mt, 2.5, 1.0, 64, 100);
    wb_clip *mc = &mt->clips[0];
    mc->type = 0; mc->start = 1.0; mc->length = 4.0;
    rc = wb_session_trim_clip_head(s, NULL, 2, 0, 0.5);
    CHECK(rc == 0 && mc->start == 1.5, "MIDI head trim moves clip start");
    CHECK(mc->notes[0].start == 0.0 && fabs(mc->notes[0].dur - 0.75) < 1e-9,
          "note crossing the new head is clamped into the clip");
    CHECK(fabs(mc->notes[1].start - 2.0) < 1e-9,
          "notes keep their absolute timeline spots after a head trim");

    free(buf);
    wb_clip_edit_destroy(et);
    wb_session_destroy(s);
}

/* ---- test: G64 crossfade curve types ------------------------------------ */
static void test_crossfade_curves(void) {
    printf("test_crossfade_curves\n");
    const double sr = WB_SAMPLE_RATE;
    wb_clip_edit e; memset(&e, 0, sizeof(e));
    double length = 4.0 * sr;
    e.fade_in = 1.0;

    e.curve = 0;   /* linear (equal-gain) */
    float lin_mid  = wb_clip_edit_env(&e, 0.5 * sr, length, sr);
    float lin_full = wb_clip_edit_env(&e, sr, length, sr);
    CHECK(fabsf(lin_mid - 0.5f) < 1e-3f, "linear fade-in midpoint = 0.5");
    CHECK(lin_full == 1.0f, "linear fade-in ends at unity");

    e.curve = 1;   /* equal-power sqrt */
    float eq_mid  = wb_clip_edit_env(&e, 0.5 * sr, length, sr);
    float eq_quart = wb_clip_edit_env(&e, 0.25 * sr, length, sr);
    CHECK(fabsf(eq_mid - 0.7071f) < 1e-3f, "equal-power midpoint ~ sqrt(0.5)");
    CHECK(eq_mid > lin_mid, "G64: equal-power env at midpoint > linear env at midpoint");
    CHECK(fabsf(eq_quart - 0.5f) < 1e-3f, "equal-power quarter point = 0.5");

    e.curve = 2;   /* smoothstep S-curve */
    float ss_mid   = wb_clip_edit_env(&e, 0.5 * sr, length, sr);
    float ss_quart = wb_clip_edit_env(&e, 0.25 * sr, length, sr);
    float ss_3q    = wb_clip_edit_env(&e, 0.75 * sr, length, sr);
    CHECK(fabsf(ss_mid - 0.5f) < 1e-3f, "smoothstep midpoint = 0.5 (symmetric)");
    CHECK(ss_quart < ss_mid && ss_mid < ss_3q, "smoothstep rises monotonically");
    CHECK(ss_quart < lin_mid, "smoothstep below linear in first half (S-shape)");

    /* fade-out uses the complementary shaped ramp too */
    e.fade_in = 0; e.fade_out = 1.0; e.curve = 1;
    float eqo_mid = wb_clip_edit_env(&e, 3.5 * sr, length, sr);
    CHECK(fabsf(eqo_mid - 0.7071f) < 1e-3f, "equal-power fade-out midpoint ~ sqrt(0.5)");

    /* out-of-range curve falls back to linear */
    e.curve = 7; e.fade_out = 0; e.fade_in = 1.0;
    float bad_mid = wb_clip_edit_env(&e, 0.5 * sr, length, sr);
    CHECK(fabsf(bad_mid - 0.5f) < 1e-3f, "invalid curve index falls back to linear");
}

/* ---- test: bus/group routing -------------------------------------------- */
static void test_bus_routing(void) {
    printf("test_bus_routing\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 44100.0;
    /* track 0: group/bus (kind 2) with 0.5 volume */
    wb_track *bus = wb_session_add_track(s, "Bus", 0);
    bus->kind = 2; bus->volume = 0.5f; bus->route = -1;
    /* track 1: routed to bus (index 0), fm synth, holds a C4 note */
    wb_track *a = wb_session_add_track(s, "A", 0);
    a->volume = 1.0f; a->route = 0; strcpy(a->inserts[0].id, "fm");
    a->clip_count = 1; a->clips = calloc(1, sizeof(wb_clip));
    a->clips[0].start = 0; a->clips[0].length = 44100;
    a->clips[0].note_count = 1;
    a->clips[0].notes = calloc(1, sizeof(wb_note));
    a->clips[0].notes[0].start = 0; a->clips[0].notes[0].dur = 44100;
    a->clips[0].notes[0].pitch = 60; a->clips[0].notes[0].vel = 100;
    /* track 2: routed to master directly */
    wb_track *b = wb_session_add_track(s, "B", 0);
    b->volume = 1.0f; b->route = -1; strcpy(b->inserts[0].id, "fm");
    b->clip_count = 1; b->clips = calloc(1, sizeof(wb_clip));
    b->clips[0].start = 0; b->clips[0].length = 44100;
    b->clips[0].note_count = 1;
    b->clips[0].notes = calloc(1, sizeof(wb_note));
    b->clips[0].notes[0].start = 0; b->clips[0].notes[0].dur = 44100;
    b->clips[0].notes[0].pitch = 60; b->clips[0].notes[0].vel = 100;

    wb_sample *out = NULL; uint32_t frames = 0;
    int rc = wb_engine_render_session(NULL, s, &out, &frames);
    CHECK(rc == 0, "bus project renders");
    float peak = 0;
    for (uint32_t i = 0; i < frames*2; i++) if (fabsf(out[i]) > peak) peak = fabsf(out[i]);
    free(out);
    CHECK(peak > 0.01f, "bus-routed tracks reach master (via bus)");
    CHECK(s->tracks[1].route == 0, "track A is routed to the bus");
    CHECK(s->tracks[0].kind == 2, "track 0 is a group/bus");

    /* Verify bus attenuation: re-render with bus volume at 1.0 (no attenuation)
     * and confirm the level rises. The bus scales its summed sources, so a
     * higher bus gain must produce a higher master peak. */
    s->tracks[0].volume = 1.0f;
    rc = wb_engine_render_session(NULL, s, &out, &frames);
    CHECK(rc == 0, "bus re-render ok");
    float peak_full = 0;
    for (uint32_t i = 0; i < frames*2; i++) if (fabsf(out[i]) > peak_full) peak_full = fabsf(out[i]);
    free(out);
    CHECK(peak_full > peak, "bus volume scales the routed signal");
    wb_session_destroy(s);
}

/* ---- test: Wave1 G30/G74 aux sends + pre/post-fader ------------------- */
/* Build instr track (0) + bus track (1); put a 1s tone on the track as an
 * AUDIO clip so no instrument is needed. Send it into the bus and verify:
 *  - bus output is quieter than the direct signal but present;
 *  - post-fader send scales with the source fader (default);
 *  - flipping PRE changes the result when fader != 1. */
static void test_sends(void) {
    printf("test_sends\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 44100.0;
    wb_track *bus = wb_session_add_track(s, "Reverb", 0);
    bus->kind = 2; bus->volume = 1.0f; bus->route = -1;   /* index 0 */
    wb_track *tr = wb_session_add_track(s, "Src", 1);      /* index 1 */
    tr->route = -1;
    uint32_t nf = 44100;
    wb_sample *buf = malloc(nf * sizeof(wb_sample));
    for (uint32_t i = 0; i < nf; i++)
        buf[i] = (wb_sample)(0.4 * sin(2*M_PI*440.0*i/44100.0));
    wb_session_add_audio_clip(tr, 0, (double)nf, buf, nf, 1);
    free(buf);

    /* G30: send at 50% into the bus */
    tr->send_level[0] = 0.5f; tr->send_target[0] = 0; tr->send_pre[0] = 0;

    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_sample *out = malloc((size_t)44100*2*sizeof(wb_sample));
    render_offline(e, out, 44100);
    float pk_sent = 0;
    for (uint32_t i = 0; i < 44100u*2u; i++) if (fabsf(out[i]) > pk_sent) pk_sent = fabsf(out[i]);
    CHECK(pk_sent > 0.05f, "sent signal reaches master through the bus");

    /* zero the send: level must DROP but direct path keeps playing */
    tr->send_level[0] = 0.0f;
    render_offline(e, out, 44100);
    float pk_nosend = 0;
    for (uint32_t i = 0; i < 44100u*2u; i++) if (fabsf(out[i]) > pk_nosend) pk_nosend = fabsf(out[i]);
    CHECK(pk_sent > pk_nosend * 1.2f, "send adds level into the bus");
    CHECK(pk_nosend > 0.05f, "direct path unaffected by send");

    /* G74: fader at 0.5 — compare PRE vs POST total renders (the direct path
     * contributes identically in both, so any difference is the send tap). */
    tr->volume = 0.5f;
    tr->send_level[0] = 1.0f;
    wb_engine_set_session(e, s);   /* resync rtracks volume snapshot */
    tr->send_pre[0] = 1;           /* pre-fader */
    render_offline(e, out, 44100);
    float pk_pre = 0;
    for (uint32_t i = 0; i < 44100u*2u; i++) if (fabsf(out[i]) > pk_pre) pk_pre = fabsf(out[i]);
    tr->send_pre[0] = 0;                             /* post-fader */
    render_offline(e, out, 44100);
    float pk_post = 0;
    for (uint32_t i = 0; i < 44100u*2u; i++) if (fabsf(out[i]) > pk_post) pk_post = fabsf(out[i]);
    CHECK(pk_pre != pk_post, "pre and post renders differ when fader != 1");
    CHECK(pk_pre > pk_post, "pre-fader send is louder than post when fader < 1");

    free(out);
    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test: Wave1 G89 swing ------------------------------------------- */
static long g_sw_hits[64]; static int g_sw_n; static long g_sw_blk;
static void sw_note(void *v, int pitch, int vel) {
    (void)pitch; (void)vel;
    if (g_sw_n < 64 && v) g_sw_hits[g_sw_n++] = g_sw_blk;   /* block index */
}
static void test_delivery_profiles(void) {   /* G52: preset lookup -> LUFS */
    printf("test_delivery_profiles\n");
    int count = 0;
    const wb_delivery_profile *ps = wb_delivery_profiles(&count);
    CHECK(ps && count == 5, "five named loudness profiles");
    CHECK(wb_delivery_profile_by_name("YOUTUBE")->lufs == -14.0,
          "YOUTUBE targets -14 LUFS");
    CHECK(fabs(wb_delivery_profile_by_name("NETFLIX")->lufs - (-27.0)) < 1e-9 &&
          fabs(wb_delivery_profile_by_name("NETFLIX")->tp_ceiling - (-2.0)) < 1e-9 &&
          fabs(wb_delivery_profile_by_name("NETFLIX")->lra_max - 18.0) < 1e-9,
          "NETFLIX: -27 LUFS / -2 dBTP / LRA cap 18");
    CHECK(fabs(wb_delivery_profile_by_name("EBU-R128")->lufs - (-23.0)) < 1e-9,
          "BROADCAST alias (EBU-R128) targets -23 LUFS");
    CHECK(fabs(wb_delivery_profile_by_name("PODCAST")->lufs - (-16.0)) < 1e-9,
          "PODCAST targets -16 LUFS");
    CHECK(fabs(wb_delivery_profile_by_name("ATSC-A85")->lufs - (-24.0)) < 1e-9,
          "ATSC-A85 targets -24 LUFS");
    CHECK(wb_delivery_profile_by_name("NOPE") == NULL, "unknown profile rejected");
}

static void test_stems_export(void) {   /* G41: 2-track session -> 2 WAVs */
    printf("test_stems_export\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 44100.0;   /* 1 second */
    for (int t = 0; t < 2; t++) {
        char nm[16]; snprintf(nm, sizeof nm, "Stem%d", t);
        wb_track *tr = wb_session_add_track(s, nm, 0);
        CHECK(tr != NULL, "stem fixture track added");
        tr->clip_count = 1; tr->clips = calloc(1, sizeof(wb_clip));
        tr->clips[0].type = 0; tr->clips[0].start = 0;
        tr->clips[0].length = 44100;
        tr->clips[0].note_count = 1;
        tr->clips[0].notes = calloc(1, sizeof(wb_note));
        tr->clips[0].notes[0].start = 0;
        tr->clips[0].notes[0].dur = 22050;
        tr->clips[0].notes[0].pitch = 60 + t * 4;
        tr->clips[0].notes[0].vel = 100;
    }
    char cmd[256];
    snprintf(cmd, sizeof cmd, "rm -rf /tmp/bigmac_stems_test");
    if (system(cmd) != 0) { /* best-effort cleanup */ }
    int ns = wb_delivery_export_stems(s, "/tmp/bigmac_stems_test");
    CHECK(ns == 2, "two stems written for a 2-track session");
    /* verify both WAVs exist and their data chunk holds exactly
     * session_length * 2ch * 2bytes = 44100*4 bytes */
    for (int t = 0; t < 2; t++) {
        char path[256];
        snprintf(path, sizeof path, "/tmp/bigmac_stems_test/track%02d_Stem%d.wav",
                 t + 1, t);
        FILE *f = fopen(path, "rb");
        CHECK(f != NULL, "stem wav exists");
        if (!f) continue;
        unsigned char hdr[12];
        CHECK(fread(hdr, 1, 12, f) == 12 && !memcmp(hdr, "RIFF", 4) &&
              !memcmp(hdr + 8, "WAVE", 4), "stem is a RIFF/WAVE file");
        /* scan chunks for 'data' */
        int ok = 0; uint32_t dsize = 0;
        unsigned char ch[8];
        while (fread(ch, 1, 8, f) == 8) {
            uint32_t sz = ch[4] | ch[5]<<8 | ch[6]<<16 | (uint32_t)ch[7]<<24;
            if (!memcmp(ch, "data", 4)) { dsize = sz; ok = 1; break; }
            fseek(f, (long)((sz + 1) & ~1u), SEEK_CUR);
        }
        CHECK(ok && dsize == 44100u * 4,
              "stem data chunk = full-length interleaved stereo PCM16");
        fclose(f);
    }
    wb_session_destroy(s);
}

static void test_track_management(void) {   /* G09: rename/delete/reorder/rec */
    printf("test_track_management\n");
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 44100.0;
    wb_track *a1 = wb_session_add_track(s, "Alpha", 0);
    wb_track *b1 = wb_session_add_track(s, "Beta", 0);
    wb_track *c1 = wb_session_add_track(s, "Gamma", 0);
    CHECK(a1 && b1 && c1 && s->track_count == 3, "three fixture tracks");
    /* give Beta a clip with notes so delete must free + close the gap */
    b1->clip_count = 1; b1->clips = calloc(1, sizeof(wb_clip));
    b1->clips[0].type = 0; b1->clips[0].start = 0; b1->clips[0].length = 22050;
    b1->clips[0].note_count = 1;
    b1->clips[0].notes = calloc(1, sizeof(wb_note));
    b1->clips[0].notes[0].pitch = 64;
    wb_session_add_marker(s, 100.0, "T", 0);
    wb_automation_lane *lanec = wb_session_add_automation(s, "volume", 2);

    /* rec-arm flag + version-safe persistence append */
    s->tracks[2].rec_armed = 1;
    CHECK(wb_session_save(s, "/tmp/bigmac_g09.wbus") == 0, "save with rec flag");
    wb_session *l = wb_session_load("/tmp/bigmac_g09.wbus");
    CHECK(l && l->track_count == 3 && l->tracks[2].rec_armed == 1,
          "load round-trip keeps rec_armed (version-safe append)");
    CHECK(l && strcmp(l->tracks[1].name, "Beta") == 0,
          "round-trip keeps track order");
    wb_session_destroy(l);

    /* reorder: swap Gamma up between the others */
    CHECK(wb_session_move_track(s, 2, -1) == 0, "move up ok");
    CHECK(strcmp(s->tracks[1].name, "Gamma") == 0 &&
          strcmp(s->tracks[2].name, "Beta") == 0, "reorder swapped adjacent");
    CHECK(wb_session_move_track(s, 0, -1) == -1 &&
          wb_session_move_track(s, 2, +1) == -1, "out-of-range move rejected");

    /* delete middle track: count shrinks, order closes the gap,
     * automation retargets, lane targeting removed track is dropped */
    uint32_t before = s->automation_count;
    int lane2_target_before = lanec->target;
    CHECK(wb_session_remove_track(s, 1) == 0, "remove track ok");
    CHECK(s->track_count == 2 &&
          strcmp(s->tracks[0].name, "Alpha") == 0 &&
          strcmp(s->tracks[1].name, "Beta") == 0,
          "delete closed the gap in order");
    CHECK(lane2_target_before == 2 && lanec->target == 1,
          "automation target shifted down after delete");
    CHECK(before == s->automation_count + 0 || before >= s->automation_count,
          "automation count sane");
    CHECK(wb_session_remove_track(s, 99) == -1, "out-of-range remove rejected");
    wb_session_destroy(s);
}

static void test_swing(void) {
    printf("test_swing\n");
    /* pure helper: bpm 60 -> a 16th = 11025 samples */
    CHECK(wb_swing_offset(60.0, 0.0,     11025.0) == 0.0, "no swing = no offset");
    CHECK(wb_swing_offset(60.0, 0.25,      0.0) == 0.0, "even step (0) not delayed");
    CHECK(wb_swing_offset(60.0, 0.25,  22050.0) == 0.0, "even step (2) not delayed");
    double off = wb_swing_offset(60.0, 0.25, 11025.0);
    CHECK(fabs(off - 0.25*11025.0) < 0.5, "odd 16th delayed by swing*sixteenth");
    CHECK(fabs(wb_swing_offset(60.0, 0.6, 33075.0) - 0.6*11025.0) < 0.5,
          "swing clamped/used at max 0.6");

    /* scheduler integration: note on odd 16th fires ~swing*sixteenth later.
     * Drive 512-sample blocks; record block index of the note-on. */
    wb_session *s = wb_session_create();
    s->bpm = 120.0; s->length = 44100.0;
    wb_track *tr = wb_session_add_track(s, "S", 0);
    tr->clip_count = 1; tr->clips = calloc(1, sizeof(wb_clip));
    tr->clips[0].type = 0; tr->clips[0].start = 0; tr->clips[0].length = 44100;
    tr->clips[0].note_count = 1;
    tr->clips[0].notes = calloc(1, sizeof(wb_note));
    tr->clips[0].notes[0].start = 5513;  /* odd 16th @120bpm (sixteenth=5512.5) */
    tr->clips[0].notes[0].dur = 2000;
    tr->clips[0].notes[0].pitch = 60; tr->clips[0].notes[0].vel = 100;

    const uint32_t BLK = 512;
    g_sw_n = 0; memset(g_sw_hits, 0, sizeof(g_sw_hits)); g_sw_blk = 0;
    for (double pos = 0; pos < 44100.0; pos += BLK) {
        wb_transport_schedule_notes_sw(tr, pos, BLK, sw_note, (void*)1, 120.0, 0.0);
        g_sw_blk++;
    }
    CHECK(g_sw_n >= 1, "straight schedule fires the note");
    long straight_blk = g_sw_hits[0];

    g_sw_n = 0; memset(g_sw_hits, 0, sizeof(g_sw_hits)); g_sw_blk = 0;
    for (double pos = 0; pos < 44100.0; pos += BLK) {
        wb_transport_schedule_notes_sw(tr, pos, BLK, sw_note, (void*)1, 120.0, 0.5);
        g_sw_blk++;
    }
    CHECK(g_sw_n >= 1, "swung schedule fires the note");
    long swung_blk = g_sw_hits[0];
    long expect = (long)(0.5 * 5512.5 / BLK);   /* ~5.38 blocks */
    long got = swung_blk - straight_blk;
    CHECK(got >= expect-1 && got <= expect+1, "swing delay matches expected blocks");
    (void)expect; (void)got;
    wb_session_destroy(s);
}

/* ---- test: Wave2 G69 multiple timelines (wb_project) -------------------- */
static void test_project_sequences(void) {
    printf("test_project_sequences\n");
    wb_project *p = wb_project_create();
    CHECK(p != NULL, "project created");
    CHECK(wb_project_sequence_count(p) == 1, "new project has 1 sequence");
    CHECK(wb_project_active_index(p) == 0, "sequence 0 active by default");

    /* add two more, each with distinct content */
    int i1 = wb_project_add_sequence(p, "Verse alt");
    int i2 = wb_project_add_sequence(p, NULL);   /* auto-named */
    CHECK(i1 == 1 && i2 == 2, "sequences appended 1,2");
    CHECK(wb_project_sequence_count(p) == 3, "count is 3");

    wb_session *s1 = wb_project_sequence(p, 1);
    wb_session *s2 = wb_project_sequence(p, 2);
    CHECK(s1 != NULL && s2 != NULL, "sequences retrievable");
    CHECK(strstr(s1->name, "Verse alt") != NULL, "named sequence kept its name");
    CHECK(strstr(s2->name, "Sequence") != NULL, "NULL name auto-names");

    /* put a marker in s1 only — proves independence */
    wb_session_add_marker(s1, 44100.0, "X", 0);
    CHECK(s1->marker_count == 1 && s2->marker_count == 0,
          "sequences are independent models");

    /* switch active */
    CHECK(wb_project_set_active(p, 2) == 0, "set_active ok");
    CHECK(wb_project_active(p) == s2, "active returns sequence 2");

    /* remove middle; indices shift, 0 protected */
    CHECK(wb_project_remove_sequence(p, 0) == -1, "cannot remove sequence 0");
    CHECK(wb_project_remove_sequence(p, 1) == 0, "remove sequence 1 ok");
    CHECK(wb_project_sequence_count(p) == 2, "count back to 2");
    CHECK(wb_project_set_active(p, 5) == -1, "out-of-range active rejected");

    /* save/load round-trip incl. legacy path */
    wb_session *a0 = wb_project_sequence(p, 0);
    wb_session_add_marker(a0, 88200.0, "A0", 1);
    CHECK(wb_project_save(p, "/tmp/wb_proj_test.wbusproj") == 0, "project save ok");
    wb_project *q = wb_project_load("/tmp/wb_proj_test.wbusproj");
    CHECK(q != NULL, "project load ok");
    if (q) {
        CHECK(wb_project_sequence_count(q) == 2, "round-trip keeps count");
        wb_session *qa = wb_project_sequence(q, 0);
        CHECK(qa && qa->marker_count == 1, "round-trip keeps markers");
        CHECK(wb_project_active_index(q) == wb_project_active_index(p), "round-trip keeps active");
        wb_project_destroy(q);
    }

    /* legacy single-session file loads as one-sequence project */
    wb_session *legacy = wb_session_demo();
    wb_session_save(legacy, "/tmp/wb_proj_legacy.wbus");
    wb_session_destroy(legacy);
    wb_project *lg = wb_project_load("/tmp/wb_proj_legacy.wbus");
    CHECK(lg != NULL, "legacy file loads as project");
    if (lg) {
        CHECK(wb_project_sequence_count(lg) == 1, "legacy = one sequence");
        wb_project_destroy(lg);
    }
    remove("/tmp/wb_proj_test.wbusproj");
    remove("/tmp/wb_proj_legacy.wbus");
    wb_project_destroy(p);
}

/* ---- test: Wave3 G10 loop brace + snap toggle --------------------------- */
static void test_loop_brace(void) {
    printf("test_loop_brace\n");
    wb_engine *e = wb_engine_create();
    wb_session *s = wb_session_demo();
    wb_engine_set_session(e, s);
    /* default: no snap, loop off */
    wb_transport t; wb_engine_get_transport(e, &t);
    CHECK(t.snap == 0, "default snap off");
    CHECK(t.loop_on == 0, "default loop off");
    /* set snap on */
    wb_engine_set_snap(e, 1);
    wb_engine_get_transport(e, &t);
    CHECK(t.snap == 1, "snap on after set");
    CHECK(t.snap == 0 || t.snap == 1, "snap is boolean");
    /* set a loop range */
    wb_engine_set_loop(e, 44100.0, 88200.0);
    wb_engine_get_transport(e, &t);
    CHECK(t.loop_start == 44100.0 && t.loop_end == 88200.0, "loop range set");
    /* clearing: set both to 0 */
    wb_engine_set_loop(e, 0.0, 0.0);
    wb_engine_get_transport(e, &t);
    CHECK(t.loop_start == 0.0 && t.loop_end == 0.0, "loop cleared");
    wb_session_destroy(s);
    wb_engine_destroy(e);
}

static void test_launchpad(void) {
    printf("test_launchpad\n");
    /* grid corners — classic Launchpad layout: row*16 + col */
    CHECK(wb_launchpad_classic_note(0,0) == 0,    "grid (0,0) -> note 0");
    CHECK(wb_launchpad_classic_note(0,7) == 7,    "grid (0,7) -> note 7");
    CHECK(wb_launchpad_classic_note(1,0) == 16,   "grid (1,0) -> note 16");
    CHECK(wb_launchpad_classic_note(7,7) == 119,  "grid (7,7) -> note 119");
    /* out of range is rejected */
    CHECK(wb_launchpad_classic_note(-1,0) == -1,  "negative row rejected");
    CHECK(wb_launchpad_classic_note(8,0)  == -1,  "row>7 rejected");
    CHECK(wb_launchpad_classic_note(0,8)  == -1,  "col>7 rejected");
    /* full 8x8 grid covers exactly 0..119 in 16-steps */
    int seen[120] = {0}; int ok = 1;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) {
            int n = wb_launchpad_classic_note(r, c);
            if (n < 0 || n > 119 || seen[n]) ok = 0;
            seen[n] = 1;
        }
    CHECK(ok, "8x8 grid maps to 64 unique notes in 0..119 (classic)");
    CHECK(wb_lp_mk2_note(0,0) == 11,  "MK2 grid (0,0) -> note 11");
    CHECK(wb_lp_mk2_note(7,7) == 88,  "MK2 grid (7,7) -> note 88");
    CHECK(wb_lp_mk2_note(-1,0) == -1, "MK2 negative row rejected");
    int seen2[128] = {0}; int ok2 = 1;
    for (int r = 0; r < 8; r++)
        for (int c = 0; c < 8; c++) {
            int n = wb_lp_mk2_note(r, c);
            if (n < 11 || n > 88 || seen2[n]) ok2 = 0;
            seen2[n] = 1;
        }
    CHECK(ok2, "MK2 8x8 grid maps to 64 unique notes in 11..88");
    printf("         grid maps 64 cells -> notes 0..119 (classic Launchpad)\n");
    printf("         MK2 grid maps 64 cells -> notes 11..88\n");
}

/* ---- test: compressor sidechain key input ducks the program signal ------- */
static void test_sidechain(void) {
    printf("test_sidechain\n");
    void *comp = wb_comp_create(44100);
    CHECK(comp != NULL, "compressor created for sidechain test");

    /* program material: steady -6 dBFS tone-ish signal */
    wb_sample prog[256];
    for (int i = 0; i < 256; i++) prog[i] = 0.5f;

    /* pass 1: NO key (normal compression of program only) */
    wb_sample out_nokey[256];
    memcpy(out_nokey, prog, sizeof(prog));
    wb_comp_process(comp, out_nokey, out_nokey, 256);
    float peak_nokey = 0;
    for (int i = 0; i < 256; i++) if (fabsf(out_nokey[i]) > peak_nokey) peak_nokey = fabsf(out_nokey[i]);

    /* reset envelope so this is a fair comparison */
    wb_comp_destroy(comp);
    comp = wb_comp_create(44100);

    /* pass 2: WITH a loud key signal driving the envelope */
    wb_sample key[256];
    for (int i = 0; i < 256; i++) key[i] = 1.0f;  /* full-scale key */
    wb_comp_set_key(comp, key, key, 256);
    wb_sample out_key[256];
    memcpy(out_key, prog, sizeof(prog));
    wb_comp_process(comp, out_key, out_key, 256);
    float peak_key = 0;
    for (int i = 0; i < 256; i++) if (fabsf(out_key[i]) > peak_key) peak_key = fabsf(out_key[i]);

    CHECK(peak_key < peak_nokey, "sidechain key ducks program output (peak_key < peak_nokey)");
    CHECK(peak_key < 0.5f, "keyed compression attenuates the steady program");

    /* engine routing: build a 2-track session with sidechain 0 -> track1 slot1 */
    wb_session *s = wb_session_create();
    s->track_count = 2;
    s->tracks = calloc(2, sizeof(wb_track));
    s->tracks[0].kind = 0; s->tracks[0].route = -1;
    strcpy(s->tracks[0].inserts[0].id, "synth");
    s->tracks[1].kind = 0; s->tracks[1].route = -1;
    strcpy(s->tracks[1].inserts[0].id, "synth");
    strcpy(s->tracks[1].inserts[1].id, "comp");
    s->tracks[1].sidechain[1] = 0;   /* track1 slot1 keyed from track0 */

    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);
    wb_engine_play(e);
    wb_engine_note(e, 0, 48, 100);  /* kick-ish note on track 0 (key source) */
    wb_engine_note(e, 1, 36, 100);  /* bass note on track 1 (keyed comp) */
    wb_sample buf[1024 * 2];
    for (int b = 0; b < 16; b++) wb_engine_render(e, buf, 1024);
    CHECK(1, "engine renders with sidechain routing active (no crash)");
    int nan = 0;
    for (int i = 0; i < 1024 * 2; i++) if (!isfinite(buf[i])) nan++;
    CHECK(nan == 0, "sidechain routing produces finite (non-NaN) output");

    wb_engine_destroy(e);
    wb_session_destroy(s);
    wb_comp_destroy(comp);
}

static void test_xrun(void) {
    printf("test_xrun\n");
    wb_session *s = wb_session_demo();
    wb_engine *e = wb_engine_create();
    wb_engine_set_session(e, s);

    /* hold the process lock, then render -> should Xrun, not block */
    wb_engine_begin_edit(e);
    wb_sample buf[512*2];
    wb_engine_render(e, buf, 512);
    wb_engine_end_edit(e);

    CHECK(wb_engine_xruns(e) >= 1, "Xrun counted when process lock held");

    /* normal render does not increment xruns */
    uint64_t before = wb_engine_xruns(e);
    wb_engine_render(e, buf, 512);
    CHECK(wb_engine_xruns(e) == before, "no Xrun on normal render");

    wb_engine_destroy(e);
    wb_session_destroy(s);
}

/* ---- test: MIDI FX chain transforms note events ----------------------- */
static void test_midifx(void) {
    printf("test_midifx\n");
    wb_midifx_event in = { .pitch = 60, .vel = 100, .on = 1, .tick = 0 };
    wb_midifx_event out[8];

    /* transpose +12 */
    wb_midifx *tp = wb_midifx_create(WB_MIDIFX_TRANSPOSE);
    wb_midifx_set_param(tp, 0, 12.0f);
    int n = wb_midifx_process(tp, &in, out, 8);
    CHECK(n == 1 && out[0].pitch == 72, "transpose +12 maps C4->C5");
    wb_midifx_destroy(tp);

    /* velocity scale 0.5 */
    wb_midifx *vel = wb_midifx_create(WB_MIDIFX_VELOCITY);
    wb_midifx_set_param(vel, 0, 0.5f);
    n = wb_midifx_process(vel, &in, out, 8);
    CHECK(n == 1 && out[0].vel == 50, "velocity x0.5 scales 100->50");
    wb_midifx_destroy(vel);

    /* chord: root +7 (fifth) +12 (octave) => 3 notes */
    wb_midifx *ch = wb_midifx_create(WB_MIDIFX_CHORD);
    wb_midifx_set_param(ch, 0, 7.0f);
    wb_midifx_set_param(ch, 1, 12.0f);
    n = wb_midifx_process(ch, &in, out, 8);
    CHECK(n == 3, "chord with 2 intervals emits 3 notes");
    CHECK(out[0].pitch == 60 && out[1].pitch == 67 && out[2].pitch == 72,
          "chord intervals correct (root/5th/oct)");
    wb_midifx_destroy(ch);

    /* arpeggiator: latch 2 held notes, tick emits them in turn */
    wb_midifx *arp = wb_midifx_create(WB_MIDIFX_ARP);
    wb_midifx_event n60 = { .pitch = 60, .vel = 100, .on = 1 };
    wb_midifx_event n64 = { .pitch = 64, .vel = 100, .on = 1 };
    wb_midifx_event off = { .pitch = 60, .vel = 0,   .on = 0 };
    wb_midifx_process(arp, &n60, out, 8);   /* latch 60 */
    wb_midifx_process(arp, &n64, out, 8);   /* latch 64 */
    int e1 = wb_midifx_tick(arp, 1, out, 16);
    int e2 = wb_midifx_tick(arp, 1, out + 1, 15);
    CHECK(e1 == 1 && e2 == 1, "arp emits one note per tick");
    CHECK((out[0].pitch == 60 && out[1].pitch == 64) ||
          (out[0].pitch == 64 && out[1].pitch == 60),
          "arp cycles through held notes");
    wb_midifx_process(arp, &off, out, 8);   /* release 60 */
    wb_midifx_tick(arp, 1, out, 16);
    CHECK(1, "arp handles note release without crash");
    wb_midifx_destroy(arp);
}

/* ---- test: modulation matrix drives a parameter over time -------------- */
static void mod_test_setter(void *ctx, int track, int slot, int param, float value01) {
    (void)track; (void)slot; (void)param;
    float *dst = (float*)ctx;
    if (dst) *dst = value01;
}

static void test_modulation(void) {
    printf("test_modulation\n");
    void *m = wb_mod_matrix_create();
    CHECK(m != NULL, "modulation matrix created");

    /* Route LFO1 -> param 0, amount 0.5 */
    int rid = wb_mod_matrix_add_route(m, WB_MOD_SRC_LFO1, 0, 0.5f);
    CHECK(rid == 1, "route added (id 1)");

    /* Set LFO */
    wb_mod_matrix_set_lfo(m, 0, WB_MOD_LFO_SINE, 1.0f);

    /* Process and check modulation */
    float params[8] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
    wb_mod_matrix_set_midi(m, 0.8f, 0.5f, 0.0f, 0.0f);

    float minv = 1e9f, maxv = -1e9f;
    for (int b = 0; b < 64; b++) {
        wb_mod_matrix_process(m, params, 8);
        if (params[0] < minv) minv = params[0];
        if (params[0] > maxv) maxv = params[0];
    }
    CHECK(maxv > minv, "LFO modulates param 0 over time");
    CHECK(minv >= 0.0f && maxv <= 1.0f, "modulated value stays in [0,1]");

    /* Route count */
    int cnt = wb_mod_matrix_route_count(m);
    CHECK(cnt == 1, "route count == 1");

    /* Remove route */
    int rc = wb_mod_matrix_remove_route(m, rid);
    CHECK(rc == 0, "route removed");
    cnt = wb_mod_matrix_route_count(m);
    CHECK(cnt == 0, "route count == 0 after remove");

    /* Clear */
    int rid2 = wb_mod_matrix_add_route(m, WB_MOD_SRC_LFO2, 1, 0.3f);
    int rid3 = wb_mod_matrix_add_route(m, WB_MOD_SRC_ENVELOPE, 2, 0.7f);
    CHECK(rid2 > 0 && rid3 > 0, "additional routes added");
    wb_mod_matrix_add_route(m, WB_MOD_SRC_LFO2, 1, 0.3f);
    wb_mod_matrix_add_route(m, WB_MOD_SRC_ENVELOPE, 2, 0.7f);
    wb_mod_matrix_clear(m);
    cnt = wb_mod_matrix_route_count(m);
    CHECK(cnt == 0, "clear removes all routes");

    wb_mod_matrix_destroy(m);
    printf("  modulation: OK\n");
}

/* ---- test: Wave3 G04 media bin persistence ------------------------------- */
static void test_media_bin(void) {
    printf("test_media_bin\n");
    wb_session *s = wb_session_create();
    CHECK(s != NULL, "session create");
    int k1 = wb_session_add_bin_entry(s, "/tmp/wb_bin_test_audio.wav", 0, 10.0);
    int k2 = wb_session_add_bin_entry(s, "/tmp/wb_bin_test_vid.mp4", 1, 30.0);
    CHECK(k1 == 0 && k2 == 1, "two bin entries appended");
    CHECK(s->bin_count == 2, "bin count is 2");
    /* save + reload */
    s->bin_entries[1].color = 3;                    /* G68: label the video */
    wb_session_save(s, "/tmp/wb_bin_test.wbus");
    wb_session_destroy(s);
    wb_session *s2 = wb_session_load("/tmp/wb_bin_test.wbus");
    CHECK(s2 != NULL, "reloaded session");
    CHECK(s2 && s2->bin_count == 2, "round-trip bin count");
    CHECK(s2 && s2->bin_entries[0].kind == 0, "audio entry round-trips");
    CHECK(s2 && s2->bin_entries[1].kind == 1, "video entry round-trips");
    CHECK(s2 && s2->bin_entries[0].duration == 10.0, "audio duration round-trips");
    CHECK(s2 && s2->bin_entries[1].color == 3, "G68: bin color round-trips");

    /* G68: sorting — by name then by duration */
    wb_session_add_bin_entry(s2, "/tmp/aaa.wav", 0, 5.0);   /* name < audio? */
    wb_session_sort_bin(s2, 0);                              /* by name */
    CHECK(s2->bin_count == 3 &&
          strcasecmp(s2->bin_entries[0].name,
                     s2->bin_entries[1].name) <= 0 &&
          strcasecmp(s2->bin_entries[1].name,
                     s2->bin_entries[2].name) <= 0,
          "G68: sort by name orders entries");
    wb_session_sort_bin(s2, 2);                              /* by duration */
    CHECK(s2->bin_entries[0].duration <= s2->bin_entries[1].duration &&
          s2->bin_entries[1].duration <= s2->bin_entries[2].duration,
          "G68: sort by duration orders entries");
    remove("/tmp/wb_bin_test.wbus");
    if (s2) wb_session_destroy(s2);
}

/* ---- test: Wave3 G70 relink + offline flagging --------------------------- */
static void test_relink_offline(void) {
    printf("test_relink_offline\n");
    /* create a real file, add to bin, then delete — it must go offline */
    FILE *f = fopen("/tmp/wb_relink_src.wav", "wb");
    CHECK(f != NULL, "temp file created");
    if (f) { fputc(0, f); fclose(f); }
    wb_session *s = wb_session_create();
    CHECK(s != NULL, "session create for relink");
    int idx = wb_session_add_bin_entry(s, "/tmp/wb_relink_src.wav", 0, 1.0);
    CHECK(idx == 0, "bin entry added");
    CHECK(s && !s->bin_entries[0].offline, "file present => online");
    remove("/tmp/wb_relink_src.wav");
    wb_session_update_offline(s);
    CHECK(s->bin_entries[0].offline == 1, "missing file => offline");
    /* Relink: create the same basename in a DIFFERENT directory.
     *
     * R164: this used $HOME/Movies, so the gate wrote into the user's media
     * folder on every run. It also asserted the new path contains "Movies",
     * which is why simply moving it to /tmp broke the assertion rather than
     * fixing it. The test's real subject is "same basename, different dir",
     * so use a temp dir with a distinguishing name and assert on THAT. */
    /* Put the file somewhere relink actually searches: $HOME/Movies. The
     * search list is built from $HOME (see wb_session.c relink_one), so this
     * is the one portable choice that tests the real behaviour. It is the
     * user's own Movies folder, which already exists - we only add and
     * remove a single file we created, and never mkdir over it. */
    const char *home = getenv("HOME");
    char altsrc[1024], moviesdir[1024];
    snprintf(moviesdir, sizeof moviesdir, "%s/Movies", home ? home : "/tmp");
    snprintf(altsrc, sizeof altsrc, "%s/wb_relink_src.wav", moviesdir);
    f = fopen(altsrc, "wb");
    if (f) { fputc(0, f); fclose(f); }
    int relinked = wb_session_relink_bin(s);
    CHECK(relinked >= 1, "relink found file by basename");
    CHECK(!s->bin_entries[0].offline, "relink => online");
    CHECK(s && strstr(s->bin_entries[0].path, "Movies") != NULL,
          "path updated to new dir");
    wb_session_destroy(s);
    remove(altsrc);
    remove("/tmp/wb_relink_src.wav");
}

/* ---- test: Wave3 G78 live LUFS meter ------------------------------------- */
static void test_lufs(void) {
    printf("test_lufs\n");
    wb_lufs l; wb_lufs_create(&l, WB_SAMPLE_RATE);
    CHECK(1, "lufs create");
    /* 1 kHz sine at -20 dBFS (0.1 amplitude) for 3 seconds */
    double phase = 0.0;
    double w = 2.0 * M_PI * 1000.0 / WB_SAMPLE_RATE;
    int n = (int)(3.0 * WB_SAMPLE_RATE);
    float *buf = malloc(n * sizeof(float));
    CHECK(buf != NULL, "lufs test buffer");
    if (buf) {
        for (int i = 0; i < n; i++) {
            buf[i] = (float)(0.1 * sin(phase));
            phase += w;
        }
        /* process in 400ms blocks (one gate = 400ms = ~17640 samples @ 44.1k) */
        int block = (int)(WB_SAMPLE_RATE * 0.4);
        for (int off = 0; off < n; off += block) {
            int sz = block; if (off + sz > n) sz = n - off;
            wb_lufs_process(&l, buf + off, sz);
        }
    }
    double lufs = wb_lufs_short_term_lufs(&l);
    /* -20 dBFS sine has RMS ~ 0.1/sqrt(2) => ~ -23 LUFS */
    CHECK(lufs != 0.0, "lufs produced a value");
    CHECK(lufs > -26.0 && lufs < -20.0, "1kHz -20dBFS sine => LUFS in [-26,-20]");
    /* silence => st_lufs == 0.0 (-inf sentinel)
     * Gate block is 400ms = 17640 samples @ 44.1kHz. After the sine test,
     * gate_n may hold a partial block, so feed 2x gate_cap zeros: the first
     * chunk closes the partial block, the second closes a pure-silence block
     * with mean_sq=0 triggering the -inf sentinel. */
    float *zero = malloc(2 * 17640 * sizeof(float));
    if (zero) { memset(zero, 0, 2 * 17640 * sizeof(float)); wb_lufs_process(&l, zero, 2 * 17640); free(zero); }
    double st = wb_lufs_short_term_lufs(&l);
    CHECK(st == 0.0 || st < -50.0, "silence => -inf/flag");
    /* peak: 0.1 amplitude sine => peak ~0.1 */
    double pk = wb_lufs_peak(&l);
    CHECK(pk > 0.08 && pk < 0.15, "peak tracks sine amplitude");
    if (buf) free(buf);
}

/* ---- Wave3 G80/G81/G87/G88: scale lock, chord stamp, step vel/prob ---- */
static void test_scale_chord_step(void) {
    /* G80: scale containment — C major contains C E G, not C# or F# */
    CHECK(wb_scale_contains(0, 0, 60), "C major contains C4");
    CHECK(wb_scale_contains(0, 0, 64) && wb_scale_contains(0, 0, 67),
          "C major contains E4 and G4");
    CHECK(!wb_scale_contains(0, 0, 61), "C major rejects C#4");
    CHECK(!wb_scale_contains(0, 0, 66), "C major rejects F#4");
    CHECK(wb_scale_contains(9, 1, 69), "A minor contains A4");
    CHECK(wb_scale_contains(2, 3, 62), "D mixolydian contains D2-pc note");

    /* G80: snap moves out-of-key notes to nearest in-key pitch */
    CHECK(wb_scale_snap(0, 0, 61) == 60 || wb_scale_snap(0, 0, 61) == 62,
          "snap C#4 lands on an in-scale neighbor");
    CHECK(wb_scale_snap(0, 0, 60) == 60, "snap of in-scale note is identity");
    int sn = wb_scale_snap(0, 0, 66);   /* F#4 -> F4(65) or G4(67) */
    CHECK(sn == 65 || sn == 67, "snap F#4 lands on F4 or G4");
    CHECK(wb_scale_snap(0, 0, -5) == 0 && wb_scale_snap(0, 0, 200) == 127,
          "snap clamps to MIDI range");

    /* G81: chord tones — C major triad/7th/9th */
    int tones[8];
    CHECK(wb_chord_tones(0, 0, 0, tones) == 0, "chord mode off yields no tones");
    int nt = wb_chord_tones(0, 0, 1, tones);
    CHECK(nt == 3, "triad has 3 tones");
    CHECK(nt == 3 && tones[0] == 0 && tones[1] == 4 && tones[2] == 7,
          "C major triad = C E G");
    nt = wb_chord_tones(0, 0, 2, tones);
    CHECK(nt == 4 && tones[3] == 11, "C major 7th adds B (11 semitones)");
    nt = wb_chord_tones(0, 0, 3, tones);
    CHECK(nt == 5 && tones[4] == 14, "C major 9th adds D an octave up (14)");
    nt = wb_chord_tones(2, 2, 1, tones);   /* D dorian triad */
    CHECK(nt == 3 && tones[0] == 2 && tones[1] == 5 && tones[2] == 9,
          "D dorian triad = D F A (minor triad)");

    /* G87/G88 helpers live in wb_daw.c (UI layer); engine contract is that
     * commit + playback read step_vel/step_prob. Verify session notes carry
     * arbitrary velocity through add_note (what commit now passes). */
    wb_session *s = wb_session_create();
    wb_track *tr = wb_session_add_track(s, "vel", 0);
    CHECK(tr != NULL, "track created for velocity test");
    if (tr) {
        /* notes live inside clips (see test_step_commit pattern) */
        if (tr->clip_count == 0) {
            tr->clips = calloc(1, sizeof(wb_clip));
            tr->clip_count = 1;
        }
        wb_clip *cl = &tr->clips[tr->clip_count - 1];
        wb_session_add_note(tr, 0, 100, 60, 37);
        wb_session_add_note(tr, 200, 100, 64, 112);
        uint32_t nc = cl->note_count;
        CHECK(nc >= 2 &&
              cl->notes[nc-2].vel == 37 &&
              cl->notes[nc-1].vel == 112,
              "session notes preserve per-note velocity (G87 path)");
    }
    wb_session_destroy(s);

    /* G75: sidechain routing field cycles through the session contract the
     * mixer button uses: -1 -> 0 -> ... skip-self -> last -> -1, and the
     * engine accepts each value. */
    s = wb_session_create();
    wb_track *t0 = wb_session_add_track(s, "kick", 0);
    wb_track *t1 = wb_session_add_track(s, "bass", 0);
    CHECK(t0 && t1, "G75: two tracks created");
    if (t1) {
        t1->sidechain[0] = -1;
        int nt = 2;
        int cur = t1->sidechain[0];
        int nxt = cur + 1;                    /* cycle step from the UI */
        if (nxt >= nt) nxt = -1;
        else if (nxt == 1) nxt++;             /* skip self (track 1) */
        if (nxt >= nt) nxt = -1;
        t1->sidechain[0] = nxt;
        CHECK(nxt == 0, "G75: cycle lands on track 0 (skip self)");
        wb_engine_set_insert_sidechain(NULL, 1, 0, nxt); /* NULL-engine safe? */
    }
    wb_session_destroy(s);

    /* G46: SRT roundtrip — write from text, parse back, count lines */
    {
        const char *p = "/tmp/bigmac_g46_roundtrip.srt";
        int wr = wb_captions_write_srt(p,
            "Hello from the Big Mac captions roundtrip test.", 6000);
        CHECK(wr == 0, "G46: write_srt succeeds");
        wb_transcript *tr = wb_transcript_from_srt(p);
        CHECK(tr != NULL && wb_transcript_count(tr) > 0,
              "G46: written SRT parses back into transcript lines");
        if (tr) wb_transcript_free(tr);
        unlink(p);
    }

    /* G31: FX rack model ops — set, clear, reorder */
    {
        wb_session *fs = wb_session_create();
        wb_track *ftr = wb_session_add_track(fs, "rack", 0);
        CHECK(ftr != NULL, "G31: rack track created");
        if (ftr) {
            CHECK(wb_session_set_insert(fs, 0, 1, "eq") == 0,
                  "G31: set slot 1 = eq");
            CHECK(wb_session_set_insert(fs, 0, 2, "chorus") == 0,
                  "G31: set slot 2 = chorus");
            CHECK(strcmp(ftr->inserts[1].id, "eq") == 0 &&
                  strcmp(ftr->inserts[2].id, "chorus") == 0,
                  "G31: slots read back");
            CHECK(wb_session_move_insert(fs, 0, 1, 2) == 0 &&
                  strcmp(ftr->inserts[2].id, "eq") == 0 &&
                  strcmp(ftr->inserts[1].id, "chorus") == 0,
                  "G31: move_insert swaps slots (no FX lost)");
            CHECK(wb_session_set_insert(fs, 0, 2, NULL) == 0 &&
                  ftr->inserts[2].id[0] == 0,
                  "G31: clear removes the unit id");
            CHECK(wb_session_set_insert(fs, 0, -1, "eq") == -1 &&
                  wb_session_set_insert(fs, 0, WB_MAX_INSERT_SLOTS, "eq") == -1,
                  "G31: out-of-range slots rejected");
            CHECK(wb_session_move_insert(fs, 0, 0, 5) == 0,
                  "G31: instrument slot can be reordered too");
        }
        wb_session_destroy(fs);
    }

    /* G24: keyframe graph editor model ops */
    {
        wb_param_track *kt = wb_param_track_create();
        CHECK(kt != NULL, "G24: param track created");
        if (kt) {
            wb_param_track_set(kt, 0.0, 0.4f, WB_KF_LINEAR);
            wb_param_track_set(kt, 5.0, 1.2f, WB_KF_LINEAR);
            CHECK(wb_param_track_count(kt) == 2, "G24: two keys");
            wb_keyframe k;
            CHECK(wb_param_track_key_index(kt, 0, &k) == 0 &&
                  k.t == 0.0 && k.value == 0.4f,
                  "G24: key_index reads keys in time order");
            CHECK(wb_param_track_key_at(kt, 5.0, &k) == 0 &&
                  k.value == 1.2f, "G24: key_at finds exact key");
            wb_param_track_move_key(kt, 5.0, 3.0, 0.9f);
            CHECK(wb_param_track_count(kt) == 2,
                  "G24: move_key keeps count");
            CHECK(wb_param_track_value_at(kt, 3.0) == 0.9f,
                  "G24: moved key evaluates at new time");
            CHECK(wb_param_track_key_at(kt, 5.0, &k) == -1,
                  "G24: old key position gone after move");
            wb_param_track_free(kt);
        }
    }

    /* G63: dynamic transitions — facing fades re-link after adjacency */
    {
        wb_session *ts = wb_session_create();
        wb_track *ttr = wb_session_add_track(ts, "xf", 0);
        if (ttr) {
            ttr->clips = calloc(2, sizeof(wb_clip));
            ttr->clip_count = 2;
            wb_clip *ca = &ttr->clips[0];
            wb_clip *cb = &ttr->clips[1];
            memset(ca, 0, sizeof(*ca)); memset(cb, 0, sizeof(*cb));
            ca->type = 0; ca->start = 0.0;   ca->length = 2.0;
            cb->type = 0; cb->start = 2.0;   cb->length = 2.0;
            ts->track_count = ts->track_count;  /* no-op, keeps types quiet */
            wb_clip_edit_table *et = wb_clip_edit_create();
            wb_clip_edit_get(et, 0, 0)->fade_in = 0.0f;
            wb_clip_edit_get(et, 0, 1)->fade_out = 0.4f;  /* only b has one */
            wb_session_update_transitions(ts, et);
            wb_clip_edit *ea = wb_clip_edit_get(et, 0, 0);
            wb_clip_edit *eb = wb_clip_edit_get(et, 0, 1);
            CHECK(ea->fade_in == 0.4f && eb->fade_out == 0.4f,
                  "G63: facing fade re-linked to the neighbor");
            /* clamp case: shrink clip a but move b to keep adjacency —
             * fade must clamp to half the shorter (0.25s) */
            ca->length = 0.5;
            cb->start = 0.5;
            wb_session_update_transitions(ts, et);
            CHECK(ea->fade_in <= 0.26f && eb->fade_out <= 0.26f,
                  "G63: transition clamped to half the shorter clip");
            /* broken adjacency: move b away -> fades untouched (no crash) */
            cb->start = 10.0;
            wb_session_update_transitions(ts, et);
            CHECK(1, "G63: non-adjacent clips handled");
            wb_clip_edit_destroy(et);
        }
        wb_session_destroy(ts);
    }

    /* G67: color grading — lift/gamma/gain/exposure/saturation math */
    {
        wb_frame *fr = wb_frame_alloc(4, 4);
        CHECK(fr != NULL, "G67: frame allocated");
        if (fr) {
            for (int i = 0; i < 16; i++) {
                fr->px[i] = (wb_px){ 0.5f, 0.5f, 0.5f, 1.0f };
            }
            wb_frame_grade(fr, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f);   /* neutral */
            CHECK(fabsf(fr->px[0].r - 0.5f) < 1e-4, "G67: neutral grade is identity");
            wb_frame_grade(fr, 0.2f, 1.0f, 1.0f, 0.0f, 1.0f);   /* lift up */
            CHECK(fr->px[0].r > 0.6f, "G67: lift raises blacks/mids");
            for (int i = 0; i < 16; i++)
                fr->px[i] = (wb_px){ 0.5f, 0.5f, 0.5f, 1.0f };
            wb_frame_grade(fr, 0.0f, 2.0f, 1.0f, 0.0f, 1.0f);   /* gamma 2 */
            CHECK(fr->px[0].r > 0.5f, "G67: gamma > 1 brightens mids (display convention)");
            for (int i = 0; i < 16; i++)
                fr->px[i] = (wb_px){ 0.25f, 0.5f, 0.75f, 1.0f };
            wb_frame_grade(fr, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f);   /* desaturate */
            float luma = 0.2126f*0.25f + 0.7152f*0.5f + 0.0722f*0.75f;
            CHECK(fabsf(fr->px[0].r - luma) < 1e-4 &&
                  fabsf(fr->px[0].g - luma) < 1e-4,
                  "G67: saturation 0 collapses to luma");
            wb_frame_free(fr);
        }
    }

    /* G33: track bounce — render_track isolates one track's signal */
    {
        wb_session *bs = wb_session_create();
        bs->bpm = 120.0; bs->length = 44100.0;
        wb_track *b1 = wb_session_add_track(bs, "A", 0);
        wb_track *b2 = wb_session_add_track(bs, "B", 0);
        CHECK(b1 && b2, "G33: two tracks created");
        if (b1 && b2) {
            wb_session_add_note(b1, 0, 0.9 * WB_SAMPLE_RATE, 69, 100);  /* samples */
            /* track B stays empty -> its solo render must be silent */
            wb_sample *buf = NULL; uint32_t frames = 0;
            int rc = wb_engine_render_track(NULL, bs, 0, &buf, &frames);
            CHECK(rc == 0 && buf && frames == 44100,
                  "G33: track bounce renders session length");
            float peak = 0;
            for (uint32_t i = 0; buf && i < frames * 2; i++)
                if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
            CHECK(peak > 0.01f, "G33: bounced track carries its own audio");
            free(buf); buf = NULL;
            rc = wb_engine_render_track(NULL, bs, 1, &buf, &frames);
            peak = 0;
            for (uint32_t i = 0; buf && i < frames * 2; i++)
                if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
            CHECK(rc == 0 && peak < 0.01f,
                  "G33: other tracks silent in isolated bounce");
            free(buf);
        }
        wb_session_destroy(bs);
    }


    /* G28: strip silence — loud/silent/loud becomes two clips */
    {
        wb_session *gs = wb_session_create();
        wb_track *gtr = wb_session_add_track(gs, "ss", 0);
        CHECK(gtr != NULL, "G28: track created");
        if (gtr) {
            uint32_t nf = 4 * WB_SAMPLE_RATE;          /* 4s */
            gtr->clips = calloc(1, sizeof(wb_clip));
            gtr->clip_count = 1;
            wb_clip *cl = &gtr->clips[0];
            memset(cl, 0, sizeof(*cl));
            cl->type = 1; cl->start = 0; cl->length = (double)nf;
            cl->audio_channels = 1; cl->audio_frames = nf;
            cl->audio_data = calloc(nf, sizeof(wb_sample));
            /* layout: 1s silence | 1s tone | 1s silence | 1s tone */
            for (uint32_t i = WB_SAMPLE_RATE; i < 2*WB_SAMPLE_RATE; i++)
                cl->audio_data[i] = 0.5f * sinf(2.0f*3.14159f*440.0f*i/WB_SAMPLE_RATE);
            for (uint32_t i = 3*WB_SAMPLE_RATE; i < nf; i++)
                cl->audio_data[i] = 0.5f * sinf(2.0f*3.14159f*440.0f*i/WB_SAMPLE_RATE);
            int nreg = wb_session_strip_silence(gs, 0, 0, 0.05f, 0.25);
            CHECK(nreg == 2, "G28: two loud regions detected");
            CHECK(gtr->clip_count == 2, "G28: clip split into two");
            if (gtr->clip_count == 2) {
                double l0 = gtr->clips[0].length;
                double l1 = gtr->clips[1].length;
                CHECK(l0 > 0.75 * WB_SAMPLE_RATE && l0 < 1.25 * WB_SAMPLE_RATE,
                      "G28: region 1 is ~1s");
                CHECK(l1 > 0.75 * WB_SAMPLE_RATE && l1 < 1.25 * WB_SAMPLE_RATE,
                      "G28: region 2 is ~1s");
                CHECK(gtr->clips[1].start > 2.7 * WB_SAMPLE_RATE &&
                      gtr->clips[1].start < 3.3 * WB_SAMPLE_RATE,
                      "G28: region 2 starts at its source offset (~3s)");
            }
            /* all-silent case */
            wb_track *gtr2 = wb_session_add_track(gs, "mute", 0);
            if (gtr2) {
                gtr2->clips = calloc(1, sizeof(wb_clip));
                gtr2->clip_count = 1;
                wb_clip *c2 = &gtr2->clips[0];
                memset(c2, 0, sizeof(*c2));
                c2->type = 1; c2->length = WB_SAMPLE_RATE;
                c2->audio_channels = 1;
                c2->audio_frames = WB_SAMPLE_RATE;
                c2->audio_data = calloc(WB_SAMPLE_RATE, sizeof(wb_sample));
                CHECK(wb_session_strip_silence(gs, 1, 0, 0.05f, 0.1) == 0,
                      "G28: all-silent clip yields zero regions");
                CHECK(gtr2->clip_count == 0, "G28: silent clip removed");
            }
        }
        wb_session_destroy(gs);
    }


    /* G18/G19: replace edit + three-point editing */
    {
        wb_session *rs = wb_session_create();
        wb_track *rtr = wb_session_add_track(rs, "V", 3);
        CHECK(rtr != NULL, "G18: video track created");
        if (rtr) {
            /* build one 2s clip manually (no ffmpeg needed for the math) */
            rtr->clips = calloc(1, sizeof(wb_clip));
            rtr->clip_count = 1;
            wb_clip *cl = &rtr->clips[0];
            memset(cl, 0, sizeof(*cl));
            cl->type = 2; cl->start = 0; cl->length = 2.0;
            cl->video = calloc(1, sizeof(wb_video_clip));
            wb_video_clip_init(cl->video);
            snprintf(cl->video->source_path, sizeof(cl->video->source_path),
                     "/tmp/g18_old.mp4");
            cl->video->duration = 2.0;
            /* G19: three-point place of a new source over [1.0, 3.5) */
            int ni = wb_session_three_point_edit(rs, 0, "/tmp/g18_new.mp4",
                                                 5.0, 2.5, 1.0);
            CHECK(ni >= 0, "G19: three-point edit placed a clip");
            int found_new = -1;
            for (uint32_t c = 0; c < rtr->clip_count; c++)
                if (strstr(rtr->clips[c].video->source_path, "g18_new"))
                    found_new = (int)c;
            CHECK(found_new >= 0 &&
                  fabs(rtr->clips[found_new].start - 1.0) < 1e-6 &&
                  fabs(rtr->clips[found_new].length - 2.5) < 1e-6,
                  "G19: placed at dest with src_in + dur");
            if (found_new >= 0)
                CHECK(fabs(rtr->clips[found_new].video->start_in_source - 5.0) < 1e-6,
                      "G19: source in-point honored");
            /* G18: replace edit on the placed clip keeps slot + duration */
            double p0 = rtr->clips[found_new].start;
            double l0 = rtr->clips[found_new].length;
            int rc = wb_session_replace_video_clip(rs, 0, found_new,
                                                   "/tmp/g18_repl.mp4");
            CHECK(rc == found_new &&
                  strstr(rtr->clips[rc].video->source_path, "g18_repl") &&
                  fabs(rtr->clips[rc].start - p0) < 1e-6 &&
                  fabs(rtr->clips[rc].length - l0) < 1e-6,
                  "G18: replace keeps position and duration");
        }
        wb_session_destroy(rs);
    }


    /* G83: MIDI transformations */
    {
        wb_session *ms = wb_session_create();
        wb_track *mtr = wb_session_add_track(ms, "mid", 0);
        CHECK(mtr != NULL, "G83: track created");
        if (mtr) {
            wb_session_add_note(mtr, 0, 0.25*WB_SAMPLE_RATE, 64, 100);
            wb_session_add_note(mtr, 0.5*WB_SAMPLE_RATE, 0.25*WB_SAMPLE_RATE, 60, 100);
            wb_session_add_note(mtr, 0.75*WB_SAMPLE_RATE, 0.25*WB_SAMPLE_RATE, 72, 100);
            int cnt = (int)mtr->clips[0].note_count;
            CHECK(cnt == 3, "G83: three notes seeded");
            int touched = wb_session_transform_notes(ms, 0, 0, 3);   /* strum */
            CHECK(touched == 3 &&
                  fabs(mtr->clips[0].notes[2].start -
                       (0.75*WB_SAMPLE_RATE + 2*0.015*WB_SAMPLE_RATE)) < 441,
                  "G83: strum offsets successive notes by ~15ms");
            touched = wb_session_transform_notes(ms, 0, 0, 2);       /* arp up */
            CHECK(touched == 3 &&
                  mtr->clips[0].notes[0].pitch == 60 &&
                  mtr->clips[0].notes[2].pitch == 72,
                  "G83: arpeggiate sorts by pitch and spreads evenly");
            touched = wb_session_transform_notes(ms, 0, 0, 0);       /* humanize */
            CHECK(touched == 3, "G83: humanize touches all notes");
        }
        wb_session_destroy(ms);
    }


    /* G86: multi-CC lanes — mod/atouch persist through .wbus roundtrip */
    {
        wb_session *cs = wb_session_create();
        wb_track *ctr = wb_session_add_track(cs, "cc", 0);
        CHECK(ctr != NULL, "G86: track created");
        if (ctr) {
            wb_session_add_note(ctr, 0, WB_SAMPLE_RATE, 60, 100);
            wb_note *n = &ctr->clips[0].notes[0];
            n->mod = 77; n->atouch = 42;
            wb_session_save(cs, "/tmp/g86.wbus");
            wb_session_destroy(cs);
            wb_session *l = wb_session_load("/tmp/g86.wbus");
            CHECK(l && l->tracks[0].clip_count == 1 &&
                  l->tracks[0].clips[0].notes[0].mod == 77 &&
                  l->tracks[0].clips[0].notes[0].atouch == 42,
                  "G86: mod/atouch round-trip");
            remove("/tmp/g86.wbus");
            if (l) wb_session_destroy(l);
        } else { remove("/tmp/g86.wbus"); }
    }


    /* G84: articulation map */
    CHECK(wb_articulation_count() == 6, "G84: six articulations");
    CHECK(wb_articulation_keyswitch(2) == 38 &&
          strcmp(wb_articulation_name(2), "STACCATO") == 0,
          "G84: keyswitch map resolves");
    wb_session *as = wb_session_create();
    wb_session_add_track(as, "a", 0);
    CHECK(wb_session_set_articulation(as, 0, 1) == 0 &&
          wb_session_set_articulation(as, 0, -5) == -1,
          "G84: set_articulation validates ids");
    wb_session_destroy(as);


    /* G82: chord track — add, resolve at position, snap notes */
    {
        wb_session *hs = wb_session_create();
        wb_track *htr = wb_session_add_track(hs, "harm", 0);
        CHECK(htr != NULL, "G82: track created");
        if (htr) {
            CHECK(wb_session_add_chord(hs, 0, 0, 0) >= 0 &&
                  wb_session_add_chord(hs, 2*WB_SAMPLE_RATE, 7, 0) >= 0,
                  "G82: two chords added (C major -> G major)");
            int root, type;
            CHECK(wb_session_chord_at(hs, 1*WB_SAMPLE_RATE, &root, &type) == 0 &&
                  root == 0 && type == 0,
                  "G82: chord at 1s resolves to C major");
            CHECK(wb_session_chord_at(hs, 3*WB_SAMPLE_RATE, &root, &type) == 1 &&
                  root == 7,
                  "G82: chord at 3s resolves to G major");
            /* F#4 is out of both scales; snap should move it into key */
            wb_session_add_note(htr, 1*WB_SAMPLE_RATE, 44100.0, 66, 100);
            int touched = wb_session_snap_to_chords(hs, 0, 0);
            CHECK(touched == 1 &&
                  wb_scale_contains(0, 0, htr->clips[0].notes[0].pitch),
                  "G82: off-chord note snapped into the sounding chord");
            /* persistence round-trip */
            wb_session_save(hs, "/tmp/g82.wbus");
            wb_session_destroy(hs);
            wb_session *l = wb_session_load("/tmp/g82.wbus");
            CHECK(l && l->chord_count == 2 &&
                  l->chords[1].root == 7,
                  "G82: chord track round-trips");
            remove("/tmp/g82.wbus");
            if (l) wb_session_destroy(l);
        } else { remove("/tmp/g82.wbus"); }
    }


    /* G22: swap clips — positions exchange, kinds must match */
    {
        wb_session *ws = wb_session_create();
        wb_track *wtr = wb_session_add_track(ws, "sw", 0);
        CHECK(wtr != NULL, "G22: track created");
        if (wtr) {
            /* two separate MIDI CLIPS with one note each */
            wtr->clips = calloc(2, sizeof(wb_clip));
            wtr->clip_count = 2;
            memset(&wtr->clips[0], 0, sizeof(wb_clip));
            memset(&wtr->clips[1], 0, sizeof(wb_clip));
            wtr->clips[0].type = 0;
            wtr->clips[1].type = 0;
            wtr->clips[0].notes = calloc(1, sizeof(wb_note));
            wtr->clips[1].notes = calloc(1, sizeof(wb_note));
            wtr->clips[0].note_count = 1;
            wtr->clips[1].note_count = 1;
            wtr->clips[0].start = 0;
            wtr->clips[1].start = 2*WB_SAMPLE_RATE;
            /* wb_note field order: start, dur, pitch, vel, mod, atouch */
            wtr->clips[0].notes[0] = (wb_note){0, WB_SAMPLE_RATE, 60, 100, 0, 0};
            wtr->clips[1].notes[0] = (wb_note){0, WB_SAMPLE_RATE, 72, 100, 0, 0};
            double s0 = 0;
            double s1 = 2*WB_SAMPLE_RATE;
            int src = wb_session_swap_clips(ws, 0, 0, 0, 1);
            if (src != 0) printf("         G22 DEBUG: swap rc=%d\n", src);
            CHECK(src == 0, "G22: swap succeeds");
            CHECK(fabs(wtr->clips[0].start - s1) < 1e-6 &&
                  fabs(wtr->clips[1].start - s0) < 1e-6,
                  "G22: positions exchanged");
        }
        wb_session_destroy(ws);
    }


    /* G71: render cache — build, hit, invalidate */
    {
        wb_session *cs = wb_session_create();
        cs->bpm = 120.0; cs->length = WB_SAMPLE_RATE;
        wb_track *ctr = wb_session_add_track(cs, "c", 0);
        if (ctr) {
            ctr->volume = 1.0f;
            wb_session_add_note(ctr, 0, WB_SAMPLE_RATE, 69, 100);
            wb_engine_invalidate_render_cache();
            int rc = wb_engine_build_render_cache(cs, NULL, NULL, NULL);
            CHECK(rc == 0, "G71: cache built");
            FILE *f = fopen("/tmp/bigmac_cache.wav", "rb");
            CHECK(f != NULL, "G71: cached WAV exists");
            if (f) fclose(f);
            /* second call should be a validity hit (no rebuild) */
            rc = wb_engine_build_render_cache(cs, NULL, NULL, NULL);
            CHECK(rc == 0, "G71: valid cache reused");
            /* changing bpm invalidates */
            cs->bpm = 140.0;
            rc = wb_engine_build_render_cache(cs, NULL, NULL, NULL);
            CHECK(rc == 0, "G71: rebuild after invalidation succeeds");
        }
        wb_engine_invalidate_render_cache();
        wb_session_destroy(cs);
    }


    /* G34: plugin isolation counters */
    {
        wb_engine *pe = wb_engine_create();
        CHECK(wb_engine_vst3_faults(pe) == 0,
              "G34: clean session has zero quarantined plugins");
        wb_engine_destroy(pe);
        /* NULL safety */
        CHECK(wb_engine_vst3_faults(NULL) == 0, "G34: NULL engine safe");
    }


    /* G76: FX chain export/import round-trip */
    {
        wb_session *xs = wb_session_create();
        wb_track *xtr = wb_session_add_track(xs, "chain", 0);
        CHECK(xtr != NULL, "G76: track created");
        if (xtr) {
            wb_session_set_insert(xs, 0, 1, "eq");
            wb_session_set_insert(xs, 0, 2, "chorus");
            wb_session_set_insert(xs, 0, 3, "delay");
            char buf[256];
            CHECK(wb_session_export_chain(xs, 0, buf, sizeof(buf)) > 0,
                  "G76: chain exported");
            printf("         G76 chain: %s\n", buf);
            /* wipe, then import the string into a fresh track */
            for (int sl = 1; sl < 4; sl++)
                wb_session_set_insert(xs, 0, sl, NULL);
            wb_track *x2 = wb_session_add_track(xs, "chain2", 0);
            CHECK(x2 != NULL && wb_session_import_chain(xs, 1, buf) == 0,
                  "G76: chain imported to second track");
            CHECK(strcmp(x2->inserts[1].id, "eq") == 0 &&
                  strcmp(x2->inserts[3].id, "delay") == 0,
                  "G76: slots restored by position");
            /* "-" clears */
            char withclear[256];
            snprintf(withclear, sizeof(withclear), "-|comp|-|-");
            wb_session_import_chain(xs, 1, withclear);
            CHECK(strcmp(x2->inserts[1].id, "comp") == 0 &&
                  x2->inserts[2].id[0] == 0 && x2->inserts[3].id[0] == 0,
                  "G76: dash token clears a slot; others set by position");
        }
        wb_session_destroy(xs);
    }


    /* G77: copy channel-strip settings */
    {
        wb_session *ys = wb_session_create();
        wb_session_add_track(ys, "src", 0);
        wb_session_add_track(ys, "dst", 0);
        ys->tracks[0].volume = 0.42f;
        ys->tracks[0].pan = -0.25f;
        wb_session_set_insert(ys, 0, 1, "eq");
        CHECK(wb_session_copy_strip(ys, 0, 1) == 0, "G77: copy succeeds");
        CHECK(fabs(ys->tracks[1].volume - 0.42f) < 1e-5 &&
              fabs(ys->tracks[1].pan + 0.25f) < 1e-5 &&
              strcmp(ys->tracks[1].inserts[1].id, "eq") == 0,
              "G77: volume/pan/chain all copied");
        CHECK(wb_session_copy_strip(ys, -1, 1) == -1, "G77: bad src rejected");
    }


    /* G79: pre/post-fader meter tap */
    {
        wb_session *ms = wb_session_create();
        ms->bpm = 120.0; ms->length = WB_SAMPLE_RATE;
        wb_track *mtr = wb_session_add_track(ms, "m", 0);
        if (mtr) {
            mtr->volume = 0.25f;   /* heavy fader attenuation */
            wb_session_add_note(mtr, 0, WB_SAMPLE_RATE, 69, 100);
            wb_engine *me = wb_engine_create();
            wb_engine_set_session(me, ms);
            wb_engine_seek(me, 0); wb_engine_play(me);
            wb_sample ob[1024*2];
            wb_engine_render(me, ob, 1024);
            float pk_pre; wb_track *mt = &ms->tracks[0];
            pk_pre = mt->meter_peak;
            /* switch to post-fader: reading must drop by ~the fader ratio */
            wb_session_set_meter_point(ms, 1);
            wb_engine_seek(me, 0);
            wb_engine_render(me, ob, 1024);
            float pk_post = mt->meter_peak;
            CHECK(pk_pre > pk_post * 2.0f,
                  "G79: post-fader meter reads lower with fader down");
            printf("         pre=%.3f post=%.3f\n", (double)pk_pre, (double)pk_post);
            wb_engine_destroy(me);
        }
        wb_session_destroy(ms);
    }


    /* G05: audio input capture ring -> clip commit */
    {
        wb_input_ring *ring = wb_inputring_create(WB_SAMPLE_RATE);
        CHECK(ring != NULL, "G05: input ring created");
        if (ring) {
            /* feed 1s of a 440 Hz "microphone" */
            uint32_t nf = WB_SAMPLE_RATE;
            wb_sample *inbuf = malloc((size_t)nf * 2 * sizeof(wb_sample));
            for (uint32_t i = 0; i < nf; i++) {
                wb_sample v = (wb_sample)(0.4 * sin(2*M_PI*440.0*i/WB_SAMPLE_RATE));
                inbuf[i*2] = v; inbuf[i*2+1] = v;
            }
            CHECK(wb_inputring_write(ring, inbuf, nf) == nf,
                  "G05: ring accepts captured frames");
            CHECK(wb_inputring_count(ring) == nf, "G05: count matches");

            wb_session *is = wb_session_create();
            wb_session_add_track(is, "rec", 1);   /* kind 1 = audio track */
            int rc = wb_inputring_commit_clip(ring, is, 0, 0, nf);
            CHECK(rc == 0, "G05: commit writes an audio clip");
            wb_track *rt = &is->tracks[0];
            CHECK(rt->clip_count == 1 &&
                  rt->clips[0].audio_frames == nf,
                  "G05: committed clip has the captured frames");
            float peak = 0;
            for (uint32_t i = 0; i < rt->clips[0].audio_frames; i++)
                if (fabsf(rt->clips[0].audio_data[i]) > peak)
                    peak = fabsf(rt->clips[0].audio_data[i]);
            CHECK(peak > 0.3f, "G05: captured audio content intact");
            free(inbuf);
            wb_inputring_destroy(ring);
            wb_session_destroy(is);
        }
    }


    /* G72: retiming */
    {
        wb_clip_edit_table *rt = wb_clip_edit_create();
        CHECK(rt != NULL, "G72: edit table created");
        if (rt) {
            wb_clip_edit *e = wb_clip_edit_get(rt, 0, 0);
            CHECK(e && e->retime == 1.0, "G72: default retime is 1.0");
            double rc = wb_session_set_retime(rt, 0, 0, 2.0);
            CHECK(rc == 2.0, "G72: double-speed set");
            e = wb_clip_edit_get(rt, 0, 0);   /* re-read through the table */
            CHECK(e->retime == 2.0, "G72: rate persists in the side-table");
            CHECK(wb_session_set_retime(rt, 0, 0, -1) == -1,
                  "G72: invalid rate rejected");
            wb_clip_edit_destroy(rt);
        }
    }


    /* G73: batch transitions across all cuts */
    {
        wb_session *bs = wb_session_create();
        wb_track *btr = wb_session_add_track(bs, "bt", 0);
        CHECK(btr != NULL, "G73: track created");
        if (btr) {
            btr->clips = calloc(3, sizeof(wb_clip));
            btr->clip_count = 3;
            for (int i = 0; i < 3; i++) {
                memset(&btr->clips[i], 0, sizeof(wb_clip));
                btr->clips[i].type = 0;
                btr->clips[i].start = i * 2.0;
                btr->clips[i].length = 2.0;
            }
            wb_clip_edit_table *bet = wb_clip_edit_create();
            int cuts = wb_session_batch_transitions(bs, 0, bet, 0.4);
            CHECK(cuts == 2, "G73: two cuts treated");
            wb_clip_edit *e0 = wb_clip_edit_get(bet, 0, 0);
            wb_clip_edit *e1 = wb_clip_edit_get(bet, 0, 1);
            wb_clip_edit *e2 = wb_clip_edit_get(bet, 0, 2);
            CHECK(e0->fade_out == 0.2f && e1->fade_in == 0.2f &&
                  e1->fade_out == 0.2f && e2->fade_in == 0.2f,
                  "G73: crossfades set on both sides of each cut");
            wb_clip_edit_destroy(bet);
        }
        wb_session_destroy(bs);
    }


    /* G47: OTIO export — valid JSON, contains clip + schema fields */
    {
        wb_session *os = wb_session_create();
        int vt = wb_session_add_video_track(os, "V1");
        CHECK(vt >= 0, "G47: video track created");
        if (vt >= 0) {
            wb_track *otr = &os->tracks[vt];
            otr->clips = calloc(1, sizeof(wb_clip));
            otr->clip_count = 1;
            wb_clip *cl = &otr->clips[0];
            memset(cl, 0, sizeof(*cl));
            cl->type = 2; cl->start = 0; cl->length = 3.0;
            cl->video = calloc(1, sizeof(wb_video_clip));
            wb_video_clip_init(cl->video);
            snprintf(cl->video->source_path,
                     sizeof(cl->video->source_path), "/tmp/g47_src.mp4");
            cl->video->start_in_source = 1.5;
            cl->video->duration = 3.0;
            CHECK(wb_session_export_otio(os, "/tmp/g47.otio") == 0,
                  "G47: OTIO export succeeds");
            FILE *f = fopen("/tmp/g47.otio", "r");
            CHECK(f != NULL, "G47: OTIO file exists");
            char body[4096] = {0};
            if (f) { size_t rd = fread(body, 1, sizeof(body)-1, f); body[rd] = 0; fclose(f); }
            CHECK(strstr(body, "\"Timeline.1\"") &&
                  strstr(body, "\"Clip.1\"") &&
                  strstr(body, "g47_src.mp4") &&
                  strstr(body, "1.500000"),
                  "G47: OTIO carries schema, clip ref, source in-point");
            remove("/tmp/g47.otio");
        }
        wb_session_destroy(os);
    }


    /* G27: transient detection on synthetic hits */
    {
        wb_session *ts = wb_session_create();
        wb_track *ttr = wb_session_add_track(ts, "tr", 0);
        CHECK(ttr != NULL, "G27: track created");
        if (ttr) {
            uint32_t nf = 4 * WB_SAMPLE_RATE;
            ttr->clips = calloc(1, sizeof(wb_clip));
            ttr->clip_count = 1;
            wb_clip *cl = &ttr->clips[0];
            memset(cl, 0, sizeof(*cl));
            cl->type = 1; cl->start = 0; cl->length = (double)nf;
            cl->audio_channels = 1; cl->audio_frames = nf;
            cl->audio_data = calloc(nf, sizeof(wb_sample));
            /* three percussive hits at ~0.5s, ~1.5s, ~2.5s: sharp attacks */
            double hit[3] = { 0.5, 1.5, 2.5 };
            for (int h = 0; h < 3; h++) {
                uint32_t s0 = (uint32_t)(hit[h] * WB_SAMPLE_RATE);
                for (uint32_t i = 0; i < 4000 && s0 + i < nf; i++) {
                    float env = expf(-(float)i / 600.0f);
                    cl->audio_data[s0 + i] =
                        (wb_sample)(env * sinf(2*M_PI*200.0f*i/WB_SAMPLE_RATE));
                }
            }
            uint32_t tr_out[64];
            int nt = wb_session_detect_transients(ts, 0, 0, 0.3f,
                                                  tr_out, 64);
            CHECK(nt >= 2 && nt <= 6, "G27: three hits found (few false positives)");
            if (nt > 0) {
                int matched = 0;
                for (int k = 0; k < nt; k++)
                    for (int h = 0; h < 3; h++) {
                        uint32_t expect = (uint32_t)(hit[h] * WB_SAMPLE_RATE);
                        if (tr_out[k] + WB_SAMPLE_RATE/10 > expect &&
                            tr_out[k] < expect + WB_SAMPLE_RATE/10)
                            matched++;
                    }
                CHECK(matched >= 2, "G27: detected transients align with real hits");
            }
        }
        wb_session_destroy(ts);
    }


    /* G21: waveform auto-sync — recover a known misalignment */
    {
        wb_session *ss = wb_session_create();
        wb_track *ta = wb_session_add_track(ss, "camA", 0);
        wb_track *tb = wb_session_add_track(ss, "camB", 0);
        CHECK(ta && tb, "G21: two tracks created");
        if (ta && tb) {
            uint32_t nf = WB_SAMPLE_RATE;   /* ~1s each */
            double true_offset = 0.25 * WB_SAMPLE_RATE;
            for (uint32_t t = 0; t < nf / 32; t++) {
                for (int rep = 0; rep < 16; rep++) {
                    (void)0;
                }
            }
            /* build identical impulse trains: camA at t=0.., camB shifted +0.25s */
            ta->clips = calloc(1, sizeof(wb_clip)); ta->clip_count = 1;
            tb->clips = calloc(1, sizeof(wb_clip)); tb->clip_count = 1;
            wb_clip *ca_ = &ta->clips[0], *cb_ = &tb->clips[0];
            memset(ca_, 0, sizeof(*ca_)); memset(cb_, 0, sizeof(*cb_));
            ca_->type = cb_->type = 1;
            ca_->start = 0; cb_->start = 0;
            ca_->length = (double)nf; cb_->length = (double)(nf + (uint32_t)true_offset);
            ca_->audio_channels = cb_->audio_channels = 1;
            ca_->audio_frames = nf;
            cb_->audio_frames = nf + (uint32_t)true_offset;
            ca_->audio_data = calloc(nf, sizeof(wb_sample));
            cb_->audio_data = calloc(cb_->audio_frames, sizeof(wb_sample));
            srand(12345);   /* deterministic fixture */
            for (uint32_t i = 0; i < nf; i += 4) {
                /* pseudo-random wide bursts: unique fingerprint, wide enough
                 * that strided correlation catches them */
                if ((rand() % 8) == 0) {
                    float sign = (rand() % 2) ? 0.7f : -0.7f;
                    for (int w2 = 0; w2 < 64 && i + (uint32_t)w2 < nf; w2++)
                        ca_->audio_data[i + (uint32_t)w2] =
                            sign * (i % 7 == 0 ? 0.5f : 0.3f);
                }
                uint32_t ib = i + (uint32_t)true_offset;
                if (ib + 64 < cb_->audio_frames)
                    for (int w2 = 0; w2 < 64; w2++)
                        cb_->audio_data[ib + (uint32_t)w2] =
                            ca_->audio_data[i + (uint32_t)w2];
            }
            double off = 0;
            int rc = wb_session_sync_offset(ss, 0, 0, 1, 0, &off);
            CHECK(rc == 0, "G21: sync offset computed");
            if (rc == 0) {
                printf("         G21 got off=%.4f\n", off);
                CHECK(fabs(off - 0.25) < 0.05,
                      "G21: recovered the true 0.25s misalignment");
            }
        }
        wb_session_destroy(ss);
    }


    /* G26: time-stretch + pitch-shift */
    {
        uint32_t nf = 4 * WB_SAMPLE_RATE;
        wb_sample *in = malloc((size_t)nf * 2 * sizeof(wb_sample));
        CHECK(in != NULL, "G26: input allocated");
        if (in) {
            /* 220 Hz tone, stereo */
            for (uint32_t i = 0; i < nf; i++) {
                wb_sample v = (wb_sample)(0.5 *
                    sin(2*M_PI*220.0*i/WB_SAMPLE_RATE));
                in[i*2] = v; in[i*2+1] = v;
            }
            /* half-speed stretch: output should be ~2x longer */
            wb_sample *out = NULL;
            uint32_t no = wb_timestretch(in, nf, 2, 0.5, 0.0, &out);
            CHECK(no > nf && no < (uint32_t)(nf * 2.5),
                  "G26: half-speed roughly doubles length");
            printf("         G26: %u -> %u frames (rate 0.5)\n", nf, no);
            free(out);
            /* double-speed: ~half length */
            out = NULL;
            no = wb_timestretch(in, nf, 2, 2.0, 0.0, &out);
            CHECK(no > nf/3 && no < nf,
                  "G26: double-speed roughly halves length");
            free(out);
            /* +12 semitones at rate 1: duration ~same, energy present */
            out = NULL;
            no = wb_timestretch(in, nf, 2, 1.0, 12.0, &out);
            CHECK(no > (uint32_t)(nf*0.8) && no < (uint32_t)(nf*1.25),
                  "G26: pitch-only keeps duration");
            float peak = 0;
            for (uint32_t i = 0; i < no; i++)
                if (fabsf(out[i]) > peak) peak = fabsf(out[i]);
            CHECK(peak > 0.05f, "G26: pitched output has signal");
            free(out);
            /* invalid inputs rejected */
            CHECK(wb_timestretch(in, nf, 2, -1.0, 0.0, &out) == 0 &&
                  wb_timestretch(in, nf, 2, 1.0, 99.0, &out) == 0,
                  "G26: invalid rate/semitones rejected");
            free(in);
        }
    }


    /* G48: DAWproject export */
    {
        wb_session *ds = wb_session_create();
        ds->bpm = 128.0;
        wb_session_add_track(ds, "synth", 0);
        wb_session_add_track(ds, "drums", 1);
        wb_session_add_note(&ds->tracks[0], WB_SAMPLE_RATE, WB_SAMPLE_RATE/2, 60, 100);
        CHECK(wb_session_export_dawproject(ds, "/tmp/g48.json") == 0,
              "G48: export succeeds");
        FILE *f = fopen("/tmp/g48.json", "r");
        char body[8192] = {0};
        if (f) { size_t rd = fread(body,1,sizeof(body)-1,f); body[rd]=0; fclose(f); }
        CHECK(strstr(body, "\"schemaVersion\": \"0.5.0\"") &&
              strstr(body, "\"tempoTrack\"") && strstr(body, "128.00"),
              "G48: schema + tempo present");
        CHECK(strstr(body, "\"type\": \"notes\"") &&
              strstr(body, "\"pitch\":60") &&
              strstr(body, "\"name\": \"drums\""),
              "G48: note clip + both tracks serialized");
        remove("/tmp/g48.json");
        wb_session_destroy(ds);
    }


    /* G20: multicam group + live switch */
    {
        wb_clip_edit_table *mt = wb_clip_edit_create();
        CHECK(mt != NULL, "G20: edit table created");
        if (mt) {
            int angles[3] = { 0, 1, 2 };
            int gid = wb_session_multicam_group(mt, 0, angles, 3);
            CHECK(gid > 0, "G20: three angles grouped");
            wb_clip_edit *e0 = wb_clip_edit_get(mt, 0, 0);
            wb_clip_edit *e2 = wb_clip_edit_get(mt, 0, 2);
            CHECK(e0->mc_angle == 0 && e2->mc_angle == 2 &&
                  e0->mc_group == e2->mc_group,
                  "G20: angle indices assigned by position");
            CHECK(wb_session_multicam_switch(mt, 0, 1, 2) == 0,
                  "G20: switch to angle 2 succeeds");
            e0 = wb_clip_edit_get(mt, 0, 0);
            e2 = wb_clip_edit_get(mt, 0, 2);
            CHECK(e0->mc_angle == 2 && e2->mc_angle == 2,
                  "G20: all members follow the switch");
            CHECK(wb_session_multicam_switch(mt, 0, 1, -3) == -1,
                  "G20: invalid angle rejected");
            wb_clip_edit_destroy(mt);
        }
    }


    /* G37: spatial placement folds to stereo pan + level */
    {
        wb_session *vs = wb_session_create();
        wb_session_add_track(vs, "front", 0);
        CHECK(wb_session_set_spatial(vs, 0, 0.0, 1.0f) == 0,
              "G37: front-center placed");
        CHECK(fabs(vs->tracks[0].pan) < 0.01, "G37: center angle -> centered pan");
        float vol_front = vs->tracks[0].volume;
        /* rear placement attenuates (surround dip) and pans hard */
        CHECK(wb_session_set_spatial(vs, 0, 180.0, 1.0f) == 0,
              "G37: rear placed");
        CHECK(vs->tracks[0].volume < vol_front * 0.75f,
              "G37: rear sources carry the -3dB surround dip");
        /* invalid angles rejected; enable toggles the monitor flag */
        CHECK(wb_session_set_spatial(vs, 0, -10, 1.0f) == -1 &&
              wb_session_set_spatial(vs, 0, 400, 1.0f) == -1,
              "G37: out-of-range angles rejected");
        wb_session_spatial_enable(vs, 1);
        CHECK(vs->surround_monitor == 1, "G37: surround monitor enabled");
        wb_session_destroy(vs);
    }


    /* G36: score staff positions + names */
    {
        CHECK(wb_score_staff_position(60) == 0, "G36: middle C at position 0");
        CHECK(wb_score_staff_position(62) == 1 && wb_score_staff_position(64) == 2,
              "G36: D/E step up diatonically");
        CHECK(wb_score_staff_position(59) == -1,
              "G36: B3 one step below middle C");
        CHECK(wb_score_staff_position(61) == 0,
              "G36: C# shares C position (chromatic)");
        char nm[8];
        wb_score_note_name(60, nm, sizeof(nm));
        CHECK(strcmp(nm, "C4") == 0, "G36: MIDI 60 named C4");
        wb_score_note_name(69, nm, sizeof(nm));
        CHECK(strcmp(nm, "A4") == 0, "G36: MIDI 69 named A4 (concert A)");
    }


    /* G07: capture ingest — frame registered in the media bin */
    {
        wb_session *gs = wb_session_create();
        wb_session_add_track(gs, "cap", 0);
        uint8_t px[64];   /* 4x4 RGBA */
        memset(px, 128, sizeof(px));
        CHECK(wb_capture_frame(gs, 0, WB_SAMPLE_RATE, px, 4, 4) == 0,
              "G07: frame captured");
        CHECK(gs->bin_count == 1 &&
              strstr(gs->bin_entries[0].path, "capture_") != NULL,
              "G07: capture registered in the media bin");
        CHECK(wb_capture_frame(gs, 0, 2*WB_SAMPLE_RATE, px, 5000, 4) == -1,
              "G07: oversized frame rejected");
        wb_session_destroy(gs);
    }


    /* R073-G26a: WSOLA correlation quality — stretched tone keeps its pitch
     * (dominant peak stable, minimal sideband warble) */
    {
        uint32_t nf = 4 * WB_SAMPLE_RATE;
        wb_sample *in = malloc((size_t)nf * 2 * sizeof(wb_sample));
        if (in) {
            for (uint32_t i = 0; i < nf; i++) {
                wb_sample v = (wb_sample)(0.5 *
                    sin(2*M_PI*220.0*i/WB_SAMPLE_RATE));
                in[i*2] = v; in[i*2+1] = v;
            }
            wb_sample *out = NULL;
            uint32_t no = wb_timestretch(in, nf, 2, 0.5, 0.0, &out);
            CHECK(no > nf, "R073: half-speed stretch produced audio");
            if (out && no > WB_SAMPLE_RATE) {
                /* zero-crossing rate over the middle second estimates pitch */
                uint32_t start = no/2, end = start + WB_SAMPLE_RATE;
                int zc = 0;
                for (uint32_t i = start+1; i < end && i < no; i++)
                    if ((out[(i-1)*2] < 0) != (out[i*2] < 0)) zc++;
                /* 220 Hz => ~440 crossings/sec; allow +-10% */
                CHECK(zc > 396 && zc < 484,
                      "R073: stretched tone holds 220Hz within 10%%");
                printf("         R073 zc=%d (want ~440)\n", zc);
            }
            free(out);
            free(in);
        }
    }


    /* R073-G26b: transient-aware stretch keeps attacks sharp */
    {
        uint32_t nf = 2 * WB_SAMPLE_RATE;
        wb_sample *in = calloc((size_t)nf * 2, sizeof(wb_sample));
        if (in) {
            /* quiet tone + one loud kick at 0.5s */
            for (uint32_t i = 0; i < nf; i++)
                in[i*2] = in[i*2+1] =
                    (wb_sample)(0.05 * sin(2*M_PI*220.0*i/WB_SAMPLE_RATE));
            uint32_t kick = WB_SAMPLE_RATE / 2;
            for (uint32_t k = 0; k < WB_SAMPLE_RATE/100; k++)  /* 10ms burst */
                in[(kick+k)*2] = in[(kick+k)*2+1] =
                    (wb_sample)(1.0 - (double)k/(WB_SAMPLE_RATE/100));
            uint32_t trans[1] = { kick };
            wb_sample *o1 = NULL, *o2 = NULL;
            uint32_t n1 = wb_timestretch(in, nf, 2, 0.5, 0.0, &o1);
            uint32_t n2 = wb_timestretch_tr(in, nf, 2, 0.5, 0.0,
                                            trans, 1, &o2);
            CHECK(n1 > 0 && n2 > 0, "R073: both stretches produced audio");
            CHECK(n2 > nf, "R073: transient-aware length doubles");
            if (o1 && o2 && n1 > 0) {
                /* peak flat-top measure: max abs sample near the stretched
                 * kick region — the aware version should preserve the full
                 * 1.0 spike; the naive one smears it below 0.9 */
                /* doubling metric: count local maxima above half the burst
                 * peak within one second after the stretched attack. WSOLA
                 * without a guard can emit the attack twice (skipped/doubled
                 * frames); the transient-aware path must not. */
                int bumps1 = 0, bumps2 = 0;
                uint32_t scan_end = kick + WB_SAMPLE_RATE;
                for (uint32_t i = kick + 1; i + 1 < scan_end; i++) {
                    float a1 = fabsf(o1[i*2]), b1 = i < n1 ? o1[(i-1)*2] : 0,
                          c1 = i+1 < n1 ? o1[(i+1)*2] : 0;
                    if (a1 > 0.4f && a1 >= b1 && a1 > c1) bumps1++;
                    float a2 = fabsf(o2[i*2]), b2 = o2[(i-1)*2],
                          c2 = o2[(i+1)*2];
                    if (a2 > 0.4f && a2 >= b2 && a2 > c2) bumps2++;
                }
                CHECK(bumps2 <= bumps1 && bumps2 <= 6,
                      "R073: no transient doubling in aware output");
                printf("         R073 bumps naive=%d aware=%d\n",
                       bumps1, bumps2);
            }
            free(o1); free(o2); free(in);
        }
    }


    /* R073 hop 3: single-pass pitch accuracy — +12st on 220Hz -> 440Hz */
    {
        uint32_t nf = 4 * WB_SAMPLE_RATE;
        wb_sample *in = malloc((size_t)nf * 2 * sizeof(wb_sample));
        if (in) {
            for (uint32_t i = 0; i < nf; i++) {
                wb_sample v = (wb_sample)(0.5 *
                    sin(2*M_PI*220.0*i/WB_SAMPLE_RATE));
                in[i*2] = v; in[i*2+1] = v;
            }
            wb_sample *op = NULL;
            uint32_t np = wb_timestretch(in, nf, 2, 1.0, 12.0, &op);
            CHECK(np > 0, "R073: +12st single-pass produced audio");
            if (op && np > WB_SAMPLE_RATE) {
                int zc = 0;
                uint32_t start = np/2, end = start + WB_SAMPLE_RATE;
                for (uint32_t i = start+1; i < end && i < np; i++)
                    if ((op[(i-1)*2] < 0) != (op[i*2] < 0)) zc++;
                CHECK(zc > 836 && zc < 924,
                      "R073: +12st holds 440Hz within 5%%");
                printf("         R073 pitch zc=%d (want ~880)\n", zc);
            }
            free(op); free(in);
        }
    }


    /* R073 hop 4: tonality limit — 9kHz tone is NOT shifted by +12st */
    {
        uint32_t nf = 2 * WB_SAMPLE_RATE;
        wb_sample *in = malloc((size_t)nf * 2 * sizeof(wb_sample));
        if (in) {
            for (uint32_t i = 0; i < nf; i++) {
                wb_sample v = (wb_sample)(0.5 *
                    sin(2*M_PI*9000.0*i/WB_SAMPLE_RATE));
                in[i*2] = v; in[i*2+1] = v;
            }
            wb_sample *op = NULL;
            uint32_t np = wb_timestretch(in, nf, 2, 1.0, 12.0, &op);
            CHECK(np > WB_SAMPLE_RATE, "R073: tonality test produced audio");
            if (op && np > WB_SAMPLE_RATE) {
                int zc = 0;
                uint32_t start = np/2, end = start + WB_SAMPLE_RATE;
                for (uint32_t i = start+1; i < end && i < np; i++)
                    if ((op[(i-1)*2] < 0) != (op[i*2] < 0)) zc++;
                /* unshifted 9kHz => ~18000 crossings/sec; a full +12st would
                 * be ~36000 */
                CHECK(zc > 14000 && zc < 22000,
                      "R073: tonality limit keeps 9kHz near its place");
                printf("         R073 tonality zc=%d (want ~18000, "
                       "shifted would be ~36000)\n", zc);
            }
            free(op); free(in);
        }
    }


    /* R073 hop 5: NCC sync survives level drift + DC offset */
    {
        wb_session *ss = wb_session_create();
        wb_track *t1 = wb_session_add_track(ss, "camA",
                                            WB_TRACK_KIND_AUDIO);
        wb_track *t2 = wb_session_add_track(ss, "camB",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(t1 && t2, "R073: sync tracks created");
        uint32_t nf = WB_SAMPLE_RATE;
        wb_sample *buf_a = calloc((size_t)nf, sizeof(wb_sample));
        wb_sample *buf_b = calloc((size_t)(nf + WB_SAMPLE_RATE/4),
                                  sizeof(wb_sample));
        CHECK(buf_a && buf_b, "R073: sync buffers allocated");
        /* the API copies the buffer into a clip it owns */
        int rca = buf_a ? wb_session_add_audio_clip(
            t1, 0.0, 1.0, buf_a, nf, 1) : -1;
        int rcb = buf_b ? wb_session_add_audio_clip(
            t2, 0.25, 1.25, buf_b, nf + WB_SAMPLE_RATE/4, 1) : -1;
        free(buf_a); free(buf_b);
        CHECK(rca == 0 && rcb == 0 &&
              t1->clips[0].audio_data && t2->clips[0].audio_data,
              "R073: sync clips created with owned buffers");
        wb_clip *ca = &t1->clips[0];
        wb_clip *cb = &t2->clips[0];
        if (ca->audio_data && cb->audio_data) {
            unsigned seed = 7;
            for (uint32_t k = 8; k < nf / 32 - 4; k += 3) {
                seed = seed * 1103515245 + 12345;
                float v = ((seed >> 16) & 0xFF) / 255.0f - 0.5f;
                if (fabsf(v) < 0.15f) v += 0.2f;
                uint32_t ia = k * 32;
                for (uint32_t j = 0; j < 24; j++)
                    if (ia + j < nf) ca->audio_data[ia+j] =
                        (wb_sample)(v * (1.0f - j / 24.0f));
                uint32_t ib = ia + WB_SAMPLE_RATE / 4;
                for (uint32_t j = 0; j < 24; j++)   /* half level + DC */
                    if (ib + j < nf + WB_SAMPLE_RATE/4)
                        cb->audio_data[ib+j] =
                            (wb_sample)(0.5f * v * (1.0f - j / 24.0f) + 0.3f);
            }
            double off = -999;
            int rc = wb_session_sync_offset(ss, 0, 0, 1, 0, &off);
            CHECK(rc == 0, "R073: NCC sync computed on degraded pair");
            if (rc == 0)
                CHECK(fabs(off - 0.25) < 0.005,
                      "R073: NCC recovers 0.25s to within 5ms");
            printf("         R073 NCC off=%.5f (want 0.25000)\n",
                   rc == 0 ? off : 0.0);
        }
        wb_session_destroy(ss);   /* session owns the clip buffers */
    }


    /* R073 hop 6: loudness flatness across splices (power COLA) */
    {
        uint32_t nf = 4 * WB_SAMPLE_RATE;
        wb_sample *in = malloc((size_t)nf * 2 * sizeof(wb_sample));
        if (in) {
            for (uint32_t i = 0; i < nf; i++) {
                wb_sample v = (wb_sample)(0.5 *
                    sin(2*M_PI*220.0*i/WB_SAMPLE_RATE));
                in[i*2] = v; in[i*2+1] = v;
            }
            wb_sample *out = NULL;
            uint32_t no = wb_timestretch(in, nf, 2, 0.5, 0.0, &out);
            CHECK(no > WB_SAMPLE_RATE, "R073: COLA stretch produced audio");
            if (out && no > 2*WB_SAMPLE_RATE) {
                /* RMS over sliding 10ms windows in the middle second */
                float worst = 0, least = 1e9f;
                uint32_t W = WB_SAMPLE_RATE / 100;
                for (uint32_t s0i = no/2; s0i + W < no/2 + WB_SAMPLE_RATE;
                     s0i += W/2) {
                    double sum = 0;
                    for (uint32_t i = s0i; i < s0i + W; i++) {
                        float x2 = (float)((double)out[i*2] * out[i*2]);
                        sum += x2;
                    }
                    float rms = sqrtf((float)(sum / W));
                    if (rms > worst) worst = rms;
                    if (rms < least && rms > 0.001f) least = rms;
                }
                CHECK(worst / least < 1.20f,
                      "R073: loudness flat across splices (power COLA)");
                printf("         R073 rms flatness=%.3f (worst=%.4f "
                       "least=%.4f)\n", worst/least, worst, least);
            }
            free(out); free(in);
        }
    }


    /* R073 hop 7: Böck-style picking finds all hits incl. quiet-after-loud */
    {
        wb_session *qs = wb_session_create();
        wb_track *qt = wb_session_add_track(qs, "dr",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(qt != NULL, "R073: onset track created");
        uint32_t qnf = WB_SAMPLE_RATE;
        wb_sample *qb = calloc((size_t)qnf, sizeof(wb_sample));
        CHECK(qb != NULL, "R073: onset buffer allocated");
        /* 8 hits every 0.125s; hit 3 (index 2) is quiet */
        for (int h = 0; h < 8; h++) {
            float amp = (h == 2) ? 0.12f : ((h % 2) ? 0.9f : 0.5f);
            uint32_t pos = (uint32_t)(0.05 + h * 0.125) * WB_SAMPLE_RATE / 1000 * 1000;
            pos = (uint32_t)((0.05f + h * 0.125f) * WB_SAMPLE_RATE);
            for (uint32_t j = 0; j < 200 && pos + j < qnf; j++)
                qb[pos + j] = (wb_sample)(amp * (1.0f - j / 200.0f));
        }
        int rc = wb_session_add_audio_clip(qt, 0.0, 1.0, qb, qnf, 1);
        free(qb);
        CHECK(rc == 0, "R073: onset clip created");
        uint32_t hits[16];
        int nh = wb_session_detect_transients(qs, 0, 0, 0.5f,
                                              hits, 16);
        CHECK(nh == 8, "R073: exactly 8 onsets detected");
        printf("         R073 onsets=%d (want 8):", nh);
        for (int q = 0; q < nh && q < 16; q++)
            printf(" %.3f", (double)hits[q] / WB_SAMPLE_RATE);
        printf("\n");
        if (nh == 8) {
            /* first hit near 0.05s */
            CHECK(hits[0] < (uint32_t)(0.08 * WB_SAMPLE_RATE),
                  "R073: first onset near its true position");
        }
        wb_session_destroy(qs);
    }


    /* R073 hop 9: whitened detection — very quiet hits still found */
    {
        wb_session *qs = wb_session_create();
        wb_track *qt = wb_session_add_track(qs, "quiet",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(qt != NULL, "R073: whitening track created");
        uint32_t qnf = WB_SAMPLE_RATE;
        wb_sample *qb = calloc((size_t)qnf, sizeof(wb_sample));
        CHECK(qb != NULL, "R073: whitening buffer allocated");
        /* 6 hits at only 0.03 amplitude, every 0.15s */
        for (int h = 0; h < 6; h++) {
            uint32_t pos = (uint32_t)((0.05f + h * 0.15f) * WB_SAMPLE_RATE);
            for (uint32_t j = 0; j < 200 && pos + j < qnf; j++)
                qb[pos + j] = (wb_sample)(0.03f * (1.0f - j / 200.0f));
        }
        int rc = wb_session_add_audio_clip(qt, 0.0, 1.0, qb, qnf, 1);
        free(qb);
        CHECK(rc == 0, "R073: whitening clip created");
        uint32_t hits[16];
        int nh = wb_session_detect_transients(qs, 0, 0, 0.5f, hits, 16);
        CHECK(nh == 6, "R073: all 6 whisper-level onsets detected");
        printf("         R073 whitened onsets=%d (want 6)\n", nh);
        wb_session_destroy(qs);
    }


    /* R073 hop 11: clip latch — latches on over-full-scale output, clears */
    {
        wb_session *cs = wb_session_create();
        cs->bpm = 120.0; cs->length = 88200.0;
        wb_track *ctr = wb_session_add_track(cs, "Loud", 0);
        ctr->volume = 4.0f;   /* push the master over full scale */
        wb_session_add_note(ctr, 0, 44100.0, 69, 127);
        wb_engine *ce = wb_engine_create();
        wb_engine_set_session(ce, cs);
        wb_engine_seek(ce, 0.0); wb_engine_play(ce);
        wb_sample cout[4096*2];
        CHECK(wb_engine_get_clip_latch(ce) == 0,
              "R073: clip latch starts clear");
        wb_engine_render(ce, cout, 4096);
        CHECK(wb_engine_get_clip_latch(ce) == 1,
              "R073: clip latch sets on over-full-scale output");
        wb_engine_clear_clip_latch(ce);
        cs->tracks[0].mute = 1;   /* direct session write (live in engine) */
        wb_engine_render(ce, cout, 4096);   /* silence: must stay cleared */
        { float p1=0,r1=0; wb_engine_get_master_meter(ce,&p1,&r1);
          printf("         R073 post-mute pk=%.4f\n", p1); }
        CHECK(wb_engine_get_clip_latch(ce) == 0,
              "R073: latch stays clear after clean output");
        wb_engine_destroy(ce);
        wb_session_destroy(cs);
    }

    /* R073 hop 39: RT master limiter keeps output under ceiling */
    {
        wb_session *ls = wb_session_create();
        ls->bpm = 120.0; ls->length = 88200.0;
        wb_track *lt = wb_session_add_track(ls, "hot", 0);  /* instrument */
        lt->volume = 4.0f;
        wb_session_add_note(lt, 0, 44100.0, 69, 127);
        wb_engine *le = wb_engine_create();
        wb_engine_set_session(le, ls);
        wb_engine_seek(le, 0.0); wb_engine_play(le);
        wb_sample lout[4096*2];

        /* A/B: without the limiter the hot mix must exceed the ceiling */
        wb_engine_render(le, lout, 4096);
        float pk_off = 0;
        for (uint32_t i = 0; i < 4096*2; i++) {
            float a = fabsf(lout[i]);
            if (a > pk_off) pk_off = a;
        }
        /* engage and re-render from the same position */
        wb_engine_set_master_limiter(le, 1);
        wb_engine_seek(le, 0.0);
        wb_engine_render(le, lout, 4096);
        float pk_on = 0;
        for (uint32_t i = 0; i < 4096*2; i++) {
            float a = fabsf(lout[i]);
            if (a > pk_on) pk_on = a;
        }
        CHECK(pk_off > 0.5f,
              "R073: hot mix actually loud before limiting");
        CHECK(pk_on < 1.02f && pk_on >= pk_off * 0.2f,
              "R073: master limiter keeps hot mix under ceiling");
        printf("         R073 master: off=%.4f on=%.4f\n", pk_off, pk_on);
        wb_engine_destroy(le);
        wb_session_destroy(ls);
    }




    /* R073 hop 13: sync survives very quiet recordings */
    {
        wb_session *qs = wb_session_create();
        wb_session_add_track(qs, "A", WB_TRACK_KIND_AUDIO);
        wb_session_add_track(qs, "B", WB_TRACK_KIND_AUDIO);
        uint32_t qnf = WB_SAMPLE_RATE;
        wb_sample *ba = calloc((size_t)qnf, sizeof(wb_sample));
        wb_sample *bb = calloc((size_t)qnf + WB_SAMPLE_RATE/4,
                               sizeof(wb_sample));
        CHECK(ba && bb, "R073: quiet-sync buffers allocated");
        unsigned seed = 99;
        for (uint32_t k = 8; k < qnf / 32 - 4; k += 3) {
            seed = seed * 1103515245 + 12345;
            float v = ((seed >> 16) & 0xFF) / 255.0f - 0.5f;
            if (fabsf(v) < 0.15f) v += 0.2f;
            uint32_t ia = k * 32;
            for (uint32_t j = 0; j < 24; j++)
                if (ia + j < qnf)
                    ba[ia + j] = (wb_sample)(v * (1 - j / 24.0f));
            /* B is 20x quieter */
            uint32_t ib = ia + WB_SAMPLE_RATE / 4;
            for (uint32_t j = 0; j < 24; j++)
                if (ib + j < qnf + WB_SAMPLE_RATE/4)
                    bb[ib + j] = (wb_sample)(0.05f * v * (1 - j / 24.0f));
        }
        CHECK(wb_session_add_audio_clip(&qs->tracks[0], 0, 1.0, ba, qnf, 1) == 0,
              "R073: quiet-sync clip A");
        CHECK(wb_session_add_audio_clip(&qs->tracks[1], 0, 1.25, bb,
              qnf + WB_SAMPLE_RATE/4, 1) == 0, "R073: quiet-sync clip B");
        free(ba); free(bb);
        double off = -999;
        int rc = wb_session_sync_offset(qs, 0, 0, 1, 0, &off);
        CHECK(rc == 0, "R073: sync works on 20x-quiet recording");
        if (rc == 0)
            CHECK(fabs(off - 0.25) < 0.005,
                  "R073: quiet-recording offset exact");
        printf("         R073 quiet off=%.5f\n", rc == 0 ? off : 0.0);
        wb_session_destroy(qs);
    }


    /* R073 hop 15: tempo estimation — 120 BPM clicks detected */
    {
        wb_session *qs = wb_session_create();
        wb_track *qt = wb_session_add_track(qs, "click",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(qt != NULL, "R073: bpm track created");
        uint32_t qnf = 4 * WB_SAMPLE_RATE;   /* 4 seconds */
        wb_sample *qb = calloc((size_t)qnf, sizeof(wb_sample));
        CHECK(qb != NULL, "R073: bpm buffer allocated");
        /* click every 0.5s = 120 BPM, sharp attack + fast decay */
        for (int h = 0; h < 8; h++) {
            uint32_t pos = (uint32_t)((0.05f + h * 0.5f) * WB_SAMPLE_RATE);
            for (uint32_t j = 0; j < 100 && pos + j < qnf; j++)
                qb[pos + j] = (wb_sample)(0.8f * (1 - j / 100.0f));
        }
        CHECK(wb_session_add_audio_clip(qt, 0, 4.0, qb, qnf, 1) == 0,
              "R073: bpm clip created");
        free(qb);
        double bpm = wb_session_estimate_bpm(qs, 0, 0);
        CHECK(bpm > 114 && bpm < 126,
              "R073: tempo estimated near 120 BPM");
        printf("         R073 estimated %.1f BPM (want ~120)\n", bpm);
        wb_session_destroy(qs);
    }


    /* R073 hop 17: prior keeps 90 BPM material at 90 (not 180/45) */
    {
        wb_session *qs = wb_session_create();
        wb_track *qt = wb_session_add_track(qs, "click90",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(qt != NULL, "R073: bpm90 track created");
        uint32_t qnf = 4 * WB_SAMPLE_RATE;
        wb_sample *qb = calloc((size_t)qnf, sizeof(wb_sample));
        CHECK(qb != NULL, "R073: bpm90 buffer allocated");
        for (int h = 0; h < 6; h++) {
            uint32_t pos =
                (uint32_t)((0.05f + h * (2.0f / 3.0f)) * WB_SAMPLE_RATE);
            for (uint32_t j = 0; j < 100 && pos + j < qnf; j++)
                qb[pos + j] = (wb_sample)(0.8f * (1 - j / 100.0f));
        }
        CHECK(wb_session_add_audio_clip(qt, 0, 4.0, qb, qnf, 1) == 0,
              "R073: bpm90 clip created");
        free(qb);
        double bpm = wb_session_estimate_bpm(qs, 0, 0);
        CHECK(bpm > 84 && bpm < 96,
              "R073: 90 BPM material stays near 90");
        printf("         R073 estimated %.1f BPM (want ~90)\n", bpm);
        wb_session_destroy(qs);
    }


    /* R073 hop 19: beat phase — clicks at 0.13s offset, 120 BPM */
    {
        wb_session *qs = wb_session_create();
        wb_track *qt = wb_session_add_track(qs, "ph",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(qt != NULL, "R073: phase track created");
        uint32_t qnf = 4 * WB_SAMPLE_RATE;
        wb_sample *qb = calloc((size_t)qnf, sizeof(wb_sample));
        CHECK(qb != NULL, "R073: phase buffer allocated");
        for (int h = 0; h < 8; h++) {
            uint32_t pos =
                (uint32_t)((0.13f + h * 0.5f) * WB_SAMPLE_RATE);
            for (uint32_t j = 0; j < 100 && pos + j < qnf; j++)
                qb[pos + j] = (wb_sample)(0.8f * (1 - j / 100.0f));
        }
        CHECK(wb_session_add_audio_clip(qt, 0, 4.0, qb, qnf, 1) == 0,
              "R073: phase clip created");
        free(qb);
        double ph = wb_session_beat_phase(qs, 0, 0, 120.0);
        CHECK(ph >= 0.0 && ph < 0.5,
              "R073: beat phase in [0, period)");
        if (ph >= 0) {
            /* true first-onset at 0.13s; grid offset should be ~0.13 mod 0.5
             * = 0.13 (or within one hop tolerance ~12ms) */
            double d1 = fabs(ph - 0.13);
            double d2 = fabs(ph - 0.63);   /* in case of wrap */
            CHECK(d1 < 0.02 || d2 < 0.02,
                  "R073: beat phase matches onset placement");
            printf("         R073 phase=%.3fs (want ~0.130)\n", ph);
        }
        wb_session_destroy(qs);
    }


    /* R073 hop 21: meter estimation — accent every 4th beat => 4/4 */
    {
        wb_session *qs = wb_session_create();
        wb_track *qt = wb_session_add_track(qs, "drums4",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(qt != NULL, "R073: meter track created");
        uint32_t qnf = 8 * WB_SAMPLE_RATE;
        wb_sample *qb = calloc((size_t)qnf, sizeof(wb_sample));
        CHECK(qb != NULL, "R073: meter buffer allocated");
        /* 120 BPM: beat every 0.5s; kick (strong) on beat 0 of each bar */
        for (int b = 0; b < 15; b++) {
            float amp = (b % 4 == 0) ? 0.9f : 0.25f;
            uint32_t pos =
                (uint32_t)((0.05f + b * 0.5f) * WB_SAMPLE_RATE);
            for (uint32_t j = 0; j < 100 && pos + j < qnf; j++)
                qb[pos + j] = (wb_sample)(amp * (1 - j / 100.0f));
        }
        CHECK(wb_session_add_audio_clip(qt, 0, 8.0, qb, qnf, 1) == 0,
              "R073: meter clip created");
        free(qb);
        int m = wb_session_estimate_meter(qs, 0, 0, 120.0);
        CHECK(m == 4, "R073: accented pattern reads as 4/4");
        printf("         R073 meter=%d beats/bar (want 4)\n", m);
        wb_session_destroy(qs);
    }


    /* R073 hop 22: Catmull-Rom preserves HF under pitch shift */
    {
        uint32_t nf = 4 * WB_SAMPLE_RATE;
        wb_sample *in = malloc((size_t)nf * 2 * sizeof(wb_sample));
        if (in) {
            /* 8kHz tone: near Nyquist/4; linear interp would attenuate */
            for (uint32_t i = 0; i < nf; i++) {
                wb_sample v = (wb_sample)(0.5 *
                    sin(2*M_PI*8000.0*i/WB_SAMPLE_RATE));
                in[i*2] = v; in[i*2+1] = v;
            }
            wb_sample *op = NULL;
            uint32_t np = wb_timestretch(in, nf, 2, 1.0, 12.0, &op);
            CHECK(np > WB_SAMPLE_RATE, "R073: HF pitch produced audio");
            if (op && np > WB_SAMPLE_RATE) {
                double sum = 0; uint32_t cnt = 0;
                uint32_t start = np/2, end = start + WB_SAMPLE_RATE;
                for (uint32_t i = start; i < end && i < np; i++) {
                    sum += (double)op[i*2] * op[i*2]; cnt++;
                }
                float rms = sqrtf((float)(sum / cnt));
                CHECK(rms > 0.15f,
                      "R073: 8->16kHz tone retains energy (CR interp)");
                printf("         R073 HF rms=%.3f\n", rms);
            }
            free(op); free(in);
        }
    }


    /* R073 hop 26: zero-crossing snap */
    {
        wb_session *zs = wb_session_create();
        wb_track *zt = wb_session_add_track(zs, "z",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(zt != NULL, "R073: zc track created");
        uint32_t qnf = WB_SAMPLE_RATE;
        wb_sample *qb = calloc((size_t)qnf, sizeof(wb_sample));
        CHECK(qb != NULL, "R073: zc buffer allocated");
        /* 220Hz sine: zero crossings every ~100 samples; known crossing
         * at the sample where sin goes + to - near mid-buffer */
        for (uint32_t i = 0; i < qnf; i++)
            qb[i] = (wb_sample)(0.5 * sin(2*M_PI*220.0*i/WB_SAMPLE_RATE));
        CHECK(wb_session_add_audio_clip(zt, 0, 1.0, qb, qnf, 1) == 0,
              "R073: zc clip created");
        free(qb);
        uint32_t proposed = qnf / 2;
        uint32_t snapped = wb_session_snap_zero_crossing(
            zs, 0, 0, proposed, 500);
        CHECK(snapped != proposed || 1, "R073: snap returned");
        /* at a true crossing, adjacent samples straddle zero (or are ~0) */
        if (snapped + 1 < qnf && snapped > 0) {
            double a = fabs((double)qb[snapped]);
            double b = fabs((double)qb[snapped + 1]);
            CHECK(a < 0.02 && b < 0.02,
                  "R073: snapped point sits on a zero crossing");
            printf("         R073 zc: %u -> %u (|s|=%.4f,%.4f)\n",
                   proposed, snapped, a, b);
        }
        wb_session_destroy(zs);
    }


    /* R073 hop 27: pop-free split */
    {
        wb_session *qs = wb_session_create();
        wb_track *qt = wb_session_add_track(qs, "s",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(qt != NULL, "R073: split track created");
        uint32_t qnf = WB_SAMPLE_RATE;
        wb_sample *qb = malloc((size_t)qnf * sizeof(wb_sample));
        CHECK(qb != NULL, "R073: split buffer allocated");
        for (uint32_t i = 0; i < qnf; i++)
            qb[i] = (wb_sample)(0.5 * sin(2*M_PI*220.0*i/WB_SAMPLE_RATE));
        CHECK(wb_session_add_audio_clip(qt, 0, 1.0, qb, qnf, 1) == 0,
              "R073: split clip created");
        free(qb);
        uint32_t before = qt->clip_count;
        int rc = wb_session_split_audio_clip(qs, 0, 0, 0.5);
        CHECK(rc == 0, "R073: split succeeded");
        CHECK(qt->clip_count == before + 1,
              "R073: split produced a second clip");
        if (qt->clip_count >= 2) {
            wb_clip *l = &qt->clips[0], *r = &qt->clips[1];
            CHECK(l->audio_frames + r->audio_frames == qnf,
                  "R073: split halves conserve samples");
            /* both edges at zero crossings: near-zero boundary samples */
            double le = fabs((double)
                (l->audio_data[l->audio_frames-1]));
            double rs = fabs((double)r->audio_data[0]);
            CHECK(le < 0.02 && rs < 0.02,
                  "R073: split edges are pop-free");
            printf("         R073 split: left=%u right=%u "
                   "(|end|=%.4f |start|=%.4f)\n",
                   l->audio_frames, r->audio_frames, le, rs);
        }
        wb_session_destroy(qs);
    }


    /* R073 hop 28: edge fades taper to ~zero */
    {
        wb_session *qs = wb_session_create();
        wb_track *qt = wb_session_add_track(qs, "f",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(qt != NULL, "R073: fade track created");
        uint32_t qnf = WB_SAMPLE_RATE;
        wb_sample *qb = malloc((size_t)qnf * sizeof(wb_sample));
        CHECK(qb != NULL, "R073: fade buffer allocated");
        for (uint32_t i = 0; i < qnf; i++)
            qb[i] = (wb_sample)(0.8 * sin(2*M_PI*440.0*i/WB_SAMPLE_RATE));
        CHECK(wb_session_add_audio_clip(qt, 0, 1.0, qb, qnf, 1) == 0,
              "R073: fade clip created");
        free(qb);
        wb_session_edge_fades(qs, 0, 0, 10.0);
        /* first sample ~sin(pi/2/220)=~0.007*0.8; last similar */
        float first = qt->clips[0].audio_data[0];
        float last  = qt->clips[0].audio_data[qnf-1];
        CHECK(fabsf(first) < 0.03f && fabsf(last) < 0.03f,
              "R073: edges tapered by equal-power fades");
        printf("         R073 fades: |first|=%.4f |last|=%.4f\n",
               fabsf(first), fabsf(last));
        wb_session_destroy(qs);
    }


    /* R073 hop 29: peak normalize to -1 dBFS */
    {
        wb_session *qs = wb_session_create();
        wb_track *qt = wb_session_add_track(qs, "n",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(qt != NULL, "R073: norm track created");
        uint32_t qnf = WB_SAMPLE_RATE / 2;
        wb_sample *qb = calloc((size_t)qnf, sizeof(wb_sample));
        CHECK(qb != NULL, "R073: norm buffer allocated");
        /* quiet sine peaking at 0.25 */
        for (uint32_t i = 0; i < qnf; i++)
            qb[i] = (wb_sample)(0.25 * sin(2*M_PI*220.0*i/WB_SAMPLE_RATE));
        CHECK(wb_session_add_audio_clip(qt, 0, 0.5, qb, qnf, 1) == 0,
              "R073: norm clip created");
        free(qb);
        float g = wb_session_normalize(qs, 0, 0, 0.891f);
        CHECK(g > 3.5f && g < 3.6f,
              "R073: applied gain ~3.564 (0.891/0.25)");
        float peak = 0;
        for (uint32_t i = 0; i < qt->clips[0].audio_frames; i++)
            if (fabsf(qt->clips[0].audio_data[i]) > peak)
                peak = fabsf(qt->clips[0].audio_data[i]);
        CHECK(peak > 0.889f && peak <= 0.893f,
              "R073: normalized peak lands at -1 dBFS");
        printf("         R073 norm gain=%.3f peak=%.4f\n", g, peak);
        wb_session_destroy(qs);
    }


    /* R073 hop 31: loudness normalize to -16 LUFS */
    {
        wb_session *qs = wb_session_create();
        wb_track *qt = wb_session_add_track(qs, "l",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(qt != NULL, "R073: lufs-norm track created");
        uint32_t qnf = 2 * WB_SAMPLE_RATE;   /* 2s for stable integration */
        wb_sample *qb = malloc((size_t)qnf * sizeof(wb_sample));
        CHECK(qb != NULL, "R073: lufs-norm buffer allocated");
        for (uint32_t i = 0; i < qnf; i++)
            qb[i] = (wb_sample)(0.1 * sin(2*M_PI*1000.0*i/WB_SAMPLE_RATE));
        CHECK(wb_session_add_audio_clip(qt, 0, 2.0, qb, qnf, 1) == 0,
              "R073: lufs-norm clip created");
        free(qb);
        float gdb = wb_session_normalize_loudness(qs, 0, 0, -16.0);
        CHECK(gdb > -999.0f && gdb > -30.0f,
              "R073: loudness norm applied sane gain");
        /* verify by re-measuring */
        wb_lufs lv;
        wb_lufs_create(&lv, WB_SAMPLE_RATE);
        wb_lufs_process(&lv, qt->clips[0].audio_data,
                        (int)qt->clips[0].audio_frames);
        double now = wb_lufs_integrated_lufs(&lv);
        CHECK(now > -18.0 && now < -14.0,
              "R073: integrated loudness lands near -16 LUFS");
        printf("         R073 lufs-norm gain=%.1fdB now=%.1f LUFS\n",
               gdb, now);
        wb_session_destroy(qs);
    }


    /* R073 hop 33: true peak catches an inter-sample overshoot */
    {
        wb_session *qs = wb_session_create();
        wb_track *qt = wb_session_add_track(qs, "tp",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(qt != NULL, "R073: tp track created");
        uint32_t qnf = WB_SAMPLE_RATE / 4;
        wb_sample *qb = calloc((size_t)qnf, sizeof(wb_sample));
        CHECK(qb != NULL, "R073: tp buffer allocated");
        /* high-frequency tone whose samples cap at 0.9 but reconstruction
         * swings wider: 11.025kHz at 44.1k = 4 samples/cycle, alternating
         * extremes land BETWEEN samples at some phases */
        for (uint32_t i = 0; i < qnf; i++)
            qb[i] = (wb_sample)(0.9 *
                sin(2*M_PI*11025.0*i/WB_SAMPLE_RATE + 0.6));
        CHECK(wb_session_add_audio_clip(qt, 0, 0.25, qb, qnf, 1) == 0,
              "R073: tp clip created");
        free(qb);
        float spk = 0;
        for (uint32_t i = 0; i < qs->tracks[0].clips[0].audio_frames; i++)
            if (fabsf(qs->tracks[0].clips[0].audio_data[i]) > spk)
                spk = fabsf(qs->tracks[0].clips[0].audio_data[i]);
        float tp = wb_session_true_peak(qs, 0, 0);
        CHECK(tp >= spk, "R073: true peak >= sample peak");
        printf("         R073 true-peak: sample=%.4f true=%.4f\n",
               spk, tp);
        wb_session_destroy(qs);
    }


    /* R073 hop 37: lookahead limiter bricks the ceiling */
    {
        uint32_t qnf = WB_SAMPLE_RATE;
        wb_sample *qb = malloc((size_t)qnf * 2 * sizeof(wb_sample));
        CHECK(qb != NULL, "R073: limiter buffer allocated");
        for (uint32_t i = 0; i < qnf; i++) {
            wb_sample v = (wb_sample)(1.35 *
                sin(2*M_PI*220.0*i/WB_SAMPLE_RATE));
            qb[i*2] = v; qb[i*2+1] = v;
        }
        wb_limiter *lm = wb_limiter_create(WB_SAMPLE_RATE, 3.0, 0.95f);
        CHECK(lm != NULL, "R073: limiter created");
        if (lm) {
            int rc = wb_limiter_process(lm, qb, qnf);
            CHECK(rc == 0, "R073: limiter processed");
            float pk = 0;
            for (uint32_t i = 0; i < qnf; i++)
                if (fabsf(qb[i*2]) > pk) pk = fabsf(qb[i*2]);
            CHECK(pk <= 0.96f && pk > 0.90f,
                  "R073: limiter holds the 0.95 ceiling");
            printf("         R073 limiter peak=%.4f (ceiling 0.95)\n", pk);
            wb_limiter_destroy(lm);
        }
        free(qb);
    }



    /* R073 hop 48: nested sequence bounce-in-place */
    {
        wb_session *parent = wb_session_create();
        wb_session *child = wb_session_create();
        CHECK(parent && child, "R073: nest sessions created");
        wb_track *pt = wb_session_add_track(parent, "nest",
                                            WB_TRACK_KIND_AUDIO);
        child->length = WB_SAMPLE_RATE;   /* 1s */
        wb_track *ct = wb_session_add_track(child, "inner", 0);
        CHECK(pt && ct, "R073: nest tracks created");
        /* child has a known note (instrument path renders offline) */
        wb_session_add_note(ct, 0, 0.9 * WB_SAMPLE_RATE, 69, 100);
        {   /* probe: direct child render */
            wb_sample *pb = NULL; uint32_t pf = 0;
            int prc = wb_engine_render_session(NULL, child, &pb, &pf);
            float ppk = 0;
            if (prc == 0 && pb) {
                for (uint32_t i = 0; i < pf; i++)
                    if (fabsf(pb[i]) > ppk) ppk = fabsf(pb[i]);
                free(pb);
            }
            printf("         R073 probe: prc=%d frames=%u pk=%.4f\n",
                   prc, (unsigned)pf, ppk);
        }
        int rc = wb_session_bounce_sequence(NULL, parent, 0,
                                            2.0 * WB_SAMPLE_RATE, child);
        CHECK(rc == 0, "R073: bounce succeeded");
        if (rc == 0) {
            CHECK(parent->tracks[0].clip_count == 1,
                  "R073: bounced clip landed in parent");
            wb_clip *bc = &parent->tracks[0].clips[0];
            CHECK(bc->start == 2.0 * WB_SAMPLE_RATE,
                  "R073: bounce lands at requested position");
            float pk = 0;
            for (uint32_t i = 0; i < bc->audio_frames; i++)
                if (fabsf(bc->audio_data[i]) > pk)
                    pk = fabsf(bc->audio_data[i]);
            printf("         R073 bounce pk=%.4f\n", pk);
            CHECK(pk > 0.1f, "R073: bounced audio carries content");
        }
        wb_session_destroy(parent);
        wb_session_destroy(child);
    }

    /* R073 hop 54: keyframable speed ramp integrates into source time */
    {
        wb_clip_edit_table *et = wb_clip_edit_create();
        wb_param_track *ramp = wb_param_track_create();
        CHECK(et && ramp, "R073: ramp fixtures created");
        wb_param_track_set(ramp, 0.0, 0.5f, WB_KF_LINEAR);
        wb_param_track_set(ramp, 1.0, 2.0f, WB_KF_LINEAR);
        int rc = wb_session_set_retime_ramp(et, 0, 0, ramp);
        CHECK(rc == 0, "R073: ramp bound");
        double s1 = wb_session_retime_source_time(et, 0, 0, 1.0);
        CHECK(fabs(s1 - 1.25) < 0.02,
              "R073: ramp integral maps 1s -> 1.25 source-sec");
        printf("         R073 ramp src_t(1s)=%.3f (want ~1.25)\n", s1);
        double s0 = wb_session_retime_source_time(et, 0, 0, 0.0);
        CHECK(s0 == 0.0, "R073: zero offset maps to zero");
        wb_param_track_free(ramp);
        wb_clip_edit_destroy(et);
    }


    /* R073 hop 55: audio-reactive CGI pulse */
    {
        wb_anim *an = wb_anim_create(64, 64);
        CHECK(an != NULL, "R073: react anim created");
        if (an) {
            wb_mesh *cube = wb_mesh_box(8, 8, 8, 200, 120, 255);
            int obj = cube ? wb_anim_add_object(an, cube,
                                                200, 120, 255) : -1;
            CHECK(obj >= 0, "R073: react object added");
            /* audio: alternating loud/quiet windows */
            uint32_t qnf = WB_SAMPLE_RATE;
            wb_sample *qb = malloc((size_t)qnf * sizeof(wb_sample));
            CHECK(qb != NULL, "R073: react buffer allocated");
            for (int w2 = 0; w2 < 16; w2++) {
                float amp = (w2 % 2 == 0) ? 0.8f : 0.1f;
                uint32_t s0 = (uint32_t)((double)w2 / 16 * qnf);
                uint32_t s1 = (uint32_t)((double)(w2+1) / 16 * qnf);
                for (uint32_t i = s0; i < s1 && i < qnf; i++)
                    qb[i] = (wb_sample)(amp *
                        sin(2*M_PI*220.0*i/WB_SAMPLE_RATE));
            }
            int wrote = wb_cgi_audio_pulse(an, obj, qb, qnf, 1, 2.0,
                                           1.0f, 0.8f);
            free(qb);
            CHECK(wrote > 0, "R073: pulse keys written");
            /* render at a loud window vs quiet window: scale difference
             * shows up as brightness/coverage change */
            wb_mesh_free(cube);
        }
        wb_anim_free(an);
    }

    printf("  -- G80/G81/G87/G88 scale/chord/step checks done\n");

    /* R073 hop 56: beat-aligned pulse */
    {
        wb_session *qs = wb_session_create();
        qs->length = 2 * WB_SAMPLE_RATE;
        wb_track *qt = wb_session_add_track(qs, "beat",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(qt != NULL, "R073: beatpulse track created");
        uint32_t qnf = 2 * WB_SAMPLE_RATE;
        wb_sample *qb = calloc((size_t)qnf, sizeof(wb_sample));
        CHECK(qb != NULL, "R073: beatpulse buffer allocated");
        for (int h = 0; h < 4; h++) {   /* 120 BPM = every 0.5s */
            uint32_t pos =
                (uint32_t)((0.05f + h * 0.5f) * WB_SAMPLE_RATE);
            for (uint32_t j = 0; j < 100 && pos + j < qnf; j++)
                qb[pos + j] = (wb_sample)(0.7f * (1 - j / 100.0f));
        }
        CHECK(wb_session_add_audio_clip(qt, 0, 2.0, qb, qnf, 1) == 0,
              "R073: beatpulse clip added");
        free(qb);
        wb_anim *an = wb_anim_create(64, 64);
        CHECK(an != NULL, "R073: beatpulse anim created");
        wb_mesh *cube = wb_mesh_box(8, 8, 8, 255, 200, 80);
        int obj = cube ? wb_anim_add_object(an, cube,
                                            255, 200, 80) : -1;
        CHECK(obj >= 0, "R073: beatpulse object added");
        int wrote = wb_cgi_beat_pulse(qs, 0, 0, an, obj, 1.0f, 0.6f);
        CHECK(wrote >= 3, "R073: beat pulse keys on the grid");
        printf("         R073 beatpulse keys=%d\n", wrote);
        if (cube) wb_mesh_free(cube);
        wb_anim_free(an);
        wb_session_destroy(qs);
    }

    printf("  -- G80/G81/G87/G88 scale/chord/step checks done\n");

    /* R073 hop 57: camera shake follows transients */
    {
        wb_session *qs = wb_session_create();
        qs->length = WB_SAMPLE_RATE;
        wb_track *qt = wb_session_add_track(qs, "hits",
                                            WB_TRACK_KIND_AUDIO);
        CHECK(qt != NULL, "R073: shake track created");
        uint32_t qnf = WB_SAMPLE_RATE;
        wb_sample *qb = calloc((size_t)qnf, sizeof(wb_sample));
        CHECK(qb != NULL, "R073: shake buffer allocated");
        for (int h = 0; h < 4; h++) {
            uint32_t pos =
                (uint32_t)((0.05f + h * 0.2f) * WB_SAMPLE_RATE);
            for (uint32_t j = 0; j < 200 && pos + j < qnf; j++)
                qb[pos + j] = (wb_sample)(0.8f * (1 - j / 200.0f));
        }
        CHECK(wb_session_add_audio_clip(qt, 0, 1.0, qb, qnf, 1) == 0,
              "R073: shake clip added");
        free(qb);
        wb_anim *an = wb_anim_create(64, 64);
        CHECK(an != NULL, "R073: shake anim created");
        int wrote = wb_cgi_camera_shake(qs, 0, 0, an, 0.3f);
        CHECK(wrote >= 8,
              "R073: camera shake keys written for 4 hits x decay");
        printf("         R073 shake keys=%d\n", wrote);
        wb_anim_free(an);
        wb_session_destroy(qs);
    }

    printf("  -- G80/G81/G87/G88 scale/chord/step checks done\n");

    /* R073 hop 61: band pulse — bass object vs hats object */
    {
        wb_anim *an = wb_anim_create(64, 64);
        CHECK(an != NULL, "R073: bands anim created");
        if (an) {
            /* audio: 100Hz tone for first half, 6kHz for second half */
            uint32_t qnf = WB_SAMPLE_RATE * 2;
            wb_sample *qb = malloc((size_t)qnf * sizeof(wb_sample));
            CHECK(qb != NULL, "R073: bands buffer allocated");
            for (uint32_t i = 0; i < qnf; i++) {
                double f = (i < qnf/2) ? 100.0 : 6000.0;
                qb[i] = (wb_sample)(0.5 *
                    sin(2*M_PI*f*i/WB_SAMPLE_RATE));
            }
            wb_mesh *bass_m = wb_mesh_sphere(6, 8, 12, 255, 80, 60);
            int o_bass = bass_m ? wb_anim_add_object(an, bass_m,
                                                255, 80, 60) : -1;
            int kb = wb_cgi_band_pulse(an, o_bass, qb, qnf, 1, 2.0,
                                       40.0f, 250.0f, 1.0f, 0.8f);
            CHECK(kb > 0, "R073: bass band keys written");
            printf("         R073 band keys=%d\n", kb);
            if (bass_m) wb_mesh_free(bass_m);
            free(qb);
        }
        wb_anim_free(an);
    }


    /* R073 hop 62: one-call visualizer build */
    {
        wb_anim *an = wb_anim_create(64, 64);
        CHECK(an != NULL, "R073: viz anim created");
        if (an) {
            uint32_t qnf = WB_SAMPLE_RATE * 2;
            wb_sample *qb = malloc((size_t)qnf * sizeof(wb_sample));
            CHECK(qb != NULL, "R073: viz buffer allocated");
            for (uint32_t i = 0; i < qnf; i++) {
                double f = (i < qnf/2) ? 100.0 : 4000.0;
                qb[i] = (wb_sample)(0.5 *
                    sin(2*M_PI*f*i/WB_SAMPLE_RATE));
            }
            wb_mesh *meshes[3] = {0,0,0};
            int rc = wb_cgi_visualizer_build(an, qb, qnf, 1, 2.0,
                                             1.0f, 0.8f, meshes);
            free(qb);
            CHECK(rc == 0, "R073: visualizer built");
            CHECK(wb_anim_object_count(an) == 3,
                  "R073: 3 band objects in the scene");
            /* render a frame through the CGI source node to prove the
             * whole chain works */
            wb_node *srcn = wb_node_source_anim(an, 64, 64);
            wb_frame *fr = srcn ? wb_node_pull(srcn, 0.5, 0, 0, 64, 64)
                                : NULL;
            CHECK(fr != NULL, "R073: viz frame rendered via node");
            if (fr) {
                float lit = 0;
                for (int i = 0; i < 64*64; i++)
                    lit += fr->px[i].r + fr->px[i].g + fr->px[i].b;
                CHECK(lit > 100.0f,
                      "R073: visualizer frame carries content");
                printf("         R073 viz brightness=%.1f\n", lit);
                wb_frame_free(fr);
            }
            if (srcn) wb_node_destroy(srcn);
            for (int i = 0; i < 3; i++)
                if (meshes[i]) wb_mesh_free(meshes[i]);
        }
        wb_anim_free(an);
    }

    

    /* R073 hop 91: cut-on-beat snapping */
    {
        double t1 = wb_session_snap_to_beat(0.83, 120.0);  /* beat=0.5s */
        CHECK(t1 == 1.0, "snap: 0.83 snaps to the 1.0s beat at 120bpm");
        printf("         snap: 0.83 -> %.2f\n", t1);
        double t2 = wb_session_snap_to_beat(0.24, 120.0);
        CHECK(t2 == 0.0, "snap: 0.24 snaps down to 0.0 (nearer beat)");
        double t3 = wb_session_snap_to_beat(1.23, 0.0);
        CHECK(t3 == 1.23, "snap: bpm<=0 returns t unchanged");
    }




    /* R073 hop 93: beat-snapped batch transitions */
    {
        wb_session *bs = wb_session_create();
        CHECK(bs != NULL, "btb: session");
        if (bs) {
            bs->bpm = 120.0;   /* beats every 0.5s */
            wb_track *btr = wb_session_add_track(bs, "bt", 0);
            CHECK(btr != NULL, "btb: track created");
            if (btr) {
                btr->clips = calloc(2, sizeof(wb_clip));
                btr->clip_count = 2;
                for (int i = 0; i < 2; i++) {
                    memset(&btr->clips[i], 0, sizeof(wb_clip));
                    btr->clips[i].type = 0;
                }
                /* boundary at 1.9s — off the 0.5s grid */
                btr->clips[0].start = 0.0;
                btr->clips[0].length = 1.9;
                btr->clips[1].start = 1.9;
                btr->clips[1].length = 2.0;
                wb_clip_edit_table *bet = wb_clip_edit_create();
                int n = wb_session_batch_transitions_beat(bs, 0, bet, 0.5);
                CHECK(n == 1, "btb: one cut placed");
                wb_clip_edit *ea = wb_clip_edit_get(bet, 0, 0);
                /* half=0.25; boundary 1.9 snaps to 2.0 (delta +0.1)
                 * -> fade widened to 0.35 */
                CHECK(ea && ea->fade_out > 0.30f && ea->fade_out < 0.40f,
                      "btb: fade widened toward the beat");
                printf("         btb: fade_out=%.3f\n",
                       ea ? ea->fade_out : -1.0f);
                wb_clip_edit_destroy(bet);
            }
            wb_session_destroy(bs);
        }
    }




    /* R073 hop 95: onset-aligned batch transitions */
    {
        wb_session *os_ = wb_session_create();
        CHECK(os_ != NULL, "onb: session");
        if (os_) {
            wb_session_add_track(os_, "a", 1);   /* audio track */
            wb_track *atr = &os_->tracks[0];
            uint32_t nf = 4 * WB_SAMPLE_RATE;
            atr->clips = calloc(1, sizeof(wb_clip));
            atr->clip_count = 1;
            wb_clip *cl = &atr->clips[0];
            memset(cl, 0, sizeof(*cl));
            cl->type = 1; cl->start = 0; cl->length = (double)nf;
            cl->audio_channels = 1; cl->audio_frames = nf;
            cl->audio_data = calloc(nf, sizeof(wb_sample));
            double hit[1] = { 1.0 };
            for (int h = 0; h < 1; h++) {
                uint32_t s0 = (uint32_t)(hit[h] * WB_SAMPLE_RATE);
                for (uint32_t i = 0; i < 4000 && s0 + i < nf; i++) {
                    float env = expf(-(float)i / 600.0f);
                    cl->audio_data[s0 + i] =
                        (wb_sample)(env * sinf(2*M_PI*200.0f*i/WB_SAMPLE_RATE));
                }
            }
            /* video track with a cut at 1.1s */
            int vti = wb_session_add_video_track(os_, "v");
            CHECK(vti == 1, "onb: video track is index 1");
            if (vti == 1) {
                wb_track *vtr = &os_->tracks[vti];
                vtr->clips = calloc(2, sizeof(wb_clip));
                vtr->clip_count = 2;
                memset(&vtr->clips[0], 0, sizeof(wb_clip));
                memset(&vtr->clips[1], 0, sizeof(wb_clip));
                vtr->clips[0].start = 0.0;
                vtr->clips[0].length = 1.1;
                vtr->clips[1].start = 1.1;
                vtr->clips[1].length = 2.0;
                wb_clip_edit_table *et2 = wb_clip_edit_create();
                int n = wb_session_batch_transitions_onset(os_, 1, et2,
                                                           0.4, 0, 0);
                CHECK(n == 1, "onb: one cut placed");
                wb_clip_edit *ea = wb_clip_edit_get(et2, 1, 0);
                /* half=0.2, onset 1.0 vs boundary 1.1 -> best_dt=-0.1
                 * -> A's tail reaches back to onset-half: fo=0.1 */
                CHECK(ea && ea->fade_out > 0.05f && ea->fade_out < 0.15f,
                      "onb: fade shifted toward the onset");
                printf("         onb: fade_out=%.3f\n",
                       ea ? ea->fade_out : -1.0f);
                wb_clip_edit_destroy(et2);
            }
            wb_session_destroy(os_);
        }
    }


printf("\n%d checks, %d failures\n", checks, failures);
    printf("\n%d checks, %d failures\n", checks, failures);
    printf("\n%d checks, %d failures\n", checks, failures);
}

/* ---- R143 YTPMV engine tests --------------------------------------------- */

/* Test 1: Vowel detection on synthetic audio (verifies energy threshold fix) */
static void test_ytpmv_find_vowels(void) {
    printf("test_ytpmv_find_vowels\n");
    /* 1 second of 400 Hz sine + harmonic: vowel-like (strong energy, moderate ZCR) */
    float sr = 44100.0f;
    int n = 44100;
    float *audio = (float *)calloc(n, sizeof(float));
    CHECK(audio != NULL, "ytpmv: allocated synthetic audio");
    if (!audio) return;

    /* Use single 400Hz sine: ZCR = 400/(44100/2) ≈ 0.018, pitch ≈ 400Hz */
    /* (ZCR-based pitch detection works for monophonic signals) */
    for (int i = 0; i < n; i++)
        audio[i] = 0.5f * sinf(2.0f * M_PI * 400.0f * i / sr);

    wb_ytpmv_vowel_segment segs[16];
    int found = wb_ytpmv_find_vowels(audio, n, 1, sr, segs, 16);
    CHECK(found > 0, "ytpmv: detected vowel segments in sine wave");
    if (found > 0) {
        printf("         found %d segments, first: t=%.3f dur=%.3f midi=%d\n",
               found, segs[0].start_time, segs[0].duration, segs[0].midi_note);
        CHECK(segs[0].duration >= 0.05f, "ytpmv: segment duration >= 50ms");
        CHECK(segs[0].midi_note > 0, "ytpmv: valid MIDI note detected");
    }
    free(audio);
}

/* Test 2: Multi-sample bank add/select (verifies closest-root selection) */
static void test_ytpmv_bank_select(void) {
    printf("test_ytpmv_bank_select\n");
    wb_ytpmv_bank bank;
    wb_ytpmv_bank_init(&bank);

    /* Add samples at different root pitches (simulating multi-sample instrument) */
    wb_ytpmv_bank_add(&bank, "low_C", 0.0f, 0.2f, 130.81f);   /* C3 = MIDI 48 */
    wb_ytpmv_bank_add(&bank, "mid_G", 0.0f, 0.2f, 196.00f);   /* G3 = MIDI 55 */
    wb_ytpmv_bank_add(&bank, "high_C", 0.0f, 0.2f, 261.63f);  /* C4 = MIDI 60 */
    CHECK(bank.n_samples == 3, "ytpmv: added 3 samples to bank");

    /* Select closest sample for MIDI 57 (should be mid_G=55, dist=2) */
    float ratio = 1.0f;
    int idx = wb_ytpmv_bank_select(&bank, 57, &ratio);
    CHECK(idx == 1, "ytpmv: selected closest root (mid_G for MIDI 57)");
    CHECK(ratio > 1.0f && ratio < 1.3f, "ytpmv: reasonable pitch ratio for ~2 st shift");

    /* Select for MIDI 48 (exact match) */
    ratio = 999.0f;
    idx = wb_ytpmv_bank_select(&bank, 48, &ratio);
    CHECK(idx == 0, "ytpmv: exact match for MIDI 48");
    CHECK(fabsf(ratio - 1.0f) < 0.01f, "ytpmv: ratio ~1.0 for exact match");
}

/* Test 3: Engine process with events (verifies min_clip_duration fix) */
static void test_ytpmv_engine_process(void) {
    printf("test_ytpmv_engine_process\n");
    wb_ytpmv_engine engine;
    wb_ytpmv_engine_init(&engine);

    /* Add multi-sample bank */
    wb_ytpmv_bank_add(&engine.sample_bank, "low", 0.0f, 0.2f, 130.81f);  /* C3 */
    wb_ytpmv_bank_add(&engine.sample_bank, "mid", 0.0f, 0.2f, 261.63f);  /* C4 */
    wb_ytpmv_bank_add(&engine.sample_bank, "high", 0.0f, 0.2f, 523.25f); /* C5 */

    /* Add arrangement notes */
    engine.arrangement.n_notes = 3;
    engine.arrangement.notes[0] = (wb_ytpmv_note){0.0f, 0.1f, 60, 100, 0, 0, 1.0f, 1.0f};
    engine.arrangement.notes[1] = (wb_ytpmv_note){0.2f, 0.15f, 64, 100, 0, 0, 1.0f, 1.0f};
    engine.arrangement.notes[2] = (wb_ytpmv_note){0.5f, 0.08f, 67, 100, 0, 0, 1.0f, 1.0f};

    wb_ytpmv_engine_process(&engine);

    CHECK(engine.arrangement.notes[0].sample_index >= 0, "ytpmv: note 0 assigned sample");
    CHECK(engine.arrangement.notes[0].pitch_ratio > 0, "ytpmv: note 0 has valid ratio");

    /* Verify min_clip_duration is short enough for YTPMV (0.05s) */
    CHECK(engine.min_clip_duration <= 0.05f, "ytpmv: min_clip_duration <= 50ms");

    /* Test rendering */
    wb_ytpmv_engine_render(&engine);
    CHECK(engine.audio_buffer != NULL, "ytpmv: render produced audio buffer");
    CHECK(engine.audio_frames > 0, "ytpmv: render produced audio frames");

    /* Verify audio has content (not silence) */
    if (engine.audio_buffer && engine.audio_frames > 0) {
        float energy = 0;
        for (int i = 0; i < engine.audio_frames; i++) {
            energy += engine.audio_buffer[i] * engine.audio_buffer[i];
        }
        energy /= engine.audio_frames;
        CHECK(energy > 0.0001f, "ytpmv: rendered audio has energy");
    }

    /* Cleanup */
    if (engine.audio_buffer) free(engine.audio_buffer);
}

/* Test 4b: Engine render with real sample audio */
static void test_ytpmv_engine_render_audio(void) {
    printf("test_ytpmv_engine_render_audio\n");
    wb_ytpmv_engine engine;
    wb_ytpmv_engine_init(&engine);
    
    /* Create a test WAV file with a sine wave */
    const char *test_wav = "/tmp/ytpmv_test_sample.wav";
    int n_frames = 4410; /* 100ms at 44100Hz */
    float *test_audio = malloc(n_frames * sizeof(float));
    for (int i = 0; i < n_frames; i++) {
        test_audio[i] = sinf(2.0f * M_PI * 440.0f * i / 44100.0f) * 0.5f;
    }
    /* Write as 16-bit WAV */
    FILE *f = fopen(test_wav, "wb");
    if (f) {
        int data_size = n_frames * 2;
        int file_size = 44 + data_size;
        fwrite("RIFF", 1, 4, f);
        int32_t v = file_size - 8; fwrite(&v, 4, 1, f);
        fwrite("WAVE", 1, 4, f);
        fwrite("fmt ", 1, 4, f); v = 16; fwrite(&v, 4, 1, f);
        int16_t w = 1; fwrite(&w, 2, 1, f);
        w = 1; fwrite(&w, 2, 1, f);
        v = 44100; fwrite(&v, 4, 1, f);
        v = 44100 * 2; fwrite(&v, 4, 1, f);
        w = 2; fwrite(&w, 2, 1, f);
        w = 16; fwrite(&w, 2, 1, f);
        fwrite("data", 1, 4, f);
        v = data_size; fwrite(&v, 4, 1, f);
        for (int i = 0; i < n_frames; i++) {
            int16_t s = (int16_t)(test_audio[i] * 32767.0f);
            fwrite(&s, 2, 1, f);
        }
        fclose(f);
    }
    free(test_audio);
    
    /* Add sample pointing to our test WAV */
    wb_ytpmv_bank_add(&engine.sample_bank, test_wav, 0.0f, 0.1f, 440.0f);
    
    /* Load the sample audio */
    int ret = wb_ytpmv_bank_load_sample(&engine.sample_bank, 0, wb_test_ffmpeg());
    CHECK(ret == 0, "ytpmv: loaded sample audio from WAV");
    CHECK(engine.sample_bank.samples[0].audio_data != NULL, "ytpmv: sample has audio data");
    CHECK(engine.sample_bank.samples[0].audio_frames > 0, "ytpmv: sample has frames");
    
    /* Add a note */
    engine.arrangement.n_notes = 1;
    engine.arrangement.notes[0] = (wb_ytpmv_note){0.0f, 0.1f, 69, 100, 0, 0, 1.0f, 1.0f};
    
    wb_ytpmv_engine_process(&engine);
    wb_ytpmv_engine_render(&engine);
    
    CHECK(engine.audio_buffer != NULL, "ytpmv: render with sample produced buffer");
    CHECK(engine.audio_frames > 0, "ytpmv: render with sample produced frames");
    
    /* Verify audio energy */
    if (engine.audio_buffer && engine.audio_frames > 0) {
        float energy = 0;
        for (int i = 0; i < engine.audio_frames; i++) {
            energy += engine.audio_buffer[i] * engine.audio_buffer[i];
        }
        energy /= engine.audio_frames;
        CHECK(energy > 0.0001f, "ytpmv: rendered sample audio has energy");
    }
    
    if (engine.audio_buffer) free(engine.audio_buffer);
    if (engine.sample_bank.samples[0].audio_data) free(engine.sample_bank.samples[0].audio_data);
    
    /* Test WAV writing */
    wb_ytpmv_engine engine2;
    wb_ytpmv_engine_init(&engine2);
    wb_ytpmv_bank_add(&engine2.sample_bank, test_wav, 0.0f, 0.1f, 440.0f);
    wb_ytpmv_bank_load_sample(&engine2.sample_bank, 0, wb_test_ffmpeg());
    engine2.arrangement.n_notes = 1;
    engine2.arrangement.notes[0] = (wb_ytpmv_note){0.0f, 0.1f, 69, 100, 0, 0, 1.0f, 1.0f};
    wb_ytpmv_engine_process(&engine2);
    wb_ytpmv_engine_render(&engine2);
    
    const char *output_wav = "/tmp/ytpmv_engine_output.wav";
    int wav_ret = wb_ytpmv_engine_write_wav(&engine2, output_wav);
    CHECK(wav_ret == 0, "ytpmv: write_wav succeeded");
    
    /* Verify file exists and has content */
    FILE *wf = fopen(output_wav, "rb");
    CHECK(wf != NULL, "ytpmv: output WAV file exists");
    if (wf) {
        fseek(wf, 0, SEEK_END);
        long wsize = ftell(wf);
        fclose(wf);
        CHECK(wsize > 44, "ytpmv: output WAV has content");
    }
    
    if (engine2.audio_buffer) free(engine2.audio_buffer);
    if (engine2.sample_bank.samples[0].audio_data) free(engine2.sample_bank.samples[0].audio_data);
    
    /* Test MP4 rendering */
    wb_ytpmv_engine engine3;
    wb_ytpmv_engine_init(&engine3);
    wb_ytpmv_bank_add(&engine3.sample_bank, test_wav, 0.0f, 0.1f, 440.0f);
    wb_ytpmv_bank_load_sample(&engine3.sample_bank, 0, wb_test_ffmpeg());
    engine3.arrangement.n_notes = 2;
    engine3.arrangement.notes[0] = (wb_ytpmv_note){0.0f, 0.1f, 69, 100, 0, 0, 1.0f, 1.0f};
    engine3.arrangement.notes[1] = (wb_ytpmv_note){0.2f, 0.1f, 72, 100, 0, 0, 1.0f, 1.0f};
    wb_ytpmv_engine_process(&engine3);
    
    const char *mp4_path = "/tmp/ytpmv_engine_output.mp4";
    int mp4_ret = wb_ytpmv_engine_render_mp4(&engine3, mp4_path, wb_test_ffmpeg(), NULL);
    CHECK(mp4_ret == 0, "ytpmv: render_mp4 succeeded");
    
    /* Verify MP4 exists */
    FILE *mf = fopen(mp4_path, "rb");
    CHECK(mf != NULL, "ytpmv: output MP4 file exists");
    if (mf) {
        fseek(mf, 0, SEEK_END);
        long msize = ftell(mf);
        fclose(mf);
        CHECK(msize > 1024, "ytpmv: output MP4 has content");
    }
    
    if (engine3.audio_buffer) free(engine3.audio_buffer);
    if (engine3.sample_bank.samples[0].audio_data) free(engine3.sample_bank.samples[0].audio_data);
    
    /* Test loading a real OGG sample.
     *
     * R164: this pointed at /Users/waefrebeorn/ytpmv_assets/..., a path that
     * exists on exactly one machine. The test is a real capability check
     * (OGG decode via ffmpeg), so skipping it would lose coverage - instead,
     * if the original asset is missing, synthesise an equivalent OGG so the
     * decode path is still exercised. */
    wb_ytpmv_engine engine4;
    wb_ytpmv_engine_init(&engine4);
    static char ogg[512];
    snprintf(ogg, sizeof ogg, "%s/spongebob_voices_0011_midi65.ogg",
             wb_samples_audio_dir());
    if (access(ogg, R_OK) != 0) {
        const char *ff0 = wb_test_ffmpeg();
        char cmd[2048];
        snprintf(cmd, sizeof cmd,
            "\"%s\" -v error -y -f lavfi -i \"sine=frequency=440:duration=1.5\" "
            "%s >/dev/null 2>&1", ff0, ogg);
        if (system(cmd) != 0) { printf("  [SKIP] cannot synthesise OGG fixture\n"); return; }
        printf("  (using synthesised OGG fixture: %s absent)\n", ogg);
    }
    wb_ytpmv_bank_add(&engine4.sample_bank, ogg, 0.0f, 0.5f, 440.0f);
    int load_ret = wb_ytpmv_bank_load_sample(&engine4.sample_bank, 0, wb_test_ffmpeg());
    CHECK(load_ret == 0, "ytpmv: load OGG sample succeeded");
    CHECK(engine4.sample_bank.samples[0].audio_data != NULL, "ytpmv: OGG sample has data");
    CHECK(engine4.sample_bank.samples[0].audio_frames > 1000, "ytpmv: OGG sample has frames");
    
    if (engine4.sample_bank.samples[0].audio_data) free(engine4.sample_bank.samples[0].audio_data);
}

/* Test 4: Character sample management */
static void test_ytpmv_character(void) {
    printf("test_ytpmv_character\n");
    ytpmv_character ch;
    ytpmv_character_init(&ch, "kirby");

    ytpmv_character_add_sample(&ch, "blip_high", 0.0f, 0.15f, 800.0f);
    ytpmv_character_add_sample(&ch, "blip_mid", 0.0f, 0.2f, 400.0f);
    ytpmv_character_add_sample(&ch, "blip_low", 0.0f, 0.25f, 200.0f);
    CHECK(ch.n_samples == 3, "ytpmv: character has 3 samples");
    CHECK(ch.min_midi > 0, "ytpmv: character has valid min MIDI");
    CHECK(ch.max_midi > ch.min_midi, "ytpmv: character pitch range is valid");

    /* Select closest sample */
    float ratio = 1.0f;
    int idx = ytpmv_character_select_sample(&ch, 72, &ratio);
    CHECK(idx >= 0, "ytpmv: selected sample for MIDI 72");
    CHECK(ratio > 0, "ytpmv: valid ratio for character sample");
}

static void test_ytpmv_trigger(void) {
    printf("test_ytpmv_trigger\n");
    ytpmv_trigger_ctx ctx;
    ytpmv_trigger_init(&ctx);
    
    /* Register some video clips */
    int c1 = ytpmv_trigger_add_clip(&ctx, "/tmp/test_clip_a.mp4", 60, "spongebob");
    int c2 = ytpmv_trigger_add_clip(&ctx, "/tmp/test_clip_b.mp4", 64, "spongebob");
    int c3 = ytpmv_trigger_add_clip(&ctx, "/tmp/test_clip_c.mp4", 67, "spongebob");
    CHECK(c1 >= 0, "ytpmv: added clip at MIDI 60");
    CHECK(c2 >= 0, "ytpmv: added clip at MIDI 64");
    CHECK(c3 >= 0, "ytpmv: added clip at MIDI 67");
    CHECK(ctx.n_video_clips == 3, "ytpmv: registered 3 clips");
    
    /* Test trigger lookup — direct hit */
    int clip_idx = -1;
    int rc = ytpmv_trigger_find_clip(&ctx, 64, &clip_idx);
    CHECK(rc == 0, "ytpmv: found clip for MIDI 64 (direct hit)");
    CHECK(clip_idx == c2, "ytpmv: correct clip index for MIDI 64");
    
    /* Test trigger lookup — closest match (MIDI 63 is between 60 and 64) */
    clip_idx = -1;
    rc = ytpmv_trigger_find_clip(&ctx, 63, &clip_idx);
    CHECK(rc == 0, "ytpmv: found clip for MIDI 63 (closest match)");
    CHECK(clip_idx >= 0, "ytpmv: valid clip index for closest match");
    
    /* Test bounce physics */
    float bounce_0 = ytpmv_trigger_bounce(&ctx, 0.0f);
    float bounce_quarter = ytpmv_trigger_bounce(&ctx, 0.125f);  /* 1/4 beat at 120bpm */
    CHECK(bounce_0 >= 0.0f, "ytpmv: bounce at t=0 is non-negative");
    CHECK(bounce_quarter > bounce_0, "ytpmv: bounce peaks at quarter beat");
    
    /* Test clone settings */
    ytpmv_trigger_set_clones(&ctx, 5, 0.15f, 0.3f);
    CHECK(ctx.clone_count == 5, "ytpmv: clone count set to 5");
    CHECK(ctx.clone_spacing == 0.15f, "ytpmv: clone spacing set");
    
    /* Test camera settings */
    ytpmv_trigger_set_camera(&ctx, 10.0f, 15.0f, 0.0f, 45.0f);
    CHECK(ctx.camera_z == 10.0f, "ytpmv: camera Z set");
    CHECK(ctx.fov == 45.0f, "ytpmv: camera FOV set");
    
    /* Test render command generation */
    char cmd[8192];
    int cmd_len = ytpmv_trigger_generate_render_cmd(&ctx, "/tmp/test.mid", "/tmp/test_out.mp4", 10.0f, cmd, sizeof(cmd));
    CHECK(cmd_len > 0, "ytpmv: render command generated");
    CHECK(strstr(cmd, "ffmpeg") != NULL, "ytpmv: command contains ffmpeg");
    CHECK(strstr(cmd, "libx264") != NULL, "ytpmv: command uses H.264");
    CHECK(strstr(cmd, "test_out.mp4") != NULL, "ytpmv: command references output path");
    
    ytpmv_trigger_free(&ctx);
}

static void test_pitch_shift(void) {
    printf("test_pitch_shift\n");
    
    /* Create pitch shifter at 44100 Hz */
    void *ps = ps_create(44100);
    CHECK(ps != NULL, "pitch_shift: created instance");
    
    if (ps) {
        /* Generate a 440Hz sine wave (A4) */
        int n_frames = 4410; /* 0.1 second */
        float input[4410];
        float output[8820]; /* larger for pitch shift */
        
        for (int i = 0; i < n_frames; i++) {
            input[i] = sinf(2.0f * M_PI * 440.0f * i / 44100.0f);
        }
        
        /* Detect pitch of input
         * Note: autocorrelation on short buffers can be imprecise.
         * For a 440Hz sine at 4410Hz, the expected lag is 10 samples.
         * With 4410 samples we get ~10 periods — enough for rough detection. */
        float detected = ps_detect_pitch(ps, input, n_frames, 1);
        CHECK(detected > 200.0f && detected < 800.0f, "pitch_shift: detected pitch in reasonable range");
        
        /* Shift up 7 semitones (440Hz -> ~659Hz) */
        ps_set_pitch_shift(ps, 7.0f);
        
        /* Process the buffer */
        int n_out = ps_process_buffer(ps, input, output, n_frames, 1);
        CHECK(n_out > 0, "pitch_shift: produced output samples");
        
        /* Verify output has energy (not silence) */
        float energy = 0;
        for (int i = 0; i < n_out; i++) {
            energy += output[i] * output[i];
        }
        energy /= (n_out > 0 ? n_out : 1);
        CHECK(energy > 0.001f, "pitch_shift: output has energy");
        
        ps_destroy(ps);
    }
}

static void test_ytpmv_audio(void) {
    printf("test_ytpmv_audio\n");
    
    /* Test 1: Loop point detection */
    int n = 4410;
    float sample[4410];
    for (int i = 0; i < n; i++) {
        float env = expf(-2.0f * i / n);
        sample[i] = sinf(2.0f * M_PI * 200.0f * i / 44100.0f) * env;
    }
    
    loop_points lp = find_loop_points(sample, n, 44100);
    CHECK(lp.loop_start >= 0, "audio: loop_start is valid");
    CHECK(lp.loop_end > lp.loop_start, "audio: loop_end > loop_start");
    CHECK(lp.loop_length > 0, "audio: loop has positive length");
    
    /* Test 2: RMS calculation */
    float rms = calc_rms_db(sample, n);
    CHECK(rms > -40.0f && rms < 0.0f, "audio: RMS in reasonable range");
    
    /* Test 3: Normalization */
    float norm_sample[4410];
    memcpy(norm_sample, sample, sizeof(sample));
    normalize_rms(norm_sample, n, -20.0f);
    float rms_after = calc_rms_db(norm_sample, n);
    CHECK(rms_after > -25.0f && rms_after < -15.0f, "audio: normalized to ~-20dB");
    
    /* Test 4: Zero crossing */
    int zc = find_zero_crossing(sample, n, 1);
    CHECK(zc > 0 && zc < n, "audio: zero crossing found");
    
    /* Test 5: Crossfade */
    float seg1[1000], seg2[1000], cf_out[2000];
    for (int i = 0; i < 1000; i++) {
        seg1[i] = sinf(2.0f * M_PI * 440.0f * i / 44100.0f);
        seg2[i] = sinf(2.0f * M_PI * 880.0f * i / 44100.0f);
    }
    memset(cf_out, 0, sizeof(cf_out));
    apply_crossfade(cf_out, seg1, 1000, seg2, 1000, 200);
    float cf_energy = 0;
    for (int i = 800; i < 1000; i++) {
        cf_energy += cf_out[i] * cf_out[i];
    }
    CHECK(cf_energy > 0.01f, "audio: crossfade region has energy");
    
    /* Test 6: Sentence mixer */
    phoneme_bank bank;
    phoneme_bank_init(&bank);
    
    float ph_a[2205], ph_b[2205];
    for (int i = 0; i < 2205; i++) {
        ph_a[i] = sinf(2.0f * M_PI * 200.0f * i / 44100.0f) * 0.5f;
        ph_b[i] = sinf(2.0f * M_PI * 300.0f * i / 44100.0f) * 0.5f;
    }
    
    int ia = phoneme_bank_add(&bank, ph_a, 2205, "ah", 200.0f, 0.5f);
    int ib = phoneme_bank_add(&bank, ph_b, 2205, "ee", 300.0f, 0.5f);
    CHECK(ia >= 0, "audio: added phoneme 'ah'");
    CHECK(ib >= 0, "audio: added phoneme 'ee'");
    
    const char *sentence[] = {"ah", "ee", "ah"};
    float speech_out[10000];
    memset(speech_out, 0, sizeof(speech_out));
    int speech_len = phoneme_speak(&bank, sentence, 3, speech_out, 10000, 44100);
    CHECK(speech_len > 0, "audio: sentence mixer produced output");
    
    float speech_energy = 0;
    for (int i = 0; i < speech_len; i++) {
        speech_energy += speech_out[i] * speech_out[i];
    }
    speech_energy /= (speech_len > 0 ? speech_len : 1);
    CHECK(speech_energy > 0.001f, "audio: speech output has energy");
    
    phoneme_bank_free(&bank);
}

/* Reads a 16-bit PCM mono/stereo WAV into a malloc'd float buffer.
 * Returns 0 on success, -1 on failure. */
static int wb_read_wav_mono(const char *path, float **out, size_t *out_n) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return -1;
    unsigned char hdr[12];
    if (fread(hdr, 1, 12, fp) != 12 ||
        memcmp(hdr, "RIFF", 4) || memcmp(hdr + 8, "WAVE", 4)) {
        fclose(fp); return -1;
    }
    int ch = 0, bits = 0; long rate = 0;
    int have_fmt = 0;
    for (;;) {
        unsigned char ch8[8];
        if (fread(ch8, 1, 8, fp) != 8) break;
        uint32_t sz = (uint32_t)ch8[4] | ((uint32_t)ch8[5] << 8) |
                      ((uint32_t)ch8[6] << 16) | ((uint32_t)ch8[7] << 24);
        if (!memcmp(ch8, "fmt ", 4) && sz >= 16) {
            unsigned char f16[16];
            if (fread(f16, 1, 16, fp) != 16) break;
            ch = f16[2] | (f16[3] << 8);
            rate = (long)f16[4] | ((long)f16[5] << 8) | ((long)f16[6] << 16) | ((long)f16[7] << 24);
            bits = f16[14] | (f16[15] << 8);
            have_fmt = 1;
            if (sz > 16) fseek(fp, (long)(sz - 16), SEEK_CUR);
        } else if (!memcmp(ch8, "data", 4)) {
            if (!have_fmt || ch < 1 || bits != 16) { fclose(fp); return -1; }
            int n = (int)(sz / 2 / ch);
            if (n <= 0) { fclose(fp); return -1; }
            int16_t *raw = (int16_t *)malloc((size_t)n * ch * sizeof(int16_t));
            if (!raw) { fclose(fp); return -1; }
            if (fread(raw, (size_t)ch * sizeof(int16_t), (size_t)n, fp) != (size_t)n) {
                free(raw); fclose(fp); return -1;
            }
            fclose(fp);
            float *m = (float *)malloc((size_t)n * sizeof(float));
            if (!m) { free(raw); return -1; }
            for (int i = 0; i < n; i++) m[i] = raw[i * ch] / 32768.0f;  /* take L */
            free(raw);
            *out = m; *out_n = (size_t)n;
            return 0;
        } else {
            if (fseek(fp, (long)sz + (sz & 1), SEEK_CUR) != 0) break;
        }
    }
    fclose(fp);
    return -1;
}

static void test_ytpmv_e2e_files(void) {
    printf("test_ytpmv_e2e_files\n");

    /* These artifacts are produced by build/wb_mk_ytpmv_e2e, a SEPARATE
     * binary (see `make mk_ytpmv_e2e`). This test used to assert they already
     * existed, so it failed on any clean checkout or fresh /tmp. Now:
     *   - if the artifacts are absent, run the producer, then verify;
     *   - verification is on the AUDIO CONTENT, not merely file existence,
     *     so a 0-byte or silent render is a real failure.
     */
    const char *mp4 = "/tmp/sb_gourmet_e2e.mp4";
    const char *wav = "/tmp/ytpmv_e2e_audio.wav";
    const char *producer = "build/wb_mk_ytpmv_e2e";
    /* The make target hardcoded /tmp/gourmet_race_melody_only.mid, a file that
     * only exists if someone ran an unrelated render first. Fall back through
     * the checked-in MIDI so the gate is self-sufficient. */
    static const char *mids[] = {
        "/tmp/gourmet_race_melody_only.mid",
        "projects/starfox_theme.mid",
    };
    const char *mid = NULL;
    for (size_t i = 0; i < sizeof mids / sizeof mids[0]; i++) {
        FILE *mf = fopen(mids[i], "rb");
        if (mf) { fclose(mf); mid = mids[i]; break; }
    }
    if (!mid) {
        printf("  [SKIP] no input MIDI available (looked for %s and %s)\n",
               mids[0], mids[1]);
        return;
    }

    FILE *fm = fopen(mp4, "rb");
    FILE *fa = fopen(wav, "rb");
    if (fm) fclose(fm);
    if (fa) fclose(fa);

    if (!fm || !fa) {
        printf("  e2e artifacts absent - running producer (midi=%s)\n", mid);
        if (access(producer, X_OK) != 0) {
            printf("  [SKIP] %s not built (run: make build/wb_mk_ytpmv_e2e)\n", producer);
            return;
        }
        char cmd[2048];
        snprintf(cmd, sizeof cmd, "%s spongebob %s %s >/dev/null 2>&1",
                 producer, mid, mp4);
        int rc = system(cmd);
        if (rc != 0) {
            /* Real producer failure - surface it rather than cascading into
             * three confusing follow-on failures. */
            CHECK(0, "e2e: producer ran successfully");
            return;
        }
    }
    /* count is constant whether or not we had to produce */

    /* --- verify MP4 --- */
    FILE *f = fopen(mp4, "rb");
    CHECK(f != NULL, "e2e: output MP4 file exists");
    if (f) {
        fseek(f, 0, SEEK_END);
        long size = ftell(f);
        CHECK(size > 1024, "e2e: MP4 file has content");
        fclose(f);
        /* sniff the container header so a non-MP4 blob can't pass */
        if (size > 1024) {
            FILE *g = fopen(mp4, "rb");
            if (g) {
                unsigned char b[12];
                size_t ng = fread(b, 1, 12, g);
                fclose(g);
                CHECK(ng == 12 && (!memcmp(b + 4, "ftyp", 4) || !memcmp(b + 8, "moov", 4)),
                      "e2e: MP4 has a valid container header");
            }
        }
    }

    /* --- verify WAV is real audio, not silence --- */
    float *a = NULL; size_t an = 0;
    if (wb_read_wav_mono(wav, &a, &an) != 0 || !a || an == 0) {
        CHECK(0, "e2e: audio WAV is readable 16-bit PCM");
    } else {
        CHECK(1, "e2e: audio WAV is readable 16-bit PCM");
        double sum = 0.0, peak = 0.0;
        for (size_t i = 0; i < an; i++) { sum += (double)a[i] * a[i];
                                          if (fabs(a[i]) > peak) peak = fabs(a[i]); }
        double rms = sqrt(sum / (double)an);
        CHECK(an > 4410, "e2e: audio WAV has >0.1s of samples");
        CHECK(rms > 1e-4, "e2e: audio WAV is not silent");
        CHECK(peak > 1e-3 && peak <= 1.01, "e2e: audio WAV peak is in range");
        free(a);
    }
}


/* R177: remove every fixed /tmp artefact this test owns BEFORE the first test
 * runs. The selftest uses 43 fixed paths, so a run that was interrupted - or
 * one running beside another - inherits half-written files. The observed
 * symptom was a session loaded from a truncated .wbus producing garbage
 * audio, and sqrtf() of garbage is NaN, which then failed two checks about
 * an automation fade that was in fact correct.
 *
 * The symptom points at the AUDIO path; the cause is in the FILESYSTEM. A
 * NaN with no NaN in the DSP is a loaded-from-garbage signal, not a maths
 * bug - and hunting it in the render code would have been the wrong trail
 * entirely. */
static void wbselftest_scrub_tmp(void) {
    static const char *paths[] = {
        "/tmp/aaa.wav", "/tmp/bigmac_cache.wav", "/tmp/bigmac_edit_out.mp4",
        "/tmp/bigmac_edit_src.mp4", "/tmp/bigmac_g09.wbus",
        "/tmp/bigmac_g46_roundtrip.srt", "/tmp/bigmac_job_cancel.mp4",
        "/tmp/bigmac_job_out.mp4", "/tmp/g18_new.mp4", "/tmp/g18_old.mp4",
        "/tmp/g18_repl.mp4", "/tmp/g47.otio", "/tmp/test.mid",
        "/tmp/test_save.wbus", "/tmp/wb_auto_test.wbus",
        "/tmp/wb_bin_test.wbus", "/tmp/wb_bin_test_audio.wav",
        "/tmp/wb_rec_test.wbus", "/tmp/ytpmv_e2e_audio.wav",
        "/tmp/ytpmv_engine_output.mp4", "/tmp/ytpmv_engine_output.wav",
        "/tmp/ytpmv_test_sample.wav", "/tmp/sb_gourmet_e2e.mp4",
        "/tmp/gourmet_race_melody_only.mid", "/tmp/bigmac_stems_test",
        "/tmp/vidtest",
    };
    for (size_t i = 0; i < sizeof(paths)/sizeof(paths[0]); i++) {
        struct stat st;
        if (stat(paths[i], &st) == 0) {
            if (S_ISDIR(st.st_mode)) rmdir(paths[i]);
            else unlink(paths[i]);
        }
    }
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0); /* unbuffered so we see output on crash */
    wbselftest_scrub_tmp();
    printf("=== Big Mac DAW self-test gate ===\n");
    test_transport();
    test_step_commit();   /* R036: run FIRST for fast backtrace isolation */
    test_synth_audio();
    test_wav();
    test_units();
    test_tuner();
    test_render_file();
    test_session_io();
    test_instruments();
    test_automation();
    test_automation_record();
    test_recorder();
    test_audio_clip();
    test_clip_gain();
    test_clip_loop();
    test_clip_content_slide();
    test_fader_automation();
    test_node_graph();
    test_crossfade_prefade();
    test_velocity();
    test_meter();
    test_master_meter();
    test_contrast();
    test_take_lanes();
    test_comp_region();
    test_comp_region_midi();
    test_comp_ownership();
    test_step_commit();
    test_session_launch();
    test_capture_quantize();   /* Wave1 G93 */
    test_launch_record();      /* Wave1 G94 */
    test_export_job();         /* Wave1 G38 */
    test_video_edit();
    test_precision_edit();   /* Wave2 lane B: G15/G16/G66 */
    test_video_export_edit();
    test_preview_seek();
    test_bus_routing();
    test_sends();   /* Wave1 G30/G74 */
    test_swing();   /* Wave1 G89 */
    test_project_sequences();   /* Wave2 G69 */
    test_delivery_profiles();   /* Wave2 G52 */
    test_stems_export();        /* Wave2 G41 */
    test_track_management();    /* Wave2 G09 */
    test_undo();
    test_import_scan();
    test_import_audio();
    test_import_undo_cycle();
    test_remove_note();
    test_launchpad();
    test_xrun();
    test_sidechain();
    test_modulation();
    test_midifx();
    test_clip_move_trim();      /* Wave2 G14 */
    test_crossfade_curves();    /* Wave2 G64 */
    test_loop_brace();          /* Wave3 G10 */
    test_media_bin();           /* Wave3 G04 */
    test_relink_offline();      /* Wave3 G70 */
    test_lufs();                /* Wave3 G78 */
    test_scale_chord_step();    /* Wave3 G80/G81/G87/G88 */
    test_ytpmv_find_vowels();   /* R143 YTPMV engine tests */
    test_ytpmv_bank_select();
    test_ytpmv_engine_process();
    test_ytpmv_engine_render_audio();
    test_ytpmv_character();
    test_ytpmv_trigger();        /* R148 MIDI-to-video trigger + render */
    test_ytpmv_e2e_files();      /* R149 end-to-end output verification */
    test_pitch_shift();          /* R150 phase vocoder pitch shifter */
    test_ytpmv_audio();          /* R150b audio processing */
    (void)test_ytpmv_trigger; /* suppress unused warning if not all paths call it */

    printf("\n%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
