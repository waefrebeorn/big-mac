
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "wbus/wbus_beatgrid.h"
#include "wbus/wbus_toolpath.h"
static float *load(const char*p,int*n){char c[2048];
 snprintf(c,sizeof c,"%s -v error -i \"%s\" -f f32le -ac 1 -ar 44100 - 2>/dev/null",
 wb_tool_path("ffmpeg"),p);
 FILE*f=popen(c,"r");if(!f)return NULL;size_t cap=1<<20;float*b=malloc(cap);size_t g=0;
 for(;;){if(g+4096>cap/4){cap*=2;b=realloc(b,cap);}size_t r=fread((char*)b+g,1,4096,f);if(!r)break;g+=r;}
 pclose(f);*n=g/4;return b;}
int main(int c,char**v){int n=0;float*m=load(v[1],&n);
 wb_beat_analysis a; wb_beat_analyze(m,n,44100,&a);
 printf("bpm=%.2f comb=%.4f cmlt=%.4f phase=%.4f octave=%.4f boundary=%d verdict=%d\n",
  a.bpm,a.comb_peak,a.cmlt,a.phase_ratio,a.octave_margin,a.boundary_lock,a.verdict);
 return 0;}
