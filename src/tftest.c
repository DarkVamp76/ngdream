/* TFTEST: two questions about the SAM9407 voices, asked to the real card. GPL-3.0-or-later
 *  A (measured, no ears): does VOI_MEM on a RUNNING voice take the new start / loop / end at once (GET_POS shows it)?
 *  B (audible): a 32 sample single cycle loop, once with garbage behind the loop end, once with a copy of the loop start behind it (guard).
 *     If the card interpolates over the loop end, the first one buzzes and the second one is a clean tone.
 * The results of A are also written to TFTEST.TXT. usage: TFTEST [port=320] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dos.h>
#include <time.h>
#include <pc.h>
#include "sam9407.h"
#define W 0x100000u
static double now(void) { return (double)uclock() / UCLOCKS_PER_SEC; }
static FILE *lf;
static void out(const char *f, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static void out(const char *f, ...) { char b[200]; va_list ap; va_start(ap, f); vsnprintf(b, sizeof b, f, ap); va_end(ap); fputs(b, stdout); if (lf) fputs(b, lf); }
static int prm(int v, int pitch) { return sam_voice_vol(v, 0x80) || sam_voice_main(v, 0x80, 0x80) || sam_voice_aux(v, 0, 0) || sam_voice_pitch(v, pitch); }
static void wait(double s) { double t = now(); while (now() - t < s) ; }
static char pb[40];
static const char *pos(int v) { int b[5]; if (sam_voice_posraw(v, b)) return "read error"; sprintf(pb, "%02X %02X %02X %02X %02X", b[0], b[1], b[2], b[3], b[4]); return pb; }
int main(int argc, char **argv) {
    int base = argc > 1 ? (int)strtol(argv[1], 0, 16) : 0x320;
    lf = fopen("TFTEST.TXT", "w");
    out("TFTEST, SAM9407 at %03X\n", base);
    if (sam_init(base)) { out("card does not answer\n"); return 1; }
    uint16_t *buf = malloc(65536 * 2); if (!buf) return 1;
    for (unsigned i = 0; i < 65536; i++) buf[i] = (uint16_t)(int16_t)(i < 60000 ? (int)i - 30000 : 0);      /* a ramp: the position can be read from the value too */
    if (sam_wr(W, buf, 60000)) { out("write failed\n"); return 1; }
    if (sam_voice_open(0)) { out("open failed\n"); return 1; }
    /* ---- A: VOI_MEM while the voice runs ---- */
    out("\nA: VOI_MEM on a running voice (raw GET_POS answer bytes; the sample starts at bank 4 offset 0; start 2000 = 07D0h)\n");
    if (sam_voice_mem(0, 0, W + 2000, W, W + 40000) || prm(0, 0x400) || sam_voice_start(0)) { out("voice command timeout\n"); return 1; }
    wait(0.05); for (int i = 0; i < 4; i++) { out("  running: raw %s\n", pos(0)); wait(0.02); }
    out("  -> VOI_MEM(start 10000, loop 5000, end 12000) without stop\n");
    if (sam_voice_mem(0, 0, W + 10000, W + 5000, W + 12000)) { out("voice command timeout\n"); return 1; }
    for (int i = 0; i < 8; i++) { wait(0.012); out("  +%2d ms: raw %s\n", (i + 1) * 12, pos(0)); }
    out("  (start taken at once: the first value is near 10000; old path ignored: about 5000 more than before; end 12000 taken: the values stay between 5000 and 12000)\n");
    sam_voice_stop(0);
    /* ---- B: loop end interpolation ---- */
    out("\nB: listen. Three tones of 3 seconds, a 32 sample single cycle loop:\n");
    uint16_t cyc[32], junk[64];
    for (int i = 0; i < 32; i++) cyc[i] = (uint16_t)(int16_t)lround(9000.0 * sin(6.283185307 * i / 32));
    srand(7); for (int i = 0; i < 64; i++) junk[i] = (uint16_t)(int16_t)((rand() % 24000) - 12000);
    for (int k = 0; k < 3; k++) {
        uint32_t a = W + 0x10000 + k * 0x200;
        uint16_t blk[32 + 64]; memcpy(blk, cyc, sizeof cyc);
        if (k == 1) memcpy(blk + 32, cyc, 16 * 2), memset(blk + 48, 0, 48 * 2); else memcpy(blk + 32, junk, 64 * 2);   /* 0 and 2: garbage behind the end, 1: a copy of the loop start (guard) */
        if (sam_wr(a, blk, 96)) { out("write failed\n"); return 1; }
        out("  tone %d: %s\n", k + 1, k == 1 ? "guard behind the loop end (copy of the loop start)" : "garbage behind the loop end");
        if (sam_voice_mem(0, 0, a, a, a + 32) || prm(0, 0x200) || sam_voice_start(0)) { out("voice command timeout\n"); return 1; }
        wait(3.0); sam_voice_stop(0); wait(0.4);
    }
    out("Which of the three is clean: 1, 2 or 3? (2 is the guard)\n");
    sam_voice_close(0);
    if (lf) fclose(lf);
    return 0;
}
