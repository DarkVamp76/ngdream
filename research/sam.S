# SAM9407 first contact test (DOS .COM, 16 bit). Only reads/asks: status, UART mode (3Fh), GEN_INT (48h).
# usage: SAM [hexbase]   default base 330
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

    # 1: status register
    mov dx, offset m_stat
    call puts
    mov dx, [base]
    inc dx
    in al, dx
    mov [st0], al
    call phex8
    cmp byte ptr [st0], 0xFF
    jne 3f
    mov dx, offset m_ff
    call puts
3:  call crlf

    # 2: UART mode
    mov dx, offset m_uart
    call puts
    call wait_rf
    jc timeout
    mov dx, [base]
    inc dx
    mov al, 0x3F
    out dx, al
    call wait_te
    jc timeout
    call show_reply

    # 3: GEN_INT
    mov dx, offset m_gen
    call puts
    call wait_rf
    jc timeout
    mov dx, [base]
    inc dx
    mov al, 0x48
    out dx, al
    call wait_rf
    jc timeout
    mov dx, [base]
    xor al, al
    out dx, al
    call wait_te
    jc timeout
    call show_reply
    cmp byte ptr [rep], 0x88
    jne nocard
    mov dx, offset m_yes
    call puts
    jmp done
nocard:
    mov dx, offset m_no
    call puts
    jmp done
timeout:
    mov dx, offset m_to
    call puts
done:
    mov ax, 0x4C00
    int 0x21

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
# print "status=xx data=xx"
show_reply:
    mov dx, [base]
    inc dx
    in al, dx
    mov [st1], al
    mov dx, [base]
    in al, dx
    mov [rep], al
    mov dx, offset m_r1
    call puts
    mov al, [st1]
    call phex8
    mov dx, offset m_r2
    call puts
    mov al, [rep]
    call phex8
    call crlf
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
st0:  .byte 0
st1:  .byte 0
rep:  .byte 0
m_title: .ascii "SAM9407 test, base port (hex): $"
m_stat:  .ascii "1) status at base+1: $"
m_ff:    .ascii "  (FF = nothing answers at this port)$"
m_uart:  .ascii "2) control 3F (UART mode), expect FE: $"
m_gen:   .ascii "3) control 48 (GEN_INT), expect 88:    $"
m_r1:    .ascii "status=$"
m_r2:    .ascii " data=$"
m_yes:   .ascii "RESULT: the SAM9407 answers.\r\n$"
m_no:    .ascii "RESULT: no 88 - the card did not answer GEN_INT.\r\n$"
m_to:    .ascii "RESULT: timeout - nothing at this port (or it hangs).\r\n$"
m_crlf:  .ascii "\r\n$"
