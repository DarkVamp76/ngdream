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
    # drain stale data, then UART mode (3F)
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
2:  mov al, 0x3F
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
    # GET_MMT (03h, data 0) -> 4 bytes
    mov al, 3
    call send_ctl
    jc timeout
    xor al, al
    call send_dat
    jc timeout
    mov si, offset mmt
    mov bp, 4
3:  call get_dat
    jc timeout
    mov [si], al
    inc si
    dec bp
    jnz 3b
    mov dx, offset m_mmt
    call puts
    mov al, [mmt+3]
    call phex8
    mov al, [mmt+2]
    call phex8
    mov al, [mmt+1]
    call phex8
    mov al, [mmt+0]
    call phex8
    call crlf
    call drain
    mov si, offset cntl
nextc:
    mov ax, [si]
    test ax, ax
    jz ptable
    mov [tcnt], ax
    mov eax, [mmt]
    mov [tadr], eax
    push si
    call try_rd
    pop si
    cmp byte ptr [okflag], 1
    jne done
    add si, 2
    jmp nextc
ptable:
    # print the memory block table
    mov dx, offset m_head
    call puts
    xor bp, bp
    mov si, offset buf
ploop:
    mov ax, bp
    call phex8
    mov dl, ':'
    mov ah, 2
    int 0x21
    mov dl, ' '
    mov ah, 2
    int 0x21
    mov ax, [si]
    call phex16
    mov dl, ' '
    mov ah, 2
    int 0x21
    mov al, [si]
    and al, 0x7F
    mov bx, offset names
5:  cmp byte ptr [bx], 0xFF
    je 6f
    cmp al, [bx]
    je 7f
    add bx, 3
    jmp 5b
6:  mov dx, offset n_unk
    jmp 8f
7:  mov dx, [bx+1]
8:  call puts
    mov dx, offset m_start
    call puts
    mov ax, [si+4]
    call phex16
    mov ax, [si+2]
    call phex16
    call crlf
    cmp word ptr [si], 0xFFFF
    je done
    add si, 6
    inc bp
    cmp bp, 64
    jb ploop
    jmp done
timeout:
    mov dx, offset m_to
    call puts
done:
    mov ax, 0x4C00
    int 0x21

# RD_MEM of [tcnt] words (1..4) from [tadr]
try_rd:
    mov byte ptr [okflag], 0
    mov al, 2
    call send_ctl
    jc tr_to
    mov si, offset tadr
    mov bp, 4
1:  mov al, [si]
    call send_dat
    jc tr_to
    inc si
    dec bp
    jnz 1b
    mov al, [tcnt]
    call send_dat
    jc tr_to
    mov al, [tcnt+1]
    call send_dat
    jc tr_to
    call wait_te
    jc tr_to
    mov dx, [base]
    inc dx
    in al, dx
    mov [st1], al
    mov dx, [base]
    in al, dx
    mov [ack], al
    mov dx, offset m_cnt
    call puts
    mov ax, [tcnt]
    call phex16
    mov dx, offset m_pd
    call puts
    mov al, [ack]
    call phex8
    call crlf
    cmp byte ptr [ack], 0xAC
    jne tr_end
    mov dx, [base]
    add dx, 2
    mov cx, [tcnt]
    mov di, offset buf
    cld
    rep insw
    mov byte ptr [okflag], 1
    mov dx, offset m_got
    call puts
    mov ax, [buf]
    call phex16
    call crlf
tr_end:
    call drain
    ret
tr_to:
    mov dx, offset m_to
    call puts
    ret

# read and drop whatever the card has pending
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
get_dat:
    call wait_te
    jc 1f
    mov dx, [base]
    in al, dx
    clc
1:  ret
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


base: .word 0x330
ack:  .byte 0
mmt:  .space 4
m_title: .ascii "SAM9407 memory map test, base port (hex): $"
m_uart:  .ascii "UART mode ack (expect FE): $"
m_mmt:   .ascii "GET_MMT: table address (hex) = $"
m_ack:   .ascii "RD_MEM ack (expect AC): $"
m_head:  .ascii "Memory blocks: n: type name start(hex)\r\n$"
m_start: .ascii " start=$"
m_to:    .ascii "RESULT: timeout - no answer (the card may be busy)\r\n$"
n_unk:   .ascii "other$"
n00: .ascii "memory-size$"
n01: .ascii "free$"
n02: .ascii "system-reserved$"
n03: .ascii "MMT$"
n04: .ascii "MIDI-map$"
n05: .ascii "MIDI-map-ext$"
n06: .ascii "control-table$"
n10: .ascii "MIDI-sound-param$"
n11: .ascii "MIDI-sound-PCM$"
n20: .ascii "streaming-buffer$"
n30: .ascii "static-wave-buffer$"
n7f: .ascii "END$"
names:
    .byte 0x00
    .word n00
    .byte 0x01
    .word n01
    .byte 0x02
    .word n02
    .byte 0x03
    .word n03
    .byte 0x04
    .word n04
    .byte 0x05
    .word n05
    .byte 0x06
    .word n06
    .byte 0x10
    .word n10
    .byte 0x11
    .word n11
    .byte 0x20
    .word n20
    .byte 0x30
    .word n30
    .byte 0x7F
    .word n7f
    .byte 0xFF
m_crlf: .ascii "\r\n$"
okflag: .byte 0
st1: .byte 0
m_pd: .ascii " d=$"
tadr: .space 4
tcnt: .word 0
cntl: .word 2, 4, 8, 16, 64, 232, 0
m_cnt: .ascii "RD_MEM count (hex words)=$"
m_got: .ascii "  first word read = $"
buf: .space 480
