/* TFUP: how does the SAM9407 play a short loop at a low pitch step (the TFMX drums play at steps of 0.15 to 0.5)? GPL-3.0-or-later
 * Four tones of 4 seconds, 0.5 s of silence between them. Each is a single cycle sine loop with one guard word behind the loop end.
 *   1: 32 word cycle, pitch step 0.168 (231 Hz)     2: 32 word cycle, pitch step 1.0 (1378 Hz)
 *   3:  8 word cycle, pitch step 0.168 (926 Hz)     4:  8 word cycle, pitch step 1.0 (5512 Hz)
 * With the spectrum of a recording the kind of interpolation shows: tone 3 has an image at 6483 Hz (-34 dB with linear interpolation, -17 dB with none). usage: TFUP [port=320] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dos.h>
#include <time.h>
#include "sam9407.h"
#define W 0x100000u
static double now(void) { return (double)uclock() / UCLOCKS_PER_SEC; }
static void wait(double s) { double t = now(); while (now() - t < s) ; }
int main(int argc, char **argv) {
    int base = argc > 1 ? (int)strtol(argv[1], 0, 16) : 0x320;
    printf("TFUP, SAM9407 at %03X\n", base);
    if (sam_init(base)) { printf("card does not answer\n"); return 1; }
    if (sam_voice_open(0)) { printf("open failed\n"); return 1; }
    static const int N[4] = { 32, 32, 8, 8 }, P[4] = { 172, 1024, 172, 1024 };
    for (int k = 0; k < 4; k++) {
        uint16_t blk[40]; int n = N[k];
        for (int i = 0; i <= n; i++) blk[i] = (uint16_t)(int16_t)lround(12000.0 * sin(6.283185307 * (i % n) / n));
        uint32_t a = W + 0x10000 + k * 0x100;
        if (sam_wr(a, blk, n + 1)) { printf("write failed\n"); return 1; }
        printf("tone %d: %d word cycle, pitch %d (step %.3f) -> %.0f Hz\n", k + 1, n, P[k], P[k] / 1024.0, 44100.0 * P[k] / 1024.0 / n);
        if (sam_voice_mem(0, 0, a, a, a + n) || sam_voice_vol(0, 0x80) || sam_voice_main(0, 0x80, 0x80) || sam_voice_aux(0, 0, 0) || sam_voice_pitch(0, P[k]) || sam_voice_start(0)) { printf("voice command timeout\n"); return 1; }
        wait(4.0); sam_voice_stop(0); wait(0.5);
    }
    sam_voice_close(0);
    printf("done\n");
    return 0;
}
