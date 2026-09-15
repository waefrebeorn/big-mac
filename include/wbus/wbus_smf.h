/* wbus_smf.h — R074 hop 115 (G-SF061): Standard MIDI File loader.
 * Parses type-0/1 .mid into wb_note arrays (seconds). Pure C11.
 */
#ifndef WUBUS_SMF_H
#define WUBUS_SMF_H

#include <stdint.h>
#include <stddef.h>
#include "wbus.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct wb_smf wb_smf;

/* Maximum tracks and notes per track */
#define SMF_MAX_TRACKS 32
#define SMF_MAX_NOTES  4096

/* Load and parse a .mid file. Returns NULL on any error. */
wb_smf *wb_smf_load(const char *path);

/* === Merged access (backward compatible) === */
/* Total note count across all tracks */
int      wb_smf_note_count(const wb_smf *s);
/* All notes merged, sorted by start time */
const wb_note *wb_smf_notes(const wb_smf *s);
/* Duration of longest note (seconds) */
double   wb_smf_duration(const wb_smf *s);
/* Tempo from the first set-tempo meta event (default 120). */
double   wb_smf_bpm(const wb_smf *s);
/* Ticks per quarter note. */
int      wb_smf_tpqn(const wb_smf *s);

/* === Per-track access (R158: track-based workflow) === */
/* Number of MIDI tracks in the file */
int      wb_smf_track_count(const wb_smf *s);
/* Note count for a specific track (0-based, track 0 = tempo map, usually empty) */
int      wb_smf_track_note_count(const wb_smf *s, int track);
/* Notes for a specific track, sorted by start time */
const wb_note *wb_smf_track_notes(const wb_smf *s, int track);

void     wb_smf_free(wb_smf *s);

/* G-SF076: write notes as a type-0 .mid file. Returns 0 on success. */
int      wb_smf_save(const char *path, const struct wb_note *notes,
                     int nnotes, double bpm, int tpqn);

#ifdef __cplusplus
}
#endif

#endif /* WUBUS_SMF_H */
