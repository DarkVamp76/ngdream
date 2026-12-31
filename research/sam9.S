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
    # address 0x00100000 words: bytes 00 00 10 00, count 1024
    mov dword ptr [tadr], 0x00100000
    mov word ptr [tcnt], 1024
    # fill the pattern buffer: w[i] = 0x1234 + i*0x09E3
    mov di, offset bufw
    mov cx, 1024
    mov ax, 0x1234
1:  stosw
    add ax, 0x09E3
    loop 1b
    # A: read before
    mov di, offset bufr
    call rd_mem
    jc timeout
    jnz bad
    mov dx, offset m_before
    call puts
    mov si, offset bufr
    call show4
    # B: write
    mov si, offset bufw
    call wr_mem
    jc timeout
    jnz bad
    mov dx, offset m_wrote
    call puts
    call drain
    # C: clear read buffer, read back
    mov di, offset bufr
    mov cx, 1024
    xor ax, ax
    cld
    rep stosw
    mov di, offset bufr
    call rd_mem
    jc timeout
    jnz bad
    mov dx, offset m_after
    call puts
    mov si, offset bufr
    call show4
    # D: compare
    mov si, offset bufw
    mov di, offset bufr
    mov cx, 1024
    cld
    repe cmpsw
    jne differ
    mov dx, offset m_same
    call puts
    jmp done
differ:
    mov dx, offset m_diff
    call puts
    mov ax, si
    sub ax, offset bufw
    shr ax, 1
    dec ax
    call phex16
    call crlf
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
show4:
    mov cx, 4
1:  lodsw
    push cx
    call phex16
    mov dl, ' '
    mov ah, 2
    int 0x21
    pop cx
    loop 1b
    call crlf
    ret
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
tadr: .space 4
tcnt: .word 0
m_title:  .ascii "SAM9407 write/read test (1024 words at word address 100000), base (hex): $"
m_uart:   .ascii "UART mode ack (expect FE): $"
m_before: .ascii "before, first 4 words: $"
m_wrote:  .ascii "WRT_MEM done (ack AC)\r\n$"
m_after:  .ascii "after,  first 4 words: $"
m_same:   .ascii "RESULT: the card returned exactly what was written (1024 words).\r\n$"
m_diff:   .ascii "RESULT: DIFFERENT, first difference at word (hex): $"
m_bad:    .ascii "RESULT: the card did not answer AC, it said: $"
m_to:     .ascii "RESULT: timeout\r\n$"
m_crlf:   .ascii "\r\n$"
bufw: .space 2048
bufr: .space 2048
