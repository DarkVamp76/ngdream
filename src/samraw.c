/* Dumps raw GET_POS bytes for a playing voice at several pitches. */
#include <stdio.h>
#include <stdlib.h>
#include <pc.h>
#include <time.h>
#include "sam9407.h"
#define LEN 60000u
#define WBASE 0x100000u
static double now(void) { return (double)uclock() / UCLOCKS_PER_SEC; }
static int raw(int v, int *b) {
    if (sam_ctl(0x5C) || sam_dat(v)) return -1;
    for (int i = 0; i < 4; i++) { b[i] = sam_get(); if (b[i] < 0) { sam_drain(); return -1; } }
    return 0;
}
int main(int argc, char **argv) {
    int base = argc > 1 ? (int)strtol(argv[1], 0, 16) : 0x320;
    if (sam_init(base)) { printf("no card\n"); return 1; }
    uint16_t *buf = malloc(LEN * 2);
    for (unsigned i = 0; i < LEN; i++) buf[i] = (uint16_t)(int16_t)(((i % 128) < 64) ? 1500 : -1500);
    if (sam_wr(WBASE, buf, LEN)) { printf("write failed\n"); return 1; }
    sam_voice_open(0);
    int pit[3] = {0x400, 0x800, 0x200};
    for (int k = 0; k < 3; k++) {
        sam_voice_stop(0);
        sam_voice_mem(0, 0, WBASE, WBASE, WBASE + LEN - 8);
        sam_voice_vol(0, 0x10); sam_voice_main(0, 0x40, 0x40); sam_voice_aux(0, 0, 0);
        sam_voice_pitch(0, pit[k]);
        sam_voice_start(0);
        double t0 = now();
        printf("pitch %04X\n", pit[k]);
        for (int n = 0; n < 8; n++) {
            double t1 = now(); while (now() - t1 < 0.1) ;
            int b[4];
            if (raw(0, b)) { printf(" read failed\n"); return 1; }
            printf(" t=%.3f  %02X %02X %02X %02X\n", now() - t0, b[0], b[1], b[2], b[3]);
        }
    }
    sam_voice_stop(0); sam_voice_close(0);
    return 0;
}
