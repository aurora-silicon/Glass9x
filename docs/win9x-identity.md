# J516c Win9x Device Manager Identity (`tools/j516c/identity.c`)

Dynamic Device Manager labeling for J516c (MacBook Pro 16-inch, M3 Max, `Mac15,9`) across **Windows 95** (RTM/OSR2), **Windows 98 First Edition** (`4.10.1998`), **Windows 98 Second Edition** (`4.10.2222`), and **Windows Me** (`4.90.3000`).

The module links with `-nostdlib` against `KERNEL32.dll` and `ADVAPI32.dll` only (Windows 95 4.0+ ANSI exports, i486 codegen, no CRT, no `SETUPAPI.dll`). It is directly callable from `tools/win95/desktop.c` and from Win98/Me desktop launchers.

## Public interface (`tools/j516c/identity.h`)

- `void j516c_labels(void);`
  - Zero-argument entry point compatible with `tools/win95/desktop.c` and `tools/j516c/build.sh`. Equivalent to `j516c_labels_run(J516C_RUN_DEFAULT, NULL)`.
- `int j516c_probe_host(unsigned int flags, struct j516c_identity_report *report);`
  - Purely read-only OS, firmware, and target check. Performs zero hardware port I/O and zero registry writes. Returns `enum j516c_status` and populates `report` with detected OS edition, `host_flags` bitmask, and admission status.
- `int j516c_labels_run(unsigned int flags, struct j516c_identity_report *report);`
  - Runs the admission gate, enumerates `HKLM\Enum`, updates recognized J516c devices, verifies readbacks, emits `[G9NAME]` lines on COM1 (`0x3f8`) unless `J516C_RUN_NO_SERIAL` or `J516C_RUN_DRY_RUN` is set, and returns `enum j516c_status`.

### Behavior flags (`enum j516c_run_flags`)

| Flag | Effect |
| --- | --- |
| `J516C_RUN_DEFAULT` | Strict host gate on Win98 FE/SE and WinMe; preserves Win95 OSR2 one-boot compatibility |
| `J516C_RUN_STRICT_95` | Also enforce the 98/Me host + attestation gate on Windows 95 |
| `J516C_RUN_NO_SERIAL` | Suppress COM1 `0x3f8` `[G9NAME]` serial tracing |
| `J516C_RUN_DRY_RUN` | Probe and classify only; perform zero registry writes and zero serial I/O |
| `J516C_RUN_REQUIRE_G9_FW` | Require at least one valid live Glass9x firmware block (`G9SM`, `G9TP`, or `G9WB`) |
| `J516C_RUN_REQUIRE_TARGET` | Require explicit `J516c`/`Mac15,9` attestation in SMBIOS, `OEMINFO.INI`, or `HKLM\Software\Glass9x` |

## Preconditions for Windows 98 (FE/SE) and Windows Me

On Windows 98 FE, Windows 98 SE, and Windows Me, `j516c_labels()` rejects unknown or conflicting hosts **before executing any port I/O (including COM1 `0x3f8`) or writing any registry key**:

1. **Supported Win9x OS (`GetVersionExA`)**:
   - `dwPlatformId == VER_PLATFORM_WIN32_WINDOWS` (`1`), `dwMajorVersion == 4`:
     - Win95: `minor == 0`
     - Win98 FE: `minor == 10`, `LOWORD(dwBuildNumber) == 1998`
     - Win98 SE: `minor == 10`, `LOWORD(dwBuildNumber) == 2222`
     - WinMe: `minor == 90`, `LOWORD(dwBuildNumber) == 3000`
   - Any NT platform or unrecognized build returns `J516C_ERR_UNSUPPORTED_OS` immediately without probing BIOS memory, ports, or registry.
2. **Live AuroraCsm platform evidence (read-only BIOS memory via `IsBadReadPtr`)**:
   - At least one valid AuroraCsm signature must be present in `0x000E0000..0x000FFFFF`:
     - `0x000FE000`: Legacy BIOS ROM banner starting with `"Aurora CSM"`
     - `0x000E0000`: Valid checksummed ACPI RSDP (`"RSD PTR "`, OEMID `"AURORA"`)
     - `0x000E1000`: Valid checksummed SMBIOS 2.7 EPS (`"_SM_"`, `"_DMI_"`, bounded table inside `0x000E0000..0x000FFFFF`) with `"Aurora Silicon"` / `"Aurora CSM"`
   - Absence returns `J516C_ERR_UNKNOWN_HOST`.
3. **No conflicting machine declaration**:
   - If SMBIOS Type 1 Product/SKU names a specific machine other than generic AuroraCsm (`"Aurora CSM..."` / `"ACSM-PC"`) and does not name `"J516c"` or `"Mac15,9"`, returns `J516C_ERR_WRONG_MACHINE`.
   - If `HKLM\Software\Glass9x` exists and `Target` (non-`"J516c"`) or `Model` (non-`"Mac15,9"`) conflicts, returns `J516C_ERR_WRONG_MACHINE`.
4. **Live Glass9x firmware or J516c target evidence**:
   - At least one of:
     - Valid live Glass9x BIOS block: `G9SM` at `0x000FD000` (`magic="G9SM"`, ver `1`, size `32`, unused valid bits `10..15 == 0`, reserved `0`), `G9TP` at `0x000FD040` (`magic="G9TP"`, ver `1`, size `16`, reserved `0`), or `G9WB` at `0x000FD070` (`magic="G9WB"`), **or**
     - Explicit J516c target attestation: SMBIOS Type 1 containing `"J516c"`/`"Mac15,9"`, `%SystemRoot%\SYSTEM\OEMINFO.INI` (`[General] Manufacturer=Apple Inc.` + `"J516c"`/`"Mac15,9"` in `Model` or `[Support Information] Line1..Line8`), or read-only `HKLM\Software\Glass9x` (`Target=J516c` or `Model=Mac15,9`).
   - Absence returns `J516C_ERR_NO_ATTESTATION`.
   - Note: Because `G9SM`/`G9TP`/`G9WB` do not themselves encode a board ID, callers running on multi-Mac AuroraCsm fleets that want strict J516c-only gating should pass `J516C_RUN_REQUIRE_TARGET` and stage SMBIOS/OEMINFO/registry attestation.

## Dynamic enumeration and matching rules

Instead of hardcoding class instance numbers (`Net\0000`, `System\0006`, `Monitor\0001`), `identity.c` enumerates strictly three levels under `HKLM\Enum`:

`HKLM\Enum\<Enumerator>\<DeviceID>\<InstanceID>`

Only allowlisted enumerators (`PCI`, `BIOS`, `ACPI`, `ROOT`, `MONITOR`) are entered. `Enum\Network`, `Enum\USB`, `Enum\HID`, `Enum\SERENUM`, `Enum\HTREE`, `Bindings`, and `LogConfig` are never descended into.

| Device | Enumerators | Hardware ID | Class / `Driver` | Allowed English stock `DeviceDesc` | J516c label |
| --- | --- | --- | --- | --- | --- |
| Wi-Fi bridge | `PCI` | `VEN_1022&DEV_2000` | `Net\<digits>` | `AMD PCNET Family Ethernet Adapter (PCI&ISA)`, `AMD PCNET Family Ethernet Adapter (PCI-ISA)`, `AMD PCNET Family PCI Ethernet Adapter`, `AMD PCNET Family Ethernet Adapter` | `Apple Wi-Fi (Broadcom BCM4388, PCnet bridge)` |
| Keyboard | `BIOS`, `ACPI`, `ROOT` | `[*]PNP0303` | `Keyboard\<digits>` | `Standard 101/102-Key or Microsoft Natural Keyboard`, `Standard 101/102-Key or Microsoft Natural PS/2 Keyboard`, `PC/AT Enhanced PS/2 Keyboard (101/102-Key)` | `Apple Built-in Keyboard` |
| Trackpad | `BIOS`, `ACPI`, `ROOT` | `[*]PNP0F13`, `[*]PNP0F0E`, `[*]PNP0F03` | `Mouse\<digits>` | `Standard PS/2 Port Mouse`, `PS/2 Compatible Mouse Port`, `PS/2 Compatible Mouse`, `Microsoft PS/2 Port Mouse`, `Microsoft PS/2 Mouse` | `Apple Force Touch Trackpad (PS/2 bridge)` |
| Display | `PCI` (`VEN_1234&DEV_1111`) or `ROOT`/`BIOS`/`ACPI` (`[*]PNP0900`) | `VEN_1234&DEV_1111` or `[*]PNP0900` | `Display\<digits>` | `Standard Display Adapter (VGA)`, `Standard PCI Graphics Adapter (VGA)` | `Apple M3 Max Display (VGA compatibility)` |
| Monitor | `MONITOR` | `AUR0001`, `DEFAULT_MONITOR`, `PNP09FF`, `*PNP09FF` (Win95 compat also keeps `Monitor\0001`/`Monitor\0002`) | `Monitor\<digits>` | `Plug and Play Monitor` (all Win9x); `Default Monitor` (Win98 FE/SE and WinMe only) | `Built-in Liquid Retina XDR Display` |
| System board | `ROOT`, `BIOS`, `ACPI` | `[*]PNP0C01` | `System\<digits>` | `System board` | `Apple MacBook Pro (M3 Max, J516c)` |
| SMC / APM | `ROOT`, `BIOS`, `ACPI` | `[*]PNP0C05` | `System\<digits>` | `Advanced Power Management support` | `Apple System Management Controller (APM bridge)` |

## Safeguards and preserved state

- **Preserved bindings and resources**: Never writes `HardwareID`, `CompatibleIDs`, `Class`, `ClassGUID`, `Driver`, `Mfg`, `ConfigFlags`, `Bindings\*`, `LogConfig`, `ForcedConfig`, `DeviceVxDs`, `DevLoader`, `Ndi\*`, or display mode keys. Only `FriendlyName`, `DeviceDesc`, and pre-existing stock `System\CurrentControlSet\Services\Class\<Driver>\DriverDesc` are ever updated.
- **User custom names and third-party drivers**: Skips any device whose `FriendlyName` is non-empty and differs from both `DeviceDesc` and the target label, whose `DeviceDesc` is not an allowlisted stock string (e.g., VBEMP or custom monitor INF), or whose `Class\<Driver>\DriverDesc` is non-stock.
- **Unrecognized and failed devices**: Skips Intel e1000 (`VEN_8086&DEV_100E`), Dial-Up Adapter (`ROOT\NET`), USB/HID/serial input devices, third-party GPUs and external monitor EDIDs, unrelated `System` devices (`*PNP0C02`, `*PNP0C08`, `*PNP0C0F`), and any device with `ConfigFlags` containing `CONFIGFLAG_REINSTALL` (`0x20`) or `CONFIGFLAG_FAILEDINSTALL` (`0x40`).
- **Idempotency and partial-write rollback**: Already-labeled devices perform zero registry writes. Every write is readback-verified; if `DeviceDesc` or `DriverDesc` fails after `FriendlyName` succeeds, earlier writes are rolled back and no `[G9NAME]` line is emitted.
- **Win95 compatibility**: Preserves exact OSR2 behavior (`[G9NAME] <label>` + `[G9NAME] complete` format and exact 8-record match expected by `tools/j516c/verify.py`; `"Default Monitor"` is not matched on Win95).

## Documented failure modes

1. **Non-Win9x / unsupported OS**: Rejected at `GetVersionExA` before any low-memory read, port I/O, or registry open.
2. **Unknown / non-AuroraCsm host on 98/Me** (bare-metal PC, QEMU, VMware, VirtualBox, Bochs, even with a copied `OEMINFO.INI`): Rejected with `J516C_ERR_UNKNOWN_HOST`, zero COM1 writes, zero registry writes.
3. **Conflicting machine or unattested generic AuroraCsm on 98/Me**: Rejected with `J516C_ERR_WRONG_MACHINE` or `J516C_ERR_NO_ATTESTATION`, zero hardware I/O or writes.
4. **Malformed/corrupt BIOS, RSDP, or SMBIOS tables**: Guarded by `IsBadReadPtr`, checksum verification, `[0x000E0000, 0x00100000]` range bounds, `<= 4096` byte table cap, `<= 64` structure cap, and verified double-NUL string termination.
5. **Dynamic class instance drift** (e.g., `Net\0001` behind Dial-Up Adapter, `System\0014`, `Monitor\0000`): Resolved dynamically from validated `Driver` values rather than hardcoded slot numbers.
6. **Path traversal or malformed registry data**: `Driver` must strictly match `<ExpectedClass>\<1..8 ASCII digits>`; non-`REG_SZ` values, truncated reads, and overlong `HardwareID` strings (`> 511` bytes) are rejected cleanly.
7. **Partial write failure**: Readback verification plus rollback of `FriendlyName` / `DeviceDesc` prevents half-labeled Enum/Class drift.
8. **Win9x `-nostdlib` PE32 hazards**: Bounded stack frames (`< 4 KiB`, no `___chkstk_ms`), explicit volatile byte helpers (no implicit `memset`/`memcpy`), initialized `.data` anchor (`BaseOfData != 0`), strict i486 instruction set, Win95 4.0+ imports only.

## Verification scope

The [host tests](j516c-win9x.md) exercised the firmware and target checks under Windows 98 SE and Me Setup, plus label readback on the Windows 95 desktop. The tests did not reach the 98 or Me desktop. Verify Device Manager and Network Properties after the first login on J516c. Existing custom labels and unrecognized localizations must remain intact.
