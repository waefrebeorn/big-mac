/* test_smf_per_track.c -- show per-track note timing from a MIDI file.
 * Uses wb_smf_load (merged) but also does its own per-track parse to verify.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "wbus/wbus_smf.h"

/* We need to re-parse per-track since wb_smf merges. Do a minimal parse. */
typedef struct {
    uint32_t start_tick, end_tick;
    uint8_t pitch, vel;
} raw_note;

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "Usage: %s <file.mid>\n", argv[0]); return 1; }

    /* Use wb_smf for the merged result */
    wb_smf *sm = wb_smf_load(argv[1]);
    if (!sm) { fprintf(stderr, "Cannot load\n"); return 1; }
    printf("Merged: %d notes, duration %.1fs\n\n", wb_smf_note_count(sm), wb_smf_duration(sm));
    wb_smf_free(sm);

    /* Now do our own per-track parse to check timing */
    FILE *f = fopen(argv[1], "rb");
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc(sz); fread(buf, 1, sz, f); fclose(f);

    uint16_t fmt, ntrks, div;
    memcpy(&fmt, buf+8, 2); memcpy(&ntrks, buf+10, 2); memcpy(&div, buf+12, 2);
    ntrks = (ntrks >> 8) | ((ntrks & 0xFF) << 8);
    div = (div >> 8) | ((div & 0xFF) << 8);
    int tpqn = div;

    /* Collect tempo map */
    uint32_t tempo_ticks[32], tempo_vals[32]; int ntempos = 0;
    /* Simple: just find all 0xFF 0x51 events */
    for (long i = 0; i < sz - 5; i++) {
        if (buf[i] == 0xFF && buf[i+1] == 0x51 && buf[i+2] == 3) {
            uint32_t us = ((uint32_t)buf[i+3]<<16)|((uint32_t)buf[i+4]<<8)|buf[i+5];
            tempo_vals[ntempos] = us;
            /* Count ticks up to this point — approximate */
            tempo_ticks[ntempos] = 0; /* we'll compute properly below */
            ntempos++;
        }
    }

    printf("Format: %d, Tracks: %d, TPQN: %d, Tempos found: %d\n\n", fmt, ntrks, tpqn, ntempos);

    size_t pos = 14;
    for (uint16_t tk = 0; tk < ntrks; tk++) {
        uint32_t chunk_id, chunk_len;
        memcpy(&chunk_id, buf+pos, 4); memcpy(&chunk_len, buf+pos+4, 4);
        chunk_len = (chunk_len>>24)|((chunk_len>>8)&0xFF00)|((chunk_len<<8)&0xFF0000)|(chunk_len<<24);
        pos += 8;
        size_t trk_end = pos + chunk_len;

        uint32_t abs_tick = 0;
        uint8_t run_status = 0;
        raw_note notes[4096]; int nnotes = 0;
        struct { uint32_t tick; uint8_t vel; int active; } on[128][16];
        memset(on, 0, sizeof(on));

        while (pos < trk_end) {
            uint32_t delta = 0;
            while (1) {
                uint8_t b = buf[pos++];
                delta = (delta << 7) | (b & 0x7F);
                if (!(b & 0x80)) break;
            }
            abs_tick += delta;
            if (pos >= trk_end) break;
            uint8_t st = buf[pos];
            if (!(st & 0x80)) {
                st = run_status;
                /* don't advance pos — data byte follows */
            } else {
                pos++;
                if (st < 0xF0) run_status = st;
            }
            if (st == 0xFF) {
                uint8_t type = buf[pos++];
                uint32_t mlen = 0;
                while (1) { uint8_t b = buf[pos++]; mlen = (mlen<<7)|(b&0x7F); if(!(b&0x80)) break; }
                pos += mlen; continue;
            }
            if ((st & 0xF0) == 0xF0) {
                uint32_t mlen = 0;
                while (1) { uint8_t b = buf[pos++]; mlen = (mlen<<7)|(b&0x7F); if(!(b&0x80)) break; }
                pos += mlen; continue;
            }
            uint8_t d1 = buf[pos++];
            uint8_t d2 = 0;
            if ((st & 0xF0) != 0xC0 && (st & 0xF0) != 0xD0) d2 = buf[pos++];
            if ((st & 0xF0) == 0x90 && d2 > 0) {
                int ch = st & 0xF;
                on[d1][ch].tick = abs_tick;
                on[d1][ch].vel = d2;
                on[d1][ch].active = 1;
            } else if ((st & 0xF0) == 0x80 || ((st & 0xF0) == 0x90 && d2 == 0)) {
                int ch = st & 0xF;
                if (on[d1][ch].active && nnotes < 4096) {
                    notes[nnotes].start_tick = on[d1][ch].tick;
                    notes[nnotes].end_tick = abs_tick;
                    notes[nnotes].pitch = d1;
                    notes[nnotes].vel = on[d1][ch].vel;
                    nnotes++;
                    on[d1][ch].active = 0;
                }
            }
        }

        if (nnotes > 0) {
            /* Find min/max ticks for this track */
            uint32_t min_tick = notes[0].start_tick, max_tick = notes[0].end_tick;
            int min_pitch = notes[0].pitch, max_pitch = notes[0].pitch;
            for (int i = 1; i < nnotes; i++) {
                if (notes[i].start_tick < min_tick) min_tick = notes[i].start_tick;
                if (notes[i].end_tick > max_tick) max_tick = notes[i].end_tick;
                if (notes[i].pitch < min_pitch) min_pitch = notes[i].pitch;
                if (notes[i].pitch > max_pitch) max_pitch = notes[i].pitch;
            }
            double sec_per_tick = 60.0 / (120.0 * tpqn);  /* 120 BPM default */
            printf("Track %u: %d notes, pitch %d-%d, ticks %u-%u (%.1fs-%.1fs)\n",
                   tk, nnotes, min_pitch, max_pitch, min_tick, max_tick,
                   min_tick * sec_per_tick, max_tick * sec_per_tick);

            /* Show first 5 and last 5 notes */
            int show = nnotes < 12 ? nnotes : 5;
            for (int i = 0; i < show; i++) {
                printf("  [%3d] MIDI %3d vel=%3d tick=%6u-%-6u (%.3fs-%.3fs)\n", i,
                       notes[i].pitch, notes[i].vel, notes[i].start_tick, notes[i].end_tick,
                       notes[i].start_tick*sec_per_tick, notes[i].end_tick*sec_per_tick);
            }
            if (nnotes > 12) {
                printf("  ...\n");
                for (int i = nnotes-3; i < nnotes; i++) {
                    printf("  [%3d] MIDI %3d vel=%3d tick=%6u-%-6u (%.3fs-%.3fs)\n", i,
                           notes[i].pitch, notes[i].vel, notes[i].start_tick, notes[i].end_tick,
                           notes[i].start_tick*sec_per_tick, notes[i].end_tick*sec_per_tick);
                }
            }
            printf("\n");
        }

        pos = trk_end;
    }

    free(buf);
    return 0;
}
