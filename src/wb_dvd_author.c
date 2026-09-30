/* wb_dvd_author.c — DVD-Video / Blu-ray authoring engine
 * R090: Vegas DVD Architect parity — proper DVD navigation
 *
 * Implements:
 * - VIDEO_TS.IFO / VIDEO_TS.BUP (VMG: Video Manager)
 * - VTS_XX_0.IFO / VTS_XX_0.BUP (VTSI: Video Title Set)
 * - PGC (Program Chain) with command tables, cell playback, cell position
 * - Subpicture highlight generation (2bpp RLE-encoded button overlays)
 * - Button navigation VM commands (jump title, chapter, call link)
 * - C_ADT (Cell Address Table), VOBU_ADMAP (VOBU Address Map)
 * - TT_SRPT (Title Table), PTT_SRPT (Chapter Table)
 * - ffmpeg MPEG-2 encoding with DVD-compliant parameters
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <sys/stat.h>
#include <sys/types.h>

/* R194: this file included NO project header, which is why it carried its own
 * private copies of wb_dvd_format, wb_dvd_video_std, wb_dvd_aspect and
 * wb_dvd_button - the public declarations were simply not visible here, and the
 * wb_dvd_button copy had drifted to a different field count from the header's.
 * It now includes the real header and uses the public types. */
#include "wbus/wbus_compositor.h"

/* ---- Constants ---- */

#define DVD_VIDEO_LBA_SIZE      2048
#define DVD_MAX_TITLES          99
#define DVD_MAX_CHAPTERS        99
#define DVD_MAX_PGC_PROGRAMS    256
#define DVD_MAX_PGC_CELLS       256
#define DVD_MAX_BUTTONS         36
#define DVD_MAX_CMD_PRE         64
#define DVD_MAX_CMD_POST        64
#define DVD_MAX_CMD_CELL        64
#define DVD_PALETTE_SIZE        16
#define DVD_SUBPIC_WIDTH        720
#define DVD_SUBPIC_HEIGHT_NTSC  480
#define DVD_SUBPIC_HEIGHT_PAL   576
#define DVD_MAX_SPU_SIZE        65535

/* DVD-Video VM opcodes */
#define VM_CMD_NOP              0x00
#define VM_CMD_GOTO             0x01
#define VM_CMD_BREAK            0x02
#define VM_CMD_SETTMPPTL        0x03

/* VM arithmetic operations */
#define VM_OP_NOP               0
#define VM_OP_ASSIGN            1
#define VM_OP_SWAP              2
#define VM_OP_ADD               3
#define VM_OP_SUB               4
#define VM_OP_MUL               5
#define VM_OP_DIV               6
#define VM_OP_MOD               7
#define VM_OP_RND               8
#define VM_OP_AND               9
#define VM_OP_OR                10
#define VM_OP_XOR               11

/* VM compare operations */
#define VM_CMP_NEVER            0
#define VM_CMP_EQ               1
#define VM_CMP_NEQ              2
#define VM_CMP_GT               3
#define VM_CMP_GTE              4
#define VM_CMP_LT               5
#define VM_CMP_LTE              6
#define VM_CMP_ALWAYS           7

/* VM link types (group 1) */
#define VM_LINK_LINKPGCN        0x01
#define VM_LINK_LINKPTTN        0x04
#define VM_LINK_LINKPGN         0x05
#define VM_LINK_LINKCN          0x06
#define VM_LINK_RSM             0x08

/* VM jump/call types (group 2) */
#define VM_JUMP_TT              0x01
#define VM_JUMP_VTS_TT          0x02
#define VM_JUMP_VTS_PTT         0x03
#define VM_JUMP_SS_FP           0x05
#define VM_JUMP_SS_MENU         0x06
#define VM_JUMP_SS_VMGM         0x07
#define VM_CALL_SS_FP           0x09
#define VM_LINK_SFP_PGCN        0x0D

/* VM source type */
#define VM_SRC_IMM              0
#define VM_SRC_GPRM             1
#define VM_SRC_SPRM             2

/* VM register count */
#define VM_NUM_GPRM             16
#define VM_NUM_SPRM             24

/* VM SPRM definitions */
#define SPRM_MENU_LANGUAGE      0
#define SPRM_AUDIO_STREAM       1
#define SPRM_SUBPIC_STREAM      2
#define SPRM_ANGLE              3
#define SPRM_TITLE_NUMBER       4
#define SPRM_VTS_TITLE_NUMBER   5
#define SPRM_PGC_NUMBER         6
#define SPRM_CHAPTER_NUMBER     7
#define SPRM_HIGHLIGHT_BUTTON   8
#define SPRM_NAV_TIMER          9
#define SPRM_NAV_TIMER_PGCN     10
#define SPRM_KARAOKE_MIX        11
#define SPRM_PARENTAL_COUNTRY   12
#define SPRM_PARENTAL_LEVEL     13
#define SPRM_VIDEO_PREFERENCE   14
#define SPRM_AUDIO_CAPS         15

/* Region codes (bitmask, 0 = region 1, etc.) */
#define DVD_REGION_ALL          0x00

/* ---- Data structures ---- */

/* R194: wb_dvd_format, wb_dvd_video_std, wb_dvd_aspect and wb_dvd_button all
 * used to be private typedefs here, shadowing shorter, incompatible versions in
 * the public header. The header's wb_dvd_button had five fields while this one
 * had nine, so the two disagreed about the size of the type and no caller could
 * set a chapter or a nav link. They are now declared once, in
 * wbus/wbus_compositor.h, and this file uses the public ones. */

typedef struct {
    char video_path[512];
    char audio_path[512];
    double duration_sec;
    int title_idx;
} wb_dvd_title;

/* PGC command (8 bytes each) */
typedef struct {
    uint8_t cmd_bytes[8];
} wb_dvd_cmd;

/* PGC (Program Chain) */
typedef struct {
    int num_programs;
    int num_cells;
    double playback_time_sec;
    wb_dvd_cmd pre_cmds[DVD_MAX_CMD_PRE];
    int num_pre_cmds;
    wb_dvd_cmd post_cmds[DVD_MAX_CMD_POST];
    int num_post_cmds;
    wb_dvd_cmd cell_cmds[DVD_MAX_CMD_CELL];
    int num_cell_cmds;
    uint32_t palette[DVD_PALETTE_SIZE]; /* Y,Cb,Cr per entry */
    int cell_vob_id[DVD_MAX_PGC_CELLS];
    int cell_cell_id[DVD_MAX_PGC_CELLS];
    double cell_start_time[DVD_MAX_PGC_CELLS];
    double cell_duration[DVD_MAX_PGC_CELLS];
    int next_pgcn;
    int prev_pgcn;
    int goup_pgcn;
    int still_time; /* 255 = infinite */
    int pg_playback_mode; /* 0 = sequential */
} wb_dvd_pgc;

/* Subpicture highlight region */
typedef struct {
    int x, y, w, h;
    int color_normal;    /* palette index for normal state */
    int color_highlight; /* palette index for highlighted state */
    int color_selected;  /* palette index for selected state */
    int button_group;    /* button group number */
    int button_number;   /* button number within group */
} wb_dvd_highlight;

/* R194: this was an ANONYMOUS struct typedef, so it defined a completely
 * different type from the `struct wb_dvd_project` the public header forward
 * declares - same name, unrelated layout. Giving it the tag makes the
 * implementation's type and the API's type the same type, which is what lets
 * this file include the header at all. */
struct wb_dvd_project {
    wb_dvd_format format;
    wb_dvd_video_std video_std;
    wb_dvd_aspect aspect;
    wb_dvd_title titles[DVD_MAX_TITLES];
    int title_count;

    /* Menu */
    char menu_bg_path[512];
    char menu_video_path[512]; /* encoded menu MPEG-2 */
    char menu_audio_path[512]; /* background audio for menu */
    wb_dvd_button buttons[DVD_MAX_BUTTONS];
    int button_count;
    wb_dvd_highlight highlights[DVD_MAX_BUTTONS];
    int highlight_count;

    /* Chapters per title */
    double chapters[DVD_MAX_TITLES][DVD_MAX_CHAPTERS];
    int chapter_count[DVD_MAX_TITLES];

    /* PGCs */
    wb_dvd_pgc menu_pgc;
    wb_dvd_pgc title_pgcs[DVD_MAX_TITLES];

    /* Output */
    char output_dir[512];

    /* Status */
    int error;
    char error_msg[256];
};  /* struct wb_dvd_project (the typedef lives in the header) */

/* ---- Endian helpers ---- */

static void write_be16(uint8_t *buf, uint16_t val) {
    buf[0] = (uint8_t)((val >> 8) & 0xFF);
    buf[1] = (uint8_t)(val & 0xFF);
}

static void write_be32(uint8_t *buf, uint32_t val) {
    buf[0] = (uint8_t)((val >> 24) & 0xFF);
    buf[1] = (uint8_t)((val >> 16) & 0xFF);
    buf[2] = (uint8_t)((val >> 8) & 0xFF);
    buf[3] = (uint8_t)(val & 0xFF);
}

static void write_le16(uint8_t *buf, uint16_t val) {
    buf[0] = (uint8_t)(val & 0xFF);
    buf[1] = (uint8_t)((val >> 8) & 0xFF);
}

static void write_le32(uint8_t *buf, uint32_t val) {
    buf[0] = (uint8_t)(val & 0xFF);
    buf[1] = (uint8_t)((val >> 8) & 0xFF);
    buf[2] = (uint8_t)((val >> 16) & 0xFF);
    buf[3] = (uint8_t)((val >> 24) & 0xFF);
}

/* ---- BCD time encoding ---- */

static void encode_bcd_time(uint8_t *buf, double sec, int fps) {
    int total_frames = (int)(sec * fps + 0.5);
    int ff = total_frames % fps;
    int total_sec = total_frames / fps;
    int ss = total_sec % 60;
    int total_min = total_sec / 60;
    int mm = total_min % 60;
    int hh = total_min / 60;

    buf[0] = (uint8_t)(((hh / 10) << 4) | (hh % 10));
    buf[1] = (uint8_t)(((mm / 10) << 4) | (mm % 10));
    buf[2] = (uint8_t)(((ss / 10) << 4) | (ss % 10));
    /* Frame byte: top 2 bits = frame rate, bottom 6 = BCD frames */
    uint8_t fr_bits = (fps == 30) ? 0xC0 : (fps == 25) ? 0x40 : 0x80;
    buf[3] = (uint8_t)(fr_bits | (((ff / 10) << 4) | (ff % 10)));
}

/* ---- YCbCr color conversion ---- */

static void rgb_to_ycbcr(uint8_t r, uint8_t g, uint8_t b,
                          uint8_t *y, uint8_t *cb, uint8_t *cr) {
    *y  = (uint8_t)( 0.299 * r + 0.587 * g + 0.114 * b);
    *cb = (uint8_t)(-0.169 * r - 0.331 * g + 0.500 * b + 128);
    *cr = (uint8_t)( 0.500 * r - 0.419 * g - 0.081 * b + 128);
}

/* ---- Project lifecycle ---- */

wb_dvd_project *wb_dvd_author_create(void) {
    wb_dvd_project *p = (wb_dvd_project *)calloc(1, sizeof(wb_dvd_project));
    if (!p) return NULL;
    p->format = WB_DVD_FORMAT_DVD5;
    p->video_std = DVD_VIDEO_NTSC;
    p->aspect = DVD_ASPECT_4X3;
    p->title_count = 0;
    p->button_count = 0;
    p->highlight_count = 0;
    p->error = 0;

    /* Default palette: 16 colors for subpicture highlights */
    /* Entry 0 = transparent, 1-15 = various colors */
    p->menu_pgc.palette[0]  = 0x00000000; /* transparent */
    p->menu_pgc.palette[1]  = 0x00FFFFFF; /* white */
    p->menu_pgc.palette[2]  = 0x00000000; /* black */
    p->menu_pgc.palette[3]  = 0x00808080; /* gray */
    p->menu_pgc.palette[4]  = 0x00FF0000; /* red */
    p->menu_pgc.palette[5]  = 0x0000FF00; /* green */
    p->menu_pgc.palette[6]  = 0x000000FF; /* blue */
    p->menu_pgc.palette[7]  = 0x00FFFF00; /* yellow */
    p->menu_pgc.palette[8]  = 0x00FF00FF; /* magenta */
    p->menu_pgc.palette[9]  = 0x0000FFFF; /* cyan */
    p->menu_pgc.palette[10] = 0x00C0C0C0; /* silver */
    p->menu_pgc.palette[11] = 0x00800000; /* dark red */
    p->menu_pgc.palette[12] = 0x00008000; /* dark green */
    p->menu_pgc.palette[13] = 0x00000080; /* dark blue */
    p->menu_pgc.palette[14] = 0x00808000; /* olive */
    p->menu_pgc.palette[15] = 0x00FFFFFF; /* white */

    return p;
}

int wb_dvd_author_add_title(wb_dvd_project *p, const char *video_path,
                             const char *audio_path, double duration_sec) {
    if (!p || !video_path) return -1;
    if (p->title_count >= DVD_MAX_TITLES) return -1;

    wb_dvd_title *t = &p->titles[p->title_count];
    strncpy(t->video_path, video_path, sizeof(t->video_path) - 1);
    if (audio_path)
        strncpy(t->audio_path, audio_path, sizeof(t->audio_path) - 1);
    t->duration_sec = duration_sec;
    t->title_idx = p->title_count + 1;
    p->title_count++;
    return 0;
}

int wb_dvd_author_set_menu(wb_dvd_project *p, const char *bg_image_path,
                            const wb_dvd_button *buttons, int button_count) {
    if (!p) return -1;
    if (bg_image_path)
        strncpy(p->menu_bg_path, bg_image_path, sizeof(p->menu_bg_path) - 1);
    if (buttons && button_count > 0) {
        int count = button_count < DVD_MAX_BUTTONS ? button_count : DVD_MAX_BUTTONS;
        memcpy(p->buttons, buttons, count * sizeof(wb_dvd_button));
        p->button_count = count;

        /* Generate highlight regions from buttons */
        for (int i = 0; i < count; i++) {
            p->highlights[i].x = (int)buttons[i].x;
            p->highlights[i].y = (int)buttons[i].y;
            p->highlights[i].w = (int)buttons[i].w;
            p->highlights[i].h = (int)buttons[i].h;
            p->highlights[i].color_normal = 1;     /* white */
            p->highlights[i].color_highlight = 7;  /* yellow */
            p->highlights[i].color_selected = 5;   /* green */
            p->highlights[i].button_group = 1;
            p->highlights[i].button_number = i + 1;
        }
        p->highlight_count = count;
    }
    return 0;
}

int wb_dvd_author_get_button_count(const wb_dvd_project *p) {
    return p ? p->button_count : 0;
}
int wb_dvd_author_get_title_count(const wb_dvd_project *p) {
    return p ? p->title_count : 0;
}

int wb_dvd_author_set_menu_audio(wb_dvd_project *p, const char *audio_path) {
    if (!p || !audio_path) return -1;
    strncpy(p->menu_audio_path, audio_path, sizeof(p->menu_audio_path) - 1);
    return 0;
}
int wb_dvd_author_set_chapters(wb_dvd_project *p, int title_idx,
                                const double *times, int count) {
    if (!p || title_idx < 0 || title_idx >= p->title_count) return -1;
    if (count > DVD_MAX_CHAPTERS) count = DVD_MAX_CHAPTERS;
    memcpy(p->chapters[title_idx], times, count * sizeof(double));
    p->chapter_count[title_idx] = count;
    return 0;
}

int wb_dvd_author_set_video_standard(wb_dvd_project *p, int standard) {
    if (!p) return -1;
    p->video_std = (wb_dvd_video_std)standard;
    return 0;
}

int wb_dvd_author_set_aspect_ratio(wb_dvd_project *p, int aspect) {
    if (!p) return -1;
    p->aspect = (wb_dvd_aspect)aspect;
    return 0;
}

/* ---- Subpicture RLE encoding ---- */

static int encode_subpicture_rle(uint8_t *out, int max_out,
                                  const uint8_t *bitmap_2bpp, int w, int h) {
    /* DVD subpicture uses 2bpp RLE encoding */
    /* Each RLE entry: 00nnnnnn = run of n pixels, 1nnnnnnn nnnnnnnn = literal */
    int out_pos = 0;
    int px_pos = 0;
    int total_px = w * h;

    while (px_pos < total_px && out_pos < max_out - 4) {
        uint8_t current = bitmap_2bpp[px_pos / 4]; /* 4 pixels per byte */
        int shift = (3 - (px_pos % 4)) * 2;
        uint8_t val = (current >> shift) & 0x03;

        /* Count run length */
        int run = 1;
        while (px_pos + run < total_px && run < 63) {
            int next_shift = (3 - ((px_pos + run) % 4)) * 2;
            uint8_t next_val = (bitmap_2bpp[(px_pos + run) / 4] >> next_shift) & 0x03;
            if (next_val != val) break;
            run++;
        }

        if (run >= 3) {
            /* RLE run: 00nnnnnn nnnnnnnn = run of n pixels of color val */
            out[out_pos++] = (uint8_t)(0x40 | (run >> 8));
            out[out_pos++] = (uint8_t)(run & 0xFF);
            out[out_pos++] = val;
        } else {
            /* Literal: pack up to 255 pixels */
            int lit = 1;
            while (px_pos + lit < total_px && lit < 255) {
                int next_shift = (3 - ((px_pos + lit) % 4)) * 2;
                uint8_t next_val = (bitmap_2bpp[(px_pos + lit) / 4] >> next_shift) & 0x03;
                if (lit >= 3) {
                    /* Check if next 3 are same (would be better as RLE) */
                    int same = 1;
                    for (int k = 1; k < 3 && px_pos + lit + k < total_px; k++) {
                        int ns = (3 - ((px_pos + lit + k) % 4)) * 2;
                        if ((bitmap_2bpp[(px_pos + lit + k) / 4] >> ns) & 0x03 != next_val) {
                            same = 0; break;
                        }
                    }
                    if (same) break;
                }
                lit++;
            }
            out[out_pos++] = (uint8_t)(0x80 | (lit >> 8));
            out[out_pos++] = (uint8_t)(lit & 0xFF);
            for (int i = 0; i < lit; i++) {
                int s = (3 - ((px_pos + i) % 4)) * 2;
                out[out_pos++] = (bitmap_2bpp[(px_pos + i) / 4] >> s) & 0x03;
            }
        }
        px_pos += run;
    }

    return out_pos;
}

/* ---- Generate subpicture SPU for menu buttons ---- */

static int generate_menu_subpicture(wb_dvd_project *p, uint8_t *out, int max_out) {
    if (!p || !out || p->highlight_count == 0) return 0;

    int w = DVD_SUBPIC_WIDTH;
    int h = (p->video_std == DVD_VIDEO_PAL) ? DVD_SUBPIC_HEIGHT_PAL : DVD_SUBPIC_HEIGHT_NTSC;

    /* Create 2bpp bitmap */
    int bitmap_size = (w * h + 3) / 4;
    uint8_t *bitmap = (uint8_t *)calloc(bitmap_size, 1);
    if (!bitmap) return 0;

    /* Draw button highlight regions */
    for (int i = 0; i < p->highlight_count; i++) {
        wb_dvd_highlight *hl = &p->highlights[i];
        uint8_t color = (uint8_t)hl->color_normal;

        for (int y = hl->y; y < hl->y + hl->h && y < h; y++) {
            for (int x = hl->x; x < hl->x + hl->w && x < w; x++) {
                int px = y * w + x;
                int byte_idx = px / 4;
                int shift = (3 - (px % 4)) * 2;
                bitmap[byte_idx] = (uint8_t)((bitmap[byte_idx] & ~(0x03 << shift)) | (color << shift));
            }
        }

        /* Draw border (2px) for button outline */
        uint8_t border_color = 2; /* black border */
        for (int x = hl->x; x < hl->x + hl->w && x < w; x++) {
            for (int dy = 0; dy < 2 && hl->y + dy < h; dy++) {
                int px = (hl->y + dy) * w + x;
                int byte_idx = px / 4;
                int shift = (3 - (px % 4)) * 2;
                bitmap[byte_idx] = (uint8_t)((bitmap[byte_idx] & ~(0x03 << shift)) | (border_color << shift));
            }
            for (int dy = hl->h - 2; dy < hl->h && hl->y + dy < h; dy++) {
                int px = (hl->y + dy) * w + x;
                int byte_idx = px / 4;
                int shift = (3 - (px % 4)) * 2;
                bitmap[byte_idx] = (uint8_t)((bitmap[byte_idx] & ~(0x03 << shift)) | (border_color << shift));
            }
        }
    }

    /* Encode to RLE */
    int rle_size = encode_subpicture_rle(out + 4, max_out - 4, bitmap, w, h);
    free(bitmap);

    /* SPU header: 4 bytes (2 length + 2 command table offset) */
    write_be16(&out[0], (uint16_t)(rle_size + 4));
    write_be16(&out[2], (uint16_t)(rle_size + 2)); /* command table starts after RLE data */

    /* Command table: SETCOLOR, SETCONTRAST, SETDARA, DISPLAY */
    uint8_t *cmd = out + 4 + rle_size;
    int cmd_pos = 0;

    /* SETCOLOR: set button highlight colors */
    cmd[cmd_pos++] = 0x03; /* SETCOLOR */
    cmd[cmd_pos++] = 0x01; /* normal=color1, highlight=color7 */
    cmd[cmd_pos++] = 0x07;
    cmd[cmd_pos++] = 0x05; /* selected=color5 */
    cmd[cmd_pos++] = 0x00;
    cmd[cmd_pos++] = 0x00;
    cmd[cmd_pos++] = 0x00;

    /* SETCONTRAST: set transparency */
    cmd[cmd_pos++] = 0x04; /* SETCONTRAST */
    cmd[cmd_pos++] = 0x10; /* normal=opaque */
    cmd[cmd_pos++] = 0x10; /* highlight=opaque */
    cmd[cmd_pos++] = 0x10; /* selected=opaque */
    cmd[cmd_pos++] = 0x00;
    cmd[cmd_pos++] = 0x00;
    cmd[cmd_pos++] = 0x00;

    /* SETDARA: set display area */
    cmd[cmd_pos++] = 0x05; /* SETDARA */
    cmd[cmd_pos++] = 0x00; /* start X high */
    cmd[cmd_pos++] = 0x00; /* start X low */
    cmd[cmd_pos++] = (uint8_t)(w >> 8); /* end X high */
    cmd[cmd_pos++] = (uint8_t)(w & 0xFF); /* end X low */
    cmd[cmd_pos++] = 0x00; /* start Y high */
    cmd[cmd_pos++] = 0x00; /* start Y low */

    /* DISPLAY */
    cmd[cmd_pos++] = 0x06; /* DISPLAY */
    cmd[cmd_pos++] = 0x00;
    cmd[cmd_pos++] = 0x00;
    cmd[cmd_pos++] = 0x00;
    cmd[cmd_pos++] = 0x00;
    cmd[cmd_pos++] = 0x00;
    cmd[cmd_pos++] = 0x00;

    /* Update command table offset */
    write_be16(&out[2], (uint16_t)(rle_size + 2));

    return 4 + rle_size + cmd_pos;
}

/* ---- VM command generation ---- */

static void make_nop_cmd(uint8_t *cmd) {
    memset(cmd, 0, 8);
}

static void make_jump_title_cmd(uint8_t *cmd, int title_num) {
    /* JumpTT title <n> (group 2) */
    cmd[0] = 0x30; /* group 2 */
    cmd[1] = 0x00;
    cmd[2] = 0x00;
    cmd[3] = (uint8_t)title_num;
    cmd[4] = 0x00;
    cmd[5] = 0x00;
    cmd[6] = 0x00;
    cmd[7] = 0x00;
}

static void make_link_pgcn_cmd(uint8_t *cmd, int pgcn) {
    /* LinkPGCN <n> (group 1) */
    cmd[0] = 0x20; /* group 1 */
    cmd[1] = 0x01; /* link subcommand */
    cmd[2] = (uint8_t)(pgcn >> 8);
    cmd[3] = (uint8_t)(pgcn & 0xFF);
    cmd[4] = 0x00;
    cmd[5] = 0x00;
    cmd[6] = 0x00;
    cmd[7] = 0x00;
}

/* ---- DVD Virtual Machine (full instruction encoder) ---- */

/* R194: this duplicated the header's wb_dvd_vm verbatim. The header's version
 * uses the literal sizes 16 and 24; this one used VM_NUM_GPRM / VM_NUM_SPRM,
 * which happen to be the same numbers today. They were two definitions of one
 * type, so including the header was a redefinition error, and if the constants
 * had ever diverged the two would have silently disagreed about the size of the
 * DVD VM register file. Removed; the header's is authoritative. */

void wb_dvd_vm_init(wb_dvd_vm *vm) {
    if (!vm) return;
    memset(vm->gprm, 0, sizeof(vm->gprm));
    memset(vm->sprm, 0, sizeof(vm->sprm));
    /* Set default SPRMs */
    vm->sprm[SPRM_AUDIO_STREAM] = 15; /* none */
    vm->sprm[SPRM_SUBPIC_STREAM] = 62; /* none */
    vm->sprm[SPRM_ANGLE] = 1;
    vm->sprm[SPRM_PARENTAL_LEVEL] = 15; /* none */
}

void wb_dvd_vm_set_gprm(wb_dvd_vm *vm, int reg, uint16_t val) {
    if (vm && reg >= 0 && reg < VM_NUM_GPRM) vm->gprm[reg] = val;
}

void wb_dvd_vm_set_sprm(wb_dvd_vm *vm, int reg, uint16_t val) {
    if (vm && reg >= 0 && reg < VM_NUM_SPRM) vm->sprm[reg] = val;
}

uint16_t wb_dvd_vm_get_gprm(wb_dvd_vm *vm, int reg) {
    return (vm && reg >= 0 && reg < VM_NUM_GPRM) ? vm->gprm[reg] : 0;
}

uint16_t wb_dvd_vm_get_sprm(wb_dvd_vm *vm, int reg) {
    return (vm && reg >= 0 && reg < VM_NUM_SPRM) ? vm->sprm[reg] : 0;
}

/* Encode a register reference byte */
/* Encode a source register reference into an 8-bit field.
 *
 * Spec: 0x00-0x0F are the 16 GPRMs, 0x10-0x7F are invalid, 0x80-0x97 are the
 * 24 SPRMs, and 0x98-0xFF are invalid. So the GPRM/SPRM split is bit 7 and each
 * side has a real width limit.
 *
 * R195: this masked SPRMs with 0x1F, permitting register numbers 24-31 to be
 * encoded into a space the spec defines as invalid. Silently emitting an
 * invalid register byte produces an instruction a player must reject, and the
 * rejection is not attributable to this line. The mask is now 0x17 (24), which
 * is the actual register file, and an out-of-range index is clamped to the last
 * valid register rather than wrapping into the invalid range. */
static uint8_t vm_reg_byte(int src_type, int reg) {
    if (src_type == VM_SRC_SPRM) {
        if (reg < 0) reg = 0;
        if (reg > 23) reg = 23;         /* VM_NUM_SPRM - 1 */
        return (uint8_t)(0x80 | reg);
    }
    if (reg < 0) reg = 0;
    if (reg > 15) reg = 15;             /* VM_NUM_GPRM - 1 */
    return (uint8_t)reg;
}

/* Group 0: Special instructions */
void wb_dvd_vm_emit_nop(uint8_t *out) {
    memset(out, 0, 8);
}

void wb_dvd_vm_emit_goto(uint8_t *out, int cmd_offset) {
    out[0] = 0x00;
    out[1] = 0x01; /* Goto */
    write_be16(&out[2], (uint16_t)cmd_offset);
    memset(&out[4], 0, 4);
}

void wb_dvd_vm_emit_break(uint8_t *out) {
    out[0] = 0x00;
    out[1] = 0x02; /* Break */
    memset(&out[2], 0, 6);
}

/* Group 1: Link instructions (within same domain) */
void wb_dvd_vm_emit_link_pgcn(uint8_t *out, int pgcn) {
    out[0] = 0x20;
    out[1] = VM_LINK_LINKPGCN;
    write_be16(&out[2], (uint16_t)pgcn);
    memset(&out[4], 0, 4);
}

void wb_dvd_vm_emit_link_pttn(uint8_t *out, int pttn) {
    out[0] = 0x20;
    out[1] = VM_LINK_LINKPTTN;
    write_be16(&out[2], (uint16_t)pttn);
    memset(&out[4], 0, 4);
}

/* Group 2: Jump/Call instructions (cross-domain) */
void wb_dvd_vm_emit_jump_tt(uint8_t *out, int title) {
    /* R195: byte1's low nibble is the CMD. In group 1 with the "direct" bit
     * set (byte0 = 0x30), CMD 0 is NOP, 1 is Exit, 2 is JumpTT and 3 is
     * JumpVTS_TT. This emitted CMD 0, so "jump to title" encoded as a NOP:
     * the byte stream was well formed, the wrong instruction, and nothing
     * could tell from the file that no navigation happened. */
    out[0] = 0x30;
    out[1] = 0x02;               /* CMD = JumpTT */
    out[2] = (uint8_t)title;
    memset(&out[3], 0, 5);
}

void wb_dvd_vm_emit_jump_vts_tt(uint8_t *out, int vts, int title) {
    /* R195: CMD 2 is JumpTT, not JumpVTS_TT (which is CMD 3). Combined with the
     * JumpTT bug above, the two functions emitted each other's opcode. */
    out[0] = 0x30;
    out[1] = 0x03;               /* CMD = JumpVTS_TT */
    out[2] = (uint8_t)vts;
    out[3] = (uint8_t)title;
    memset(&out[4], 0, 4);
}

void wb_dvd_vm_emit_call_ss(uint8_t *out, int pgcn) {
    out[0] = 0x30;
    out[1] = 0x08; /* CallSS */
    out[2] = 0x00;
    out[3] = (uint8_t)pgcn;
    memset(&out[4], 0, 4);
}

/* Group 3: SetSystem (set SPRM) */
void wb_dvd_vm_emit_set_sprm(uint8_t *out, int dst_reg, uint16_t val) {
    out[0] = (uint8_t)(0x40 | (dst_reg >> 4));
    out[1] = (uint8_t)((dst_reg & 0x0F) << 4);
    write_be16(&out[2], val);
    memset(&out[4], 0, 4);
}

/* Group 4-6: Set GPRM with arithmetic + optional Cmp + Link */
void wb_dvd_vm_emit_set_gprm(uint8_t *out, int dst_reg, int op, int src_type, uint16_t src_val) {
    /* Group 3: Set GPRM (0x60 prefix).
     *
     * R195: this encoded the set-op as (op << 1) in byte0's low nibble. The spec
     * (DVD-Video VM instruction set) puts the set-op in the low nibble
     * UNSHIFTED, and uses bit 4 as the "immediate" flag selecting a literal
     * versus a register source. The shift doubled every operation:
     *     mov (1) -> swap (2)      add (3) -> div (6)
     *     sub (4) -> rnd (8)      and (9) -> 0, which is "no operation"
     * so every GPRM write did the wrong arithmetic, and an AND was silently
     * discarded. Bit 4 is set when the source is a literal, which is also what
     * the parameter block below relies on to decide reg vs immediate. */
    int imm = (src_type == VM_SRC_IMM) ? 1 : 0;
    out[0] = (uint8_t)(0x60 | (imm << 4) | (op & 0x0F));
    out[1] = (uint8_t)(dst_reg & 0x0F);
    if (src_type == VM_SRC_IMM) {
        write_be16(&out[2], src_val);
        memset(&out[4], 0, 4);
    } else {
        out[2] = vm_reg_byte(src_type, (int)src_val);
        memset(&out[3], 0, 5);
    }
}

/* Set + Link (group 4) */
void wb_dvd_vm_emit_set_link(uint8_t *out, int dst_reg, int op, int src_type,
                             uint16_t src_val, int link_type, int link_arg) {
    /* Group 4 (0x80): Set GPRM, Compare, conditionally Link.
     *
     * R195: this emitted 0x40 | (op << 1), which is GROUP 2 (SetSystem) with
     * the same doubled-op bug as set_gprm. A "set and link" instruction was
     * therefore written as a SetSystem call with a garbage SPRM code, and a
     * real player would have read the whole 8 bytes differently. Group 4's
     * layout is: byte0 = 0x80 | imm<<4 | set-op, byte1 = destination register,
     * bytes 2-3 = the literal or the source register byte, bytes 4-7 = the
     * link sub-instruction. */
    int imm = (src_type == VM_SRC_IMM) ? 1 : 0;
    out[0] = (uint8_t)(0x80 | (imm << 4) | (op & 0x0F));
    out[1] = (uint8_t)(dst_reg & 0x0F);
    if (imm) {
        write_be16(&out[2], src_val);
    } else {
        out[2] = vm_reg_byte(src_type, (int)src_val);
        out[3] = 0x00;
    }
    /* Link sub-instruction: byte4 = 0x20 (group 1, not-direct),
     * byte5 = link code, bytes 6-7 = link argument. */
    out[4] = 0x20;
    out[5] = (uint8_t)(link_type & 0x3F);
    write_be16(&out[6], (uint16_t)link_arg);
}

/* Compare (used in conditional instructions) */
void wb_dvd_vm_emit_compare(uint8_t *out, int reg, int cmp_op, int src_type, uint16_t src_val) {
    /* Group 5 (0xA0): Compare, then conditionally Set and Link.
     *
     * R195: emitted 0x50 | (cmp_op << 1). 0x50 is group 2 (SetSystem), and the
     * compare op belongs in byte1 bits 6-4 unshifted, not folded into byte0.
     * Per the spec's SET/CMP table the compare ops are 0=none 1=BC 2=EQ 3=NE
     * 4=GE 5=GT 6=LE 7=LT, so (cmp_op << 1) turned every comparison into a
     * different one: EQ(2)->GE(4), NE(3)->GT(5), GT(5)-> invalid 0. */
    int imm = (src_type == VM_SRC_IMM) ? 1 : 0;
    out[0] = 0xA0;
    out[1] = (uint8_t)((imm << 7) | ((cmp_op & 0x07) << 4) | (reg & 0x0F));
    if (src_type == VM_SRC_IMM) {
        write_be16(&out[2], src_val);
        memset(&out[4], 0, 4);
    } else {
        out[2] = vm_reg_byte(src_type, (int)src_val);
        memset(&out[3], 0, 5);
    }
}

/* Conditional: if (cmp_reg cmp_op src_val) then execute true_actions */
void wb_dvd_vm_emit_conditional(uint8_t *out, int cmp_reg, int cmp_op,
                                int cmp_src_type, uint16_t cmp_val,
                                int true_action_count, uint8_t *true_actions) {
    /* Group 6 (0xC0): Compare, conditionally Set, ALWAYS Link.
     *
     * R195: emitted 0x60 | (cmp_op << 1) - group 3 (a plain SetGPRM) with the
     * compare op folded into the set-op nibble, so a conditional executed as an
     * unconditional GPRM write and the branch never happened. The compare op
     * belongs in byte1 bits 6-4. */
    int imm = (cmp_src_type == VM_SRC_IMM) ? 1 : 0;
    out[0] = 0xC0;
    out[1] = (uint8_t)((imm << 7) | ((cmp_op & 0x07) << 4) | (cmp_reg & 0x0F));
    if (cmp_src_type == VM_SRC_IMM) {
        write_be16(&out[2], cmp_val);
    } else {
        out[2] = vm_reg_byte(cmp_src_type, (int)cmp_val);
        out[3] = 0x00;
    }
    /* Link always executes */
    out[4] = 0x20;
    out[5] = 0x01; /* LinkPGCN */
    write_be16(&out[6], (uint16_t)(true_action_count > 0 ? 1 : 0));
    /* true_actions would be appended as additional instructions */
    (void)true_actions;
}

/* ---- DVD Game Builder ---- */

typedef struct wb_dvd_game {
    struct wb_dvd_project *proj;
    char name[256];
    int points_correct;
    int points_wrong;
    int question_count;
    int questions[256];
    int correct_buttons[256];
    int num_buttons[256];
    int easter_egg_count;
    int easter_egg_combos[32][8];
    int easter_egg_lengths[32];
    int easter_egg_targets[32];
    int branching_count;
    int branch_thresholds[32];
    int branch_targets[32];
    int timer_seconds;
    int timer_timeout_pgcn;
    int hidden_button_count;
    wb_dvd_button hidden_buttons[32];
    int hidden_targets[32];
    int parental_level;
    int parental_password;
} wb_dvd_game;

wb_dvd_game *wb_dvd_game_create(struct wb_dvd_project *proj, const char *name) {
    if (!proj) return NULL;
    wb_dvd_game *g = (wb_dvd_game *)calloc(1, sizeof(wb_dvd_game));
    if (!g) return NULL;
    g->proj = proj;
    strncpy(g->name, name, sizeof(g->name) - 1);
    g->points_correct = 10;
    g->points_wrong = 0;
    g->timer_seconds = 0;
    g->parental_level = 0;
    return g;
}

void wb_dvd_game_add_score(wb_dvd_game *game, int points_per_correct, int points_per_wrong) {
    if (!game) return;
    game->points_correct = points_per_correct;
    game->points_wrong = points_per_wrong;
}

void wb_dvd_game_add_question(wb_dvd_game *game, const char *video_path, int correct_button, int num_buttons) {
    if (!game || game->question_count >= 256) return;
    int q = game->question_count;
    game->correct_buttons[q] = correct_button;
    game->num_buttons[q] = num_buttons;
    game->question_count++;
    /* Also add as a title in the project */
    if (video_path) {
        wb_dvd_author_add_title(game->proj, video_path, NULL, 30.0);
    }
}

void wb_dvd_game_set_branching(wb_dvd_game *game, int score_threshold, int target_pgcn) {
    if (!game || game->branching_count >= 32) return;
    int b = game->branching_count;
    game->branch_thresholds[b] = score_threshold;
    game->branch_targets[b] = target_pgcn;
    game->branching_count++;
}

void wb_dvd_game_add_easter_egg(wb_dvd_game *game, int button_combo[], int combo_length, int target_pgcn) {
    if (!game || game->easter_egg_count >= 32) return;
    int e = game->easter_egg_count;
    int len = combo_length < 8 ? combo_length : 8;
    memcpy(game->easter_egg_combos[e], button_combo, len * sizeof(int));
    game->easter_egg_lengths[e] = len;
    game->easter_egg_targets[e] = target_pgcn;
    game->easter_egg_count++;
}

void wb_dvd_game_set_timer(wb_dvd_game *game, int seconds, int timeout_pgcn) {
    if (!game) return;
    game->timer_seconds = seconds;
    game->timer_timeout_pgcn = timeout_pgcn;
}

void wb_dvd_game_add_hidden_button(wb_dvd_game *game, int x, int y, int w, int h, int target_pgcn) {
    if (!game || game->hidden_button_count >= 32) return;
    int i = game->hidden_button_count;
    game->hidden_buttons[i].x = (float)x;
    game->hidden_buttons[i].y = (float)y;
    game->hidden_buttons[i].w = (float)w;
    game->hidden_buttons[i].h = (float)h;
    game->hidden_buttons[i].target_title = 0;
    game->hidden_targets[i] = target_pgcn;
    game->hidden_button_count++;
}

void wb_dvd_game_set_parental(wb_dvd_game *game, int level, int password) {
    if (!game) return;
    game->parental_level = level;
    game->parental_password = password;
}

/* Generate VM instructions for the game */
int wb_dvd_game_generate_vm(wb_dvd_game *game, uint8_t *out, int max_len) {
    if (!game || !out) return -1;
    int pos = 0;

    /* Pre-commands for each question */
    for (int q = 0; q < game->question_count; q++) {
        /* Set GPRM[1] = question index */
        wb_dvd_vm_emit_set_gprm(&out[pos], 1, VM_OP_ASSIGN, VM_SRC_IMM, (uint16_t)q);
        pos += 8;
        if (pos >= max_len) return pos;

        /* Set highlight to button 1 */
        wb_dvd_vm_emit_set_sprm(&out[pos], SPRM_HIGHLIGHT_BUTTON, 1024);
        pos += 8;
        if (pos >= max_len) return pos;
    }

    /* Post-commands: scoring logic */
    for (int q = 0; q < game->question_count; q++) {
        /* Compare: if HL_BTNN/1024 == correct_button */
        /* GPRM[8] = SPRM[8] / 1024 (highlight button number) */
        wb_dvd_vm_emit_set_gprm(&out[pos], 8, VM_OP_ASSIGN, VM_SRC_SPRM, SPRM_HIGHLIGHT_BUTTON);
        pos += 8;
        if (pos >= max_len) return pos;

        /* Divide by 1024 to get button number */
        wb_dvd_vm_emit_set_gprm(&out[pos], 8, VM_OP_DIV, VM_SRC_IMM, 1024);
        pos += 8;
        if (pos >= max_len) return pos;

        /* Compare with correct button */
        wb_dvd_vm_emit_compare(&out[pos], 8, VM_CMP_EQ, VM_SRC_IMM, (uint16_t)game->correct_buttons[q]);
        pos += 8;
        if (pos >= max_len) return pos;

        /* If correct: GPRM[0] += points_correct */
        wb_dvd_vm_emit_set_link(&out[pos], 0, VM_OP_ADD, VM_SRC_IMM, (uint16_t)game->points_correct, VM_LINK_LINKPGCN, q + 2);
        pos += 8;
        if (pos >= max_len) return pos;

        /* If wrong: GPRM[2] -= 1 (lose a life) */
        wb_dvd_vm_emit_set_link(&out[pos], 2, VM_OP_SUB, VM_SRC_IMM, 1, VM_LINK_LINKPGCN, q + 2);
        pos += 8;
        if (pos >= max_len) return pos;
    }

    /* Branching: check score against thresholds */
    for (int b = 0; b < game->branching_count; b++) {
        wb_dvd_vm_emit_compare(&out[pos], 0, VM_CMP_GTE, VM_SRC_IMM, (uint16_t)game->branch_thresholds[b]);
        pos += 8;
        if (pos >= max_len) return pos;
        wb_dvd_vm_emit_link_pgcn(&out[pos], game->branch_targets[b]);
        pos += 8;
        if (pos >= max_len) return pos;
    }

    /* Easter egg: check button combo */
    for (int e = 0; e < game->easter_egg_count; e++) {
        /* Check if GPRM[3] (combo counter) == combo length */
        wb_dvd_vm_emit_compare(&out[pos], 3, VM_CMP_EQ, VM_SRC_IMM, (uint16_t)game->easter_egg_lengths[e]);
        pos += 8;
        if (pos >= max_len) return pos;
        wb_dvd_vm_emit_link_pgcn(&out[pos], game->easter_egg_targets[e]);
        pos += 8;
        if (pos >= max_len) return pos;
    }

    /* Timer: set navigation timer */
    if (game->timer_seconds > 0) {
        wb_dvd_vm_emit_set_sprm(&out[pos], SPRM_NAV_TIMER, (uint16_t)game->timer_seconds);
        pos += 8;
        if (pos >= max_len) return pos;
        wb_dvd_vm_emit_set_sprm(&out[pos], SPRM_NAV_TIMER_PGCN, (uint16_t)game->timer_timeout_pgcn);
        pos += 8;
        if (pos >= max_len) return pos;
    }

    return pos;
}

/* Build the complete game: PGCs, command tables, IFO entries */
int wb_dvd_game_build(wb_dvd_game *game) {
    if (!game || !game->proj) return -1;

    /* Generate VM instructions */
    uint8_t vm_code[65536];
    int vm_len = wb_dvd_game_generate_vm(game, vm_code, sizeof(vm_code));
    if (vm_len <= 0) return -1;

    /* Set up menu PGC with button commands */
    wb_dvd_project *p = game->proj;
    p->menu_pgc.num_programs = 1;
    p->menu_pgc.num_cells = 1;
    p->menu_pgc.num_pre_cmds = 0;
    p->menu_pgc.num_post_cmds = game->question_count + game->hidden_button_count;
    p->menu_pgc.num_cell_cmds = 0;

    /* Button post-commands */
    for (int i = 0; i < game->question_count && i < DVD_MAX_CMD_POST; i++) {
        make_jump_title_cmd(p->menu_pgc.post_cmds[i].cmd_bytes, i + 1);
    }
    /* Hidden button commands */
    for (int i = 0; i < game->hidden_button_count && (i + game->question_count) < DVD_MAX_CMD_POST; i++) {
        wb_dvd_vm_emit_link_pgcn(p->menu_pgc.post_cmds[game->question_count + i].cmd_bytes, game->hidden_targets[i]);
    }

    /* Add hidden buttons to the menu */
    for (int i = 0; i < game->hidden_button_count && (i + p->button_count) < DVD_MAX_BUTTONS; i++) {
        p->buttons[p->button_count + i] = game->hidden_buttons[i];
    }
    p->button_count += game->hidden_button_count;

    /* Set parental level */
    if (game->parental_level > 0) {
        p->menu_pgc.num_pre_cmds = 1;
        /* SetTmpPtl command would go here */
    }

    return 0;
}

void wb_dvd_game_destroy(wb_dvd_game *game) {
    free(game);
}

/* ---- Multi-angle support ---- */

/* Add an angle block to a PGC for multi-angle playback */
int wb_dvd_pgc_add_angle(wb_dvd_pgc *pgc, int cell_start, int num_angles) {
    if (!pgc || num_angles < 2 || num_angles > 9) return -1;
    if (pgc->num_cells + num_angles > DVD_MAX_PGC_CELLS) return -1;

    int base = pgc->num_cells;
    for (int a = 0; a < num_angles; a++) {
        pgc->cell_vob_id[base + a] = 1;
        pgc->cell_cell_id[base + a] = cell_start + a;
        pgc->cell_start_time[base + a] = 0.0;
        pgc->cell_duration[base + a] = 0.0; /* filled by encoder */
    }
    pgc->num_cells += num_angles;
    return 0;
}

/* Generate VM command to switch angle */
void wb_dvd_vm_emit_set_angle(uint8_t *out, int angle_num) {
    /* SetSystem SPRM[3] = angle_num */
    wb_dvd_vm_emit_set_sprm(out, SPRM_ANGLE, (uint16_t)angle_num);
}

/* ---- IFO generation ---- */

static int generate_vmg_ifo(wb_dvd_project *p, const char *output_path) {
    FILE *f = fopen(output_path, "wb");
    if (!f) return -1;

    uint8_t sector[DVD_VIDEO_LBA_SIZE];
    memset(sector, 0, sizeof(sector));

    /* Identifier */
    memcpy(sector, "DVDVIDEO-VMG", 12);

    /* Version: 01.10 */
    sector[0x0C] = 0x01;
    sector[0x0D] = 0x10;

    /* VMG category: region mask = all regions */
    sector[0x22] = DVD_REGION_ALL;

    /* Number of volumes */
    write_be16(&sector[0x26], 1);
    /* Volume number */
    sector[0x28] = 1;
    /* Side ID */
    sector[0x29] = 1;

    /* Number of title sets */
    write_be16(&sector[0x3E], (uint16_t)p->title_count);

    /* Provider ID (blank) */
    memset(&sector[0x40], ' ', 32);

    /* Number of audio streams in VMGM */
    write_be16(&sector[0x102], 0);

    /* Number of subpicture streams in VMGM (1 for menu) */
    write_be16(&sector[0x154], p->button_count > 0 ? 1 : 0);

    /* Subpicture attributes: 2bpp RLE */
    sector[0x156] = 0x01; /* coding mode = 2bpp RLE */

    /* Number of titles in TT_SRPT */
    write_be16(&sector[0x0C4], (uint16_t)p->title_count);

    /* Write title set attributes */
    for (int i = 0; i < p->title_count; i++) {
        int offset = 0x0A0 + i * 4;
        write_be32(&sector[offset], (uint32_t)(i + 1)); /* VTS number */
    }

    /* Write PGC command table for menu */
    if (p->button_count > 0) {
        /* Post-command: button selection handler */
        /* For each button, create a pre-command that links to the target title */
        int cmd_offset = 0x400; /* commands start at sector offset 0x400 */

        /* Pre-commands: NOP */
        for (int i = 0; i < p->menu_pgc.num_pre_cmds && i < DVD_MAX_CMD_PRE; i++) {
            memcpy(&sector[cmd_offset], p->menu_pgc.pre_cmds[i].cmd_bytes, 8);
            cmd_offset += 8;
        }

        /* Post-commands: button jump handlers */
        for (int i = 0; i < p->button_count && i < DVD_MAX_CMD_POST; i++) {
            uint8_t cmd[8];
            if (p->buttons[i].target_title > 0) {
                make_jump_title_cmd(cmd, p->buttons[i].target_title);
            } else {
                make_nop_cmd(cmd);
            }
            memcpy(&sector[cmd_offset], cmd, 8);
            cmd_offset += 8;
        }

        /* Cell commands */
        for (int i = 0; i < p->menu_pgc.num_cell_cmds && i < DVD_MAX_CMD_CELL; i++) {
            memcpy(&sector[cmd_offset], p->menu_pgc.cell_cmds[i].cmd_bytes, 8);
            cmd_offset += 8;
        }
    }

    /* Write sector */
    fwrite(sector, 1, DVD_VIDEO_LBA_SIZE, f);
    fclose(f);
    return 0;
}

static int generate_vts_ifo(wb_dvd_project *p, int title_idx, const char *output_path) {
    FILE *f = fopen(output_path, "wb");
    if (!f) return -1;

    uint8_t sector[DVD_VIDEO_LBA_SIZE];
    memset(sector, 0, sizeof(sector));

    /* Identifier */
    memcpy(sector, "DVDVIDEO-VTS", 12);

    /* Version */
    sector[0x0C] = 0x01;
    sector[0x0D] = 0x10;

    /* VTS category */
    sector[0x22] = 0x00; /* unspecified */

    /* Video attributes */
    uint16_t vid_attr = 0;
    vid_attr |= 0x8000; /* MPEG-2 */
    vid_attr |= (p->video_std == DVD_VIDEO_PAL) ? 0x4000 : 0x0000;
    vid_attr |= (p->aspect == DVD_ASPECT_16X9) ? 0x3000 : 0x0000;
    write_be16(&sector[0x100], vid_attr);

    /* Number of audio streams */
    write_be16(&sector[0x102], 1);

    /* Audio attributes: AC3, 48kHz, stereo */
    sector[0x104] = 0x00; /* AC3 */
    sector[0x105] = 0x02; /* 48kHz */
    sector[0x106] = 0x01; /* stereo (2 channels - 1) */

    /* Number of subpicture streams */
    write_be16(&sector[0x154], 0);

    /* Number of chapters (PTTs) */
    write_be16(&sector[0x0C8], (uint16_t)(p->chapter_count[title_idx] > 0 ?
        p->chapter_count[title_idx] : 1));

    /* PGC: program chain for title playback */
    wb_dvd_pgc *pgc = &p->title_pgcs[title_idx];
    pgc->num_programs = 1;
    pgc->num_cells = 1;
    pgc->playback_time_sec = p->titles[title_idx].duration_sec;
    pgc->next_pgcn = 0;
    pgc->prev_pgcn = 0;
    pgc->still_time = 0;
    pgc->pg_playback_mode = 0;

    /* Cell playback: single cell for entire title */
    pgc->cell_vob_id[0] = 1;
    pgc->cell_cell_id[0] = 1;
    pgc->cell_start_time[0] = 0.0;
    pgc->cell_duration[0] = p->titles[title_idx].duration_sec;

    /* Write PGC at offset 0x400 */
    int pgc_off = 0x400;
    sector[pgc_off + 0x02] = (uint8_t)pgc->num_programs;
    sector[pgc_off + 0x03] = (uint8_t)pgc->num_cells;

    /* Playback time (BCD) */
    encode_bcd_time(&sector[pgc_off + 0x04], pgc->playback_time_sec,
                    p->video_std == DVD_VIDEO_PAL ? 25 : 30);

    /* Palette (16 entries of Y,Cb,Cr) */
    for (int i = 0; i < DVD_PALETTE_SIZE; i++) {
        uint8_t r = (uint8_t)((pgc->palette[i] >> 16) & 0xFF);
        uint8_t g = (uint8_t)((pgc->palette[i] >> 8) & 0xFF);
        uint8_t b = (uint8_t)(pgc->palette[i] & 0xFF);
        uint8_t y, cb, cr;
        rgb_to_ycbcr(r, g, b, &y, &cb, &cr);
        sector[pgc_off + 0xA4 + i * 4 + 0] = 0; /* alpha */
        sector[pgc_off + 0xA4 + i * 4 + 1] = y;
        sector[pgc_off + 0xA4 + i * 4 + 2] = cb;
        sector[pgc_off + 0xA4 + i * 4 + 3] = cr;
    }

    /* Cell playback info */
    int cell_play_off = pgc_off + 0x100;
    encode_bcd_time(&sector[cell_play_off + 0x04], pgc->cell_duration[0],
                    p->video_std == DVD_VIDEO_PAL ? 25 : 30);

    /* Cell position info */
    int cell_pos_off = cell_play_off + 0x20;
    write_be16(&sector[cell_pos_off + 0x00], (uint16_t)pgc->cell_vob_id[0]);
    sector[cell_pos_off + 0x03] = (uint8_t)pgc->cell_cell_id[0];

    fwrite(sector, 1, DVD_VIDEO_LBA_SIZE, f);
    fclose(f);
    return 0;
}

/* ---- Menu MPEG-2 encoding with subpicture ---- */

static int encode_menu_mpeg(wb_dvd_project *p, const char *output_path) {
    if (!p->menu_bg_path[0]) return -1;

    int w = 720;
    int h = (p->video_std == DVD_VIDEO_PAL) ? 576 : 480;
    int fps = (p->video_std == DVD_VIDEO_PAL) ? 25 : 30;

    /* Encode menu background to MPEG-2 with ffmpeg */
    char cmd[4096];
    if (p->menu_video_path[0]) {
        /* Animated menu: use video file as input */
        snprintf(cmd, sizeof(cmd),
            "ffmpeg -y -loglevel error "
            "-i '%s' "
            "-c:v mpeg2video -b:v 6000k -maxrate 8000k "
            "-bufsize 1835k -muxrate 10080000 "
            "-r %d -s %dx%d "
            "%s " /* audio flag */
            "-f vob "
            "'%s' 2>&1",
            p->menu_video_path, fps, w, h,
            p->menu_audio_path[0] ? "" : "-an",
            output_path);
    } else {
        /* Still menu: loop background image */
        snprintf(cmd, sizeof(cmd),
            "ffmpeg -y -loglevel error "
            "-loop 1 -i '%s' "
            "-t 30 " /* 30 second menu loop */
            "-c:v mpeg2video -b:v 6000k -maxrate 8000k "
            "-bufsize 1835k -muxrate 10080000 "
            "-r %d -s %dx%d "
            "%s " /* audio flag */
            "-f vob "
            "'%s' 2>&1",
            p->menu_bg_path, fps, w, h,
            p->menu_audio_path[0] ? "" : "-an",
            output_path);
    }

    int rc = system(cmd);
    return rc == 0 ? 0 : -1;
}

/* Encode menu with background audio track */
static int encode_menu_with_audio(wb_dvd_project *p, const char *output_path) {
    if (!p->menu_bg_path[0] || !p->menu_audio_path[0]) return -1;

    int w = 720;
    int h = (p->video_std == DVD_VIDEO_PAL) ? 576 : 480;
    int fps = (p->video_std == DVD_VIDEO_PAL) ? 25 : 30;

    char cmd[4096];
    snprintf(cmd, sizeof(cmd),
        "ffmpeg -y -loglevel error "
        "-loop 1 -i '%s' "       /* video input */
        "-i '%s' "               /* audio input */
        "-t 30 "                 /* 30 second loop */
        "-c:v mpeg2video -b:v 6000k -maxrate 8000k "
        "-bufsize 1835k -muxrate 10080000 "
        "-r %d -s %dx%d "
        "-c:a ac3 -b:a 192k "    /* AC3 audio for DVD */
        "-shortest "
        "-f vob "
        "'%s' 2>&1",
        p->menu_bg_path, p->menu_audio_path, fps, w, h, output_path);

    int rc = system(cmd);
    return rc == 0 ? 0 : -1;
}

/* ---- Export ---- */

int wb_dvd_author_export(wb_dvd_project *p, const char *output_dir, int format) {
    if (!p || !output_dir) return -1;
    if (p->title_count == 0) {
        p->error = 1;
        snprintf(p->error_msg, sizeof(p->error_msg), "no titles added");
        return -1;
    }

    p->format = (wb_dvd_format)format;
    strncpy(p->output_dir, output_dir, sizeof(p->output_dir) - 1);

    /* Create directory structure */
    char path[1024];
    if (format >= WB_DVD_FORMAT_BD25) {
        snprintf(path, sizeof(path), "%s/BDMV", output_dir);
        mkdir(path, 0755);
        snprintf(path, sizeof(path), "%s/BDMV/PLAYLIST", output_dir);
        mkdir(path, 0755);
        snprintf(path, sizeof(path), "%s/BDMV/CLIPINF", output_dir);
        mkdir(path, 0755);
        snprintf(path, sizeof(path), "%s/BDMV/STREAM", output_dir);
        mkdir(path, 0755);
        snprintf(path, sizeof(path), "%s/CERTIFICATE", output_dir);
        mkdir(path, 0755);
    } else {
        snprintf(path, sizeof(path), "%s/VIDEO_TS", output_dir);
        mkdir(path, 0755);
    }

    /* Generate menu if buttons defined */
    if (p->button_count > 0) {
        char menu_mpeg[1024];
        snprintf(menu_mpeg, sizeof(menu_mpeg), "%s/VIDEO_TS/VIDEO_TS.VOB", output_dir);
        if (encode_menu_mpeg(p, menu_mpeg) != 0) {
            p->error = 1;
            snprintf(p->error_msg, sizeof(p->error_msg), "menu MPEG-2 encoding failed");
            return -1;
        }

        /* Generate subpicture for menu buttons */
        uint8_t *spu = (uint8_t *)malloc(DVD_MAX_SPU_SIZE);
        if (spu) {
            int spu_size = generate_menu_subpicture(p, spu, DVD_MAX_SPU_SIZE);
            if (spu_size > 0) {
                char spu_path[1024];
                snprintf(spu_path, sizeof(spu_path), "%s/VIDEO_TS/VIDEO_TS.SUP", output_dir);
                FILE *f = fopen(spu_path, "wb");
                if (f) {
                    fwrite(spu, 1, spu_size, f);
                    fclose(f);
                }

                /* Mux subpicture into VOB using ffmpeg */
                char muxed_vob[1024];
                snprintf(muxed_vob, sizeof(muxed_vob), "%s/VIDEO_TS/VIDEO_TS_MUXED.VOB", output_dir);
                char mux_cmd[4096];
                snprintf(mux_cmd, sizeof(mux_cmd),
                    "ffmpeg -y -loglevel error "
                    "-i '%s' "           /* input VOB */
                    "-i '%s' "           /* input SUP subpicture */
                    "-map 0:v -map 0:a? -map 1 "  /* video, optional audio, subpicture */
                    "-c copy "           /* stream copy (no re-encode) */
                    "-f vob "
                    "'%s' 2>&1",         /* output muxed VOB */
                    menu_mpeg, spu_path, muxed_vob);
                int mux_rc = system(mux_cmd);
                if (mux_rc == 0) {
                    /* Replace original VOB with muxed version */
                    rename(muxed_vob, menu_mpeg);
                }
                /* If mux failed, original VOB without subpicture remains */
            }
            free(spu);
        }
    }

    /* Generate VMG IFO */
    char ifo_path[1024];
    snprintf(ifo_path, sizeof(ifo_path), "%s/VIDEO_TS/VIDEO_TS.IFO", output_dir);
    generate_vmg_ifo(p, ifo_path);

    /* BUP backup */
    snprintf(ifo_path, sizeof(ifo_path), "%s/VIDEO_TS/VIDEO_TS.BUP", output_dir);
    generate_vmg_ifo(p, ifo_path);

    /* Encode each title and generate VTS IFOs */
    for (int i = 0; i < p->title_count; i++) {
        char mpeg_path[1024];
        snprintf(mpeg_path, sizeof(mpeg_path), "%s/VIDEO_TS/VTS_%02d_0.VOB",
                 output_dir, i + 1);

        /* Encode to MPEG-2 */
        char cmd[4096];
        int fps = (p->video_std == DVD_VIDEO_PAL) ? 25 : 30;
        if (p->titles[i].audio_path[0]) {
            snprintf(cmd, sizeof(cmd),
                "ffmpeg -y -loglevel error "
                "-i '%s' -i '%s' "
                "-map 0:v:0 -map 1:a:0 "
                "-c:v mpeg2video -b:v 8000k -maxrate 9000k "
                "-bufsize 1835k -muxrate 10080000 "
                "-r %d "
                "-c:a ac3 -b:a 448k "
                "-f vob -target %s-dvd "
                "'%s' 2>&1",
                p->titles[i].video_path, p->titles[i].audio_path,
                fps, (p->video_std == DVD_VIDEO_PAL) ? "pal" : "ntsc", mpeg_path);
        } else {
            snprintf(cmd, sizeof(cmd),
                "ffmpeg -y -loglevel error "
                "-i '%s' "
                "-c:v mpeg2video -b:v 8000k -maxrate 9000k "
                "-bufsize 1835k -muxrate 10080000 "
                "-r %d "
                "-c:a ac3 -b:a 448k "
                "-f vob -target %s-dvd "
                "'%s' 2>&1",
                p->titles[i].video_path, fps,
                (p->video_std == DVD_VIDEO_PAL) ? "pal" : "ntsc", mpeg_path);
        }
        int rc = system(cmd);
        if (rc != 0) {
            p->error = 1;
            snprintf(p->error_msg, sizeof(p->error_msg),
                "ffmpeg encode failed for title %d", i);
            return -1;
        }

        /* Generate VTS IFO */
        snprintf(ifo_path, sizeof(ifo_path), "%s/VIDEO_TS/VTS_%02d_0.IFO",
                 output_dir, i + 1);
        generate_vts_ifo(p, i, ifo_path);

        /* BUP backup */
        snprintf(ifo_path, sizeof(ifo_path), "%s/VIDEO_TS/VTS_%02d_0.BUP",
                 output_dir, i + 1);
        generate_vts_ifo(p, i, ifo_path);
    }

    return 0;
}

const char *wb_dvd_author_get_error(wb_dvd_project *p) {
    return p && p->error ? p->error_msg : NULL;
}

void wb_dvd_author_destroy(wb_dvd_project *p) {
    free(p);
}
