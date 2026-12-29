# Windows 95, 98 FE/SE and Me keyboard and pointer

The J516c keyboard and trackpad connect to Apple MTP. The test firmware supplies the trackpad firmware privately, decodes the MTP reports and routes them to the guest i8042 controller. The normal Win9x PS/2 stack receives those events. A guest input INF cannot repair a missing MTP handoff.

| Device | Interface exposed to Windows | Win95 OSR2 path | Win98 FE / 98 SE / Me path |
| --- | --- | --- | --- |
| Keyboard | `0x60` and `0x64`, IRQ 1 | `KEYBOARD.INF`, `Root\*PNP0303`, `KEYBOARD.DRV`, `*vkd` | `KEYBOARD.INF`, `ACPI\PNP0303` (ACPI) or `Root\*PNP0303`, `KEYBOARD.DRV`, `*vkd` |
| Relative pointer | i8042 AUX, IRQ 12 | `MSMOUSE.INF`, `*PNP0F0E`/`*PNP0F13`, `MOUSE.DRV`, `*vmouse`, `MSMOUSE.VXD` | `MSMOUSE.INF`, `ACPI\PNP0F13` (ACPI) or `Root\*PNP0F13`/`*PNP0F0E`, `MOUSE.DRV`, `*vmouse`, `MSMOUSE.VXD` (PnP registry; `[386Enh] mouse=` is often omitted) |

## Windows 98 FE, 98 SE and Me notes

- **ACPI vs non-ACPI**: `AuroraCsmDsdt.asl` exposes `PNP0303` and `PNP0F13`. Windows 98 FE/SE and Me running with ACPI enumerate `ACPI\PNP0303` and `ACPI\PNP0F13`; non-ACPI (`/p i` / APM) installs enumerate `Root\*PNP0303` and `Root\*PNP0F13`/`*PNP0F0E`. Preserve whichever working inbox binding Setup selects; do not install custom input INFs.
- **PS/2 wheel vs 3-byte fallback**: AuroraCsm's i8042 mouse supports the IntelliMouse knock (`200, 100, 80 -> MouseId 0x03`, 4-byte wheel packets). Windows 98 FE/SE and Me support `WM_MOUSEWHEEL` natively when an IntelliMouse PS/2 driver negotiates `MouseId 0x03`; with a standard 3-byte PS/2 mouse driver, [drivers/trackpad/G9XSCRL.EXE](../trackpad/README.md) supplies fallback vertical scrolling and persistent per-guest pointer speed and scroll options.
- **USB PCI devices**: When USB is enabled in firmware, AuroraCsm exposes PIIX3 UHCI (`PCI\VEN_8086&DEV_7020`, empty root ports) and QEMU xHCI (`PCI\VEN_1B36&DEV_000D`, USB HID tablet/keyboard). Windows 95/98/Me have no xHCI driver (Code 28 on `1B36:000D` is expected) and UHCI attaches no HID devices, so PS/2 remains the active input path.
- **Input polling after a thermal delay.** [Mu’s cooling guard](https://github.com/aurora-silicon/mu/blob/bfcc66a7c7e310ee66ebb27dbb039bea4c8b48d6/Tools/LegacyCsm/patch_cooling.py) refreshes `LastPollNs` after the wait. Preserve that ordering so Windows can drain the 128-byte i8042 output queue during continuous pointer motion. See the [768 MiB J516c report](../../docs/j516c-win95-768.md).

## Real-interface assessment: palm rejection, keyboard backlight, and brightness keys

Checked against the real Mu AuroraCsm / Apple MTP firmware surface and Win9x guest ABI:

- **Palm rejection (not implemented in guest)**: AuroraCsm decodes MTP reports into generic PS/2 relative `(dx, dy, buttons)` and the read-only 16-byte `G9TP` scroll counter (`0x000FD040`). Raw MTP touch area (`TouchMajor`), contact positions, edge zones, and typing-suppression controls are not exposed to Win9x, and Win95/98/Me lack `WH_KEYBOARD_LL`, `WH_MOUSE_LL`, and `GetLastInputInfo`. Genuine palm rejection must live in Mu (`AuroraMtpDecodeTrackpadReport`) where raw keyboard timestamps and contact geometry are visible before PS/2 packet generation.
- **Keyboard backlight and display brightness keys (not implemented in guest)**: `AuroraMtpDecodeKeyboardReport` drops non-`0x01` HID reports (`Fn`/Consumer/Vendor report IDs `0x0C` and `0xFF`), so MacBook brightness/backlight consumer keys do not reach the guest i8042 keyboard. Furthermore, `AuroraCsm` does not invoke `AuroraKblHwLib` (FPWM0) and exposes no keyboard-backlight or DCP panel-brightness interface to legacy Win9x guests (none in `G9SM`, `G9TP`, `AuroraCsmDsdt.asl`, VGA/BGA, or guest HVCs). Genuine support belongs in Mu `AuroraCsm` on ARM64 rather than guest-side workarounds.

## Exercise and read-only probe in Windows (`G9XINPT.EXE`)

Build with i686 MinGW-w64 from the repository root using `make -C drivers/input verify` (or into a separate scratch path with `make -C drivers/input OUT=/tmp/g9x-input/G9XINPT.EXE all verify`). `G9XINPT.EXE` is a zero-CRT i486 PE32 executable (subsystem 4.0, strict Win95 OSR2 import allowlist) compatible with Windows 95, 98 FE, 98 SE and Me.

On a disposable guest, run either the interactive gesture check or the non-interactive read-only probe from Start -> Run (use a fresh report name per run):

~~~bat
C:\G9X\G9XINPT.EXE /out:C:\G9X\INPUT01.TXT /timeout:120
C:\G9X\G9XINPT.EXE /probe /out:C:\G9X\INPROBE.TXT
~~~

- **Interactive mode**: With the window focused, press and release Tab, move the pointer at least 32 pixels across the window (span >= 16 px, >= 2 events), and press and release the left button inside the target box. Escape, closing early and timeout count as failures.
- **`/probe` mode**: Writes a read-only non-interactive snapshot immediately (zero window creation, zero raw I/O ports) recording OS edition (`WIN95`, `WIN95_OSR2`, `WIN98_FE`, `WIN98_SE`, `WINME`), Safe Mode state, keyboard/mouse/wheel capabilities, live pointer/wheel parameters (`MOUSE_THRESH1`, `MOUSE_THRESH2`, `MOUSE_ACCEL`, `MOUSE_SPEED_98`, `WHEEL_SCROLL_LINES`), read-only trackpad helper state (`G9TP_STATE`, `G9XSCRL_RUNNING`), `SYSTEM.INI` entries (`PNP_OMITTED` when 98/Me omits `[386Enh] mouse=` cleanly), live `HKEY_DYN_DATA\Config Manager\Enum` keyboard/mouse bus and problem codes, and UHCI/xHCI controller state.
- **Privacy**: The program uses focused window messages only (no global hooks) and records sanitized counts and classifications only — never typed text, raw scancodes or pointer coordinates.

Preserve the report after a clean guest shutdown or a verified offline checkpoint. Record whether events came from physical MTP, an external mouse, a serial bridge or a host test harness. The [98 SE and Me lab runs](../../docs/j516c-win9x.md) used simulated PS/2 events. Physical input has only been exercised on Windows 95.

## Mu keyboard patch

Mu includes the [MTP keyboard fix](https://github.com/aurora-silicon/mu/commit/db5c704) and gates on `CSM_BOOT_LEGACY_BIOS`, which applies to Windows 95, 98 FE, 98 SE and Me alike. It uses the existing USB HID to Set 1 table, consumes one keyboard report per poll including releases, and emits up to 20 keyboard transitions plus pointer motion and a tap pair (23 slots out of 32 supplied by the core). It includes neither a firmware blob nor the temporary loader.
