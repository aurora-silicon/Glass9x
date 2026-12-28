# Display binding and read-only validation (Windows 95, 98 FE/SE and Me)

For the 3456 × 2234 desktop, 192 DPI, DCP brightness and 120 Hz mode,
see the [optional panel profile](panel/). It uses a 32 MiB aperture and
a separate minidriver. Keep the VGA recovery image available.

The baseline J516c AuroraCsm presents `PCI\VEN_1234&DEV_1111` (PCI class `030000`, Bochs VBE Dispi `0x01CE`/`0x01CF`, VBE 3.0 Option ROM at `0xC0000`, 16 MiB LFB at `0xE0000000` and EDID 1.3 via `INT 10h AX=4F15h`).

- **Windows 95 OSR2**: Boots through inbox `MSDISP.INF` Standard Display Adapter (VGA, `VGA.DRV`, `*vdd`, 640×480 16-color Mode `12h`). Keep that working path for recovery.
- **Windows 98 FE, Windows 98 SE and Windows Me**: The inbox display INF (`MSDISP.INF` on 98 and `MILLDISP.INF` on Me) matches `PCI\CC_0300` (`Standard PCI Graphics Adapter (VGA)`) using each OS's own `VGA.DRV`, VDD settings and registry schema. **Do not stage or install `G9XDISP.INF` on Windows 98 FE/SE or Me.**

## Why `G9XDISP.INF` is Windows 95-only

`G9XDISP.INF` is a manual-only Windows 95 OSR2 experiment that matches `PCI\VEN_1234&DEV_1111` with Windows 95 `MSDISP.INF` registry entries (`[Prev.DelReg]`, `[VGA.AddReg]`, `[VGA.PosDup]`). It supplies no binaries, no `CopyFiles`, no `DriverVer` and no VBE/LFB modes.

Installing it on Windows 98 FE, 98 SE or Me risks an explicit hardware-ID takeover (`PCI\VEN_1234&DEV_1111` outranks inbox `PCI\CC_0300` and can override a separately installed VBE/high-color driver) while writing Windows 95-only registry entries. Never place `G9XDISP.INF` in `WINDOWS\INF` or `WINDOWS\INF\OTHER` on any OS.

## Offline INF validation and image audit

From the repository root, run the offline validator against `g9xdisp.inf` or a licensed, read-only offline disk image (FAT16 or FAT32; pass `image@@offset` or a whole MBR disk image):

~~~sh
python3 drivers/display/validate_inf.py --check-inf
python3 drivers/display/validate_inf.py --guest-image win95.hdd@@32256
python3 drivers/display/validate_inf.py --audit --guest-image win98se.hdd
~~~

- Without `--audit`, `validate_inf.py` checks `KERNEL32.DLL` (`VS_FIXEDFILEINFO`), strictly **refuses** Windows 98 FE (`4.10.1998`), 98 SE (`4.10.2222`) and Me (`4.90.3000`) images, and validates Windows 95 `MSDISP.INF` compatibility.
- With `--audit`, it performs a read-only inspection on Win95, 98 FE/SE or Me and prints sanitized JSON reporting OS edition, inbox display INF `PCI\CC_0300` coverage, `SYSTEM.INI` `display.drv` and `G9XPAL.DRV` registration, accidental `WINDOWS\INF\G9XDISP.INF` staging hazards, and OS-specific recommendations.

## On-guest read-only display validator (`G9XDISP.EXE`)

Build from the repository root with i686 MinGW-w64:

~~~sh
make -C drivers/display verify
~~~

Copy `build/G9XDISP.EXE` into `C:\G9X` on a disposable guest copy and run:

~~~bat
C:\G9X\G9XDISP.EXE /out:C:\G9X\DISP01.TXT
~~~

`G9XDISP.EXE` is a zero-CRT i486 Win32 executable (PE subsystem 4.0) that performs zero raw hardware I/O and zero registry writes. It records sanitized OS edition, Safe Mode status, AuroraCsm `0xC0000` Option ROM check, GDI resolution/color depth/palette caps, dynamic `EnumDisplayDevicesA` state (98/Me), `SYSTEM.INI` display and `G9XPAL.DRV` status, and live `HKEY_DYN_DATA\Config Manager\Enum` status for `PCI\VEN_1234&DEV_1111` and `*PNP0900`. It explicitly flags duplicate display adapters, accidental `G9XDISP.INF` takeover on 98/Me, or `G9XPAL.DRV` registered under a non-planar display mode.

For Windows 95 OSR2 manual testing of `G9XDISP.INF`, open the existing adapter's Driver page in Device Manager on a disposable copy, choose Have Disk -> `C:\G9X\G9XDISP.INF`, select `AuroraCsm Standard VGA Display Adapter`, restart, confirm one display adapter with no conflicts, and revert by discarding that copy.

See the [Setup results](../../docs/j516c-win9x.md) for 98 SE and Me. A working VGA screen during Setup does not establish a started display device in the final installation.
