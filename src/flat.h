/* Run Watcom flat-model code (base 0 selectors) from a DJGPP program: own flat CS/DS/SS, stdcall calls. GPL-3.0-or-later. */
#pragma once
#include <stdint.h>
int      flat_init(void);                                   /* 0 = ok */
uint32_t flat_base(void);                                   /* linear address of this program's data segment offset 0 */
uint32_t flat_lin(const void *p);                           /* DJGPP pointer -> linear address */
uint32_t flat_call(uint32_t func_lin, const uint32_t *args, int nargs);   /* stdcall function in flat code; returns EAX */
extern int flat_emu_count; extern char flat_emu_log[8][48];     /* privileged instructions skipped in the module: how many, and the first eight */
