# Windows 9x SMC telemetry viewer (`G9XSMC.EXE`)

Read-only native Windows 9x (Win95 OSR2 i486 floor, PE subsystem 4.0, no CRT) GUI monitor for battery, temperature, fan, temperature-band and Win9x power-transition visibility backed by the AuroraCsm `G9SM` record in guest BIOS memory. It targets Windows 95 OSR2, Windows 98 FE, Windows 98 SE and Windows Me, writes no files, registry keys, SMC keys or fan targets, plays no audio, performs no automatic shutdown and never fakes sleep. On verified Win9x AuroraCsm hosts only (and suppressible via `/nomarkers`), it emits fixed, non-sensitive ASCII transition markers on COM1 (`0x3F8`) for lab verification.

## Failure modes (documented before implementation)

- **Unreadable address**: `IsBadReadPtr(0x000FD000, 32)` fails (for example, unmapped memory or a non-9x kernel). The viewer never dereferences the block, clears all rows to `Unavailable`, and shows `UNAVAILABLE: Memory unreadable`.
- **Missing provider / wrong signature**: Bytes `0..3` are not ASCII `G9SM`. Shown as `UNAVAILABLE: No signature` with all rows `Unavailable`.
- **Schema mismatch**: `version != 1`, `size != 32`, undefined validity bits (`10..15`) set, or reserved bytes `28..31` non-zero. The snapshot is rejected (`Bad version`, `Bad size`, `Bad valid mask`, or `Nonzero reserved`) and all rows show `Unavailable`.
- **Uninitialized or torn snapshot**: `sequence == 0` (`Sequence is zero`) or odd/changing sequence across 8 bounded volatile retries (`Snapshot unstable`). The snapshot is rejected and all rows show `Unavailable`.
- **No valid telemetry fields**: Header and sequence are valid, but `validity == 0` (for example after an Aura SMC transport failure where `PollLegacyPower` keeps advancing `sequence` with `valid == 0`). Shown as `UNAVAILABLE: No valid fields` (or `NO FIELDS (THERMAL GUARD HELD)` if a workload guard was latched beforehand), never `LIVE`.
- **Out-of-range field**: A field whose validity bit is set falls outside its accepted range. The raw value is suppressed and replaced with `Invalid`, and the status banner shows `RANGE ERROR` (or `STALE + RANGE ERROR`).
- **Unconfirmed initial or resumed sample**: Before a second distinct sequence number is observed (at startup or immediately after a Win9x resume broadcast), the banner shows `WAITING: Initial sample` or `WAITING: Resumed sample` rather than claiming `LIVE`.
- **Stale / frozen provider**: Valid block whose sequence number does not change for `>= 10s`. The banner switches to `STALE: Unchanged <N>s` (or `STALE (<N>s) + THERMAL GUARD HELD`), valid rows are tagged `[STALE]`, and the fallback tray icon is removed. Wrap-safe `GetTickCount()` arithmetic latches staleness once reached.
- **False stale or stalled timer across Win9x resume**: A suspend/standby pause exceeding `10s` would trip `STALE` on the first post-resume poll before AuroraCsm's 2-second poll advances `seq`, and Win9x can delay/stop timers across suspend. On `PBT_APMRESUMESUSPEND`, `PBT_APMRESUMESTANDBY`, `PBT_APMRESUMECRITICAL` and `PBT_APMRESUMEAUTOMATIC`, the viewer re-arms the 2s `WM_TIMER`, re-baselines the staleness grace window once per wake, clears `seen_advance` into `WAITING: Resumed sample`, and immediately re-polls. Repeated back-to-back resume broadcasts (`PBT_APMRESUMEAUTOMATIC` + `PBT_APMRESUMESUSPEND`) do not reset the grace clock a second time, so a truly frozen provider still trips `STALE` at `>= 10s`.
- **Suspend query / denial / disconnect transitions**: `PBT_APMQUERYSUSPEND`, `PBT_APMQUERYSTANDBY`, `PBT_APMQUERYSUSPENDFAILED`, `PBT_APMQUERYSTANDBYFAILED`, `PBT_APMSUSPEND`, `PBT_APMSTANDBY`, `PBT_APMPOWERSTATUSCHANGE`, `PBT_APMBATTERYLOW` and SMC AC/charging/provider transitions are tracked and shown in the `Power / APM` row without vetoing Windows broadcasts or faking sleep. `WM_ENDSESSION` (`DestroyWindow` -> `KillTimer` -> `RemoveBattery` -> `PostQuitMessage`) ensures clean logoff/shutdown.
- **Temperature bands.** The monitor flags high temperature at 85 °C and very high at 95 °C, with a hold down to 80 °C. The G9SM v1 block has no field for the firmware delay. Check the firmware log for the actual workload guard.
- **Low / critical battery warning without blocking, audio or forced shutdown**: Mirrors `AuroraCsmBios.c` APM thresholds (`<= 15%` low, `<= 5%` critical) when on battery, when external power is absent/not charging, when charge drops despite `ext_pwr=1` + `charging=1` (low-power adapter deficit), or when `PBT_APMBATTERYLOW` / Win32 `BatteryFlag` (`0x02`/`0x04`) reports low/critical. Surfaced strictly through non-blocking visuals (banner, `Battery` row `[LOW]`/`[CRITICAL]`, taskbar title cue, fallback tray tooltip when active, and fixed markers) — never `MessageBox`, never audio, never `ExitWindowsEx`.
- **Unsafe port I/O on non-Aurora or NT/Wine hosts**: Ring-3 `outb 0x3F8` faults (`#GP`) on Windows NT/Wine and would perturb physical COM1 hardware on non-Aurora Win9x PCs. Fixed `[G9SMC]` serial markers are emitted ONLY when `/nomarkers` is absent, `GetVersionExA` confirms Windows 9x (`platform=1, major=4`), and read-only `IsBadReadPtr` checks verify an AuroraCsm BIOS banner (`0x000FE000`) or Aurora RSDP (`0x000E0000`). Only compile-time fixed transition literals are emitted — never continuous per-poll output or user/machine identifiers.
- **Duplicate instances or native battery-meter conflict**: A second launch restores and focuses the existing `Glass9xSmcMonitor` window and exits cleanly so tray icon `uID=1` is never contested. The fallback tray icon is suppressed whenever `GetSystemPowerStatus` reports a valid native battery percentage, preserving `SYSTRAY.EXE` and Windows Power Management controls.
- **Partial telemetry**: Live updating block with a strict subset of bits `0..9` set. Banner shows `LIVE (PARTIAL)` in warning yellow (unless superseded by a higher-severity battery or temperature warning); unset fields show `Unavailable`.
- **Scope limits**: Display and transition visibility only. Does not control fans, write SMC/APM/ACPI state, assume lid sensors (not exposed by firmware), log to disk, play audio, force shutdown, fake sleep, or replace the native `SYSTRAY.EXE` / `VPOWERD` battery meter.

## Why real suspend is currently prevented (firmware interface audit)

Inspecting the AuroraCsm (`mu`) and Aura (`aura`) firmware sources confirms that real suspend/standby is blocked across all three firmware layers; guest tools must not fake sleep:

1. **APM BIOS (`AuroraCsmBios.c`, `BiosApm`)**:
   - `INT 15h AX=5310h` (Get Capabilities) returns `BX=0x0001` (1 battery) and `CX=0x0000` (zero standby, zero suspend, zero timer/ring/PCMCIA wake capabilities).
   - `INT 15h AX=5307h` (Set Power State) accepts only `BX=1, CX=3` (Power Off -> `CSM_EXIT_SHUTDOWN`) and `CX=0` (Ready); any Standby (`CX=1`) or Suspend (`CX=2`) returns APM error `0x60` (`Unable to enter requested state`).
   - `INT 15h AX=530Bh` (Get PM Event) emits only event `0x0006` (Power Status Change) and never generates standby/suspend/resume/critical-suspend notifications.
2. **ACPI tables & PM1 (`AuroraCsmDsdt.asl`, `AuroraCsmAcpi.c`, `AuroraCsmDevices.c`)**:
   - DSDT defines only `_S0` and `_S5` (no `_S1`, `_S3` or `_S4` sleep packages, no `PNP0C0A` battery, no `ACPI0003` AC adapter, no `PNP0C0D` lid device, no `PNP0C0E` sleep button).
   - `AcpiPmWrite` (`PM1a_CNT` at `0x604`) acts only on `SLP_EN` with `SLP_TYP == 5` (`CSM_EXIT_SHUTDOWN`); all other sleep types are ignored, `FACS.FirmwareWakingVector` is never used, and no wake sources (`PM1_STS`/`GPE0_STS`/RTC/PS2/lid) are wired to resume a suspended VM.
3. **AuroraCsm host loop & Aura EL2 service (`AuroraCsmCore.c`, `AuroraCsmUefiHost.c`, `hv_csm_smc.c`)**:
   - `CsmMachineRun` has only active/HLT execution and terminal exits (`CSM_EXIT_SHUTDOWN`/`REBOOT`/`USER_ESC`) with no x86 device quiesce/restore or resume-vector lifecycle.
   - `hv_csm_smc.c` (`AURORA_CSM_CTL_OP_POWER` = op 4, `OP_POWER_CLOSE` = op 5) exposes only read-only battery/temperature/fan telemetry and no CSM HVC for ARM64 SoC sleep, display/DCP suspend/resume, or lid switch state (`MSLD`/`MBSW`).

## Windows 95, 98, 98 SE and Me compatibility

- **Legacy BIOS mapping (`0x000FD000`)**: Windows 95 (`4.00`), Windows 98 FE (`4.10.1998`), Windows 98 SE (`4.10.2222A`) and Windows Me (`4.90.3000`) all map physical `0x000F0000..0x000FFFFF` readable in Ring 3. `IsBadReadPtr` prevents faults if that mapping is absent.
- **Independent of APM vs ACPI**: On Windows 98, 98 SE and Me, the native `SYSTRAY.EXE` battery icon depends on `VPOWERD` (APM mode via `SETUP /p i`, or ACPI mode if firmware exposes `PNP0C0A`/`ACPI0003`). `G9XSMC.EXE` reads `G9SM` directly from `0x000FD000`, so thermal, fan, temperature-band and low-battery visibility stay available in both APM and ACPI installations.
- **Display and metrics**: Fixed `420x332` client area sized through `AdjustWindowRectEx` and centered on the primary monitor via `SM_CXSCREEN`/`SM_CYSCREEN`, fitting 640x480 16-color VGA (strict VGA-16 palette, 7-bit ASCII text) with taskbar headroom as well as higher-color VBE/SVGA modes and Win98/Me title-bar metrics.

## Memory ABI (`0x000FD000`, 32 bytes, little-endian)

Located at AuroraCsm `BIOS ROM + 0xD000` (linear `0x000FD000` in Windows 9x's legacy BIOS mapping).

| Offset | Type | Valid bit | Field | Accepted values / range |
| --- | --- | --- | --- | --- |
| `0` | `u32` | — | Magic | ASCII `G9SM` (`47 39 53 4D`, LE `0x4D533947`) |
| `4` | `u8` | — | Version | `1` |
| `5` | `u8` | — | Size | `32` |
| `6` | `u16` | — | Validity mask | Bits `0..9`; bits `10..15` must be `0` |
| `8` | `u32` | — | Sequence | Even, non-zero when stable (odd during update) |
| `12` | `u8` | Bit 0 (`0x0001`) | Battery percent | `0..100` |
| `13` | `u8` | Bit 1 (`0x0002`) | On external power | `0` (No) or `1` (Yes) |
| `14` | `u8` | Bit 2 (`0x0004`) | Charging | `0` (No) or `1` (Yes) |
| `15` | `u8` | Bit 3 (`0x0008`) | Fan policy | `0`=Unknown, `1`=Automatic, `2`=Boost |
| `16` | `i16` | Bit 4 (`0x0010`) | SoC temperature | `-400..1500` deci-°C (`-40.0..150.0 C`) |
| `18` | `i16` | Bit 5 (`0x0020`) | Battery temperature | `-400..1000` deci-°C (`-40.0..100.0 C`) |
| `20` | `u16` | Bit 6 (`0x0040`) | Fan 0 RPM | `0..20000` |
| `22` | `u16` | Bit 7 (`0x0080`) | Fan 1 RPM | `0..20000` |
| `24` | `u16` | Bit 8 (`0x0100`) | Fan 0 max RPM | `1..20000` |
| `26` | `u16` | Bit 9 (`0x0200`) | Fan 1 max RPM | `1..20000` |
| `28` | `u8[4]` | — | Reserved | Must be `0` |

## Validation and refresh

- Polls every `2000 ms` via a Win32 timer (`SetTimer`), at window creation (`WM_CREATE`), and on Win9x power broadcasts (`WM_POWERBROADCAST`: status change, battery low, suspend/standby query/denial/entry, and critical/suspend/standby/automatic resume).
- Seqlock read: probes readability with `IsBadReadPtr`, then reads `seq` before, copies all 32 bytes with volatile byte loads separated by compiler memory barriers, and reads `seq` after. Accepts only when `seq_before == seq_mid == seq_after`, non-zero, and even (up to 8 retries).
- Staleness and resume: tracks the `GetTickCount()` timestamp of the last `seq` change (wrap-safe, latched once stale). Unchanged `seq` for `>= 10000 ms` marks the display stale. Resume broadcasts re-arm the 2s timer and grant a single fresh `10000 ms` confirmation window (`WAITING: Resumed sample`) without clearing staleness on repeated back-to-back resume events. Any block-level read/schema/sequence failure immediately resets tracking and clears displayed readings (retaining held temperature-band visibility only across transient `ST_UNSTABLE`, `Valid == 0` or `STALE` conditions).
- UI fits `640x480` 16-color VGA (`420x332` client area, exact VGA-16 palette colors, 7-bit ASCII text, 10 rows including `Temperature band` and `Power / APM`).

## Fixed lab markers (`[G9SMC]`)

When `/nomarkers` is not passed, `GetVersionExA` reports Windows 9x (`platform=1, major=4`), and read-only BIOS memory checks confirm AuroraCsm (`0x000FE000` `"Aurora CSM"` or `0x000E0000` Aurora RSDP), `G9XSMC.EXE` writes compile-time fixed ASCII lines to COM1 (`0x3F8`) strictly on state transitions:

- `[G9SMC] state=waiting|resumed_wait|live|partial|stale|range_err|unavail`
- `[G9SMC] ac=online|offline|na` and `[G9SMC] chg=yes|draining|no|na`
- `[G9SMC] batt=ok|low|critical|na`
- `[G9SMC] thermal_band=off|uncertain|high|very_high|held_high|held_very_high|na` and `[G9SMC] fans=zero_while_hot|ok`
- `[G9SMC] tray=native_ok|fallback_on|off`
- `[G9SMC] pbt=status|battery_low|query_suspend|query_standby|query_suspend_failed|query_standby_failed|suspend|standby|resume_critical|resume_suspend|resume_standby|resume_auto|other`
- `[G9SMC] exit=endsession|close`

No continuous per-poll output and no machine, disk, network or user identifiers are emitted. On Windows NT/Wine or non-Aurora Win9x hosts, `outb 0x3F8` is never executed.

## Battery indicator

With Explorer running, the monitor displays an SMC battery icon only when Windows reports no battery, returns an unknown percentage or fails `GetSystemPowerStatus`. The tooltip shows charge percentage plus `LOW`, `CRITICAL`, `charging` or `AC` when available. Click the battery to restore the monitor. The icon goes away on stale or invalid samples, a working native percentage or monitor exit. The monitor does not change power policy, fan targets, audio state or the value returned by the Windows power API.

## Build and verify

~~~sh
make -C drivers/smc verify
~~~

To build into a private output path without touching `build/`:

~~~sh
make -C drivers/smc OUT=/path/to/scratch/G9XSMC.EXE all verify
~~~

Outputs `../../build/G9XSMC.EXE` (by default) using `i686-w64-mingw32-gcc` with `-march=i486`, `-nostdlib`, `--no-insert-timestamp`, and PE subsystem `4.0`. `make verify` checks `pei-i386` format, non-zero `BaseOfData`, OS/Subsystem version `4.0`, `Windows GUI` subsystem, imports restricted to Windows 95 OSR2 symbols from `GDI32.dll`, `KERNEL32.dll`, `SHELL32.dll` and `USER32.dll`, and zero non-i486 instructions.

## Repeatable guest replay per OS

Use disposable disk copies with internal Mac storage inaccessible and an AuroraCsm build with `G9SM` telemetry (`CSM_SMC=1`). Record the Glass9x commit, firmware revision, board, OS edition/build, power mode (APM or ACPI), and SHA-256 of `G9XSMC.EXE`.

- **Windows 95 OSR2 (`4.00.1111`)**: Stage `G9XSMC.EXE` into `C:\G9X\G9XSMC.EXE`, launch from Explorer or `Start -> Run`, confirm transition from `WAITING: Initial sample` to `LIVE` with advancing `Seq:`, `Temperature band: Off (<85.0 C)`, `Power / APM: Win32 ok | Suspend N/A`, `[G9SMC] state=live` and `[G9SMC] tray=native_ok` in serial output, and confirm closing `G9XSMC.EXE` leaves the native `SYSTRAY.EXE` battery meter running.
- **Windows 98 FE (`4.10.1998`) and Windows 98 SE (`4.10.2222A`)**: Launch `C:\G9X\G9XSMC.EXE` on both APM-installed (`SETUP /p i`) and default ACPI-installed guests. Verify `0x000FD000` is readable, `Seq:` advances to `LIVE`, values agree with `tools/g9xapm` (`C:\G9X\APMWIN.TXT`), synthetic AC-disconnect / low-battery / hot-SoC / frozen-`seq` lab transitions emit the expected `[G9SMC]` markers, and Windows shuts down cleanly while `G9XSMC.EXE` is open (`WM_ENDSESSION` -> `[G9SMC] exit=endsession`).
- **Windows Me (`4.90.3000`)**: Launch `C:\G9X\G9XSMC.EXE` on disposable Windows Me media (APM or ACPI mode). Verify `LIVE` banner, valid `0x03FF` fields, agreement with `G9XAPM.EXE`, `[G9SMC]` markers, and clean Windows shutdown while open.

## Qualification limits

The previous 98 SE and Me tests ran the monitor against synthetic G9SM samples, the fallback icon was tested on 95 with APM intentionally disabled, and separate J516c runs on 98 SE and Me recorded physical temperatures and both fan speeds (see the [test record](../../docs/j516c-win9x.md)). The P0 power-transition, temperature-band, low-battery and fixed-marker updates are verified by isolated cross-builds and host-emulation scenario replays; on-guest Win95/98 SE/Me lab runs and physical J516c hardware runs remain to be executed by the parent workflow. Real suspend remains blocked in firmware (see above).
