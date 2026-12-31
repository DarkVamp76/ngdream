/* Symbols of the desktop player that the IT engine references (3D stems, mute mask); not used by the DOS player. */
#include "../core/core.h"
unsigned long long xplay_mute;
float xxm_stem_ring[12][XXM_STEMN]; volatile unsigned xxm_stem_w; volatile int xxm_stem_n, xxm_stem_rest; void *volatile xxm_stem_owner;
signed char xxm_stem_map[64]; volatile int xxm_stem_next;
int xxm_stem_n_for(const void *p) { (void)p; return 0; }
void xxm_stem_reset(void) {}
