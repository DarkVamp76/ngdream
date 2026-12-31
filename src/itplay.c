/* IT player for DOS on the Terratec EWS64S (Dream SAM9407): the ngPlayer IT engine runs the tick logic,
 * the card mixes the voices in hardware. GPL-3.0-or-later.
 *
 *   ITPLAY [file.it | -] [port=320] [voices=55] [gain=0.5] [text | glide[=path\GLIDE2X.OVL]]     (no file or '-': file browser)
 *   Graphics: with GLIDE2X.OVL in the current directory (or glide=path) the play screen is drawn on a 3dfx card; 'text' forces the text screen.
 *
 * ESC quits. The card must have been initialised with the TerraTec init tool, effects off (see the project notes). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <conio.h>
#include <time.h>
#include <pc.h>
#include <dos.h>
#include <dir.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <keys.h>
#include "../core/it.h"
#include "sam9407.h"
#include "gfx.h"

#define NSLOT 192
#define TAIL 16u                 /* zero words behind every sample: one-shots loop over them */
#define BANKW 0x40000u           /* a bank is 256K words */
#define MEMEND 0x1100000u        /* 34 MB */
#define RATE 44100

typedef struct { uint32_t base, baser; int up; } SmpMem;          /* word address of the left (mono) / right data */

typedef struct {                  /* what the card voice of an engine slot was last told */
    int hw[2];                    /* card voices (-1 = none); [1] only for stereo samples */
    const ITSmp *smp; unsigned gen; double exp; uint32_t ls, le; int loop, pp;
    int vol, ml[2], mr[2], pitch;
} Slot;

static ITSong *song; static ITPlayer *pl; static SmpMem *mem;
static Slot slot[NSLOT];
static int nvoice = 55, freev[64], nfree, vmode[64];   /* vmode: 0 normal, 1 opened as cross-bank voice (samples > 256K words) */
static double gain = 0.5;
static char *was_stereo;      /* per sample: 1 = mixed down from a stereo sample, played in the centre whatever the channel pan is */

/* left / right gain the voice really gets: samples that were stereo stand in the middle (same total level) */
static void eff_gains(const ITHwVoice *h, double *gl, double *gr) {
    *gl = fabs(h->gl); *gr = fabs(h->gr);
    if (was_stereo && was_stereo[h->smp - song->smp]) { double c = (*gl + *gr) * 0.5; *gl = *gr = c; }
}

static double now(void) { return (double)uclock() / UCLOCKS_PER_SEC; }

/* ---------------- sample upload ---------------- */
static void progress(int i, int n, unsigned long kb);
static int upload(uint32_t *total_words) {
    uint32_t a = 0x100000;                     /* bank 4: free RAM on the EWS64S (map read from the card) */
    static uint16_t tmp[8192];
    int big = 0;
    mem = calloc(song->nsmp + 1, sizeof *mem);
    for (int i = 1; i <= song->nsmp; i++) {
        ITSmp *m = &song->smp[i];
        if (!m->data || !m->len) continue;
        for (int side = 0; side < (m->data2 ? 2 : 1); side++) {
            uint32_t need = m->len + TAIL;
            uint32_t room = BANKW - (a & (BANKW - 1));
            if (need > room && need <= BANKW) a = (a + BANKW - 1) & ~(BANKW - 1);   /* a sample stays inside one bank */
            if (need > BANKW) { big++; a = (a + BANKW - 1) & ~(BANKW - 1); }
            if (a + need > MEMEND) return -1;
            if (side == 0) mem[i].base = a; else mem[i].baser = a;
            const void *d = side == 0 ? m->data : m->data2;
            for (uint32_t done = 0; done < need; ) {
                uint32_t k = need - done; if (k > 8192) k = 8192;
                for (uint32_t j = 0; j < k; j++) {
                    uint32_t idx = done + j;
                    tmp[j] = idx >= m->len ? 0 : m->is16 ? ((const uint16_t *)d)[idx] : (uint16_t)((int16_t)(((const int8_t *)d)[idx] * 256));
                }
                if (sam_wr(a + done, tmp, (int)k)) return -1;
                done += k;
            }
            a += need;
        }
        mem[i].up = 1;
        progress(i, song->nsmp, (unsigned long)((a - 0x100000) * 2 / 1024));
    }
    *total_words = a - 0x100000;
    return 0;
}

/* ---------------- card voices ---------------- */
static int iscross(const ITSmp *m) { return m->len + TAIL > BANKW; }
static int hwalloc(int cross) {
    if (!nfree) return -1;
    int pick = nfree - 1;
    for (int i = nfree - 1; i >= 0; i--) if (vmode[freev[i]] == cross) { pick = i; break; }
    int v = freev[pick]; freev[pick] = freev[--nfree];
    if (vmode[v] != cross) {                  /* the mode is fixed when a voice is opened: reopen it */
        if (sam_voice_close(v) || sam_voice_open(cross ? (v | 0x80) : v)) return -2;
        vmode[v] = cross;
    }
    return v;
}
static void hwfree(int v) { sam_voice_stop(v); freev[nfree++] = v; }

static void gains(const ITHwVoice *h, int *vol, int *ml, int *mr, int stereo, int side) {
    double gl, gr; eff_gains(h, &gl, &gr); gl *= gain; gr *= gain;
    double mx = gl > gr ? gl : gr;
    if (stereo) { /* left data only to the left, right data only to the right */
        double g = side == 0 ? gl : gr; mx = g; gl = side == 0 ? g : 0; gr = side == 0 ? 0 : g;
    }
    if (mx > 1.0) { gl /= mx; gr /= mx; mx = 1.0; }
    double s = sqrt(mx);
    *vol = (int)lround(255.0 * s);
    if (*vol > 255) *vol = 255;
    if (mx <= 0) { *ml = *mr = 0; return; }
    *ml = (int)lround(255.0 * s * (gl / mx)); *mr = (int)lround(255.0 * s * (gr / mx));
}

static int pitchof(double step) { int p = (int)lround(step * 1024.0); return p < 1 ? 1 : p > 0xFFFF ? 0xFFFF : p; }

/* (re)start the card voice(s) of a slot at the current position */
static int configure(int sl, const ITHwVoice *h, Slot *s) {
    const SmpMem *mm = &mem[h->smp - song->smp];
    int stereo = h->smp->data2 != NULL;
    uint32_t pos = (uint32_t)h->pos; if (pos >= h->smp->len) pos = h->smp->len ? h->smp->len - 1 : 0;
    for (int side = 0; side < (stereo ? 2 : 1); side++) {
        int v = s->hw[side]; uint32_t b = side == 0 ? mm->base : mm->baser;
        int vol, ml, mr; gains(h, &vol, &ml, &mr, stereo, side);
        uint32_t ls, le;
        if (h->loop) { ls = b + h->ls; le = b + h->le; } else { ls = b + h->smp->len; le = b + h->smp->len + 8; }
        if (sam_voice_stop(v) || sam_voice_mem(v, 0, b + pos, ls, le) || sam_voice_vol(v, vol) || sam_voice_main(v, mr, ml)
            || sam_voice_aux(v, 0, 0) || sam_voice_pitch(v, pitchof(h->step)) || sam_voice_start(v)) return -1;
        s->vol = vol; s->ml[side] = ml; s->mr[side] = mr;
    }
    s->pitch = pitchof(h->step);
    s->smp = h->smp; s->gen = h->gen; s->ls = h->ls; s->le = h->le; s->loop = h->loop; s->pp = h->pingpong;
    (void)sl;
    return 0;
}

static int update(const ITHwVoice *h, Slot *s) {
    int stereo = h->smp->data2 != NULL;
    int pit = pitchof(h->step);
    for (int side = 0; side < (stereo ? 2 : 1); side++) {
        int v = s->hw[side], vol, ml, mr; gains(h, &vol, &ml, &mr, stereo, side);
        if (vol != (side ? s->vol : s->vol) || ml != s->ml[side] || mr != s->mr[side]) {
            if (sam_voice_vol(v, vol) || sam_voice_main(v, mr, ml)) return -1;
            s->ml[side] = ml; s->mr[side] = mr; if (side == 0) s->vol = vol;
        }
        if (pit != s->pitch && sam_voice_pitch(v, pit)) return -1;
    }
    s->pitch = pit;
    return 0;
}

static void release(Slot *s) {
    for (int k = 0; k < 2; k++) if (s->hw[k] >= 0) { hwfree(s->hw[k]); s->hw[k] = -1; }
    s->smp = NULL;
}

typedef struct { int sl; double score; int cost; } Cand;
static int cmpcand(const void *a, const void *b) { double x = ((const Cand *)a)->score, y = ((const Cand *)b)->score; return x < y ? 1 : x > y ? -1 : 0; }

static double chl[64], chr_[64];   /* per channel: summed left / right gain of its voices (for the display) */
static int wanted_peak, stolen_total, stolen_all, stolen_loud, used_now, fail;

static void record_exp(void) {      /* after the engine moved the positions on: what the card voices should be at now */
    for (int i = 0; i < NSLOT; i++) { ITHwVoice h; itp_hw_get(pl, i, &h); slot[i].exp = h.pos; }
}

static int tick_voices(void) {
    ITHwVoice h[NSLOT]; Cand c[NSLOT]; int nc = 0; char sel[NSLOT] = {0};
    memset(chl, 0, sizeof chl); memset(chr_, 0, sizeof chr_);
    for (int i = 0; i < NSLOT; i++) {
        itp_hw_get(pl, i, &h[i]);
        if (h[i].active) { int ch = i < 64 ? i : (h[i].master > 0 ? h[i].master - 1 : -1); if (ch >= 0 && ch < 64) { double el, er; eff_gains(&h[i], &el, &er); chl[ch] += el; chr_[ch] += er; } }
        if (h[i].active && (h[i].gl != 0 || h[i].gr != 0) && mem[h[i].smp - song->smp].up) {
            double L = fabs(h[i].gl) > fabs(h[i].gr) ? fabs(h[i].gl) : fabs(h[i].gr);
            c[nc].sl = i; c[nc].cost = (h[i].smp->data2 ? 2 : 1) * (iscross(h[i].smp) ? 2 : 1);
            c[nc].score = L * (slot[i].hw[0] >= 0 ? 1.5 : 1.0); nc++;
        }
    }
    int cost = 0; for (int k = 0; k < nc; k++) cost += c[k].cost;
    if (cost > wanted_peak) wanted_peak = cost;
    qsort(c, nc, sizeof *c, cmpcand);
    int budget = nvoice;
    for (int k = 0; k < nc; k++) if (c[k].cost <= budget) { budget -= c[k].cost; sel[c[k].sl] = 1; }
    /* free what is not wanted or got dropped */
    for (int i = 0; i < NSLOT; i++) if (slot[i].hw[0] >= 0 && !sel[i]) { if (h[i].active && (h[i].gl != 0 || h[i].gr != 0)) { double L = (fabs(h[i].gl) > fabs(h[i].gr) ? fabs(h[i].gl) : fabs(h[i].gr)) * gain; stolen_all++; if (L > 0.02) stolen_total++; if (L > 0.05) stolen_loud++; } release(&slot[i]); }
    /* NNA: a slot that took over the note of its channel inherits the card voice (no restart, no click) */
    for (int i = 64; i < NSLOT; i++) {
        if (!sel[i] || slot[i].hw[0] >= 0 || h[i].master <= 0) continue;
        int m = h[i].master - 1; Slot *sm = &slot[m];
        if (sm->hw[0] >= 0 && sm->smp == h[i].smp && sm->gen == h[i].gen && h[m].gen != sm->gen && fabs(sm->exp - h[i].pos) < 1e-6) {
            slot[i] = *sm; sm->hw[0] = sm->hw[1] = -1; sm->smp = NULL;
        }
    }
    used_now = 0;
    for (int i = 0; i < NSLOT; i++) {
        Slot *s = &slot[i];
        if (!sel[i]) continue;
        int stereo = h[i].smp->data2 != NULL;
        if (s->hw[0] >= 0 && s->smp != h[i].smp) release(s);      /* another sample: the voices may need another layout (mono / stereo / cross-bank) */
        if (s->hw[0] < 0) {
            int cr = iscross(h[i].smp);
            if (nfree < (stereo ? 2 : 1)) continue;
            s->hw[0] = hwalloc(cr); s->hw[1] = stereo ? hwalloc(cr) : -1;
            if (s->hw[0] == -2 || s->hw[1] == -2) { fail = 1; return -1; }
            if (configure(i, &h[i], s)) { fail = 1; return -1; }
        } else {
            int restart = s->smp != h[i].smp || s->gen != h[i].gen || s->loop != h[i].loop || (h[i].loop && (s->ls != h[i].ls || s->le != h[i].le))
                          || (!h[i].pingpong && fabs(s->exp - h[i].pos) > 0.5);
            if (restart) { if (configure(i, &h[i], s)) { fail = 1; return -1; } }
            else if (update(&h[i], s)) { fail = 1; return -1; }
        }
        used_now += (stereo ? 2 : 1) * (iscross(h[i].smp) ? 2 : 1);
    }
    return 0;
}

/* ---------------- text mode screen (80x25, written directly) ---------------- */
#define SW 80
#define SH 25
static uint16_t scr[SW * SH];
enum { C_BLACK, C_BLUE, C_GREEN, C_CYAN, C_RED, C_MAGENTA, C_BROWN, C_GREY, C_DGREY, C_LBLUE, C_LGREEN, C_LCYAN, C_LRED, C_LMAGENTA, C_YELLOW, C_WHITE };
#define ATTR(fg, bg) ((bg) << 4 | (fg))

static void cls(int attr) { for (int i = 0; i < SW * SH; i++) scr[i] = (uint16_t)(attr << 8 | ' '); }
static void put(int x, int y, int ch, int attr) { if (x >= 0 && x < SW && y >= 0 && y < SH) scr[y * SW + x] = (uint16_t)(attr << 8 | (ch & 255)); }
static void text(int x, int y, int attr, const char *s, int maxw) { for (int i = 0; s[i] && (maxw < 0 || i < maxw); i++) put(x + i, y, (unsigned char)s[i], attr); }
static void textf(int x, int y, int attr, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
#include <stdarg.h>
static void textf(int x, int y, int attr, const char *fmt, ...) { char b[200]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap); text(x, y, attr, b, -1); }
static void fillrow(int y, int attr) { for (int x = 0; x < SW; x++) put(x, y, ' ', attr); }
#ifdef __DJGPP__
#include <dpmi.h>
#include <sys/movedata.h>
/* text mode 3 (80x25) set by the BIOS and the 4000 bytes copied straight to B8000h: independent of the screen size the BIOS data area reports */
static void textmode3(int hide_cursor) { __dpmi_regs r; memset(&r, 0, sizeof r); r.x.ax = 3; __dpmi_int(0x10, &r); r.h.ah = 1; r.x.cx = hide_cursor ? 0x2000 : 0x0607; __dpmi_int(0x10, &r); }
static void show(void) { dosmemput(scr, sizeof scr, 0xB8000); }
#else
static void textmode3(int hide_cursor) { (void)hide_cursor; }
static void show(void) { ScreenUpdate(scr); }
#endif

/* ---------------- play screen ---------------- */
static double lvl[64];      /* displayed level in dB (falls slowly) */
static double panpos[64];   /* 0 = left .. 1 = right, kept while a channel is silent */
static int panlive[64];

static double level_step(int ch) {     /* updates lvl[ch] / panpos[ch] from the card voices, returns the bar fill 0..1 */
    double L = chl[ch] * gain, R = chr_[ch] * gain, mx = L > R ? L : R;
    double db = mx > 1e-6 ? 20.0 * log10(mx) : -99.0;
    if (db > lvl[ch]) lvl[ch] = db; else { lvl[ch] -= 1.5; if (lvl[ch] < -99) lvl[ch] = -99; if (db > lvl[ch]) lvl[ch] = db; }
    if (L + R > 1e-6) { panpos[ch] = R / (L + R); panlive[ch] = 1; }
    double f = (lvl[ch] + 50.0) / 44.0; return f < 0 ? 0 : f > 1 ? 1 : f;
}

static int gfx_mode; static const char *gfx_ovl;   /* gfx_mode: 0 = automatic (GLIDE2X.OVL in the current directory), 1 = glide wanted (error shown), 2 = text only */
static int gmode;        /* 1 = the play screen is drawn through the graphics layer (3dfx) instead of the text screen */
static void draw_play_gfx(double elapsed) {
    (void)elapsed;
    int o, p, r; itp_pos(pl, &o, &p, &r);
    gfx_begin(0x06080C);
    int nch = song->nch > 0 ? (song->nch > 64 ? 64 : song->nch) : 1;
    /* top: position in the song (orders), under it the gain */
    gfx_rect(20, 14, 600, 8, 0x1A2030);
    gfx_rect(20, 14, song->nord > 0 ? (int)(600.0 * (o + 1) / song->nord) : 0, 8, 0x3C78C8);
    double g = log(gain / 0.05) / log(3.0 / 0.05); g = g < 0 ? 0 : g > 1 ? 1 : g;
    gfx_rect(20, 28, 200, 4, 0x1A2030); gfx_rect(20, 28, (int)(200 * g), 4, 0xC8A03C);
    gfx_rect(620 - 200, 28, 200, 4, 0x1A2030); gfx_rect(620 - (int)(200.0 * used_now / (nvoice > 0 ? nvoice : 1)), 28, (int)(200.0 * used_now / (nvoice > 0 ? nvoice : 1)), 4, 0x3CC8A0);
    int cols = nch > 32 ? 2 : 1, rows = (nch + cols - 1) / cols;
    int rowh = 420 / rows; if (rowh > 16) rowh = 16;
    int colw = 600 / cols, panw = 56, barw = colw - panw - 14;
    for (int ch = 0; ch < nch; ch++) {
        int cx = 20 + (ch / rows) * colw, cy = 44 + (ch % rows) * rowh, bh = rowh - 3;
        double f = level_step(ch);
        gfx_rect(cx, cy, barw, bh, 0x141A24);
        int fill = (int)(f * barw + 0.5), g1 = (int)(0.62 * barw), g2 = (int)(0.85 * barw);
        gfx_rect(cx, cy, fill < g1 ? fill : g1, bh, 0x28C850);
        if (fill > g1) gfx_rect(cx + g1, cy, (fill < g2 ? fill : g2) - g1, bh, 0xE0C830);
        if (fill > g2) gfx_rect(cx + g2, cy, fill - g2, bh, 0xE03C32);
        int px = cx + barw + 8;
        gfx_rect(px, cy + bh / 2, panw, 1, 0x303A4C); gfx_rect(px + panw / 2, cy, 1, bh, 0x303A4C);
        if (panlive[ch]) { int m = (int)(panpos[ch] * (panw - 4) + 0.5); gfx_rect(px + m, cy, 4, bh, f > 0.02 ? 0x50E0F0 : 0x4A5870); }
    }
    gfx_end();
}

static void draw_play(const char *name, double elapsed) {
    int o, p, r; itp_pos(pl, &o, &p, &r);
    cls(ATTR(C_GREY, C_BLACK));
    fillrow(0, ATTR(C_WHITE, C_BLUE)); textf(1, 0, ATTR(C_WHITE, C_BLUE), "ITPLAY  %s", song->title[0] ? song->title : name);
    textf(SW - 24, 0, ATTR(C_LCYAN, C_BLUE), "SAM9407  %d/%d voices", used_now, nvoice);
    textf(1, 1, ATTR(C_GREY, C_BLACK), "%s", name);
    textf(1, 2, ATTR(C_WHITE, C_BLACK), "Order %3d/%d  Pattern %3d  Row %3d   Tempo %3d   Time %d:%02d   Gain %.2f",
          o, song->nord, p, r, itp_hw_tempo(pl), (int)elapsed / 60, (int)elapsed % 60, gain);
    textf(1, 3, ATTR(C_DGREY, C_BLACK), "wanted peak %d   stolen: audible %d, loud %d, all %d", wanted_peak, stolen_total, stolen_loud, stolen_all);
    int nch = song->nch > 0 ? (song->nch > 64 ? 64 : song->nch) : 1;
    int cols = (nch + 18) / 19; if (cols > 4) cols = 4; int rows = (nch + cols - 1) / cols;
    int colw = SW / cols, panw = colw >= 60 ? 17 : colw >= 40 ? 9 : 7, barw = colw - 3 - 1 - panw - 2; if (barw > 40) barw = 40;
    for (int ch = 0; ch < nch; ch++) {
        int cx = (ch / rows) * colw, cy = 5 + ch % rows;
        double L = chl[ch] * gain, R = chr_[ch] * gain, mx = L > R ? L : R;
        double db = mx > 1e-6 ? 20.0 * log10(mx) : -99.0;
        if (db > lvl[ch]) lvl[ch] = db; else { lvl[ch] -= 1.5; if (lvl[ch] < -99) lvl[ch] = -99; if (db > lvl[ch]) lvl[ch] = db; }
        if (L + R > 1e-6) { panpos[ch] = R / (L + R); panlive[ch] = 1; }
        textf(cx + 1, cy, ATTR(C_DGREY, C_BLACK), "%02d", ch + 1);
        double f = (lvl[ch] + 50.0) / 44.0; f = f < 0 ? 0 : f > 1 ? 1 : f;
        int cells = (int)(f * barw + 0.5);
        for (int k = 0; k < barw; k++) {
            double q = (double)(k + 1) / barw;
            int col = q > 0.85 ? C_LRED : q > 0.62 ? C_YELLOW : C_LGREEN;
            if (k < cells) put(cx + 4 + k, cy, 0xDB, ATTR(col, C_BLACK)); else put(cx + 4 + k, cy, 0xFA, ATTR(C_DGREY, C_BLACK));
        }
        int px = cx + 4 + barw + 1;
        for (int k = 0; k < panw; k++) put(px + k, cy, k == panw / 2 ? 0xC5 : 0xC4, ATTR(C_DGREY, C_BLACK));
        if (panlive[ch]) { int m = (int)(panpos[ch] * (panw - 1) + 0.5); put(px + m, cy, 0xFE, ATTR(f > 0.02 ? C_LCYAN : C_DGREY, C_BLACK)); }
    }
    fillrow(SH - 1, ATTR(C_BLACK, C_GREY)); text(1, SH - 1, ATTR(C_BLACK, C_GREY), "ESC stop   Left/Right previous/next order   + / - gain", -1);
    show();
}

/* ---------------- one song ---------------- */
static void status(const char *msg) { cls(ATTR(C_GREY, C_BLACK)); text(2, 2, ATTR(C_WHITE, C_BLACK), msg, -1); show(); }
static void progress(int i, int n, unsigned long kb) {
    static double last; double w = now(); if (i < n && w - last < 0.1) return; last = w;
    status("uploading the samples to the card ...");
    textf(2, 4, ATTR(C_GREY, C_BLACK), "sample %d / %d   %lu KB", i, n, kb);
    int wdt = 60, filled = n ? i * wdt / n : 0;
    for (int k = 0; k < wdt; k++) put(2 + k, 6, k < filled ? 0xDB : 0xFA, ATTR(k < filled ? C_LGREEN : C_DGREY, C_BLACK));
    show();
}
static void message(const char *msg) { status(msg); text(2, 4, ATTR(C_DGREY, C_BLACK), "press a key", -1); show(); getkey(); }

static void stop_all(void) {
    nfree = 0;
    for (int v = nvoice - 1; v >= 0; v--) { sam_voice_stop(v); freev[nfree++] = v; }
    for (int i = 0; i < NSLOT; i++) { slot[i].hw[0] = slot[i].hw[1] = -1; slot[i].smp = NULL; }
}

static int play_song(const char *path, const char *name) {      /* 0 = ok, 1 = card error */
    FILE *f = fopen(path, "rb"); if (!f) { message("cannot open the file"); return 0; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc(n); if (!buf || fread(buf, 1, n, f) != (size_t)n) { fclose(f); free(buf); message("read error"); return 0; } fclose(f);
    status("loading ...");
    int err = 0; song = it_load(buf, n, &err); free(buf);
    if (!song) { message("not an Impulse Tracker module (or out of memory)"); return 0; }
    free(was_stereo); was_stereo = calloc(song->nsmp + 1, 1);
    for (int i = 1; i <= song->nsmp; i++) {        /* stereo samples are mixed down to mono: one card voice instead of two */
        ITSmp *m = &song->smp[i];
        if (!m->data || !m->data2) continue;
        was_stereo[i] = 1;
        for (uint32_t k = 0; k < m->len; k++) {
            if (m->is16) ((int16_t *)m->data)[k] = (int16_t)(((int)((int16_t *)m->data)[k] + ((int16_t *)m->data2)[k]) / 2);
            else ((int8_t *)m->data)[k] = (int8_t)(((int)((int8_t *)m->data)[k] + ((int8_t *)m->data2)[k]) / 2);
        }
        free(m->data2); m->data2 = NULL;
    }
    status("uploading the samples to the card ...");
    uint32_t words;
    if (upload(&words)) { message("upload to the card failed (card memory full?)"); it_free(song); song = NULL; return 1; }
    memset(slot, 0, sizeof slot); stop_all();
    wanted_peak = stolen_total = stolen_all = stolen_loud = used_now = fail = 0;
    memset(lvl, 0, sizeof lvl); for (int i = 0; i < 64; i++) lvl[i] = -99; memset(panlive, 0, sizeof panlive);
    pl = itp_new(song, RATE);
    gmode = 0;
    if (gfx_mode != 2) {
        if (!gfx_open(gfx_ovl)) gmode = 1;
        else if (gfx_mode == 1) { message(gfx_error()); }
    }
    double t = now(), t0 = t, lastshow = 0; long ticks = 0; int ended = 0;
    while (1) {
        if (kbhit()) { int k = getkey(); if (k == K_Escape) break; if (k == K_Right) itp_hw_seek(pl, 1); if (k == K_Left) itp_hw_seek(pl, -1); if (k == '+' || k == '=') gain *= 1.12; if (k == '-') gain /= 1.12; if (gain > 3) gain = 3; if (gain < 0.05) gain = 0.05; }
        if (!itp_hw_tick(pl)) { ended = 1; break; }
        if (tick_voices()) break;
        int tempo = itp_hw_tempo(pl); int tl = RATE * 5 / (tempo * 2);
        itp_hw_advance(pl, tl);
        record_exp();
        ticks++;
#ifdef MAXTICKS
        if (ticks >= MAXTICKS) break;
#endif
        t += 2.5 / tempo;
        double w = now();
        if (w - lastshow > 0.04) { if (gmode) draw_play_gfx(w - t0); else draw_play(name, w - t0); lastshow = w; }
        while (now() < t && !kbhit()) ;
        if (w - t > 0.5) t = w;     /* running late: do not rush to catch up */
    }
    stop_all();
    if (gmode) { gfx_close(); gmode = 0; textmode3(1); }
    itp_free(pl); pl = NULL; it_free(song); song = NULL; free(mem); mem = NULL;
    if (fail) { message("card command timeout - run the init tool again"); return 1; }
    (void)ended;
    return 0;
}

/* ---------------- file browser ---------------- */
typedef struct { char name[64]; int isdir; long size; } Ent;
static Ent *ents; static int nents, capents;

static int cmpent(const void *a, const void *b) {
    const Ent *x = a, *y = b;
    if (!strcmp(x->name, "..")) return -1; if (!strcmp(y->name, "..")) return 1;
    if (x->isdir != y->isdir) return y->isdir - x->isdir;
    return strcasecmp(x->name, y->name);
}
static int isit(const char *n) { size_t l = strlen(n); return l > 3 && !strcasecmp(n + l - 3, ".it"); }

static void readdir_all(void) {
    nents = 0;
    DIR *d = opendir("."); if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        struct stat st; if (stat(e->d_name, &st)) continue;
        int isdir = S_ISDIR(st.st_mode);
        if (!strcmp(e->d_name, ".")) continue;
        if (!isdir && !isit(e->d_name)) continue;
        if (nents == capents) { capents = capents ? capents * 2 : 256; ents = realloc(ents, capents * sizeof *ents); }
        strncpy(ents[nents].name, e->d_name, 63); ents[nents].name[63] = 0; ents[nents].isdir = isdir; ents[nents].size = (long)st.st_size; nents++;
    }
    closedir(d);
    qsort(ents, nents, sizeof *ents, cmpent);
}

static void drive_next(void) {
    int cur = getdisk();
    for (int k = 1; k <= 26; k++) {
        int d = (cur + k) % 26; if (d < 2) continue;        /* never touch A: / B: (no media prompts) */
        char p[4] = { (char)('A' + d), ':', '/', 0 };
        if (access(p, 0) == 0 && chdir(p) == 0) return;
    }
}

static int browse(char *out, int outsz) {                   /* 1 = file chosen, 0 = quit */
    static int sel, top;                                   /* kept between calls: after a song the browser stands where it was */
    readdir_all();
    if (sel >= nents) sel = nents ? nents - 1 : 0;
    if (top > sel) top = sel;
    while (1) {
        char cwd[200]; if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "?");
        int vis = SH - 5;
        if (sel < top) top = sel; if (sel >= top + vis) top = sel - vis + 1;
        cls(ATTR(C_GREY, C_BLACK));
        fillrow(0, ATTR(C_WHITE, C_BLUE)); text(1, 0, ATTR(C_WHITE, C_BLUE), "ITPLAY - Impulse Tracker player for the EWS64S", -1);
        textf(1, 2, ATTR(C_YELLOW, C_BLACK), "%s", cwd);
        for (int i = 0; i < vis && top + i < nents; i++) {
            Ent *e = &ents[top + i]; int a = (top + i == sel) ? ATTR(C_BLACK, C_GREY) : e->isdir ? ATTR(C_LCYAN, C_BLACK) : ATTR(C_WHITE, C_BLACK);
            for (int x = 1; x < 44; x++) put(x, 4 + i, ' ', a);
            text(2, 4 + i, a, e->name, 27);
            if (e->isdir) text(30, 4 + i, a, "<DIR>", -1); else textf(30, 4 + i, a, "%9ld", e->size);
        }
        if (!nents) text(2, 4, ATTR(C_DGREY, C_BLACK), "(no .IT files here)", -1);
        fillrow(SH - 1, ATTR(C_BLACK, C_GREY)); text(1, SH - 1, ATTR(C_BLACK, C_GREY), "Up/Down/PgUp/PgDn  Enter play/open  Backspace up  Tab drive  ESC quit", -1);
        show();
        int k = getkey();
        if (k == K_Escape) return 0;
        else if (k == K_Up) { if (sel > 0) sel--; }
        else if (k == K_Down) { if (sel < nents - 1) sel++; }
        else if (k == K_PageUp) { sel -= vis; if (sel < 0) sel = 0; }
        else if (k == K_PageDown) { sel += vis; if (sel > nents - 1) sel = nents - 1; if (sel < 0) sel = 0; }
        else if (k == K_Home) sel = 0;
        else if (k == K_End) sel = nents ? nents - 1 : 0;
        else if (k == K_Tab) { drive_next(); readdir_all(); sel = top = 0; }
        else if (k == K_BackSpace) { if (!chdir("..")) { readdir_all(); sel = top = 0; } }
        else if (k == K_Return && nents) {
            Ent *e = &ents[sel];
            if (e->isdir) { if (!chdir(e->name)) { readdir_all(); sel = top = 0; } }
            else { if (!getcwd(out, outsz)) continue; size_t l = strlen(out); if (l && out[l - 1] != '/' && out[l - 1] != '\\') strncat(out, "/", outsz - l - 1); strncat(out, e->name, outsz - strlen(out) - 1); return 1; }
        }
    }
}

int main(int argc, char **argv) {
    const char *file = argc > 1 && strcmp(argv[1], "-") ? argv[1] : NULL;
    int base = argc > 2 ? (int)strtol(argv[2], 0, 16) : 0x320;
    if (argc > 3) nvoice = atoi(argv[3]);
    if (argc > 4) gain = atof(argv[4]);
    if (argc > 5) { if (!strcmp(argv[5], "text")) gfx_mode = 2; else if (!strncmp(argv[5], "glide", 5)) { gfx_mode = 1; if (argv[5][5] == '=') gfx_ovl = argv[5] + 6; else if (argc > 6) gfx_ovl = argv[6]; } }   /* glide=path or: glide path */
    if (nvoice < 1) nvoice = 1;
    if (nvoice > 62) nvoice = 62;
    int nocard = base == 0;          /* port 0: no card access (UI test without hardware) */
    if (!nocard && sam_init(base)) { printf("SAM9407 does not answer at port %X (run the init tool first)\n", base); return 1; }
    for (int v = nvoice - 1; v >= 0 && !nocard; v--) { if (sam_voice_open(v)) { printf("voice open failed\n"); return 1; } freev[nfree++] = v; }
    for (int i = 0; i < NSLOT; i++) slot[i].hw[0] = slot[i].hw[1] = -1;
    textmode3(1);
    if (gfx_mode == 1) { char b[300]; snprintf(b, sizeof b, "graphics: glide, ovl = %s  (argc %d)", gfx_ovl ? gfx_ovl : "GLIDE2X.OVL in the current directory", argc); message(b); }
    int rc = 0;
    if (file) rc = play_song(file, file);
    else {
        char path[260];
        while (browse(path, sizeof path)) {
            const char *nm = strrchr(path, '/'); nm = nm ? nm + 1 : path;
            if (play_song(path, nm)) { rc = 1; break; }
        }
    }
    for (int v = 0; v < nvoice && !nocard; v++) { sam_voice_stop(v); sam_voice_close(v & 0x7F); }
    textmode3(0);
    return rc;
}
