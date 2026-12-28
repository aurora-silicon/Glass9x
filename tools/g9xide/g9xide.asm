; AuroraCsm DOS read-only IDE test. Run before Windows, on a 504 MiB
; disposable image with one FAT16 partition at LBA 63. No write commands.
; Check BIOS -> LBA28 -> CHS and geometry separately so a bad IDENTIFY
; response cannot hide a data mismatch. Never print disk contents.
bits 16
cpu 386
org 100h

    cld
    mov ax, 0xc000
    mov es, ax
    cmp dword [es:0x1a], 'Auro'
    jne wrong
    cmp dword [es:0x1e], 'ra C'
    jne wrong
    cmp dword [es:0x22], 'SM V'
    jne wrong
    push ds
    pop es
    mov ax, 0x0201
    mov bx, bios
    mov cx, 1                ; cylinder 0, sector 1
    mov dx, 0x0180           ; head 1, first hard disk
    int 0x13
    jc wrong
    cmp word [bios+510], 0xaa55
    jne wrong
    cmp dword [bios+28], 63
    jne wrong
    cmp dword [bios+32], 1024*16*63-63
    jne wrong

    mov al, 0xa0
    mov ah, 0xec             ; IDENTIFY DEVICE
    xor bl, bl
    call read
    jc io_error
    cmp dword [ata+60*2], 1024*16*63
    jne wrong
    cmp word [ata+2], 1024
    jne bad_id
    cmp word [ata+6], 16
    jne bad_id
    cmp word [ata+12], 63
    jne bad_id
    cmp word [ata+54*2], 1024
    jne bad_id
    cmp word [ata+55*2], 16
    jne bad_id
    cmp word [ata+56*2], 63
    jne bad_id
    cmp dword [ata+57*2], 1024*16*63
    jne bad_id
    mov dx, id_ok
    jmp short report
bad_id:
    mov byte [failed], 1
    mov dx, id_bad
report:
    call print
    mov ax, 0x20e0           ; READ SECTORS, LBA 63
    mov bl, 63
    call read
    jc io_error
    call compare
    jne lba_error
    mov dx, lba_ok
    call print
    mov ax, 0x20a1           ; READ SECTORS, C0 H1 S1
    mov bl, 1
    call read
    jc io_error
    call compare
    jne chs_error
    mov dx, chs_ok
    call print
    ; Check boundary decoding with non-data READ VERIFY commands.
    mov si, cases
.next:
    mov dx, 0x1f6
    lodsb
    out dx, al
    mov dx, 0x1f2
    mov cx, 4
.task_file:
    lodsb
    out dx, al
    inc dx
    loop .task_file
    inc dx
    lodsb
    out dx, al
    xor cx, cx
.busy:
    in al, dx
    test al, 0x80
    jz .status
    loop .busy
    jmp io_error
.status:
    and al, 0x69              ; DRDY, DF, DRQ, ERR
    cmp al, [si]
    jne range_error
    test al, 1
    jz .accepted
    mov dx, 0x1f1
    in al, dx
    cmp al, 0x10              ; ID not found
    jne range_error
.accepted:
    inc si
    cmp si, cases_end
    jb .next
    mov dx, range_ok
    call print
    mov al, [failed]
    jmp short done
wrong:
    mov dx, unsupported
    jmp short error
io_error:
    mov dx, no_data
    jmp short error
lba_error:
    mov dx, lba_bad
    jmp short error
range_error:
    mov dx, range_bad
    jmp short error
chs_error:
    mov dx, chs_bad
error:
    call print
    mov al, 1
done:
    mov ah, 0x4c
    int 0x21

print:
    mov ah, 9
    int 0x21
    ret
compare:
    mov si, bios
    mov di, ata
    mov cx, 256
    repe cmpsw
    ret
read:
    mov dx, 0x1f6
    out dx, al
    mov dx, 0x1f2
    mov al, 1
    out dx, al
    inc dx
    mov al, bl
    out dx, al
    inc dx
    xor al, al
    out dx, al
    inc dx
    out dx, al
    mov dx, 0x1f7
    mov al, ah
    out dx, al
    xor cx, cx
.wait:
    in al, dx
    test al, 0x80
    jnz .again
    test al, 0x21
    jnz .error
    test al, 8
    jnz .ready
.again:
    loop .wait
.error:
    stc
    ret
.ready:
    mov dx, 0x1f0
    mov di, ata
    mov cx, 256
    rep insw
    mov dx, 0x1f7
    in al, dx
    test al, 0xa9
    jnz .error
    clc
    ret

; Drive/head, count, sector, cylinder low, cylinder high, command, expected status.
cases:
    db 0xaf, 1, 63, 0xff, 3, 0x40, 0x40   ; last cylinder, final sector
    db 0xaf, 2, 63, 0xff, 3, 0x40, 0x41   ; spans end
    db 0xa0, 1,  0, 0,    0, 0x40, 0x41   ; CHS is one based
    db 0xa0, 1, 64, 0,    0, 0x40, 0x41
    db 0xa0, 1,  1, 0,    4, 0x40, 0x41
    db 0xe0, 1,  0, 0xc0,15, 0x40, 0x41   ; LBA 1032192
    db 0xe0, 2,255, 0xbf,15, 0x40, 0x41
    db 0xe0, 1,255, 0xbf,15, 0x40, 0x40   ; recovery after error
cases_end:
range_ok:    db 'CHS/LBA28 bounds PASS',13,10,'$'
range_bad:   db 'CHS/LBA28 bounds FAIL',13,10,'$'
failed:      db 0
id_ok:       db 'IDENTIFY 1024/16/63 PASS',13,10,'$'
id_bad:      db 'IDENTIFY 1024/16/63 FAIL',13,10,'$'
lba_ok:      db 'LBA 63 matches BIOS PASS',13,10,'$'
lba_bad:     db 'LBA 63 matches BIOS FAIL',13,10,'$'
chs_ok:      db 'CHS 0/1/1 matches BIOS PASS',13,10,'$'
chs_bad:     db 'CHS 0/1/1 matches BIOS FAIL',13,10,'$'
no_data:     db 'ATA command failed or timed out',13,10,'$'
unsupported: db 'Expected AuroraCsm and the 504 MiB FAT16 fixture',13,10,'$'
section .bss
bios: resb 512
ata:  resb 512
