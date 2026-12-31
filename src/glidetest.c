/* Step 1 of the Glide support: load GLIDE2X.OVL with the LE loader and call a function that needs no hardware. */
#include <stdio.h>
#include <string.h>
#include "le.h"
typedef void (__attribute__((stdcall)) *getver_t)(char *);
int main(int argc, char **argv) {
    const char *path = argc > 1 ? argv[1] : "GLIDE2X.OVL"; char err[200];
    LEMod *m = le_load(path, err, sizeof err);
    if (!m) { printf("load failed: %s\n", err); return 1; }
    printf("%s loaded, %d named exports\n", path, le_nexports(m));
    if (argc > 2 && !strcmp(argv[2], "list")) for (int i = 0; i < le_nexports(m); i++) printf("%3d %s\n", le_export_ordinal(m, i), le_export_name(m, i));
    getver_t gv = (getver_t)le_export(m, "_GRGLIDEGETVERSION@4");
    if (!gv) { printf("grGlideGetVersion not found\n"); return 1; }
    char ver[128]; memset(ver, 0, sizeof ver);
    gv(ver);
    printf("grGlideGetVersion: \"%s\"\n", ver);
    return 0;
}
