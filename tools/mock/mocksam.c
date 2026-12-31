#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "sam9407.h"
typedef struct { int cross, open, started, mem, vol, main, pitch; uint32_t st, ls, le; } VV;
static VV v[64]; long ncmd, nstart, nbad, maxpitch, minpitch = 1 << 30; uint32_t memend;
#define BAD(x) do { nbad++; if (nbad < 10) fprintf(stderr, "BAD: %s (voice %d)\n", x, vn); } while (0)
int sam_init(int b){return 0;} int sam_probe(int b){return 1;} int sam_find(void){return 0x320;} int sam_ctl(int c){return 0;} int sam_dat(int d){return 0;} int sam_get(void){return 0;} void sam_drain(void){}
int sam_wr(uint32_t a,const uint16_t*s,int n){ if (a+n>memend) memend=a+n; return 0; } int sam_rd(uint32_t a,uint16_t*d,int n){return 0;}
int sam_voice_open(int vn){ int c=(vn&0x80)!=0; vn&=0x7F; v[vn].open=1; v[vn].cross=c; return 0; } int sam_voice_close(int vn){ vn&=0x7F; memset(&v[vn],0,sizeof v[vn]); return 0; }
int sam_voice_stop(int vn){ ncmd++; if(!v[vn].open)BAD("stop unopened"); memset(&v[vn].started,0,sizeof(VV)-offsetof(VV,started)); return 0; }
int sam_voice_mem(int vn,int f,uint32_t s,uint32_t l,uint32_t e){ ncmd++; if(!v[vn].open)BAD("mem unopened"); if(v[vn].started)BAD("mem while started");
  if (f!=0) BAD("format"); if (s>=memend+8||l>e||e>memend+8) BAD("address"); if (!v[vn].cross && (s>>18)!=((e-1)>>18) && s < l) BAD("sample spans banks"); v[vn].mem=1; v[vn].st=s; v[vn].ls=l; v[vn].le=e; return 0; }
int sam_voice_vol(int vn,int x){ ncmd++; if(x<0||x>255)BAD("vol range"); v[vn].vol=1; return 0; }
int sam_voice_main(int vn,int r,int l){ ncmd++; if(r<0||r>255||l<0||l>255)BAD("main range"); v[vn].main=1; return 0; }
int sam_voice_aux(int vn,int r,int l){ ncmd++; return 0; }
int sam_voice_pitch(int vn,int p){ ncmd++; if(p<1||p>0xFFFF)BAD("pitch range"); if(p>maxpitch)maxpitch=p; if(p<minpitch)minpitch=p; v[vn].pitch=1; return 0; }
int sam_voice_start(int vn){ ncmd++; nstart++; if(!v[vn].mem||!v[vn].vol||!v[vn].main||!v[vn].pitch)BAD("start without parameters"); v[vn].started=1; return 0; }
int sam_voice_filter(int vn,int q,int f){return 0;} int sam_voice_pos(int vn,uint32_t*w){return 0;}
__attribute__((destructor)) static void rep(void){ fprintf(stderr,"mock: %ld commands, %ld starts, %ld bad, pitch %ld..%ld, card memory top %lu words\n",ncmd,nstart,nbad,minpitch,maxpitch,(unsigned long)memend); }
