/* Glide 2 backend of the graphics layer: GLIDE2X.OVL is loaded by src/le.c and called through flat selectors (src/flat.c). GPL-3.0-or-later. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx.h"
#include "le.h"
#include <math.h>
#include <time.h>
#include <dpmi.h>
#include <sys/movedata.h>
#include "flat.h"

static int blend_mode, nbuf = 2;
static int clipbox_ok(int *x, int *y, int *w, int *h) {
    if (*x < 0) { *w += *x; *x = 0; } if (*y < 0) { *h += *y; *y = 0; }
    if (*x + *w > GFX_W) *w = GFX_W - *x; if (*y + *h > GFX_H) *h = GFX_H - *y;
    return *w > 0 && *h > 0;
}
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

/* ---- texture: 256x256 alpha, the VGA ROM font 8x16 (characters 0..255, 32 per row, rows 0..127) and a soft round spot (64x64 at 0,128) ---- */
static uint8_t atlas[256 * 256];
typedef struct { int smallLod, largeLod, aspect, format; uint32_t data; } TexInfo;     /* GrTexInfo of Glide 2 */
static TexInfo tinfo; static int tex_ok;
static void tex_init(void) {
    __dpmi_regs r; memset(&r, 0, sizeof r); r.x.ax = 0x1130; r.h.bh = 6; __dpmi_int(0x10, &r);        /* pointer to the ROM 8x16 font */
    static uint8_t rom[4096]; dosmemget((unsigned)r.x.es * 16 + r.x.bp, sizeof rom, rom);
    int any = 0; for (int i = 0; i < 4096; i++) any |= rom[i];
    if (!any) return;
    /* characters 32..126 in slots of 16 x 32 texels (the glyph 8 x 16 in the top left corner, the rest transparent): a glyph is one triangle twice its size, the quad fits in it */
    for (int c = 32; c < 127; c++) for (int y = 0; y < 16; y++) for (int x = 0; x < 8; x++)
        atlas[(((c - 32) / 16) * 32 + y) * 256 + ((c - 32) % 16) * 16 + x] = (rom[c * 16 + y] >> (7 - x)) & 1 ? 255 : 0;
    for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) {
        double d = sqrt((x - 31.5) * (x - 31.5) + (y - 31.5) * (y - 31.5)) / 32.0, v = d >= 1 ? 0 : (1 - d) * (1 - d);
        atlas[(192 + y) * 256 + x] = (uint8_t)(v * 255 + 0.5);
    }
    tinfo.smallLod = 0; tinfo.largeLod = 0; tinfo.aspect = 3; tinfo.format = 2; tinfo.data = flat_lin(atlas);       /* LOD 256, 1:1, ALPHA_8 */
    uint32_t addr = CALL("_GRTEXMINADDRESS@4", 0);
    CALL("_GRTEXDOWNLOADMIPMAP@16", 0, addr, 3, flat_lin(&tinfo));
    CALL("_GRTEXSOURCE@16", 0, addr, 3, flat_lin(&tinfo));
    CALL("_GRTEXMIPMAPMODE@12", 0, 0, 0);
    CALL("_GRTEXFILTERMODE@12", 0, 1, 1);                                  /* bilinear */
    CALL("_GRTEXCLAMPMODE@12", 0, 1, 1);
    CALL("_GRTEXCOMBINE@28", 0, 1, 0, 1, 0, 0, 0);                         /* the texture unit hands on its own texel */
    tex_ok = 1;
}

const char *gfx_error(void) { return errbuf; }

int gfx_available(const char *ovl) {      /* is there a GLIDE2X.OVL (given path, current directory, folder of the program)? */
    char p[300]; FILE *f;
    if (ovl) { f = fopen(ovl, "rb"); if (f) { fclose(f); return 1; } return 0; }
    f = fopen("GLIDE2X.OVL", "rb"); if (f) { fclose(f); return 1; }
    if (exedir[0]) { snprintf(p, sizeof p, "%sGLIDE2X.OVL", exedir); f = fopen(p, "rb"); if (f) { fclose(f); return 1; } }
    return 0;
}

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
                                  "_GRBUFFERCLEAR@12", "_GRBUFFERSWAP@4", "_GRDRAWTRIANGLE@12", "_GRCLIPWINDOW@16", "_GRSSTWINCLOSE@0", "_GRGLIDESHUTDOWN@0", "_GRDEPTHBUFFERMODE@4", "_GRALPHACOMBINE@20", "_GRALPHABLENDFUNCTION@16", "_GRGAMMACORRECTIONVALUE@4", "_GRBUFFERNUMPENDING@0" };
    for (unsigned i = 0; i < sizeof need / sizeof *need; i++) if (!F(need[i])) { snprintf(errbuf, sizeof errbuf, "%s: export %s missing", ovl, need[i]); return 4; }
    CALL0("_GRGLIDEINIT@0"); glide_up = 1;
    static uint32_t hw[1024]; memset(hw, 0, sizeof hw);
    if (!CALL("_GRSSTQUERYHARDWARE@4", flat_lin(hw)) || (int)hw[0] < 1) { CALL0("_GRGLIDESHUTDOWN@0"); glide_up = 0; strcpy(errbuf, "no 3dfx card found"); return 5; }
    CALL("_GRSSTSELECT@4", 0);
    nbuf = 3;                                                              /* triple buffering: the next frame is drawn while one waits for the vertical retrace */
    if (!CALL("_GRSSTWINOPEN@28", 0, 7 /*640x480*/, 0 /*60 Hz*/, 0 /*ARGB*/, 0 /*upper left*/, 3, 0)) { nbuf = 2;
      if (!CALL("_GRSSTWINOPEN@28", 0, 7, 0, 0, 0, 2, 0)) { CALL0("_GRGLIDESHUTDOWN@0"); glide_up = 0; strcpy(errbuf, "grSstWinOpen failed"); return 6; } }
    CALL("_GRCOLORCOMBINE@20", 1 /*LOCAL*/, 0 /*FACTOR NONE*/, 0 /*LOCAL ITERATED*/, 2 /*OTHER NONE*/, 0);       /* the colour (and alpha) of a shape comes from its corners */
    CALL("_GRALPHACOMBINE@20", 1, 0, 0, 2, 0);
    CALL("_GRALPHABLENDFUNCTION@16", 1, 5, 0, 0); blend_mode = 0;          /* normal alpha blending */
    CALL("_GRDEPTHBUFFERMODE@4", 0);
    tex_init();
    is_open = 1; return 0;
}

void gfx_close(void) {
    if (!is_open) return;
    CALL0("_GRSSTWINCLOSE@0"); CALL0("_GRGLIDESHUTDOWN@0"); is_open = 0; glide_up = 0;
}

void gfx_fill(int x, int y, int w, int h, uint32_t rgb) {      /* the fast fill of the card (twice the speed of a drawn rectangle): through the clip window */
    if (!is_open || !clipbox_ok(&x, &y, &w, &h)) return;
    CALL("_GRCLIPWINDOW@16", (uint32_t)x, (uint32_t)y, (uint32_t)(x + w), (uint32_t)(y + h));
    CALL("_GRBUFFERCLEAR@12", rgb & 0xFFFFFF, 0, 0xFFFF);
    CALL("_GRCLIPWINDOW@16", 0, 0, GFX_W, GFX_H);
}
void gfx_begin(uint32_t rgb) { if (is_open) CALL("_GRBUFFERCLEAR@12", rgb & 0xFFFFFF, 0, 0xFFFF); }
void gfx_end(void) { if (is_open) CALL("_GRBUFFERSWAP@4", 1); }

int gfx_nbuf(void) { return nbuf; }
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
/* ---- pictures of 256x128 RGB565 in the texture memory behind the atlas ---- */
static TexInfo pinfo[2]; static uint32_t paddr[2], patlas_end;
void gfx_photo_load(int id, const uint16_t *px) {
    if (!is_open || !tex_ok || id < 0 || id > 1) return;
    static uint16_t buf[2][256 * 128]; memcpy(buf[id], px, sizeof buf[id]);
    uint32_t base = CALL("_GRTEXMINADDRESS@4", 0);
    paddr[id] = base + 65536 + (uint32_t)id * 65536;
    pinfo[id].smallLod = 0; pinfo[id].largeLod = 0; pinfo[id].aspect = 2 /*2:1*/; pinfo[id].format = 10 /*RGB_565*/; pinfo[id].data = flat_lin(buf[id]);
    CALL("_GRTEXDOWNLOADMIPMAP@16", 0, paddr[id], 3, flat_lin(&pinfo[id]));
}
void gfx_tri(const float *x, const float *y, uint32_t rgb) {
    if (!is_open) return;
    static Vtx t[3]; apply_mode(2);
    for (int i = 0; i < 3; i++) { t[i].x = x[i]; t[i].y = y[i]; setc(&t[i], rgb, 255); t[i].oow = 1.0f; }
    CALL("_GRDRAWTRIANGLE@12", flat_lin(&t[0]), flat_lin(&t[1]), flat_lin(&t[2]));
}
static int photo_id = -1;
void gfx_photo_begin(int id) {
    if (!is_open || !tex_ok || !paddr[id]) { photo_id = -1; return; }
    photo_id = id; apply_mode(2);
    CALL("_GRTEXSOURCE@16", 0, paddr[id], 3, flat_lin(&pinfo[id]));
    CALL("_GRCOLORCOMBINE@20", 3 /*SCALE_OTHER*/, 1 /*LOCAL*/, 0 /*ITERATED*/, 1 /*TEXTURE*/, 0);       /* texture times the flat shade */
}
void gfx_ptri(const float *x, const float *y, const float *oow, const float *s, const float *t, int shade) {
    if (photo_id < 0) return;
    static Vtx v[3];
    for (int i = 0; i < 3; i++) {
        v[i].x = x[i]; v[i].y = y[i]; v[i].r = v[i].g = v[i].b = (float)shade; v[i].a = 255; v[i].oow = oow[i];
        v[i].tmu[0] = s[i] * oow[i]; v[i].tmu[1] = t[i] * oow[i]; v[i].tmu[2] = oow[i];
    }
    CALL("_GRDRAWTRIANGLE@12", flat_lin(&v[0]), flat_lin(&v[1]), flat_lin(&v[2]));
}
void gfx_photo_end(void) {
    if (photo_id < 0) return;
    CALL("_GRCOLORCOMBINE@20", 1, 0, 0, 2, 0);
    if (tex_ok) CALL("_GRTEXSOURCE@16", 0, CALL("_GRTEXMINADDRESS@4", 0), 3, flat_lin(&tinfo));
    photo_id = -1;
}
void gfx_line(float x0, float y0, float x1, float y1, uint32_t rgb, int a) {
    if (!is_open) return;
    static Vtx l[2]; apply_mode(add_flag ? 1 : (a >= 255 ? 2 : 0));
    l[0].x = x0; l[0].y = y0; l[1].x = x1; l[1].y = y1;
    for (int i = 0; i < 2; i++) { setc(&l[i], rgb, a); l[i].oow = 1.0f; }
    CALL("_GRDRAWLINE@8", flat_lin(&l[0]), flat_lin(&l[1]));
}
static void tquad(float x0, float y0, float x1, float y1, float s0, float t0, float s1, float t1, uint32_t rgb, int a) {     /* a quad textured with a part of the atlas (alpha only) */
    static Vtx q[4];
    float xs[4] = { x0, x1, x1, x0 }, ys[4] = { y0, y0, y1, y1 }, ss[4] = { s0, s1, s1, s0 }, ts[4] = { t0, t0, t1, t1 };
    for (int i = 0; i < 4; i++) { q[i].x = xs[i]; q[i].y = ys[i]; setc(&q[i], rgb, a); q[i].oow = 1.0f; q[i].tmu[0] = ss[i]; q[i].tmu[1] = ts[i]; q[i].tmu[2] = 1.0f; }
    CALL("_GRDRAWTRIANGLE@12", flat_lin(&q[0]), flat_lin(&q[1]), flat_lin(&q[2]));
    CALL("_GRDRAWTRIANGLE@12", flat_lin(&q[0]), flat_lin(&q[2]), flat_lin(&q[3]));
}
static void tex_on(void) { CALL("_GRALPHACOMBINE@20", 3 /*SCALE_OTHER*/, 1 /*LOCAL*/, 0 /*ITERATED*/, 1 /*TEXTURE*/, 0); }
static void tex_off(void) { CALL("_GRALPHACOMBINE@20", 1, 0, 0, 2, 0); }
void gfx_glow(int cx, int cy, int r, uint32_t rgb, int a) {         /* a soft round spot, added to the picture */
    if (!is_open) return;
    if (!tex_ok) { int old = add_flag; gfx_blend(1); gfx_rect_a(cx - r / 2, cy - r / 2, r, r, rgb, a / 3); gfx_blend(old); if (!old) apply_mode(0); return; }
    apply_mode(1); tex_on();
    tquad((float)(cx - r), (float)(cy - r), (float)(cx + r), (float)(cy + r), 0.5f, 192.5f, 63.5f, 255.5f, rgb, a);
    tex_off(); apply_mode(add_flag ? 1 : 0);
}
int gfx_text_w(double scale, const char *s) { return (int)(strlen(s) * 8 * scale + 0.5); }
int gfx_text(int x, int y, double scale, uint32_t rgb, int a, const char *s) {
    int w = gfx_text_w(scale, s);
    if (!is_open || !tex_ok) return w;
    apply_mode(0); tex_on();
    float gw = (float)(8 * scale), gh = (float)(16 * scale);
    static Vtx q[3];
    for (int i = 0; i < 3; i++) { setc(&q[i], rgb, a); q[i].oow = 1.0f; q[i].tmu[2] = 1.0f; }
    for (int i = 0; s[i]; i++) {
        unsigned c = (unsigned char)s[i]; if (c == ' ') continue; if (c < 32 || c > 126) c = '?';
        float s0 = (float)(((c - 32) % 16) * 16) + 0.1f, t0 = (float)(((c - 32) / 16) * 32) + 0.5f;
        float x0 = (float)x + i * gw, y0 = (float)y;
        q[0].x = x0; q[0].y = y0; q[0].tmu[0] = s0; q[0].tmu[1] = t0;
        q[1].x = x0 + 2 * gw; q[1].y = y0; q[1].tmu[0] = s0 + 15.6f; q[1].tmu[1] = t0;
        q[2].x = x0; q[2].y = y0 + 2 * gh; q[2].tmu[0] = s0; q[2].tmu[1] = t0 + 30.0f;
        CALL("_GRDRAWTRIANGLE@12", flat_lin(&q[0]), flat_lin(&q[1]), flat_lin(&q[2]));
    }
    tex_off();
    return w;
}
