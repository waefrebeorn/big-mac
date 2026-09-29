
#include <stdio.h>
#include "wbus/wbus_samplelib.h"
int main(void){
  const wb_slib_entry *a = wb_slib_find(WB_SLIB_AUDIO, "definitely_no_such_character_xyz", 0, 0);
  printf("find(unknown, 0, 0)   = %p\n", (void*)a);
  const wb_slib_entry *b = wb_slib_find(WB_SLIB_AUDIO, "definitely_no_such_character_xyz", 0, 7);
  printf("find(unknown, 0, 7)   = %p\n", (void*)b);
  const wb_slib_entry *c = wb_slib_find(WB_SLIB_AUDIO, "", 0, 0);
  printf("find(empty char)      = %p\n", (void*)c);
  const wb_slib_entry *d = wb_slib_find(WB_SLIB_AUDIO, "zzz_no_match_zzz", 0, 3);
  printf("find(unknown, 0, 3)   = %p\n", (void*)d);
  return 0;
}
