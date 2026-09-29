/* wbus_samplelib.c — index the YTPMV sample library by character and pitch.
 *
 * See wbus_samplelib.h for why this exists. The scan is a single readdir per
 * directory, done once and cached; the library is static during a render, and
 * a rescan is explicit.
 *
 * Filename grammar, as the files actually are on disk:
 *
 *   <series>_<title...>_<NNNN>[_midi<NN>].<ext>
 *     misc_spongebob_Bikini Bottom_Do not..._0000_midi52.mp4
 *     bart_bart_game_0000_midi35.ogg
 *     Band_Geeks_chunk_004_0001.ogg            (no pitch tag)
 *
 * A name is split at the LAST underscore-delimited all-digit field, which is
 * the chunk index. Anything after that, up to the extension, is the optional
 * pitch tag. That is deliberately not a full grammar: library filenames are
 * human-authored and inconsistent, so the parser takes what is reliably there
 * (a trailing index, an optional _midiNN) and keeps the rest verbatim as the
 * title and series rather than rejecting names it does not recognise.
 */

#include "wbus/wbus_samplelib.h"
#include "wbus/wbus_toolpath.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>

typedef struct {
    wb_slib_entry *e;
    int n, cap;
} slib_t;

static slib_t g_vid = { NULL, 0, 0 };
static slib_t g_aud = { NULL, 0, 0 };

static slib_t *for_kind(wb_slib_kind k) {
    return (k == WB_SLIB_AUDIO) ? &g_aud : &g_vid;
}

static void push(slib_t *s, const wb_slib_entry *e) {
    if (s->n >= WB_SLIB_MAX) return;
    if (s->n == s->cap) {
        int cap = s->cap ? s->cap * 2 : 256;
        if (cap > WB_SLIB_MAX) cap = WB_SLIB_MAX;
        wb_slib_entry *p = (wb_slib_entry *)realloc(s->e, (size_t)cap * sizeof *p);
        if (!p) return;
        s->e = p;
        s->cap = cap;
    }
    s->e[s->n++] = *e;
}

/* Split one basename into series / title / index / midi. */
static void parse_name(const char *name, char *ext, wb_slib_entry *out) {
    memset(out, 0, sizeof *out);
    out->index = -1;
    out->midi = 0;

    /* extension */
    const char *dot = strrchr(name, '.');
    size_t base_len = dot ? (size_t)(dot - name) : strlen(name);
    if (dot && dot[1]) snprintf(ext, 16, "%s", dot + 1);
    else ext[0] = '\0';

    /* work on a bounded copy; library names can be long */
    char buf[512];
    size_t n = base_len < sizeof(buf) - 1 ? base_len : sizeof(buf) - 1;
    memcpy(buf, name, n);
    buf[n] = '\0';

    /* Trailing pitch tag: "_midiNN" immediately before the extension. */
    char *m = strstr(buf, "_midi");
    if (m) {
        int v = atoi(m + 5);
        if (v > 0 && v < 128) {
            out->midi = v;
            *m = '\0';              /* the tag is not part of the title */
        }
    }

    /* Chunk index: the last all-digit underscore field. */
    char *last_us = NULL;
    for (char *p = buf; *p; p++) if (*p == '_') last_us = p;
    if (last_us && last_us[1] != '\0') {
        int all_digits = 1;
        for (char *q = last_us + 1; *q; q++) if (*q < '0' || *q > '9') { all_digits = 0; break; }
        if (all_digits) {
            out->index = atoi(last_us + 1);
            *last_us = '\0';
        }
    }

    /* Series is the leading run of short lowercase-ish tokens, the title is
     * the rest. Taking only the FIRST token is wrong on the real library:
     * `misc_spongebob_...` is 765 clips of one character, but first-token
     * parsing files all 888 `misc_*` clips under a single bucket named
     * "misc", which is not a character anyone can request. So consume tokens
     * while they look like a series qualifier (no spaces, short, not the
     * trailing index) and stop at the first human-readable title token.
     *
     * Matching stays a substring test, so "spongebob" finds
     * "misc_spongebob" and "rick" finds "rick_morty". */
    char *p = buf;
    size_t used = 0;
    for (int tok = 0; tok < 2; tok++) {
        char *us = strchr(p, '_');
        if (!us) break;
        *us = '\0';
        size_t len = strlen(p);
        if (len == 0 || len > 32) { *us = '_'; break; }
        if (used) out->series[used++] = '_';
        snprintf(out->series + used, sizeof out->series - used, "%s", p);
        used += len;
        p = us + 1;
    }
    if (!used) snprintf(out->series, sizeof out->series, "%s", buf);
    snprintf(out->title, sizeof out->title, "%s", p);
}

static int scan_dir(wb_slib_kind kind, const char *dir, const char *ext_want) {
    DIR *d = opendir(dir);
    if (!d) return -1;
    slib_t *s = for_kind(kind);
    int added = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char ext[16];
        wb_slib_entry e;
        parse_name(de->d_name, ext, &e);
        if (ext_want && strcasecmp(ext, ext_want) != 0) continue;
        if (!e.series[0]) continue;
        snprintf(e.path, sizeof e.path, "%s/%s", dir, de->d_name);
        /* Only keep what is actually a file: the tree also holds .md indexes. */
        struct stat st;
        if (stat(e.path, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        push(s, &e);
        added++;
    }
    closedir(d);
    return added;
}

int wb_slib_scan(wb_slib_kind kind) {
    slib_t *s = for_kind(kind);
    if (s->e) return s->n;                 /* already scanned */

    const char *dir = (kind == WB_SLIB_AUDIO) ? wb_samples_audio_dir()
                                              : wb_samples_video_dir();
    int n = scan_dir(kind, dir, (kind == WB_SLIB_AUDIO) ? "ogg" : "mp4");
    if (n < 0) return -1;
    return s->n;
}

void wb_slib_rescan(void) {
    free(g_vid.e); g_vid.e = NULL; g_vid.n = g_vid.cap = 0;
    free(g_aud.e); g_aud.e = NULL; g_aud.n = g_aud.cap = 0;
}

int wb_slib_count(wb_slib_kind kind) {
    slib_t *s = for_kind(kind);
    if (!s->e && wb_slib_scan(kind) < 0) return 0;
    return s->n;
}

const wb_slib_entry *wb_slib_at(wb_slib_kind kind, int i) {
    slib_t *s = for_kind(kind);
    if (!s->e && wb_slib_scan(kind) < 0) return NULL;
    if (i < 0 || i >= s->n) return NULL;
    return &s->e[i];
}

/* Case-insensitive substring match, so "spongebob" finds "misc_spongebob". */
static int series_matches(const char *series, const char *want) {
    if (!want || !want[0]) return 1;
    return strcasestr(series, want) != NULL;
}

int wb_slib_count_for(wb_slib_kind kind, const char *character, int midi_note) {
    slib_t *s = for_kind(kind);
    if (!s->e && wb_slib_scan(kind) < 0) return 0;
    int n = 0;
    for (int i = 0; i < s->n; i++) {
        if (!series_matches(s->e[i].series, character)) continue;
        if (midi_note > 0 && s->e[i].midi != midi_note) continue;
        n++;
    }
    return n;
}

const wb_slib_entry *wb_slib_find(wb_slib_kind kind, const char *character,
                                  int midi_note, int nth) {
    slib_t *s = for_kind(kind);
    if (!s->e && wb_slib_scan(kind) < 0) return NULL;
    if (nth < 0) nth = 0;

    /* Pass 1 honours the requested pitch. */
    if (midi_note > 0) {
        int seen = 0;
        for (int i = 0; i < s->n; i++) {
            if (!series_matches(s->e[i].series, character)) continue;
            if (s->e[i].midi != midi_note) continue;
            if (seen == nth) return &s->e[i];
            seen++;
        }
    }
    /* Pass 2 falls back to any clip of that character. A render must not drop
     * a frame because the library happens to lack that exact pitch. */
    {
        int seen = 0;
        for (int i = 0; i < s->n; i++) {
            if (!series_matches(s->e[i].series, character)) continue;
            if (seen == nth) return &s->e[i];
            seen++;
        }
    }
    return NULL;
}

int wb_slib_series(wb_slib_kind kind, char *out, int max, size_t stride) {
    slib_t *s = for_kind(kind);
    if (!s->e && wb_slib_scan(kind) < 0) return 0;
    int n = 0;
    for (int i = 0; i < s->n && n < max; i++) {
        int dup = 0;
        for (int k = 0; k < n; k++)
            if (strcmp(out + (size_t)k * stride, s->e[i].series) == 0) { dup = 1; break; }
        if (dup) continue;
        snprintf(out + (size_t)n * stride, stride, "%s", s->e[i].series);
        n++;
    }
    return n;
}
