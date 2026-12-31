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

run:
    mov dx, offset m_title
    call puts
    mov ax, [base]
    call phex16
    call crlf
    call drain
    mov al, 0x3F
    call send_ctl
    jc timeout
    call wait_te
    jc timeout
    mov dx, [base]
    in al, dx
    mov [ack], al
    mov dx, offset m_uart
    call puts
    mov al, [ack]
    call phex8
    call crlf
    call drain
    # GET_VOI
    mov al, 0x51
    call send_ctl
    jc timeout
    xor al, al
    call send_dat
    jc timeout
    call wait_te
    jc timeout
    mov dx, [base]
    in al, dx
    mov [ack], al
    mov dx, offset m_voi
    call puts
    mov al, [ack]
    call phex8
    call crlf
    call drain
    # write the sine wave: 136 words at word address 0x100000 (bank 4, offset 0)
    mov dword ptr [tadr], 0x00100000
    mov word ptr [tcnt], 136
    mov si, offset wavetab
    call wr_mem
    jc timeout
    jnz bad
    mov dx, offset m_wave
    call puts
    call drain
    mov dx, offset m_cmds
    call puts
    mov si, offset c_open
    call run_cmd
    mov si, offset c_mem
    call run_cmd
    mov si, offset c_vol
    call run_cmd
    mov si, offset c_main
    call run_cmd
    mov si, offset c_aux
    call run_cmd
    mov si, offset c_pitch
    call run_cmd
    mov si, offset c_start
    call run_cmd
    mov dx, offset m_play
    call puts
    # about 3 seconds (55 BIOS ticks)
    mov ah, 0
    int 0x1A
    mov bx, dx
    add bx, 55
1:  mov ah, 0
    int 0x1A
    cmp dx, bx
    jb 1b
    mov si, offset c_stop
    call run_cmd
    mov si, offset c_close
    call run_cmd
    mov dx, offset m_ok
    call puts
    jmp done
bad:
    mov dx, offset m_bad
    call puts
    mov al, [ack]
    call phex8
    call crlf
    jmp done
timeout:
    mov dx, offset m_to
    call puts
done:
    mov ax, 0x4C00
    int 0x21

# run one command: SI -> len, control, data bytes
run_cmd:
    lodsb
    xor ah, ah
    mov bp, ax
    lodsb
    mov [ctl], al
    mov dx, offset m_cmd
    call puts
    mov al, [ctl]
    call phex8
    mov al, [ctl]
    call send_ctl
    jc rc_to
rcl:
    test bp, bp
    jz rcd
    lodsb
    call send_dat
    jc rc_to
    dec bp
    jmp rcl
rcd:
    # short poll for an answer byte
    mov cx, 3000
    mov dx, [base]
    inc dx
1:  in al, dx
    test al, 0x80
    jz 2f
    loop 1b
    mov dx, offset m_none
    call puts
    ret
2:  mov dx, [base]
    in al, dx
    mov [ack], al
    mov dx, offset m_a
    call puts
    mov al, [ack]
    call phex8
    call crlf
    ret
rc_to:
    mov dx, offset m_to
    call puts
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
ack:  .byte 0
ctl:  .byte 0
tadr: .space 4
tcnt: .word 0
m_title: .ascii "SAM9407 tone test, base (hex): $"
m_uart:  .ascii "UART mode ack (expect FE): $"
m_voi:   .ascii "GET_VOI voice count (hex): $"
m_wave:  .ascii "sine wave written (136 words, bank 4)\r\n$"
m_cmds:  .ascii "voice commands:\r\n$"
m_cmd:   .ascii "  ctl $"
m_none:  .ascii "  no answer\r\n$"
m_a:     .ascii "  answer $"
m_play:  .ascii "playing about 3 seconds...\r\n$"
m_ok:    .ascii "done.\r\n$"
m_bad:   .ascii "RESULT: the card did not answer AC, it said: $"
m_to:    .ascii "  timeout\r\n$"
m_crlf:  .ascii "\r\n$"
c_open: .byte 1, 82, 0
c_mem: .byte 14, 91, 0, 0, 4, 0, 0, 0, 4, 0, 0, 0, 4, 128, 0, 0
c_vol: .byte 2, 86, 0, 96
c_main: .byte 3, 87, 0, 144, 144
c_aux: .byte 3, 89, 0, 0, 0
c_pitch: .byte 3, 88, 0, 0, 4
c_start: .byte 1, 84, 0
c_stop: .byte 1, 85, 0
c_close: .byte 1, 83, 0
wavetab: .word 0, 589, 1176, 1761, 2341, 2916, 3483, 4043, 4592, 5131, 5657, 6169, 6667, 7148, 7613, 8059, 8485, 8891, 9276, 9638, 9978, 10293, 10583, 10848, 11087, 11299, 11483, 11640, 11769, 11870, 11942, 11986, 12000, 11986, 11942, 11870, 11769, 11640, 11483, 11299, 11087, 10848, 10583, 10293, 9978, 9638, 9276, 8891, 8485, 8059, 7613, 7148, 6667, 6169, 5657, 5131, 4592, 4043, 3483, 2916, 2341, 1761, 1176, 589, 0, -589, -1176, -1761, -2341, -2916, -3483, -4043, -4592, -5131, -5657, -6169, -6667, -7148, -7613, -8059, -8485, -8891, -9276, -9638, -9978, -10293, -10583, -10848, -11087, -11299, -11483, -11640, -11769, -11870, -11942, -11986, -12000, -11986, -11942, -11870, -11769, -11640, -11483, -11299, -11087, -10848, -10583, -10293, -9978, -9638, -9276, -8891, -8485, -8059, -7613, -7148, -6667, -6169, -5657, -5131, -4592, -4043, -3483, -2916, -2341, -1761, -1176, -589, 0, 589, 1176, 1761, 2341, 2916, 3483, 4043
