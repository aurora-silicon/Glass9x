# Windows 95, 98 FE, 98 SE and Me: Display, Input and Storage on J516c AuroraCsm

This document ports the J516c Windows 95 OSR2 baseline for **display, palette, input and storage** to **Windows 98 First Edition (`4.10.1998`)**, **Windows 98 Second Edition (`4.10.2222`)** and **Windows Me (`4.90.3000`)** running on the same AuroraCsm virtual PC platform.

See [J516c verification](j516c-win9x.md) for the exact guest builds, Setup results and remaining hardware checks.

## 1. J516c AuroraCsm Hardware Surface Relevant to Win9x

AuroraCsm exposes the same virtual PC chipset to all four Win9x operating systems (see [auroracsm-bus00.txt](auroracsm-bus00.txt)):

| Bus / Device | Hardware ID / Ports | Role on Win95 / 98 FE / 98 SE / Me |
| --- | --- | --- |
| Display (`00:02.0`) | `PCI\VEN_1234&DEV_1111` (class `030000`), VGA `0x3B0–0x3DF`, Bochs BGA `0x01CE`/`0x01CF`, 16 MiB LFB at `0xE0000000`, VBE 3.0 + EDID 1.3 Option ROM at `0xC0000` | Inbox `VGA.DRV` + `*vdd` (640×480×16 planar Mode `12h`). No inbox Win9x Bochs/VBE linear framebuffer miniport exists. |
| Keyboard (`i8042`) | Ports `0x60`/`0x64`, IRQ 1 (`Root\*PNP0303` or `ACPI\PNP0303`) | Inbox `KEYBOARD.INF`, `KEYBOARD.DRV`, `*vkd`. Fed from Apple MTP via the Mu legacy keyboard patch. |
| Pointer (`i8042 AUX`) | Ports `0x60`/`0x64`, IRQ 12 (`*PNP0F13` / `*PNP0F0E` or `ACPI\PNP0F13`) | Inbox `MSMOUSE.INF`, `MOUSE.DRV`, `*vmouse`, `MSMOUSE.VXD`. Supports 3-byte PS/2 and IntelliMouse 4-byte wheel knock (`200, 100, 80 -> ID 0x03`). |
| USB 1.1 (`00:01.2`) | `PCI\VEN_8086&DEV_7020` (Intel PIIX3 UHCI, IRQ 11) | Empty root ports (no USB HID devices attached). Win98 FE/SE/Me load inbox `uhcd.sys` if USB is enabled in firmware. |
| USB 3.0 (`00:05.0`) | `PCI\VEN_1B36&DEV_000D` (QEMU xHCI, IRQ 11) | No Win9x driver exists. Expected to remain unbound (Device Manager Code 28) if USB is enabled; PS/2 remains active. |
| Primary/Secondary IDE (`00:01.1`) | `PCI\VEN_8086&DEV_7010` (Intel PIIX3 Bus Master IDE, `0x1F0`/`0x3F6` IRQ 14, `0x170`/`0x376` IRQ 15) | Inbox `MSHDC.INF`, `IOS.VXD`, `ESDI_506.PDR`. Primary master = virtual HDD; secondary master = optional ATAPI CD-ROM. |
| AHCI SATA (`00:1F.2`) | `PCI\VEN_8086&DEV_2922` (Intel ICH9 AHCI, IRQ 11) | No Win9x inbox driver. **Must stay unbound/disabled** (Code 28 / Code 22); never force an IDE driver onto it. |

---

## 2. OS Compatibility Matrix & Version Limitations

| Component | Windows 95 OSR2 (`4.00.1111`) | Windows 98 FE (`4.10.1998`) | Windows 98 SE (`4.10.2222`) | Windows Me (`4.90.3000`) |
| --- | --- | --- | --- | --- |
| **`G9XDISP.INF`** (`drivers/display`) | Optional manual test only (via `C:\G9X`, never `WINDOWS\INF`) | **DO NOT INSTALL** (95-only INF takeover hazard) | **DO NOT INSTALL** (95-only INF takeover hazard) | **DO NOT INSTALL** (95-only INF takeover hazard) |
| **Display driver path** | Inbox `MSDISP.INF` (`VGA.DRV`, `*vdd`) | Inbox `MSDISP.INF` `PCI\CC_0300` (`Standard PCI Graphics Adapter (VGA)`) | Inbox `MSDISP.INF` `PCI\CC_0300` (`Standard PCI Graphics Adapter (VGA)`) | Inbox `MILLDISP.INF` `PCI\CC_0300` (`Standard PCI Graphics Adapter (VGA)`) |
| **`G9XPAL.DRV`** (`drivers/palette`) | Staged for unfixed-DAC test firmware (verified) | **Opt-in only** if control boot shows blank-DAC rust/red colors in Mode `12h` | **Opt-in only** if control boot shows blank-DAC rust/red colors in Mode `12h` | **Opt-in only** if control boot shows blank-DAC rust/red colors in Mode `12h` |
| **Input stack** | `Root\*PNP0303`, `Root\*PNP0F0E`/`*PNP0F13`; `SYSTEM.INI` `[386Enh]` | `ACPI\PNP0303`/`PNP0F13` or `Root\*`; PnP registry often omits `[386Enh] mouse=` | `ACPI\PNP0303`/`PNP0F13` or `Root\*`; PnP registry often omits `[386Enh] mouse=` | `ACPI\PNP0303`/`PNP0F13` or `Root\*`; PnP registry omits `[386Enh] mouse=` |
| **Scroll wheel** | 3-byte PS/2 + optional `G9XSCRL.EXE` | Native `WM_MOUSEWHEEL` if IntelliMouse negotiated, else `G9XSCRL.EXE` | Native `WM_MOUSEWHEEL` if IntelliMouse negotiated, else `G9XSCRL.EXE` | Native `WM_MOUSEWHEEL` if IntelliMouse negotiated, else `G9XSCRL.EXE` |
| **Storage driver** | Inbox `MSHDC.INF`, `IOS`, `ESDI_506.PDR`; DMA off by default | Inbox `MSHDC.INF`, `IOS`, `ESDI_506.PDR`; DMA off by default | Inbox `MSHDC.INF`, `IOS`, `ESDI_506.PDR`; DMA off by default | Inbox `MSHDC.INF`, `IOS`, `ESDI_506.PDR`; **DMA often auto-enabled (unverified)** |
| Volatile FAT16 disk | 504 MiB | 1008 MiB | 1008 MiB | 1008 MiB |
| **`G9XIDE.COM`** (`tools/g9xide`) | Real-mode DOS / `AUTOEXEC.BAT` before `WIN.COM` | Real-mode DOS / `AUTOEXEC.BAT` before `WIN.COM` | Real-mode DOS / `AUTOEXEC.BAT` before `WIN.COM` | **External DOS boot floppy/ISO only** (Me ignores `AUTOEXEC.BAT` commands) |
| Win32 diagnostics | OSR2 control | Untested | Tested during Setup | Tested during Setup |

### Key version limitations to guard against

1. **No 95-only INF takeover on 98 FE/SE/Me**:
   - Windows 98 uses `MSDISP.INF` and Windows Me uses `MILLDISP.INF`. Each binds `PCI\VEN_1234&DEV_1111` through compatible ID `PCI\CC_0300`.
   - `drivers/display/g9xdisp.inf` matches the explicit ID `PCI\VEN_1234&DEV_1111` (which outranks `PCI\CC_0300` and can also hijack a third-party VBE/LFB driver), copies Win95-only `[Prev.DelReg]`/`[VGA.AddReg]` keys, and lacks `CopyFiles`, `DriverVer` and catalog metadata.
   - `drivers/display/validate_inf.py` now inspects `KERNEL32.DLL` and refuses to validate `g9xdisp.inf` against any Windows 98 or Windows Me image.
2. **No blind `G9XPAL.DRV` staging on 98 FE/SE/Me**:
   - `G9XPAL.DRV` requires Ring-3 access to emulated VGA ports `0x3C0–0x3DA` during `DRV_ENABLE` and only repairs a completely black 16-entry Mode `12h` DAC.
   - On Windows 98 FE, 98 SE and Me, never run `tools/stage-win95.py`. Always boot an unmodified disposable control copy first. If colors are already normal (or a non-planar VBE/LFB driver is active), omit `G9XPAL.DRV`.
   - When the control reproduces the Mode 12h color problem, follow the [palette procedure](../drivers/palette/README.md) on a fresh copy.
   - `G9XPAL.DRV` does not repair palettes after display mode changes, full-screen DOS box transitions (`Alt+Enter`) or resume.
3. **Storage limits and DMA caution on 98 FE/SE/Me**:
   - Use the fixed FAT16 geometry in the table above. Larger disk configurations have not been qualified.
   - Check `PNP_ESDI_DMA_ENABLED` before testing writes. Bus Master DMA writes are unverified on AuroraCsm IDE.
   - **Windows Me real-mode DOS removal**: Windows Me does not execute commands from `C:\AUTOEXEC.BAT` or offer F8 real-mode DOS on `C:`. Never stage `G9XIDE.COM` into `AUTOEXEC.BAT` on Me, and never run `G9XIDE.COM` inside a Windows DOS box (`G9XIDE.COM` checks `INT 2Fh AX=1600h` and exits with code 1 if Windows Enhanced Mode is active).
4. **Firmware prerequisites unchanged**:
   - The two Mu patches (`drivers/input/auroracsm-mtp-keys.patch` and `drivers/storage/auroracsm-ide-chs-identify.patch`) target Mu base `a5c9dcd1a57a61df680bd96b765e914d1770a2ba` and apply equally to Win95, 98 FE, 98 SE and Me because all boot in `CSM_BOOT_LEGACY_BIOS`.
   - Keep the thermal-poll queue fix (`patches/win95/thermal-poll.patch`) to avoid 128-byte i8042 queue overflows under pointer bursts.
   - Keep JIT disabled and internal Mac storage disabled in firmware during experimental bring-up.

---

## 3. Staging and validation

Follow the [shared build and staging steps](../tools/win9x/README.md). Run the offline display audit on the original image and its prepared copy. Test an unmodified display stack before deciding whether to use the optional palette repair.

Boot the disposable copy under AuroraCsm (JIT disabled, internal storage disabled) and run all three read-only Win32 validators from Start -> Run (use fresh filenames per boot):

~~~bat
C:\G9X\G9XDISP.EXE /out:C:\G9X\DISP01.TXT
C:\G9X\G9XSTOR.EXE /out:C:\G9X\STOR01.TXT
C:\G9X\G9XINPT.EXE /probe /out:C:\G9X\INPRB01.TXT
C:\G9X\G9XINPT.EXE /out:C:\G9X\INPT01.TXT /timeout:120
~~~

Verify the exported reports from an offline read-only checkpoint:

- **`DISP01.TXT`**: Expect `RESULT=PASS`, `REASON=DISPLAY_OK`, `SAFE_MODE=0`, `CSM_VGAROM=AURORA_CSM_1234_1111`, `PNP_PCI_1234_1111=STARTED`, `PNP_DISP_INF=MSDISP (98) or MILLDISP (Me)` on 98 or `PNP_DISP_INF=MILLDISP` on Me, `TAKEOVER_CHECK=OK`, `PALETTE_CHECK=OMITTED_DEFAULT_OK`.
  - Visually inspect the desktop: if Mode `12h` (`DISPLAY_MODE_CLASS=VGA_PLANAR_16`) shows the blank-DAC rust background and red active title bar, use the optional palette procedure on another copy on a fresh disposable copy; otherwise leave `G9XPAL.DRV` omitted.
- **`STOR01.TXT`**: Expect `RESULT=PASS`, `REASON=STORAGE_OK`, `SAFE_MODE=0`, `SYS_DRIVE_LBA28_SAFE=YES`, `IOS_NOIDE_FLAG=CLEAR`, `PNP_PIIX3_IDE=STARTED`, `PNP_PIIX3_INF=MSHDC`, `PNP_IDE_PORTDRV=ESDI_506`, `PNP_ESDI_STARTED >= 1`, `PNP_AHCI_2922=UNBOUND_EXPECTED` (or `ABSENT`).
  - Note `PNP_ESDI_DMA_ENABLED`: if non-zero (especially on Windows Me), record explicitly that DMA was active and test write stability separately on a disposable copy (or test with DMA disabled in Device Manager as a PIO control).
- **`INPRB01.TXT` & `INPT01.TXT`**: Expect `RESULT=PASS` (`REASON=PROBE_OK` for `/probe`, `REASON=ALL_GESTURES_VERIFIED` for interactive), `PNP_KBD_STATE=STARTED`, `PNP_MOUSE_STATE=STARTED`, `INI_MOUSE_VXD` either `OK`, `VMOUSE_ONLY` or `PNP_OMITTED`, and `PCI_XHCI_000D=PROBLEM_28` (or `ABSENT`). Record whether input came from physical MTP or a host harness.

### Recovery

Preserve reports outside the guest. Discard the temporary copy and boot the unmodified seed with its original firmware. Keep the 95, 98 and Me firmware and disk profiles separate.
