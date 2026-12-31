.intel_syntax noprefix
.code16
.text
.globl _start
_start:
    mov word ptr [base], 0x330
    mov dword ptr [rate], 37500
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
    cmp al, 'd'
    je dryarg
    cmp al, 'D'
    je dryarg
    cmp al, '0'
    jb run
    cmp al, '9'
    ja run
    xor edx, edx
decl:
    movzx eax, al
    sub eax, '0'
    imul edx, edx, 10
    add edx, eax
    lodsb
    cmp al, '0'
    jb decdone
    cmp al, '9'
    jbe decl
decdone:
    mov [rate], edx
    jmp run
dryarg:
    mov byte ptr [dry], 1

run:
    mov dx, offset m_title
    call puts
    mov ax, [base]
    call phex16
    cmp byte ptr [dry], 1
    jne 1f
    mov dx, offset m_dry
    call puts
1:  call crlf
    # pitch factor K = 3632020070 / rate
    mov eax, 3632020070
    xor edx, edx
    mov ebx, [rate]
    test ebx, ebx
    jnz 1f
    mov ebx, 37500
1:  div ebx
    mov [kpitch], eax
    # load the MOD file
    mov ax, 0x3D00
    mov dx, offset fname
    int 0x21
    jc nofile
    mov [hdl], ax
    mov bx, ax
    mov ah, 0x3F
    mov cx, 0x6000
    mov dx, offset FILEBUF
    int 0x21
    jc nofile
    mov [flen], ax
    mov bx, [hdl]
    mov ah, 0x3E
    int 0x21
    cmp word ptr [flen], 0x6000
    jae toobig
    cmp word ptr [flen], 1084
    jb nofile
    # M.K. check
    mov si, offset FILEBUF+1080
    mov ax, [si]
    cmp ax, 0x2E4D
    jne notmod
    # song length, pattern count
    mov al, [FILEBUF+950]
    mov [songlen], al
    xor ax, ax
    mov si, offset FILEBUF+952
    mov cx, 128
1:  lodsb
    cmp al, [maxord]
    jbe 2f
    mov [maxord], al
2:  loop 1b
    mov al, [maxord]
    inc al
    mov [npat], al
    # sample data start in the file
    xor ah, ah
    mov al, [npat]
    shl ax, 10
    add ax, offset FILEBUF+1084
    mov [datap], ax
    # card init (UART mode)
    cmp byte ptr [dry], 1
    je upload
    call drain
    mov al, 0x3F
    call send_ctl
    jc timeout
    call wait_te
    jc timeout
    mov dx, [base]
    in al, dx
    call drain
upload:
    mov dx, offset m_up
    call puts
    mov dword ptr [curoff], 0
    mov byte ptr [sidx], 0
sloop:
    # header of sample sidx
    xor ax, ax
    mov al, [sidx]
    mov bx, ax
    imul ax, ax, 30
    add ax, offset FILEBUF+20
    mov si, ax
    mov ax, [si+22]
    xchg al, ah
    shl ax, 1
    mov [rem], ax
    # keep the header values for the player
    shl bx, 1
    mov [slen+bx], ax
    mov ax, [si+26]
    xchg al, ah
    shl ax, 1
    mov [slps+bx], ax
    mov ax, [si+28]
    xchg al, ah
    shl ax, 1
    mov [sll+bx], ax
    xor ax, ax
    mov al, [si+25]
    shr bx, 1
    mov [svol+bx], al
    # start offset of this sample in the bank
    shl bx, 2
    mov eax, [curoff]
    mov [sstart+bx], eax
    cmp word ptr [rem], 0
    je snext
cloop:
    # n = min(rem, 4096, 0x10000 - low16(curoff))
    mov ax, [rem]
    cmp ax, 4096
    jbe 1f
    mov ax, 4096
1:  mov bx, [curoff]
    neg bx
    jz 2f
    cmp ax, bx
    jbe 2f
    mov ax, bx
2:  mov [chunk], ax
    # convert chunk bytes -> signed 16-bit words in CONV
    mov si, [datap]
    mov di, offset CONVBUF
    mov cx, ax
3:  lodsb
    mov ah, al
    xor al, al
    stosw
    loop 3b
    mov [datap], si
    # WRT_MEM to word address 0x100000 + curoff
    mov eax, [curoff]
    add eax, 0x100000
    mov [tadr], eax
    mov ax, [chunk]
    mov [tcnt], ax
    mov si, offset CONVBUF
    call wr_mem
    jc timeout
    jnz bad
    movzx eax, word ptr [chunk]
    add [curoff], eax
    mov ax, [chunk]
    sub [rem], ax
    jnz cloop
    # 16 zero words behind the sample (the one-shot tail)
    mov di, offset CONVBUF
    mov cx, 16
    xor ax, ax
    rep stosw
    mov eax, [curoff]
    add eax, 0x100000
    mov [tadr], eax
    mov word ptr [tcnt], 16
    mov si, offset CONVBUF
    call wr_mem
    jc timeout
    jnz bad
    add dword ptr [curoff], 16
snext:
    inc byte ptr [sidx]
    cmp byte ptr [sidx], 31
    jb sloop
    mov dx, offset m_upok
    call puts
    # open the four voices
    xor ax, ax
    mov [vi], al
oloop:
    mov al, [vi]
    mov [v], al
    mov al, 0x52
    call c1
    inc byte ptr [vi]
    cmp byte ptr [vi], 4
    jb oloop
    # timer: channel 0 into rate-generator mode (1 count per clock), BIOS mode restored at the end
    cmp byte ptr [dry], 1
    je 1f
    mov al, 0x34
    out 0x43, al
    xor al, al
    out 0x40, al
    out 0x40, al
1:  mov dx, offset m_play
    call puts
    mov byte ptr [speed], 6
    mov word ptr [tempo], 125
    mov byte ptr [ordi], 0
playord:
    mov byte ptr [rowi], 0
playrow:
    call do_row
    cmp byte ptr [abort], 1
    je finish
    inc byte ptr [rowi]
    cmp byte ptr [rowi], 64
    jb playrow
    inc byte ptr [ordi]
    mov al, [ordi]
    cmp al, [songlen]
    jb playord
finish:
    # release
    mov byte ptr [vi], 0
rloop:
    mov al, [vi]
    mov [v], al
    mov al, 0x55
    call c1
    mov al, 0x53
    call c1
    inc byte ptr [vi]
    cmp byte ptr [vi], 4
    jb rloop
    cmp byte ptr [dry], 1
    je 1f
    mov al, 0x36
    out 0x43, al
    xor al, al
    out 0x40, al
    out 0x40, al
1:  mov dx, offset m_done
    call puts
    jmp done
nofile:
    mov dx, offset m_nofile
    call puts
    jmp done
toobig:
    mov dx, offset m_big
    call puts
    jmp done
notmod:
    mov dx, offset m_notmod
    call puts
    jmp done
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

# ---- one pattern row: row processing at tick 0, then speed ticks of waiting
do_row:
    # pattern number of this order
    xor bx, bx
    mov bl, [ordi]
    mov al, [FILEBUF+952+bx]
    xor ah, ah
    shl ax, 10
    add ax, offset FILEBUF+1084
    xor bx, bx
    mov bl, [rowi]
    shl bx, 4
    add ax, bx
    mov [cellp], ax
    mov byte ptr [chn], 0
chloop:
    mov si, [cellp]
    xor ax, ax
    mov al, [chn]
    shl ax, 2
    add si, ax
    # sample, period, effect, param
    mov al, [si]
    and al, 0xF0
    mov ah, [si+2]
    shr ah, 4
    or al, ah
    mov [csamp], al
    mov ax, [si]
    xchg al, ah
    and ax, 0x0FFF
    mov [cper], ax
    mov al, [si+2]
    and al, 0x0F
    mov [ceff], al
    mov al, [si+3]
    mov [cpar], al
    # effects that act on the song
    cmp byte ptr [ceff], 0x0F
    jne noF
    mov al, [cpar]
    test al, al
    jz noF
    cmp al, 32
    jae tmp1
    mov [speed], al
    jmp noF
tmp1:
    xor ah, ah
    mov [tempo], ax
noF:
    # trigger the note
    cmp word ptr [cper], 0
    je notrig
    call trigger
    jmp afterC
notrig:
    cmp byte ptr [ceff], 0x0C
    jne afterC
    call setvol_only
afterC:
    inc byte ptr [chn]
    cmp byte ptr [chn], 4
    jb chloop
    # wait speed ticks (the keyboard is checked every tick)
    xor ax, ax
    mov al, [speed]
    mov [tickn], al
tkloop:
    call tick_wait
    mov ah, 1
    int 0x16
    jz 1f
    mov ah, 0
    int 0x16
    cmp al, 27
    jne 1f
    mov byte ptr [abort], 1
    ret
1:  dec byte ptr [tickn]
    jnz tkloop
    ret

# wait one tick: 1193182 * 2.5 / tempo PIT counts
tick_wait:
    cmp byte ptr [dry], 1
    je 9f
    mov eax, 2982955
    xor edx, edx
    movzx ebx, word ptr [tempo]
    div ebx
    mov [wcnt], eax
    mov dword ptr [wel], 0
    call pit_read
    mov [wprev], ax
1:  call pit_read
    mov bx, [wprev]
    sub bx, ax
    movzx ebx, bx
    add [wel], ebx
    mov [wprev], ax
    mov eax, [wel]
    cmp eax, [wcnt]
    jb 1b
9:  ret
pit_read:
    xor al, al
    out 0x43, al
    in al, 0x40
    mov ah, al
    in al, 0x40
    xchg al, ah
    ret

# trigger channel [chn] with sample [csamp] (or the last one) at period [cper]
trigger:
    xor bx, bx
    mov bl, [chn]
    mov al, [csamp]
    test al, al
    jnz 1f
    mov al, [lastsamp+bx]
    test al, al
    jz 9f
1:  mov [lastsamp+bx], al
    dec al
    mov [cur], al
    # volume
    xor bx, bx
    mov bl, [cur]
    mov al, [svol+bx]
    mov ah, [ceff]
    cmp ah, 0x0C
    jne 2f
    mov al, [cpar]
2:  cmp al, 64
    jbe 3f
    mov al, 64
3:  mov [cvol], al
    # pitch = K / period
    mov eax, [kpitch]
    movzx ebx, word ptr [cper]
    xor edx, edx
    div ebx
    cmp eax, 0xFFFF
    jbe 4f
    mov eax, 0xFFFF
4:  mov [pitchv], ax
    cmp byte ptr [dry], 1
    jne 5f
    call log_note
5:  mov al, [chn]
    mov [v], al
    mov al, 0x55
    call c1
    # VOI_MEM
    mov al, 0x5B
    call c1
    xor bx, bx
    mov bl, [cur]
    mov si, bx
    shl si, 1
    shl bx, 2
    mov eax, [sstart+bx]
    mov [o_start], eax
    # loop or one-shot tail
    mov dx, [sll+si]
    cmp dx, 4
    jbe oneshot
    movzx edx, word ptr [slps+si]
    add eax, edx
    mov [o_loop], eax
    movzx edx, word ptr [sll+si]
    add eax, edx
    mov [o_end], eax
    jmp sendmem
oneshot:
    movzx edx, word ptr [slen+si]
    add eax, edx
    mov [o_loop], eax
    add eax, 8
    mov [o_end], eax
sendmem:
    xor al, al
    call send_dat
    mov al, 0x04
    call send_dat
    mov si, offset o_start
    call send3
    mov al, 0x04
    call send_dat
    mov si, offset o_loop
    call send3
    mov al, 0x04
    call send_dat
    mov si, offset o_end
    call send3
    # VOI_VOL: volume*4 - 1
    mov al, 0x56
    call c1
    mov al, [cvol]
    xor ah, ah
    shl ax, 2
    jz 6f
    dec ax
6:  call send_dat
    # VOI_MAIN with Amiga panning (channels 0 and 3 left, 1 and 2 right, softened)
    mov al, 0x57
    call c1
    xor bx, bx
    mov bl, [chn]
    mov al, [rpan+bx]
    call send_dat
    xor bx, bx
    mov bl, [chn]
    mov al, [lpan+bx]
    call send_dat
    mov al, 0x59
    call c1
    xor al, al
    call send_dat
    xor al, al
    call send_dat
    mov al, 0x58
    call c1
    mov al, [pitchv]
    call send_dat
    mov al, [pitchv+1]
    call send_dat
    mov al, 0x54
    call c1
9:  ret

# Cxx without a new note: change the volume of the playing voice
setvol_only:
    mov al, [cpar]
    cmp al, 64
    jbe 1f
    mov al, 64
1:  mov [cvol], al
    mov al, [chn]
    mov [v], al
    mov al, 0x56
    call c1
    mov al, [cvol]
    xor ah, ah
    shl ax, 2
    jz 2f
    dec ax
2:  call send_dat
    ret

# send the 3 offset bytes at SI (little endian, 18 bits)
send3:
    mov al, [si]
    call send_dat
    mov al, [si+1]
    call send_dat
    mov al, [si+2]
    and al, 3
    call send_dat
    ret

c1:
    call send_ctl
    jc timeout
    mov al, [v]
    call send_dat
    jc timeout
    ret

log_note:
    mov al, [ordi]
    call phex8
    mov dl, ':'
    mov ah, 2
    int 0x21
    mov al, [rowi]
    call phex8
    mov dx, offset m_lch
    call puts
    mov al, [chn]
    call phex8
    mov dx, offset m_lsm
    call puts
    mov al, [cur]
    inc al
    call phex8
    mov dx, offset m_lper
    call puts
    mov ax, [cper]
    call phex16
    mov dx, offset m_lpit
    call puts
    mov ax, [pitchv]
    call phex16
    mov dx, offset m_lvol
    call puts
    mov al, [cvol]
    call phex8
    call crlf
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
    cmp byte ptr [dry], 1
    jne 1f
    xor ax, ax
    ret
1:  push si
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
    cmp byte ptr [dry], 1
    jne 9f
    clc
    ret
9:  push ax
    call wait_rf
    pop ax
    jc 1f
    mov dx, [base]
    inc dx
    out dx, al
    clc
1:  ret
send_dat:
    cmp byte ptr [dry], 1
    jne 9f
    clc
    ret
9:  push ax
    call wait_rf
    pop ax
    jc 1f
    mov dx, [base]
    out dx, al
    clc
1:  ret

FILEBUF = 0x2000
CONVBUF = 0x9000
base: .word 0x330
dry:  .byte 0
abort: .byte 0
rate: .long 37500
kpitch: .long 0
hdl:  .word 0
flen: .word 0
songlen: .byte 0
maxord: .byte 0
npat: .byte 0
datap: .word 0
curoff: .long 0
sidx: .byte 0
rem: .word 0
chunk: .word 0
tadr: .space 4
tcnt: .word 0
ack: .byte 0
v: .byte 0
vi: .byte 0
speed: .byte 6
tempo: .word 125
ordi: .byte 0
rowi: .byte 0
tickn: .byte 0
cellp: .word 0
chn: .byte 0
csamp: .byte 0
cper: .word 0
ceff: .byte 0
cpar: .byte 0
cur: .byte 0
cvol: .byte 0
pitchv: .word 0
o_start: .long 0
o_loop: .long 0
o_end: .long 0
wcnt: .long 0
wel: .long 0
wprev: .word 0
lastsamp: .space 4
rpan: .byte 0x50,0xFF,0xFF,0x50
lpan: .byte 0xFF,0x50,0x50,0xFF
slen: .space 64
slps: .space 64
sll:  .space 64
svol: .space 32
sstart: .space 128
fname: .ascii "FAINTER.MOD"
       .byte 0
m_title: .ascii "SAM9407 mini MOD player, base (hex): $"
m_dry:   .ascii "  (dry run, the card is not touched)$"
m_up:    .ascii "uploading samples...\r\n$"
m_upok:  .ascii "samples are in the card memory\r\n$"
m_play:  .ascii "playing, ESC stops\r\n$"
m_done:  .ascii "done.\r\n$"
m_nofile: .ascii "RESULT: file FAINTER.MOD not found or not readable\r\n$"
m_big:   .ascii "RESULT: the MOD file is too large for this test\r\n$"
m_notmod: .ascii "RESULT: not a 4-channel M.K. module\r\n$"
m_bad:   .ascii "RESULT: the card did not answer AC\r\n$"
m_to:    .ascii "RESULT: timeout\r\n$"
m_lch:   .ascii " ch $"
m_lsm:   .ascii " smp $"
m_lper:  .ascii " per $"
m_lpit:  .ascii " pitch $"
m_lvol:  .ascii " vol $"
m_crlf:  .ascii "\r\n$"
