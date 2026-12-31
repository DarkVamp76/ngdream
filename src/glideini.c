/* Glide hardware test: load GLIDE2X.OVL, init, query, open 640x480, clear in colours, draw a Gouraud triangle.
 *   GLIDEINI [file.ovl] [nodraw]      (default: GLIDE2X.OVL in the current directory, then along PATH) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pc.h>
#include <time.h>
#include <conio.h>
#include <signal.h>
#include <setjmp.h>
#include <sys/exceptn.h>
#include "le.h"
#include "flat.h"

static void on_sig(int sg) {
    printf("SIGNAL %d at cs:eip=%04x:%08lx ss:esp=%04x:%08lx ds=%04x eax=%08lx ebx=%08lx ecx=%08lx edx=%08lx esi=%08lx edi=%08lx\n", sg,
           (*__djgpp_exception_state_ptr)[0].__cs, (*__djgpp_exception_state_ptr)[0].__eip, (*__djgpp_exception_state_ptr)[0].__ss, (*__djgpp_exception_state_ptr)[0].__esp,
           (*__djgpp_exception_state_ptr)[0].__ds, (*__djgpp_exception_state_ptr)[0].__eax, (*__djgpp_exception_state_ptr)[0].__ebx, (*__djgpp_exception_state_ptr)[0].__ecx,
           (*__djgpp_exception_state_ptr)[0].__edx, (*__djgpp_exception_state_ptr)[0].__esi, (*__djgpp_exception_state_ptr)[0].__edi);
    fflush(stdout); _exit(9);
}
static LEMod *mod;
static uint32_t F(const char *n) { uint32_t a = le_export_lin(mod, n); if (!a) { printf("export %s missing\n", n); exit(1); } return a; }
#define CALL(name, ...) ({ uint32_t a_[] = { __VA_ARGS__ }; flat_call(F(name), a_, sizeof a_ / sizeof a_[0]); })
#define CALL0(name) flat_call(F(name), 0, 0)
static double now(void) { return (double)uclock() / UCLOCKS_PER_SEC; }

typedef struct { float x, y, z, r, g, b, ooz, a, oow; float tmu[3 * 3]; } Vtx;   /* GrVertex (Glide 2): room for up to 3 TMUs */

static char *find_ovl(const char *arg, char *buf) {
    if (arg) { strcpy(buf, arg); return buf; }
    FILE *f = fopen("GLIDE2X.OVL", "rb"); if (f) { fclose(f); strcpy(buf, "GLIDE2X.OVL"); return buf; }
    const char *p = getenv("PATH");
    while (p && *p) { const char *e = strchr(p, ';'); size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l && l < 200) { snprintf(buf, 260, "%.*s%sGLIDE2X.OVL", (int)l, p, (p[l - 1] == '\\' || p[l - 1] == '/') ? "" : "\\"); if ((f = fopen(buf, "rb"))) { fclose(f); return buf; } }
        p = e ? e + 1 : NULL; }
    return NULL;
}

int main(int argc, char **argv) {
    char path[300], err[200];
    signal(SIGFPE, on_sig);
    int nodraw = argc > 2 && !strcmp(argv[2], "nodraw");
    if (!find_ovl(argc > 1 && strcmp(argv[1], "-") ? argv[1] : NULL, path)) { printf("GLIDE2X.OVL not found (current directory, PATH)\n"); return 1; }
    int r = flat_init(); if (r) { printf("flat segments failed (%d)\n", r); return 1; }
    le_use_linear(flat_base());
    mod = le_load(path, err, sizeof err); if (!mod) { printf("load failed: %s\n", err); return 1; }
    printf("%s loaded\n", path); for (int i = 0; i < 3; i++) { uint32_t a, z; if (!le_obj_info(mod, i, &a, &z)) printf("  object %d at %08x size %x\n", i + 1, a, z); } fflush(stdout);
    static char ver[128]; memset(ver, 0, sizeof ver);
    CALL("_GRGLIDEGETVERSION@4", flat_lin(ver));
    printf("Glide version %s\n", ver); fflush(stdout);
    CALL0("_GRGLIDEINIT@0");
    printf("grGlideInit done\n"); fflush(stdout);
    static uint32_t hw[1024]; memset(hw, 0, sizeof hw);
    uint32_t ok = CALL("_GRSSTQUERYHARDWARE@4", flat_lin(hw));
    printf("grSstQueryHardware: %u, %d board(s), type of the first: %d\n", ok, (int)hw[0], (int)hw[1]); fflush(stdout);
    if (!ok || nodraw) { CALL0("_GRGLIDESHUTDOWN@0"); printf("(no window opened)\n"); return ok ? 0 : 2; }
    printf("selecting board 0 ...\n"); fflush(stdout);
    CALL("_GRSSTSELECT@4", 0);
    printf("opening 640x480 ...\n"); fflush(stdout);
    ok = CALL("_GRSSTWINOPEN@28", 0, 7 /*640x480*/, 0 /*60 Hz*/, 0 /*ARGB*/, 0 /*upper left*/, 2, 0);
    printf("grSstWinOpen: %u\n", ok); fflush(stdout);
    if (!ok) { printf("grSstWinOpen failed\n"); CALL0("_GRGLIDESHUTDOWN@0"); return 3; }
    CALL("_GRCOLORCOMBINE@20", 1 /*LOCAL*/, 0 /*FACTOR NONE*/, 1 /*LOCAL CONSTANT*/, 2 /*OTHER NONE*/, 0);
    static const uint32_t cols[3] = { 0x00FF0000, 0x0000FF00, 0x000000FF };
    for (int i = 0; i < 3; i++) {
        CALL("_GRCONSTANTCOLORVALUE@4", cols[i]);
        CALL("_GRBUFFERCLEAR@12", cols[i], 0, 0xFFFF);
        CALL("_GRBUFFERSWAP@4", 1);
        double t = now(); while (now() - t < 0.7) ;
    }
    /* a Gouraud triangle on a dark background */
    CALL("_GRCOLORCOMBINE@20", 1 /*LOCAL*/, 0, 0 /*LOCAL ITERATED*/, 2, 0);
    CALL("_GRDEPTHBUFFERMODE@4", 0);
    static Vtx v[3]; memset(v, 0, sizeof v);
    v[0].x = 320; v[0].y = 60;  v[0].r = 255; v[0].a = 255; v[0].oow = 1;
    v[1].x = 560; v[1].y = 420; v[1].g = 255; v[1].a = 255; v[1].oow = 1;
    v[2].x = 80;  v[2].y = 420; v[2].b = 255; v[2].a = 255; v[2].oow = 1;
    for (int k = 0; k < 90; k++) {
        CALL("_GRBUFFERCLEAR@12", 0x00101030, 0, 0xFFFF);
        CALL("_GRDRAWTRIANGLE@12", flat_lin(&v[0]), flat_lin(&v[1]), flat_lin(&v[2]));
        CALL("_GRBUFFERSWAP@4", 1);
        double t = now(); while (now() - t < 0.03) ;
        v[0].x = 320 + 100 * ((k % 30) / 15.0 - 1); if (kbhit()) break;
    }
    CALL0("_GRSSTWINCLOSE@0");
    CALL0("_GRGLIDESHUTDOWN@0");
    printf("done\n");
    printf("privileged instructions skipped: %d\n", flat_emu_count); for (int i = 0; i < flat_emu_count && i < 8; i++) printf("  %s\n", flat_emu_log[i]);
    return 0;
}
