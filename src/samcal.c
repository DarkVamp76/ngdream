/* Measures the real sample rate of the SAM9407 voice engine at pitch 0x400 (and 0x800), using GET_POS and the PC clock. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dos.h>
#include <time.h>
#include <pc.h>
#include "sam9407.h"

#define LEN 60000u
#define WBASE 0x100000u        /* bank 4, offset 0 (free RAM on the EWS64S) */

static double now(void) { return (double)uclock() / UCLOCKS_PER_SEC; }

static int measure(int v, int pitch, double *rate) {
    if (sam_voice_stop(v)) return -1;
    if (sam_voice_mem(v, 0, WBASE, WBASE, WBASE + LEN - 8)) return -1;
    if (sam_voice_vol(v, 0x10) || sam_voice_main(v, 0x40, 0x40) || sam_voice_aux(v, 0, 0) || sam_voice_pitch(v, pitch)) return -1;
    if (sam_voice_start(v)) return -1;
    double t0 = now(); uint32_t p0; uint32_t last, p;
    while (now() - t0 < 0.05) ;
    if (sam_voice_pos(v, &p0)) return -1;
    double ta = now(); last = p0; double total = 0; int n = 0;
    while (now() - ta < 1.5) {
        double t1 = now(); while (now() - t1 < 0.1) ;
        if (sam_voice_pos(v, &p)) return -1;
        int d = (int)p - (int)last; if (d < 0) d += (LEN - 8);     /* the loop wrapped */
        total += d; last = p; n++;
    }
    double tb = now();
    *rate = total / (tb - ta);
    printf("  pitch %04X: %d reads, %.0f samples in %.3f s -> %.0f Hz\n", pitch, n, total, tb - ta, *rate);
    return 0;
}

int main(int argc, char **argv) {
    int base = argc > 1 ? (int)strtol(argv[1], 0, 16) : 0x320;
    printf("SAM9407 sample rate measurement, base %03X\n", base);
    if (sam_init(base)) { printf("card does not answer\n"); return 1; }
    uint16_t *buf = malloc(LEN * 2); if (!buf) return 1;
    for (unsigned i = 0; i < LEN; i++) buf[i] = (uint16_t)(int16_t)(((i % 128) < 64) ? 1500 : -1500);
    if (sam_wr(WBASE, buf, LEN)) { printf("write failed\n"); return 1; }
    printf("sample written (%u words)\n", LEN);
    if (sam_voice_open(0)) { printf("open failed\n"); return 1; }
    double r1 = 0, r2 = 0;
    if (measure(0, 0x400, &r1) || measure(0, 0x800, &r2)) { printf("voice command timeout\n"); return 1; }
    sam_voice_stop(0); sam_voice_close(0);
    printf("rate at pitch 400h: %.0f Hz (the data sheet says 37500, the init tool says 44100)\n", r1);
    printf("ratio 800h/400h: %.3f (2.000 if linear)\n", r2 / r1);
    return 0;
}
