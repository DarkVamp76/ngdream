#pragma once
#include <stdlib.h>
#include <string.h>
#define C80 3
static inline void textmode(int m){} static inline void clrscr(void){}
static int kb_i; static int kb_calls; static inline int kbhit(void){ kb_calls++; return (kb_calls % 3000)==0; }
#define K_Escape 0x11b
#define K_Up 0x148
#define K_Left 0x14B
#define K_F1 0x13b
#define K_F10 0x144
#define K_F8 0x142
#define K_PageUp 0x149
#define K_PageDown 0x151
#define K_Right 0x14D
#define K_Down 0x150
#define K_PageUp 0x149
#define K_PageDown 0x151
#define K_Home 0x147
#define K_End 0x14F
#define K_Tab 9
#define K_BackSpace 8
#define K_Return 13
static inline int getkey(void){ const char *k = getenv("MOCKKEYS"); if (!k || !k[kb_i]) return K_Escape; char c = k[kb_i++]; switch(c){case 'u':return K_Up;case 'd':return K_Down;case 'e':return K_Return;case 'b':return K_BackSpace;case 'q':return K_Escape;case 'r':return K_Right;case 'l':return K_Left;} return c; }
