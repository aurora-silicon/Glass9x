; Lab-only Win16 installable driver. The Windows 98/Me setup wizard can run
; before Explorer. Queue the requested test in the USER message loop without
; replacing the shell, changing the wizard or typing into it.
; Keep this file out of production images.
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
    dw 2, 2, 0
    dw segments-ne, resources-ne, names-ne, modules-ne, imports-ne
    dd 0
    dw 0, 4, 0
    db 2, 0                            ; Windows
    dw 0, 0, 0, 0x030a
segments:
    dw (code-$$)/16, code_end-code, 0x0d50, code_end-code
    dw (data-$$)/16, 2, 0x0c41, 16
resources:
    dw 0, 0
names:
    db 6, 'G9XLAB'
    dw 0
    db 3, 'WEP'
    dw 1
    db 10, 'DRIVERPROC'
    dw 2
    db 0
; NE import names begin at offsets 1 and 8.
modules:
    dw 1, 8
imports:
    db 0, 6, 'KERNEL', 4, 'USER'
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
    call schedule_check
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

schedule_check:
    ; Win16 Setup test only. Queue one USER timer, wait for the USER event loop.
    push word 0
    push word 0
    push word 3200
    push cs
    push word notify-code
    db 0x9a
set_timer: dw 0xffff,0
    ret
; Win16 TIMERPROC(HWND, UINT, UINT, DWORD). Cancel before starting the test.
notify:
    push bp
    mov bp,sp
    push ds
    push es
    push bx
    push si
    push di
    push word 0
    push word [bp+10]
    db 0x9a
kill_timer: dw 0xffff,0
    push cs
    push word lab-code
    push word 1
    db 0x9a
exec_lab: dw 0xffff,0
    pop di
    pop si
    pop bx
    pop es
    pop ds
    pop bp
    retf 10
%ifdef INTERACTIVE
lab: db 'C:\G9X\G9XINPT.EXE /out:C:\G9X\TOUCH.TXT /timeout:120',0
%else
lab: db 'C:\G9X\LAB.EXE',0
%endif
code_end:
    dw 3
    db 3,1
    dw set_timer-code, 2,10  ; USER.SetTimer
    db 3,1
    dw kill_timer-code, 2,12 ; USER.KillTimer
    db 3,1
    dw exec_lab-code, 1,166  ; KERNEL.WinExec
    align 16, db 0
data: dw 0
