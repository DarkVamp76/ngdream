/* A card that does nothing: for display tests of the player in DOSBox (no EWS64 there). Use with port 0 ("ITPLAY file 0"). GPL-3.0-or-later. */
#include "sam9407.h"
int sam_init(int b) { (void)b; return 0; } int sam_find(void) { return 0x320; } int sam_probe(int b) { (void)b; return 1; }
int sam_ctl(int c) { (void)c; return 0; } int sam_dat(int d) { (void)d; return 0; } int sam_get(void) { return 0; } void sam_drain(void) {}
int sam_wr(uint32_t a, const uint16_t *s, int n) { (void)a; (void)s; (void)n; return 0; } int sam_rd(uint32_t a, uint16_t *d, int n) { (void)a; (void)d; (void)n; return 0; }
int sam_voice_open(int v) { (void)v; return 0; } int sam_voice_close(int v) { (void)v; return 0; } int sam_voice_start(int v) { (void)v; return 0; } int sam_voice_stop(int v) { (void)v; return 0; }
int sam_voice_mem(int v, int f, uint32_t s, uint32_t l, uint32_t e) { (void)v; (void)f; (void)s; (void)l; (void)e; return 0; }
int sam_voice_vol(int v, int x) { (void)v; (void)x; return 0; } int sam_voice_main(int v, int r, int l) { (void)v; (void)r; (void)l; return 0; } int sam_voice_aux(int v, int r, int l) { (void)v; (void)r; (void)l; return 0; }
int sam_voice_pitch(int v, int p) { (void)v; (void)p; return 0; } int sam_voice_filter(int v, int q, int f) { (void)v; (void)q; (void)f; return 0; }
int sam_voice_pos(int v, uint32_t *w) { (void)v; *w = 0; return 0; }
