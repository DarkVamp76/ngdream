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
    # drain, UART mode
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
    # GET_MMT: print every answer byte with its status
    mov al, 3
    call send_ctl
    jc timeout
    xor al, al
    call send_dat
    jc timeout
    call wait_te
    mov dx, offset m_gm
    call puts
    xor bx, bx
    mov [cnt], bl
1:  mov dx, [base]
    inc dx
    in al, dx
    mov [st1], al
    test al, 0x80
    jnz 3f
    mov dx, [base]
    in al, dx
    mov bx, offset ans
    mov cl, [cnt]
    xor ch, ch
    add bx, cx
    mov [bx], al
    mov [ack], al
    mov dx, offset m_b
    call puts
    mov al, [st1]
    call phex8
    mov dx, offset m_pd
    call puts
    mov al, [ack]
    call phex8
    call crlf
    inc byte ptr [cnt]
    cmp byte ptr [cnt], 8
    jb 1b
3:
    # try 1: address 0, 1 word
    mov dword ptr [tadr], 0
    mov word ptr [tcnt], 1
    mov dx, offset m_t1
    call puts
    call try_rd
    # try 2: answer bytes 0..3, 1 word
    mov eax, [ans]
    mov [tadr], eax
    mov word ptr [tcnt], 1
    mov dx, offset m_t2
    call puts
    call try_rd
    # try 3: answer bytes 1..4, 1 word
    mov eax, [ans+1]
    mov [tadr], eax
    mov word ptr [tcnt], 1
    mov dx, offset m_t3
    call puts
    call try_rd
    jmp done
timeout:
    mov dx, offset m_to
    call puts
done:
    mov ax, 0x4C00
    int 0x21

# RD_MEM of [tcnt] words (1..4) from [tadr]
try_rd:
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
    mov dx, offset m_ack
    call puts
    mov al, [st1]
    call phex8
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
st1:  .byte 0
cnt:  .byte 0
ans:  .space 8
tadr: .space 4
tcnt: .word 0
m_title: .ascii "SAM9407 RD_MEM diagnosis, base port (hex): $"
m_uart:  .ascii "UART mode ack (expect FE): $"
m_gm:    .ascii "GET_MMT answer bytes:\r\n$"
m_b:     .ascii "  byte st=$"
m_pd:    .ascii " d=$"
m_t1:    .ascii "try 1: address 0, 1 word\r\n$"
m_t2:    .ascii "try 2: address = answer bytes 0-3, 1 word\r\n$"
m_t3:    .ascii "try 3: address = answer bytes 1-4, 1 word\r\n$"
m_ack:   .ascii "  RD_MEM ack st=$"
m_got:   .ascii "  word read = $"
m_to:    .ascii "  timeout\r\n$"
m_crlf:  .ascii "\r\n$"
buf: .space 16
