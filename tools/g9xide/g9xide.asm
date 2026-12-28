; AuroraCsm DOS read-only IDE test for Windows 95, 98 FE, 98 SE and Me disks.
; Run from real-mode DOS before Windows starts (for Windows Me, boot a separate
; DOS floppy/ISO with the disposable HDD attached). No ATA write commands.
; Checks BIOS -> EDD -> LBA28 -> CHS and IDENTIFY geometry dynamically for any
; FAT16/FAT32 partition starting at LBA 63 up to the Win9x 128 GiB LBA28 limit.
; Never print disk contents.
bits 16
cpu 386
org 100h

start:
    cld
    ; Refuse to touch raw IDE ports inside a Windows 386 Enhanced Mode DOS box.
    xor ax, ax
    mov es, ax
    mov eax, [es:0x2f*4]
    test eax, eax
    jz .check_rom
    mov ax, 0x1600
    int 0x2f
    test al, al
    jz .check_rom
    cmp al, 0x80
    jne in_windows

.check_rom:
    mov ax, 0xc000
    mov es, ax
    cmp word [es:0], 0xaa55
    jne wrong
    cmp word [es:0x18], 0x38
    jne wrong
    cmp dword [es:0x1a], 'Auro'
    jne wrong
    cmp dword [es:0x1e], 'ra C'
    jne wrong
    cmp dword [es:0x22], 'SM V'
    jne wrong
    cmp dword [es:0x38], 'PCIR'
    jne wrong
    cmp dword [es:0x3c], 0x11111234
    jne wrong

    push ds
    pop es

    ; Query BIOS EDD 3.0 extensions and exact total disk capacity (512B sectors).
    mov ah, 0x41
    mov bx, 0x55aa
    mov dl, 0x80
    int 0x13
    jc wrong
    cmp bx, 0xaa55
    jne wrong
    test cx, 1
    jz wrong

    mov di, edd_buf
    mov cx, 15
    xor ax, ax
    rep stosw
    mov word [edd_buf], 30
    mov ah, 0x48
    mov dl, 0x80
    mov si, edd_buf
    int 0x13
    jc wrong
    cmp word [edd_buf+24], 512
    jne wrong
    cmp dword [edd_buf+20], 0
    jne too_large
    mov eax, [edd_buf+16]
    cmp eax, 16*63
    jb wrong
    ; Cap at 2^28 - 2 so LBA = total_secs fits in 28 bits for the bounds test.
    cmp eax, 0x0ffffffe
    ja too_large
    mov [total_secs], eax

    ; Compute expected ATA geometry: cyls = min(total_secs / (16*63), 16383).
    xor edx, edx
    mov ecx, 16*63
    div ecx
    cmp eax, 16383
    jbe .cyl_ok
    mov eax, 16383
.cyl_ok:
    mov [exp_cyls], ax
    imul eax, eax, 16*63
    mov [exp_chs_secs], eax

    ; Read C0/H1/S1 through BIOS INT 13h CHS and cross-check with EDD LBA 63.
    mov ax, 0x0201
    mov bx, bios
    mov cx, 1                ; cylinder 0, sector 1
    mov dx, 0x0180           ; head 1, first hard disk
    int 0x13
    jc wrong
    cmp word [bios+510], 0xaa55
    jne wrong
    cmp word [bios+11], 512
    jne wrong
    cmp dword [bios+28], 63
    jne wrong
    mov eax, [bios+32]
    test eax, eax
    jnz .check_vol
    movzx eax, word [bios+19]
.check_vol:
    test eax, eax
    jz wrong
    mov edx, [total_secs]
    sub edx, 63
    cmp eax, edx
    ja wrong

    ; Confirm BIOS EDD read of LBA 63 matches BIOS CHS C0/H1/S1.
    mov word [dap+0], 16
    mov word [dap+2], 1
    mov word [dap+4], edd_sec
    mov [dap+6], ds
    mov dword [dap+8], 63
    mov dword [dap+12], 0
    mov ah, 0x42
    mov dl, 0x80
    mov si, dap
    int 0x13
    jc wrong
    mov si, bios
    mov di, edd_sec
    mov cx, 256
    repe cmpsw
    jne wrong

    ; IDENTIFY DEVICE on primary master IDE.
    mov al, 0xa0
    mov ah, 0xec
    xor bl, bl
    call read
    jc io_error
    mov eax, [total_secs]
    cmp dword [ata+60*2], eax
    jne bad_id
    test word [ata+49*2], 0x0200      ; LBA supported
    jz bad_id
    test word [ata+53*2], 0x0001      ; current CHS fields (words 54-58) valid
    jz bad_id
    mov ax, [exp_cyls]
    cmp word [ata+1*2], ax
    jne bad_id
    cmp word [ata+3*2], 16
    jne bad_id
    cmp word [ata+6*2], 63
    jne bad_id
    cmp word [ata+54*2], ax
    jne bad_id
    cmp word [ata+55*2], 16
    jne bad_id
    cmp word [ata+56*2], 63
    jne bad_id
    mov eax, [exp_chs_secs]
    cmp dword [ata+57*2], eax
    jne bad_id
    mov dx, id_tail_ok
    jmp short report_id
bad_id:
    mov byte [failed], 1
    mov dx, id_tail_bad
report_id:
    push dx
    mov dx, id_prefix
    call print
    mov ax, [exp_cyls]
    call print_u16
    pop dx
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

    ; Populate dynamic CHS and LBA28 boundary cases for READ VERIFY.
    mov ax, [exp_cyls]
    mov [case_cyl_oob+3], al
    mov [case_cyl_oob+4], ah
    dec ax
    mov [case_chs_last+3], al
    mov [case_chs_last+4], ah
    mov [case_chs_span+3], al
    mov [case_chs_span+4], ah

    mov eax, [total_secs]
    mov di, case_lba_oob
    call set_lba28_case
    dec eax
    mov di, case_lba_span
    call set_lba28_case
    mov di, case_lba_recov
    call set_lba28_case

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

in_windows:
    mov dx, win_box
    jmp short error
too_large:
    mov dx, lba28_limit
    jmp short error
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

; Encode 28-bit LBA in EAX into 7-byte READ VERIFY case at DS:DI.
set_lba28_case:
    push eax
    mov [di+2], al           ; LBA 0..7
    mov [di+3], ah           ; LBA 8..15
    shr eax, 16
    mov [di+4], al           ; LBA 16..23
    mov al, ah
    and al, 0x0f
    or al, 0xe0              ; master + LBA mode + LBA 24..27
    mov [di+0], al
    pop eax
    ret

; Print unsigned 16-bit AX in base 10 via DOS AH=02h.
print_u16:
    push ax
    push bx
    push cx
    push dx
    mov bx, 10
    xor cx, cx
.div_loop:
    xor dx, dx
    div bx
    push dx
    inc cx
    test ax, ax
    jnz .div_loop
.emit_loop:
    pop dx
    add dl, '0'
    mov ah, 2
    int 0x21
    loop .emit_loop
    pop dx
    pop cx
    pop bx
    pop ax
    ret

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
; Dynamic cylinder/LBA fields are filled from BIOS EDD capacity before running.
cases:
case_chs_last:  db 0xaf, 1, 63, 0, 0, 0x40, 0x40   ; last cylinder, final sector
case_chs_span:  db 0xaf, 2, 63, 0, 0, 0x40, 0x41   ; spans end of CHS geometry
                db 0xa0, 1,  0, 0, 0, 0x40, 0x41   ; CHS is one based
                db 0xa0, 1, 64, 0, 0, 0x40, 0x41   ; sector > 63
case_cyl_oob:   db 0xa0, 1,  1, 0, 0, 0x40, 0x41   ; cylinder == exp_cyls
case_lba_oob:   db 0xe0, 1,  0, 0, 0, 0x40, 0x41   ; LBA == total_secs
case_lba_span:  db 0xe0, 2,  0, 0, 0, 0x40, 0x41   ; LBA == total_secs - 1, count 2
case_lba_recov: db 0xe0, 1,  0, 0, 0, 0x40, 0x40   ; recovery at total_secs - 1
cases_end:

failed:      db 0
id_prefix:   db 'IDENTIFY $'
id_tail_ok:  db '/16/63 PASS',13,10,'$'
id_tail_bad: db '/16/63 FAIL',13,10,'$'
range_ok:    db 'CHS/LBA28 bounds PASS',13,10,'$'
range_bad:   db 'CHS/LBA28 bounds FAIL',13,10,'$'
lba_ok:      db 'LBA 63 matches BIOS PASS',13,10,'$'
lba_bad:     db 'LBA 63 matches BIOS FAIL',13,10,'$'
chs_ok:      db 'CHS 0/1/1 matches BIOS PASS',13,10,'$'
chs_bad:     db 'CHS 0/1/1 matches BIOS FAIL',13,10,'$'
no_data:     db 'ATA command failed or timed out',13,10,'$'
win_box:     db 'Refusing to run inside Windows DOS box',13,10,'$'
lba28_limit: db 'Disk exceeds Win9x 128 GiB LBA28 limit',13,10,'$'
unsupported: db 'Expected AuroraCsm and a FAT16/FAT32 partition at LBA 63',13,10,'$'

section .bss
total_secs:   resd 1
exp_chs_secs: resd 1
exp_cyls:     resw 1
edd_buf:      resb 30
dap:          resb 16
bios:         resb 512
edd_sec:      resb 512
ata:          resb 512
