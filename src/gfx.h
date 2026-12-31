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
const char *gfx_error(void);
void        gfx_close(void);                       /* back to the text mode */
void        gfx_begin(uint32_t rgb);               /* clear the frame */
void        gfx_rect(int x, int y, int w, int h, uint32_t rgb);
void        gfx_end(void);                         /* show the frame */
#else
static inline void gfx_set_exe(const char *a) { (void)a; }
static inline int gfx_open(const char *o) { (void)o; return -1; }
static inline const char *gfx_error(void) { return "no graphics in this build"; }
static inline void gfx_close(void) {}
static inline void gfx_begin(uint32_t c) { (void)c; }
static inline void gfx_rect(int x, int y, int w, int h, uint32_t c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
static inline void gfx_end(void) {}
#endif
