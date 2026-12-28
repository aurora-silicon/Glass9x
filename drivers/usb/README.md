# Windows 95, 98 FE/SE and Me USB on J516c

Read-only USB enumeration validator, functional hotplug monitor (`G9XUSB.EXE`), and firmware path analysis for Windows 95 OSR2 (`4.00.1111`), Windows 98 FE (`4.10.1998`), Windows 98 SE (`4.10.2222`), and Windows Me (`4.90.3000`) under AuroraCsm on J516c (M3 Max, Mac15,9).

No Mac internal storage is exposed, no PCI or USB controller writes are issued, and no audio support is included.

---

## 1. Public Mu AuroraCsm USB Surface

Inspection of `origin/unified-windows:Silicon/Apple/AppleSiliconPkg/Application/AuroraCsm/` establishes what the x86 guest actually sees when `CsmUsbEnable=1` (`!M->Host.DisableUsb`):

| Guest PCI Function | Hardware ID / Resources | Mu AuroraCsm Implementation (`origin/unified-windows`) | Win9x Guest Behavior |
| --- | --- | --- | --- |
| `00:01.2` Intel PIIX3 UHCI USB 1.1 | `PCI\VEN_8086&DEV_7020`, class `0C0300`, BAR4 I/O `0xC040–0xC05F`, IRQ 11 (`INTD#`) | Register-level stub only (`AuroraCsmAudioUsb.c:2620-2797`). `UhciReset` sets `PortSc[0..1] = 0x0080` (`CCS=0`, permanently empty ports). `CsmUhciTick` increments `FrNum` at 1 kHz and **never** reads `FrBaseAdd`, executes QHs/TDs, performs DMA, or attaches devices. | Win98 FE/SE/Me load inbox `USB.INF` (`UHCD.SYS` + `USBD.SYS` + `USBHUB.SYS`) and start `8086:7020` and `USB\ROOT_HUB` cleanly in PnP (`TIER_1_PNP_HOST_ONLY`), but **zero USB devices can enumerate or transfer**. Stock Win95 OSR2 without `USBSUPP` leaves it unbound (Code 28). |
| `00:05.0` QEMU xHCI USB 3.0 | `PCI\VEN_1B36&DEV_000D`, class `0C0330`, BAR0 MMIO `0xFEBA4000–0xFEBA7FFF`, IRQ 11 (`INTA#`) | Emulated xHCI 1.0 with virtual Full-Speed HID Tablet (`0627:0001`, Port 1) and HID Keyboard (`0627:0002`, Port 2) (`AuroraCsmAudioUsb.c:1322-2618`). `CsmXhciFeedTablet` is wired in `AuroraCsmDevices.c:2864` only after a guest xHCI driver opens Slot EP1 IN; `CsmXhciFeedKeyboard` has **zero callers** in AuroraCsm. No physical USB passthrough exists. | Win95/98/Me have **no xHCI driver**. Expected to stay unbound (`Problem=28`, or `ABSENT` when `CsmUsbEnable=0`). Never bind an unsupported driver. |
| Physical Apple DWC3 / Type-C ports | Apple SoC MMIO behind DART IOMMUs (`AppleUsbTypeCBringupDxe`) | Owned exclusively by ARM64 UEFI (`XhciDxe`, `UsbBusDxe`, `UsbKbDxe`, `UsbMouseDxe`). Never passed through to the x86 guest. | Inaccessible from x86 guest; internal Mac NVMe/storage remains isolated. |

---

## 2. Shortest Safe Path for Real External USB Keyboards and Mice

### Recommended P1 Path: Host UEFI HID -> Existing Guest i8042 PS/2 Bridge

The shortest, safest path to real external USB keyboards and mice across **all four editions (Windows 95 OSR2, 98 FE, 98 SE, and Me)** requires **zero new Win9x kernel/WDM drivers**, **zero UHCI/xHCI DMA risk**, and **zero exposure of USB Mass Storage or Mac internal storage**:

1. All four Win9x editions already run verified inbox i8042 PS/2 drivers (`KEYBOARD.DRV`/`*vkd`, `MOUSE.DRV`/`*vmouse`/`MSMOUSE.VXD`, including 4-byte IntelliMouse wheel ID `0x03`) fed by `CsmDevicesProcessInput()` (`AuroraCsmDevices.c:2774-2910`).
2. Public Mu `AuroraCsmUefiHost.c` already partially bridges UEFI USB pointers and console input into `UefiPollInput()` -> `CSM_INPUT_*` -> i8042 PS/2 (`AuroraCsmUefiHost.c:2159-2222, 2808-2827`).
3. Closing **four bounded gaps inside ARM64 UEFI `AuroraCsmUefiHost.c`** (strictly on the host side, never touching Mu from this package) delivers reliable external USB keyboards and mice to Win95/98/Me:
   - **Targeted HID-only UEFI connect**: `DeviceBootManagerLib.c:868` drops USB keyboard from `ConIn` and skips `ConnectAll` to avoid a J704 `UsbRootHubInit` stall, leaving USB HID handles connected only on demand (`AuroraBios.c:618`, `ScanUsbHidOnDemand`). Connect **only** USB HID Boot Keyboard (`Class=0x03, SubClass=0x01, Protocol=0x01`) and Boot Mouse (`Class=0x03, SubClass=0x01, Protocol=0x02`) interfaces — **never** USB Mass Storage (`0x08`) or Audio (`0x01`).
   - **Boot-protocol USB HID keyboard diffing**: `AuroraCsmUefiHost.c:2183-2222` polls cooked `gST->ConIn->ReadKeyStroke()`, which strips held modifiers (Shift/Ctrl/Alt/Win), emits `KEY_DOWN`+`KEY_UP` on the same poll, and lacks F3–F7/F9/F11/F12/Insert/Home/End (`H->Keys[8]` is declared at line 179 but never populated). Polling 8-byte USB HID boot keyboard reports (`[Mods, 0, K0..K5]`) over `EFI_USB_IO_PROTOCOL` reuses the existing `CsmMtpKeyEvents()` + `mHidToPs2Set1[]` state-diffing code (`AuroraCsmUefiHost.c:1827-1905`) for full make/break, modifiers, and chords.
   - **Per-device pointer state + wheel + middle button**: `AuroraCsmUefiHost.c:2160-2180` uses `EFI_SIMPLE_POINTER_PROTOCOL` with a single shared `H->PrevMouseBtns` across all pointers, drops `St.RelativeMovementZ` (`Param4 = 0`), and omits middle click. Tracking per-device state (or polling boot-protocol USB mouse reports) fixes multi-pointer button clobbering and forwards wheel deltas through i8042 IntelliMouse (`MouseId=0x03`) or `G9TP` (`G9XSCRL.EXE`).
   - **Non-blocking BSP hotplug rescan**: `AuroraCsmUefiHost.c:2813` enumerates pointer handles once at CSM entry. Periodically reconciling newly attached/detached HID-only handles on BSP enables plugging/unplugging external USB keyboards and mice after Windows boots.

### Why Alternative Paths Are Longer / Unsafe for P1

- **Emulated PIIX3 UHCI TD/QH schedule engine + virtual USB HID (`AuroraCsmAudioUsb.c`)**: Requires implementing full UHCI DMA frame-list/QH/TD execution, USB control/interrupt transfers, port reset/hotplug, and virtual HID descriptors; still requires the same UEFI HID capture on host; **does not work on stock Windows 95 OSR2** (requires optional `USBSUPP`); and adds WDM/NTKERN DMA and shared-IRQ-11 complexity. Treat as an optional P2 extension for 98 SE/Me only after the PS/2 bridge path is proven.
- **Direct xHCI (`1B36:000D`) or physical Apple DWC3 passthrough**: Impossible on Win9x (no xHCI stack exists) and incompatible with AuroraCsm's storage/hardware isolation model.

---

## 3. PnP Driver Startup vs Functional USB vs Class Devices

`G9XUSB.EXE` explicitly separates four independent layers so a started UHCI controller and empty root hub are never misreported as working USB peripherals:

| Classification Tier (`USB_TIER`) | Meaning | `PNP_USB_HOST_STARTED` | `USB_FUNC_ENUM_ACTIVE` | `USB_CLASS_HID_INPUT_ACTIVE` |
| --- | --- | --- | --- | --- |
| `TIER_0_NO_USB_STACK_OR_DISABLED` | Firmware `CsmUsbEnable=0` (`8086:7020` absent) or stock Win95 OSR2 without `USBSUPP` (`UHCD.SYS` absent, Code 28 expected). | `NO` | `NO` | `NO` |
| `TIER_1_PNP_HOST_ONLY` | PCI UHCI (`8086:7020`) and `USB\ROOT_HUB` started in PnP, but **zero** non-hub USB devices enumerated. Expected on stock AuroraCsm J516c Win98 FE/SE/Me. | `YES` | `NO` | `NO` |
| `TIER_2_FUNC_USB_NO_CLASS` | Host + root hub started and `>= 1` non-root-hub `USB\` device started, but no class driver child started yet. | `YES` | `YES` | `NO` |
| `TIER_3_FUNC_CLASS_READY` | Host + root hub started, `>= 1` non-hub `USB\` device started, and `>= 1` USB class device (`HID`, `KBDHID`, `MOUHID`, external hub, or other non-audio class) started cleanly. | `YES` | `YES` | `YES` if `KBD` or `MOUSE` started |
| `TIER_ERR_PROBLEM` | Safe Mode, UHCI/RootHub/USB device/class PnP error, UHCI unbound despite `UHCD.SYS` present, unexpected xHCI binding, or storage isolation failure (`PCI\VEN_106B`, started AHCI `8086:2922`, or forbidden USB storage). | — | — | — |

Live devices are enumerated strictly from `HKEY_DYN_DATA\Config Manager\Enum`. Historical unplugged entries under `HKLM\Enum\USB` and `HKLM\Enum\HID` are reported separately (`REG_ENUM_*_HISTORY_COUNT`) and never counted as live. PS/2 input nodes (`ROOT\`, `BIOS\`, `ACPI\`, `*PNP0303`, `*PNP0F13`/`*PNP0F0E`) are reported separately from USB/HID class nodes (`HID\`, `USB\`), so `ACTIVE_INPUT_PATH` accurately reports `PS2_BRIDGE_ONLY`, `USB_HID_AND_PS2`, `USB_HID_ONLY`, or `NONE`. USB Audio (`USB\CLASS_01`, `MEDIA`) is accounted in `USB_AUDIO_IGNORED_COUNT` and never enabled.

---

## 4. OS Compatibility Matrix

| Edition | Build | Inbox USB Stack | Expected Stock J516c (`CsmUsbEnable=1`) | Expected Stock J516c (`CsmUsbEnable=0`) |
| --- | --- | --- | --- | --- |
| Windows 95 OSR2 | `4.00.1111` | Absent unless `USBSUPP` installed | `TIER_0_NO_USB_STACK_OR_DISABLED` (`8086:7020` & `1B36:000D` Code 28), `PS2_BRIDGE_ONLY` | `TIER_0_NO_USB_STACK_OR_DISABLED` (both absent), `PS2_BRIDGE_ONLY` |
| Windows 98 FE | `4.10.1998` | `NTKERN.VXD`, `UHCD.SYS`, `USBD.SYS`, `USBHUB.SYS`, `HIDUSB.SYS`, `HIDCLASS.SYS`, `KBDHID.VXD`, `MOUHID.VXD` | `TIER_1_PNP_HOST_ONLY` (`8086:7020` + `ROOT_HUB` started, `1B36:000D` Code 28, 0 devices), `PS2_BRIDGE_ONLY` | `TIER_0_NO_USB_STACK_OR_DISABLED` |
| Windows 98 SE | `4.10.2222` | Full inbox UHCI + HID stack | `TIER_1_PNP_HOST_ONLY`, `PS2_BRIDGE_ONLY` | `TIER_0_NO_USB_STACK_OR_DISABLED` |
| Windows Me | `4.90.3000` | Full inbox UHCI + HID + `USBSTOR` stack | `TIER_1_PNP_HOST_ONLY`, `PS2_BRIDGE_ONLY` | `TIER_0_NO_USB_STACK_OR_DISABLED` |

---

## 5. Guest Tool Usage (`G9XUSB.EXE`)

`G9XUSB.EXE` is a zero-CRT i486 Win32 PE32 GUI executable (subsystem `4.0`, ANSI, statically importing only Win95-safe exports from `KERNEL32.dll`, `USER32.dll`, `GDI32.dll`, and `ADVAPI32.dll`; `RegisterDeviceNotificationA` is dynamically resolved via `GetProcAddress` when present on 98/Me).

```bat
C:\G9X\G9XUSB.EXE /out:C:\G9X\USB01.TXT
C:\G9X\G9XUSB.EXE /require-usb /out:C:\G9X\USBFUNC.TXT
C:\G9X\G9XUSB.EXE /require-hid /out:C:\G9X\USBHID.TXT
C:\G9X\G9XUSB.EXE /monitor /out:C:\G9X\USBMON.TXT
C:\G9X\G9XUSB.EXE /monitor /headless /timeout:60 /poll:1000 /out:C:\G9X\USBMON.TXT
```

### Flags

- `/probe` (default): One-shot read-only inventory, report write, and sanitized serial emission.
- `/monitor`: Live hotplug monitor listening to `WM_DEVICECHANGE` (plus dynamic `RegisterDeviceNotificationA` for USB Device, USB Hub, and HID interface GUIDs when available) combined with order-independent `HKEY_DYN_DATA\Config Manager\Enum` live topology diffing. Renders a 16-color VGA-safe status window with `Rescan` (`F5`) and `Close` (`Esc`).
- `/headless`: With `/monitor`, runs as a hidden toolwindow for automated replay.
- `/out:<path>`: Output report file path (default `G9XUSB.TXT`).
- `/poll:<ms>`: Live topology poll cadence in `/monitor` mode (`250..10000`, default `1000`).
- `/timeout:<sec>`: Auto-exit duration in `/monitor` mode (`1..86400`).
- `/require-usb`: Require `USB_FUNC_ENUM_ACTIVE=YES` for exit `0` / `RESULT=PASS` (fails on `TIER_1_PNP_HOST_ONLY`).
- `/require-hid`: Require `USB_CLASS_HID_INPUT_ACTIVE=YES` (`USB_CLASS_KBD_STARTED > 0 || USB_CLASS_MOUSE_STARTED > 0`) for exit `0` / `RESULT=PASS`.
- `/no-usb-storage`: Fail (`RESULT=FAIL`, `REASON=USB_STORAGE_FORBIDDEN`) if any USB Mass Storage node is present.
- `/serial` / `/noserial`: Control COM1 (`0x3F8`) serial markers. **Safety gate**: `outb 0x3F8` executes **only** on Win9x when read-only AuroraCsm BIOS signatures (`0xC0000` VGA ROM, `0xE0000` RSDP, or `0xFE000` BIOS banner) are verified; non-AuroraCsm or NT hosts emit zero port I/O even if `/serial` is passed.

### Sanitized Fixed Serial Markers

All COM1 markers use fixed allow-listed tokens and unsigned integer counters — never raw VID/PIDs, serial numbers, device descriptions, or file paths:

```text
[G9XUSB] start mode=PROBE os=WIN98_SE
[G9XUSB] ctrl uhci=STARTED xhci=PROBLEM_28 other_started=0 roothub_started=1 roothub_problem=0
[G9XUSB] stack ntkern=1 uhcd=1 usbd=1 usbhub=1 hidusb=1 hidclass=1 kbdhid=1 mouhid=1
[G9XUSB] func pnp_host=1 usb_dev_started=0 usb_dev_problem=0 hid=0 kbd=0 mouse=0 exthub=0 stor=0 other=0
[G9XUSB] input path=PS2_BRIDGE_ONLY ps2_kbd=STARTED ps2_mouse=STARTED
[G9XUSB] guard mac_storage=OK_NO_MAC_STORAGE usb_storage=NONE
[G9XUSB] tier TIER_1_PNP_HOST_ONLY
[G9XUSB] result PASS reason=USB_PNP_HOST_ONLY_NO_DEVICES
[G9XUSB] done
```

In `/monitor` mode, startup emits `[G9XUSB] monitor ready` and each live hotplug transition emits `[G9XUSB] hotplug kind=ARRIVAL|REMOVAL|STATE_CHANGE|DEVCHANGE devchange=<N> arrivals=<N> removals=<N> changes=<N>` followed by the updated snapshot markers.

---

## 6. Isolated Cross-Build & E2E Verification

Run in isolation without modifying top-level build outputs by overriding `OUT` and `REPORT`:

```sh
make -C drivers/usb verify OUT=/path/to/scratch/G9XUSB.EXE
make -C drivers/usb e2e OUT=/path/to/scratch/G9XUSB.EXE REPORT=/path/to/scratch/usb-e2e.json
```

`verify` audits the PE32 headers (`pei-i386`, non-zero `BaseOfData`, OS/Subsystem `4.0`, deterministic timestamp), exact Win95-safe DLL allow-list, i486-only ISA, zero `in` instructions, and at most one gated COM1 `out` instruction. `e2e` adds full import-symbol allow-list checking, deterministic rebuild SHA-256 matching, and 10 end-to-end Win95/98SE/Me + hotplug + storage-guard + sanitization scenarios against `g9xusb.c`.

---
