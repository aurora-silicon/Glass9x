; Destructive on purpose. Only for a generated, blank FAT16, 504 MiB
; RAM disk with this boot sector. No Windows image or radio.
; Test the first MiB boundary and the final sector over a cold boot.
bits 16
org 0x7c00
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7c00
    cld
    sti
    ; Let the CSM poll once, so ACPI shutdown exercises power release too.
    mov ecx, 0x400000
.delay:
    dec ecx
    jnz .delay
    mov ah, 0x42
    call transfer
    cmp word [0x8000], 0x9a50
    je verify
    xor ax, ax
    call compare
    mov di, 0x8000
    mov ax, 0x9a50
    mov cx, 768
    rep stosw
    mov ah, 0x43
    call transfer
    mov di, 0x8000
    xor ax, ax
    mov cx, 768
    rep stosw
    mov ah, 0x42
    call transfer
    mov ax, 0x9a50
    call compare
    mov si, written
    jmp report
verify:
    mov ax, 0x9a50
    call compare
    mov si, restored
    jmp report
compare:
    mov di, 0x8000
    mov cx, 768
    repe scasw
    jne fail
    ret
transfer:
    xor al, al
    mov dl, 0x80
    mov si, first
    push ax
    int 0x13
    pop ax
    jc fail
    mov si, last
    mov dl, 0x80
    int 0x13
    jc fail
    ret
fail:
    mov si, failed
report:
    mov dx, 0x3f8
.loop:
    lodsb
    test al, al
    jz .off
    out dx, al
    jmp .loop
.off:
    mov dx, 0x604
    mov ax, 0x3400
    out dx, ax
.stop:
    hlt
    jmp .stop
align 4
first: db 16,0
    dw 2, 0x8000, 0
    dq 2047
last: db 16,0
    dw 1, 0x8400, 0
    dq 504 * 2048 - 1
written: db 13,10,"[G9TEST] checkpoint written",13,10,0
restored: db 13,10,"[G9TEST] checkpoint restored",13,10,0
failed: db 13,10,"[G9TEST] checkpoint failed",13,10,0
times 446-($-$$) db 0
db 0x80, 1, 1, 0, 6, 15, 255, 255
dd 63, 504 * 2048 - 63
times 510-($-$$) db 0
dw 0xaa55
