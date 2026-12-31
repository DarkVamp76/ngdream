/* Glide 2 backend of the graphics layer: GLIDE2X.OVL is loaded by src/le.c and called through flat selectors (src/flat.c). GPL-3.0-or-later. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx.h"
#include "le.h"
#include "flat.h"

static LEMod *mod; static int is_open, glide_up; static char errbuf[200];
typedef struct { float x, y, z, r, g, b, ooz, a, oow; float tmu[9]; } Vtx;   /* GrVertex with room for three TMUs */
static Vtx va[3];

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
                                  "_GRBUFFERCLEAR@12", "_GRBUFFERSWAP@4", "_GRDRAWTRIANGLE@12", "_GRSSTWINCLOSE@0", "_GRGLIDESHUTDOWN@0", "_GRDEPTHBUFFERMODE@4" };
    for (unsigned i = 0; i < sizeof need / sizeof *need; i++) if (!F(need[i])) { snprintf(errbuf, sizeof errbuf, "%s: export %s missing", ovl, need[i]); return 4; }
    CALL0("_GRGLIDEINIT@0"); glide_up = 1;
    static uint32_t hw[1024]; memset(hw, 0, sizeof hw);
    if (!CALL("_GRSSTQUERYHARDWARE@4", flat_lin(hw)) || (int)hw[0] < 1) { CALL0("_GRGLIDESHUTDOWN@0"); glide_up = 0; strcpy(errbuf, "no 3dfx card found"); return 5; }
    CALL("_GRSSTSELECT@4", 0);
    if (!CALL("_GRSSTWINOPEN@28", 0, 7 /*640x480*/, 0 /*60 Hz*/, 0 /*ARGB*/, 0 /*upper left*/, 2, 0)) { CALL0("_GRGLIDESHUTDOWN@0"); glide_up = 0; strcpy(errbuf, "grSstWinOpen failed"); return 6; }
    CALL("_GRCOLORCOMBINE@20", 1 /*LOCAL*/, 0 /*FACTOR NONE*/, 1 /*LOCAL CONSTANT*/, 2 /*OTHER NONE*/, 0);
    CALL("_GRDEPTHBUFFERMODE@4", 0);
    for (int i = 0; i < 3; i++) va[i].oow = 1.0f;
    is_open = 1; return 0;
}

void gfx_close(void) {
    if (!is_open) return;
    CALL0("_GRSSTWINCLOSE@0"); CALL0("_GRGLIDESHUTDOWN@0"); is_open = 0; glide_up = 0;
}

void gfx_begin(uint32_t rgb) { if (is_open) CALL("_GRBUFFERCLEAR@12", rgb & 0xFFFFFF, 0, 0xFFFF); }
void gfx_end(void) { if (is_open) CALL("_GRBUFFERSWAP@4", 1); }

void gfx_rect(int x, int y, int w, int h, uint32_t rgb) {
    if (!is_open || w <= 0 || h <= 0) return;
    if (x < 0) { w += x; x = 0; } if (y < 0) { h += y; y = 0; }
    if (x + w > GFX_W) w = GFX_W - x; if (y + h > GFX_H) h = GFX_H - y;
    if (w <= 0 || h <= 0) return;
    float x0 = (float)x, y0 = (float)y, x1 = (float)(x + w), y1 = (float)(y + h);
    CALL("_GRCONSTANTCOLORVALUE@4", 0xFF000000u | (rgb & 0xFFFFFF));
    va[0].x = x0; va[0].y = y0; va[1].x = x1; va[1].y = y0; va[2].x = x1; va[2].y = y1;
    CALL("_GRDRAWTRIANGLE@12", flat_lin(&va[0]), flat_lin(&va[1]), flat_lin(&va[2]));
    va[1].x = x1; va[1].y = y1; va[2].x = x0; va[2].y = y1;
    CALL("_GRDRAWTRIANGLE@12", flat_lin(&va[0]), flat_lin(&va[1]), flat_lin(&va[2]));
}
