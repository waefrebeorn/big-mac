/*
 * wb_applet_host.c -- headless host for a Big Mac .WET applet.
 *
 * Loads the applet from disk through the Wua binding, lays it out, renders it
 * to the in-memory framebuffer, then drives the real pointer path: click Play,
 * assert the widget the script's handler rewrote; click Stop, assert again.
 *
 * This is the harness the applet ships with.  The wbus engine attaches here:
 * the host reads the transport widgets and calls wb_engine_* in place of the
 * printfs below, which is the seam the applet contract leaves open.
 *
 * Build (see Makefile target `applet`): WET framework + Wua + framebuffer.
 */
#include "wet.h"
#include "wet_internal.h"
#include "wet_wua.h"
#include "vbe_fb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass, g_fail;
#define CHECK(cond, msg) do { \
    if (cond) { g_pass++; printf("  ok   %s\n", msg); } \
    else      { g_fail++; printf("  FAIL %s\n", msg); } \
} while (0)

static char *read_whole(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[got] = '\0';
    return buf;
}

static int click(WetApp *app, const char *id)
{
    WetWidget *w = wet_app_find(app, id);
    if (!w) return 0;
    WetRect r = wet_widget_rect(w);
    if (r.w <= 0 || r.h <= 0) return 0;
    int cx = r.x + r.w / 2, cy = r.y + r.h / 2;
    wet_app_pointer(app, WET_EVENT_MOUSEDOWN, cx, cy, 1);
    wet_app_pointer(app, WET_EVENT_MOUSEUP, cx, cy, 1);
    return 1;
}

int main(int argc, char **argv)
{
    const char *path = (argc > 1) ? argv[1] : "applets/bigmac/bigmac.wet";
    char *src = read_whole(path);
    CHECK(src != NULL, "applet .wet readable from disk");
    if (!src) { printf("=== wb_applet_host: %d pass, %d fail ===\n", g_pass, g_fail); return 1; }

    const int W = 880, H = 560;
    vbe_fb_init(W, H);

    WetApp *app = wet_app_new(W, H);
    WetWua *wl = app ? wet_wua_new(app, NULL, 0) : NULL;
    CHECK(app != NULL && wl != NULL, "app and Wua binding created");
    if (!app || !wl) { free(src); return 1; }

    const char *err = wet_wua_run(wl, src, path);
    CHECK(err == NULL, err ? err : "applet script ran");
    CHECK(strcmp(wet_app_title(app), "Big Mac") == 0, "title from the applet");

    WetWidget *play = wet_app_find(app, "play");
    WetWidget *stop = wet_app_find(app, "stop");
    WetWidget *status = wet_app_find(app, "status");
    CHECK(play && stop && status, "play/stop/status widgets exist by id");

    wet_app_layout(app);
    wet_app_render(app);
    const WetTheme *t = wet_theme_get();
    CHECK(vbe_fb_at(W - 1, H - 1) == t->window, "window background painted");
    CHECK(vbe_fb_count(t->text) > 0, "text rasterised");

    if (play && status) {
        CHECK(click(app, "play"), "Play click delivered");
        CHECK(strcmp(wet_label_text(status), "Playing") == 0, "handler: status -> Playing");
        /* The engine seam: a real build calls wb_engine_play here. */
        printf("  host: transport command = play\n");
        wet_app_render(app);
        CHECK(vbe_fb_count(t->text) > 0, "new text rasterised after Play");
    }

    if (stop && status) {
        CHECK(click(app, "stop"), "Stop click delivered");
        CHECK(strcmp(wet_label_text(status), "Stopped") == 0, "handler: status -> Stopped");
        printf("  host: transport command = stop\n");
        wet_app_render(app);
    }

    wet_wua_free(wl);
    wet_app_free(app);
    vbe_fb_shutdown();
    free(src);
    printf("=== wb_applet_host: %d pass, %d fail ===\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}