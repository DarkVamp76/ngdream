/* Dream SAM9407 (Terratec EWS64) access from DOS, DJGPP. GPL-3.0-or-later. */
#include <pc.h>
#include <string.h>
#include "sam9407.h"

static int base = 0x320;

static int wait_rf(void) { for (long i = 0; i < 3000000; i++) if (!(inportb(base + 1) & 0x40)) return 0; return -1; }
static int wait_te(void) { for (long i = 0; i < 3000000; i++) if (!(inportb(base + 1) & 0x80)) return 0; return -1; }

int sam_ctl(int c) { if (wait_rf()) return -1; outportb(base + 1, (unsigned char)c); return 0; }
int sam_dat(int d) { if (wait_rf()) return -1; outportb(base, (unsigned char)d); return 0; }
int sam_get(void) { if (wait_te()) return -1; return inportb(base); }
void sam_drain(void) { for (int i = 0; i < 64; i++) { if (inportb(base + 1) & 0x80) break; (void)inportb(base); } }

int sam_probe(int b) { int ff = 0; for (int i = 0; i < 8; i++) if (inportb(b + 1) == 0xFF) ff++; return ff < 8; }

int sam_find(void) {        /* read only: the idle status of the SAM9407 is B0h (measured); returns the base port, 0 = none of 300..340 looks like it */
    static const int cand[5] = { 0x320, 0x300, 0x310, 0x330, 0x340 };
    for (int i = 0; i < 5; i++) { int ok = 1; for (int k = 0; k < 8; k++) if (inportb(cand[i] + 1) != 0xB0) ok = 0; if (ok) return cand[i]; }
    return 0;
}

int sam_init(int b) {
    base = b; sam_drain();
    if (sam_ctl(0x3F)) return -1;
    if (sam_get() != 0xFE) return -2;
    sam_drain();
    return 0;
}

static int hdr(int ctl, uint32_t a, int n) {
    if (sam_ctl(ctl)) return -1;
    for (int i = 0; i < 4; i++) if (sam_dat((a >> (8 * i)) & 255)) return -1;
    if (sam_dat(n & 255) || sam_dat((n >> 8) & 255)) return -1;
    return sam_get() == 0xAC ? 0 : -3;
}

int sam_wr(uint32_t a, const uint16_t *src, int n) {
    while (n > 0) {
        int k = n > 4096 ? 4096 : n, room = 0x10000 - (int)(a & 0xFFFF);
        if (k > room) k = room;
        if (hdr(1, a, k)) return -1;
        outportsw(base + 2, src, k);
        a += k; src += k; n -= k;
    }
    sam_drain();
    return 0;
}

int sam_rd(uint32_t a, uint16_t *dst, int n) {
    while (n > 0) {
        int k = n > 4096 ? 4096 : n, room = 0x10000 - (int)(a & 0xFFFF);
        if (k > room) k = room;
        if (hdr(2, a, k)) return -1;
        inportsw(base + 2, dst, k);
        a += k; dst += k; n -= k;
    }
    sam_drain();
    return 0;
}

static int c1(int ctl, int v) { return sam_ctl(ctl) || sam_dat(v) ? -1 : 0; }
int sam_voice_open(int v)  { return c1(0x52, v); }
int sam_voice_close(int v) { return c1(0x53, v); }
int sam_voice_start(int v) { return c1(0x54, v); }
int sam_voice_stop(int v)  { return c1(0x55, v); }
static int off3(uint32_t w) { return sam_dat(w & 255) || sam_dat((w >> 8) & 255) || sam_dat((w >> 16) & 3); }
int sam_voice_mem(int v, int fmt, uint32_t s, uint32_t l, uint32_t e) {
    if (c1(0x5B, v) || sam_dat(fmt)) return -1;
    if (sam_dat((s >> 18) & 255) || off3(s & 0x3FFFF)) return -1;
    if (sam_dat((l >> 18) & 255) || off3(l & 0x3FFFF)) return -1;
    if (sam_dat((e >> 18) & 255) || off3(e & 0x3FFFF)) return -1;
    return 0;
}
int sam_voice_vol(int v, int x)  { return c1(0x56, v) || sam_dat(x) ? -1 : 0; }
int sam_voice_main(int v, int r, int l) { return c1(0x57, v) || sam_dat(r) || sam_dat(l) ? -1 : 0; }
int sam_voice_aux(int v, int r, int l)  { return c1(0x59, v) || sam_dat(r) || sam_dat(l) ? -1 : 0; }
int sam_voice_pitch(int v, int p) { return c1(0x58, v) || sam_dat(p & 255) || sam_dat((p >> 8) & 255) ? -1 : 0; }
int sam_voice_filter(int v, int q, int fc) { return c1(0x5A, v) || sam_dat(q) || sam_dat(fc) ? -1 : 0; }
int sam_voice_posraw(int v, int *b) {      /* the 5 answer bytes as they come (for experiments) */
    if (c1(0x5C, v)) return -1;
    for (int i = 0; i < 5; i++) { b[i] = sam_get(); if (b[i] < 0) { sam_drain(); return -1; } }
    return 0;
}
int sam_voice_pos(int v, uint32_t *w) {
    int b[5];
    if (c1(0x5C, v)) return -1;
    for (int i = 0; i < 5; i++) { b[i] = sam_get(); if (b[i] < 0) { sam_drain(); return -1; } }
    /* measured on the real card (TFTEST): 00, bank, offset LSB, offset mid, offset bits 17..16 */
    *w = ((uint32_t)(b[1] & 255) << 18) | (uint32_t)b[2] | ((uint32_t)b[3] << 8) | ((uint32_t)(b[4] & 3) << 16);
    return 0;
}
