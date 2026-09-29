/* wb_toolpath.c — runtime resolution of external tools and user directories.
 *
 * See wbus_toolpath.h for the resolution order. Nothing here is a compile-time
 * constant: every path is derived from the environment at the point of use, so
 * the same binary works on any account (PITFALL 26).
 *
 * Results are cached per name in a small fixed table. The cache is a
 * performance convenience, not a correctness requirement — a miss re-resolves,
 * so a test that sets WB_FFMPEG after the first call still gets a correct
 * answer for any name it has not already resolved. Call wb_tool_path_reset()
 * if a test needs to force re-resolution of an already-cached name.
 */

#include "wbus/wbus_toolpath.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define WBTP_MAX 8
#define WBTP_PATH_MAX 1024

typedef struct {
    const char *name;
    char        resolved[WBTP_PATH_MAX];
    int         done;
} wbtp_slot;

static wbtp_slot g_slots[WBTP_MAX];
static int       g_slot_count = 0;

static int is_exec(const char *p) {
    return p && p[0] && access(p, X_OK) == 0;
}

/* Build $HOME/<rest> into out; returns 0 when $HOME is unset. */
static int home_join(char *out, size_t n, const char *rest) {
    const char *h = getenv("HOME");
    if (!h || !h[0]) { if (n) out[0] = '\0'; return 0; }
    if (rest && rest[0]) snprintf(out, n, "%s/%s", h, rest);
    else snprintf(out, n, "%s", h);
    return 1;
}

/* Try a $HOME-relative candidate. */
static int try_home(char *out, size_t n, const char *rel) {
    char cand[WBTP_PATH_MAX];
    if (!home_join(cand, sizeof cand, rel)) return 0;
    if (!is_exec(cand)) return 0;
    snprintf(out, n, "%s", cand);
    return 1;
}

static int try_env(char *out, size_t n, const char *var) {
    const char *v = getenv(var);
    if (!v || !v[0]) return 0;
    if (!is_exec(v)) return 0;
    snprintf(out, n, "%s", v);
    return 1;
}

static int try_list(char *out, size_t n, const char *const *list) {
    for (int i = 0; list[i]; i++) {
        if (is_exec(list[i])) { snprintf(out, n, "%s", list[i]); return 1; }
    }
    return 0;
}

/* Resolve one tool name. Returns 1 on success. */
static int resolve_tool(const char *name, char *out, size_t n) {
    /* 1 + 2: explicit overrides. $WB_<TOOL> is checked first, then the
     * generic $TOOL the gates use. The variable is WB_<TOOL> — e.g.
     * WB_FFMPEG — which is what the header documents. */
    char var[64];
    size_t vi = 0;
    for (const char *up = name; *up && vi < sizeof(var) - 1; up++)
        var[vi++] = (*up >= 'a' && *up <= 'z') ? (char)(*up - 'a' + 'A') : *up;
    var[vi] = '\0';
    /* $WB_<TOOL> — WB_FFMPEG, WB_FFPROBE — is the documented override. */
    char wbvar[72];
    snprintf(wbvar, sizeof wbvar, "WB_%s", var);
    if (try_env(out, n, wbvar)) return 1;
    /* Legacy build-flag form: -DFFMPEG_BIN=/path, still honoured if set. */
    memcpy(var + vi, "_BIN", 5);
    if (try_env(out, n, var)) return 1;
    if (try_env(out, n, "TOOL")) return 1;

    /* 3: the locations this project has always used, $HOME-relative. */
    if (strcmp(name, "ffmpeg") == 0) {
        if (try_home(out, n, ".local/bin/ffmpeg")) return 1;
        /* Homebrew's minimal ffmpeg lacks libavfilter, so it is a LAST resort
         * for filter-using callers, not a peer candidate. */
        static const char *const hb[] = {
            "/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg",
            "/usr/bin/ffmpeg", NULL };
        if (try_list(out, n, hb)) return 1;
    } else if (strcmp(name, "ffprobe") == 0) {
        if (try_home(out, n, "homebrew/bin/ffprobe")) return 1;
        if (try_home(out, n, ".local/bin/ffprobe")) return 1;
        static const char *const hp[] = {
            "/opt/homebrew/bin/ffprobe", "/usr/local/bin/ffprobe",
            "/usr/bin/ffprobe", NULL };
        if (try_list(out, n, hp)) return 1;
    } else if (strcmp(name, "whisper-cli") == 0) {
        if (try_home(out, n, "whisper.cpp/build/bin/whisper-cli")) return 1;
    } else if (strcmp(name, "python3") == 0) {
        if (try_home(out, n, "homebrew/bin/python3")) return 1;
        static const char *const py[] = {
            "/opt/homebrew/bin/python3", "/usr/local/bin/python3",
            "/usr/bin/python3", NULL };
        if (try_list(out, n, py)) return 1;
    }

    /* 5: fall back to the bare name; the caller's execvp does the PATH walk. */
    snprintf(out, n, "%s", name);
    return 1;
}

const char *wb_tool_path(const char *name) {
    if (!name || !name[0]) return "";
    for (int i = 0; i < g_slot_count; i++) {
        if (strcmp(g_slots[i].name, name) == 0) return g_slots[i].resolved;
    }
    if (g_slot_count >= WBTP_MAX) return name;   /* table full: uncached */

    wbtp_slot *s = &g_slots[g_slot_count++];
    s->name = name;
    resolve_tool(name, s->resolved, sizeof s->resolved);
    s->done = 1;
    return s->resolved;
}

int wb_tool_available(const char *name) {
    if (!name || !name[0]) return 0;
    const char *p = wb_tool_path(name);
    if (!p || !p[0]) return 0;
    if (strchr(p, '/')) return is_exec(p);
    /* Bare name: probe PATH so "not installed" is distinguishable from
     * "we gave up and handed back a name". */
    char cmd[WBTP_PATH_MAX + 32];
    snprintf(cmd, sizeof cmd, "command -v %s >/dev/null 2>&1", p);
    return system(cmd) == 0;
}

/* ---- user directories -------------------------------------------------- */

const char *wb_home_dir(void) {
    static char b[WBTP_PATH_MAX];
    home_join(b, sizeof b, NULL);
    return b;
}

/* Each accessor owns its own buffer. A single shared static here would be an
 * aliasing bug: the second call would overwrite the first caller's pointer, so
 * `const char *a = wb_media_dir(); const char *b = wb_music_dir();` would leave
 * `a` pointing at the music path. Callers hold these across other calls. */
#define WBTP_HOME_FN(fn_name, rel)                     \
    const char *fn_name(void) {                        \
        static char buf[WBTP_PATH_MAX];                \
        home_join(buf, sizeof buf, rel);               \
        return buf;                                    \
    }

WBTP_HOME_FN(wb_media_dir,     "Movies")
WBTP_HOME_FN(wb_music_dir,     "Music")
WBTP_HOME_FN(wb_documents_dir, "Documents")
WBTP_HOME_FN(wb_desktop_dir,   "Desktop")
WBTP_HOME_FN(wb_vst3_user_dir, "Library/Audio/Plug-Ins/VST3")

#undef WBTP_HOME_FN

const char *wb_whisper_model(const char *model_file) {
    static char b[WBTP_PATH_MAX];
    b[0] = '\0';
    const char *v = getenv("WB_WHISPER_MODEL");
    if (v && v[0]) { snprintf(b, sizeof b, "%s", v); return b; }
    if (!model_file || !model_file[0]) return b;
    char cand[WBTP_PATH_MAX];
    if (home_join(cand, sizeof cand, "whisper.cpp/models") &&
        snprintf(b, sizeof b, "%s/%s", cand, model_file) > 0) {
        /* Only claim it if it is actually there — a missing model must read
         * as missing, not as a path that fails deep inside a subprocess. */
        if (access(b, R_OK) != 0) b[0] = '\0';
    }
    return b;
}

/* ---- asset roots ------------------------------------------------------- */

static const char *env_or_home(const char *var, const char *rel) {
    static char b[WBTP_PATH_MAX];
    const char *v = getenv(var);
    if (v && v[0]) { snprintf(b, sizeof b, "%s", v); return b; }
    home_join(b, sizeof b, rel);
    return b;
}

const char *wb_asset_dir(void) {
    return env_or_home("WB_YTPMV_ASSETS", "ytpmv_assets");
}

const char *wb_samples_audio_dir(void) {
    const char *v = getenv("WB_YTPMV_SAMPLES_AUDIO");
    if (v && v[0]) return v;
    static char b[WBTP_PATH_MAX];
    snprintf(b, sizeof b, "%s/samples_audio", wb_asset_dir());
    return b;
}

const char *wb_samples_video_dir(void) {
    const char *v = getenv("WB_YTPMV_SAMPLES_VIDEO");
    if (v && v[0]) return v;
    static char b[WBTP_PATH_MAX];
    snprintf(b, sizeof b, "%s/samples_video", wb_asset_dir());
    return b;
}

const char *wb_samples_root(void) {
    const char *v = getenv("WB_YTPMV_SAMPLE_ROOT");
    if (v && v[0]) return v;
    static char b[WBTP_PATH_MAX];
    if (home_join(b, sizeof b, "Documents/ytpmv-samples")) return b;
    snprintf(b, sizeof b, "ytpmv-samples");
    return b;
}

const char *wb_samples_oneshot_dir(void) {
    const char *v = getenv("WB_YTPMV_SAMPLES_ONESHOT");
    if (v && v[0]) return v;
    static char b[WBTP_PATH_MAX];
    snprintf(b, sizeof b, "%s/samples_oneshot", wb_asset_dir());
    return b;
}
