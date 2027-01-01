/* Dream SAM9407 (Terratec EWS64) access from DOS, DJGPP. GPL-3.0-or-later.
   Protocol facts were measured on a real EWS64S (see the notes in the project), not only read from the data sheet. */
#pragma once
#include <stdint.h>

int  sam_init(int base);                       /* base port (320h on the EWS64S); UART mode; 0 = ok */
int  sam_find(void);                           /* read only search over 300h..340h for the idle status B0h; the base port, or 0 */
int  sam_probe(int base);                      /* read only: 1 = something answers at the status port, 0 = floating bus (no card there) */
int  sam_ctl(int c);                           /* control byte; 0 = ok, -1 = timeout */
int  sam_dat(int d);                           /* data byte */
int  sam_get(void);                            /* next answer byte, -1 = none */
void sam_drain(void);                          /* drop pending answer bytes */
int  sam_wr(uint32_t waddr, const uint16_t *src, int nwords);   /* WRT_MEM at a WORD address, any length */
int  sam_rd(uint32_t waddr, uint16_t *dst, int nwords);         /* RD_MEM */

/* static wave voices (VOI_*). Offsets are WORD addresses inside the 256K-word bank (bank = waddr >> 18). */
int  sam_voice_open(int v);
int  sam_voice_close(int v);
int  sam_voice_start(int v);
int  sam_voice_stop(int v);
int  sam_voice_mem(int v, int fmt, uint32_t start, uint32_t loop, uint32_t end);   /* word addresses of the whole memory; fmt 0 = 16 bit forward loop */
int  sam_voice_vol(int v, int vol);            /* 0..255 */
int  sam_voice_main(int v, int right, int left);   /* 0..255 each */
int  sam_voice_aux(int v, int right, int left);
int  sam_voice_pitch(int v, int pitch);        /* 0x400 = nominal */
int  sam_voice_filter(int v, int q, int fc);   /* 255 = open */
int  sam_voice_pos(int v, uint32_t *waddr);    /* current position, word address; 0 = ok */
int  sam_voice_posraw(int v, int *b);      /* the 5 answer bytes of GET_POS, unpacked (experiments) */
