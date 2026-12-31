/* Loader for Watcom "DOS/4G dynamic link library" files (LE format) inside a DJGPP program. GPL-3.0-or-later.
 * Only what GLIDE2X.OVL needs: objects, page map, internal fixups (32 bit offset / self-relative), resident names, entry table.
 * Addresses are DJGPP data offsets (the DS-relative pointers of this program), so code and data of the module work with DJGPP's own segments. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include "le.h"

static uintptr_t lin_add;     /* added to every address of the module: 0 = DJGPP data offsets, DS base = linear addresses (module runs in flat segments) */
void le_use_linear(uint32_t ds_base) { lin_add = ds_base; }
typedef struct { uint32_t vsize, base, flags, pmi, npages; uint8_t *mem; } Obj;
typedef struct { char name[64]; int ord; } Name;
struct LEMod {
    uint8_t *file; long flen; uint32_t le;
    int nobj; Obj *obj;
    int nnames; Name *names;
    int nent; struct { int obj; uint32_t off; } *ent;
};

static uint32_t u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t u16(const uint8_t *p) { return p[0] | p[1] << 8; }
#define FAIL(...) do { snprintf(err, errsz, __VA_ARGS__); return NULL; } while (0)

LEMod *le_load(const char *path, char *err, int errsz) {
    FILE *f = fopen(path, "rb"); if (!f) FAIL("cannot open %s", path);
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    LEMod *m = calloc(1, sizeof *m); m->file = malloc(n); m->flen = n;
    if (fread(m->file, 1, n, f) != (size_t)n) { fclose(f); FAIL("read error"); } fclose(f);
    const uint8_t *d = m->file;
    if (n < 0x100 || d[0] != 'M' || d[1] != 'Z') FAIL("not an MZ executable");
    m->le = u32(d + 0x3c);
    const uint8_t *h = d + m->le;
    if (h[0] != 'L' || h[1] != 'E') FAIL("no LE header");
    uint32_t pagesz = u32(h + 0x28), npages = u32(h + 0x14), lastpg = u32(h + 0x2c);
    uint32_t objtab = u32(h + 0x40), nobj = u32(h + 0x44), pmap = u32(h + 0x48), resn = u32(h + 0x58), enttab = u32(h + 0x5c);
    uint32_t fpt = u32(h + 0x68), frt = u32(h + 0x6c), nimp = u32(h + 0x74), datapg = u32(h + 0x80);
    if (nimp) FAIL("module has imports (not supported)");
    if (pagesz != 4096) FAIL("page size %u", pagesz);
    m->nobj = nobj; m->obj = calloc(nobj, sizeof(Obj));
    for (uint32_t i = 0; i < nobj; i++) {
        const uint8_t *o = h + objtab + 24 * i; Obj *ob = &m->obj[i];
        ob->vsize = u32(o); ob->base = u32(o + 4); ob->flags = u32(o + 8); ob->pmi = u32(o + 12); ob->npages = u32(o + 16);
        size_t sz = (ob->vsize + 4095) & ~4095u; if (!sz) sz = 4096;
        { uint8_t *raw = malloc(sz + 4096); ob->mem = raw ? (uint8_t *)(((uintptr_t)raw + 4095) & ~(uintptr_t)4095) : NULL; } if (!ob->mem) FAIL("out of memory (object %u, %zu bytes)", i + 1, sz);
        memset(ob->mem, 0, sz);
        for (uint32_t k = 0; k < ob->npages; k++) {
            const uint8_t *e = h + pmap + 4 * (ob->pmi - 1 + k);
            uint32_t pn = e[0] << 16 | e[1] << 8 | e[2];
            long off = datapg + (long)(pn - 1) * pagesz; uint32_t len = pn == npages ? lastpg : pagesz;
            if (off + len > n) FAIL("page %u outside the file", pn);
            if ((k + 1) * pagesz > sz) FAIL("object %u pages exceed its size", i + 1);
            memcpy(ob->mem + k * pagesz, d + off, len);
        }
    }
    /* fixups, page by page */
    uint32_t fixbad = 0;
    for (uint32_t i = 0; i < nobj; i++) {
        Obj *ob = &m->obj[i];
        for (uint32_t k = 0; k < ob->npages; k++) {
            uint32_t gp = ob->pmi - 1 + k;                        /* index of the page in the module (0 based) */
            uint32_t a = u32(h + fpt + 4 * gp), b = u32(h + fpt + 4 * (gp + 1));
            const uint8_t *r = h + frt + a, *end = h + frt + b;
            while (r < end) {
                int src = r[0], tf = r[1]; r += 2;
                int listn = 0; int16_t so = 0;
                if (src & 0x20) listn = *r++; else { so = (int16_t)u16(r); r += 2; }
                if ((tf & 3) != 0) FAIL("unsupported fixup target type %d", tf & 3);
                int tobj = (tf & 0x40) ? u16(r) : r[0]; r += (tf & 0x40) ? 2 : 1;
                uint32_t toff = 0;
                if ((src & 15) != 2) { if (tf & 0x10) { toff = u32(r); r += 4; } else { toff = u16(r); r += 2; } }
                uint32_t add = 0; if (tf & 4) { if (tf & 0x20) { add = u32(r); r += 4; } else { add = u16(r); r += 2; } }
                if (tobj < 1 || tobj > (int)nobj) FAIL("fixup target object %d", tobj);
                uintptr_t target = (uintptr_t)m->obj[tobj - 1].mem + lin_add + toff + add;
                int cnt = listn ? listn : 1;
                for (int c = 0; c < cnt; c++) {
                    int16_t s = listn ? (int16_t)u16(r + 2 * c) : so;
                    uint8_t *dst = ob->mem + k * pagesz + s;
                    if ((src & 15) == 7) { uint32_t v = (uint32_t)target; memcpy(dst, &v, 4); }
                    else if ((src & 15) == 8) { uint32_t v = (uint32_t)(target - ((uintptr_t)dst + lin_add + 4)); memcpy(dst, &v, 4); }
                    else { fixbad++; if (fixbad < 5) fprintf(stderr, "le: fixup source type %d not handled (obj %u page %u)\n", src & 15, i + 1, k); }
                }
                if (listn) r += 2 * listn;
            }
        }
    }
    if (fixbad) FAIL("%u fixups of unsupported type", fixbad);
    /* resident names */
    { const uint8_t *p = h + resn; int cap = 64; m->names = malloc(cap * sizeof(Name));
      while (*p) { int l = *p; if (m->nnames == cap) { cap *= 2; m->names = realloc(m->names, cap * sizeof(Name)); }
        Name *nm = &m->names[m->nnames]; int cp = l > 63 ? 63 : l; memcpy(nm->name, p + 1, cp); nm->name[cp] = 0; nm->ord = u16(p + 1 + l);
        if (nm->ord) m->nnames++; p += l + 3; } }
    /* entry table */
    { const uint8_t *p = h + enttab; int cap = 256; m->ent = malloc(cap * sizeof *m->ent); m->nent = 0;
      while (*p) {
        int cnt = p[0], type = p[1]; p += 2;
        if (type == 0) { for (int i = 0; i < cnt; i++) { if (m->nent == cap) { cap *= 2; m->ent = realloc(m->ent, cap * sizeof *m->ent); } m->ent[m->nent].obj = 0; m->ent[m->nent++].off = 0; } continue; }
        int ob = u16(p); p += 2;
        for (int i = 0; i < cnt; i++) {
            if (m->nent == cap) { cap *= 2; m->ent = realloc(m->ent, cap * sizeof *m->ent); }
            if (type == 1) { m->ent[m->nent].obj = ob; m->ent[m->nent].off = u16(p + 1); p += 3; }
            else if (type == 3) { m->ent[m->nent].obj = ob; m->ent[m->nent].off = u32(p + 1); p += 5; }
            else FAIL("entry table type %d", type);
            m->nent++;
        } } }
    free(m->file); m->file = NULL;
    return m;
}

void *le_export_ord(LEMod *m, int o) {
    if (o < 1 || o > m->nent || !m->ent[o - 1].obj) return NULL;
    return m->obj[m->ent[o - 1].obj - 1].mem + m->ent[o - 1].off;
}
uint32_t le_export_lin(LEMod *m, const char *name) { void *p = le_export(m, name); return p ? (uint32_t)((uintptr_t)p + lin_add) : 0; }
void *le_export(LEMod *m, const char *name) {
    for (int i = 0; i < m->nnames; i++) if (!strcasecmp(m->names[i].name, name)) return le_export_ord(m, m->names[i].ord);
    return NULL;
}
int le_nexports(LEMod *m) { return m->nnames; }
const char *le_export_name(LEMod *m, int i) { return m->names[i].name; }
int le_export_ordinal(LEMod *m, int i) { return m->names[i].ord; }

int le_obj_info(LEMod *m, int i, uint32_t *lin, uint32_t *size) { if (i < 0 || i >= m->nobj) return -1; *lin = (uint32_t)((uintptr_t)m->obj[i].mem + lin_add); *size = m->obj[i].vsize; return 0; }
