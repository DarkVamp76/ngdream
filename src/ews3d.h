/* The Terratec EWS64 of ngPlayer as a rotating 3D model (flat shaded boxes, the photo of the board as texture), drawn through gfx.h. GPL-3.0-or-later */
#pragma once
#ifdef __DJGPP__
void ews_init(void);                                                        /* loads the board pictures into the card (once, after gfx_open) */
void ews_begin(double ang, double tilt, double act, int cx, int cy, int w);  /* a new picture: angle (rad), tilt, activity 0..1, centre and width in pixels */
int  ews_draw(int n);                                                       /* draws up to n parts; 1 = the picture is complete */
#else
static inline void ews_init(void) {}
static inline void ews_begin(double a, double t, double c, int x, int y, int w) { (void)a; (void)t; (void)c; (void)x; (void)y; (void)w; }
static inline int ews_draw(int n) { (void)n; return 1; }
#endif
