; Glass9x installable Win16 driver. Native 16-bit NE DLL for Windows 95.
; The emulated VGA DAC can be empty when VGA.DRV selects the Windows palette.
; Only program the 16 entries selected by this guest and display mode.
bits 16
cpu 386
org 0

; DOS stub and NE header. All offsets in the loader tables are little endian.
    db 'MZ'
    dw (stub_end-$$) % 512, (stub_end-$$ + 511) / 512, 0, 4, 0x10, 0xffff
    dw 0, 0x100, 0, 0, 0, 0x40, 0
    times 0x3c-($-$$) db 0
    dd ne
    mov ax, 0x4c01
    int 0x21
    align 16, db 0
stub_end:
ne:
    db 'NE', 5, 1
    dw entries-ne, entries_end-entries
    dd 0
    dw 0x8301, 2, 0, 0                 ; DLL, single data segment, no heap
    dw init-code, 1, 0, 0
    dw 2, 0, 0
    dw segments-ne, resources-ne, names-ne, modules-ne, imports-ne
    dd 0
    dw 0, 4, 0
    db 2, 0                            ; Windows
    dw 0, 0, 0, 0x030a
segments:
    dw (code-$$)/16, code_end-code, 0x0c50, code_end-code
    dw (data-$$)/16, 2, 0x0c41, 16
resources:
    dw 0, 0
names:
    db 6, 'G9XPAL'
    dw 0
    db 3, 'WEP'
    dw 1
    db 10, 'DRIVERPROC'
    dw 2
    db 0
modules:
imports:
    db 0
entries:
    db 2, 1                            ; two entries in fixed segment 1
    db 1
    dw wep-code
    db 1
    dw driver_proc-code
    db 0, 0
entries_end:
    align 16, db 0

code:
init:
    mov ax, 1
    retf
wep:
    mov ax, 1
    retf 2

; Pascal DriverProc(DWORD id, HDRVR driver, UINT message, LONG p1, LONG p2).
driver_proc:
    push bp
    mov bp, sp
    mov ax, [bp+14]
    cmp ax, 2                          ; DRV_ENABLE
    je .enable
    cmp ax, 1                          ; DRV_LOAD
    jb .unknown
    cmp ax, 6                          ; through DRV_FREE
    jbe .ok
.unknown:
    xor ax, ax
    jmp short .done
.enable:
    pushf
    push bx
    push cx
    push si
    push di
    push es
    cld
    call load_palette
    pop es
    pop di
    pop si
    pop cx
    pop bx
    popf
.ok:
    mov ax, 1
.done:
    xor dx, dx
    pop bp
    retf 16

load_palette:
    ; DPMI supplies shared, host-owned descriptors. Never assume a fixed selector.
    mov ax, 2
    mov bx, 0xc000
    int 0x31
    jc palette_end
    verr ax
    jnz palette_end
    lsl cx, ax
    jnz palette_end
    cmp cx, 0x3f
    jb palette_end
    mov es, ax
    cmp word [es:0], 0xaa55
    jne palette_end
    cmp word [es:0x18], 0x38
    jne palette_end
    cmp dword [es:0x1a], 'Auro'
    jne palette_end
    cmp dword [es:0x1e], 'ra C'
    jne palette_end
    cmp dword [es:0x22], 'SM V'
    jne palette_end
    cmp dword [es:0x38], 'PCIR'
    jne palette_end
    cmp dword [es:0x3c], 0x11111234
    jne palette_end
    mov ax, 2
    mov bx, 0x0040
    int 0x31
    jc palette_end
    verr ax
    jnz palette_end
    lsl cx, ax
    jnz palette_end
    cmp cx, 0x49
    jb palette_end
    mov es, ax
    cmp byte [es:0x49], 0x12
    jne palette_end

    ; Preserve the attribute index including the video enable bit.
    mov dx, 0x3c0
    in al, dx
    push ax
    xor bx, bx
.check:
    mov dx, 0x3da
    in al, dx
    mov dx, 0x3c0
    mov al, bl
    or al, 0x20
    out dx, al
    inc dx
    in al, dx
    and al, 0x3f
    cmp al, [cs:bx+indices-code]
    jne .restore
    inc bx
    cmp bx, 16
    jb .check
    ; A populated DAC belongs to the display driver or the user's theme.
    ; Only repair a completely black set. Leave other entries untouched.
    xor bx, bx
.inspect:
    mov dx, 0x3c7
    mov al, [cs:bx+indices-code]
    out dx, al
    mov dx, 0x3c9
    mov cx, 3
.sample:
    in al, dx
    test al, 0x3f
    jnz .restore
    loop .sample
    inc bx
    cmp bx, 16
    jb .inspect
    mov dx, 0x3c8
    in al, dx
    push ax
    xor bx, bx
    mov si, palette-code
.write:
    mov dx, 0x3c8
    mov al, [cs:bx+indices-code]
    out dx, al
    inc dx
    mov cx, 3
.rgb:
    cs lodsb
    out dx, al
    loop .rgb
    inc bx
    cmp bx, 16
    jb .write
    pop ax
    mov dx, 0x3c8
    out dx, al
.restore:
    mov dx, 0x3da
    in al, dx
    pop ax
    mov dx, 0x3c0
    out dx, al
    mov dx, 0x3da
    in al, dx
palette_end:
    ret

indices:
    db 0, 0x0c, 0x0a, 0x0e, 1, 0x15, 0x23, 7
    db 0x0f, 0x24, 0x12, 0x36, 9, 0x2d, 0x1b, 0x3f
palette:
    ; Windows logical system colors in six-bit RGB.
    db 0,0,0,     32,0,0,   0,32,0,   32,32,0
    db 0,0,32,    32,0,32,  0,32,32,  32,32,32
    db 48,48,48,  63,0,0,   0,63,0,   63,63,0
    db 0,0,63,    63,0,63,  0,63,63,  63,63,63
code_end:
    align 16, db 0
data:
    dw 0
