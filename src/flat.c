#include <stdlib.h>
#include <string.h>
#include <dpmi.h>
#include <go32.h>
#include <signal.h>
#include <setjmp.h>
#include <sys/exceptn.h>
#include <stdio.h>
#include "flat.h"

typedef struct {
    uint32_t newesp; uint16_t newss, p0;       /* 0, 4 */
    uint32_t stubofs; uint16_t stubcs, p1;     /* 8, 12 */
    uint32_t func;                             /* 16 */
    uint32_t oldesp; uint16_t oldss, p2;       /* 20, 24 */
    uint32_t result;                           /* 28 */
    uint32_t p3;                               /* 32 */
    uint32_t farlin;                           /* 36 */
    uint32_t retofs; uint16_t retcs, p4;       /* 40: far pointer back into the thunk (read by the stub through its own absolute address) */
} Frame;
extern void flat_thunk(Frame *f);
extern char flat_thunk_back[];

static unsigned long ds_base; static int cs_flat, ds_flat;
static uint8_t *stack_buf; static uint32_t stack_size = 256 * 1024; static uint8_t *stub;
static Frame frame;

/* Privileged instructions in the module (MSR access of Glide's CPU detection, cache flush, control registers) fault in ring 3.
 * Glide expects its caller to catch that; we skip them here and keep a log. */
int flat_emu_count; char flat_emu_log[8][48];
static void emu_log(const uint8_t *p, unsigned long eip) {
    if (flat_emu_count < 8) snprintf(flat_emu_log[flat_emu_count], 48, "%08lx: %02x %02x %02x", eip, p[0], p[1], p[2]);
    flat_emu_count++;
}
static void flat_sig(int sg) {
    struct __jmp_buf *s = &(*__djgpp_exception_state_ptr)[0];
    if (s->__cs == (unsigned)cs_flat) {
        const uint8_t *p = (const uint8_t *)(uintptr_t)(s->__eip - ds_base);   /* linear -> DJGPP data offset */
        int skip = 0;
        if (p[0] == 0x0F && p[1] == 0x32) { s->__eax = 0; s->__edx = 0; skip = 2; }        /* rdmsr */
        else if (p[0] == 0x0F && (p[1] == 0x30 || p[1] == 0x08 || p[1] == 0x09)) skip = 2;  /* wrmsr, invd, wbinvd */
        else if (p[0] == 0x0F && (p[1] == 0x20 || p[1] == 0x22)) {                          /* mov r32,crN / mov crN,r32 */
            if (p[1] == 0x20) switch (p[2] & 7) { case 0: s->__eax = 0; break; case 1: s->__ecx = 0; break; case 2: s->__edx = 0; break; case 3: s->__ebx = 0; break;
                                                   case 5: s->__ebp = 0; break; case 6: s->__esi = 0; break; case 7: s->__edi = 0; break; }
            skip = 3; }
        if (skip) { emu_log(p, s->__eip); s->__eip += skip; longjmp(*__djgpp_exception_state_ptr, s->__eax ? (int)s->__eax : 1); }
    }
    signal(sg, SIG_DFL); raise(sg);        /* anything else: the normal crash report */
}

int flat_init(void) {
    if (cs_flat) return 0;
    if (__dpmi_get_segment_base_address(_my_ds(), &ds_base) < 0) return -1;
    int first = __dpmi_allocate_ldt_descriptors(2); if (first < 0) return -2;
    int inc = __dpmi_get_selector_increment_value();
    cs_flat = first; ds_flat = first + inc;
    int ra_cs = __dpmi_get_descriptor_access_rights(_my_cs()), ra_ds = __dpmi_get_descriptor_access_rights(_my_ds());
    if (ra_cs < 0 || ra_ds < 0) return -3;
    /* rights first (they may clear the granularity bit), then base and limit */
    if (__dpmi_set_descriptor_access_rights(cs_flat, ra_cs) < 0 || __dpmi_set_descriptor_access_rights(ds_flat, ra_ds) < 0) return -6;
    if (__dpmi_set_segment_base_address(cs_flat, 0) < 0 || __dpmi_set_segment_limit(cs_flat, 0xFFFFFFFFu) < 0) return -4;
    if (__dpmi_set_segment_base_address(ds_flat, 0) < 0 || __dpmi_set_segment_limit(ds_flat, 0xFFFFFFFFu) < 0) return -5;
    if (__dpmi_get_segment_limit(cs_flat) != 0xFFFFFFFFu || __dpmi_get_segment_limit(ds_flat) != 0xFFFFFFFFu) return -9;
    uint8_t *raw = malloc(stack_size + 64); if (!raw) return -7;
    stack_buf = (uint8_t *)(((uintptr_t)raw + 15) & ~(uintptr_t)15);
    stub = malloc(16); if (!stub) return -8;
    signal(SIGSEGV, flat_sig); signal(SIGILL, flat_sig);
    frame.retofs = (uint32_t)(uintptr_t)flat_thunk_back; frame.retcs = (uint16_t)_my_cs();
    uint32_t ra = flat_lin(&frame.retofs);
    stub[0] = 0xFF; stub[1] = 0xD0;                       /* call *%eax */
    stub[2] = 0xFF; stub[3] = 0x2D; memcpy(stub + 4, &ra, 4);   /* ljmp *retfar (absolute address, flat DS) */
    return 0;
}
uint32_t flat_base(void) { return (uint32_t)ds_base; }
uint32_t flat_lin(const void *p) { return (uint32_t)(ds_base + (uintptr_t)p); }

uint32_t flat_call(uint32_t func_lin, const uint32_t *args, int nargs) {
    uint32_t *top = (uint32_t *)(stack_buf + stack_size - 16);   /* slot for the frame address, above the arguments */
    top[0] = flat_lin(&frame);
    uint32_t *sp = top - nargs;
    for (int i = 0; i < nargs; i++) sp[i] = args[i];
    frame.newesp = flat_lin(sp); frame.newss = (uint16_t)ds_flat;
    frame.stubofs = flat_lin(stub); frame.stubcs = (uint16_t)cs_flat;
    frame.func = func_lin; frame.farlin = flat_lin(&frame.stubofs);
    flat_thunk(&frame);
    return frame.result;
}
