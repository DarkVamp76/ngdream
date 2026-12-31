/* Glide 2 backend of the graphics layer: GLIDE2X.OVL is loaded by src/le.c and called through flat selectors (src/flat.c). GPL-3.0-or-later. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx.h"
#include "le.h"
#include <math.h>
#include <time.h>
#include "flat.h"

static int blend_mode;
static LEMod *mod; static int is_open, glide_up; static char errbuf[200];
typedef struct { float x, y, z, r, g, b, ooz, a, oow; float tmu[9]; } Vtx;   /* GrVertex with room for three TMUs */

static uint32_t F(const char *n) { return le_export_lin(mod, n); }
static uint32_t call(const char *n, const uint32_t *a, int na) { uint32_t f = F(n); return f ? flat_call(f, a, na) : 0; }
#define CALL(name, ...) ({ uint32_t a_[] = { __VA_ARGS__ }; call(name, a_, sizeof a_ / sizeof a_[0]); })
#define CALL0(name) call(name, 0, 0)

static char exedir[260];
void gfx_set_exe(const char *argv0) {      /* keeps the folder part, with its trailing separator */
    exedir[0] = 0; if (!argv0) return;
    const char *a = strrchr(argv0, '\\'), *b = strrchr(argv0, '/'); if (b > a) a = b;
    if (a && (size_t)(a - argv0) + 2 < sizeof exedir) { memcpy(exedir, argv0, a - argv0 + 1); exedir[a - argv0 + 1] = 0; }
}

const char *gfx_error(void) { return errbuf; }

int gfx_open(const char *ovl) {
    char err[160];
    if (is_open) return 0;
    static char found[300];
    if (!ovl) {
        FILE *f = fopen("GLIDE2X.OVL", "rb");
        if (f) ovl = "GLIDE2X.OVL";
        else if (exedir[0]) { snprintf(found, sizeof found, "%sGLIDE2X.OVL", exedir); f = fopen(found, "rb"); if (f) ovl = found; }
        if (!f) { strcpy(errbuf, "GLIDE2X.OVL not found (current directory, folder of the program)"); return 1; }
        fclose(f);
    }
    int r = flat_init(); if (r) { snprintf(errbuf, sizeof errbuf, "flat segments failed (%d)", r); return 2; }
    le_use_linear(flat_base());
    if (!mod) { mod = le_load(ovl, err, sizeof err); if (!mod) { snprintf(errbuf, sizeof errbuf, "%s: %s", ovl, err); return 3; } }
    static const char *need[] = { "_GRGLIDEINIT@0", "_GRSSTQUERYHARDWARE@4", "_GRSSTSELECT@4", "_GRSSTWINOPEN@28", "_GRCOLORCOMBINE@20", "_GRCONSTANTCOLORVALUE@4",
                                  "_GRBUFFERCLEAR@12", "_GRBUFFERSWAP@4", "_GRDRAWTRIANGLE@12", "_GRSSTWINCLOSE@0", "_GRGLIDESHUTDOWN@0", "_GRDEPTHBUFFERMODE@4", "_GRALPHACOMBINE@20", "_GRALPHABLENDFUNCTION@16", "_GRGAMMACORRECTIONVALUE@4", "_GRBUFFERNUMPENDING@0" };
    for (unsigned i = 0; i < sizeof need / sizeof *need; i++) if (!F(need[i])) { snprintf(errbuf, sizeof errbuf, "%s: export %s missing", ovl, need[i]); return 4; }
    CALL0("_GRGLIDEINIT@0"); glide_up = 1;
    static uint32_t hw[1024]; memset(hw, 0, sizeof hw);
    if (!CALL("_GRSSTQUERYHARDWARE@4", flat_lin(hw)) || (int)hw[0] < 1) { CALL0("_GRGLIDESHUTDOWN@0"); glide_up = 0; strcpy(errbuf, "no 3dfx card found"); return 5; }
    CALL("_GRSSTSELECT@4", 0);
    if (!CALL("_GRSSTWINOPEN@28", 0, 7 /*640x480*/, 0 /*60 Hz*/, 0 /*ARGB*/, 0 /*upper left*/, 2, 0)) { CALL0("_GRGLIDESHUTDOWN@0"); glide_up = 0; strcpy(errbuf, "grSstWinOpen failed"); return 6; }
    CALL("_GRCOLORCOMBINE@20", 1 /*LOCAL*/, 0 /*FACTOR NONE*/, 0 /*LOCAL ITERATED*/, 2 /*OTHER NONE*/, 0);       /* the colour (and alpha) of a shape comes from its corners */
    CALL("_GRALPHACOMBINE@20", 1, 0, 0, 2, 0);
    CALL("_GRALPHABLENDFUNCTION@16", 1, 5, 0, 0); blend_mode = 0;          /* normal alpha blending */
    CALL("_GRDEPTHBUFFERMODE@4", 0);
    is_open = 1; return 0;
}

void gfx_close(void) {
    if (!is_open) return;
    CALL0("_GRSSTWINCLOSE@0"); CALL0("_GRGLIDESHUTDOWN@0"); is_open = 0; glide_up = 0;
}

void gfx_begin(uint32_t rgb) { if (is_open) CALL("_GRBUFFERCLEAR@12", rgb & 0xFFFFFF, 0, 0xFFFF); }
void gfx_end(void) { if (is_open) CALL("_GRBUFFERSWAP@4", 1); }

int gfx_pending(void) { return is_open ? (int)CALL0("_GRBUFFERNUMPENDING@0") : 0; }
void gfx_bench(double *call_us, double *tri_us) {
    *call_us = *tri_us = 0; if (!is_open) return;
    double t = (double)uclock() / UCLOCKS_PER_SEC;
    for (int i = 0; i < 500; i++) CALL0("_GRBUFFERNUMPENDING@0");
    *call_us = ((double)uclock() / UCLOCKS_PER_SEC - t) / 500 * 1e6;
    t = (double)uclock() / UCLOCKS_PER_SEC;
    for (int i = 0; i < 200; i++) gfx_rect_a(300 + (i % 20), 400 + (i / 20), 2, 2, 0x202020, 255);
    *tri_us = ((double)uclock() / UCLOCKS_PER_SEC - t) / 400 * 1e6;     /* two triangles per rectangle */
}
static double nowg(void) { return (double)uclock() / UCLOCKS_PER_SEC; }
void gfx_swaptest(double *swap_ms, double *done_ms, int interval) {
    *swap_ms = *done_ms = 0; if (!is_open) return;
    double t0 = nowg(), dsum = 0; int n = 10;
    for (int i = 0; i < n; i++) {
        double a = nowg();
        CALL("_GRBUFFERSWAP@4", (uint32_t)interval);
        while (CALL0("_GRBUFFERNUMPENDING@0") > 0) ;
        dsum += nowg() - a;
    }
    *swap_ms = (nowg() - t0) / n * 1000.0; *done_ms = dsum / n * 1000.0;
}
void gfx_gamma(double gm) {
    if (!is_open) return;
    float f = (float)gm; uint32_t u; memcpy(&u, &f, 4);
    CALL("_GRGAMMACORRECTIONVALUE@4", u);
}
static int add_flag;
static void apply_mode(int m) {                            /* 0 = alpha blending, 1 = additive, 2 = opaque: the card does not read the frame buffer, full fill rate */
    if (!is_open || m == blend_mode) return;
    blend_mode = m;
    /* grAlphaBlendFunction(rgb_src, rgb_dst, alpha_src, alpha_dst): SRC_ALPHA = 1, ONE = 4, ONE_MINUS_SRC_ALPHA = 5, ZERO = 0 */
    CALL("_GRALPHABLENDFUNCTION@16", m == 2 ? 4 : 1, m == 2 ? 0 : (m == 1 ? 4 : 5), 0, 0);
}
void gfx_blend(int additive) { add_flag = additive; if (additive) apply_mode(1); }

static void setc(Vtx *v, uint32_t rgb, int a) { v->r = (float)((rgb >> 16) & 255); v->g = (float)((rgb >> 8) & 255); v->b = (float)(rgb & 255); v->a = (float)a; }
static void quad(float x0, float y0, float x1, float y1, uint32_t c0, int a0, uint32_t c1, int a1) {   /* vertical gradient c0 (top) .. c1 (bottom) */
    static Vtx q[4];
    q[0].x = x0; q[0].y = y0; setc(&q[0], c0, a0); q[1].x = x1; q[1].y = y0; setc(&q[1], c0, a0);
    q[2].x = x1; q[2].y = y1; setc(&q[2], c1, a1); q[3].x = x0; q[3].y = y1; setc(&q[3], c1, a1);
    for (int i = 0; i < 4; i++) q[i].oow = 1.0f;
    CALL("_GRDRAWTRIANGLE@12", flat_lin(&q[0]), flat_lin(&q[1]), flat_lin(&q[2]));
    CALL("_GRDRAWTRIANGLE@12", flat_lin(&q[0]), flat_lin(&q[2]), flat_lin(&q[3]));
}
static int clipbox(int *x, int *y, int *w, int *h) {
    if (*x < 0) { *w += *x; *x = 0; } if (*y < 0) { *h += *y; *y = 0; }
    if (*x + *w > GFX_W) *w = GFX_W - *x; if (*y + *h > GFX_H) *h = GFX_H - *y;
    return *w > 0 && *h > 0;
}
void gfx_grad(int x, int y, int w, int h, uint32_t ct, int at, uint32_t cb, int ab) {
    if (!is_open || w <= 0 || h <= 0) return;
    apply_mode(add_flag ? 1 : (at >= 255 && ab >= 255) ? 2 : 0);
    quad((float)x, (float)y, (float)(x + w), (float)(y + h), ct, at, cb, ab);
}
void gfx_rect_a(int x, int y, int w, int h, uint32_t rgb, int a) { gfx_grad(x, y, w, h, rgb, a, rgb, a); }
void gfx_rect(int x, int y, int w, int h, uint32_t rgb) { gfx_grad(x, y, w, h, rgb, 255, rgb, 255); }

static uint32_t lerpc(uint32_t a, uint32_t b, double t) {
    int r = (int)(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t + 0.5), g = (int)(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t + 0.5), bl = (int)((a & 255) * (1 - t) + (b & 255) * t + 0.5);
    return (uint32_t)(r << 16 | g << 8 | bl);
}
void gfx_rrect(int x, int y, int w, int h, int r, uint32_t ct, int at, uint32_t cb, int ab) {
    if (!is_open || w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2; if (r * 2 > h) r = h / 2;
    if (r <= 0) { gfx_grad(x, y, w, h, ct, at, cb, ab); return; }
    #define GA(t) (at + (int)((ab - at) * (t)))
    if (r <= 4) {                                        /* small radius: three quads, the side strips lose their corner rows */
        int k = (r + 1) / 2; double tk = (double)k / h, tk2 = 1.0 - tk;
        gfx_grad(x + r, y, w - 2 * r, h, ct, at, cb, ab);
        gfx_grad(x, y + k, r, h - 2 * k, lerpc(ct, cb, tk), GA(tk), lerpc(ct, cb, tk2), GA(tk2));
        gfx_grad(x + w - r, y + k, r, h - 2 * k, lerpc(ct, cb, tk), GA(tk), lerpc(ct, cb, tk2), GA(tk2));
        return;
    }
    for (int i = 0; i < r; i++) {                       /* the rows of the two rounded ends: inset from a circle */
        double dy = r - i - 0.5; int inset = r - (int)(sqrt((double)r * r - dy * dy) + 0.5);
        double t0 = (i + 0.5) / h, t1 = 1.0 - (i + 0.5) / h;
        gfx_grad(x + inset, y + i, w - 2 * inset, 1, lerpc(ct, cb, t0), GA(t0), lerpc(ct, cb, t0), GA(t0));
        gfx_grad(x + inset, y + h - 1 - i, w - 2 * inset, 1, lerpc(ct, cb, t1), GA(t1), lerpc(ct, cb, t1), GA(t1));
    }
    double t0 = (double)r / h, t1 = 1.0 - (double)r / h;
    gfx_grad(x, y + r, w, h - 2 * r, lerpc(ct, cb, t0), GA(t0), lerpc(ct, cb, t1), GA(t1));
}
void gfx_glow(int cx, int cy, int r, uint32_t rgb, int a) {     /* a few additive squares of falling strength approximate a soft blob */
    if (!is_open) return;
    int old = add_flag; gfx_blend(1);
    for (int k = 2; k >= 1; k--) { int rr = r * k / 2; gfx_rect_a(cx - rr, cy - rr, 2 * rr, 2 * rr, rgb, a / 3); }
    gfx_blend(old); if (!old) apply_mode(0);
}
