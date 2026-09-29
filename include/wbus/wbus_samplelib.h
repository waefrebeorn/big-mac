/* wbus_samplelib.h — index the YTPMV sample library by character and pitch.
 *
 * The renderers used to carry a four-entry table of filenames in C
 * (brian_09s.mov, monkey_woo_1s.mov, ted_pizza_61s.mov,
 * bottle_explosion_53s.mp4), so the library's contents were compiled in:
 * adding a sample meant editing and rebuilding a renderer.
 *
 * The library on disk is far larger — 937 video clips and 20,028 audio
 * samples — and its filenames already encode what a renderer needs:
 *
 *     <series>_<title>_<NNNN>[_midi<NN>].<ext>
 *
 * so `_midi52` is a clip whose content sits at MIDI note 52. This module
 * scans the directories once and answers "give me a clip for character X at
 * pitch Y" without the caller knowing any filename.
 */

#ifndef WBUS_SAMPLELIB_H
#define WBUS_SAMPLELIB_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WB_SLIB_MAX      8192   /* entries retained after the scan */
#define WB_SLIB_PATH_MAX 1024

typedef enum {
    WB_SLIB_VIDEO = 0,
    WB_SLIB_AUDIO = 1,
    WB_SLIB_KIND_COUNT
} wb_slib_kind;

typedef struct {
    char  series[64];    /* "misc_spongebob", "bart", ... */
    char  title[256];    /* the middle of the filename */
    char  path[WB_SLIB_PATH_MAX];
    int   index;         /* the NNNN chunk number, -1 when absent */
    int   midi;          /* 0 when the filename carries no _midiNN tag */
} wb_slib_entry;

/* Scan the library. Safe to call repeatedly; a second call is a no-op unless
 * wb_slib_rescan() is used. Returns the number of entries indexed, or -1 on
 * failure. kind selects the video or audio tree. */
int  wb_slib_scan(wb_slib_kind kind);

/* Force a rescan (after the library changes on disk). */
void wb_slib_rescan(void);

/* Entries indexed by the last scan. */
int  wb_slib_count(wb_slib_kind kind);

/* Read-only access to the index. Returns NULL when out of range. */
const wb_slib_entry *wb_slib_at(wb_slib_kind kind, int i);

/* Resolve a clip for a character, optionally at a specific MIDI note.
 *
 * `character` matches the series prefix case-insensitively and by substring,
 * so "spongebob" finds "misc_spongebob_*" and "brian" finds nothing (brian
 * lives in the separate samples root, not the asset depot).
 *
 * `midi_note` of 0 means "any". When a note is given, only clips whose
 * filename carries that exact tag match; if none do, the call falls back to
 * any clip of that character rather than returning nothing, because a
 * slightly-wrong pitch beats a blank frame.
 *
 * `nth` selects among the matches: 0 is the first, and successive calls with
 * increasing nth walk the character. Returns NULL only when the character has
 * no clips at all. The returned pointer stays valid until wb_slib_rescan(). */
const wb_slib_entry *wb_slib_find(wb_slib_kind kind, const char *character,
                                  int midi_note, int nth);

/* Count clips for a character, optionally restricted to one pitch. Lets a
 * caller report "character has 3 clips at note 52" instead of silently
 * getting one. */
int wb_slib_count_for(wb_slib_kind kind, const char *character, int midi_note);

/* Distinct series names present, for building a UI or a random picker.
 * Writes at most `max` names into `out` (each WB_SLIB_PATH_MAX bytes) and
 * returns how many were written. */
int wb_slib_series(wb_slib_kind kind, char *out, int max, size_t stride);

#ifdef __cplusplus
}
#endif

#endif /* WBUS_SAMPLELIB_H */
