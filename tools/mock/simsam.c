/* A simulated SAM9407 that really plays: the card memory is kept, the voices run (linear interpolation that reads the word behind the loop end, like the real card;
 * VOI_MEM on a running voice takes start, loop and end at once; GET_POS answers the position), sim_advance(n) renders n output samples.
 * Used with: gcc -DSIMCARD ... src/itplay.c tools/mock/simsam.c   (a song then plays at once, no waiting; SIMWAV=file.wav gets the result). GPL-3.0-or-later */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include "sam9407.h"
#define MEMW 0x1100000u
typedef struct { int open, cross, started, vol, ml, mr, pitch; uint32_t st, ls, le; double pos; } VV;
static VV v[64]; static uint16_t *mem; static long ncmd, nstart, nlive, nbank; static int16_t *out; static size_t nout, capout;
static double jit_acc; static unsigned rs = 12345;
static double debt; static long cmd_rendered; static void render(int n);
static void cost(double us){ debt += us * 44100e-6; int k = (int)debt; if (k > 0) { render(k); cmd_rendered += k; debt -= k; } }      /* a command takes time on the bus: the card plays on meanwhile (SIMBYTEUS microseconds per byte, default 15) */
static double byteus(void){ static double b = -1; if (b < 0) { const char *e = getenv("SIMBYTEUS"); b = e ? atof(e) : 15; } return b; }
double sim_clock(void){ return (double)(nout / 2) / 44100.0; }
static void ensure(void) { if (!mem) mem = calloc(MEMW + 64, 2); }
int sam_init(int b){ensure();return 0;} int sam_probe(int b){return 1;} int sam_find(void){return 0x320;} int sam_ctl(int c){return 0;} int sam_dat(int d){return 0;} int sam_get(void){return 0;} void sam_drain(void){}
int sam_wr(uint32_t a, const uint16_t *s, int n){ ensure(); cost(n * 1.0 + 40); if (a + n > MEMW) return -1; memcpy(mem + a, s, (size_t)n * 2); return 0; }
int sam_rd(uint32_t a, uint16_t *d, int n){ ensure(); memcpy(d, mem + a, (size_t)n * 2); return 0; }
int sam_voice_open(int vn){ int c = (vn & 0x80) != 0; vn &= 0x7F; v[vn].open = 1; v[vn].cross = c; return 0; }
int sam_voice_close(int vn){ vn &= 0x7F; memset(&v[vn], 0, sizeof v[vn]); return 0; }
int sam_voice_stop(int vn){ ncmd++; cost(2 * byteus()); v[vn].started = 0; return 0; }
int sam_voice_mem(int vn, int f, uint32_t s, uint32_t l, uint32_t e){ if (getenv("SIMTRACE")) fprintf(stderr, "T %.3f v%d MEM start %u loop %u end %u%s\n", (double)nout / 2 / 44100, vn, s - 0x100000, l - 0x100000, e - 0x100000, v[vn].started ? " (running)" : ""); ncmd++; cost(14 * byteus()); if (v[vn].started) { if ((s >> 18) != (v[vn].st >> 18)) nbank++; } v[vn].st = s; v[vn].ls = l; v[vn].le = e; if (v[vn].started) { if ((s >> 18) != (v[vn].st >> 18) || (l >> 18) != (s >> 18) || (e - 1 >> 18) != (s >> 18)) nbank++; v[vn].pos = s; nlive++; } return 0; }
int sam_voice_vol(int vn, int x){ ncmd++; cost(3 * byteus()); v[vn].vol = x; return 0; }
int sam_voice_main(int vn, int r, int l){ ncmd++; cost(4 * byteus()); v[vn].mr = r; v[vn].ml = l; return 0; }
int sam_voice_aux(int vn, int r, int l){ ncmd++; return 0; }
int sam_voice_pitch(int vn, int p){ ncmd++; cost(4 * byteus()); v[vn].pitch = p; return 0; }
int sam_voice_start(int vn){ ncmd++; cost(2 * byteus()); nstart++; v[vn].started = 1; v[vn].pos = v[vn].st; return 0; }
int sam_voice_filter(int vn, int q, int f){ return 0; }
int sam_voice_pos(int vn, uint32_t *w){ cost(7 * byteus()); *w = (uint32_t)v[vn].pos; return 0; }
int sam_voice_posraw(int vn, int *b){ cost(7 * byteus()); uint32_t p = (uint32_t)v[vn].pos; b[0] = 0; b[1] = p >> 18; b[2] = p & 255; b[3] = (p >> 8) & 255; b[4] = (p >> 16) & 3; return 0; }
static void render(int n){
    if (nout + (size_t)n * 2 > capout) { capout = capout ? capout * 2 : 1 << 22; while (nout + (size_t)n * 2 > capout) capout *= 2; out = realloc(out, capout * 2); }
    for (int k = 0; k < n; k++) {
        double l = 0, r = 0;
        for (int i = 0; i < 64; i++) if (v[i].started) {
            VV *q = &v[i]; uint32_t ip = (uint32_t)q->pos; double fr = q->pos - ip;
            if (ip >= MEMW) { fprintf(stderr, "sim: voice %d runs out of the memory: pos %.0f st %u ls %u le %u pitch %d\n", i, q->pos, q->st, q->ls, q->le, q->pitch); exit(3); }
            double a = (int16_t)mem[ip] / 32768.0, b = (int16_t)mem[ip + 1] / 32768.0, s = a + (b - a) * fr;
            l += s * (q->vol / 255.0) * (q->ml / 255.0); r += s * (q->vol / 255.0) * (q->mr / 255.0);
            q->pos += q->pitch / 1024.0; if (q->pos >= q->le) q->pos = q->ls + (q->pos - q->le);
        }
        int x = (int)lround(l * 32767.0), y = (int)lround(r * 32767.0);
        out[nout++] = (int16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x); out[nout++] = (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
    }
}
void sim_advance(int n){
    const char *j = getenv("SIMJITTER"); if (j) { rs = rs * 1103515245u + 12345u; double e = (((int)((rs >> 16) % 2001) - 1000) / 1000.0) * atof(j); double t = jit_acc + e; jit_acc = -e; n += (int)lround(t); if (n < 1) n = 1; }    /* the card clock against the PC: +-SIMJITTER samples per tick, zero sum */
    int todo = n - (int)cmd_rendered; if (todo > 0) { render(todo); cmd_rendered = 0; } else cmd_rendered = -todo;      /* what the commands of this tick already played counts */
}

__attribute__((destructor)) static void fin(void){
    fprintf(stderr, "sim: %ld commands, %ld starts, %ld live VOI_MEM, %ld of them change the bank\n", ncmd, nstart, nlive, nbank);
    const char *fn = getenv("SIMWAV"); if (!fn || !out) return;
    FILE *f = fopen(fn, "wb"); if (!f) return;
    uint32_t dl = (uint32_t)(nout * 2), rate = 44100, br = rate * 4, rl = 36 + dl; uint16_t fmt = 1, ch = 2, ba = 4, bits = 16; uint32_t sixteen = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&rl, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&sixteen, 4, 1, f); fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&dl, 4, 1, f); fwrite(out, 2, nout, f); fclose(f);
}
