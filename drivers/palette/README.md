# G9XPAL.DRV

On the J516c test firmware, Windows 95's `VGA.DRV` selects the expected attribute indices in Mode `12h` (640×480×16 planar), but all sixteen selected DAC entries read back black. AuroraCsm then displays its text fallback colors, making the desktop rust-colored and active title bars red.

`G9XPAL.DRV` is an installable Win16 driver in NE format (`expected Windows version 0x030a`). It runs once per `DRV_ENABLE` message. It obtains DPMI descriptors (`INT 31h AX=0002h`) for the VGA option ROM (`0xC000`) and BIOS data area (`0x0040`), verifies descriptor readability and limits, the Aurora CSM signature, the PCI header and `1234:1111` ID, video mode `12h` (`BDA[0x49]`), and all sixteen attribute indices. Only if the entire selected palette reads back black does it program those DAC entries. It restores the attribute selector and DAC write index and leaves the attribute controller ready for an index. It installs no hooks and reserves no interrupt or I/O range.

## Windows 98 FE, 98 SE and Me applicability

**Do not stage `G9XPAL.DRV` blindly on Windows 98 FE, Windows 98 SE or Windows Me.**

- Run an unmodified disposable control boot first and verify display state with `G9XDISP.EXE`.
- **Omit `G9XPAL.DRV`** if the desktop already displays normal colors (for example, on updated VGA ROM firmware) or if the guest runs a non-planar VBE/LFB display driver (256-color, 16-bit or 32-bit mode).
- Stage `G9XPAL.DRV` on 98 FE/SE/Me **only as an opt-in diagnostic workaround** when the control boot stays on inbox `VGA.DRV` (640×480×4 planar Mode `12h`) and visibly reproduces the rust-background / red-title-bar blank-DAC symptom.
- **Ring-3 VGA I/O requirement**: `G9XPAL.DRV` accesses VGA ports `0x3C0`, `0x3C1`, `0x3C7`, `0x3C8`, `0x3C9` and `0x3DA` from a Win16 DLL during `DRV_ENABLE`. The firmware and `*vdd` environment must permit 16-bit display-stack access to those emulated ports. If normal Ring-3 I/O trapping blocks port access, staging `G9XPAL.DRV` unnecessarily can risk a fault or hang.
- **`SYSTEM.INI` `[boot]` `drivers=` differences**: Do not run `tools/stage-win95.py` against a 98/Me image. On Windows 98 FE/SE and Me, `[boot] drivers=` varies depending on ACPI vs APM (ACPI installs often list only `drivers=mmsystem.dll` without `power.drv`). If opt-in staging is needed on a disposable copy, copy `build/G9XPAL.DRV` to `C:\WINDOWS\SYSTEM\G9XPAL.DRV` and **append** ` G9XPAL.DRV` to the existing `[boot] drivers=` line without removing existing entries.
- **Unchanged limitations**: An intentionally black palette cannot be distinguished from uninitialized entries. The driver runs once at `DRV_ENABLE` and does not repair palette loss after display mode switches (`ChangeDisplaySettings`), full-screen DOS box switches (`Alt+Enter`) or APM/ACPI resume.

## Windows 95 baseline staging and checks

On Windows 95 OSR2, the [staging tool](../../tools/stage-win95.py) copies `build/G9XPAL.DRV` to `C:\WINDOWS\SYSTEM` and appends `G9XPAL.DRV` to `[boot] drivers=` in `SYSTEM.INI`. Recovery consists of returning to the untouched seed image.

Boot a control and a staged disposable copy with the same firmware, RAM and CPU settings. Capture the same screen after the desktop appears and inspect the desktop background, active title bar, gray controls and focus outline. Confirm the loaded disk contains the build's exact driver bytes, the original keyboard and mouse entries and no duplicate driver entries.

For the preservation test, use a disposable driver build named `G9XREF` with the same module name change in the NE header. Change the teal triplet from `0,32,32` to `16,32,8`. Compare the desktop with `G9XREF` alone to another boot with `G9XREF` followed by `G9XPAL`. Both must show the marker color. Compare captures at the same clock minute with the pointer stationary. Keep the reference build out of normal images.

On the 98 SE lab image the logo left a nonempty DAC. Disabling the logo alone still gave the wrong colors. The [staging tool](../../tools/win9x/README.md) with `--vga-palette` combines `Logo=0` on a fresh copy with driver registration. This restored the normal Setup colors. See the [test record](../../docs/j516c-win9x.md) for scope.
