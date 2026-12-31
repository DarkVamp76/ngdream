/* Test of the flat-call thunk with tiny hand-made functions (no module). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <setjmp.h>
#include <sys/exceptn.h>
#include "flat.h"
static void on_sig(int s) {
    printf("SIGNAL %d at cs:eip=%04x:%08lx ss=%04x esp=%08lx ds=%04x es=%04x\n", s, (*__djgpp_exception_state_ptr)[0].__cs, (*__djgpp_exception_state_ptr)[0].__eip,
           (*__djgpp_exception_state_ptr)[0].__ss, (*__djgpp_exception_state_ptr)[0].__esp, (*__djgpp_exception_state_ptr)[0].__ds, (*__djgpp_exception_state_ptr)[0].__es);
    fflush(stdout); _exit(9);
}
int main(void) {
    signal(SIGSEGV, on_sig); signal(SIGILL, on_sig); signal(SIGFPE, on_sig);
    int r = flat_init(); printf("flat_init=%d base=%08x\n", r, flat_base()); fflush(stdout); if (r) return 1;
    /* int __stdcall f(int a, int *p): *p = a * 2; return a + 1;   mov eax,[esp+4]; mov ecx,[esp+8]; lea edx,[eax+eax]; mov [ecx],edx; inc eax; ret 8 */
    static uint8_t code[] = { 0x8B,0x44,0x24,0x04, 0x8B,0x4C,0x24,0x08, 0x8D,0x14,0x00, 0x89,0x11, 0x40, 0xC2,0x08,0x00 };
    uint8_t *c = malloc(64); memcpy(c, code, sizeof code);
    static int out = 0; uint32_t a[2] = { 20, flat_lin(&out) };
    printf("calling the flat function ...\n"); fflush(stdout);
    uint32_t res = flat_call(flat_lin(c), a, 2);
    printf("result %u (expect 21), out=%d (expect 40)\n", res, out);
    uint32_t res2 = flat_call(flat_lin(c), a, 2);
    printf("again: %u\n", res2);
    return 0;
}
