# Windows 95, 98 FE/SE and Me keyboard and pointer

The J516c keyboard and trackpad connect to Apple MTP. The test firmware supplies the trackpad firmware privately, decodes the MTP reports and routes them to the guest i8042 controller. The normal Win9x PS/2 stack receives those events. A guest input INF cannot repair a missing MTP handoff.

| Device | Interface exposed to Windows | Win95 OSR2 path | Win98 FE / 98 SE / Me path |
| --- | --- | --- | --- |
| Keyboard | `0x60` and `0x64`, IRQ 1 | `KEYBOARD.INF`, `Root\*PNP0303`, `KEYBOARD.DRV`, `*vkd` | `KEYBOARD.INF`, `ACPI\PNP0303` (ACPI) or `Root\*PNP0303`, `KEYBOARD.DRV`, `*vkd` |
| Relative pointer | i8042 AUX, IRQ 12 | `MSMOUSE.INF`, `*PNP0F0E`/`*PNP0F13`, `MOUSE.DRV`, `*vmouse`, `MSMOUSE.VXD` | `MSMOUSE.INF`, `ACPI\PNP0F13` (ACPI) or `Root\*PNP0F13`/`*PNP0F0E`, `MOUSE.DRV`, `*vmouse`, `MSMOUSE.VXD` (PnP registry; `[386Enh] mouse=` is often omitted) |

## Windows 98 FE, 98 SE and Me notes

- **ACPI vs non-ACPI**: `AuroraCsmDsdt.asl` exposes `PNP0303` and `PNP0F13`. Windows 98 FE/SE and Me running with ACPI enumerate `ACPI\PNP0303` and `ACPI\PNP0F13`; non-ACPI (`/p i` / APM) installs enumerate `Root\*PNP0303` and `Root\*PNP0F13`/`*PNP0F0E`. Preserve whichever working inbox binding Setup selects; do not install custom input INFs.
- **PS/2 wheel vs 3-byte fallback**: AuroraCsm's i8042 mouse supports the IntelliMouse knock (`200, 100, 80 -> MouseId 0x03`, 4-byte wheel packets). Windows 98 FE/SE and Me support `WM_MOUSEWHEEL` natively when an IntelliMouse PS/2 driver negotiates `MouseId 0x03`; with a standard 3-byte PS/2 mouse driver, `drivers/trackpad/G9XSCRL.EXE` supplies fallback vertical scrolling.
- **USB PCI devices**: When USB is enabled in firmware, AuroraCsm exposes PIIX3 UHCI (`PCI\VEN_8086&DEV_7020`, empty root ports) and QEMU xHCI (`PCI\VEN_1B36&DEV_000D`, USB HID tablet/keyboard). Windows 95/98/Me have no xHCI driver (Code 28 on `1B36:000D` is expected) and UHCI attaches no HID devices, so PS/2 remains the active input path.
- **Thermal poll / queue overflow**: As documented in [the 768 MiB J516c report](../../docs/j516c-win95-768.md), keep the firmware thermal-poll timestamp fix (`patches/win95/thermal-poll.patch`) so the 128-byte i8042 output queue does not overflow under continuous pointer motion.

## Exercise and read-only probe in Windows (`G9XINPT.EXE`)

Build with i686 MinGW-w64 from the repository root using `make -C drivers/input verify` (or `make baseline`). `G9XINPT.EXE` is a zero-CRT i486 PE32 executable (subsystem 4.0) compatible with Windows 95, 98 FE, 98 SE and Me.

On a disposable guest, run either the interactive gesture check or the non-interactive read-only probe from Start -> Run (use a fresh report name per run):

~~~bat
C:\G9X\G9XINPT.EXE /out:C:\G9X\INPUT01.TXT /timeout:120
C:\G9X\G9XINPT.EXE /probe /out:C:\G9X\INPROBE.TXT
~~~

- **Interactive mode**: With the window focused, press and release Tab, move the pointer at least 32 pixels across the window (span >= 16 px, >= 2 events), and press and release the left button inside the target box. Escape, closing early and timeout count as failures.
- **`/probe` mode**: Writes a read-only non-interactive snapshot immediately (zero window creation, zero raw I/O ports) recording OS edition (`WIN95`, `WIN95_OSR2`, `WIN98_FE`, `WIN98_SE`, `WINME`), Safe Mode state, keyboard/mouse/wheel capabilities, `SYSTEM.INI` entries (`PNP_OMITTED` when 98/Me omits `[386Enh] mouse=` cleanly), live `HKEY_DYN_DATA\Config Manager\Enum` keyboard/mouse bus and problem codes, and UHCI/xHCI controller state.
- **Privacy**: The program uses focused window messages only (no global hooks) and records sanitized counts and classifications only — never typed text, raw scancodes or pointer coordinates.

Preserve the report after a clean guest shutdown or a verified offline checkpoint. Record whether events came from physical MTP, an external mouse, a serial bridge or a host test harness. The [98 SE and Me lab runs](../../docs/j516c-win9x.md) used simulated PS/2 events. Physical input has only been exercised on Windows 95.

## Mu keyboard patch

[The companion patch](auroracsm-mtp-keys.patch) targets Mu revision `a5c9dcd1a57a61df680bd96b765e914d1770a2ba` (the same base as the [IDE patch](../storage)) and gates on `CSM_BOOT_LEGACY_BIOS`, which applies to Windows 95, 98 FE, 98 SE and Me alike. It uses the existing USB HID to Set 1 table, consumes one keyboard report per poll including releases, and emits up to 20 keyboard transitions plus pointer motion and a tap pair (23 slots out of 32 supplied by the core). It includes neither a firmware blob nor the temporary loader.
