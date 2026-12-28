# Windows 95 keyboard and pointer

The J516c keyboard and trackpad connect to Apple MTP. The test firmware supplies the trackpad firmware privately, decodes the MTP reports and routes them to the guest i8042 controller. The normal Windows 95 PS/2 stack receives those events. A guest input INF cannot repair a missing MTP handoff.

| Device | Interface exposed to Windows | Windows 95 path |
| --- | --- | --- |
| Keyboard | 0x60 and 0x64, IRQ 1 | KEYBOARD.INF, *PNP0303, KEYBOARD.DRV and *vkd |
| Relative pointer | i8042 AUX, IRQ 12 | MSMOUSE.INF, *PNP0F0E or *PNP0F13, MOUSE.DRV, *vmouse and MSMOUSE.VXD |

These are the expected inbox paths on build 1111. Use the actual detected devices during Setup. Preserve a working keyboard and mouse configuration. Check for missing PS/2 reporting, a disabled auxiliary port, wrong IRQ or an incompatible mouse driver before attributing a failure to MTP. A detected mouse alone cannot demonstrate motion or button release.

## Exercise in Windows

Build with MinGW-w64 for i686 from the repository root using **make baseline**. On the disposable guest, run this command from Start → Run. Choose a fresh report name for each run.

~~~bat
C:\G9X\G9XINPT.EXE /out:C:\G9X\INPUT01.TXT /timeout:120
~~~

With the window focused, press and release Tab. Move the pointer at least 32 pixels across the window, then press and release the left button inside the target. The test requires a key release, multiple movement events and a complete click. Escape, closing early and timeout count as failures. The program handles its own window messages. It records counts, Windows version, capabilities and driver checks. It does not record typed text or pointer coordinates. Output replaces the named file.

Preserve the report after a clean guest shutdown or a verified checkpoint. Record whether events came from physical MTP, an external mouse, a serial bridge or a host test harness. A host test verifies the guest path only. Separate tests are needed for key rollover, repeats, right click, scrolling, gestures and resume.

## Mu keyboard patch

[The companion patch](auroracsm-mtp-keys.patch) is based on the same Mu revision as the [IDE patch](../storage). It uses the existing USB HID to Set 1 table. In legacy mode it consumes one keyboard report per poll, including releases. It releases old keys, updates modifiers and presses newly held keys. Reordered entries, duplicate usages and rollover reports must not generate phantom transitions. The menu and UEFI paths keep their original shortcut handling.

The legacy poller needs 23 event slots for the worst case of six releases, eight modifier changes, six presses, relative motion and a tap pair. The core supplies 32. This patch assumes a working DockChannel path and a separately supplied trackpad firmware image. It includes neither a firmware blob nor the temporary loader.
