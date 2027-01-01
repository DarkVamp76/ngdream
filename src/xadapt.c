/* ngDream: XSong -> ITSong (see xadapt.h). The effects are translated to the Impulse Tracker letters for the display only; the engine plays the XSong. GPL-3.0-or-later */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "xadapt.h"

/* effect of a MOD / S3M / XM cell as an IT command (1 = A .. 26 = Z), 0 = none */
static int it_cmd(int fmt, int eff, int par, int *outpar) {
    *outpar = par;
    if (fmt == 2) {                                           /* S3M: the codes of the S3M loader */
        switch (eff) { case 0x10: return 1; case 0x0B: return 2; case 0x0D: return 3; case 0x11: return 4; case 0x12: return 5; case 0x13: return 6; case 0x03: return 7; case 0x04: return 8;
                       case 0x14: return 9; case 0x00: return par ? 10 : 0; case 0x17: return 11; case 0x18: return 12; case 0x09: return 15; case 0x15: return 17; case 0x07: return 18;
                       case 0x0E: return 19; case 0x16: return 20; case 0x1A: *outpar = par >> 2; return 22; case 0x24: *outpar = (par & 0x7F) << 3; return 24; }
        return 0;
    }
    switch (eff) {                                            /* MOD and XM share 0..F */
    case 0x00: return par ? 10 : 0; case 0x01: return 6; case 0x02: return 5; case 0x03: return 7; case 0x04: return 8; case 0x05: return 12; case 0x06: return 11; case 0x07: return 18;
    case 0x08: return 24; case 0x09: return 15; case 0x0A: return 4; case 0x0B: return 2; case 0x0D: return 3; case 0x0E: return 19;
    case 0x0F: return par < 32 ? 1 : 20;
    }
    if (fmt == 4) switch (eff) { case 16: return 22; case 17: return 23; case 25: return 16; case 27: return 17; case 29: return 9; }
    return 0;
}

ITSong *xadapt_build(const XSong *x) {
    ITSong *s = calloc(1, sizeof *s); if (!s) return NULL;
    snprintf(s->title, sizeof s->title, "%s", x->title);
    s->nord = x->nord > 256 ? 256 : x->nord; s->npat = x->npat; s->speed = x->speed; s->tempo = x->tempo; s->flags = 1; s->gv = 128; s->mv = 128;
    s->nch = x->nch > 64 ? 64 : x->nch; if (s->nch < 1) s->nch = 1;
    memcpy(s->orders, x->orders, (size_t)s->nord);
    int xm = x->fmt == 4, ns = xm ? x->nxsmp : x->nsmp;
    s->nsmp = ns; s->smp = calloc((size_t)ns + 2, sizeof(ITSmp));
    s->pat = calloc((size_t)(s->npat ? s->npat : 1), sizeof(ITCell *)); s->rows = calloc((size_t)(s->npat ? s->npat : 1), sizeof(int));
    if (!s->smp || !s->pat || !s->rows) { xadapt_free(s); return NULL; }
    for (int k = 1; k <= ns; k++) {
        const XSmp *m = xm ? &x->xsmp[k - 1] : &x->smp[k]; ITSmp *d = &s->smp[k];
        snprintf(d->name, sizeof d->name, xm ? "sample %d" : "%d", k); if (!xm) d->name[0] = 0;
        d->len = m->len; d->lb = m->ls; d->le = m->le; d->c5spd = m->c2spd; d->is16 = m->is16; d->flags = m->is16 ? 2 : 0; d->loop = m->loop; d->pingpong = m->pingpong; d->vol = m->vol; d->gvl = 64;
        d->data = m->len ? (void *)m->data : NULL;
    }
    size_t base = 0;
    for (int p = 0; p < s->npat; p++) {
        int nr = xm ? x->prows[p] : (x->plen && x->plen[p] ? x->plen[p] : 64); s->rows[p] = nr;
        ITCell *cells = calloc((size_t)nr * 64, sizeof(ITCell)); s->pat[p] = cells; if (!cells) continue;
        for (int r = 0; r < nr; r++) for (int c = 0; c < s->nch; c++) {
            size_t idx = xm ? base + (size_t)r * x->nch + c : ((size_t)p * 64 + r) * x->nch + c;
            const XCell *xc = &x->pat[idx]; ITCell *ic = &cells[r * 64 + c];
            int note = xc->note;
            if (note) {
                int n = -1;
                if (xm) n = note == 97 ? 255 : note - 1;
                else if (x->fmt == 2) n = note == 0x7F ? 254 : note;
                else n = note == 0x7F ? 254 : note - 12;                  /* MOD: C-1 (period 856) is note 24 of the engine, 12 in Impulse Tracker */
                if (n >= 0 && n <= 255) { ic->note = (uint8_t)n; ic->has |= IT_HAS_NOTE; }
            }
            if (xc->inst) { ic->inst = xc->inst; ic->has |= IT_HAS_INST; }
            if (xm) { if (xc->vol1 >= 0x10 && xc->vol1 <= 0x50) { ic->vol = (uint8_t)(xc->vol1 - 0x10); ic->has |= IT_HAS_VOL; } }
            else if (xc->vol1) { ic->vol = (uint8_t)(xc->vol1 - 1); ic->has |= IT_HAS_VOL; }
            if (!xm && x->fmt == 1 && xc->eff == 0x0C) { ic->vol = xc->par > 64 ? 64 : xc->par; ic->has |= IT_HAS_VOL; }       /* MOD Cxx: a volume */
            else { int pr; int cmd = it_cmd(x->fmt, xc->eff, xc->par, &pr); if (cmd) { ic->cmd = (uint8_t)cmd; ic->par = (uint8_t)pr; ic->has |= IT_HAS_CMD; } }
        }
        base += (size_t)nr * x->nch;
    }
    return s;
}
void xadapt_free(ITSong *s) {
    if (!s) return;
    if (s->pat) for (int p = 0; p < s->npat; p++) free(s->pat[p]);
    free(s->pat); free(s->rows); free(s->smp); free(s);
}
int xadapt_smp(const XSong *x, const XSmp *m) {
    if (!m) return 0;
    if (x->fmt == 4) { long k = m - x->xsmp; return k >= 0 && k < x->nxsmp ? (int)k + 1 : 0; }
    long k = m - x->smp; return k >= 1 && k < 100 ? (int)k : 0;
}
