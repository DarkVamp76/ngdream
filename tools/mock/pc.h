#pragma once
#include <stdint.h>
#include <stdio.h>
static inline long long uclock(void){ static long long t; t += 20; return t; }
#define UCLOCKS_PER_SEC 1000000
static uint16_t mock_last[80*25]; static int mock_frames;
static inline void ScreenUpdate(const void *v){ __builtin_memcpy(mock_last, v, sizeof mock_last); mock_frames++; }
static inline void ScreenSetCursor(int r,int c){}
static inline void mock_dump(void){ static const char *cp[256]; for(int y=0;y<25;y++){ for(int x=0;x<80;x++){ int c=mock_last[y*80+x]&255; int ch=c<128?c:(c==0xDB?'#':c==0xFA?'.':c==0xC4?'-':c==0xC5?'+':c==0xFE?'@':'?'); if(c<32)ch=' '; fputc(ch,stderr);} fputc('\n',stderr);} }
__attribute__((destructor)) static void md(void){ mock_dump(); }
