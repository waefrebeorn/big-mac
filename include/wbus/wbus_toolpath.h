/* wbus_toolpath.h — resolve external tools and user directories at runtime.
 *
 * PITFALL 26: 86 hardcoded "/Users/<name>/..." paths across 27 files, the same
 * ffmpeg literal re-declared in five modules and in a public header. On any
 * other account every one of those features is dead, and the duplicates can
 * drift apart silently.
 *
 * Resolution order, first hit wins:
 *   1. $WB_<TOOL>            explicit override, e.g. WB_FFMPEG
 *   2. $TOOL                 generic override used by the test gates
 *   3. $HOME-relative paths  the location this project has always used
 *   4. common system paths   /usr/local/bin, /opt/homebrew/bin, /usr/bin
 *   5. bare name on PATH     resolved via execvp semantics by the caller
 *
 * A tool with a canonical name but no canonical location (whisper-cli, its
 * models) resolves to "" rather than a guess — callers must handle that.
 */

#ifndef WBUS_TOOLPATH_H
#define WBUS_TOOLPATH_H

#ifdef __cplusplus
extern "C" {
#endif

/* Resolve a tool by canonical name: "ffmpeg", "ffprobe", "whisper-cli",
 * "python3". Returns a pointer to a static per-name buffer, valid for the
 * life of the process. Never returns NULL; "" means "not found" and the
 * caller should treat that as a missing capability, not a path. */
const char *wb_tool_path(const char *name);

/* As above, but returns 0 when the tool cannot be found. */
int wb_tool_available(const char *name);

/* User-owned directories, all derived from $HOME at the point of use.
 * Each returns a pointer to a static buffer. */
const char *wb_home_dir(void);         /* $HOME */
const char *wb_media_dir(void);        /* $HOME/Movies */
const char *wb_music_dir(void);        /* $HOME/Music */
const char *wb_documents_dir(void);    /* $HOME/Documents */
const char *wb_desktop_dir(void);      /* $HOME/Desktop */

/* The project's asset/sample roots, overridable so a checkout or a relocated
 * library can be pointed at without recompiling. */
const char *wb_asset_dir(void);        /* $WB_YTPMV_ASSETS or $HOME/ytpmv_assets */
const char *wb_samples_audio_dir(void);/* $WB_YTPMV_SAMPLES_AUDIO or <assets>/samples_audio */
const char *wb_samples_video_dir(void);/* $WB_YTPMV_SAMPLES_VIDEO or <assets>/samples_video */
const char *wb_samples_oneshot_dir(void);

/* The standalone ytpmv-samples library (video/audio one-shots kept apart from
 * the asset depot). Override with $WB_YTPMV_SAMPLE_ROOT. */
const char *wb_samples_root(void);

/* whisper.cpp model file. Resolved from $WB_WHISPER_MODEL, then the usual
 * $HOME location; "" when absent. A model is DATA, not a tool, so it has no
 * PATH fallback — a wrong guess would silently transcribe garbage. */
const char *wb_whisper_model(const char *model_file);

/* The VST3 user scan directory. */
const char *wb_vst3_user_dir(void);    /* $HOME/Library/Audio/Plug-Ins/VST3 */

#ifdef __cplusplus
}
#endif

#endif /* WBUS_TOOLPATH_H */
