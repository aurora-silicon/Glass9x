# Glass9x APM Acceptance Tools (`G9XAPM.EXE` and `G9XAPM.COM`)

Repeatable, read-only Windows 9x (Windows 95 OSR2, Windows 98 FE, Windows 98 SE and Windows Me) and DOS acceptance probes for standard APM BIOS bring-up in Glass9x. Both tools perform **no power actions** (never suspend, standby, shutdown, enable/disable, or engage/disengage power management) and produce short, deterministic, non-sensitive 7-bit ASCII reports.

- **`../../build/G9XAPM.EXE`**: Native Windows 95 OSR2 i486 PE32 executable (no CRT, GUI subsystem `4.0`, zero windows/dialogs, compatible with Windows 95, 98, 98 SE and Me). Records OS edition/build (`os:`) and shell/tray presence (`shell: explorer=... systray=...`), resolves `KERNEL32!GetSystemPowerStatus` dynamically, polls 3 times spaced 3 seconds apart without disrupting the UI, cross-checks against the AuroraCsm `G9SM` block at `0x000FD000` (including thermal/fan/workload-guard visibility, power transitions and low-battery/staleness alerts), writes `C:\G9X\APMWIN.TXT`, and on verified Win9x AuroraCsm hosts only (suppressible via `/nomarkers`) emits fixed `[G9APM]` ASCII markers on COM1 (`0x3F8`) for lab verification.
- **`../../build/G9XAPM.COM`**: 16-bit NASM DOS `.COM` probe. Queries `INT 15h AX=5300h` (APM installation check), `INT 15h AX=530Ah BX=0001h` (get power status for all APM devices), and when APM `>= 1.2` also performs a non-fatal read-only `INT 15h AX=5310h BX=0000h` (APM 1.2 Get Capabilities) to confirm standby/suspend/wake support without triggering any power transition. Negotiates a real-mode APM connection (`5301h`, plus `530Eh` driver version when APM >= 1.1) only if `530Ah` reports `AH=03h` (interface not connected), disconnects (`5304h`) **only if this tool opened the connection**, and prints the report to DOS stdout. Never calls `530Bh` (Get PM Event) because doing so consumes `ApmPowerChanged` and would steal notifications from `VPOWERD`.

## Failure modes (designed before implementation)

### `G9XAPM.EXE` (Windows 9x native Win32 probe)

1. **Windows 95 PE loader rejection or missing runtime**:
   - *Risk*: Subsystem/OS version > `4.0`, zero `BaseOfData` (no `.data` section), CRT DLL dependency (`MSVCRT.DLL`), i586/i686 opcodes (`CMOV`, `SSE`, `MMX`), or Win98/NT-only imports prevent launch on stock Windows 95 OSR2.
   - *Handling*: Built with `i686-w64-mingw32-gcc -march=i486 -mtune=i586 -mno-sse -mno-mmx -nostdlib`, subsystem `windows:4.0`, OS version `4.0`, `--no-insert-timestamp`, an initialized writable `.data` anchor, and only core Windows 95 exports from `KERNEL32.dll` and `USER32.dll`. Verified by `make verify`.
2. **UI disruption during polling**:
   - *Risk*: Console subsystem flashes a DOS box and steals focus; modal message boxes stall unattended runs; GUI subsystem without a message queue leaves the Explorer `IDC_APPSTARTING` wait cursor visible for the entire 6-second run.
   - *Handling*: Uses GUI subsystem with zero windows and zero dialogs, calls `PeekMessageA(&msg, NULL, 0, 0, PM_NOREMOVE)` once at startup to clear the startup hourglass immediately, and uses `Sleep(3000)` between polls.
3. **`GetSystemPowerStatus` API unavailable**:
   - *Risk*: Static import crashes at load time if the symbol is absent; naive probes confuse a missing API with `unknown` field values.
   - *Handling*: Dynamically resolves `GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "GetSystemPowerStatus")`. When absent, logs `api: unavailable`, records `GetLastError()`, still collects `G9SM` cross-check data, writes `C:\G9X\APMWIN.TXT`, and exits with code `2`.
4. **`GetSystemPowerStatus` returns `FALSE` (`0`)**:
   - *Risk*: Ignoring the return value causes uninitialized or zeroed fields to be reported as `0%` battery / `AC offline` / `0s` life.
   - *Handling*: Checks return value on every poll, captures `GetLastError()` immediately, suppresses field decoding when `ret=0`, writes `win32: ret=0 err=<N>`, and exits with code `3`.
5. **`GetSystemPowerStatus` returns `TRUE` (`1`) with unknown, untouched, or out-of-range fields**:
   - *Risk*: `0xFF` (`255`) decoded as `255%` or all battery flag bits set; `0xFFFFFFFF` printed as `4294967295s`; untouched output bytes read as `0`; out-of-spec values (`pct` in `101..254`, `ACLineStatus` in `2..254`, reserved flag bits `0x70`) silently masked.
   - *Handling*: Pre-fills `SYSTEM_POWER_STATUS` with unknown sentinels (`0xFF` / `0xFFFFFFFF`, `Reserved1 = 0`) before every call. Checks `0xFF` / `0xFFFFFFFF` before bitmask decoding. Emits raw values alongside decoded labels for out-of-range/reserved fields. Distinguishes `result: PASS` (exit `0`, at least one valid known field) from `result: ALL_UNKNOWN` (exit `4`, all polls returned `ret=1` with zero known fields).
6. **False `xcheck=match` on Windows 98 / 98 SE / Me ACPI guests (or broken APM) reporting `no_battery` / missing battery telemetry**:
   - *Risk*: When Windows 98, 98 SE or Me installs in ACPI mode against an AuroraCsm DSDT that exposes ACPI tables without `PNP0C0A` (battery) or `ACPI0003` (AC adapter), `VPOWERD` bypasses APM BIOS and `GetSystemPowerStatus()` typically returns `ret=1`, `ac=online(1)`, `flags=0x80(no_battery)`, `pct=unknown(255)`. Comparing only `ACLineStatus` against `G9SM.ext_pwr` while skipping `pct`/`chg` would falsely report `xcheck=match`.
   - *Handling*: When `G9SM` reports a valid battery (`0..100%`) and Win32 sets `no_battery` (`flags & 0x80`, `flags != 0xFF`), `xcheck` reports `mismatch (... batt=no_battery)`. When `G9SM` reports a valid battery and Win32 overlaps only on AC (`pct=na` and `chg=na`), `xcheck` reports `partial` instead of `match`.
7. **`G9SM` cross-check unreadable, absent, malformed, or torn**:
   - *Risk*: Dereferencing `0x000FD000` faults on non-9x hosts or unmapped memory; concurrent firmware writes tear fields; missing `G9SM` falsely fails an otherwise working APM check.
   - *Handling*: Probes `IsBadReadPtr((const void *)0x000FD000, 32)` before any dereference. Applies the Glass9x seqlock protocol (magic `G9SM`, version `1`, size `32`, stable non-zero even sequence across up to 8 volatile byte-copy retries with compiler barriers, zero reserved validity bits `10..15`, zero reserved tail bytes `28..31`, range checks on `batt_pct`, `ext_pwr`, `charging`). Reports `g9sm: unavailable(<reason>)` without failing the Win32 APM probe.
8. **Report directory missing, write error, or unflushed disk cache**:
   - *Risk*: `C:\G9X` does not exist; `MoveFileExA` is unimplemented on Win95; partial writes corrupt `APMWIN.TXT`; abrupt VM power-off loses buffered output.
   - *Handling*: Ensures `C:\G9X` exists via `CreateDirectoryA` (ignoring `ERROR_ALREADY_EXISTS`), formats the full report into a bounds-checked ASCII buffer with CRLF endings, writes via `CreateFileA(..., CREATE_ALWAYS, ...)`, loops `WriteFile` until all bytes are written, calls `FlushFileBuffers`, and closes the handle. Exits with code `1` on file error.
9. **Sensitive or non-deterministic output**:
   - *Risk*: Report leaks host/user/license metadata or varies across runs due to wall-clock timestamps.
   - *Handling*: Emits only fixed header fields, numeric OS version/build (`GetVersionExA` without `szCSDVersion`), shell/tray presence booleans (`Shell_TrayWnd` / `SystemTray_Main`), rounded elapsed poll seconds (`0s`, `3s`, `6s`), power/thermal/fan/workload-guard telemetry, transition counts, `G9SM` sequence/valid/power fields, and deterministic summary status.
10. **Unsafe COM1 serial markers or Ring-3 high-memory reads**:
   - *Risk*: Unconditional `outb 0x3F8` faults on Windows NT/Wine or disturbs real COM1 hardware on non-Aurora Win9x PCs; dereferencing ACPI tables in high guest RAM (`RSDT`/`FADT`/`DSDT`) faults in Win9x Ring 3.
   - *Handling*: Probes only `0x000E0000..0x000FFFFF` via `IsBadReadPtr`. Emits fixed `[G9APM]` COM1 markers only when `/nomarkers` is absent, `GetVersionExA` confirms Windows 9x (`platform=1, major=4`), and AuroraCsm BIOS banner (`0x000FE000`) or Aurora RSDP (`0x000E0000`) validates.
11. **Report buffer overflow with thermal/transition lines**:
   - *Risk*: Adding `g9sm_therm:`, `transitions:`, and `alerts:` lines overflows the static report buffer and exits with code `1`.
   - *Handling*: Increases `REPORT_CAP` to `6144` bytes in `.bss` (keeping stack frames tiny and zero binary bloat) while preserving bounds checking on every write.

### `G9XAPM.COM` (16-bit NASM DOS probe)

1. **Missing APM BIOS or bogus `5300h` signature**:
   - *Risk*: Unhandled `INT 15h` leaves `CF=0` with stale `BX`, causing false detection.
   - *Handling*: Pre-initializes `BX=0`, `CX=0`, `DX=0`, and sets `CF=1` (`STC`) before `INT 15h AX=5300h`. Requires both `CF=0` and `BX=504Dh` (`"PM"`). Exits with code `1` without calling connect, status, capabilities, or disconnect.
2. **`530Ah BX=1` requires an active APM connection**:
   - *Risk*: Strict APM BIOS returns `CF=1, AH=03h` (interface not connected) until a connection is established.
   - *Handling*: Calls `INT 15h AX=530Ah BX=0001h` first. Only if `CF=1` and `AH=03h`, calls `INT 15h AX=5301h BX=0000h` (real-mode connect). If `5301h` succeeds (`CF=0`), sets `opened_conn=1`, negotiates APM driver version via `530Eh` (capped at `0102h`) when BIOS version `>= 1.1` (non-fatal if unsupported), and retries `530Ah BX=0001h`.
3. **Disconnecting an existing APM owner (e.g., `POWER.EXE` or Win9x `VPOWERD`)**:
   - *Risk*: Unconditional `5304h` disconnects a resident DOS power manager or Windows 9x 32-bit PM connection.
   - *Handling*: Calls `530Eh` and `5304h` **only** when `opened_conn == 1` (i.e., this process's own `5301h` returned `CF=0`). If `530Ah` worked without connecting, or if `5301h` returned `02h`/`05h`/`07h` (already connected) or any error, `5304h` is never called.
4. **Leaking an opened real-mode connection on failure or Ctrl-C**:
   - *Risk*: Early exit on `530Ah` retry error or Ctrl-C during console output leaves the real-mode interface connected, blocking Windows 9x `VPOWERD` from connecting `5303h` later.
   - *Handling*: Executes all `INT 15h` calls—including `5310h` capabilities and `5304h` disconnect whenever `opened_conn == 1`, regardless of retry `530Ah` outcome—and stores all raw registers in memory **before** writing any stdout output.
5. **APM 1.2 `5310h` capability probe breaking pre-1.2 BIOSes or stealing `530Bh` events**:
   - *Risk*: Calling `5310h` on APM 1.0/1.1 BIOSes or failing `PASS` on `0Ch`/`86h` causes false probe failures; calling `530Bh` would consume `ApmPowerChanged` from `VPOWERD`.
   - *Handling*: Calls `INT 15h AX=5310h BX=0000h` only when `5300h` succeeded with `PM` and version `>= 1.2` (`0x0102`), pre-sets `BX=0`, `CX=0`, `STC`, treats `CF=1` as informational (`apm_5310: err=...`) without affecting `result:` or exit codes, and never calls `530Bh`.
6. **Stale registers on APM 1.0 BIOS or mis-decoded `530Ah` / APM error values**:
   - *Risk*: APM 1.0 BIOS leaves `CH` and `DX` untouched; `FFh`/`FFFFh` misread as percentages/bitmasks; `DX` bit 15 (minutes vs seconds) misread as seconds; `06h`/`08h` PM-unsupported error codes mislabeled.
   - *Handling*: Pre-fills `CX=0FFFFh`, `DX=0FFFFh`, and `STC` before every `530Ah` call. Checks `FFh`/`FFFFh` before bit/unit decoding, reports `CL > 100` as `invalid`, decodes `DX` bit 15 (`0`=seconds `s`, `1`=minutes `m`), decodes APM 1.2 error codes `01h..0Ch`, `60h`, `80h` and `86h`, and always prints raw hex alongside decoded labels.
7. **BIOS register clobbering or redirection breakage**:
   - *Risk*: BIOS `INT 15h` modifies `DS`/`ES`/`BP`; BIOS `INT 10h` output bypasses DOS redirection (`>`).
   - *Handling*: Preserves `DS`, `ES`, and `BP` around every `INT 15h` call and writes 7-bit ASCII CRLF lines exclusively via DOS `INT 21h AH=40h BX=1` (stdout handle).

## Build and verify (cross-build on host)

Requires `i686-w64-mingw32-gcc`, `i686-w64-mingw32-objdump`, and `nasm`.

```sh
make -C tools/g9xapm all verify
```

To build into a private output path without touching `build/`:

```sh
make -C tools/g9xapm OUT_EXE=/path/to/scratch/G9XAPM.EXE OUT_COM=/path/to/scratch/G9XAPM.COM all verify
```

Outputs (by default):
- `build/G9XAPM.EXE`
- `build/G9XAPM.COM`

`make -C tools/g9xapm verify` checks:
- `G9XAPM.EXE`: `pei-i386` format, non-zero `BaseOfData`, PE OS/Subsystem version `4.0`, `Windows GUI` subsystem, imports restricted to `KERNEL32.dll` and `USER32.dll` (no CRT, no static `GetSystemPowerStatus` import), and zero i586/i686/MMX/SSE instructions in `.text`.
- `G9XAPM.COM`: flat binary size `> 0` and `< 65280` bytes (standard DOS `.COM` limit).

## Windows 95, 98, 98 SE and Me APM vs ACPI behavior

| OS | Default power path on AuroraCsm | Native battery tray (`SYSTRAY.EXE`) & `G9XAPM.EXE` notes | `G9XAPM.COM` execution path |
| --- | --- | --- | --- |
| Windows 95 OSR2 (`4.00.1111`) | APM only (`*PNP0C05`, `VPOWERD` 32-bit PM `5303h`) | Requires Mu APM 32-bit PM interface. `os: win95 4.0.1111`, `xcheck=match` / `near`, `SYSTRAY.EXE` displays battery icon. | Real-mode DOS before Windows, and VM86 MS-DOS Prompt inside Windows. |
| Windows 98 FE (`4.10.1998`) and Windows 98 SE (`4.10.2222A`) | **ACPI by default** when AuroraCsm publishes ACPI tables (`ACPI.SYS` bypasses APM); **APM** when installed with `SETUP /p i` (or non-ACPI firmware) | In **APM mode**: `*PNP0C05` + `VPOWERD` 32-bit PM drives `GetSystemPowerStatus()` and `SYSTRAY.EXE` (`Power Management -> Advanced -> Show power meter on taskbar`). In **ACPI mode** without DSDT `PNP0C0A`/`ACPI0003`: Windows reports `no_battery`/`unknown`, no battery tray icon appears, and `G9XAPM.EXE` flags `xcheck=mismatch (... batt=no_battery)` or `partial` while `g9sm:` stays readable. | Real-mode DOS (`F8 -> Command Prompt Only`) before Windows, and VM86 MS-DOS Prompt inside Windows (in ACPI mode, VM86 `5300h` may return `0x86(not_present)`). |
| Windows Me (`4.90.3000`) | **ACPI by default** when ACPI tables are exposed; **APM** when installed with `SETUP /p i` (or non-ACPI firmware) | Same APM vs ACPI behavior as Windows 98/98 SE. `os: winme 4.90.3000`. | Stock Windows Me disables real-mode DOS boot: run from a separate real-mode DOS boot disk / Windows Me Emergency Boot Disk (EBD) for bare BIOS verification, or inside a Windows Me MS-DOS Prompt for non-disruptive VM86 verification. |

## Running E2E acceptance checks per OS (guest)

Always use a disposable disk copy and keep physical Mac storage inaccessible to the guest. Record Glass9x commit, Mu firmware revision, board, OS edition/build, power mode (APM vs ACPI), binary SHA-256 hashes, and sanitized artifacts.

### 1. DOS probe (`G9XAPM.COM`)

- **Windows 95 OSR2 / 98 FE / 98 SE**: Boot real-mode DOS (`F8 -> Command Prompt Only` or `BootGUI=0`) before starting Windows to test raw BIOS APM (`5300h`, `5301h`, `530Eh`, `530Ah`, `5310h`, `5304h`), then also run inside a Windows MS-DOS Prompt to verify non-disruptive behavior while `VPOWERD` is active.
- **Windows Me**: Boot a separate real-mode DOS boot disk / Windows Me Emergency Boot Disk (EBD) for the raw BIOS check, and run inside a Windows Me MS-DOS Prompt for the VM86 check.

```bat
G9XAPM.COM > APMDOS.TXT
TYPE APMDOS.TXT
```

Check `apm_5310:` in `APMDOS.TXT`: on AuroraCsm APM 1.2, expect `apm_5310: ok batt=1 caps=0x0000(none)`, confirming BIOS advertises zero standby/suspend/wake capabilities.

Expected exit codes (`ERRORLEVEL`):
- `0`: `PASS` — `5300h` and `530Ah BX=1` succeeded (and `5304h` succeeded if this tool opened a connection) with at least one known power field.
- `1`: `FAIL` — APM unavailable, invalid `PM` signature, `530Ah` error, `5301h` failure after `03h`, or `5304h` disconnect error.
- `2`: `ALL_UNKNOWN` — `5300h` and `530Ah BX=1` succeeded without error, but every returned field was `unknown` (`FFh`/`FFFFh`).

### 2. Windows 9x probe (`G9XAPM.EXE`)

Copy `build/G9XAPM.EXE` into the guest (for example `C:\G9X\G9XAPM.EXE`). On Windows 95, 98 FE, 98 SE, or Me, ensure Explorer and `SYSTRAY.EXE` are running (Control Panel power meter enabled, or `C:\WINDOWS\SYSTEM\SYSTRAY.EXE`), then launch `G9XAPM.EXE` from Explorer, `Start -> Run`, or a Windows MS-DOS Prompt:

```bat
START /W C:\G9X\G9XAPM.EXE
TYPE C:\G9X\APMWIN.TXT
```

`G9XAPM.EXE` runs silently for ~6 seconds (3 polls at `t=0s`, `t=3s`, `t=6s`), writes `C:\G9X\APMWIN.TXT` (creating `C:\G9X` if needed), flushes the file, and exits without opening any window. Pass `/nomarkers` to suppress COM1 (`0x3F8`) fixed `[G9APM]` markers on verified AuroraCsm hosts.

Check in `C:\G9X\APMWIN.TXT`:
- `os:` matches the guest (`win95 4.0.1111`, `win98 4.10.1998`, `win98se 4.10.2222`, or `winme 4.90.3000`).
- `shell: explorer=yes systray=yes` when validating the desktop battery tray.
- `g9sm_therm:` records SoC/battery temperatures, fan policy, fan RPM/max and the temperature band (`off`, `high`, `very_high`, `held_high`, `held_very_high`, `uncertain`, `na`).
- `transitions:` and `alerts:` record AC/charging/percentage/sequence transitions, low-battery status (`no`/`low`/`critical`/`na`), temperature band and `g9sm_stale` (`yes`/`no`/`na`).
- In APM mode with live `G9SM`: `win32_ok=3/3`, `win32_known=3/3`, `g9sm_ok=3/3`, `g9sm_seq_adv=yes`, `xcheck=match` (or `near`), `result: PASS`.
- In ACPI mode without DSDT `PNP0C0A`/`ACPI0003`: expect `xcheck=mismatch (... batt=no_battery)` or `partial` while `g9sm_ok=3/3` remains valid, confirming why the native battery tray is absent without masking the failure.
- In lab serial logs on verified Win9x AuroraCsm hosts: expect fixed `[G9APM]` lines (`api=`, `g9sm=`, `xcheck=`, optional `transition=`, `batt=`, `thermal_band=`, `result=`).

Expected exit codes:
- `0`: `PASS` — Report written, `GetSystemPowerStatus` present and returned `1` on all 3 polls with at least one valid known field and no SMC mismatch or partial result.
- `1`: File write/flush failure (`C:\G9X\APMWIN.TXT` could not be created or written).
- `2`: `API_UNAVAILABLE` — Report written, `KERNEL32!GetSystemPowerStatus` not exported.
- `3`: `API_FAILED` — Report written, `GetSystemPowerStatus` returned `0` (`FALSE`) on one or more polls.
- `4`: `ALL_UNKNOWN` — Report written, all 3 polls returned `1`, but every field was `unknown` or invalid.
- `5` indicates `SMC_MISMATCH` or `SMC_PARTIAL`. Windows disagreed with the SMC or omitted battery information, or the detected G9SM block never advanced, reported no valid percentage or supplied no comparable data. An advancing sequence with empty samples can occur when the firmware closes its power session during a guest reboot.

## Cross-check with `G9SM` (`0x000FD000`)

When AuroraCsm exposes the 32-byte `G9SM` telemetry block at linear `0x000FD000`, `G9XAPM.EXE` reads it safely via `IsBadReadPtr` + seqlock on every poll, records temperature and fan fields (`g9sm_therm:`), counts transitions (`transitions:`), and compares:
- `ACLineStatus` (`0`/`1`) vs `G9SM.ext_pwr` (validity bit `0x0002`)
- Battery presence: if `G9SM` reports a valid battery (`0..100%`) while Win32 sets `no_battery` (`BatteryFlag & 0x80`, `!= 0xFF`), reports `mismatch (... batt=no_battery)`.
- `BatteryLifePercent` (`0..100`) vs `G9SM.batt_pct` (validity bit `0x0001`), reporting exact signed `pct_diff` (`match` when `0`, `near` when `|diff| <= 2`, `mismatch` when `|diff| > 2`)
- `BatteryFlag` charging bit `0x08` (when `!= 0xFF` and `no_battery` bit `0x80` is clear) vs `G9SM.charging` (validity bit `0x0004`)
- If `G9SM` reports a valid battery and Win32 overlaps only on AC (both `pct` and `chg` unavailable without `no_battery`), reports `partial` rather than `match`.

At full charge, Windows 98 SE (4.10.2222) and Me (4.90.3000) can report
`HIGH` alone even when the APM BIOS supplies `HIGH | CHARGING`. The probe
records `near (ac=match pct_diff=0 chg=full)` only on those builds, when
both sources report AC and exactly 100%, the Windows flags are exactly
`0x01`, and the SMC reports a valid charging bit of 1. The report keeps
both raw readings. The ordinary charging comparison still applies at 99%,
on 95 and 98 FE, and when the OS version is unknown.

To reproduce, boot a disposable guest with advancing `G9SM` samples set to
100% on AC with charging enabled. Run `G9XAPM.EXE /labcheck` and inspect
`C:\G9X\APMTEST.TXT`. Expect `match` with flags `0x09` on 95 OSR 2.5 and
`near` with flags `0x01` on the two builds above. Repeat at 99% charging
and 100% idle. Both should match. A missing battery, conflicting AC state
or stale sequence must still fail the cross-check.

`G9SM` absence or instability is reported transparently (`g9sm: unavailable(...)`, `xcheck=na`) and does not mask or fail the Win32 `GetSystemPowerStatus` result.

## Qualification limits

Previous runs verified the DOS probe and 95 control against simulated battery data and desktop probes against the J516c battery on 98 SE and Me (see the [test record](../../docs/j516c-win9x.md)). The P0 updates (`5310h` capability reporting in `G9XAPM.COM`, plus `g9sm_therm:`, `transitions:`, `alerts:` and gated `[G9APM]` COM1 markers in `G9XAPM.EXE`) are verified via isolated cross-builds, QEMU real-mode x86 execution (`G9XAPM.COM`), and host-emulation replays (`G9XAPM.EXE`); on-guest Win95/98 SE/Me and physical J516c runs remain to be executed by the parent workflow.


## Dedicated lab report

`G9XAPM.EXE /labcheck` writes `C:\G9X\APMTEST.TXT`. The normal startup
probe still writes `APMWIN.TXT`. The verifier waits for the child, checks
its exit code and reads its report. The monitor and probe derive temperature
bands from the sensor. G9SM v1 does not expose the firmware delay.
