# Windows 9x SMC telemetry viewer (`G9XSMC.EXE`)

Read-only native Windows 9x (Win95 OSR2 i486 floor, PE subsystem 4.0, no CRT) GUI monitor for battery, temperature and fan telemetry published by AuroraCsm into guest BIOS memory. It targets Windows 95 OSR2, Windows 98 FE, Windows 98 SE and Windows Me, performs no port I/O, no memory writes, no logging and stores no settings.

## Failure modes

- **Unreadable address**: `IsBadReadPtr(0x000FD000, 32)` fails (for example, unmapped memory or a non-9x kernel). The viewer never dereferences the block, clears all rows to `Unavailable`, and shows `UNAVAILABLE: Memory unreadable`.
- **Missing provider / wrong signature**: Bytes `0..3` are not ASCII `G9SM`. Shown as `UNAVAILABLE: No signature` with all rows `Unavailable`.
- **Schema mismatch**: `version != 1`, `size != 32`, undefined validity bits (`10..15`) set, or reserved bytes `28..31` non-zero. The snapshot is rejected (`Bad version`, `Bad size`, `Bad valid mask`, or `Nonzero reserved`) and all rows show `Unavailable`.
- **Uninitialized or torn snapshot**: `sequence == 0` (`Sequence is zero`) or odd/changing sequence across 8 bounded volatile retries (`Snapshot unstable`). The snapshot is rejected and all rows show `Unavailable`.
- **No valid telemetry fields**: Header and sequence are valid, but `validity == 0`. Shown as `UNAVAILABLE: No valid fields` (never `LIVE`).
- **Out-of-range field**: A field whose validity bit is set falls outside its accepted range. The raw value is suppressed and replaced with `Invalid`, and the status banner shows `RANGE ERROR` (or `STALE + RANGE ERROR`).
- **Unconfirmed initial sample**: Before a second distinct sequence number is observed, the banner shows `WAITING: Initial sample` rather than claiming `LIVE`.
- **Stale / frozen provider**: Valid block whose sequence number does not change for `>= 10s`. The banner switches to `STALE: Unchanged <N>s` and valid rows are tagged `[STALE]`.
- **Partial telemetry**: Live updating block with a strict subset of bits `0..9` set. Banner shows `LIVE (PARTIAL)` in warning yellow; unset fields show `Unavailable`.
- **Shutdown / power transitions**: Handles `WM_ENDSESSION` (`DestroyWindow` -> `KillTimer` -> `PostQuitMessage`) for clean logoff/shutdown on Windows 95, 98, 98 SE and Me, and immediately refreshes on `WM_POWERBROADCAST` (`PBT_APMPOWERSTATUSCHANGE`, `PBT_APMRESUMESUSPEND`, `PBT_APMRESUMEAUTOMATIC`) while delegating query/default handling to `DefWindowProcA`.
- **Scope limits**: Display only. Does not control fans, write SMC/APM/ACPI state, log to disk, or replace the native `SYSTRAY.EXE` / `VPOWERD` battery meter.

## Windows 95, 98, 98 SE and Me compatibility

- **Legacy BIOS mapping (`0x000FD000`)**: Windows 95 (`4.00`), Windows 98 FE (`4.10.1998`), Windows 98 SE (`4.10.2222A`) and Windows Me (`4.90.3000`) all map physical `0x000F0000..0x000FFFFF` readable in Ring 3. `IsBadReadPtr` prevents faults if that mapping is absent.
- **Independent of APM vs ACPI**: On Windows 98, 98 SE and Me, the native `SYSTRAY.EXE` battery icon depends on `VPOWERD` (APM mode via `SETUP /p i`, or ACPI mode if firmware exposes `PNP0C0A`/`ACPI0003`). `G9XSMC.EXE` reads `G9SM` directly from `0x000FD000`, so thermal, fan and battery readouts stay available in both APM and ACPI installations.
- **Display and metrics**: Fixed `404x284` client area sized through `AdjustWindowRectEx` and centered on the primary monitor via `SM_CXSCREEN`/`SM_CYSCREEN`, fitting 640x480 16-color VGA as well as higher-color VBE/SVGA modes and Win98/Me title-bar metrics.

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

- Polls every `2000 ms` via a Win32 timer (`SetTimer`), at window creation (`WM_CREATE`), and on power-status/resume broadcasts (`WM_POWERBROADCAST`).
- Seqlock read: probes readability with `IsBadReadPtr`, then reads `seq` before, copies all 32 bytes with volatile byte loads separated by compiler memory barriers, and reads `seq` after. Accepts only when `seq_before == seq_mid == seq_after`, non-zero, and even (up to 8 retries).
- Staleness: tracks the `GetTickCount()` timestamp of the last `seq` change (wrap-safe, latched once stale). Unchanged `seq` for `>= 10000 ms` marks the display stale. Any block-level read/schema/sequence failure immediately resets tracking and clears all displayed readings.
- UI fits `640x480` 16-color VGA (`404x284` client area, exact VGA-16 palette colors, 7-bit ASCII text).

## Battery indicator

With Explorer running, the monitor displays an SMC battery icon when Windows reports no battery, returns an unknown percentage or fails the power query. The tooltip shows charge and charging state when available. Click the battery to restore the monitor. The icon goes away on stale or invalid samples, a working native percentage or monitor exit. The monitor does not change power policy, fan targets or the value returned by the Windows power API.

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

- **Windows 95 OSR2 (`4.00.1111`)**: Stage `G9XSMC.EXE` into `C:\G9X\G9XSMC.EXE`, launch from Explorer or `Start -> Run`, confirm transition from `WAITING: Initial sample` to `LIVE` with advancing `Seq:` and valid `0x03FF` rows, and confirm closing `G9XSMC.EXE` leaves the native `SYSTRAY.EXE` battery meter running.
- **Windows 98 FE (`4.10.1998`) and Windows 98 SE (`4.10.2222A`)**: Launch `C:\G9X\G9XSMC.EXE` on both APM-installed (`SETUP /p i`) and default ACPI-installed guests. Verify `0x000FD000` is readable, `Seq:` advances to `LIVE`, values agree with `tools/g9xapm` (`C:\G9X\APMWIN.TXT`), and Windows shuts down cleanly while `G9XSMC.EXE` is open (`WM_ENDSESSION`).
- **Windows Me (`4.90.3000`)**: Launch `C:\G9X\G9XSMC.EXE` on disposable Windows Me media (APM or ACPI mode). Verify `LIVE` banner, valid `0x03FF` fields, agreement with `G9XAPM.EXE`, and clean Windows shutdown while open.

## Qualification limits

The 98 SE and Me tests ran the monitor against synthetic G9SM samples. The fallback icon appeared on the 95 desktop with APM intentionally disabled. Separate J516c runs on 98 SE and Me recorded physical temperatures and both fan speeds. Suspend and sustained thermal behavior remain untested. See the [test record](../../docs/j516c-win9x.md).
