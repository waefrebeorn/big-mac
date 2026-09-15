/* wb_ytpmv_director.c — YTPMV Video Director for Big Mac.
 * Takes segmented audio samples + MIDI events and produces a properly
 * edited video with rhythmic cutting, effects, and beat-sync.
 *
 * Usage: wb_ytpmv_director <config.csv> <output.mp4>
 *
 * config.csv format:
 *   character,video_path,root_midi
 *   brian,brian_09s.mov,81
 *   monkey,monkey_woo_1s.mov,83
 *   ted,ted_pizza_61s.mov,83
 *   bottle,bottle_explosion_53s.mp4,67
 *
 *   events
 *   72,0.0,0.15,100,brian
 *   77,0.15,0.15,100,monkey
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>

#define MAX_CHARS 8
#define MAX_EVENTS 16384

typedef struct {
    char name[64];
    char video_path[256];
    int root_midi;
} ytpmv_char_t;

typedef struct {
    int note;
    float start, dur, vel;
    int char_idx;
} ytpmv_event_t;

static ytpmv_char_t chars[MAX_CHARS];
static int n_chars = 0;
static ytpmv_event_t events[MAX_EVENTS];
static int n_events = 0;

static int find_char(const char *name) {
    for (int i = 0; i < n_chars; i++)
        if (strcmp(chars[i].name, name) == 0) return i;
    return -1;
}

static int parse_config(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    
    char line[1024];
    int section = 0;
    
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n")] = 0;
        if (line[0] == '#' || line[0] == '\0') continue;
        
        if (strcmp(line, "events") == 0) {
            section = 1;
            continue;
        }
        
        if (section == 0) {
            if (n_chars >= MAX_CHARS) continue;
            char name[64], video[256];
            int midi;
            if (sscanf(line, "%[^,],%[^,],%d", name, video, &midi) == 3) {
                strncpy(chars[n_chars].name, name, 63);
                strncpy(chars[n_chars].video_path, video, 255);
                chars[n_chars].root_midi = midi;
                n_chars++;
                printf("  Character: %s (MIDI %d) -> %s\n", name, midi, video);
            }
        } else {
            if (n_events >= MAX_EVENTS) continue;
            char char_name[64];
            int note; float start, dur, vel;
            if (sscanf(line, "%d,%f,%f,%f,%[^,]", &note, &start, &dur, &vel, char_name) >= 4) {
                int ci = find_char(char_name);
                if (ci < 0) {
                    /* Default to first character */
                    ci = 0;
                }
                events[n_events].note = note;
                events[n_events].start = start;
                events[n_events].dur = dur;
                events[n_events].vel = vel > 0 ? vel : 100;
                events[n_events].char_idx = ci;
                n_events++;
            }
        }
    }
    fclose(f);
    return 0;
}

/* Generate ffmpeg filter for a video segment */
static void build_segment_filter(ytpmv_char_t *ch, float dur, int effect,
                                  char *buf, int bufsize) {
    /* Source trim (use full clip, loop if needed) */
    char trim[256];
    snprintf(trim, 256, "trim=0:%.3f,setpts=PTS-STARTPTS", 10.0f); /* long trim for looping */
    
    char effect_filter[512];
    switch (effect) {
        case 0: /* normal */
            snprintf(effect_filter, 512, "%s", trim);
            break;
        case 1: /* reverse */
            snprintf(effect_filter, 512, "%s,reverse", trim);
            break;
        case 2: /* fast (2x) */
            snprintf(effect_filter, 512, "%s,setpts=PTS*0.5", trim);
            break;
        case 3: /* slowmo (0.5x) */
            snprintf(effect_filter, 512, "%s,setpts=PTS*2.0", trim);
            break;
        case 4: /* stutter */
            snprintf(effect_filter, 512, "trim=0:0.03,setpts=PTS-STARTPTS,loop=%d:size=1",
                     (int)(dur / 0.03f) + 1);
            break;
        case 5: /* zoom pulse */
            snprintf(effect_filter, 512, "%s,zoompan=z='1+0.3*sin(on*3.14159/30)':x='iw/2-(iw/zoom/2)':y='ih/2-(ih/zoom/2)':d=1", trim);
            break;
        default:
            snprintf(effect_filter, 512, "%s", trim);
            break;
    }
    
    /* Full filter: trim -> effect -> scale -> color */
    snprintf(buf, bufsize,
             "%s,scale=480:480:force_original_aspect_ratio=decrease,"
             "pad=480:480:(ow-iw)/2:(oh-ih)/2,"
             "hue=s=1.3,format=yuv420p",
             effect_filter);
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <config.csv> <output.mp4>\n", argv[0]);
        fprintf(stderr, "\nConfig format:\n");
        fprintf(stderr, "  character,video_path,root_midi\n");
        fprintf(stderr, "  brian,brian.mov,81\n");
        fprintf(stderr, "  events\n");
        fprintf(stderr, "  72,0.0,0.15,100,brian\n");
        return 1;
    }
    
    printf("YTPMV Video Director\n");
    printf("Parsing config: %s\n", argv[1]);
    
    if (parse_config(argv[1]) != 0) {
        fprintf(stderr, "Cannot open %s\n", argv[1]);
        return 1;
    }
    
    printf("  %d characters, %d events\n", n_chars, n_events);
    
    if (n_chars == 0 || n_events == 0) {
        fprintf(stderr, "No characters or events defined\n");
        return 1;
    }
    
    /* Sort events by start time */
    for (int i = 0; i < n_events - 1; i++)
        for (int j = i + 1; j < n_events; j++)
            if (events[j].start < events[i].start) {
                ytpmv_event_t tmp = events[i];
                events[i] = events[j];
                events[j] = tmp;
            }
    
    /* Calculate total duration */
    float total_dur = 0;
    for (int i = 0; i < n_events; i++) {
        float end = events[i].start + events[i].dur;
        if (end > total_dur) total_dur = end;
    }
    total_dur += 0.5f;
    printf("  Total duration: %.1fs\n", total_dur);
    
    /* Generate video segments using ffmpeg */
    printf("Generating video segments...\n");
    
    const int batch_size = 25;
    int n_batches = (n_events + batch_size - 1) / batch_size;
    char **batch_files = malloc(n_batches * sizeof(char*));
    
    int seg_per_batch = 0;
    int batch_idx = 0;
    FILE *concat_list = NULL;
    char list_path[] = "/tmp/ytpmv_concat_XXXXXX";
    int list_fd = mkstemp(list_path);
    if (list_fd < 0) { fprintf(stderr, "Cannot create temp file\n"); return 1; }
    close(list_fd);
    
    concat_list = fopen(list_path, "w");
    
    for (int i = 0; i < n_events; i++) {
        /* Start new batch if needed */
        if (seg_per_batch == 0) {
            char cmd[4096] = {0};
            strcat(cmd, "ffmpeg -y ");
            
            /* Add inputs for this batch */
            int batch_start = i;
            int batch_end = i + batch_size;
            if (batch_end > n_events) batch_end = n_events;
            
            /* Collect unique inputs */
            int used_input[MAX_CHARS];
            memset(used_input, 0, sizeof(used_input));
            for (int j = batch_start; j < batch_end; j++) {
                used_input[events[j].char_idx] = 1;
            }
            for (int c = 0; c < n_chars; c++) {
                if (used_input[c]) {
                    char input[512];
                    snprintf(input, 512, " -i \"%s\"", chars[c].video_path);
                    strcat(cmd, input);
                }
            }
            
            /* Build filter complex */
            strcat(cmd, " -filter_complex \"");
            
            int filter_idx = 0;
            for (int j = batch_start; j < batch_end; j++) {
                /* Determine effect based on velocity and position */
                int effect = 0;
                if (events[j].vel > 110) effect = 5; /* zoom on loud notes */
                else if (j % 7 == 0) effect = 1;     /* reverse every 7th */
                else if (j % 11 == 0) effect = 4;    /* stutter every 11th */
                else if (j % 5 == 0) effect = 2;     /* fast every 5th */
                
                char vf_buf[2048];
                /* Map event to correct input index */
                int input_idx = 0;
                for (int c = 0; c < events[j].char_idx; c++)
                    if (used_input[c]) input_idx++;
                
                build_segment_filter(&chars[events[j].char_idx], events[j].dur,
                                   effect, vf_buf, sizeof(vf_buf));
                
                char filter[4096];
                snprintf(filter, 4096,
                    "[%d:v]%s[v%05d];",
                    input_idx, vf_buf, j);
                strcat(cmd, filter);
                filter_idx++;
            }
            
            /* Concat all segments in this batch */
            strcat(cmd, "=\"");
            for (int j = batch_start; j < batch_end; j++) {
                char seg[64];
                snprintf(seg, 64, "[v%05d]", j);
                strcat(cmd, seg);
            }
            char concat[256];
            snprintf(concat, 256,
                "concat=n=%d:v=1:a=0[vout]\" -map \"[vout]\" -r 30 -c:v libx264 "
                "-preset ultrafast -pix_fmt yuv420p -an ",
                batch_end - batch_start);
            strcat(cmd, concat);
            
            char batch_path[256];
            snprintf(batch_path, 256, "/tmp/ytpmv_batch_%03d.mp4", batch_idx);
            strcat(cmd, batch_path);
            strcat(cmd, " 2>&1 | tail -1");
            
            printf("  Batch %d: events %d-%d\n", batch_idx, batch_start, batch_end - 1);
            int ret = system(cmd);
            
            if (ret == 0) {
                fprintf(concat_list, "file '%s'\n", batch_path);
            } else {
                fprintf(stderr, "  Batch %d failed\n", batch_idx);
            }
            
            batch_idx++;
        }
        
        seg_per_batch++;
        if (seg_per_batch >= batch_size) seg_per_batch = 0;
    }
    fclose(concat_list);
    
    /* Final concat */
    printf("Concatenating batches...\n");
    char final_cmd[1024];
    snprintf(final_cmd, 1024,
        "ffmpeg -y -f concat -safe 0 -i \"%s\" -c copy -r 30 \"%s\" 2>&1 | tail -1",
        list_path, argv[2]);
    int ret = system(final_cmd);
    
    if (ret == 0) {
        printf("Done! Output: %s\n", argv[2]);
    } else {
        fprintf(stderr, "Final concat failed\n");
        return 1;
    }
    
    free(batch_files);
    return 0;
}
