/* IT player for DOS on the Terratec EWS64S (Dream SAM9407): the ngPlayer IT engine runs the tick logic,
 * the card mixes the voices in hardware. GPL-3.0-or-later.
 *
 *   NGDREAM                       everything automatic: file browser, card at 320h, 55 voices, gain 0.5, graphics if GLIDE2X.OVL is found
 *   NGDREAM [file.it | -] [port=320] [voices=55] [gain=0.5] [text | glide[=path\GLIDE2X.OVL]]     (optional overrides; no file or '-': file browser)
 *   Graphics: with GLIDE2X.OVL in the current directory or next to the program (or glide=path) the play screen is drawn on a 3dfx card; 'text' forces the text screen.
 *
 * ESC quits. The card must have been initialised with the TerraTec init tool, effects off (see the project notes). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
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
#include "ews3d.h"
#include "xadapt.h"
#include "../core/tfmx.h"

#define NSLOT 192
#define TAIL 16u                 /* zero words behind every sample: one-shots loop over them */
#define BANKW 0x40000u           /* a bank is 256K words */
#define MEMEND 0x1100000u        /* 34 MB */
#define RATE 44100

typedef struct { uint32_t base, baser; int up; } SmpMem;          /* word address of the left (mono) / right data */

typedef struct {                  /* what the card voice of an engine slot was last told */
    int hw[2];                    /* card voices (-1 = none); [1] only for stereo samples */
    const ITSmp *smp; unsigned gen; double exp; uint32_t ls, le; int loop, pp; double prev; int vb, vb_reg; uint32_t vb_sp, vb_n1, vb_ls, vb_l; int gd, gd_reg; uint32_t gd_ls, gd_l;
    int vol, ml[2], mr[2], pitch;
} Slot;

static ITSong *song; static ITPlayer *pl; static SmpMem *mem;
/* The engine of the loaded song: the IT engine (pl), or the engine of an XSong (xp: MOD, S3M, XM); `song` is the ITSong the rest of the player works with
 * (for an XSong the adapter of xadapt.c). */
static XSong *xs; static XPlayer *xp;
/* TFMX (Amiga, two files: mdat + smpl): tp is the engine, `song` holds the whole sample file as one sample (see tf_build_song); there is no pattern display yet. */
static TfmxSong *ts; static TfmxPlayer *tp; static double tfacc; static int tf_idx[32], tf_n, tf_cur; static int tf_vb = 0, tf_lat = 0;   /* keys B / K: the voice buffers, the bus time compensation (on / off, to compare by ear) */
extern unsigned long long xplay_mute;
static int tf_g = 0;      /* key U: short loops play from a voice buffer with one guard word (the card interpolates over the loop end) */
static int sess_g = -1, sess_v = 0;      /* the screen the user chose (3dfx or text, and the view) stays for the next song of the session */
static int tf_more, tf_start; static char tf_path[300];      /* TFMX: the next subsong of the same file follows (tf_more), which one (tf_start) for which file (tf_path) */
static int nocard_g;
static int tf_sil = 0;     /* key T: a one-shot that ends in a silence loop: 0 = the card replays the start of the sample file, 1 = small buffer (rest of the segment, then silence), 2 = the voice goes straight to the silence (the end of the tick is cut off) */
static int tf_flt = 1;    /* key F: the voice filters are set open (q 0, fc 255) at the start and when the key is pressed; off = left as the card has them */
static int tf_mode = 0;   /* tf_mode (key L): what a card voice does when its loop changes: 0 hold, 1 restart, 2 live (new loop points without stopping the voice) */
int xplay_pos(const XPlayer *p, int *ord, int *row);
void ngp_it_tables_init(void);
static int eng_tick(void) { return tp ? tfp_hw_tick(tp) : xp ? xplay_hw_tick(xp) : itp_hw_tick(pl); }
static int eng_tempo(void) { return tp ? tfp_hw_tempo(tp) : xp ? xplay_hw_tempo(xp) : itp_hw_tempo(pl); }
static void eng_advance(int n) { if (tp) tfp_hw_advance(tp, n); else if (xp) xplay_hw_advance(xp, n); else itp_hw_advance(pl, n); }
static int eng_seek(int dir) { return tp ? 0 : xp ? xplay_hw_seek(xp, dir) : itp_hw_seek(pl, dir); }
static void eng_pos(int *o, int *p, int *r) {
    if (tp) { *o = tf_cur; *p = 0; *r = tfp_row(tp); return; }
    if (!xp) { itp_pos(pl, o, p, r); return; }
    xplay_pos(xp, o, r); *p = *o >= 0 && *o < xs->nord ? xs->orders[*o] : 0;
}
static void eng_get(int slot, ITHwVoice *o) {
    if (tp) {
        memset(o, 0, sizeof *o);
        if (slot >= tfp_voices(tp)) return;
        XHwVoice v; tfp_hw_get(tp, slot, &v); o->gen = v.gen;
        if (!v.smp) return;
        o->smp = &song->smp[1]; o->pos = v.pos; o->step = v.step; o->gl = v.gl; o->gr = v.gr; o->len = v.len; o->ls = v.ls; o->le = v.le; o->loop = v.loop; o->active = v.active;
        return;
    }
    if (!xp) { itp_hw_get(pl, slot, o); return; }
    memset(o, 0, sizeof *o);
    if (slot >= 64 || slot >= xs->nch) return;
    XHwVoice v; xplay_hw_get(xp, slot, &v); o->gen = v.gen;
    int k = xadapt_smp(xs, v.smp); if (!k) return;
    o->smp = &song->smp[k]; o->pos = v.pos; o->step = v.step; o->gl = v.gl; o->gr = v.gr; o->len = v.len; o->ls = v.ls; o->le = v.le;
    o->loop = v.loop; o->pingpong = v.pingpong; o->active = v.active;
}

static Slot slot[NSLOT];
static int nvoice = 55, freev[64], nfree, vmode[64];   /* vmode: 0 normal, 1 opened as cross-bank voice (samples > 256K words) */
static double gain = 0.5;
static char *was_stereo;      /* per sample: 1 = mixed down from a stereo sample, played in the centre whatever the channel pan is */

/* left / right gain the voice really gets: samples that were stereo stand in the middle (same total level) */
static void eff_gains(const ITHwVoice *h, double *gl, double *gr) {
    *gl = fabs(h->gl); *gr = fabs(h->gr);
    if (was_stereo && was_stereo[h->smp - song->smp]) { double c = (*gl + *gr) * 0.5; *gl = *gr = c; }
}

#ifdef SIMCARD
void sim_advance(int n); double sim_clock(void);
#define TFCLOCK() sim_clock()
static double now(void) { static double vt; return vt += 2e-6; }        /* simulated card: time runs by itself, the song plays at once */
#else
static double now(void) { return (double)uclock() / UCLOCKS_PER_SEC; }
#define TFCLOCK() now()
#endif

/* ---------------- sample upload ---------------- */
static void progress(int i, int n, unsigned long kb);
static int gbase; static uint32_t card_words, st_maxlen; static int st_stereo, st_cross, st_maxn;
#define VBW 8192u
static uint32_t vb_base; static int tf_tl; static double tf_tread, tf_memt = 0.0002, tf_wrt = 0.000002;   /* time of the last GET_POS read; running averages: seconds of a VOI_MEM command, of one word of a WRT_MEM */        /* tf_tl: output samples of the tick that is being prepared */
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
    if (tp) {                                  /* TFMX: a short buffer per voice for the tick in which a voice goes from its running segment into its loop (see tf_voice) */
        /* the buffers must lie in the bank of the sample file: a running voice is not moved to another bank (not tested on the card, so not done) */
        vb_base = 0;
        if ((a & (BANKW - 1)) != 0 && (a & (BANKW - 1)) + 16 * VBW <= BANKW && a + 16 * VBW <= MEMEND) { vb_base = a; a += 16 * VBW; }      /* two buffers per voice: the new one is written while the voice still plays the old one */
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

/* A silence loop (a loop of at most 8 bytes that is all zero, TFMX one-shots end in one): the card loops over 8 of the 16 zero words behind the sample file instead. A tiny loop at the
 * start of the file made a faint beep on the card (two words are too short for it, or the interpolation reads the word behind it). */
static void tf_silent(const ITHwVoice *h, uint32_t *pos, uint32_t *ls, uint32_t *le) {
    if (!tp || !h->loop || h->le <= h->ls || h->le - h->ls > 8 || h->le > h->smp->len || h->smp->is16 || h->smp->data2 || !h->smp->data) return;
    const int8_t *d = (const int8_t *)h->smp->data;
    for (uint32_t k = h->ls; k < h->le; k++) if (d[k]) return;
    *pos = h->smp->len; *ls = h->smp->len; *le = h->smp->len + 8;      /* the word behind the loop end (interpolation) is still one of the zero words */
}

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
        uint32_t pp = pos; if (h->loop) { uint32_t sl = h->ls, se = h->le; tf_silent(h, &pp, &sl, &se); if (pp != pos) { ls = b + sl; le = b + se; } }
        if (sam_voice_stop(v) || sam_voice_mem(v, 0, b + pp, ls, le) || sam_voice_vol(v, vol) || sam_voice_main(v, mr, ml)
            || sam_voice_aux(v, 0, 0) || sam_voice_pitch(v, pitchof(h->step)) || sam_voice_start(v)) return -1;
        s->vol = vol; s->ml[side] = ml; s->mr[side] = mr;
    }
    s->pitch = pitchof(h->step); s->vb = 0; s->gd = 0;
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
    s->smp = NULL; s->gd = 0;
}

typedef struct { int sl; double score; int cost; } Cand;
static int cmpcand(const void *a, const void *b) { double x = ((const Cand *)a)->score, y = ((const Cand *)b)->score; return x < y ? 1 : x > y ? -1 : 0; }

static double *smp_t;                              /* per sample: when a voice last played it (for the highlight in the song view) */
static double chpk_acc[64];       /* per channel: the loudest signal peak since the display last looked (sample data x voice gain) */
static double smp_peak(const ITHwVoice *h) {      /* the peak of the sample in the next ~600 output frames (13.6 ms, as ngPlayer's bars), 0..1 */
    const ITSmp *m = h->smp; if (!m || !m->data || m->len < 2) return 0;
    double span = h->step * 600.0; int n = span < 48 ? (int)span + 1 : 48; if (n < 2) n = 2;
    double best = 0;
    for (int k = 0; k < n; k++) {
        double idx = h->pos + span * k / (n - 1);
        if (idx >= (double)m->len) { if (!h->loop || h->le <= h->ls) break; idx = h->ls + fmod(idx - h->ls, (double)(h->le - h->ls)); }
        double v = m->is16 ? fabs(((const int16_t *)m->data)[(uint32_t)idx] / 32768.0) : fabs(((const int8_t *)m->data)[(uint32_t)idx] / 128.0);
        if (v > best) best = v;
    }
    return best;
}
static ITHwVoice scv[64]; static double scgain[64];     /* per channel: its loudest voice of the last tick (for the scopes) */
static double chl[64], chr_[64];   /* per channel: summed left / right gain of its voices (for the display) */
static int wanted_peak, stolen_total, stolen_all, stolen_loud, used_now, fail;

static void record_exp(void) {      /* after the engine moved the positions on: what the card voices should be at now */
    for (int i = 0; i < NSLOT; i++) { ITHwVoice h; eng_get(i, &h); slot[i].exp = h.pos; }
}

/* The voice position read from the card is old when the new start is set: GET_POS, (for the buffer) WRT_MEM and VOI_MEM take time on the bus and the voice plays on.
 * Without making up for that every live update sets the voice back by some samples, 50 to 275 times a second. tf_memt / tf_wrt are running averages of the real durations. */
static uint32_t tf_later(uint32_t pos, const ITHwVoice *h, double extra) {
    if (!tf_lat) return pos;
    double d = (TFCLOCK() - tf_tread + extra) * RATE * h->step; if (d < 0 || d > 4000) d = 0;
    uint32_t n = pos + (uint32_t)d;
    if (h->loop && n >= h->le && h->le > h->ls) n = h->ls + (n - h->le) % (h->le - h->ls);
    else if (n >= h->smp->len) n = h->smp->len ? h->smp->len - 1 : 0;
    return n;
}
static int tf_mem(int v, uint32_t st, uint32_t ls, uint32_t le) {
    double t0 = TFCLOCK(); int r = sam_voice_mem(v, 0, st, ls, le); double d = TFCLOCK() - t0; if (d > 0 && d < 0.01) tf_memt = tf_memt * 0.9 + d * 0.1; return r;
}
/* Short loops (wavetable windows): the card interpolates between the last loop word and the word behind the loop end. A loop of 32 words has that edge
 * every 160 output samples. The voice plays a copy of the loop body with the first word appended behind it, so the interpolation is right. */
#define GDMAX 512u
static int tf_guard(int i, const ITHwVoice *h, Slot *s, int newv) {
    const SmpMem *mm = &mem[h->smp - song->smp]; const int8_t *blob = (const int8_t *)h->smp->data; uint32_t blen = h->smp->len;
    (void)mm;
    uint32_t L = h->le > h->ls ? h->le - h->ls : 0;
    int ok = vb_base && h->loop && !h->pingpong && L >= 2 && L <= GDMAX && h->pos >= (double)h->ls && h->pos < (double)h->le && h->le < blen && h->smp->data && !h->smp->is16 && !h->smp->data2;
    if (!ok) return s->gd && !newv ? (configure(i, h, s) ? -1 : 1) : 0;
    int fresh = newv || !s->gd || s->gen != h->gen || s->smp != h->smp;
    if (!fresh && s->gd_ls == h->ls && s->gd_l == L) { s->gen = h->gen; return update(h, s) ? -1 : 1; }    /* the same window: the voice goes on looping */
    static uint16_t tmp[GDMAX + 1];
    for (uint32_t k = 0; k <= L; k++) tmp[k] = (uint16_t)((int16_t)(blob[h->ls + (k % L)] * 256));
    int nreg = s->gd && !fresh ? 1 - s->gd_reg : 0;
    uint32_t vb = vb_base + (uint32_t)(i * 2 + nreg) * VBW, off = (uint32_t)(h->pos - (double)h->ls);
    if (sam_wr(vb, tmp, (int)L + 1)) return -1;
    if (fresh) {
        int vol, ml, mr; gains(h, &vol, &ml, &mr, 0, 0);
        if (sam_voice_stop(s->hw[0]) || sam_voice_mem(s->hw[0], 0, vb + off, vb, vb + L) || sam_voice_vol(s->hw[0], vol) || sam_voice_main(s->hw[0], mr, ml)
            || sam_voice_aux(s->hw[0], 0, 0) || sam_voice_pitch(s->hw[0], pitchof(h->step)) || sam_voice_start(s->hw[0])) return -1;
        s->vol = vol; s->ml[0] = ml; s->mr[0] = mr; s->pitch = pitchof(h->step);
    } else {
        if (tf_mem(s->hw[0], vb + off, vb, vb + L)) return -1;
        if (update(h, s)) return -1;
    }
    s->gd = 1; s->gd_reg = nreg; s->gd_ls = h->ls; s->gd_l = L; s->vb = 0;
    s->smp = h->smp; s->gen = h->gen; s->loop = h->loop; s->ls = h->ls; s->le = h->le; s->pp = 0;
    return 1;
}
/* TFMX voice, the tick in which it passes from the running segment into its loop. Paula plays the rest of the running segment and then jumps to the loop
 * (AUDxLC / AUDxLEN); a card voice has one loop only. In that tick the card voice plays a small buffer: the rest of the segment followed by the loop
 * body, enough for the tick. The next tick hands the voice back to the sample file at the place where the card really is.
 * Returns 1 = the voice was handled here, 0 = the normal path, -1 = card error. */
static int tf_voice(int i, const ITHwVoice *h, Slot *s, int newv) {
    const SmpMem *mm = &mem[h->smp - song->smp]; const int8_t *blob = (const int8_t *)h->smp->data; uint32_t blen = h->smp->len;
    if (tf_g) { int g = tf_guard(i, h, s, newv); if (g) return g; }
    if (!vb_base) return 0;
    uint32_t LS, LE; tfp_hw_loop(tp, i, &LS, &LE);
    int fresh = newv || s->gen != h->gen || s->smp != h->smp || s->loop != h->loop;
    uint32_t sp = (uint32_t)h->pos; int have_cp = 0;
    if (!fresh && s->hw[0] >= 0) {                   /* where the card really is, in sample file coordinates */
        uint32_t cp;
        if (!sam_voice_pos(s->hw[0], &cp)) {
            tf_tread = TFCLOCK();
            if (s->vb && cp >= vb_base + (uint32_t)(i * 2 + s->vb_reg) * VBW && cp < vb_base + (uint32_t)(i * 2 + s->vb_reg + 1) * VBW) { uint32_t q = cp - (vb_base + (uint32_t)(i * 2 + s->vb_reg) * VBW); sp = q < s->vb_n1 ? s->vb_sp + q : s->vb_ls + (q - s->vb_n1) % s->vb_l; have_cp = 1; }
            else if (!s->vb && cp >= mm->base && cp < mm->base + blen) { sp = cp - mm->base; have_cp = 1; }
        }
    }
    (void)have_cp;
    if (sp >= blen) sp = blen ? blen - 1 : 0;
    int B = h->loop && (h->ls != LS || h->le != LE);
    double travel = h->step * tf_tl;
    int silent = LE > LS && LE - LS <= 8;
    if (tf_sil == 2 && silent && B && !fresh && h->smp->len && (double)sp + travel * 1.5 + 16.0 >= (double)h->le) {      /* cut (same margin as the restart of the hold mode, so that no restart with the loop start 0 comes first): straight into the silence behind the sample file */
        uint32_t st = h->smp->len, hl = st, he = st + 8;
        if (tf_mem(s->hw[0], mm->base + st, mm->base + hl, mm->base + he)) return -1;
        s->vb = 0; s->ls = h->ls; s->le = h->le; s->gen = h->gen;
        return update(h, s) ? -1 : 1;
    }          /* a silence loop behind a one-shot: always through the buffer (otherwise the card plays the start of the sample again) */
    int wrap = (tf_vb || (silent && tf_sil == 1)) && B && (double)sp + travel * 1.5 + 16.0 >= (double)h->le;      /* with a margin: a late tick must not let the voice run over the end of the segment into the start of the sample file (ls of the running segment is 0 there) */
    if (wrap && (h->le > sp ? h->le - sp : 0) + (uint32_t)(travel * 2.0) + 64 > VBW) wrap = 0;      /* too long for the buffer: the normal path */
    if (!wrap) {
        if (!s->vb) return 0;                         /* nothing special: the normal path */
        if (have_cp) sp = tf_later(sp, h, tf_memt);
        uint32_t st = sp < h->le ? sp : (h->le > 0 ? h->le - 1 : 0);     /* hand the voice back to the sample file */
        uint32_t hl = h->ls < h->le ? h->ls : st, he = h->le; tf_silent(h, &st, &hl, &he);
        if (tf_mem(s->hw[0], mm->base + st, mm->base + hl, mm->base + he)) return -1;
        s->vb = 0; s->ls = h->ls; s->le = h->le; s->gen = h->gen;
        return update(h, s) ? -1 : 1;
    }
    if (have_cp) { uint32_t est = (h->le > sp ? h->le - sp : 0) + (uint32_t)(travel * 2.0) + 64; sp = tf_later(sp, h, tf_memt + 0.00004 + est * tf_wrt); }
    uint32_t n1 = h->le > sp ? h->le - sp : 0, L = LE > LS ? LE - LS : 1;
    uint32_t cover = (uint32_t)(travel * 2.0) + 64, total = n1 + cover;
    if (!blen) return 0;
    static uint16_t tmp[8200];
    for (uint32_t k = 0; k < total; k++) { uint32_t idx = k < n1 ? sp + k : LS + (k - n1) % L; if (idx >= blen) idx = blen - 1; tmp[k] = (uint16_t)((int16_t)(blob[idx] * 256)); }
    int nreg = s->vb && !fresh ? 1 - s->vb_reg : 0;
    uint32_t vb = vb_base + (uint32_t)(i * 2 + nreg) * VBW, ll = L; while (ll < 8) ll += L;      /* the loop at the end of the buffer is a whole number of loop periods (a loop of 3 words cut at 8 words made a beep) */
    uint32_t lp = total >= ll ? total - ll : 0;
    tmp[total] = tmp[lp];                        /* the card interpolates over the loop end: the word behind it is the first word of the loop (not what was in the buffer before: that made a beep) */
    { double t0 = TFCLOCK(); if (sam_wr(vb, tmp, (int)total + 1)) return -1; double d = TFCLOCK() - t0; if (d > 0 && d < 0.05 && total > 64) tf_wrt = tf_wrt * 0.9 + (d / total) * 0.1; }
    if (fresh) {
        int vol, ml, mr; gains(h, &vol, &ml, &mr, 0, 0);
        if (sam_voice_stop(s->hw[0]) || sam_voice_mem(s->hw[0], 0, vb, vb + lp, vb + total) || sam_voice_vol(s->hw[0], vol) || sam_voice_main(s->hw[0], mr, ml)
            || sam_voice_aux(s->hw[0], 0, 0) || sam_voice_pitch(s->hw[0], pitchof(h->step)) || sam_voice_start(s->hw[0])) return -1;
        s->vol = vol; s->ml[0] = ml; s->mr[0] = mr; s->pitch = pitchof(h->step);
    } else {
        if (tf_mem(s->hw[0], vb, vb + lp, vb + total)) return -1;
        if (update(h, s)) return -1;
    }
    s->vb = 1; s->vb_reg = nreg; s->vb_sp = sp; s->vb_n1 = n1; s->vb_ls = LS; s->vb_l = L;
    s->smp = h->smp; s->gen = h->gen; s->loop = h->loop; s->ls = h->ls; s->le = h->le; s->pp = 0;
    return 1;
}

static int tick_voices(void) {
    ITHwVoice h[NSLOT]; Cand c[NSLOT]; int nc = 0; char sel[NSLOT] = {0};
    memset(chl, 0, sizeof chl); memset(chr_, 0, sizeof chr_); memset(scgain, 0, sizeof scgain);
    for (int i = 0; i < NSLOT; i++) {
        eng_get(i, &h[i]);
        if (h[i].active) { int ch = i < 64 ? i : (h[i].master > 0 ? h[i].master - 1 : -1); if (ch >= 0 && ch < 64) { double el, er; if (smp_t) smp_t[h[i].smp - song->smp] = now(); eff_gains(&h[i], &el, &er); chl[ch] += el; chr_[ch] += er; double pk = smp_peak(&h[i]) * (el > er ? el : er); if (pk > chpk_acc[ch]) chpk_acc[ch] = pk; if ((el > er ? el : er) > scgain[ch]) { scgain[ch] = el > er ? el : er; scv[ch] = h[i]; } } }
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
            int tr = tp ? tf_voice(i, &h[i], s, 1) : 0; if (tr < 0) { fail = 1; return -1; }
            if (!tr && configure(i, &h[i], s)) { fail = 1; return -1; }
        } else {
            int tr = tp ? tf_voice(i, &h[i], s, 0) : 0; if (tr < 0) { fail = 1; return -1; }
            if (tr) { s->prev = h[i].pos; used_now += (stereo ? 2 : 1) * (iscross(h[i].smp) ? 2 : 1); continue; }
            int lchg = h[i].loop && (s->ls != h[i].ls || s->le != h[i].le);
            if (tp && lchg) {                                   /* TFMX: loops that move every tick (AddBegin / AddLen) */
                int wrapped = h[i].pos < s->prev - 0.5;
                long dls = (long)h[i].ls - (long)s->ls, dle = (long)h[i].le - (long)s->le;
                if (tf_mode == 0) {                                   /* hold: small changes are ignored, the card keeps the old loop */
                    if (labs(dls) <= 32 && labs(dle) <= 32) lchg = 0;
                    else if (dle == 0 && h[i].pos + h[i].step * tf_tl * 1.5 + 2 < (double)h[i].le) lchg = 0;     /* a new loop start only matters when the voice gets to the end of its segment: do not restart in the middle of a tone, wait for the wrap */
                }
                else if (tf_mode == 1 && s->le == h[i].le && !wrapped) lchg = 0;                              /* restart: the new loop start is taken over when the voice wraps */
            }
            int restart = s->smp != h[i].smp || s->gen != h[i].gen || s->loop != h[i].loop || lchg
                          || (!h[i].pingpong && fabs(s->exp - h[i].pos) > 0.5);
            if (restart && tp && tf_mode >= 2 && s->smp == h[i].smp && s->gen == h[i].gen && s->loop == h[i].loop && s->hw[0] >= 0 && (tf_mode == 3 || fabs(s->exp - h[i].pos) <= 0.5) && h[i].loop) {
                const SmpMem *mm = &mem[h[i].smp - song->smp]; uint32_t pos = (uint32_t)h[i].pos;     /* live: new loop points without stopping the voice (measured: VOI_MEM on a running voice takes start, loop and end at once) */
                uint32_t cp;     /* the voice goes on from where the card really is (not from the engine position: the PC and the card clocks drift, a jump would click every tick) */
                if (tf_mode != 3 && !sam_voice_pos(s->hw[0], &cp) && cp >= mm->base && cp < mm->base + h[i].smp->len) {
                    tf_tread = TFCLOCK();
                    uint32_t o = cp - mm->base;
                    if (o >= h[i].le && h[i].le > h[i].ls) o = h[i].ls + (o - h[i].le) % (h[i].le - h[i].ls);
                    pos = tf_later(o, &h[i], tf_memt);
                }
                uint32_t hl = h[i].ls, he = h[i].le; tf_silent(&h[i], &pos, &hl, &he);
                if (tf_mem(s->hw[0], mm->base + pos, mm->base + hl, mm->base + he)) { fail = 1; return -1; }
                s->ls = h[i].ls; s->le = h[i].le; restart = 0;
            }
            if (restart) { if (configure(i, &h[i], s)) { fail = 1; return -1; } }
            else if (update(&h[i], s)) { fail = 1; return -1; }
        }
        s->prev = h[i].pos;
        used_now += (stereo ? 2 : 1) * (iscross(h[i].smp) ? 2 : 1);
    }
    return 0;
}

/* ---------------- text mode screen (80x25, written directly) ---------------- */
#define SMAX_W 255
#define SMAX_H 100
static int SW = 80, SH = 25;                                  /* the size of the text mode in use (VESA text modes up to 132 x 60 and more) */
static uint16_t scr[SMAX_W * SMAX_H];
enum { C_BLACK, C_BLUE, C_GREEN, C_CYAN, C_RED, C_MAGENTA, C_BROWN, C_GREY, C_DGREY, C_LBLUE, C_LGREEN, C_LCYAN, C_LRED, C_LMAGENTA, C_YELLOW, C_WHITE };
#define ATTR(fg, bg) ((bg) << 4 | (fg))

static void cls(int attr) { for (int i = 0; i < SW * SH; i++) scr[i] = (uint16_t)(attr << 8 | ' '); }
static void put(int x, int y, int ch, int attr) { if (x >= 0 && x < SW && y >= 0 && y < SH) scr[y * SW + x] = (uint16_t)(attr << 8 | (ch & 255)); }
static int text_get(int x, int y) { return x >= 0 && x < SW && y >= 0 && y < SH ? scr[y * SW + x] & 255 : 0; }
/* ---- setup, kept in NGDREAM.CFG next to the program: text mode (0x0 = the largest one the card has), the view a song starts in (text mode / 3dfx), graphics on or off ---- */
static void setup_screen(void);
static int scfont, scfont_ch, sp_idx[8][8];        /* scope font: 1 = loaded, -1 = not possible on this BIOS */
static int cfg_cols, cfg_rows, cfg_vt, cfg_vg, cfg_goff, rep_mode, rep_dirty;   /* rep_mode (key R): 0 = play once, 1 = then the next song of the folder, 2 = this song again and again */ static char cfg_path[300] = "NGDREAM.CFG";
static void cfg_load(const char *exe) {
    const char *sl = exe ? strrchr(exe, '/') : NULL; const char *bs = exe ? strrchr(exe, '\\') : NULL; if (bs > sl) sl = bs;
    if (sl) { size_t n = (size_t)(sl - exe) + 1; if (n < sizeof cfg_path - 12) { memcpy(cfg_path, exe, n); strcpy(cfg_path + n, "NGDREAM.CFG"); } }
    FILE *f = fopen(cfg_path, "r"); if (!f) return; char ln[100];
    while (fgets(ln, sizeof ln, f)) {
        int a, b; if (sscanf(ln, "textmode=%dx%d", &a, &b) == 2) { cfg_cols = a; cfg_rows = b; }
        else if (sscanf(ln, "view_text=%d", &a) == 1 && a >= 0 && a <= 4) cfg_vt = a;
        else if (sscanf(ln, "view_3dfx=%d", &a) == 1 && a >= 0 && a <= 7) cfg_vg = a;
        else if (sscanf(ln, "graphics=%d", &a) == 1) cfg_goff = a ? 1 : 0;
        else if (sscanf(ln, "repeat=%d", &a) == 1 && a >= 0 && a <= 2) rep_mode = a;
    }
    fclose(f);
}
static void cfg_save(void) { FILE *f = fopen(cfg_path, "w"); if (!f) return; fprintf(f, "textmode=%dx%d\nview_text=%d\nview_3dfx=%d\ngraphics=%d\nrepeat=%d\n", cfg_cols, cfg_rows, cfg_vt, cfg_vg, cfg_goff, rep_mode); fclose(f); }
static void text(int x, int y, int attr, const char *s, int maxw) { for (int i = 0; s[i] && (maxw < 0 || i < maxw); i++) put(x + i, y, (unsigned char)s[i], attr); }
static void textf(int x, int y, int attr, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
#include <stdarg.h>
static void textf(int x, int y, int attr, const char *fmt, ...) { char b[200]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap); text(x, y, attr, b, -1); }
static void fillrow(int y, int attr) { for (int x = 0; x < SW; x++) put(x, y, ' ', attr); }
#ifdef __DJGPP__
#include <dpmi.h>
#include <sys/movedata.h>
/* Text modes: the VESA text modes of the card (VBE function 4F01h tells columns and rows; 132x60 and the like), plus the VGA modes 80x25 and 80x50 (8x8 font).
 * The screen is written straight to B8000h, so the size comes from the mode list and not from the BIOS data area. */
typedef struct { int id, cols, rows; } TMode;      /* id: VBE mode number, 0 = mode 3 (80x25), -1 = mode 3 with the 8x8 font (80x50) */
static TMode tmodes[40]; static int ntm, tmi = -1, prev_ok;
#include <go32.h>
static int vbe_call(int ax, int bx, int cx, uint32_t buf, __dpmi_regs *r) {
    memset(r, 0, sizeof *r); r->x.ax = ax; r->x.bx = bx; r->x.cx = cx; r->x.es = buf >> 4; r->x.di = buf & 15; __dpmi_int(0x10, r); return r->x.ax == 0x4F;
}
static void tmodes_probe(void) {
    if (ntm) return;
    tmodes[ntm++] = (TMode){ 0, 80, 25 }; tmodes[ntm++] = (TMode){ -1, 80, 50 };
    uint32_t tb = __tb; __dpmi_regs r; uint8_t blk[512];
    int ids[64], nid = 0;
    memset(blk, 0, sizeof blk); memcpy(blk, "VBE2", 4); dosmemput(blk, 512, tb);
    if (vbe_call(0x4F00, 0, 0, tb, &r)) {
        dosmemget(tb, 512, blk);
        uint32_t lp = (uint32_t)(blk[14] | blk[15] << 8) + ((uint32_t)(blk[16] | blk[17] << 8) << 4);         /* far pointer to the mode list */
        uint16_t w; for (int i = 0; i < 64; i++) { dosmemget(lp + 2 * i, 2, &w); if (w == 0xFFFF) break; ids[nid++] = w; }
    }
    for (int k = 0x108; k <= 0x10C; k++) { int have = 0; for (int i = 0; i < nid; i++) if (ids[i] == k) have = 1; if (!have && nid < 64) ids[nid++] = k; }   /* the standard text modes */
    for (int i = 0; i < nid && ntm < 40; i++) {
        memset(blk, 0, 256); dosmemput(blk, 256, tb);
        if (!vbe_call(0x4F01, 0, ids[i], tb, &r)) continue;
        dosmemget(tb, 256, blk);
        int attr = blk[0] | blk[1] << 8, xr = blk[0x12] | blk[0x13] << 8, yr = blk[0x14] | blk[0x15] << 8;
        if ((attr & 0x10) || !(attr & 1)) continue;                              /* a graphics mode or not supported */
        if (xr < 80 || xr > SMAX_W || yr < 25 || yr > SMAX_H) continue;
        int dup = 0; for (int j = 0; j < ntm; j++) if (tmodes[j].cols == xr && tmodes[j].rows == yr) dup = 1;
        if (!dup) tmodes[ntm++] = (TMode){ ids[i], xr, yr };
    }
    for (int i = 0; i < ntm; i++) for (int j = i + 1; j < ntm; j++) if (tmodes[j].cols * tmodes[j].rows < tmodes[i].cols * tmodes[i].rows) { TMode t = tmodes[i]; tmodes[i] = tmodes[j]; tmodes[j] = t; }   /* small to large */
    tmi = ntm - 1;                                                           /* the largest one is the default */
    if (cfg_cols) for (int i = 0; i < ntm; i++) if (tmodes[i].cols == cfg_cols && tmodes[i].rows == cfg_rows) tmi = i;      /* the mode from the setup */
}
static int textmode_set_id(int id) {
    __dpmi_regs r; memset(&r, 0, sizeof r);
    if (id > 0) { r.x.ax = 0x4F02; r.x.bx = id; __dpmi_int(0x10, &r); if (r.x.ax != 0x4F) { memset(&r, 0, sizeof r); r.x.ax = 3; __dpmi_int(0x10, &r); return -1; } return 0; }
    r.x.ax = 3; __dpmi_int(0x10, &r);
    if (id < 0) { memset(&r, 0, sizeof r); r.x.ax = 0x1112; r.h.bl = 0; __dpmi_int(0x10, &r); }
    return 0;
}
static void textmode3(int hide_cursor) {
    tmodes_probe();
    if (tmi < 0) tmi = 0;
    if (textmode_set_id(tmodes[tmi].id)) { tmi = 0; textmode_set_id(0); }    /* the card did not take the mode: back to 80x25 */
    SW = tmodes[tmi].cols; SH = tmodes[tmi].rows;
    prev_ok = 0; if (scfont == 1) scfont = 0;
    __dpmi_regs r; memset(&r, 0, sizeof r); r.h.ah = 1; r.x.cx = hide_cursor ? 0x2000 : 0x0607; __dpmi_int(0x10, &r);
}
static int font_load(int first, int n, int h, const uint8_t *data) {      /* INT 10h AX=1100h: user font, geometry untouched */
    if (n * h > 16384) return -1; dosmemput(data, (size_t)n * h, __tb);
    __dpmi_regs r; memset(&r, 0, sizeof r); r.x.ax = 0x1100; r.h.bh = (uint8_t)h; r.h.bl = 0; r.x.cx = n; r.x.dx = first; r.x.es = __tb >> 4; r.x.bp = __tb & 15; __dpmi_int(0x10, &r); return 0;
}
static void scfont_load(void) {     /* 36 glyphs: a full-width bar over the levels lo..hi (0 = top .. 7 = bottom) of the 8 steps of a character row: the scope traces get the pixel resolution of the screen */
    uint16_t w = 0; dosmemget(0x485, 2, &w); int h = w;
    if (h < 8 || h > 32) { scfont = -1; return; }
    uint8_t g[44 * 32]; int n = 0;
    for (int lo = 0; lo < 8; lo++) for (int hi = lo; hi < 8; hi++) { sp_idx[lo][hi] = n; for (int pz = 0; pz < h; pz++) { int lv = pz * 8 / h; g[n * h + pz] = (lv >= lo && lv <= hi) ? 0xFF : 0; } n++; }
    for (int lo = 0; lo < 8; lo++) { for (int pz = 0; pz < h; pz++) g[n * h + pz] = (pz * 8 / h >= lo) ? 0x7E : 0; n++; }      /* glyphs 36..43: bars from the bottom up to level lo, 6 pixels wide (the spectrum) */
    if (font_load(0x80, 44, h, g)) { scfont = -1; return; }
    scfont = 1; scfont_ch = h;
}
static void scfont_restore(void) {  /* the BIOS glyphs 80h..A3h back (read from the ROM font) */
    if (scfont != 1) return; scfont = 0;
    int bh = scfont_ch == 8 ? 3 : scfont_ch == 14 ? 2 : scfont_ch == 16 ? 6 : 0; if (!bh) return;
    __dpmi_regs r; memset(&r, 0, sizeof r); r.x.ax = 0x1130; r.h.bh = (uint8_t)bh; __dpmi_int(0x10, &r);
    uint32_t ptr = ((uint32_t)r.x.es << 4) + r.x.bp; uint8_t buf[44 * 32]; dosmemget(ptr + 0x80 * scfont_ch, (size_t)44 * scfont_ch, buf);
    font_load(0x80, 44, scfont_ch, buf);
}
static void textmode_next(void) { tmodes_probe(); tmi = (tmi + 1) % ntm; textmode3(1); }    /* key M: the next size */
static uint16_t scr_prev[SMAX_W * SMAX_H];
static void show(void) {             /* only the changed cells go to the text memory (one run per row) */
    if (!prev_ok) { dosmemput(scr, (size_t)SW * SH * 2, 0xB8000); memcpy(scr_prev, scr, (size_t)SW * SH * 2); prev_ok = 1; return; }
    for (int y = 0; y < SH; y++) {
        uint16_t *a = scr + y * SW, *b = scr_prev + y * SW; int f = 0, l = SW - 1;
        while (f < SW && a[f] == b[f]) f++;
        if (f == SW) continue;
        while (l > f && a[l] == b[l]) l--;
        dosmemput(a + f, (size_t)(l - f + 1) * 2, 0xB8000 + ((size_t)y * SW + f) * 2); memcpy(b + f, a + f, (size_t)(l - f + 1) * 2);
    }
}
#else
static void textmode3(int hide_cursor) { (void)hide_cursor; }
static void textmode_next(void) {}
static void scfont_load(void) { scfont = -1; } static void scfont_restore(void) {}
static void show(void) { ScreenUpdate(scr); }
#endif

/* ---------------- play screen ---------------- */
static double lvl[64];      /* displayed level in dB (falls slowly) */
static double panpos[64];   /* 0 = left .. 1 = right, kept while a channel is silent */
static int panlive[64];

static double gdt = 1.0;               /* time since the last frame in units of 40 ms: the falling of the bars does not depend on the frame rate */
static double gpkhold[64], glv[64];
static double level_step(int ch) {     /* like ngPlayer's overview: level = (peak / 0.7)^0.6, attack 70 % per 1/60 s, falls 1.8 per second; peak mark holds 0.5 s then falls 0.6 per second */
    double dtr = gdt * 0.04;           /* seconds since the last frame */
    double pk = chpk_acc[ch]; chpk_acc[ch] = 0;
    double L = chl[ch], R = chr_[ch]; if (L + R > 1e-6) { panpos[ch] = R / (L + R); panlive[ch] = 1; }
    double val = pow(pk / 0.7 > 1.0 ? 1.0 : pk / 0.7, 0.6);
    if (val > glv[ch]) glv[ch] += (val - glv[ch]) * (1.0 - pow(0.3, dtr / 0.0167)); else { glv[ch] -= dtr * 1.8; if (glv[ch] < val) glv[ch] = val; }
    if (glv[ch] < 0) glv[ch] = 0;
    return glv[ch];
}

static int gfx_mode; static const char *gfx_ovl;   /* gfx_mode: 0 = automatic (GLIDE2X.OVL in the current directory or next to the program; no message if there is none), 1 = glide wanted (error shown), 2 = text only */
static int gmode;        /* 1 = the play screen is drawn through the graphics layer (3dfx) instead of the text screen */
static int g_avail;     /* a GLIDE2X.OVL was found: F10 switches between the text screen and 3dfx while playing */
/* the look of ngPlayer: dark navy backdrop, cards with a soft edge, bars with a gradient and a gloss line, peak marks, glowing pan marker */
#define PAL_BG0 0x090B14
#define PAL_BG1 0x121726
#define PAL_CARD 0x151A2B
#define PAL_EDGE 0x38456B
#define PAL_FAINT 0x4D5980
#define PAL_WARN 0xFF7359
static const uint32_t PAL_VC[3] = { 0x3DE0FF, 0xFF5CCC, 0xFFC247 };
static uint32_t mixc(uint32_t a, uint32_t b, double t) {
    int r = (int)(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t + 0.5), g = (int)(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t + 0.5), bl = (int)((a & 255) * (1 - t) + (b & 255) * t + 0.5);
    return (uint32_t)(r << 16 | g << 8 | bl);
}
static void gcard_fill(void) {                       /* background and card interior by the fast fill (bands for the gradient); the rounded corners follow in gcard */
    const int x = 10, y = 8, w = 620, h = 464, r = 12, NB = 8;
    uint32_t bg = mixc(PAL_BG0, PAL_BG1, 0.5), ct = mixc(PAL_CARD, 0x1B2238, 0.5);
    gfx_fill(0, 0, GFX_W, y + r, bg); gfx_fill(0, y + h - r, GFX_W, GFX_H - (y + h - r), bg);
    gfx_fill(0, y + r, x, h - 2 * r, bg); gfx_fill(x + w, y + r, GFX_W - x - w, h - 2 * r, bg);
    for (int i = 0; i < NB; i++) { int a = y + r + (h - 2 * r) * i / NB, b = y + r + (h - 2 * r) * (i + 1) / NB; gfx_fill(x, a, w, b - a, mixc(ct, PAL_CARD, (i + 0.5) / NB)); }
}
static void gcard(int x, int y, int w, int h, int r) {          /* cheap on the card: one opaque fill, a thin shadow strip, a thin edge line (no big blended areas) */
    gfx_grad(x + 8, y + h, w - 16, 7, 0x000000, 70, 0x000000, 0);                                       /* shadow below */
    { uint32_t ct = mixc(PAL_CARD, 0x1B2238, 0.5);            /* the rounded rows at the top and bottom; the middle was filled by gcard_fill */
      for (int i = 0; i < r; i++) { double dy = r - i - 0.5; int inset = r - (int)(sqrt((double)r * r - dy * dy) + 0.5); gfx_rect(x + inset, y + i, w - 2 * inset, 1, ct); gfx_rect(x + inset, y + h - 1 - i, w - 2 * inset, 1, PAL_CARD); } }
    gfx_rect_a(x + r, y, w - 2 * r, 1, PAL_EDGE, 140); gfx_rect_a(x + r, y + h - 1, w - 2 * r, 1, PAL_EDGE, 140);
    gfx_rect_a(x, y + r, 1, h - 2 * r, PAL_EDGE, 140); gfx_rect_a(x + w - 1, y + r, 1, h - 2 * r, PAL_EDGE, 140);
}
static double gpk[64];
static double ggamma = 1.0;                  /* card gamma, kept in ITGAMMA.CFG (keys g / G while playing) */
static void gamma_load(void) { FILE *f = fopen("ITGAMMA.CFG", "r"); double v; if (f) { if (fscanf(f, "%lf", &v) == 1 && v >= 0.3 && v <= 3.0) ggamma = v; fclose(f); } }
static void gamma_set(double v) { if (v < 0.3) v = 0.3; if (v > 3.0) v = 3.0; ggamma = v; gfx_gamma(v); FILE *f = fopen("ITGAMMA.CFG", "w"); if (f) { fprintf(f, "%.2f\n", v); fclose(f); } }
/* a frame is drawn in slices (gfx_slice): stage 0 = backdrop, card, header; stages 1..nch = one channel each; the last stage shows the frame.
 * The tick loop calls it while it waits for the next tick, so the ticks (the music) always come first. */
/* ================= the views of the graphics screen (F1 .. F8) ================= */
static double gplay_t0; static const char *gname = "";
static int gview;                                  /* 0..7 = F1..F8 */
static int fo_, fp_, fr_;                          /* position of the song when the current frame was started: all slices of a frame use it */
static int pv_ch0;                                 /* pattern view: first channel shown */
static const char *const VIEWNAME[8] = { "Channels", "Pattern", "Song", "Keys", "Scopes", "Orb", "Voxel", "Mixer" };
static const int VIEWOK[8] = { 1, 1, 1, 1, 1, 0, 0, 1 };
static const uint32_t FXCOL[6] = { 0x4D5980, 0xFFC247, 0x3DE0FF, 0xFF5CCC, 0xFF7359, 0x59F28C };

static char ch_note[64][4]; static double ch_note_t[64]; static char ch_fx[64][28]; static uint8_t ch_fxcls[64]; static double ch_fx_t[64];
static int cu_o = -1, cu_p = -1, cu_r = -1;
static const char NOTE_NAMES[12][3] = { "C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-" };
static void cell_note(const ITCell *c, char *o) {
    o[0] = 0; if (!(c->has & IT_HAS_NOTE)) return;
    if (c->note < 120) { o[0] = NOTE_NAMES[c->note % 12][0]; o[1] = NOTE_NAMES[c->note % 12][1]; o[2] = (char)('0' + c->note / 12); o[3] = 0; }
    else strcpy(o, c->note == 255 ? "===" : c->note == 254 ? "^^^" : "~~~");
}
static int fx_class(const ITCell *c) {
    switch ('A' + c->cmd - 1) {
    case 'A': case 'B': case 'C': case 'T': return 4;
    case 'D': case 'K': case 'L': case 'M': case 'N': case 'R': case 'V': case 'W': case 'I': return 1;
    case 'E': case 'F': case 'G': case 'H': case 'J': case 'U': return 2;
    case 'P': case 'X': case 'Y': return 3;
    case 'S': return ((c->par >> 4) == 8 || (c->par >> 4) == 9) ? 3 : ((c->par >> 4) == 0xB || (c->par >> 4) == 0xE) ? 4 : 5;
    }
    return 5;
}
static const char *fx_name(const ITCell *c, int *cls) {     /* plain text of the effect of a cell (effect column first, then the volume column), NULL = none */
    if ((c->has & IT_HAS_CMD) && c->cmd >= 1 && c->cmd <= 26) {
        *cls = fx_class(c);
        switch ('A' + c->cmd - 1) {
        case 'A': return "Set Speed";      case 'B': return "Pos Jump";      case 'C': return "Pattern Break";
        case 'D': return "Vol Slide";      case 'E': return "Porta Down";    case 'F': return "Porta Up";
        case 'G': return "Tone Porta";     case 'H': return "Vibrato";       case 'I': return "Tremor";
        case 'J': return "Arpeggio";       case 'K': return "Vib+VolSlide";  case 'L': return "TPorta+VolSlide";
        case 'M': return "Chan Volume";    case 'N': return "ChanVol Slide"; case 'O': return "Sample Offset";
        case 'P': return "Pan Slide";      case 'Q': return "Retrigger";     case 'R': return "Tremolo";
        case 'T': return "Set Tempo";      case 'U': return "Fine Vibrato";  case 'V': return "Global Vol";
        case 'W': return "GVol Slide";     case 'X': return "Set Pan";       case 'Y': return "Panbrello";
        case 'Z': return "Filter";
        case 'S': { static const char *const S[16] = { "Filter", "Glissando", "Finetune", "Vib Waveform", "Trem Waveform", "Panb Waveform", "Fine Pat Delay", "Inst Control",
                                                      "Set Pan", "Sound Control", "High Offset", "Pattern Loop", "Note Cut", "Note Delay", "Pattern Delay", "Funk Repeat" }; return S[c->par >> 4]; }
        }
        return "Effect";
    }
    if (c->has & IT_HAS_VOL) {
        int v = c->vol;
        if (v >= 65 && v <= 84) { *cls = 1; return "VolCol Fine Slide"; } if (v >= 85 && v <= 104) { *cls = 1; return "VolCol Slide"; }
        if (v >= 105 && v <= 124) { *cls = 2; return "VolCol Porta"; } if (v >= 128 && v <= 192) { *cls = 3; return "VolCol Set Pan"; }
        if (v >= 193 && v <= 202) { *cls = 2; return "VolCol Tone Porta"; } if (v >= 203 && v <= 212) { *cls = 2; return "VolCol Vibrato"; }
    }
    return NULL;
}
static void cell_fx3(const ITCell *c, char *o) {        /* "A0F", or the volume column ("v64", "a03", "p32"), or empty */
    static const char H[] = "0123456789ABCDEF"; o[0] = 0;
    if ((c->has & IT_HAS_CMD) && c->cmd >= 1 && c->cmd <= 26) { o[0] = (char)('A' + c->cmd - 1); o[1] = H[c->par >> 4]; o[2] = H[c->par & 15]; o[3] = 0; return; }
    if (c->has & IT_HAS_VOL) {
        int v = c->vol; char L = 0, a = 0;
        if (v <= 64) { o[0] = 'v'; o[1] = (char)('0' + v / 10); o[2] = (char)('0' + v % 10); o[3] = 0; return; }
        if (v <= 74) { L = 'a'; a = (char)(v - 65); } else if (v <= 84) { L = 'b'; a = (char)(v - 75); } else if (v <= 94) { L = 'c'; a = (char)(v - 85); } else if (v <= 104) { L = 'd'; a = (char)(v - 95); }
        else if (v <= 114) { L = 'e'; a = (char)(v - 105); } else if (v <= 124) { L = 'f'; a = (char)(v - 115); } else if (v >= 128 && v <= 192) { L = 'p'; a = (char)(v - 128); }
        else if (v >= 193 && v <= 202) { L = 'g'; a = (char)(v - 193); } else if (v >= 203 && v <= 212) { L = 'h'; a = (char)(v - 203); }
        if (L) { o[0] = L; o[1] = L == 'p' ? (char)('0' + a / 10) : '0'; o[2] = L == 'p' ? (char)('0' + a % 10) : (char)('0' + a); o[3] = 0; }
    }
}
static void cells_update(void) {            /* the notes and effects of the row that just started (for the channel view) */
    int o, p, r; eng_pos(&o, &p, &r);
    if (o == cu_o && p == cu_p && r == cu_r) return;
    cu_o = o; cu_p = p; cu_r = r;
    if (p < 0 || p >= song->npat || !song->pat[p]) return;
    const ITCell *row = &song->pat[p][(size_t)r * 64]; double t = now();
    int nch = song->nch > 64 ? 64 : song->nch;
    for (int ch = 0; ch < nch; ch++) {
        const ITCell *c = &row[ch];
        if (c->has & IT_HAS_NOTE) { cell_note(c, ch_note[ch]); ch_note_t[ch] = t; }
        int cls = 0; const char *nm = fx_name(c, &cls);
        if (nm) { snprintf(ch_fx[ch], sizeof ch_fx[ch], "%s", nm); ch_fxcls[ch] = (uint8_t)cls; ch_fx_t[ch] = t; }
    }
}

#define V_TOP 98            /* the views start here and end at V_BOT */
#define V_BOT 442
#define PV_R 20             /* rows of the pattern view */
#define PV_N 7              /* channels of the pattern view */
#define SV_R 22             /* sample rows of the song view (two columns) */
#define MX_CHUNKS 8
static double ews_ang, ews_act;
static int view_nch(void) { return song->nch > 0 ? (song->nch > 64 ? 64 : song->nch) : 1; }
static int view_stages(void) {
    switch (gview) {
    case 0: return view_nch();
    case 1: return 1 + PV_R;
    case 2: return 1 + SV_R;
    case 4: return view_nch();
    case 7: return 1 + MX_CHUNKS;
    default: return 1;
    }
}
static void view_channels(int stage) {
    int nch = view_nch(), ch = stage - 1;
    int cols = nch <= 25 ? 1 : nch <= 50 ? 2 : 3, rows = (nch + cols - 1) / cols;
    int rowh = (V_BOT - V_TOP - 4) / rows; if (rowh > 18) rowh = 18;
    double ns = rowh >= 14 ? 0.75 : rowh >= 12 ? 0.625 : 0;
    int numw = ns > 0 ? (int)(16 * ns) + 8 : 0;
    int colw = 592 / cols, panw = cols == 3 ? 36 : 56, notew = cols == 3 ? 0 : 32, fxw = cols == 1 ? 150 : 0;
    int barw = colw - panw - (cols == 3 ? 14 : 20) - numw - notew - fxw, rad = rowh >= 14 ? 3 : 2;
    if (cols == 1 && barw > 300) { fxw += barw - 300; barw = 300; }
    int cx = 24 + (ch / rows) * colw, cy = V_TOP + (ch % rows) * rowh, bh = rowh - 4; if (bh < 4) bh = 4;
    double f = level_step(ch);
    uint32_t lc = PAL_VC[ch % 3], l2 = f > 0.9 ? PAL_WARN : f > 0.72 ? PAL_VC[2] : lc;
    double tn = now();
    if (ns > 0) { char nb[8]; snprintf(nb, sizeof nb, "%02d", ch + 1); gfx_text(cx, cy + (rowh - (int)(16 * ns)) / 2 - 1, ns, 0x4D5980, 255, nb); }
    cx += numw;
    gfx_rrect(cx, cy, barw, bh, rad, PAL_FAINT, 41, PAL_FAINT, 41);
    int lw = (int)(barw * f);
    if (lw > 2 * rad) {
        gfx_rrect(cx, cy, lw, bh, rad, mixc(l2, 0xFFFFFF, 0.12), 217, l2, 217);
        gfx_grad(cx + 1, cy + 1, lw - 2, bh / 2, 0xFFFFFF, 71, 0xFFFFFF, 0);          /* gloss */
    }
    if (f >= gpk[ch]) { gpk[ch] = f; gpkhold[ch] = 0.5; } else if (gpkhold[ch] > 0) gpkhold[ch] -= gdt * 0.04; else { gpk[ch] -= 0.6 * gdt * 0.04; if (gpk[ch] < f) gpk[ch] = f; }
    if (gpk[ch] > 0.03) gfx_rect_a(cx + (int)(barw * gpk[ch]) - 1, cy, 2, bh, mixc(lc, 0xFFFFFF, 0.5), 230);
    int nx = cx + barw + 8, ty = cy + (rowh - 16) / 2 - 1;
    if (notew && ch_note[ch][0]) { double age = tn - ch_note_t[ch]; gfx_text(nx, ty, 1.0, age < 0.25 ? 0xEBF0FF : 0x8594BD, age < 0.25 ? 255 : 190, ch_note[ch]); }
    if (fxw && ch_fx[ch][0]) {
        double age = tn - ch_fx_t[ch], fa = age < 0.5 ? 1.0 : 1.0 - (age - 0.5) / 0.8;
        if (fa > 0.02) { char fb[28]; snprintf(fb, sizeof fb, "%.*s", fxw / 8, ch_fx[ch]); gfx_text(nx + notew + 4, ty, 1.0, FXCOL[ch_fxcls[ch] < 6 ? ch_fxcls[ch] : 5], (int)(fa * 255), fb); }
    }
    int px = cx + barw + notew + fxw + 10;
    gfx_rect_a(px, cy + bh / 2, panw, 1, PAL_FAINT, 120); gfx_rect_a(px + panw / 2 - 1, cy + bh / 2 - 1, 2, 3, PAL_FAINT, 230);
    if (panlive[ch]) {
        int m = (int)(panpos[ch] * (panw - 6) + 0.5); double act = 0.35 + 0.65 * f;
        if (f > 0.04) gfx_glow(px + m + 3, cy + bh / 2, 11, lc, (int)(act * 200));
        gfx_rrect(px + m, cy + bh / 2 - 3, 6, 7, 3, mixc(lc, 0xFFFFFF, 0.3), (int)(act * 255), mixc(lc, 0xFFFFFF, 0.3), (int)(act * 255));
    }
}
static void view_pattern(int stage) {
    int o = fo_, p = fp_, r = fr_, nch = view_nch(); (void)o;
    int valid = p >= 0 && p < song->npat, nrows = valid && song->pat[p] ? song->rows[p] : 64;
    int ch0 = pv_ch0; if (ch0 >= nch) ch0 = ((nch - 1) / PV_N) * PV_N; if (ch0 < 0) ch0 = 0; pv_ch0 = ch0;
    const int y0 = V_TOP + 20, rh = 16;
    if (stage == 1) {
        char b[16]; gfx_text(24, V_TOP, 0.75, 0x4D5980, 255, "ROW");
        for (int k = 0; k < PV_N && ch0 + k < nch; k++) { snprintf(b, sizeof b, "CH %02d", ch0 + k + 1); gfx_text(24 + 40 + k * 80, V_TOP, 0.75, PAL_VC[(ch0 + k) % 3], 255, b); }
        if (nch > PV_N) { snprintf(b, sizeof b, "%d/%d", ch0 / PV_N + 1, (nch + PV_N - 1) / PV_N); gfx_text(616 - gfx_text_w(0.75, b), V_TOP, 0.75, 0x4D5980, 255, b); }
        return;
    }
    int k = stage - 2, row = r - PV_R / 2 + k, y = y0 + k * rh;
    if (row < 0 || row >= nrows) return;
    if (row == r) gfx_rrect(20, y - 1, 600, rh, 3, 0x3DE0FF, 38, 0x3DE0FF, 38);
    char b[16]; snprintf(b, sizeof b, "%03d", row); gfx_text(24, y, 1.0, row == r ? 0xEBF0FF : (row % 4 == 0 ? 0x8594BD : 0x4D5980), 255, b);
    if (!valid || !song->pat[p]) return;
    for (int c = 0; c < PV_N && ch0 + c < nch; c++) {
        const ITCell *cell = &song->pat[p][(size_t)row * 64 + ch0 + c]; int x = 24 + 40 + c * 80;
        char nb[4], fb[4]; cell_note(cell, nb); cell_fx3(cell, fb);
        if (nb[0]) gfx_text(x, y, 1.0, row == r ? 0xFFFFFF : 0xDCE2F5, 255, nb);
        if (cell->has & IT_HAS_INST) { char ib[4]; snprintf(ib, sizeof ib, "%02d", cell->inst % 100); gfx_text(x + 28, y, 1.0, 0x8594BD, 255, ib); }
        if (fb[0]) { int cls = (cell->has & IT_HAS_CMD) ? fx_class(cell) : 1; gfx_text(x + 50, y, 1.0, FXCOL[cls < 6 ? cls : 5], 255, fb); }
    }
}
static void view_song(int stage) {
    char b[160];
    if (stage == 1) {
        snprintf(b, sizeof b, "%.26s", song->title[0] ? song->title : gname); gfx_text(24, V_TOP, 1.0, 0xEBF0FF, 255, b);
        snprintf(b, sizeof b, "Orders %d   Patterns %d   Channels %d   Samples %d   Instruments %d", song->nord, song->npat, song->nch, song->nsmp, song->ninst);
        gfx_text(24, V_TOP + 20, 1.0, 0x8594BD, 255, b);
        snprintf(b, sizeof b, "Speed %d   Tempo %d   %s   %s   %s%s", song->speed, song->tempo, song->flags & 1 ? "Stereo" : "Mono", song->flags & 8 ? "Linear slides" : "Amiga slides",
                 song->flags & 4 ? "Instruments" : "Samples", song->flags & 16 ? "   Old effects" : "");
        gfx_text(24, V_TOP + 40, 1.0, 0x8594BD, 255, b);
        gfx_text(24, V_TOP + 66, 0.75, 0x4D5980, 255, "SAMPLES");
        return;
    }
    int i = stage - 2, y = V_TOP + 84 + i * 12; double tn = now();
    for (int col = 0; col < 2; col++) {
        int n = 1 + i + col * SV_R; if (n > song->nsmp) break;
        int act = smp_t && tn - smp_t[n] < 0.3;
        snprintf(b, sizeof b, "%02d %.24s", n, song->smp[n].name);
        gfx_text(24 + col * 300, y, 0.75, act ? 0x3DE0FF : 0x8594BD, act ? 255 : 210, b);
    }
    if (i == SV_R - 1 && song->nsmp > 2 * SV_R) { snprintf(b, sizeof b, "+ %d more", song->nsmp - 2 * SV_R); gfx_text(616 - gfx_text_w(0.75, b), y, 0.75, 0x4D5980, 255, b); }
}

static double smp_at(const ITHwVoice *v, double idx) {       /* the sample at a position, -1..1; loops wrap, beyond the end 0 */
    const ITSmp *m = v->smp;
    if (idx >= (double)m->len) { if (!v->loop || v->le <= v->ls) return 0; idx = v->ls + fmod(idx - v->ls, (double)(v->le - v->ls)); }
    if (idx < 0) return 0;
    return m->is16 ? ((const int16_t *)m->data)[(uint32_t)idx] / 32768.0 : ((const int8_t *)m->data)[(uint32_t)idx] / 128.0;
}
static void view_scopes(int stage) {
    int nch = view_nch(), ch = stage - 1;
    int cols = 1; double best = 0;                                   /* the tile grid with the best tiles of about 2.2 : 1 */
    for (int c = 1; c <= 8; c++) { int rws = (nch + c - 1) / c; double w = 592.0 / c, h = (V_BOT - V_TOP) / (double)rws, q = w / 2.2 < h ? w / 2.2 : h; if (q > best) { best = q; cols = c; } }
    int rows = (nch + cols - 1) / cols, gap = 4;
    int tw = 592 / cols - gap, th = (V_BOT - V_TOP) / rows - gap;
    int tx = 24 + (ch % cols) * (592 / cols), ty = V_TOP + (ch / cols) * ((V_BOT - V_TOP) / rows);
    uint32_t lc = PAL_VC[ch % 3];
    gfx_rrect(tx, ty, tw, th, 4, PAL_FAINT, 22, PAL_FAINT, 22);
    if (th >= 24) { char nb[8]; snprintf(nb, sizeof nb, "%02d", ch + 1); gfx_text(tx + 4, ty + 2, 0.625, 0x4D5980, 255, nb); }
    double mid = ty + th / 2.0, half = th / 2.0 - 3;
    gfx_rect_a(tx + 2, (int)mid, tw - 4, 1, PAL_FAINT, 90);
    const ITHwVoice *v = &scv[ch];
    if (scgain[ch] < 1e-4 || !v->smp || !v->smp->data || v->smp->len < 2) return;
    double span = v->step * 700.0, g = scgain[ch] / 0.12; if (g > 1) g = 1;
    double stp = span / 300.0; if (stp < 1) stp = 1; double start = v->pos;
    for (double j = 0; j < 300; j++) { double idx = v->pos + j * stp; if (smp_at(v, idx - stp) < 0 && smp_at(v, idx) >= 0) { start = idx; break; } }   /* trigger: a rising zero crossing */
    int np = tw / 4; if (np > 96) np = 96; if (np < 16) np = 16;
    double lv = glv[ch]; uint32_t col = mixc(lc, 0xFFFFFF, 0.15 + 0.5 * lv);
    float px = 0, py = 0;
    for (int k = 0; k < np; k++) {
        float x = (float)(tx + 3 + (double)(tw - 6) * k / (np - 1)), y = (float)(mid - smp_at(v, start + span * k / (np - 1)) * g * half);
        if (k) { gfx_line(px, py, x, y, col, 255); if (tw > 120) gfx_line(px, py + 1, x, y + 1, col, 255); }
        px = x; py = y;
    }
}

static void view_mixer(int stage) {
    char b[120];
    if (stage == 1) {
        gfx_rrect(24, V_TOP, 304, V_BOT - V_TOP - 4, 6, PAL_FAINT, 22, PAL_FAINT, 22);
        double act = 0; for (int ch = 0; ch < 64; ch++) if (glv[ch] > act) act = glv[ch];
        ews_ang += gdt * 0.55 * 0.04; if (ews_ang > 6.2831853) ews_ang -= 6.2831853;
        ews_begin(ews_ang, 0.17, act, 24 + 152, V_TOP + (V_BOT - V_TOP) / 2 - 48, 284);
        int x = 344, y = V_TOP;
        gfx_text(x, y, 0.75, 0x4D5980, 255, "CARD"); y += 18;
        gfx_text(x, y, 1.0, 0xEBF0FF, 255, "TERRATEC EWS64"); y += 22;
        snprintf(b, sizeof b, "SAM9407   44.1 kHz   port %Xh", gbase); gfx_text(x, y, 0.75, 0x8594BD, 255, b); y += 16;
        snprintf(b, sizeof b, "Voices  %d / %d", used_now, nvoice); gfx_text(x, y, 1.0, 0x3DE0FF, 255, b); y += 26;
        double kb = card_words * 2.0 / 1024, tot = (MEMEND - 0x100000u) * 2.0 / 1024, f = kb / tot;
        gfx_text(x, y, 0.75, 0x4D5980, 255, "SAMPLE RAM"); y += 18;
        gfx_rrect(x, y, 272, 12, 4, 0x1B2238, 255, 0x1B2238, 255);
        int bw = (int)(272 * f + 0.5); if (bw < 4 && kb > 0) bw = 4; if (bw > 272) bw = 272;
        gfx_rrect(x, y, bw, 12, 4, f > 0.85 ? 0xFF7359 : 0x3DE0FF, 255, f > 0.85 ? 0xB04030 : 0xFF5CCC, 255); y += 20;
        snprintf(b, sizeof b, "%.2f of %.0f MB   (%.1f %%)", kb / 1024, tot / 1024, f * 100); gfx_text(x, y, 0.75, 0xEBF0FF, 255, b); y += 16;
        snprintf(b, sizeof b, "free %.2f MB", (tot - kb) / 1024); gfx_text(x, y, 0.75, 0x8594BD, 255, b); y += 26;
        gfx_text(x, y, 0.75, 0x4D5980, 255, "SONG"); y += 18;
        snprintf(b, sizeof b, "Samples %d   Stereo %d   Cross-bank %d", song->nsmp, st_stereo, st_cross); gfx_text(x, y, 0.75, 0x8594BD, 255, b); y += 16;
        snprintf(b, sizeof b, "Largest #%d  %.0f KB (16 bit)", st_maxn, st_maxlen * 2.0 / 1024); gfx_text(x, y, 0.75, 0x8594BD, 255, b); y += 16;
        snprintf(b, sizeof b, "Channels %d   Orders %d   Patterns %d", song->nch, song->nord, song->npat); gfx_text(x, y, 0.75, 0x8594BD, 255, b); y += 16;
        snprintf(b, sizeof b, "Stolen: audible %d   loud %d   all %d", stolen_total, stolen_loud, stolen_all); gfx_text(x, y, 0.75, 0x8594BD, 255, b); y += 16;
        snprintf(b, sizeof b, "Peak voices wanted %d", wanted_peak); gfx_text(x, y, 0.75, 0x8594BD, 255, b);
        return;
    }
    ews_draw(55);
}
static void view_keys(void) {
    static const char *const K[][2] = { { "F1 .. F8", "switch the view" }, { "Left / Right", "previous / next order" }, { "PgUp / PgDn", "pattern view: other channels" }, { "+ / -", "gain" },
                                       { "g / G", "gamma darker / lighter" }, { "F10", "back to the text screen" }, { "R", "repeat: once / next song / this song" }, { "ESC", "stop and back to the file list" } };
    for (unsigned i = 0; i < sizeof K / sizeof *K; i++) { gfx_text(24, V_TOP + (int)i * 20, 1.0, 0xDCE2F5, 255, K[i][0]); gfx_text(24 + 16 * 8, V_TOP + (int)i * 20, 1.0, 0x8594BD, 255, K[i][1]); }
    gfx_text(24, V_TOP + 170, 1.0, 0x4D5980, 255, "Levels follow the waveform of the samples (peak of the next 13 ms);");
    gfx_text(24, V_TOP + 190, 1.0, 0x4D5980, 255, "the notes and effects come from the pattern of the song.");
}
static void view_soon(void) {
    char b[80]; snprintf(b, sizeof b, "%s - not built yet", VIEWNAME[gview]);
    gfx_text(24, V_TOP + 30, 1.5, 0x8594BD, 255, b);
    gfx_text(24, V_TOP + 70, 1.0, 0x4D5980, 255, "A 3D view for the next version (3dfx).");
}

static void draw_play_stage(int stage) {
    int o, p, r;
    if (stage == 0) { eng_pos(&fo_, &fp_, &fr_); }
    o = fo_; p = fp_; r = fr_;
    if (stage == 0) {
        char b[160];
        gcard_fill();                                                      /* the whole screen by the fast fill: no clear needed */
        gcard(10, 8, 620, 464, 12);
        const char *ti = song->title[0] ? song->title : gname; snprintf(b, sizeof b, "%.38s", ti);
        gfx_text(24, 16, 1.5, 0xEBF0FF, 255, b);
        int el = (int)(now() - gplay_t0); snprintf(b, sizeof b, "%d:%02d", el / 60, el % 60);
        gfx_text(616 - gfx_text_w(1.5, b), 16, 1.5, 0x8594BD, 255, b);
        if (tp) snprintf(b, sizeof b, "Song %d/%d   Row %d   Tempo %d   Loop %s", tf_cur + 1, tf_n, r, eng_tempo(), tf_mode == 0 ? "hold" : tf_mode == 1 ? "restart" : tf_mode == 2 ? "live" : "exact"); else
        snprintf(b, sizeof b, "Order %d/%d   Pattern %d   Row %d   Tempo %d", o, song->nord, p, r, eng_tempo());
        gfx_text(24, 46, 1.0, 0x8594BD, 255, b);
        snprintf(b, sizeof b, "Voices %d/%d   Gain %.2f", used_now, nvoice, gain);
        gfx_text(616 - gfx_text_w(1.0, b), 46, 1.0, PAL_VC[0], 230, b);
        gfx_rrect(24, 70, 592, 6, 3, PAL_FAINT, 41, PAL_FAINT, 41);
        int pw = song->nord > 0 ? (int)(592.0 * (o + 1) / song->nord) : 0;
        if (pw > 4) { gfx_rrect(24, 70, pw, 6, 3, PAL_VC[0], 230, PAL_VC[1], 230); gfx_glow(24 + pw, 73, 14, PAL_VC[1], 200); }
        gfx_text(24, 82, 0.75, 0x4D5980, 255, gview == 0 ? "CHANNELS" : gview == 1 ? "PATTERN" : gview == 2 ? "SONG" : gview == 3 ? "KEYS" : VIEWNAME[gview]);
        { static const char *const RN[3] = { "R: PLAY ONCE", "R: THEN NEXT SONG", "R: REPEAT THIS SONG" }; gfx_text(616 - gfx_text_w(0.75, RN[rep_mode]), 82, 0.75, rep_mode ? 0x6BE07A : 0x4D5980, 255, RN[rep_mode]); }
        /* the view bar at the bottom */
        int x = 24;
        for (int v = 0; v < 8; v++) {
            snprintf(b, sizeof b, "F%d %s", v + 1, VIEWNAME[v]); int w = gfx_text_w(0.75, b);
            if (v == gview) gfx_rrect(x - 5, 448, w + 10, 16, 4, 0x3DE0FF, 46, 0x3DE0FF, 46);
            gfx_text(x, 451, 0.75, v == gview ? 0xEBF0FF : VIEWOK[v] ? 0x8594BD : 0x3A4566, 255, b);
            x += w + 14;
        }
        { int w = gfx_text_w(0.75, "F10 Text"); gfx_rrect(616 - w - 5, 448, w + 10, 16, 4, 0x6BE07A, 46, 0x6BE07A, 46); gfx_text(616 - w, 451, 0.75, 0xB8F5C0, 255, "F10 Text"); }     /* back to the text screen */
        return;
    }
    if (stage > view_stages()) { gfx_end(); return; }
    switch (gview) { case 0: view_channels(stage); break; case 1: view_pattern(stage); break; case 2: view_song(stage); break; case 3: view_keys(); break; case 4: view_scopes(stage); break; case 7: view_mixer(stage); break; default: view_soon(); break; }
}

/* the log lines of a song are collected in RAM and written to ITLOG.TXT when the song is over: a disk write during the playback stalled the tick loop for about half a second now and then */
static char lgbuf[160 * 1024]; static size_t lgn;
static void lg_add(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void lg_add(const char *fmt, ...) { if (lgn + 600 > sizeof lgbuf) return; va_list ap; va_start(ap, fmt); int n = vsnprintf(lgbuf + lgn, 600, fmt, ap); va_end(ap); if (n > 0) lgn += n < 600 ? n : 599; }
static void lg_flush(void) { if (!lgn) return; FILE *f = fopen("ITLOG.TXT", "a"); if (f) { fwrite(lgbuf, 1, lgn, f); fclose(f); } lgn = 0; }
/* a log line per second in ITLOG.TXT: what the tick loop and the drawing cost */
static long lg_pend;
static double lg_tick, lg_tickmax, lg_slice, lg_s0, lg_ch, lg_wait, lg_framewall, lg_framemax; static long lg_ticks, lg_s0n, lg_chn, lg_frames, lg_late; static double lg_latemax, lg_last;
static void lg_write(double el, int tempo) {
    double dt = now() - lg_last; if (dt <= 0) return;
    {
        lg_add("%6.1fs tempo %3d  ticks/s %5.1f (want %5.1f)  tick %5.2f ms (max %5.1f)  frames/s %5.2f  frame %5.0f ms (max %5.0f)  stage0 %5.2f ms  channel %5.2f ms  drawing %3.0f%%  idle %3.0f%%  late %ld (max %.0f ms)  waiting for the card %ld\n",
                el, tempo, lg_ticks / dt, tempo * 0.4, lg_ticks ? 1000.0 * lg_tick / lg_ticks : 0.0, lg_tickmax * 1000, lg_frames / dt, lg_frames ? 1000.0 * lg_framewall / lg_frames : 0.0, lg_framemax * 1000,
                lg_s0n ? 1000.0 * lg_s0 / lg_s0n : 0.0, lg_chn ? 1000.0 * lg_ch / lg_chn : 0.0, 100.0 * lg_slice / dt, 100.0 * (lg_wait - lg_slice) / dt, lg_late, lg_latemax * 1000, lg_pend);
    }
    lg_tick = lg_tickmax = lg_slice = lg_s0 = lg_ch = lg_wait = lg_framewall = lg_framemax = 0; lg_ticks = lg_s0n = lg_chn = lg_frames = lg_late = 0; lg_latemax = 0; lg_pend = 0; lg_last = now();
}
static int gst = -1;                                   /* stage of the frame being drawn, -1 = none */
static double gframe0, gdraw_total; static long gframes, glate; static double glate_max;
static void gfx_slice(double deadline) {                /* draws until the deadline (or the end of the frame) */
    double w = now();
    if (gst < 0) { if (gfx_pending() >= gfx_nbuf() - 1) { lg_pend++; return; } gdt = (w - gframe0) / 0.04; if (gdt > 8) gdt = 8; gframe0 = w; gst = 0; }
    int nch = view_stages();
    while (gst >= 0 && now() < deadline) {
        double a = now();
        draw_play_stage(gst);
        double b = now(); lg_slice += b - a;
        if (gst == 0) { lg_s0 += b - a; lg_s0n++; } else if (gst <= nch) { lg_ch += b - a; lg_chn++; }
        if (gst > nch) { gst = -1; gframes++; gdraw_total += b - gframe0; lg_frames++; lg_framewall += b - gframe0; if (b - gframe0 > lg_framemax) lg_framemax = b - gframe0; break; }
        gst++;
    }
}

/* ---------------- the text mode interface: F1 channels, F2 pattern, F3 song, F4 keys; it uses the whole text mode (80x25 up to 132x60 and more) ---------------- */
static const uint8_t TXFX[6] = { C_DGREY, C_YELLOW, C_LCYAN, C_LMAGENTA, C_LRED, C_LGREEN };     /* the colour of an effect class, like FXCOL of the graphics */
static int tv_n = 6;                                  /* pattern view: channels shown (set by the drawing) */

/* ---- spectrum: the card mixes, so the CPU has no output signal. We rebuild ~11.6 ms of the mix from the loudest voice of each channel (sample x gain, read at the voice's own pitch) and run an FFT over it. An approximation, not a measurement. ---- */
#define SP_ON 1
#define SPN 1024
static double sp_re[SPN], sp_im[SPN], sp_val[2][256];
static void sp_fft(void) {
    for (int i = 1, j = 0; i < SPN; i++) { int bit = SPN >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) { double t = sp_re[i]; sp_re[i] = sp_re[j]; sp_re[j] = t; t = sp_im[i]; sp_im[i] = sp_im[j]; sp_im[j] = t; } }
    for (int len = 2; len <= SPN; len <<= 1) {
        double ang = -6.283185307179586 / len, wr = cos(ang), wi = sin(ang);
        for (int i = 0; i < SPN; i += len) { double cr = 1, ci = 0;
            for (int k = 0; k < len / 2; k++) {
                double ur = sp_re[i + k], ui = sp_im[i + k], xr = sp_re[i + k + len / 2], xi = sp_im[i + k + len / 2], vr = xr * cr - xi * ci, vi = xr * ci + xi * cr;
                sp_re[i + k] = ur + vr; sp_im[i + k] = ui + vi; sp_re[i + k + len / 2] = ur - vr; sp_im[i + k + len / 2] = ui - vi;
                double t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t; } }
    }
}
static int sp_tick;
/* One complex FFT gives both sides: left in the real part, right in the imaginary part, split afterwards. Levels: 0..1 for -66 .. -6 dB, log frequency 80 Hz .. 16 kHz. */
static void sp_update(int nch, int nb) {
    memset(sp_re, 0, sizeof sp_re); memset(sp_im, 0, sizeof sp_im);
    for (int ch = 0; ch < nch; ch++) {
        const ITHwVoice *v = &scv[ch];
        if (scgain[ch] < 1e-4 || !v->smp || !v->smp->data || v->smp->len < 2) continue;
        double el, er; eff_gains(v, &el, &er); el *= gain; er *= gain;
        for (int j = 0; j < SPN; j++) { double w = smp_at(v, v->pos + j * v->step); sp_re[j] += w * el; sp_im[j] += w * er; }
    }
    { double mr = 0, mi = 0; for (int j = 0; j < SPN; j++) { mr += sp_re[j]; mi += sp_im[j]; } mr /= SPN; mi /= SPN; for (int j = 0; j < SPN; j++) { sp_re[j] -= mr; sp_im[j] -= mi; } }     /* no DC: a sample that does not sit on zero would fill the lowest bands */
    for (int j = 0; j < SPN; j++) { double h = 0.5 - 0.5 * cos(6.283185307179586 * j / (SPN - 1)); sp_re[j] *= h; sp_im[j] *= h; }
    sp_fft();
    static double mag[2][SPN / 2 + 1];
    for (int k = 0; k <= SPN / 2; k++) { int n = (SPN - k) & (SPN - 1);
        double ar = (sp_re[k] + sp_re[n]) / 2, ai = (sp_im[k] - sp_im[n]) / 2, br = (sp_im[k] + sp_im[n]) / 2, bi = (sp_re[n] - sp_re[k]) / 2;
        mag[0][k] = hypot(ar, ai); mag[1][k] = hypot(br, bi); }
    double binhz = (double)RATE / SPN;
    for (int sd = 0; sd < 2; sd++) for (int b = 0; b < nb; b++) {
        double f0 = 16000.0 * pow((double)b / nb, 2.2), f1 = 16000.0 * pow((double)(b + 1) / nb, 2.2), m = 0, x0 = f0 / binhz, x1 = f1 / binhz;
        if (x1 - x0 < 1.0) { double xc = (x0 + x1) / 2; int i0 = (int)xc; if (i0 > SPN / 2 - 2) i0 = SPN / 2 - 2; double fr = xc - i0; m = mag[sd][i0] + (mag[sd][i0 + 1] - mag[sd][i0]) * fr; }
        else for (int i = (int)x0; i <= (int)x1 && i < SPN / 2; i++) if (mag[sd][i] > m) m = mag[sd][i];
        m = m * 4.0 / SPN;
        double db = m > 1e-9 ? 20.0 * log10(m) : -99.0, val = (db + 66.0) / 60.0; val = val < 0 ? 0 : val > 1 ? 1 : val;
        if (val > sp_val[sd][b]) sp_val[sd][b] += (val - sp_val[sd][b]) * 0.8; else sp_val[sd][b] -= 0.05; if (sp_val[sd][b] < 0) sp_val[sd][b] = 0;
    }
}
static void t_spectrum(int top, int h, int nch) {    /* h rows: left on top, right below; one band per column; with the user font 8 levels per row, else half blocks; green / cyan / blue by height like the Open Cubic Player */
    int nb = SW - 2; if (nb > 250) nb = 250; if (nb < 8) return;
    if ((sp_tick++ & 1) == 0) sp_update(nch, nb);
    int hh = (h - 1) / 2, x0 = 1 + (SW - 2 - nb) / 2, per = scfont == 1 ? 8 : 2, levels = hh * per;
    if (hh < 2) return;
    text(0, top, ATTR(C_DGREY, C_BLACK), "L", 1); text(0, top + hh + 1, ATTR(C_DGREY, C_BLACK), "R", 1);
    for (int sd = 0; sd < 2; sd++) { int base = top + sd * (hh + 1);
        for (int b = 0; b < nb; b++) {
            int lv = (int)(sp_val[sd][b] * levels + 0.5);
            for (int r = 0; r < hh; r++) {
                int y = base + hh - 1 - r, c = 0x20; double q = (double)(r + 1) / hh; int col = q > 0.66 ? C_LBLUE : q > 0.33 ? C_LCYAN : C_LGREEN;
                if (per == 8) { int rem = lv - r * 8; if (rem >= 8) c = 0x80 + 36; else if (rem > 0) c = 0x80 + 36 + (8 - rem); }
                else { int lo = r * 2; if (lv >= lo + 2) c = 0xDB; else if (lv == lo + 1) c = 0xDC; }
                put(x0 + b, y, c, ATTR(col, C_BLACK));
            }
        }
    }
}
static void t_channels(int top, int bot, double now_t) {
    int nch = view_nch(), R = bot - top + 1;
    int sph = SP_ON && R >= 30 ? (R / 3 > 25 ? 25 : R / 3) : 0;      /* rows of the spectrum at the bottom */
    if (sph) { t_spectrum(bot - sph + 1, sph, nch); bot -= sph + 1; R = bot - top + 1; }
    int cols = (nch + R - 1) / R; if (cols < 1) cols = 1; if (cols > 4) cols = 4;
    int rows = (nch + cols - 1) / cols, colw = SW / cols;
    int panw = colw >= 50 ? 11 : colw >= 30 ? 7 : 0, notew = colw >= 36 ? 4 : 0, fxw = 0;
    int barw = colw - 5 - notew - panw - (panw ? 1 : 0); if (colw >= 56) { fxw = colw >= 90 ? 14 : 8; barw -= fxw + 1; }
    if (barw > 60) { fxw += barw - 60; barw = 60; if (fxw > 26) fxw = 26; }
    for (int ch = 0; ch < nch; ch++) {
        int cx = (ch / rows) * colw, cy = top + ch % rows;
        double L = chl[ch] * gain, Rr = chr_[ch] * gain, mx = L > Rr ? L : Rr;
        double db = mx > 1e-6 ? 20.0 * log10(mx) : -99.0;
        (void)db; double f = level_step(ch);                 /* the same level as the graphics: peak of the next 13 ms of the waveform, fast attack */
        textf(cx + 1, cy, ATTR(C_DGREY, C_BLACK), "%02d", ch + 1);
        int cells = (int)(f * barw + 0.5);
        for (int k = 0; k < barw; k++) {
            double q = (double)(k + 1) / barw; int col = q > 0.85 ? C_LRED : q > 0.62 ? C_YELLOW : C_LGREEN;
            if (k < cells) put(cx + 4 + k, cy, 0xDB, ATTR(col, C_BLACK)); else put(cx + 4 + k, cy, 0xFA, ATTR(C_DGREY, C_BLACK));
        }
        int x = cx + 4 + barw + 1;
        if (notew && ch_note[ch][0]) { double age = now_t - ch_note_t[ch]; text(x, cy, ATTR(age < 0.25 ? C_WHITE : C_GREY, C_BLACK), ch_note[ch], -1); }
        x += notew;
        if (fxw && ch_fx[ch][0]) { double age = now_t - ch_fx_t[ch]; if (age < 2.5) text(x, cy, ATTR(age < 1.0 ? TXFX[ch_fxcls[ch] < 6 ? ch_fxcls[ch] : 5] : C_DGREY, C_BLACK), ch_fx[ch], fxw - 1); }
        x += fxw ? fxw + 1 : 0;
        if (panw) {
            for (int k = 0; k < panw; k++) put(x + k, cy, k == panw / 2 ? 0xC5 : 0xC4, ATTR(C_DGREY, C_BLACK));
            if (panlive[ch]) { int m = (int)(panpos[ch] * (panw - 1) + 0.5); put(x + m, cy, 0xFE, ATTR(f > 0.02 ? C_LCYAN : C_DGREY, C_BLACK)); }
        }
    }
}

static void t_scopes(int top, int bot) {             /* F5 in the text mode: one tile per channel, the waveform of its loudest voice (like the graphics scopes), half blocks give 2 levels per row */
    int nch = view_nch(), R = bot - top + 1, cols = 1; double best = 0;
    for (int c = 1; c <= 8; c++) { int rws = (nch + c - 1) / c; double w = (double)SW / c, h = (double)R / rws * 2.0, q = w / 2.2 < h ? w / 2.2 : h; if (q > best) { best = q; cols = c; } }
    int rows = (nch + cols - 1) / cols, cw = SW / cols, chh = R / rows;
    static const uint8_t VC[3] = { C_LCYAN, C_LGREEN, C_LMAGENTA };
    for (int ch = 0; ch < nch; ch++) {
        int tx = (ch % cols) * cw, ty = top + (ch / cols) * chh, tw = cw - 1, th = chh; if (th > 1 && rows > 1) th--;
        if (tw < 6 || th < 2) continue;
        int mid = ty + th / 2;
        for (int x = 0; x < tw; x++) put(tx + x, mid, 0xC4, ATTR(C_DGREY, C_BLACK));
        textf(tx, ty, ATTR(C_DGREY, C_BLACK), "%02d", ch + 1);
        const ITHwVoice *v = &scv[ch];
        if (scgain[ch] < 1e-4 || !v->smp || !v->smp->data || v->smp->len < 2) continue;
        double span = v->step * 700.0, g = scgain[ch] / 0.12; if (g > 1) g = 1;
        double stp = span / 300.0; if (stp < 1) stp = 1; double start = v->pos;
        for (double j = 0; j < 300; j++) { double idx = v->pos + j * stp; if (smp_at(v, idx - stp) < 0 && smp_at(v, idx) >= 0) { start = idx; break; } }
        if (scfont == 1) {                           /* the pixel version: 8 levels per character row */
            int lv8 = th * 8, m8 = lv8 / 2, pv = -1; double am = (lv8 - 1) / 2.0; uint8_t cl = glv[ch] > 0.5 ? C_WHITE : VC[ch % 3];
            for (int x = 0; x < tw; x++) {
                int y = m8 - (int)floor(smp_at(v, start + span * x / (tw - 1)) * g * am + 0.5); if (y < 0) y = 0; if (y > lv8 - 1) y = lv8 - 1;
                int a2 = pv < 0 ? y : pv, b2 = y; if (a2 > b2) { int t2 = a2; a2 = b2; b2 = t2; }
                for (int r = a2 / 8; r <= b2 / 8; r++) { int lo = r == a2 / 8 ? a2 % 8 : 0, hi = r == b2 / 8 ? b2 % 8 : 7; put(tx + x, ty + r, 0x80 + sp_idx[lo][hi], ATTR(cl, C_BLACK)); }
                pv = y;
            }
            continue;
        }
        int lev = th * 2, c0 = lev / 2, prev = -1; double amp = (lev - 1) / 2.0;
        uint8_t col = glv[ch] > 0.5 ? C_WHITE : VC[ch % 3];
        for (int x = 0; x < tw; x++) {
            int y = c0 - (int)floor(smp_at(v, start + span * x / (tw - 1)) * g * amp + 0.5); if (y < 0) y = 0; if (y > lev - 1) y = lev - 1;
            int a = prev < 0 ? y : prev, b = y; if (a > b) { int t = a; a = b; b = t; }
            for (int l = a; l <= b; l++) { int r = l / 2, ex = (int)text_get(tx + x, ty + r);
                int ch2 = (l & 1) ? 0xDC : 0xDF; if (ex == 0xDC && ch2 == 0xDF) ch2 = 0xDB; else if (ex == 0xDF && ch2 == 0xDC) ch2 = 0xDB; else if (ex == 0xDB) ch2 = 0xDB;
                put(tx + x, ty + r, ch2, ATTR(col, C_BLACK)); }
            prev = y;
        }
    }
}
static void t_pattern(int top, int bot, int p, int r) {
    int nch = view_nch(), wide = 0, cw = 11, oi = 4, ov = 7, of = 7;
    { static const int TW[3] = { 11, 15, 18 }; int fit = (SW - 6) / nch, want = nch < 8 ? nch : 8, tier = 0;     /* the widest tier in which all channels fit, else the widest with 8 channels: few channels (MOD) get more room than 64 (IT) */
      for (int t = 2; t >= 1; t--) if (fit >= TW[t] || (SW - 6) / TW[t] >= want) { tier = t; break; }
      cw = TW[tier]; wide = tier > 0; if (tier == 1) { oi = 4; ov = 7; of = 11; } else if (tier == 2) { oi = 5; ov = 9; of = 14; } }
    int n = (SW - 6) / cw; if (n > nch) n = nch; if (n < 1) n = 1; tv_n = n;
    int ch0 = pv_ch0; if (ch0 >= nch) ch0 = ((nch - 1) / n) * n; if (ch0 < 0) ch0 = 0; pv_ch0 = ch0;
    int valid = p >= 0 && p < song->npat && song->pat[p], nrows = valid ? song->rows[p] : 64, R = bot - top;
    text(1, top, ATTR(C_DGREY, C_BLACK), "ROW", -1);
    for (int c = 0; c < n && ch0 + c < nch; c++) {
        int x = 5 + c * cw; if (wide) textf(x, top, ATTR(C_LCYAN, C_BLACK), "%02d", ch0 + c + 1); else textf(x, top, ATTR(C_LCYAN, C_BLACK), "CH %02d", ch0 + c + 1);      /* the wide tiers have the column labels next to the number */
        if (wide) { text(x + oi, top, ATTR(C_DGREY, C_BLACK), "in", -1); text(x + ov, top, ATTR(C_DGREY, C_BLACK), "vol", -1); text(x + of, top, ATTR(C_DGREY, C_BLACK), "fx", -1); text(x + cw - 1, top, ATTR(C_DGREY, C_BLACK), "\xB3", -1); }
    }
    if (nch > n) textf(SW - 8, top, ATTR(C_DGREY, C_BLACK), "%d/%d", ch0 / n + 1, (nch + n - 1) / n);
    for (int k = 0; k < R; k++) {
        int row = r - R / 2 + k, y = top + 1 + k; if (row < 0 || row >= nrows) continue;
        int cur = row == r, bg = cur ? C_BLUE : C_BLACK, dist = row > r ? row - r : r - row;
        int near = cur || dist <= R / 4;                                   /* the reading zone around the current row is bright, the rest fades */
        if (cur) for (int x = 0; x < SW; x++) put(x, y, ' ', ATTR(C_WHITE, C_BLUE));
        textf(1, y, ATTR(cur ? C_WHITE : row % 4 == 0 ? (near ? C_LCYAN : C_GREY) : C_DGREY, bg), "%03d", row);
        if (!valid) continue;
        for (int c = 0; c < n && ch0 + c < nch; c++) {
            const ITCell *cell = &song->pat[p][(size_t)row * 64 + ch0 + c]; int x = 5 + c * cw;
            char nb[4], fb[4], vb[4]; cell_note(cell, nb);
            int ncol = cur ? C_WHITE : near ? C_GREY : C_DGREY;
            if (nb[0] == '=' || nb[0] == '^') ncol = C_LRED; else if (nb[0] == '~') ncol = C_YELLOW; else if (nb[0] && near && !cur) ncol = C_WHITE;
            if (nb[0]) text(x, y, ATTR(ncol, bg), nb, -1); else text(x, y, ATTR(C_DGREY, bg), "\xFA\xFA\xFA", -1);
            if (cell->has & IT_HAS_INST) textf(x + oi, y, ATTR(near ? C_LCYAN : C_CYAN, bg), "%02d", cell->inst % 100); else text(x + oi, y, ATTR(C_DGREY, bg), "\xFA\xFA", -1);
            if (wide) {
                ITCell cv = *cell, cf = *cell; cv.has &= ~IT_HAS_CMD; cf.has &= ~IT_HAS_VOL; cell_fx3(&cv, vb); cell_fx3(&cf, fb);
                if (vb[0]) text(x + ov, y, ATTR(vb[0] == 'v' ? (near ? C_LGREEN : C_GREEN) : vb[0] == 'p' ? C_LMAGENTA : C_YELLOW, bg), vb, -1); else text(x + ov, y, ATTR(C_DGREY, bg), "\xFA\xFA\xFA", -1);
                if (fb[0]) { int cls = fx_class(&cf); text(x + of, y, ATTR(TXFX[cls < 6 ? cls : 5], bg), fb, -1); } else text(x + of, y, ATTR(C_DGREY, bg), "\xFA\xFA\xFA", -1);
                put(x + cw - 1, y, 0xB3, ATTR(C_DGREY, bg));
            } else {
                cell_fx3(cell, fb);
                if (fb[0]) { int cls = (cell->has & IT_HAS_CMD) ? fx_class(cell) : 1; text(x + 7, y, ATTR(TXFX[cls < 6 ? cls : 5], bg), fb, -1); } else text(x + 7, y, ATTR(C_DGREY, bg), "\xFA\xFA\xFA", -1);
            }
        }
    }
}
static void t_song(int top, int bot, double now_t) {
    char b[160]; double kb = card_words * 2.0 / 1024, tot = (MEMEND - 0x100000u) * 2.0 / 1024, f = kb / tot;
    textf(1, top, ATTR(C_WHITE, C_BLACK), "%.60s", song->title[0] ? song->title : gname);
    textf(1, top + 1, ATTR(C_GREY, C_BLACK), "Orders %d   Patterns %d   Channels %d   Samples %d   Instruments %d   Speed %d   Tempo %d", song->nord, song->npat, song->nch, song->nsmp, song->ninst, song->speed, song->tempo);
    textf(1, top + 2, ATTR(C_GREY, C_BLACK), "%s   %s   %s%s", song->flags & 1 ? "Stereo" : "Mono", song->flags & 8 ? "Linear slides" : "Amiga slides", song->flags & 4 ? "Instruments" : "Samples", song->flags & 16 ? "   Old effects" : "");
    text(1, top + 4, ATTR(C_DGREY, C_BLACK), "CARD  TERRATEC EWS64  SAM9407  44.1 kHz", -1);
    textf(1, top + 5, ATTR(C_LCYAN, C_BLACK), "Voices %d / %d     stolen: audible %d, loud %d, all %d     wanted peak %d", used_now, nvoice, stolen_total, stolen_loud, stolen_all, wanted_peak);
    int bw = SW - 40 > 20 ? (SW - 40 < 60 ? SW - 40 : 60) : 20, fill = (int)(bw * f + 0.5); if (fill < 1 && kb > 0) fill = 1;
    text(1, top + 6, ATTR(C_GREY, C_BLACK), "Sample RAM", -1);
    for (int k = 0; k < bw; k++) put(12 + k, top + 6, k < fill ? 0xDB : 0xFA, ATTR(k < fill ? (f > 0.85 ? C_LRED : C_LCYAN) : C_DGREY, C_BLACK));
    snprintf(b, sizeof b, "%.2f of %.0f MB (%.1f %%)   free %.2f MB", kb / 1024, tot / 1024, f * 100, (tot - kb) / 1024);
    text(13 + bw, top + 6, ATTR(C_GREY, C_BLACK), b, SW - 14 - bw);
    textf(12, top + 7, ATTR(C_GREY, C_BLACK), "%d stereo samples, %d cross-bank, largest #%d (%.0f KB)", st_stereo, st_cross, st_maxn, st_maxlen * 2.0 / 1024);
    int y0 = top + 10; text(1, y0 - 1, ATTR(C_DGREY, C_BLACK), "SAMPLES", -1);
    int R = bot - y0 + 1, colw = 36, cols = SW / colw; if (cols < 1) cols = 1;
    for (int n = 1; n <= song->nsmp; n++) {
        int col = (n - 1) / R; if (col >= cols) break;
        int x = 1 + col * colw, y = y0 + (n - 1) % R;
        int act = smp_t && now_t - smp_t[n] < 0.3;
        textf(x, y, ATTR(act ? C_LCYAN : C_GREY, C_BLACK), "%02d %-22.22s %4luK", n, song->smp[n].name, (unsigned long)(song->smp[n].len * (song->smp[n].is16 ? 2 : 1) / 1024));
    }
}
static void t_keys(int top) {
    static const char *const K[][2] = { { "F1 .. F4", "channels / pattern / song / keys" }, { "Left / Right", "previous / next order" }, { "PgUp / PgDn", "pattern view: other channels" }, { "+ / -", "gain" },
                                       { "M", "text mode: the next size (80x25 .. VESA text modes of the card)" }, { "R", "repeat: once / next song / this song" }, { "ESC", "stop and back to the file list" } };
    for (unsigned i = 0; i < sizeof K / sizeof *K; i++) { text(2, top + (int)i, ATTR(C_WHITE, C_BLACK), K[i][0], -1); text(18, top + (int)i, ATTR(C_GREY, C_BLACK), K[i][1], -1); }
}
static void draw_play(const char *name, double elapsed) {
    int o, p, r; eng_pos(&o, &p, &r); double tn = now();
    cls(ATTR(C_GREY, C_BLACK));
    fillrow(0, ATTR(C_WHITE, C_BLUE)); textf(1, 0, ATTR(C_WHITE, C_BLUE), "ngDream  %s", song->title[0] ? song->title : name);
    textf(SW - 24, 0, ATTR(C_LCYAN, C_BLUE), "SAM9407  %d/%d voices", used_now, nvoice);
    textf(1, 1, ATTR(C_GREY, C_BLACK), "%s", name);
    { static const char *const RN[3] = { "R: play once", "R: then next song", "R: repeat this song" }; textf(SW - 21, 1, ATTR(rep_mode ? C_LGREEN : C_DGREY, C_BLACK), "%s", RN[rep_mode]); }
    if (tp) textf(1, 2, ATTR(C_WHITE, C_BLACK), "Song %d/%d Row %3d Tempo %3d Time %d:%02d Mute %c%c%c%c L:%s B:%s K:%s U:%s F:%s T:%d", tf_cur + 1, tf_n, r, eng_tempo(), (int)elapsed / 60, (int)elapsed % 60, (xplay_mute & 1) ? '-' : '1', (xplay_mute & 2) ? '-' : '2', (xplay_mute & 4) ? '-' : '3', (xplay_mute & 8) ? '-' : '4', tf_mode == 0 ? "hold" : tf_mode == 1 ? "restart" : tf_mode == 2 ? "live" : "exact", tf_vb ? "on" : "off", tf_lat ? "on" : "off", tf_g ? "on" : "off", tf_flt ? "on" : "off", tf_sil);
    else textf(1, 2, ATTR(C_WHITE, C_BLACK), "Order %3d/%d   Pattern %3d   Row %3d   Tempo %3d   Time %d:%02d   Gain %.2f", o, song->nord, p, r, eng_tempo(), (int)elapsed / 60, (int)elapsed % 60, gain);
    { int bw = SW - 2, fill = song->nord > 0 ? (int)((double)bw * (o + 1) / song->nord + 0.5) : 0;
      for (int k = 0; k < bw; k++) put(1 + k, 3, k < fill ? 0xDC : 0xFA, ATTR(k < fill ? C_LCYAN : C_DGREY, C_BLACK)); }
    int top = 5, bot = SH - 2;
    if (gview == 4 || (gview == 0 && SP_ON)) { if (!scfont) scfont_load(); } else if (scfont == 1) scfont_restore();
    switch (gview) { case 1: t_pattern(top, bot, p, r); break; case 2: t_song(top, bot, tn); break; case 3: t_keys(top); break; case 4: t_scopes(top, bot); break; default: t_channels(top, bot, tn); break; }
    fillrow(SH - 1, ATTR(C_BLACK, C_GREY));
    { static const char *const T[5] = { "F1 Channels", "F2 Pattern", "F3 Song", "F4 Keys", "F5 Scopes" }; int x = 1;
      for (int v = 0; v < 5; v++) { int a = v == gview ? ATTR(C_WHITE, C_BLUE) : ATTR(C_BLACK, C_GREY); text(x, SH - 1, a, T[v], -1); x += (int)strlen(T[v]) + 2; }
      if (g_avail) { text(x, SH - 1, ATTR(C_BLACK, C_LGREEN), "F10 3dfx", -1); x += 10; }
      textf(x + 2, SH - 1, ATTR(C_BLACK, C_GREY), "S setup   M mode %dx%d   ESC stop   Left/Right order   +/- gain", SW, SH); }
    show();
}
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
static void stall_log(const char *what, double d, double at) {      /* a section of the play loop took more than 100 ms: where and how long */
    lg_add("  STALL %.0f ms in: %s (at %.1f s)\n", d * 1000, what, at);
}
static void gfx_toggle(void) {
    if (gmode) { gfx_close(); gmode = 0; textmode3(1); gview = cfg_vt; }
    else { if (gfx_open(gfx_ovl)) { message(gfx_error()); return; } gmode = 1; ews_init(); gamma_load(); gfx_gamma(ggamma); gview = cfg_vg; }
    gst = -1; pv_ch0 = 0;
    lg_add("---- switched to %s\n", gmode ? "3dfx graphics" : "text screen");
}

static void flt_apply(void) { if (tf_flt && !nocard_g) for (int v = 0; v < nvoice; v++) sam_voice_filter(v, 0, 255); }
static void stop_all(void) {
    nfree = 0;
    for (int v = nvoice - 1; v >= 0; v--) { sam_voice_stop(v); freev[nfree++] = v; }
    for (int i = 0; i < NSLOT; i++) { slot[i].hw[0] = slot[i].hw[1] = -1; slot[i].smp = NULL; }
}

/* TFMX as an ITSong: the whole sample file is one 8 bit sample (the card plays Paula channels from offsets into it), one empty pattern */
static ITSong *tf_build_song(const TfmxSong *t, int voices) {
    ITSong *s = calloc(1, sizeof *s); if (!s) return NULL;
    snprintf(s->title, sizeof s->title, "%s", t->text[0]);
    s->nord = 1; s->npat = 1; s->speed = 6; s->tempo = 125; s->flags = 1; s->gv = 128; s->mv = 128; s->nch = voices;
    s->nsmp = 1; s->smp = calloc(3, sizeof(ITSmp)); s->pat = calloc(1, sizeof(ITCell *)); s->rows = calloc(1, sizeof(int));
    if (!s->smp || !s->pat || !s->rows) { xadapt_free(s); return NULL; }
    s->rows[0] = 1; s->pat[0] = calloc(64, sizeof(ITCell)); if (!s->pat[0]) { xadapt_free(s); return NULL; }
    ITSmp *d = &s->smp[1]; snprintf(d->name, sizeof d->name, "sample file"); d->len = (uint32_t)t->nsmpl; d->le = d->len; d->c5spd = 8363; d->vol = 64; d->gvl = 64; d->data = t->nsmpl ? (void *)t->smpl : NULL;
    return s;
}
static void song_free(void) {
    if (tp) { tfp_free(tp); tp = NULL; xadapt_free(song); tfmx_free(ts); ts = NULL; }
    else if (xs) { xplay_free(xp); xp = NULL; xadapt_free(song); xsong_free(xs); free(xs); xs = NULL; }
    else { if (pl) itp_free(pl); it_free(song); }
    pl = NULL; song = NULL;
}
static int ismod(const char *path) { size_t l = strlen(path); return l > 4 && (!strcasecmp(path + l - 4, ".mod") || !strcasecmp(path + l - 4, ".nst")); }
static int play_ended;     /* the last song ended by itself (not ESC, not an error): the next one of the folder follows */
static int play_song(const char *path, const char *name) {      /* 0 = ok, 1 = card error */
    play_ended = 0;
    FILE *f = fopen(path, "rb"); if (!f) { message("cannot open the file"); return 0; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc(n); if (!buf || fread(buf, 1, n, f) != (size_t)n) { fclose(f); free(buf); message("read error"); return 0; } fclose(f);
    status("loading ...");
    int err = 0; song = NULL; xs = NULL; xp = NULL; tp = NULL; ts = NULL; tfacc = 0;
    if (tfmx_is_song_name(path)) {                             /* TFMX: mdat.NAME + smpl.NAME or NAME.TFX + NAME.SAM */
        char sp[300]; int pr = tfmx_partner(path, sp, sizeof sp);
        if (pr) { free(buf); message("TFMX: the sample file (smpl.NAME / NAME.SAM) is missing"); return 0; }
        FILE *g = fopen(sp, "rb"); long ns = 0; uint8_t *sb = NULL;
        if (g) { fseek(g, 0, SEEK_END); ns = ftell(g); fseek(g, 0, SEEK_SET); sb = malloc(ns ? ns : 1); if (!sb || fread(sb, 1, (size_t)ns, g) != (size_t)ns) { free(sb); sb = NULL; } fclose(g); }
        if (!sb) { free(buf); message("TFMX: cannot read the sample file"); return 0; }
        ts = tfmx_load(buf, (size_t)n, sb, (size_t)ns, &err); free(sb);
        if (ts) { int idx[32]; int k = tfmx_subsongs(ts, idx, 32); if (k < 1) { k = 1; idx[0] = 0; } tf_n = k; tf_cur = 0; if (!strcmp(path, tf_path) && tf_start > 0 && tf_start < k) tf_cur = tf_start; tf_path[0] = 0;
#ifdef SIMCARD
            if (getenv("TFMODE")) tf_mode = atoi(getenv("TFMODE")); if (getenv("TFBUF")) tf_vb = atoi(getenv("TFBUF")); if (getenv("TFLAG")) tf_lat = atoi(getenv("TFLAG")); if (getenv("TFG")) tf_g = atoi(getenv("TFG"));
            { if (getenv("TFMUTE")) xplay_mute = strtoull(getenv("TFMUTE"), 0, 0); }
            if (getenv("TFSUB")) { tf_cur = atoi(getenv("TFSUB")); if (tf_cur >= k) tf_cur = 0; }
#endif
            memcpy(tf_idx, idx, sizeof idx); tp = tfp_new(ts, idx[tf_cur], RATE); if (tp) { song = tf_build_song(ts, tfp_voices(tp)); if (song) song->nord = tf_n; } if (!song) { if (tp) tfp_free(tp); tp = NULL; tfmx_free(ts); ts = NULL; } }
    }
    else if (n > 4 && !memcmp(buf, "IMPM", 4)) song = it_load(buf, n, &err);
    else {                                                       /* MOD, S3M and XM: the engines of the ngPlayer with the hardware interface, seen through the adapter */
        xs = calloc(1, sizeof *xs); int r = -1;
        if (xs) {
            if (n > 0x30 && !memcmp(buf + 0x2C, "SCRM", 4)) r = xs3m_load(xs, buf, (size_t)n);
            else if (n > 80 && !memcmp(buf, "Extended Module: ", 17)) r = xxm_load(xs, buf, (size_t)n);
            else if (dbm_probe(buf, (size_t)n)) r = xdbm_load(xs, buf, (size_t)n);          /* the same order as the ngPlayer */
            else if (mdl_probe(buf, (size_t)n)) r = xmdl_load(xs, buf, (size_t)n);
            else if (psm_probe(buf, (size_t)n)) r = xpsm_load(xs, buf, (size_t)n);
            else if (far_probe(buf, (size_t)n)) r = xfar_load(xs, buf, (size_t)n);
            else if (sfx_probe(buf, (size_t)n)) r = xsfx_load(xs, buf, (size_t)n);
            else if (amf_probe(buf, (size_t)n)) r = xamf_load(xs, buf, (size_t)n);
            else if (dsm_probe(buf, (size_t)n)) r = xdsm_load(xs, buf, (size_t)n);
            else if (asylum_probe(buf, (size_t)n)) r = xasylum_load(xs, buf, (size_t)n);
            else if (mtm_probe(buf, (size_t)n)) r = xmtm_load(xs, buf, (size_t)n);
            else if (s669_probe(buf, (size_t)n)) r = xs669_load(xs, buf, (size_t)n);
            else if (ult_probe(buf, (size_t)n)) r = xult_load(xs, buf, (size_t)n);
            else if (ptm_probe(buf, (size_t)n)) r = xptm_load(xs, buf, (size_t)n);
            else if (stm_probe(buf, (size_t)n)) r = xstm_load(xs, buf, (size_t)n);
            else if (ismod(path)) r = xmod_load(xs, buf, (size_t)n);
        }
        if (!r) { ngp_it_tables_init(); xp = xplay_new(xs, RATE); song = xadapt_build(xs); }
        if (!song) { if (xp) xplay_free(xp); xp = NULL; if (xs) { if (!r) xsong_free(xs); free(xs); } xs = NULL; }
    }
    free(buf);
    if (!song) { message("not a module this player knows (IT, S3M, XM, MOD, 669, PTM, MTM, FAR, ULT, STM, SFX, DSM, AMF, PSM, DBM, MDL) - or out of memory"); return 0; }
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
    if (upload(&words)) { message("upload to the card failed (card memory full?)"); song_free(); return 1; }
    card_words = words; st_stereo = st_cross = 0; st_maxlen = 0; for (int i = 1; i <= song->nsmp; i++) { const ITSmp *m = &song->smp[i]; if (!m->len) continue; if (m->data2) st_stereo++; if (iscross(m)) st_cross++; if (m->len > st_maxlen) { st_maxlen = m->len; st_maxn = i; } }
    memset(slot, 0, sizeof slot); stop_all();
    wanted_peak = stolen_total = stolen_all = stolen_loud = used_now = fail = 0;
    memset(lvl, 0, sizeof lvl); for (int i = 0; i < 64; i++) lvl[i] = -99; memset(panlive, 0, sizeof panlive); memset(glv, 0, sizeof glv); memset(gpk, 0, sizeof gpk); memset(gpkhold, 0, sizeof gpkhold); memset(chpk_acc, 0, sizeof chpk_acc);
    pl = xs || tp ? NULL : itp_new(song, RATE);
    gmode = 0; gst = -1; gframes = glate = 0; gdraw_total = glate_max = 0;
    if (gfx_mode != 2 && sess_g != 0) {
        if (!gfx_open(gfx_ovl)) { gmode = 1; ews_init(); gamma_load(); gfx_gamma(ggamma); { double cu, tu, s1, d1, s0, d0; gfx_bench(&cu, &tu); gfx_swaptest(&s1, &d1, 1); gfx_swaptest(&s0, &d0, 0); FILE *lf = fopen("ITLOG.TXT", "a"); if (lf) { fprintf(lf, "---- bench: empty call %.1f us, small rectangle (2 triangles) %.1f us; empty frame with swap interval 1: %.1f ms (done after %.1f ms), interval 0: %.1f ms (done after %.1f ms)\n", cu, tu * 2, s1, d1, s0, d0); fclose(lf); } } }
        else if (gfx_mode == 1) { message(gfx_error()); }
    }
    { FILE *lf = fopen("ITLOG.TXT", "a"); if (lf) { fprintf(lf, "---- %s  %d channels, %d orders, voices %d, %s\n", name, song->nch, song->nord, nvoice, gmode ? "3dfx graphics" : "text screen"); fclose(lf); } }
    lg_tick = lg_tickmax = lg_slice = lg_s0 = lg_ch = lg_wait = lg_framewall = lg_framemax = 0; lg_ticks = lg_s0n = lg_chn = lg_frames = lg_late = 0; lg_latemax = 0; lg_last = now();
    gname = name; gplay_t0 = now(); gview = gmode ? cfg_vg : cfg_vt; if (sess_g >= 0 && sess_g == gmode && (gmode || sess_v <= 4)) gview = sess_v; pv_ch0 = 0; cu_o = cu_p = cu_r = -1; memset(ch_note, 0, sizeof ch_note); memset(ch_fx, 0, sizeof ch_fx); free(smp_t); smp_t = calloc(song->nsmp + 2, sizeof *smp_t);
    double t = now(), t0 = t, lastshow = 0; long ticks = 0; int ended = 0;
    double sl = now();
#define STALL(what) do { double n_ = now(); if (n_ - sl > 0.1) stall_log(what, n_ - sl, n_ - t0); sl = n_; } while (0)
    while (1) {
        STALL("wait loop / end of the previous pass");
        if (kbhit()) { int k = getkey(); if (k == K_Escape || k == K_Return) break; if (!gmode && (k == 'm' || k == 'M')) textmode_next(); if (!gmode && (k == 's' || k == 'S')) { setup_screen(); t = now(); lastshow = 0; } if (k == 'r' || k == 'R') { rep_mode = (rep_mode + 1) % 3; rep_dirty = 1; } if (k == K_F10 && (gmode || g_avail)) { gfx_toggle(); t = now(); lastshow = 0; } if (k == K_Right) eng_seek(1); if (k == K_Left) eng_seek(-1); if (k >= K_F1 && k <= K_F8 && (gmode || k <= K_F1 + 4)) { gview = k - K_F1; gst = -1; } if (tp && (k == K_PageDown || k == K_PageUp)) { int nc = (tf_cur + (k == K_PageDown ? 1 : tf_n - 1)) % tf_n; TfmxPlayer *np = tfp_new(ts, tf_idx[nc], RATE); if (np) { stop_all(); tfp_free(tp); tp = np; tf_cur = nc; tfacc = 0; memset(slot, 0, sizeof slot); for (int q = 0; q < NSLOT; q++) slot[q].hw[0] = slot[q].hw[1] = -1; t = now(); } } else { if (k == K_PageDown) pv_ch0 += gmode ? PV_N : tv_n; if (k == K_PageUp) pv_ch0 -= gmode ? PV_N : tv_n; } if (tp && (k == 'l' || k == 'L')) tf_mode = (tf_mode + 1) % 4; if (tp && (k == 'b' || k == 'B')) tf_vb = !tf_vb; if (tp && (k == 'k' || k == 'K')) tf_lat = !tf_lat; if (tp && (k == 'u' || k == 'U')) tf_g = !tf_g; if (tp && (k == 't' || k == 'T')) tf_sil = (tf_sil + 1) % 3; if (tp && (k == 'f' || k == 'F')) { tf_flt = !tf_flt; flt_apply(); } if (tp && k >= '1' && k <= '7') xplay_mute ^= 1ull << (k - '1'); if (gmode && k == 'g') gamma_set(ggamma - 0.1); if (gmode && k == 'G') gamma_set(ggamma + 0.1); if (k == '+' || k == '=') gain *= 1.12; if (k == '-') gain /= 1.12; if (gain > 3) gain = 3; if (gain < 0.05) gain = 0.05; }
        sl = now();
        double tk0 = now();
        if (!eng_tick()) { ended = 1; break; }
        STALL("eng_tick");
        int tempo = eng_tempo(); int tl = RATE * 5 / (tempo * 2); double dt = 2.5 / tempo;
        if (tp) { dt = 1.0 / tfp_hw_tick_hz(tp); tfacc += RATE * dt; tl = (int)tfacc; tfacc -= tl; tf_tl = tl; }      /* TFMX ticks are not a whole BPM */
        if (tick_voices()) break;
        STALL("tick_voices (card)");
        eng_advance(tl);
#ifdef SIMCARD
        sim_advance(tl);
#endif
        record_exp();
        ticks++; cells_update();
        STALL("advance / cells");
#ifdef MAXTICKS
        if (ticks >= MAXTICKS) break;
#endif
        t += dt;
        double w = now();
        { double c = w - tk0; lg_tick += c; if (c > lg_tickmax) lg_tickmax = c; lg_ticks++; if (w - t > 0.005) { lg_late++; if (w - t > lg_latemax) lg_latemax = w - t; } if (w - lg_last >= 1.0) lg_write(w - t0, tempo); }
        STALL("statistics / log write");
        if (w - t > 0.005) { glate++; if (w - t > glate_max) glate_max = w - t; }       /* the tick is late: statistics */
        if (!gmode && w - lastshow > 0.02) { gdt = 0.5; draw_play(name, w - t0); lastshow = w; STALL("draw_play (text screen)"); }
        { double wa = now(); while (now() < t && !kbhit()) { if (gmode) { double w2 = now(); if (t - w2 > 0.0015) { gfx_slice(t - 0.001); double g1 = now() - w2; if (g1 > 0.1) stall_log("gfx_slice (glide frame)", g1, w2 - t0); } } } lg_wait += now() - wa; }
        if (w - t > 0.5) t = w;     /* running late: do not rush to catch up */
    }
    stop_all();
    int tp_was = tp != NULL, tf_cur_end = tf_cur, tf_n_end = tf_n;
    if (gmode) {
        FILE *sf = fopen("ITSTAT.TXT", "a");
        if (sf) { fprintf(sf, "%s: %ld ticks, %.1f s, frames %ld (%.1f per s), mean frame time %.0f ms, late ticks %ld (max %.0f ms), gamma %.2f\n", name, ticks, now() - t0, gframes, gframes / (now() - t0), gframes ? 1000.0 * gdraw_total / gframes : 0.0, glate, glate_max * 1000, ggamma); fclose(sf); }
        sess_g = 1; sess_v = gview; gfx_close(); gmode = 0; textmode3(1);
    }
    else sess_g = 0, sess_v = gview;
    scfont_restore();     song_free(); free(mem); mem = NULL;
    if (fail) { message("card command timeout - run the init tool again"); return 1; }
    lg_flush();
    play_ended = ended && now() - t0 > 1.0;
    tf_more = 0;
    if (tp_was && play_ended && rep_mode != 0 && (rep_mode == 2 || tf_cur_end + 1 < tf_n_end)) { tf_more = 1; tf_start = rep_mode == 2 ? tf_cur_end : tf_cur_end + 1; snprintf(tf_path, sizeof tf_path, "%s", path); }
    if (rep_dirty) { cfg_save(); rep_dirty = 0; }
    return 0;
}

/* ---------------- file browser ---------------- */
typedef struct { char name[64]; int isdir; long size; int nch; int scanned, v7; } Ent;          /* nch: channels of an IT file from its header, 0 = unknown */
static Ent *ents; static int nents, capents;

static int cmpent(const void *a, const void *b) {
    const Ent *x = a, *y = b;
    if (!strcmp(x->name, "..")) return -1; if (!strcmp(y->name, "..")) return 1;
    if (x->isdir != y->isdir) return y->isdir - x->isdir;
    return strcasecmp(x->name, y->name);
}
static int isit(const char *n) {
    if (tfmx_is_song_name(n)) return 1;         /* the files the browser lists: the formats this player knows (the engine is chosen by the contents, see play_song) */
    static const char *const E[] = { ".it", ".s3m", ".xm", ".mod", ".nst", ".669", ".ptm", ".mtm", ".far", ".ult", ".stm", ".sfx", ".dsm", ".amf", ".psm", ".dbm", ".mdl" };
    size_t l = strlen(n); if (l < 4) return 0;
    for (unsigned i = 0; i < sizeof E / sizeof *E; i++) { size_t k = strlen(E[i]); if (l > k && !strcasecmp(n + l - k, E[i])) return 1; }
    return 0;
}

static int it_channels(const char *path) {         /* the channels an IT file really uses: the highest channel with any note data in the patterns */
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    unsigned char h[0xC0]; int n = 0;
    if (fread(h, 1, 0x30, f) != 0x30 || memcmp(h, "IMPM", 4)) { fclose(f); return 0; }
    int ordn = h[0x20] | h[0x21] << 8, insn = h[0x22] | h[0x23] << 8, smpn = h[0x24] | h[0x25] << 8, patn = h[0x26] | h[0x27] << 8;
    if (patn > 256) patn = 256;
    static unsigned long offs[256]; static unsigned char pd[65536 + 16];
    fseek(f, 0xC0 + ordn + insn * 4 + smpn * 4, SEEK_SET);
    for (int i = 0; i < patn; i++) { unsigned char q[4]; if (fread(q, 1, 4, f) != 4) { fclose(f); return n; } offs[i] = q[0] | q[1] << 8 | q[2] << 16 | (unsigned long)q[3] << 24; }
    for (int i = 0; i < patn && n < 64; i++) {
        if (!offs[i]) continue;
        unsigned char ph[8]; fseek(f, (long)offs[i], SEEK_SET); if (fread(ph, 1, 8, f) != 8) continue;
        int len = ph[0] | ph[1] << 8, rows = ph[2] | ph[3] << 8; if (len > 65536) continue;
        if ((int)fread(pd, 1, len, f) != len) continue;
        unsigned char mk[64]; memset(mk, 0, sizeof mk); int p = 0, row = 0;
        while (row < rows && p < len) {
            int b = pd[p++]; if (b == 0) { row++; continue; }
            int ch = (b - 1) & 63; if (b & 128) { if (p >= len) break; mk[ch] = pd[p++]; }
            int m = mk[ch];
            if (m & 0xF) { if (ch + 1 > n) n = ch + 1; } else if (m & 0xF0) { if (ch + 1 > n) n = ch + 1; }
            p += ((m & 1) ? 1 : 0) + ((m & 2) ? 1 : 0) + ((m & 4) ? 1 : 0) + ((m & 8) ? 2 : 0);
        }
    }
    fclose(f); return n;
}
/* TFMX: does any subsong of the file switch to the 7 voice mode (track step command EFFE 0003)? Only the visible rows of the browser are looked at. */
static int tfmx_is7(const char *path) {
    static uint8_t b[0x800 + 16 * 0x800 + 16];
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    size_t n = fread(b, 1, sizeof b, f); fclose(f);
    if (n < 0x200 || (memcmp(b, "TFMX-SONG", 9) && memcmp(b, "TFMX_SONG", 9) && memcmp(b, "TFMX-MOD", 8))) return 0;
    uint32_t ts = (uint32_t)b[0x1D0] << 24 | b[0x1D1] << 16 | b[0x1D2] << 8 | b[0x1D3];
    if (!ts) ts = 0x800;
    for (int i = 0; i < 32; i++) {
        unsigned st = b[0x100 + 2 * i] << 8 | b[0x101 + 2 * i], en = b[0x140 + 2 * i] << 8 | b[0x141 + 2 * i];
        if (st > en || en >= 0x800) continue;
        for (unsigned r = st; r <= en; r++) { size_t o = ts + 16u * r; if (o + 4 <= n && b[o] == 0xEF && b[o + 1] == 0xFE && b[o + 2] == 0 && b[o + 3] == 3) return 1; }
    }
    return 0;
}
static void ent_scan(Ent *e) {
    if (e->scanned) return;
    e->scanned = 1;
    if (e->size < 0) { struct stat st; e->size = stat(e->name, &st) ? 0 : (long)st.st_size; }
    size_t l = strlen(e->name);
    if (l > 3 && !strcasecmp(e->name + l - 3, ".it")) e->nch = it_channels(e->name);
    else if (tfmx_is_song_name(e->name)) e->v7 = tfmx_is7(e->name);
}
static int nondir_ext(const char *n) {           /* files that are certainly not folders and not songs (the sample files of TFMX are the many): no stat */
    static const char *const X[] = { "sam", "smp", "txt", "exe", "com", "bat", "sys", "dll", "ovl", "cfg", "log", "wav", "mp3", "ogg", "zip", "nfo", "diz", "doc", "pdf", "ini", "dat", "bin", "gif", "jpg", "png", "bmp", "tfm", "tfmx", "py", "md" };
    const char *d = strrchr(n, '.'); if (!d || !d[1]) return 0; d++;
    for (unsigned i = 0; i < sizeof X / sizeof *X; i++) if (!strcasecmp(d, X[i])) return 1;
    return 0;
}
static void readdir_all(void) {
    nents = 0;
    DIR *d = opendir("."); if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".")) continue;
        struct stat st; int isdir = 0;
        if (isit(e->d_name)) st.st_size = -1;                        /* a song: no stat here (slow on DOS), the size comes with the visible row */
        else { if (nondir_ext(e->d_name) || stat(e->d_name, &st)) continue; isdir = S_ISDIR(st.st_mode); if (!isdir) continue; }
        if (nents == capents) { capents = capents ? capents * 2 : 256; ents = realloc(ents, capents * sizeof *ents); }
        strncpy(ents[nents].name, e->d_name, 63); ents[nents].name[63] = 0; ents[nents].isdir = isdir; ents[nents].size = isdir ? 0 : (long)st.st_size; ents[nents].nch = 0; ents[nents].scanned = isdir; ents[nents].v7 = 0; nents++;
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

static void setup_screen(void) {
    static const char *const VT[5] = { "F1 Channels", "F2 Pattern", "F3 Song", "F4 Keys", "F5 Scopes" };
    static const char *const VG[8] = { "F1 Channels", "F2 Pattern", "F3 Song", "F4 Keys", "F5 Scopes", "", "", "F8 Mixer" };
    int sel = 0;
    while (1) {
        char md[40];
#ifdef __DJGPP__
        tmodes_probe(); if (cfg_cols) snprintf(md, sizeof md, "%d x %d", cfg_cols, cfg_rows); else snprintf(md, sizeof md, "largest available (%d x %d)", tmodes[ntm - 1].cols, tmodes[ntm - 1].rows);
#else
        strcpy(md, "-");
#endif
        cls(ATTR(C_GREY, C_BLACK)); fillrow(0, ATTR(C_WHITE, C_BLUE)); text(1, 0, ATTR(C_WHITE, C_BLUE), "ngDream - setup", -1);
        const char *lab[4] = { "Text mode", "Start view, text mode", "Start view, 3dfx graphics", "3dfx graphics" };
        const char *val[4] = { md, VT[cfg_vt], VG[cfg_vg], cfg_goff ? "off (text screen only)" : "on, if GLIDE2X.OVL is found" };
        for (int i = 0; i < 4; i++) { int a = i == sel ? ATTR(C_BLACK, C_GREY) : ATTR(C_WHITE, C_BLACK); for (int x = 2; x < 64; x++) put(x, 3 + i * 2, ' ', a); text(3, 3 + i * 2, a, lab[i], -1); text(32, 3 + i * 2, i == sel ? a : ATTR(C_LCYAN, C_BLACK), val[i], -1); }
        text(2, 13, ATTR(C_DGREY, C_BLACK), "The text mode changes at once so you can see it. 'largest' picks the biggest", -1);
        text(2, 14, ATTR(C_DGREY, C_BLACK), "mode your card offers. The setup is kept in NGDREAM.CFG next to the program.", -1);
        fillrow(SH - 1, ATTR(C_BLACK, C_GREY)); text(1, SH - 1, ATTR(C_BLACK, C_GREY), "Up/Down item  Left/Right change  Enter or ESC save and back", -1);
        show();
        int k = getkey(), d = k == K_Left ? -1 : k == K_Right ? 1 : 0;
        if (k == K_Escape || k == K_Return) { cfg_save(); return; }
        if (k == K_Up) sel = (sel + 3) % 4; else if (k == K_Down) sel = (sel + 1) % 4;
        else if (d) {
            if (sel == 0) {
#ifdef __DJGPP__
                int n = ntm + 1, cur = 0; if (cfg_cols) for (int i = 0; i < ntm; i++) if (tmodes[i].cols == cfg_cols && tmodes[i].rows == cfg_rows) cur = i + 1;
                cur = (cur + d + n) % n;
                if (cur == 0) { cfg_cols = cfg_rows = 0; tmi = ntm - 1; } else { cfg_cols = tmodes[cur - 1].cols; cfg_rows = tmodes[cur - 1].rows; tmi = cur - 1; }
                textmode3(1);
#endif
            }
            else if (sel == 1) cfg_vt = (cfg_vt + d + 5) % 5;
            else if (sel == 2) { do cfg_vg = (cfg_vg + d + 8) % 8; while (!VG[cfg_vg][0]); }
            else cfg_goff = !cfg_goff;
        }
    }
}
static int bsel, btop;                                  /* the browser selection, kept between calls: after a song the browser stands where it was */
static int browse(char *out, int outsz) {                   /* 1 = file chosen, 0 = quit */
    readdir_all();
    if (bsel >= nents) bsel = nents ? nents - 1 : 0;
    if (btop > bsel) btop = bsel;
    while (1) {
        char cwd[200]; if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, "?");
        int vis = SH - 5;
        if (bsel < btop) btop = bsel; if (bsel >= btop + vis) btop = bsel - vis + 1;
        cls(ATTR(C_GREY, C_BLACK));
        fillrow(0, ATTR(C_WHITE, C_BLUE)); text(1, 0, ATTR(C_WHITE, C_BLUE), "ngDream - tracker player for the EWS64S (SAM9407)", -1);
        textf(1, 2, ATTR(C_YELLOW, C_BLACK), "%s", cwd);
        for (int i = 0; i < vis && btop + i < nents; i++) {
            Ent *e = &ents[btop + i]; int a = (btop + i == bsel) ? ATTR(C_BLACK, C_GREY) : e->isdir ? ATTR(C_LCYAN, C_BLACK) : ATTR(C_WHITE, C_BLACK);
            for (int x = 1; x < 50; x++) put(x, 4 + i, ' ', a);
            text(2, 4 + i, a, e->name, 27);
            if (e->isdir) text(30, 4 + i, a, "<DIR>", -1); else { if (e->size >= 0) textf(30, 4 + i, a, "%9ld", e->size); if (e->nch) textf(41, 4 + i, a, "%2d ch", e->nch); if (e->v7) text(41, 4 + i, btop + i == bsel ? a : ATTR(C_YELLOW, C_BLACK), "7 voices", -1); }
        }
        if (!nents) text(2, 4, ATTR(C_DGREY, C_BLACK), "(no module files of a known format here)", -1);
        fillrow(SH - 1, ATTR(C_BLACK, C_GREY)); text(1, SH - 1, ATTR(C_BLACK, C_GREY), "Up/Down/PgUp/PgDn  Enter play/open  Backspace up  Tab drive  S setup  ESC quit", -1);
        show();
        { int todo = 0; for (int i = 0; i < vis && btop + i < nents; i++) if (!ents[btop + i].scanned) { todo = 1; if (!kbhit()) ent_scan(&ents[btop + i]); break; }     /* the details of the visible rows come one by one while no key is pressed: a folder opens at once */
          if (todo && !kbhit()) continue; }
        int k = getkey();
        if (k == K_Escape) return 0;
        else if (k == K_Up) { if (bsel > 0) bsel--; }
        else if (k == K_Down) { if (bsel < nents - 1) bsel++; }
        else if (k == K_PageUp) { bsel -= vis; if (bsel < 0) bsel = 0; }
        else if (k == K_PageDown) { bsel += vis; if (bsel > nents - 1) bsel = nents - 1; if (bsel < 0) bsel = 0; }
        else if (k == K_Home) bsel = 0;
        else if (k == K_End) bsel = nents ? nents - 1 : 0;
        else if (k == 's' || k == 'S') setup_screen();
        else if (k == K_Tab) { drive_next(); readdir_all(); bsel = btop = 0; }
        else if (k == K_BackSpace) { if (!chdir("..")) { readdir_all(); bsel = btop = 0; } }
        else if (k == K_Return && nents) {
            Ent *e = &ents[bsel];
            if (e->isdir) { if (!chdir(e->name)) { readdir_all(); bsel = btop = 0; } }
            else { if (!getcwd(out, outsz)) continue; size_t l = strlen(out); if (l && out[l - 1] != '/' && out[l - 1] != '\\') strncat(out, "/", outsz - l - 1); strncat(out, e->name, outsz - strlen(out) - 1); return 1; }
        }
    }
}

static int next_in_dir(char *out, int outsz) {      /* the next file of the folder (after the last one the first again); 0 = none */
    for (int n = 1; n <= nents; n++) {
        int i = (bsel + n) % nents; if (ents[i].isdir) continue; bsel = i;
        if (!getcwd(out, outsz)) return 0; size_t l = strlen(out); if (l && out[l - 1] != '/' && out[l - 1] != '\\') strncat(out, "/", outsz - l - 1); strncat(out, ents[i].name, outsz - strlen(out) - 1); return 1;
    }
    return 0;
}
static int is_port_arg(const char *a) {      /* 2 to 4 hex digits that are not the name of a file: NGDREAM 320 */
    size_t l = strlen(a); if (l < 2 || l > 4) return 0;
    for (size_t i = 0; i < l; i++) if (!isxdigit((unsigned char)a[i])) return 0;
    FILE *f = fopen(a, "rb"); if (f) { fclose(f); return 0; }
    return 1;
}
int main(int argc, char **argv) {
    static char *nv[12];     /* NGDREAM <port> [voices] [gain] [text|glide] is the short form: the port in the place of the file */
    if (argc > 1 && argc < 11 && is_port_arg(argv[1])) { nv[0] = argv[0]; nv[1] = (char *)"-"; for (int i = 1; i < argc; i++) nv[i + 1] = argv[i]; argc++; argv = nv; }
    const char *file = argc > 1 && strcmp(argv[1], "-") ? argv[1] : NULL;
    int nocard = argc > 2 && !strcasecmp(argv[2], "nocard");       /* no card access at all (UI test, e.g. in DOSBox) */
    int base = argc > 2 && !nocard ? (int)strtol(argv[2], 0, 16) : 0;
    nocard_g = nocard;
    int autoport = !nocard && base == 0;                           /* no port given, or port 0: look for the card (read only) */
    if (argc > 3) nvoice = atoi(argv[3]);
    if (argc > 4) gain = atof(argv[4]);
    gfx_set_exe(argv[0]); cfg_load(argv[0]);
    if (argc > 5) { if (!strcmp(argv[5], "text")) gfx_mode = 2; else if (!strncmp(argv[5], "glide", 5)) { gfx_mode = 1; if (argv[5][5] == '=') gfx_ovl = argv[5] + 6; else if (argc > 6) gfx_ovl = argv[6]; } }   /* glide=path or: glide path */
    if (gfx_mode == 0 && cfg_goff) gfx_mode = 2;
    g_avail = gfx_available(gfx_ovl);
    if (nvoice < 1) nvoice = 1;
    if (nvoice > 62) nvoice = 62;
    if (autoport) { base = sam_find(); if (!base) { printf("No SAM9407 found at 300h..340h (read-only search for the idle status B0h).\nIs the EWS64 in the PC and set up (TerraTec init tool)? Another port: NGDREAM <port in hex>\n"); return 1; } }
    gbase = base;
    if (!nocard && !sam_probe(base)) { printf("No SAM9407 at port %X: the bus is empty there.\nIs the EWS64 in the PC and set up (TerraTec init tool)? Another port: NGDREAM <port in hex>\n", base); return 1; }
    if (!nocard && sam_init(base)) { printf("SAM9407 does not answer at port %X (run the init tool first)\n", base); return 1; }
    for (int v = nvoice - 1; v >= 0 && !nocard; v--) { if (sam_voice_open(v)) { printf("voice open failed\n"); return 1; } freev[nfree++] = v; }
    for (int i = 0; i < NSLOT; i++) slot[i].hw[0] = slot[i].hw[1] = -1;
    flt_apply();
    textmode3(1);
    int rc = 0;
    if (file) {
        char path[260]; int chain = 0; snprintf(path, sizeof path, "%s", file);
        { const char *sl = strrchr(file, '\\'), *sl2 = strrchr(file, '/'); if (sl2 > sl) sl = sl2;
          char dir[260]; const char *fn = sl ? sl + 1 : file;
          if (!sl || ((size_t)(sl - file) < sizeof dir && (memcpy(dir, file, sl - file), dir[sl - file] = 0, !chdir(sl == file ? "/" : dir)))) {
              readdir_all(); for (int i = 0; i < nents; i++) if (!ents[i].isdir && !strcasecmp(ents[i].name, fn)) { bsel = i; chain = 1; break; } } }
        for (int first = 1;; first = 0) {
            const char *nm = first ? file : strrchr(path, '/'); if (!first) nm = nm ? nm + 1 : path;
            rc = play_song(path, nm); if (rc || !play_ended) break;
            if (tf_more) continue;                                                    /* the next subsong of this file */
            if (rep_mode == 2) continue;                                              /* this song again */
            if (rep_mode == 1 && chain && next_in_dir(path, sizeof path)) continue;   /* the next one of the folder */
            break;
        }
    } else {
        char path[260];
        while (browse(path, sizeof path)) {
            for (;;) {
                const char *nm = strrchr(path, '/'); nm = nm ? nm + 1 : path;
                if (play_song(path, nm)) { rc = 1; break; }
                if (!play_ended) break;
                if (tf_more) continue;                                                /* the next subsong of this file */
                if (rep_mode == 2) continue;                                          /* this song again */
                if (rep_mode == 1 && next_in_dir(path, sizeof path)) continue;        /* the next one of the folder */
                break;
            }
            if (rc) break;
        }
    }
    for (int v = 0; v < nvoice && !nocard; v++) { sam_voice_stop(v); sam_voice_close(v & 0x7F); }
    textmode3(0);
    return rc;
}
