/* Loader for Watcom "DOS/4G dynamic link library" files (LE format, e.g. the 3dfx GLIDE2X.OVL) inside a DJGPP program. GPL-3.0-or-later. */
#pragma once
#include <stdint.h>

typedef struct LEMod LEMod;
LEMod *le_load(const char *path, char *err, int errsz);      /* NULL on error (message in err) */
void  *le_export(LEMod *m, const char *name);                /* address of an exported function (by name), NULL if none */
void  *le_export_ord(LEMod *m, int ordinal);                 /* by ordinal (1 based) */
int    le_nexports(LEMod *m);
const char *le_export_name(LEMod *m, int idx);               /* idx 0..n-1 of the named exports */
int    le_export_ordinal(LEMod *m, int idx);
void   le_use_linear(uint32_t ds_base);                  /* call before le_load: fixups and le_export_lin use linear addresses (ds_base + offset) */
uint32_t le_export_lin(LEMod *m, const char *name);          /* linear address of an export, 0 if none */
int le_obj_info(LEMod *m, int i, uint32_t *lin, uint32_t *size);   /* linear address and size of object i (0 based) */
