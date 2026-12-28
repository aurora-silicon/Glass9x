; SPDX-License-Identifier: MIT
; Glass9x Win16 display minidriver. DIBENG is supplied by the guest OS.
; One fixed BGRX framebuffer. No 32-bit DLL or third-party display driver.
bits 16
cpu 486
org 0
%ifndef XRES
%define XRES 1728
%define YRES 1117
%define DPI 96
%endif
%define BYTES (XRES*YRES*4)
%if BYTES > 0x2000000 || XRES < 640 || YRES < 480 || XRES>3456 || YRES>2234 || DPI < 96 || DPI>240
%error Invalid panel geometry
%endif
db 'MZ'
dw (stub-$$) % 512,(stub-$$+511)/512,0,4,0x10,0xffff
dw 0,0x100,0,0,0,0x40,0
times 0x3c-($-$$) db 0
dd ne
mov ax,0x4c01
int 0x21
align 16,db 0
stub:
ne:
db 'NE',5,1
dw entries-ne,entries_end-entries
dd 0
dw 0x8301,2,0,0
dw init-code,1,0,0
dw 2,1,0
dw segments-ne,resources-ne,names-ne,modules-ne,imports-ne
dd 0
dw 0,4,0
db 2,0
dw 0,0,0,0x030a
segments:
dw (code-$$)/16,code_end-code,0x0d50,code_end-code
dw (data-$$)/16,data_end-data,0x0c41,data_end-data
resources:
dw 0,0
names:
db 7,'DISPLAY'
dw 0
%macro name 2
%strlen len %2
db len,%2
dw %1
%endmacro
name 1,'BITBLT'
name 2,'COLORINFO'
name 3,'CONTROL'
name 4,'DISABLE'
name 5,'ENABLE'
name 6,'ENUMDFONTS'
name 7,'ENUMOBJ'
name 8,'OUTPUT'
name 9,'PIXEL'
name 10,'REALIZEOBJECT'
name 11,'STRBLT'
name 12,'SCANLR'
name 13,'DEVICEMODE'
name 14,'EXTTEXTOUT'
name 15,'GETCHARWIDTH'
name 16,'DEVICEBITMAP'
name 17,'FASTBORDER'
name 18,'SETATTRIBUTE'
name 19,'DEVICEBITMAPBITS'
name 20,'CREATEBITMAP'
name 21,'DIBSCREENBLT'
name 27,'STRETCHBLT'
name 28,'STRETCHDIBITS'
name 29,'SELECTBITMAP'
name 30,'BITMAPBITS'
name 101,'INQUIRE'
name 102,'SETCURSOR'
name 103,'MOVECURSOR'
name 104,'CHECKCURSOR'
name 105,'BEGINACCESS'
name 106,'ENDACCESS'
db 0
modules:
dw dibeng-imports
imports:
db 0
dibeng: db 6,'DIBENG'
entries:
%macro entry 1
db 1
dw %1-code
%endmacro
db 21,1
%assign i 1
%rep 21
%if i=1
entry safe_blt
%elif i=5
entry enable
%elif i=4
entry disable
%else
entry dib%+i
%endif
%assign i i+1
%endrep
db 5,0,4,1
entry dib27
entry dib28
entry dib29
entry dib30
db 70,0,6,1
entry dib101
entry setcursor
entry movecursor
entry checkcursor
entry dib105
entry dib106
db 0,0
entries_end:
align 16, db 0
code:
; The address operands below are resolved by the NE loader, by ordinal.
%macro jump 1
dib%1: jmp 0xffff:0xffff
%endmacro
%assign i 1
%rep 30
jump i
%assign i i+1
%endrep
%assign i 101
%rep 6
jump i
%assign i i+1
%endrep
jump 300

%macro mark 1
 push ax
 push dx
 mov dx,0x3f8
%strcat str '[LCD] ',%1
%strlen len str
%assign c 1
%rep len
%substr b str c
 mov al,b
 out dx,al
%assign c c+1
%endrep
 mov al,13
 out dx,al
 mov al,10
 out dx,al
 pop dx
 pop ax
%endmacro

init:
 mark 'load'
 mov ax,1
 retf
disable:
 mov ax,1
 retf 4

; Obtain a data selector without relying on the calling task's DS.
load_ds:
 db 0xb8
data_fix: dw 0xffff
 mov ds,ax
 ret

; WINAPI Enable(lpDevice, style, lpDeviceType, lpOutput, lpInitData).
enable:
 push bp
 mov bp,sp
 push ds
 push es
 push si
 push di
 push bx
 call load_ds
 cld
 test word [bp+18],1
 jz .device
 mark 'inquire'
 push dword [bp+20]
 push word [bp+18]
 push dword [bp+14]
 push dword [bp+10]
 push dword [bp+6]
 push cs
 call dib5
 les di,[bp+20]
 mov word [es:di+0],0x400
 mov word [es:di+2],1
 mov word [es:di+4],346
 mov word [es:di+6],223
 mov word [es:di+8],XRES
 mov word [es:di+10],YRES
 mov word [es:di+12],32
 mov word [es:di+14],1
 mov word [es:di+24],-1
 mov word [es:di+26],4096
 mov word [es:di+88],DPI
 mov word [es:di+90],DPI
 or word [es:di+94],0x10
 mov word [es:di+104],0
 mov word [es:di+106],0
 mov word [es:di+108],24
 mov ax,110
 jmp .done
.device:
 mark 'device'
 cmp word [sel-data],0
 jne .mapped
 mov ax,0x800
 mov bx,0xe000
 xor cx,cx
 mov si,BYTES>>16
 mov di,BYTES&65535
 int 0x31
 jc .badmap
 mov [base-data+2],bx
 mov [base-data],cx
 xor ax,ax
 mov cx,1
 int 0x31
 jc .badmap
 mov [sel-data],ax
 mov bx,ax
 mov ax,7
 mov cx,[base-data+2]
 mov dx,[base-data]
 int 0x31
 jc .badmap
 mov ax,8
 mov cx,(BYTES-1)>>16
 mov dx,0xffff
 int 0x31
 jc .badmap
.mapped:
 mark 'mapped'
 mov eax,[bp+20]
 mov [device-data],eax
 push ds
 push word info-data
 push eax
 push word [sel-data]
 push word 0
 push word 1
 push cs
 call dib300
 les di,[device-data]
 mov word [es:di+0],0x5250
 mov word [es:di+2],XRES
 mov word [es:di+4],YRES
 mov word [es:di+6],XRES*4
 mov word [es:di+8],0x2001
 mov dword [es:di+14],XRES*4
 mov dword [es:di+22],0
 mov ax,[sel-data]
 mov [es:di+26],ax
 mov word [es:di+28],0x8001
 mov word [es:di+30],0x400
 mov word [es:di+32],info-data
 mov [es:di+34],ds
 mov word [es:di+36],dib105-code
 mov [es:di+38],cs
 mov word [es:di+40],dib106-code
 mov [es:di+42],cs
%macro reg 2
 mov dx,0x1ce
 mov ax,%1
 out dx,ax
 inc dx
 mov ax,%2
 out dx,ax
%endmacro
 reg 4,0
 reg 1,XRES
 reg 2,YRES
 reg 3,32
 reg 6,XRES
 reg 8,0
 reg 9,0
 reg 4,0x41
 mark 'ready'
 mov ax,1
 jmp .done
.badmap:
 mark 'map-fail'
 xor ax,ax
.done:
 xor dx,dx
 pop bx
 pop di
 pop si
 pop es
 pop ds
 pop bp
 retf 18

; DIBENG cursor entry points take a trailing PDEVICE pointer.
%macro cursor 3
%1:
 push bp
 mov bp,sp
 push ds
 call load_ds
%if %3
 push dword [bp+6]
%endif
 push dword [device-data]
 push cs
 call dib%2
 pop ds
 pop bp
 retf %3
%endmacro
cursor setcursor,102,4
cursor movecursor,103,4
cursor checkcursor,104,0

; Win95 OSR2 can pass a save-under DDB with only the low 16 bits of
; its required allocation (e.g. 367x106x4+48 in a 0x6020 selector).
; Refuse both the save and restore before DIBENG faults in REP MOVSD.
; Limit the check to packed 32-bit DDBs with a positive, tight stride.
safe_blt:
 push bp
 mov bp,sp
 push es
 pushad
 les di,[bp+34]
 call .range
 jc .bad
 ; A source-independent ROP3 need not supply a valid source PDEVICE.
 mov al,[bp+16]
 mov ah,al
 shr al,2
 xor al,ah
 test al,0x33
 jz .pass
 les di,[bp+26]
 mov ax,es
 test ax,ax
 jz .pass
 call .range
 jnc .pass
.bad:
 popad
 pop es
 pop bp
 xor ax,ax
 xor dx,dx
 retf 32
.pass:
 popad
 pop es
 pop bp
 jmp dib1
.range:
 cmp word [es:di],0x5250
 jne .ok
 cmp word [es:di+8],0x2001
 jne .ok
 cmp word [es:di+28],1      ; MINIDRIVER only, exclude VRAM/DIB sections
 jne .ok
 movzx edx,word [es:di+6]
 cmp edx,[es:di+14]
 jne .ok
 movzx eax,word [es:di+4]
 imul eax,edx
 add eax,[es:di+22]
 jc .invalid
 dec eax
 lsl edx,[es:di+26]
 jnz .invalid
 cmp edx,eax
 ret
.invalid:
 stc
 ret
.ok:
 clc
 ret
code_end:
dw 38
%macro reloc 1
 db 3,1
 dw dib%1+1-code,1,%1
%endmacro
%assign i 1
%rep 30
reloc i
%assign i i+1
%endrep
%assign i 101
%rep 6
reloc i
%assign i i+1
%endrep
reloc 300
db 2,0
dw data_fix-code,2,0
align 16,db 0
data:
times 16 db 0
device: dd 0
base: dd 0
sel: dw 0
info:
dd 40,XRES,YRES
dw 1,32
dd 0,BYTES,0,0,0,0
times 4096 db 0
data_end:
