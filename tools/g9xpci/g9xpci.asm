; Glass9x. Enumerate bus zero before loading the Windows protected-mode drivers.
; Requires DOS, a 386 or later, and PCI BIOS configuration reads.
bits 16
cpu 386
org 100h

start:
    push cs
    pop ds
    mov dx, banner
    call puts
    mov ax, 0b101h
    xor edi, edi
    int 1ah
    jc .no_bios
    test ah, ah
    jnz .no_bios
    cmp edx, 020494350h
    jne .no_bios
    xor bx, bx                    ; BH = bus, BL = device << 3 | function
.next:
    xor di, di
    mov ax, 0b10ah                ; read config dword at offset zero
    push bx
    int 1ah
    pop bx
    jc .skip
    test ah, ah
    jnz .skip
    cmp cx, 0ffffh
    je .skip
    test cx, cx
    jz .skip
    push bx
    push ecx
    mov al, bl
    shr al, 3
    call hex8
    mov dl, '.'
    call putc
    mov al, bl
    and al, 7
    add al, '0'
    mov dl, al
    call putc
    mov dl, ' '
    call putc
    pop eax
    push eax
    call hex16
    mov dl, ':'
    call putc
    pop eax
    shr eax, 16
    call hex16
    mov dx, newline
    call puts
    pop bx
    inc word [count]
.skip:
    inc bl
    jnz .next
    cmp word [count], 0
    je .empty
    mov dx, done
    call puts
    mov ax, 4c00h
    int 21h
.empty:
    mov dx, no_devices
    jmp short .fail
.no_bios:
    mov dx, unavailable
.fail:
    call puts
    mov ax, 4c01h
    int 21h

hex16:
    push ax
    mov al, ah
    call hex8
    pop ax
hex8:
    push ax
    shr al, 4
    call nibble
    pop ax
nibble:
    and al, 0fh
    cmp al, 10
    jb .digit
    add al, 'A' - '0' - 10
.digit:
    add al, '0'
    mov dl, al
putc:
    mov ah, 2
    int 21h
    ret
puts:
    mov ah, 9
    int 21h
    ret

count       dw 0
banner      db 'Glass9x PCI bus 00',13,10,'dev.fn vendor:device',13,10,'$'
newline     db 13,10,'$'
done        db 'Enumeration complete',13,10,'$'
unavailable db 'PCI BIOS unavailable',13,10,'$'
no_devices  db 'No PCI devices found on bus 00',13,10,'$'
