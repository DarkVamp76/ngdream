.intel_syntax noprefix
.code16
.text
.globl _start
_start:
    mov word ptr [base], 0x330
    mov si, 0x81
skip:
    lodsb
    cmp al, ' '
    je skip
    cmp al, 13
    je run
    xor bx, bx
hexloop:
    cmp al, 13
    je have
    cmp al, ' '
    je have
    cmp al, '9'
    jbe 1f
    or al, 0x20
    sub al, 'a'-10
    jmp 2f
1:  sub al, '0'
2:  xor ah, ah
    shl bx, 4
    or bx, ax
    lodsb
    jmp hexloop
have:
    mov [base], bx
sk2:
    lodsb
    cmp al, ' '
    je sk2
    cmp al, 'x'
    je xarg
    cmp al, 'X'
    jne run
xarg:
    mov byte ptr [effoff], 1

run:
    mov dx, offset m_title
    call puts
    mov ax, [base]
    call phex16
    call crlf
    call drain
    call uart
    jc timeout
    mov dword ptr [tadr], 0x00100000
    mov word ptr [tcnt], 136
    mov si, offset wavetab
    call wr_mem
    jc timeout
    jnz bad
    call drain
    mov dx, offset m_base
    call puts
    call tone
    mov si, offset cfgtab2
cl2:
    mov al, [si]
    test al, al
    jz cdone
    mov [ccmd], al
    mov al, [si+1]
    mov [cdat], al
    mov dx, [si+2]
    add si, 4
    push si
    call puts
    mov al, [ccmd]
    call send_ctl
    jc timeout
    mov al, [cdat]
    call send_dat
    jc timeout
    call wait_te
    mov dx, [base]
    in al, dx
    call drain
    call uart
    jc timeout
    call tone
    pop si
    jmp cl2
cdone:
    mov dx, offset m_ok
    call puts
    jmp done
# 2 seconds of sine on voice 0, then release
tone:
    mov byte ptr [v], 0
    call vstart
    mov cx, 36
    call wait_ticks
    mov al, 0x55
    call c1
    mov al, 0x53
    call c1
    mov cx, 9
    call wait_ticks
    ret
bad:
    mov dx, offset m_bad
    call puts
    jmp done
timeout:
    mov dx, offset m_to
    call puts
done:
    mov ax, 0x4C00
    int 0x21

# switch to UART mode (3F, ack FE)
uart:
    mov al, 0x3F
    call send_ctl
    jc 9f
    call wait_te
    jc 9f
    mov dx, [base]
    in al, dx
    call drain
    clc
9:  ret

# GET_VOI: print the answer
get_voi:
    mov al, 0x51
    call send_ctl
    jc 9f
    xor al, al
    call send_dat
    jc 9f
    call wait_te
    jc 9f
    mov dx, [base]
    in al, dx
    mov [ack], al
    call phex8
    mov al, [ack]
    call crlf
    call drain
    clc
9:  ret

# GET_POS of voice [v] into 4 bytes at SI
get_pos:
    mov al, 0x5C
    call send_ctl
    jc gp_to
    mov al, [v]
    call send_dat
    jc gp_to
    mov bp, 4
1:  call wait_te
    jc gp_to
    mov dx, [base]
    in al, dx
    mov [si], al
    inc si
    dec bp
    jnz 1b
    ret
gp_to:
    call drain
    ret

# print AL as decimal 0..99
pdec:
    xor ah, ah
    aam
    mov bx, ax
    mov dl, bh
    cmp dl, 0
    jne 1f
    mov dl, ' '
    jmp 2f
1:  add dl, '0'
2:  mov ah, 2
    int 0x21
    mov dl, bl
    add dl, '0'
    mov ah, 2
    int 0x21
    ret

wait_ticks:
    push ax
    push bx
    push cx
    push dx
    mov ah, 0
    int 0x1A
    mov bx, dx
    add bx, cx
1:  mov ah, 0
    int 0x1A
    cmp dx, bx
    jb 1b
    pop dx
    pop cx
    pop bx
    pop ax
    ret

c1:
    call send_ctl
    jc timeout
    mov al, [v]
    call send_dat
    jc timeout
    ret

# open voice [v] with the sine at pitch 0x400 + 0x30*v, low volume, and start it
vstart:
    push si
    mov al, 0x52
    call c1
    mov al, 0x5B
    call c1
    mov si, offset memtpl
    mov di, 13
1:  lodsb
    call send_dat
    jc timeout
    dec di
    jnz 1b
    mov al, 0x56
    call c1
    mov al, 0x18
    call send_dat
    mov al, 0x57
    call c1
    mov al, 0x80
    call send_dat
    mov al, 0x80
    call send_dat
    mov al, 0x59
    call c1
    xor al, al
    call send_dat
    xor al, al
    call send_dat
    mov al, 0x58
    call c1
    xor ax, ax
    mov al, [v]
    mov bx, 0x30
    mul bx
    add ax, 0x400
    mov [pitv], ax
    mov al, [pitv]
    call send_dat
    mov al, [pitv+1]
    call send_dat
    mov al, 0x54
    call c1
    pop si
    ret
# poll status: RF (bit 6) = 0 -> ready to accept
wait_rf:
    mov dx, [base]
    inc dx
    mov bx, 16
1:  xor cx, cx
2:  in al, dx
    test al, 0x40
    jz 3f
    loop 2b
    dec bx
    jnz 1b
    stc
    ret
3:  clc
    ret
# poll status: TE (bit 7) = 0 -> data pending
wait_te:
    mov dx, [base]
    inc dx
    mov bx, 16
1:  xor cx, cx
2:  in al, dx
    test al, 0x80
    jz 3f
    loop 2b
    dec bx
    jnz 1b
    stc
    ret
3:  clc
    ret
puts:
    mov ah, 9
    int 0x21
    ret
crlf:
    mov dx, offset m_crlf
    jmp puts
phex16:
    push ax
    mov al, ah
    call phex8
    pop ax
phex8:
    push ax
    shr al, 4
    call nib
    pop ax
    and al, 15
nib:
    add al, '0'
    cmp al, '9'
    jbe 1f
    add al, 7
1:  mov dl, al
    mov ah, 2
    int 0x21
    ret

# header of a memory transfer: AL = control (1 write, 2 read); address [tadr], count [tcnt]
# returns CF=1 on timeout; ZF=1 if the card answered AC
mem_hdr:
    call send_ctl
    jc 9f
    mov si, offset tadr
    mov bp, 4
1:  mov al, [si]
    call send_dat
    jc 9f
    inc si
    dec bp
    jnz 1b
    mov al, [tcnt]
    call send_dat
    jc 9f
    mov al, [tcnt+1]
    call send_dat
    jc 9f
    call wait_te
    jc 9f
    mov dx, [base]
    in al, dx
    mov [ack], al
    cmp al, 0xAC
    clc
9:  ret
# read [tcnt] words to ES:DI
rd_mem:
    mov al, 2
    call mem_hdr
    jc 9f
    jnz 8f
    mov dx, [base]
    add dx, 2
    mov cx, [tcnt]
    cld
    rep insw
    xor ax, ax
    clc
    ret
8:  clc
9:  ret
# write [tcnt] words from DS:SI
wr_mem:
    push si
    mov al, 1
    call mem_hdr
    pop si
    jc 9f
    jnz 8f
    mov dx, [base]
    add dx, 2
    mov cx, [tcnt]
    cld
    rep outsw
    xor ax, ax
    clc
    ret
8:  clc
9:  ret
drain:
    mov bp, 16
1:  mov dx, [base]
    inc dx
    in al, dx
    test al, 0x80
    jnz 2f
    mov dx, [base]
    in al, dx
    dec bp
    jnz 1b
2:  ret
send_ctl:
    push ax
    call wait_rf
    pop ax
    jc 1f
    mov dx, [base]
    inc dx
    out dx, al
    clc
1:  ret
send_dat:
    push ax
    call wait_rf
    pop ax
    jc 1f
    mov dx, [base]
    out dx, al
    clc
1:  ret

base: .word 0x330
effoff: .byte 0
ack: .byte 0
v: .byte 0
n: .byte 0
k: .byte 0
adv: .byte 0
ccmd: .byte 0
cdat: .byte 0
pitv: .word 0
tadr: .space 4
tcnt: .word 0
memtpl: .byte 0,4,0,0,0,4,0,0,0,4,128,0,0
cfgtab2: .byte 0x6C,0
    .word l1
    .byte 0x07,0xFF
    .word l2
    .byte 0x61,0
    .word l3
    .byte 0x60,0
    .word l4
    .byte 0x63,0
    .word l5
    .byte 0x6C,0x7F
    .word l6
    .byte 0
m_base: .ascii "baseline tone (nothing changed)...\r\n$"
l1: .ascii "reverb OFF (this is where it went silent), tone...\r\n$"
l2: .ascii "MASTER_VOL = FF, tone...\r\n$"
l3: .ascii "MOD_ASS = 0, tone...\r\n$"
l4: .ascii "WAVE_ASS = 0, tone...\r\n$"
l5: .ascii "WAVE_POST = 0 (no equalizer/surround on wave), tone...\r\n$"
l6: .ascii "reverb ON again, tone...\r\n$"

pos1: .space 160
pos2: .space 160
m_title: .ascii "SAM9407 voice count test, base (hex): $"
m_v1:    .ascii "GET_VOI (hex): $"
m_cfg:   .ascii "effects off: reverb, chorus, equalizer, surround, audio in, echo\r\n$"
m_v2:    .ascii "GET_VOI after effects off (hex): $"
m_stair: .ascii "voices started / still advancing:\r\n$"
m_adv:   .ascii " started, advancing: $"
m_ok:    .ascii "done.\r\n$"
m_bad:   .ascii "RESULT: the card did not answer AC\r\n$"
m_to:    .ascii "RESULT: timeout\r\n$"
m_crlf:  .ascii "\r\n$"
wavetab: .word 0, 589, 1176, 1761, 2341, 2916, 3483, 4043, 4592, 5131, 5657, 6169, 6667, 7148, 7613, 8059, 8485, 8891, 9276, 9638, 9978, 10293, 10583, 10848, 11087, 11299, 11483, 11640, 11769, 11870, 11942, 11986, 12000, 11986, 11942, 11870, 11769, 11640, 11483, 11299, 11087, 10848, 10583, 10293, 9978, 9638, 9276, 8891, 8485, 8059, 7613, 7148, 6667, 6169, 5657, 5131, 4592, 4043, 3483, 2916, 2341, 1761, 1176, 589, 0, -589, -1176, -1761, -2341, -2916, -3483, -4043, -4592, -5131, -5657, -6169, -6667, -7148, -7613, -8059, -8485, -8891, -9276, -9638, -9978, -10293, -10583, -10848, -11087, -11299, -11483, -11640, -11769, -11870, -11942, -11986, -12000, -11986, -11942, -11870, -11769, -11640, -11483, -11299, -11087, -10848, -10583, -10293, -9978, -9638, -9276, -8891, -8485, -8059, -7613, -7148, -6667, -6169, -5657, -5131, -4592, -4043, -3483, -2916, -2341, -1761, -1176, -589, 0, 589, 1176, 1761, 2341, 2916, 3483, 4043
