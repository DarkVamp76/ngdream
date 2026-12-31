/* Test of the graphics layer: 64 animated level bars with pan markers, as the play screen draws them; prints the frame rate.
 *   GFXDEMO [file.ovl] [frames]     any key ends it */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <conio.h>
#include <time.h>
#include "gfx.h"
static double now(void) { return (double)uclock() / UCLOCKS_PER_SEC; }
int main(int argc, char **argv) {
    int frames = argc > 2 ? atoi(argv[2]) : 200, n = 0;
    if (gfx_open(argc > 1 && argv[1][0] != '-' ? argv[1] : NULL)) { printf("gfx_open: %s\n", gfx_error()); return 1; }
    { double cu, tu; gfx_bench(&cu, &tu); printf("empty call %.1f us, rectangle %.1f us\n", cu, tu * 2); }
    double t0 = now();
    for (; n < frames && !kbhit(); n++) {
        gfx_begin(0x06080C);
        for (int ch = 0; ch < 64; ch++) {
            int col = ch / 32, row = ch % 32, cx = 20 + col * 300, cy = 44 + row * 13, barw = 230;
            double f = 0.5 + 0.5 * sin(n * 0.11 + ch * 0.7);
            gfx_rect(cx, cy, barw, 10, 0x141A24);
            int fill = (int)(f * barw), g1 = (int)(0.62 * barw), g2 = (int)(0.85 * barw);
            gfx_rect(cx, cy, fill < g1 ? fill : g1, 10, 0x28C850);
            if (fill > g1) gfx_rect(cx + g1, cy, (fill < g2 ? fill : g2) - g1, 10, 0xE0C830);
            if (fill > g2) gfx_rect(cx + g2, cy, fill - g2, 10, 0xE03C32);
            gfx_rect(cx + 240 + (int)(f * 50), cy, 4, 10, 0x50E0F0);
        }
        gfx_end();
    }
    double dt = now() - t0;
    gfx_close();
    printf("%d frames in %.2f s = %.1f fps\n", n, dt, n / dt);
    return 0;
}
