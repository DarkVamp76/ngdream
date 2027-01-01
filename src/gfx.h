/* Graphics layer of the DOS player: 640x480, flat rectangles. Backend 1: 3dfx Glide 2 through GLIDE2X.OVL (src/gfx_glide.c).
 * Without DJGPP (native mock build) every call is a stub and gfx_open fails. GPL-3.0-or-later. */
#pragma once
#include <stdint.h>
#define GFX_W 640
#define GFX_H 480
#ifdef __DJGPP__
/* ovl: path of a GLIDE2X.OVL, or NULL = GLIDE2X.OVL in the current directory, then in the folder of the program.  0 = ok, else message in gfx_error() */
void        gfx_set_exe(const char *argv0);        /* the folder of the program is searched for GLIDE2X.OVL as well */
int         gfx_open(const char *ovl);
int         gfx_available(const char *ovl);       /* 1 = a GLIDE2X.OVL is there (same search as gfx_open) */
const char *gfx_error(void);
void        gfx_close(void);                       /* back to the text mode */
void        gfx_begin(uint32_t rgb);               /* clear the frame */
void        gfx_rect(int x, int y, int w, int h, uint32_t rgb);
void        gfx_end(void);                         /* show the frame */
/* colours are 0xRRGGBB, alpha 0..255; every shape is blended over what is there (gfx_blend(1): added, for glow) */
void        gfx_blend(int additive);
int         gfx_pending(void);
int         gfx_nbuf(void);                        /* colour buffers of the card (3 = triple buffering) */
void        gfx_fill(int x, int y, int w, int h, uint32_t rgb);   /* opaque flat rectangle by the fast fill of the card */                     /* frames the card has not shown yet (0 = a new frame can start without waiting) */
void        gfx_bench(double *call_us, double *tri_us);
void        gfx_swaptest(double *swap_ms, double *done_ms, int interval);   /* empty frames: time from one swap to the next, and until the card reports no swap pending */   /* cost of an empty call and of a small triangle, microseconds */
void        gfx_gamma(double g);                   /* gamma of the card (1.0 = linear); >1 brighter, <1 darker */
void        gfx_rect_a(int x, int y, int w, int h, uint32_t rgb, int a);
void        gfx_grad(int x, int y, int w, int h, uint32_t rgb_top, int a_top, uint32_t rgb_bot, int a_bot);                         /* vertical gradient */
void        gfx_rrect(int x, int y, int w, int h, int r, uint32_t rgb_top, int a_top, uint32_t rgb_bot, int a_bot);                   /* rounded corners (radius r <= 12), vertical gradient */
void        gfx_glow(int cx, int cy, int r, uint32_t rgb, int a);
void        gfx_line(float x0, float y0, float x1, float y1, uint32_t rgb, int a);                  /* one pixel wide */
void        gfx_photo_load(int id, const uint16_t *rgb565_256x128);     /* id 0/1: a picture for gfx_ptri (the texture memory of the card) */
void        gfx_tri(const float *x, const float *y, uint32_t rgb);                                  /* one opaque flat triangle */
void        gfx_photo_begin(int id);                                                                 /* textured triangles: gfx_ptri between begin and end */
void        gfx_ptri(const float *x, const float *y, const float *oow, const float *s, const float *t, int shade);   /* s 0..255, t 0..127, shade 0..255 modulates; oow = 1/w for the perspective */
void        gfx_photo_end(void);
int         gfx_text(int x, int y, double scale, uint32_t rgb, int a, const char *s);   /* 8x16 BIOS font scaled; returns the width */
int         gfx_text_w(double scale, const char *s);                                                                    /* soft round glow (additive) */
#else
static inline void gfx_set_exe(const char *a) { (void)a; }
static inline int gfx_open(const char *o) { (void)o; return -1; }
static inline int gfx_available(const char *o) { (void)o; return 0; }
static inline const char *gfx_error(void) { return "no graphics in this build"; }
static inline void gfx_close(void) {}
static inline void gfx_begin(uint32_t c) { (void)c; }
static inline void gfx_rect(int x, int y, int w, int h, uint32_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
static inline void gfx_end(void) {}
static inline void gfx_blend(int a) { (void)a; }
static inline int gfx_pending(void) { return 0; }
static inline int gfx_nbuf(void) { return 2; }
static inline void gfx_fill(int x, int y, int w, int h, uint32_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
static inline void gfx_bench(double *c, double *t) { *c = *t = 0; }
static inline void gfx_swaptest(double *a, double *b, int i) { (void)i; *a = *b = 0; }
static inline void gfx_gamma(double g) { (void)g; }
static inline void gfx_rect_a(int x, int y, int w, int h, uint32_t c, int a) { (void)x; (void)y; (void)w; (void)h; (void)c; (void)a; }
static inline void gfx_grad(int x, int y, int w, int h, uint32_t c, int a, uint32_t d, int b) { (void)x; (void)y; (void)w; (void)h; (void)c; (void)a; (void)d; (void)b; }
static inline void gfx_rrect(int x, int y, int w, int h, int r, uint32_t c, int a, uint32_t d, int b) { (void)x; (void)y; (void)w; (void)h; (void)r; (void)c; (void)a; (void)d; (void)b; }
static inline void gfx_line(float a, float b, float c, float d, uint32_t e, int f) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; }
static inline void gfx_photo_load(int i, const uint16_t *p) { (void)i; (void)p; }
static inline void gfx_tri(const float *x, const float *y, uint32_t c) { (void)x; (void)y; (void)c; }
static inline void gfx_photo_begin(int i) { (void)i; }
static inline void gfx_ptri(const float *x, const float *y, const float *o, const float *s, const float *t, int sh) { (void)x; (void)y; (void)o; (void)s; (void)t; (void)sh; }
static inline void gfx_photo_end(void) {}
static inline int gfx_text(int x, int y, double sc, uint32_t c, int a, const char *s) { (void)x; (void)y; (void)sc; (void)c; (void)a; (void)s; return 0; }
static inline int gfx_text_w(double sc, const char *s) { (void)sc; (void)s; return 0; }
static inline void gfx_glow(int x, int y, int r, uint32_t c, int a) { (void)x; (void)y; (void)r; (void)c; (void)a; }
#endif
