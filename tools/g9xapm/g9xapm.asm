; Glass9x DOS APM BIOS Acceptance Probe (G9XAPM.COM)
; Read-only 16-bit DOS probe for INT 15h AX=5300h (APM installation check),
; AX=530Ah BX=0001h (Get Power Status, all devices), and AX=5310h BX=0000h
; (APM 1.2 Get Capabilities, non-fatal, when APM >= 1.2).
; Negotiates a real-mode APM connection (5301h, plus 530Eh when APM >= 1.1)
; ONLY if 530Ah fails with AH=03h (interface not connected), and disconnects
; (5304h) ONLY if this tool opened the connection.
; Never calls 530Bh (Get PM Event) so pending events are not stolen from VPOWERD.
; Performs all INT 15h calls (including disconnect) before printing stdout.
; Performs no power actions.

bits 16
cpu 8086
org 100h

start:
    push cs
    pop ds
    push cs
    pop es

    ; ------------------------------------------------------------------
    ; Phase 1: INT 15h APM queries (no stdout I/O while connected)
    ; ------------------------------------------------------------------
    mov ax, 5300h
    xor bx, bx
    xor cx, cx
    xor dx, dx
    call call_int15
    jc .e5300_fail

    mov [st_5300_ver], ax
    mov [st_5300_sig], bx
    mov [st_5300_flags], cx
    cmp bx, 504Dh                  ; ASCII 'PM' (BH='P', BL='M')
    jne .probe_done

    ; Try 530Ah BX=0001h directly first (avoids touching connection state if unneeded).
    mov byte [st_conn_state], 1    ; 1 = not_needed
    mov byte [st_530a_att], 1
    call query_530a
    jnc .s530a_ok

    cmp ah, 03h                    ; 03h = interface not connected
    je .need_conn
    mov byte [st_530a_state], 2    ; 2 = err
    mov [st_530a_err], ah
    jmp .maybe_5310

.e5300_fail:
    mov byte [st_5300_cf], 1
    mov [st_5300_err], ah
    mov [st_5300_sig], bx
    jmp .probe_done

.need_conn:
    mov byte [st_pre_tried], 1
    mov [st_pre_err], ah

    ; Negotiate real-mode APM interface connection (5301h BX=0000h).
    mov ax, 5301h
    xor bx, bx
    call call_int15
    jc .conn_fail

    ; 5301h returned CF=0: this tool owns the connection and MUST disconnect.
    mov byte [st_conn_state], 2    ; 2 = opened

    ; Negotiate APM driver version (530Eh) if BIOS reports APM >= 1.1 (non-fatal).
    mov cx, [st_5300_ver]
    cmp cx, 0101h
    jb .retry_530a
    cmp cx, 0102h
    jbe .do_530e
    mov cx, 0102h
.do_530e:
    mov ax, 530Eh
    xor bx, bx
    call call_int15
    jc .e530e_fail
    mov byte [st_drv_state], 1     ; 1 = ok
    mov [st_drv_ver], ax
    jmp .retry_530a
.e530e_fail:
    mov byte [st_drv_state], 2     ; 2 = err
    mov [st_drv_err], ah

.retry_530a:
    mov byte [st_530a_att], 2
    call query_530a
    jc .retry_530a_fail
    mov byte [st_530a_state], 1    ; 1 = ok
    mov [st_530a_bx], bx
    mov [st_530a_cx], cx
    mov [st_530a_dx], dx
    jmp .maybe_5310
.retry_530a_fail:
    mov byte [st_530a_state], 2    ; 2 = err
    mov [st_530a_err], ah
    jmp .maybe_5310

.conn_fail:
    mov [st_conn_err], ah
    mov byte [st_530a_state], 2    ; final 530Ah failed (err=03h)
    mov al, [st_pre_err]
    mov [st_530a_err], al
    cmp ah, 02h                    ; real-mode already connected
    je .conn_existing
    cmp ah, 05h                    ; 16-bit PM already connected
    je .conn_existing
    cmp ah, 07h                    ; 32-bit PM already connected
    je .conn_existing
    mov byte [st_conn_state], 4    ; 4 = failed
    jmp .maybe_5310
.conn_existing:
    mov byte [st_conn_state], 3    ; 3 = existing (do NOT disconnect)
    jmp .maybe_5310

.s530a_ok:
    mov byte [st_530a_state], 1    ; 1 = ok
    mov [st_530a_bx], bx
    mov [st_530a_cx], cx
    mov [st_530a_dx], dx

.maybe_5310:
    ; Non-fatal APM 1.2 Get Capabilities (5310h BX=0000h) to observe standby/suspend flags.
    cmp word [st_5300_ver], 0102h
    jb .maybe_disc
    mov ax, 5310h
    xor bx, bx
    xor cx, cx
    xor dx, dx
    call call_int15
    jc .e5310_fail
    mov byte [st_5310_state], 1    ; 1 = ok
    mov [st_5310_batt], bl
    mov [st_5310_caps], cx
    jmp .maybe_disc
.e5310_fail:
    mov byte [st_5310_state], 2    ; 2 = err
    mov [st_5310_err], ah

.maybe_disc:
    ; Disconnect ONLY if st_conn_state == 2 (we opened the connection).
    cmp byte [st_conn_state], 2
    jne .probe_done
    mov ax, 5304h
    xor bx, bx
    call call_int15
    jc .disc_fail
    mov byte [st_disc_state], 1    ; 1 = ok
    jmp .probe_done
.disc_fail:
    mov byte [st_disc_state], 2    ; 2 = err
    mov [st_disc_err], ah

.probe_done:
    ; ------------------------------------------------------------------
    ; Phase 2: Format deterministic ASCII report to DOS stdout (handle 1)
    ; ------------------------------------------------------------------
    mov si, s_banner
    call puts

    ; --- apm_5300 line ---
    mov si, s_5300
    call puts
    cmp byte [st_5300_cf], 0
    jne .p5300_err
    cmp word [st_5300_sig], 504Dh
    jne .p5300_badsig

    mov si, s_ok_ver
    call puts
    mov ax, [st_5300_ver]
    call print_ver
    mov si, s_sig_pm
    call puts
    mov si, s_flags_eq
    call puts
    mov ax, [st_5300_flags]
    call print_5300_flags
    call put_crlf
    jmp .p_pre

.p5300_err:
    mov si, s_err_eq
    call puts
    mov al, [st_5300_err]
    call print_apm_err
    mov si, s_sig_eq
    call puts
    mov ax, [st_5300_sig]
    call print_hex16
    call put_crlf
    jmp .p_pre

.p5300_badsig:
    mov si, s_badsig_ver
    call puts
    mov ax, [st_5300_ver]
    call print_hex16
    mov si, s_sig_eq
    call puts
    mov ax, [st_5300_sig]
    call print_hex16
    mov si, s_flags_eq
    call puts
    mov ax, [st_5300_flags]
    call print_hex16
    call put_crlf

    ; --- optional apm_530a_pre line ---
.p_pre:
    cmp byte [st_pre_tried], 0
    je .p_conn
    mov si, s_530a_pre
    call puts
    mov al, [st_pre_err]
    call print_apm_err
    call put_crlf

    ; --- apm_conn line ---
.p_conn:
    mov si, s_conn
    call puts
    mov al, [st_conn_state]
    cmp al, 0
    je .pconn_skip
    cmp al, 1
    je .pconn_notneeded
    cmp al, 2
    je .pconn_opened
    cmp al, 3
    je .pconn_existing

    mov si, s_failed_lp
    call puts
    mov al, [st_conn_err]
    call print_apm_err
    mov al, ')'
    call putc
    call put_crlf
    jmp .p_530a

.pconn_skip:
    mov si, s_skipped
    call puts
    call put_crlf
    jmp .p_530a

.pconn_notneeded:
    mov si, s_not_needed
    call puts
    call put_crlf
    jmp .p_530a

.pconn_existing:
    mov si, s_existing_lp
    call puts
    mov al, [st_conn_err]
    call print_apm_err
    mov al, ')'
    call putc
    call put_crlf
    jmp .p_530a

.pconn_opened:
    mov si, s_opened
    call puts
    cmp byte [st_drv_state], 1
    je .pdrv_ok
    cmp byte [st_drv_state], 2
    je .pdrv_err
    jmp .pconn_end
.pdrv_ok:
    mov si, s_drvver_eq
    call puts
    mov ax, [st_drv_ver]
    call print_ver
    jmp .pconn_end
.pdrv_err:
    mov si, s_drvver_err
    call puts
    mov al, [st_drv_err]
    call print_apm_err
    mov al, ')'
    call putc
.pconn_end:
    call put_crlf

    ; --- apm_530a line(s) ---
.p_530a:
    mov si, s_530a
    call puts
    mov al, [st_530a_state]
    cmp al, 0
    je .p530a_skip
    cmp al, 1
    je .p530a_ok

    mov si, s_err_eq
    call puts
    mov al, [st_530a_err]
    call print_apm_err
    mov si, s_bx1_att
    call puts
    mov al, [st_530a_att]
    xor ah, ah
    call print_u16
    call put_crlf
    jmp .p_5310

.p530a_skip:
    mov si, s_skipped
    call puts
    call put_crlf
    jmp .p_5310

.p530a_ok:
    mov si, s_ok_bx1_att
    call puts
    mov al, [st_530a_att]
    xor ah, ah
    call print_u16
    call put_crlf

    ; Line 1 of decoded 530Ah: ac, batt, pct
    mov si, s_ind_ac
    call puts
    mov ax, [st_530a_bx]
    mov al, ah                     ; BH = AC line status
    call print_ac_status

    mov si, s_sp_batt
    call puts
    mov ax, [st_530a_bx]           ; BL = battery status
    call print_batt_status

    mov si, s_sp_pct
    call puts
    mov ax, [st_530a_cx]           ; CL = battery life percent
    call print_pct
    call put_crlf

    ; Line 2 of decoded 530Ah: bflag, life
    mov si, s_ind_bflag
    call puts
    mov ax, [st_530a_cx]
    mov al, ah                     ; CH = battery flag
    call print_bflag

    mov si, s_sp_life
    call puts
    mov ax, [st_530a_dx]           ; DX = remaining life
    call print_life
    call put_crlf

    ; --- apm_5310 line (APM 1.2 capabilities, informational) ---
.p_5310:
    mov si, s_5310
    call puts
    mov al, [st_5310_state]
    cmp al, 0
    je .p5310_skip
    cmp al, 1
    je .p5310_ok

    mov si, s_err_eq
    call puts
    mov al, [st_5310_err]
    call print_apm_err
    call put_crlf
    jmp .p_disc

.p5310_skip:
    mov si, s_skipped
    call puts
    call put_crlf
    jmp .p_disc

.p5310_ok:
    mov si, s_ok_batt_eq
    call puts
    mov al, [st_5310_batt]
    xor ah, ah
    call print_u16
    mov si, s_caps_eq
    call puts
    mov ax, [st_5310_caps]
    call print_5310_caps
    call put_crlf

    ; --- apm_disc line ---
.p_disc:
    mov si, s_disc
    call puts
    mov al, [st_disc_state]
    cmp al, 0
    je .pdisc_skip
    cmp al, 1
    je .pdisc_ok

    mov si, s_err_eq
    call puts
    mov al, [st_disc_err]
    call print_apm_err
    call put_crlf
    jmp .p_result

.pdisc_skip:
    mov si, s_skipped
    call puts
    call put_crlf
    jmp .p_result

.pdisc_ok:
    mov si, s_disc_ok
    call puts
    call put_crlf

    ; --- result line and exit code ---
.p_result:
    mov si, s_result
    call puts

    cmp byte [st_5300_cf], 0
    jne .res_no_apm
    cmp word [st_5300_sig], 504Dh
    jne .res_badsig
    cmp byte [st_530a_state], 1
    jne .res_530a_err
    cmp byte [st_disc_state], 2
    je .res_disc_err

    ; Check if every returned 530Ah field is unknown (BX=FFFF, CX=FFFF, DX=FFFF).
    cmp word [st_530a_bx], 0FFFFh
    jne .res_pass
    cmp word [st_530a_cx], 0FFFFh
    jne .res_pass
    cmp word [st_530a_dx], 0FFFFh
    jne .res_pass

    mov si, s_res_all_unk
    mov byte [st_exit_code], 2
    jmp .res_finish

.res_pass:
    mov si, s_res_pass
    mov byte [st_exit_code], 0
    jmp .res_finish

.res_no_apm:
    mov si, s_res_no_apm
    mov byte [st_exit_code], 1
    jmp .res_finish

.res_badsig:
    mov si, s_res_badsig
    mov byte [st_exit_code], 1
    jmp .res_finish

.res_530a_err:
    mov si, s_res_530a_err
    mov byte [st_exit_code], 1
    jmp .res_finish

.res_disc_err:
    mov si, s_res_disc_err
    mov byte [st_exit_code], 1

.res_finish:
    call puts
    call put_crlf
    mov ah, 4Ch
    mov al, [st_exit_code]
    int 21h

; ----------------------------------------------------------------------
; INT 15h wrappers (preserve DS, ES, BP; pre-set CF=1)
; ----------------------------------------------------------------------
query_530a:
    mov ax, 530Ah
    mov bx, 0001h
    mov cx, 0FFFFh
    mov dx, 0FFFFh
call_int15:
    push ds
    push es
    push bp
    stc
    int 15h
    pop bp
    pop es
    pop ds
    ret

; ----------------------------------------------------------------------
; Decoders and formatting helpers
; ----------------------------------------------------------------------

; print_ver: AX = BCD major:minor -> "M.m(0xMMmm)" (or "0xXXXX" if non-BCD)
print_ver:
    push ax
    push bx
    mov bx, ax
    ; Validate all 4 nibbles are <= 9
    mov al, bh
    shr al, 1
    shr al, 1
    shr al, 1
    shr al, 1
    cmp al, 9
    ja .raw_only
    mov al, bh
    and al, 0Fh
    cmp al, 9
    ja .raw_only
    mov al, bl
    shr al, 1
    shr al, 1
    shr al, 1
    shr al, 1
    cmp al, 9
    ja .raw_only
    mov al, bl
    and al, 0Fh
    cmp al, 9
    ja .raw_only

    ; Print major BCD (suppress leading zero)
    mov al, bh
    shr al, 1
    shr al, 1
    shr al, 1
    shr al, 1
    test al, al
    jz .maj_lo
    add al, '0'
    call putc
.maj_lo:
    mov al, bh
    and al, 0Fh
    add al, '0'
    call putc

    mov al, '.'
    call putc

    ; Print minor BCD (suppress leading zero)
    mov al, bl
    shr al, 1
    shr al, 1
    shr al, 1
    shr al, 1
    test al, al
    jz .min_lo
    add al, '0'
    call putc
.min_lo:
    mov al, bl
    and al, 0Fh
    add al, '0'
    call putc

    mov al, '('
    call putc
    mov ax, bx
    call print_hex16
    mov al, ')'
    call putc
    jmp .done

.raw_only:
    mov ax, bx
    call print_hex16
.done:
    pop bx
    pop ax
    ret

; print_5300_flags: AX = CX flags from 5300h
print_5300_flags:
    push ax
    push bx
    push dx
    push si
    mov bx, ax
    call print_hex16
    mov al, '('
    call putc
    test bx, bx
    jnz .has_bits
    mov si, s_none
    call puts
    jmp .close
.has_bits:
    xor dl, dl                     ; DL = 0 means first token not printed yet
    test bx, 0001h
    jz .f1
    mov si, s_f_16pm
    call print_pipe_tok
.f1:
    test bx, 0002h
    jz .f2
    mov si, s_f_32pm
    call print_pipe_tok
.f2:
    test bx, 0004h
    jz .f3
    mov si, s_f_idle
    call print_pipe_tok
.f3:
    test bx, 0008h
    jz .f4
    mov si, s_f_pmdis
    call print_pipe_tok
.f4:
    test bx, 0010h
    jz .f5
    mov si, s_f_pmdiseng
    call print_pipe_tok
.f5:
    test bx, 0FFE0h
    jz .close
    mov si, s_rsv
    call print_pipe_tok
.close:
    mov al, ')'
    call putc
    pop si
    pop dx
    pop bx
    pop ax
    ret

; print_ac_status: AL = BH from 530Ah
print_ac_status:
    push ax
    push si
    call print_hex8
    mov al, '('
    call putc
    pop si
    pop ax
    push ax
    push si
    cmp al, 00h
    je .off
    cmp al, 01h
    je .on
    cmp al, 02h
    je .bak
    cmp al, 0FFh
    je .unk
    mov si, s_other
    jmp .emit
.off:
    mov si, s_offline
    jmp .emit
.on:
    mov si, s_online
    jmp .emit
.bak:
    mov si, s_backup
    jmp .emit
.unk:
    mov si, s_unknown
.emit:
    call puts
    mov al, ')'
    call putc
    pop si
    pop ax
    ret

; print_batt_status: AL = BL from 530Ah
print_batt_status:
    push ax
    push si
    call print_hex8
    mov al, '('
    call putc
    pop si
    pop ax
    push ax
    push si
    cmp al, 00h
    je .hi
    cmp al, 01h
    je .lo
    cmp al, 02h
    je .cr
    cmp al, 03h
    je .ch
    cmp al, 04h
    je .np
    cmp al, 0FFh
    je .unk
    mov si, s_other
    jmp .emit
.hi:
    mov si, s_high
    jmp .emit
.lo:
    mov si, s_low
    jmp .emit
.cr:
    mov si, s_critical
    jmp .emit
.ch:
    mov si, s_charging
    jmp .emit
.np:
    mov si, s_not_present
    jmp .emit
.unk:
    mov si, s_unknown
.emit:
    call puts
    mov al, ')'
    call putc
    pop si
    pop ax
    ret

; print_pct: AL = CL from 530Ah
print_pct:
    push ax
    push bx
    push si
    mov bl, al
    cmp bl, 64h                    ; <= 100
    jbe .valid
    cmp bl, 0FFh
    je .unk
    mov si, s_invalid_lp
    call puts
    mov al, bl
    call print_hex8
    mov al, ')'
    call putc
    jmp .done
.valid:
    xor ah, ah
    mov al, bl
    call print_u16
    mov al, '%'
    call putc
    mov al, '('
    call putc
    mov al, bl
    call print_hex8
    mov al, ')'
    call putc
    jmp .done
.unk:
    mov si, s_unknown
    call puts
    mov al, '('
    call putc
    mov al, bl
    call print_hex8
    mov al, ')'
    call putc
.done:
    pop si
    pop bx
    pop ax
    ret

; print_bflag: AL = CH from 530Ah
print_bflag:
    push ax
    push bx
    push dx
    push si
    mov bl, al
    call print_hex8
    mov al, '('
    call putc
    cmp bl, 0FFh
    je .unk
    test bl, bl
    jz .norm
    xor dl, dl
    test bl, 01h
    jz .b1
    mov si, s_high
    call print_pipe_tok
.b1:
    test bl, 02h
    jz .b2
    mov si, s_low
    call print_pipe_tok
.b2:
    test bl, 04h
    jz .b3
    mov si, s_critical
    call print_pipe_tok
.b3:
    test bl, 08h
    jz .b4
    mov si, s_charging
    call print_pipe_tok
.b4:
    test bl, 80h
    jz .b5
    mov si, s_no_battery
    call print_pipe_tok
.b5:
    test bl, 70h
    jz .close
    mov si, s_rsv
    call print_pipe_tok
    jmp .close
.unk:
    mov si, s_unknown
    call puts
    jmp .close
.norm:
    mov si, s_normal
    call puts
.close:
    mov al, ')'
    call putc
    pop si
    pop dx
    pop bx
    pop ax
    ret

; print_life: AX = DX from 530Ah (FFFFh=unknown; bit15=0 sec, bit15=1 min)
print_life:
    push ax
    push bx
    push si
    mov bx, ax
    cmp bx, 0FFFFh
    je .unk
    mov ax, bx
    and ax, 7FFFh
    call print_u16
    test bx, 8000h
    jnz .mins
    mov al, 's'
    jmp .unit
.mins:
    mov al, 'm'
.unit:
    call putc
    mov al, '('
    call putc
    mov ax, bx
    call print_hex16
    mov al, ')'
    call putc
    jmp .done
.unk:
    mov si, s_unknown
    call puts
    mov al, '('
    call putc
    mov ax, bx
    call print_hex16
    mov al, ')'
    call putc
.done:
    pop si
    pop bx
    pop ax
    ret

; print_5310_caps: AX = CX capabilities from 5310h
print_5310_caps:
    push ax
    push bx
    push dx
    push si
    mov bx, ax
    call print_hex16
    mov al, '('
    call putc
    test bx, bx
    jnz .has_bits
    mov si, s_none
    call puts
    jmp .close
.has_bits:
    xor dl, dl
    test bx, 0001h
    jz .c1
    mov si, s_c_gstandby
    call print_pipe_tok
.c1:
    test bx, 0002h
    jz .c2
    mov si, s_c_gsuspend
    call print_pipe_tok
.c2:
    test bx, 0004h
    jz .c3
    mov si, s_c_tstandby
    call print_pipe_tok
.c3:
    test bx, 0008h
    jz .c4
    mov si, s_c_tsuspend
    call print_pipe_tok
.c4:
    test bx, 0010h
    jz .c5
    mov si, s_c_rstandby
    call print_pipe_tok
.c5:
    test bx, 0020h
    jz .c6
    mov si, s_c_rsuspend
    call print_pipe_tok
.c6:
    test bx, 0040h
    jz .c7
    mov si, s_c_pstandby
    call print_pipe_tok
.c7:
    test bx, 0080h
    jz .c8
    mov si, s_c_psuspend
    call print_pipe_tok
.c8:
    test bx, 0FF00h
    jz .close
    mov si, s_rsv
    call print_pipe_tok
.close:
    mov al, ')'
    call putc
    pop si
    pop dx
    pop bx
    pop ax
    ret

; print_apm_err: AL = APM error code -> "0xXX(name)"
print_apm_err:
    push ax
    push bx
    push si
    mov bl, al
    call print_hex8
    mov al, '('
    call putc
    cmp bl, 01h
    je .e01
    cmp bl, 02h
    je .e02
    cmp bl, 03h
    je .e03
    cmp bl, 05h
    je .e05
    cmp bl, 06h
    je .e06
    cmp bl, 07h
    je .e07
    cmp bl, 08h
    je .e08
    cmp bl, 09h
    je .e09
    cmp bl, 0Ah
    je .e0a
    cmp bl, 0Bh
    je .e0b
    cmp bl, 0Ch
    je .e0c
    cmp bl, 60h
    je .e60
    cmp bl, 80h
    je .e80
    cmp bl, 86h
    je .e86
    mov si, s_err_other
    jmp .emit
.e01:
    mov si, s_e_pmdis
    jmp .emit
.e02:
    mov si, s_e_rmconn
    jmp .emit
.e03:
    mov si, s_e_notconn
    jmp .emit
.e05:
    mov si, s_e_pm16conn
    jmp .emit
.e06:
    mov si, s_e_pm16unsupp
    jmp .emit
.e07:
    mov si, s_e_pm32conn
    jmp .emit
.e08:
    mov si, s_e_pm32unsupp
    jmp .emit
.e09:
    mov si, s_e_baddev
    jmp .emit
.e0a:
    mov si, s_e_badparam
    jmp .emit
.e0b:
    mov si, s_e_noteng
    jmp .emit
.e0c:
    mov si, s_e_unsupp
    jmp .emit
.e60:
    mov si, s_e_unable
    jmp .emit
.e80:
    mov si, s_e_noevt
    jmp .emit
.e86:
    mov si, s_e_notpres
.emit:
    call puts
    mov al, ')'
    call putc
    pop si
    pop bx
    pop ax
    ret

; print_pipe_tok: prints '|' if DL != 0, sets DL = 1, prints string at SI
print_pipe_tok:
    push ax
    test dl, dl
    jz .first
    mov al, '|'
    call putc
.first:
    mov dl, 1
    call puts
    pop ax
    ret

; print_u16: prints unsigned AX in decimal (0..65535)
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
    mov al, dl
    add al, '0'
    call putc
    loop .emit_loop
    pop dx
    pop cx
    pop bx
    pop ax
    ret

; print_hex16: prints "0xXXXX" for AX
print_hex16:
    push ax
    push si
    mov si, s_0x
    call puts
    pop si
    pop ax
    push ax
    mov al, ah
    call print_hex8_raw
    pop ax
    call print_hex8_raw
    ret

; print_hex8: prints "0xXX" for AL
print_hex8:
    push ax
    push si
    mov si, s_0x
    call puts
    pop si
    pop ax
print_hex8_raw:
    push ax
    shr al, 1
    shr al, 1
    shr al, 1
    shr al, 1
    call print_nibble
    pop ax
    push ax
    call print_nibble
    pop ax
    ret

print_nibble:
    and al, 0Fh
    cmp al, 10
    jb .dig
    add al, 'A' - '0' - 10
.dig:
    add al, '0'
    jmp putc

put_crlf:
    push si
    mov si, s_crlf
    call puts
    pop si
    ret

; puts: write NUL-terminated string at SI to DOS stdout (handle 1)
puts:
    push ax
    push bx
    push cx
    push dx
    push si
    mov dx, si
    xor cx, cx
.len:
    cmp byte [si], 0
    je .write
    inc si
    inc cx
    jmp .len
.write:
    test cx, cx
    jz .done
    mov ah, 40h
    mov bx, 1
    int 21h
.done:
    pop si
    pop dx
    pop cx
    pop bx
    pop ax
    ret

; putc: write AL to DOS stdout (handle 1)
putc:
    push ax
    push bx
    push cx
    push dx
    mov [ch_buf], al
    mov ah, 40h
    mov bx, 1
    mov cx, 1
    mov dx, ch_buf
    int 21h
    pop dx
    pop cx
    pop bx
    pop ax
    ret

; ----------------------------------------------------------------------
; State and strings
; ----------------------------------------------------------------------
ch_buf          db 0

st_5300_cf      db 0
st_5300_err     db 0
st_5300_ver     dw 0
st_5300_sig     dw 0
st_5300_flags   dw 0

st_pre_tried    db 0
st_pre_err      db 0

st_conn_state   db 0
st_conn_err     db 0

st_drv_state    db 0
st_drv_ver      dw 0
st_drv_err      db 0

st_530a_state   db 0
st_530a_att     db 0
st_530a_err     db 0
st_530a_bx      dw 0
st_530a_cx      dw 0
st_530a_dx      dw 0

st_5310_state   db 0
st_5310_err     db 0
st_5310_batt    db 0
st_5310_caps    dw 0

st_disc_state   db 0
st_disc_err     db 0

st_exit_code    db 1

s_banner        db 'Glass9x APM DOS Probe (G9XAPM.COM)',13,10,0
s_crlf          db 13,10,0
s_0x            db '0x',0

s_5300          db 'apm_5300: ',0
s_ok_ver        db 'ok ver=',0
s_sig_pm        db ' sig=PM(0x504D)',0
s_flags_eq      db ' flags=',0
s_err_eq        db 'err=',0
s_sig_eq        db ' sig=',0
s_badsig_ver    db 'bad_sig ver=',0

s_530a_pre      db 'apm_530a_pre: err=',0

s_conn          db 'apm_conn: ',0
s_skipped       db 'skipped',0
s_not_needed    db 'not_needed',0
s_opened        db 'opened(5301=ok)',0
s_existing_lp   db 'existing(err=',0
s_failed_lp     db 'failed(err=',0
s_drvver_eq     db ' drvver=',0
s_drvver_err    db ' drvver=err(',0

s_530a          db 'apm_530a: ',0
s_ok_bx1_att    db 'ok bx=0x0001 attempts=',0
s_bx1_att       db ' bx=0x0001 attempts=',0
s_ind_ac        db '  ac=',0
s_sp_batt       db ' batt=',0
s_sp_pct        db ' pct=',0
s_ind_bflag     db '  bflag=',0
s_sp_life       db ' life=',0

s_5310          db 'apm_5310: ',0
s_ok_batt_eq    db 'ok batt=',0
s_caps_eq       db ' caps=',0

s_disc          db 'apm_disc: ',0
s_disc_ok       db 'ok(5304=ok)',0

s_result        db 'result: ',0
s_res_pass      db 'PASS',0
s_res_all_unk   db 'PASS(all_unknown)',0
s_res_no_apm    db 'FAIL(no_apm)',0
s_res_badsig    db 'FAIL(bad_sig)',0
s_res_530a_err  db 'FAIL(530a_err)',0
s_res_disc_err  db 'FAIL(disc_err)',0

s_none          db 'none',0
s_normal        db 'normal',0
s_unknown       db 'unknown',0
s_other         db 'other',0
s_invalid_lp    db 'invalid(',0
s_rsv           db 'rsv',0

s_f_16pm        db '16pm',0
s_f_32pm        db '32pm',0
s_f_idle        db 'idle_slows',0
s_f_pmdis       db 'pm_disabled',0
s_f_pmdiseng    db 'pm_disengaged',0

s_offline       db 'offline',0
s_online        db 'online',0
s_backup        db 'backup',0

s_high          db 'high',0
s_low           db 'low',0
s_critical      db 'critical',0
s_charging      db 'charging',0
s_not_present   db 'not_present',0
s_no_battery    db 'no_battery',0

s_c_gstandby    db 'gstandby',0
s_c_gsuspend    db 'gsuspend',0
s_c_tstandby    db 'tstandby',0
s_c_tsuspend    db 'tsuspend',0
s_c_rstandby    db 'rstandby',0
s_c_rsuspend    db 'rsuspend',0
s_c_pstandby    db 'pstandby',0
s_c_psuspend    db 'psuspend',0

s_e_pmdis       db 'pm_disabled',0
s_e_rmconn      db 'rm_connected',0
s_e_notconn     db 'not_connected',0
s_e_pm16conn    db 'pm16_connected',0
s_e_pm16unsupp  db 'pm16_unsupp',0
s_e_pm32conn    db 'pm32_connected',0
s_e_pm32unsupp  db 'pm32_unsupp',0
s_e_baddev      db 'bad_dev',0
s_e_badparam    db 'bad_param',0
s_e_noteng      db 'not_engaged',0
s_e_unsupp      db 'unsupported',0
s_e_unable      db 'unable_state',0
s_e_noevt       db 'no_events',0
s_e_notpres     db 'not_present',0
s_err_other     db 'err',0
