/* The Terratec EWS64 of ngPlayer as a rotating 3D model; the parts are sorted back to front and drawn in slices (ews_draw). GPL-3.0-or-later */
#include <math.h>
#include <stdlib.h>
#include "gfx.h"
#include "ews3d.h"
#include "ews_data.h"

#define Q (1.0f / 20000.0f)
#define D 7.0f
static float vx[EWS_NV][3], sx[EWS_NV], sy[EWS_NV], sw[EWS_NV];
static float tvx[12][3], tsx[12], tsy[12], tsw[12], bvx[12][3], bsx[12], bsy[12], bsw[12];
typedef struct { int t; float z; } Item;
static Item it[EWS_NT + 4]; static int nit, ipos, front; static float lit, actv;
static float cs, ca_, sa_, ct_, st_, ox, oy, S;

static void xf(const int16_t *v, int i, float *o, float *px, float *py, float *pw) {
    float x = v[3 * i] * Q, y = v[3 * i + 1] * Q, z = v[3 * i + 2] * Q;
    float x1 = x * ca_ + z * sa_, z1 = -x * sa_ + z * ca_;
    float y2 = y * ct_ - z1 * st_, z2 = y * st_ + z1 * ct_;
    o[0] = x1; o[1] = y2; o[2] = z2;
    float d = D - z2, oow = D / d;
    *px = ox + S * x1 * oow; *py = oy - S * y2 * oow; *pw = oow;
}
void ews_init(void) { gfx_photo_load(0, ews_front); gfx_photo_load(1, ews_back); }

static int cmpz(const void *a, const void *b) { float d = ((const Item *)b)->z - ((const Item *)a)->z; return d > 0 ? 1 : d < 0 ? -1 : 0; }
static void normal(const float *a, const float *b, const float *c, float *n) {
    float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2], wx = c[0] - a[0], wy = c[1] - a[1], wz = c[2] - a[2];
    n[0] = uy * wz - uz * wy; n[1] = uz * wx - ux * wz; n[2] = ux * wy - uy * wx;
    float l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]); if (l > 0) { n[0] /= l; n[1] /= l; n[2] /= l; }
}
static float shade(const float *n) { float d = n[0] * -0.35f + n[1] * 0.55f + n[2] * 0.76f; return 0.38f + 0.62f * (d > 0 ? d : 0); }

void ews_begin(double ang, double tilt, double act, int cx, int cy, int w) {
    ca_ = (float)cos(ang); sa_ = (float)sin(ang); ct_ = (float)cos(tilt); st_ = (float)sin(tilt);
    ox = (float)cx; oy = (float)cy; S = w / 2.1f; actv = (float)act;
    for (int i = 0; i < EWS_NV; i++) xf(ews_v, i, vx[i], &sx[i], &sy[i], &sw[i]);
    for (int i = 0; i < 12; i++) { xf(ews_tv, i, tvx[i], &tsx[i], &tsy[i], &tsw[i]); xf(ews_bv, i, bvx[i], &bsx[i], &bsy[i], &bsw[i]); }
    front = ca_ * ct_ > 0;
    nit = 0; ipos = 0;
    if (front) { it[nit].t = -1; it[nit++].z = 0; it[nit].t = -2; it[nit++].z = 0; }       /* the board and its picture first, the parts on top */
    {
        int k0 = nit;
        for (int t = 0; t < EWS_NT; t++) {
            int a = ews_i[3 * t], b = ews_i[3 * t + 1], c = ews_i[3 * t + 2];
            if (a < 8 && b < 8 && c < 8) continue;
            float n[3]; normal(vx[a], vx[b], vx[c], n);
            float mx = (vx[a][0] + vx[b][0] + vx[c][0]) / 3, my = (vx[a][1] + vx[b][1] + vx[c][1]) / 3, mz = (vx[a][2] + vx[b][2] + vx[c][2]) / 3;
            if (n[0] * (0 - mx) + n[1] * (0 - my) + n[2] * (D - mz) <= 0) continue;     /* faces away */
            it[nit].t = t; it[nit++].z = D - mz;
        }
        qsort(it + k0, nit - k0, sizeof *it, cmpz);
    }
    if (!front) { it[nit].t = -1; it[nit++].z = 0; it[nit].t = -2; it[nit++].z = 0; }    /* seen from behind the board hides the parts, only the bracket sticks out */
}

static uint32_t col(int vc, float sh, int boost) {
    int r = (int)(ews_pal[3 * vc] * sh), g = (int)(ews_pal[3 * vc + 1] * sh), b = (int)(ews_pal[3 * vc + 2] * sh);
    r += boost * 2 / 5; g += boost; b += boost * 6 / 5;
    if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
    return (uint32_t)(r << 16 | g << 8 | b);
}
static void photo(const float (*v)[3], const float *px, const float *py, const float *pw, const uint16_t *uv, const uint16_t *idx, int id) {
    float n[3]; normal(v[idx[0]], v[idx[1]], v[idx[2]], n);
    int sh = (int)(255 * (0.70f + 0.30f * (shade(n) - 0.38f) / 0.62f)); if (sh > 255) sh = 255;
    gfx_photo_begin(id);
    for (int t = 0; t < 6; t++) {
        float x[3], y[3], o[3], s[3], tt[3];
        for (int k = 0; k < 3; k++) { int i = idx[3 * t + k]; x[k] = px[i]; y[k] = py[i]; o[k] = pw[i]; s[k] = uv[2 * i] * (255.0f / 65535.0f); tt[k] = uv[2 * i + 1] * (127.5f / 65535.0f); }
        gfx_ptri(x, y, o, s, tt, sh);
    }
    gfx_photo_end();
}
int ews_draw(int n) {
    while (n-- > 0 && ipos < nit) {
        int t = it[ipos++].t;
        if (t == -1) {                                      /* the board: its box, flat colours */
            for (int q = 0; q < EWS_NT; q++) {
                int a = ews_i[3 * q], b = ews_i[3 * q + 1], c = ews_i[3 * q + 2];
                if (a >= 8 || b >= 8 || c >= 8) continue;
                float nn[3]; normal(vx[a], vx[b], vx[c], nn);
                float mx = (vx[a][0] + vx[b][0] + vx[c][0]) / 3, my = (vx[a][1] + vx[b][1] + vx[c][1]) / 3, mz = (vx[a][2] + vx[b][2] + vx[c][2]) / 3;
                if (nn[0] * (0 - mx) + nn[1] * (0 - my) + nn[2] * (D - mz) <= 0) continue;
                float x[3] = { sx[a], sx[b], sx[c] }, y[3] = { sy[a], sy[b], sy[c] };
                gfx_tri(x, y, col(ews_vc[a], shade(nn), 0));
            }
        } else if (t == -2) {
            if (front) photo(tvx, tsx, tsy, tsw, ews_tuv, ews_ti, 0); else photo(bvx, bsx, bsy, bsw, ews_buv, ews_bi, 1);
        } else {
            int a = ews_i[3 * t], b = ews_i[3 * t + 1], c = ews_i[3 * t + 2];
            float nn[3]; normal(vx[a], vx[b], vx[c], nn);
            float x[3] = { sx[a], sx[b], sx[c] }, y[3] = { sy[a], sy[b], sy[c] };
            gfx_tri(x, y, col(ews_vc[a], shade(nn), ews_vc[a] == 2 ? (int)(actv * 40) : 0));
        }
    }
    return ipos >= nit;
}
