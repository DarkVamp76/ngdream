/* ngDream: MOD / S3M / XM songs (the XSong of the ngPlayer engines) as an ITSong for the parts of the player that only know ITSong
 * (sample upload to the card, pattern / sample display). The sample data is shared with the XSong, not copied. GPL-3.0-or-later */
#pragma once
#include "core.h"
#include "it.h"
ITSong *xadapt_build(const XSong *x);            /* NULL = out of memory */
void    xadapt_free(ITSong *s);                  /* frees the table, not the sample data of the XSong */
int     xadapt_smp(const XSong *x, const XSmp *m);   /* index of an XSmp in the sample table of the ITSong (1..), 0 = not one of the song's samples */
