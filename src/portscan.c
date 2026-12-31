/* Reads (never writes) the status byte at base+1 of some ports and prints what comes back; output also in PORTS.TXT.
 *   PORTSCAN [hex ports...]      default: 300 310 320 330 340 */
#include <stdio.h>
#include <stdlib.h>
#include <pc.h>
int main(int argc, char **argv) {
    int def[] = { 0x300, 0x310, 0x320, 0x330, 0x340 }, n = 5, *p = def, tmp[32];
    if (argc > 1) { n = 0; for (int i = 1; i < argc && n < 32; i++) tmp[n++] = (int)strtol(argv[i], 0, 16); p = tmp; }
    FILE *f = fopen("PORTS.TXT", "w");
    for (int i = 0; i < n; i++) {
        int b = p[i]; unsigned v[8]; int ff = 0;
        for (int k = 0; k < 8; k++) { v[k] = inportb(b + 1); if (v[k] == 0xFF) ff++; }
        char line[200]; int l = sprintf(line, "port %03X status(base+1) x8:", b);
        for (int k = 0; k < 8; k++) l += sprintf(line + l, " %02X", v[k]);
        sprintf(line + l, "   %s", ff == 8 ? "empty bus" : "something answers");
        puts(line); if (f) fprintf(f, "%s\n", line);
    }
    if (f) fclose(f);
    return 0;
}
