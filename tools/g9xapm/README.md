# Glass9x APM Acceptance Tools (`G9XAPM.EXE` and `G9XAPM.COM`)

Repeatable, read-only Windows 95 OSR2 and DOS acceptance probes for standard APM BIOS bring-up in Glass9x. Both tools perform **no power actions** (never suspend, standby, shutdown, enable/disable, or engage/disengage power management) and produce short, deterministic, non-sensitive 7-bit ASCII reports.

- **`../../build/G9XAPM.EXE`**: Native Windows 95 OSR2 i486 PE32 executable (no CRT, GUI subsystem `4.0`, zero windows/dialogs). Resolves `KERNEL32!GetSystemPowerStatus` dynamically, polls 3 times spaced 3 seconds apart without disrupting the UI, cross-checks against the AuroraCsm `G9SM` block at `0x000FD000` when present, and writes `C:\G9X\APMWIN.TXT`.
- **`../../build/G9XAPM.COM`**: 16-bit NASM DOS `.COM` probe. Queries `INT 15h AX=5300h` (APM installation check) and `INT 15h AX=530Ah BX=0001h` (get power status for all APM devices), negotiates a real-mode APM connection (`5301h`, plus `530Eh` driver version when APM >= 1.1) only if `530Ah` reports `AH=03h` (interface not connected), disconnects (`5304h`) **only if this tool opened the connection**, and prints the report to DOS stdout.

## Failure modes (designed before implementation)

### `G9XAPM.EXE` (Windows 95 OSR2 native Win32 probe)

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
6. **`G9SM` cross-check unreadable, absent, malformed, or torn**:
   - *Risk*: Dereferencing `0x000FD000` faults on non-9x hosts or unmapped memory; concurrent firmware writes tear fields; missing `G9SM` falsely fails an otherwise working APM check.
   - *Handling*: Probes `IsBadReadPtr((const void *)0x000FD000, 32)` before any dereference. Applies the Glass9x seqlock protocol (magic `G9SM`, version `1`, size `32`, stable non-zero even sequence across up to 8 volatile byte-copy retries with compiler barriers, zero reserved validity bits `10..15`, zero reserved tail bytes `28..31`, range checks on `batt_pct`, `ext_pwr`, `charging`). Reports `g9sm: unavailable(<reason>)` without failing the Win32 APM probe.
7. **Report directory missing, write error, or unflushed disk cache**:
   - *Risk*: `C:\G9X` does not exist; `MoveFileExA` is unimplemented on Win95; partial writes corrupt `APMWIN.TXT`; abrupt VM power-off loses buffered output.
   - *Handling*: Ensures `C:\G9X` exists via `CreateDirectoryA` (ignoring `ERROR_ALREADY_EXISTS`), formats the full report into a bounds-checked ASCII buffer with CRLF endings, writes via `CreateFileA(..., CREATE_ALWAYS, ...)`, loops `WriteFile` until all bytes are written, calls `FlushFileBuffers`, and closes the handle. Exits with code `1` on file error.
8. **Sensitive or non-deterministic output**:
   - *Risk*: Report leaks host/user/license metadata or varies across runs due to wall-clock timestamps.
   - *Handling*: Emits only fixed header fields, rounded elapsed poll seconds (`0s`, `3s`, `6s`), power telemetry, `G9SM` sequence/valid/power fields, and deterministic summary status.

### `G9XAPM.COM` (16-bit NASM DOS probe)

1. **Missing APM BIOS or bogus `5300h` signature**:
   - *Risk*: Unhandled `INT 15h` leaves `CF=0` with stale `BX`, causing false detection.
   - *Handling*: Pre-initializes `BX=0`, `CX=0`, `DX=0`, and sets `CF=1` (`STC`) before `INT 15h AX=5300h`. Requires both `CF=0` and `BX=504Dh` (`"PM"`). Exits with code `1` without calling connect, status, or disconnect.
2. **`530Ah BX=1` requires an active APM connection**:
   - *Risk*: Strict APM BIOS returns `CF=1, AH=03h` (interface not connected) until a connection is established.
   - *Handling*: Calls `INT 15h AX=530Ah BX=0001h` first. Only if `CF=1` and `AH=03h`, calls `INT 15h AX=5301h BX=0000h` (real-mode connect). If `5301h` succeeds (`CF=0`), sets `opened_conn=1`, negotiates APM driver version via `530Eh` (capped at `0102h`) when BIOS version `>= 1.1` (non-fatal if unsupported), and retries `530Ah BX=0001h`.
3. **Disconnecting an existing APM owner (e.g., `POWER.EXE` or Win95 `VPOWERD`)**:
   - *Risk*: Unconditional `5304h` disconnects a resident DOS power manager or Windows 95 32-bit PM connection.
   - *Handling*: Calls `530Eh` and `5304h` **only** when `opened_conn == 1` (i.e., this process's own `5301h` returned `CF=0`). If `530Ah` worked without connecting, or if `5301h` returned `02h`/`05h`/`07h` (already connected) or any error, `5304h` is never called.
4. **Leaking an opened real-mode connection on failure or Ctrl-C**:
   - *Risk*: Early exit on `530Ah` retry error or Ctrl-C during console output leaves the real-mode interface connected, blocking Windows 95 `VPOWERD` from connecting `5303h` later.
   - *Handling*: Executes all `INT 15h` calls—including `5304h` disconnect whenever `opened_conn == 1`, regardless of retry `530Ah` outcome—and stores all raw registers in memory **before** writing any stdout output.
5. **Stale registers on APM 1.0 BIOS or mis-decoded `530Ah` values**:
   - *Risk*: APM 1.0 BIOS leaves `CH` and `DX` untouched; `FFh`/`FFFFh` misread as percentages/bitmasks; `DX` bit 15 (minutes vs seconds) misread as seconds.
   - *Handling*: Pre-fills `CX=0FFFFh`, `DX=0FFFFh`, and `STC` before every `530Ah` call. Checks `FFh`/`FFFFh` before bit/unit decoding, reports `CL > 100` as `invalid`, decodes `DX` bit 15 (`0`=seconds `s`, `1`=minutes `m`), and always prints raw hex alongside decoded labels.
6. **BIOS register clobbering or redirection breakage**:
   - *Risk*: BIOS `INT 15h` modifies `DS`/`ES`/`BP`; BIOS `INT 10h` output bypasses DOS redirection (`>`).
   - *Handling*: Preserves `DS`, `ES`, and `BP` around every `INT 15h` call and writes 7-bit ASCII CRLF lines exclusively via DOS `INT 21h AH=40h BX=1` (stdout handle).

## Build and verify (cross-build on host)

Requires `i686-w64-mingw32-gcc`, `i686-w64-mingw32-objdump`, and `nasm`.

```sh
make -C tools/g9xapm all verify
```

Outputs:
- `build/G9XAPM.EXE`
- `build/G9XAPM.COM`

`make -C tools/g9xapm verify` checks:
- `G9XAPM.EXE`: `pei-i386` format, non-zero `BaseOfData`, PE OS/Subsystem version `4.0`, `Windows GUI` subsystem, imports restricted to `KERNEL32.dll` and `USER32.dll` (no CRT, no static `GetSystemPowerStatus` import), and zero i586/i686/MMX/SSE instructions in `.text`.
- `G9XAPM.COM`: flat binary size `> 0` and `< 65280` bytes (standard DOS `.COM` limit).

## Running E2E acceptance checks (guest)

Always use a disposable disk copy and keep physical Mac storage inaccessible to the guest. Record firmware revision, OS build, machine, binary SHA-256 hashes, and sanitized artifacts.

### 1. DOS probe (`G9XAPM.COM`)

Boot DOS before starting Windows (or run in a Win95 DOS prompt to verify non-disruptive behavior when `VPOWERD` already holds a connection):

```bat
G9XAPM.COM > APMDOS.TXT
TYPE APMDOS.TXT
```

Expected exit codes (`ERRORLEVEL`):
- `0`: `PASS` — `5300h` and `530Ah BX=1` succeeded (and `5304h` succeeded if this tool opened a connection) with at least one known power field.
- `1`: `FAIL` — APM unavailable, invalid `PM` signature, `530Ah` error, `5301h` failure after `03h`, or `5304h` disconnect error.
- `2`: `ALL_UNKNOWN` — `5300h` and `530Ah BX=1` succeeded without error, but every returned field was `unknown` (`FFh`/`FFFFh`).

### 2. Windows 95 OSR2 probe (`G9XAPM.EXE`)

Copy `build/G9XAPM.EXE` into the guest (for example `C:\G9X\G9XAPM.EXE`) and launch it from Explorer, `Start -> Run`, or a Windows 95 DOS prompt:

```bat
START /W C:\G9X\G9XAPM.EXE
TYPE C:\G9X\APMWIN.TXT
```

`G9XAPM.EXE` runs silently for ~6 seconds (3 polls at `t=0s`, `t=3s`, `t=6s`), writes `C:\G9X\APMWIN.TXT` (creating `C:\G9X` if needed), flushes the file, and exits without opening any window.

Expected exit codes:
- `0`: `PASS` — Report written, `GetSystemPowerStatus` present and returned `1` on all 3 polls with at least one valid known field.
- `1`: File write/flush failure (`C:\G9X\APMWIN.TXT` could not be created or written).
- `2`: `API_UNAVAILABLE` — Report written, `KERNEL32!GetSystemPowerStatus` not exported.
- `3`: `API_FAILED` — Report written, `GetSystemPowerStatus` returned `0` (`FALSE`) on one or more polls.
- `4`: `ALL_UNKNOWN` — Report written, all 3 polls returned `1`, but every field was `unknown` or invalid.

## Cross-check with `G9SM` (`0x000FD000`)

When AuroraCsm exposes the 32-byte `G9SM` telemetry block at linear `0x000FD000`, `G9XAPM.EXE` reads it safely via `IsBadReadPtr` + seqlock on every poll and compares:
- `ACLineStatus` (`0`/`1`) vs `G9SM.ext_pwr` (validity bit `0x0002`)
- `BatteryLifePercent` (`0..100`) vs `G9SM.batt_pct` (validity bit `0x0001`), reporting exact signed `pct_diff` (`match` when `0`, `near` when `|diff| <= 2`, `mismatch` when `|diff| > 2`)
- `BatteryFlag` charging bit `0x08` (when `!= 0xFF` and `no_battery` bit `0x80` is clear) vs `G9SM.charging` (validity bit `0x0004`)

`G9SM` absence or instability is reported transparently (`g9sm: unavailable(...)`, `xcheck=na`) and does not mask or fail the Win32 `GetSystemPowerStatus` result.
