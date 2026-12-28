<div align="center">

<img src="docs/assets/glass9x-logo.png" alt="Glass9x pixel-art flag in Aurora colors" width="112" />

# Glass9x

**Windows 95 OSR2, Windows 98 SE and Windows Me on Apple silicon** · [Aurora Silicon](https://github.com/aurora-silicon)

[![Branch: unified-windows](https://img.shields.io/badge/branch-unified--windows-2ea44f.svg)](https://github.com/aurora-silicon/Glass9x/tree/unified-windows)
[![Windows 9x: 95 OSR2 · 98 SE · Me](https://img.shields.io/badge/Windows%209x-95%20OSR2%20%C2%B7%2098%20SE%20%C2%B7%20Me-0078D6.svg)](#editions-and-hardware-support)
[![Physically Tested: J516c (M3 Max)](https://img.shields.io/badge/Hardware%20Tested-J516c%20%28M3%20Max%29-555555.svg)](#editions-and-hardware-support)
[![Guest ABI: i486 PE32 / Win16 / DOS](https://img.shields.io/badge/Guest%20ABI-i486%20PE32%20%2F%20Win16%20%2F%20DOS-4c1.svg)](#architecture-and-adt-plumbing)

[Stack](#stack) · [Highlights](#highlights) · [Editions & Hardware](#editions-and-hardware-support) · [Device Matrix](docs/devices.md) · [Architecture & ADT](#architecture-and-adt-plumbing) · [Unified Drivers & Labs](#unified-drivers-and-desktop-labs) · [Build & Workflows](#build-staging-and-verification) · [Layout](#repository-layout) · [Docs & References](#documentation-and-references)

</div>

> [!WARNING]
> Glass9x is experimental. Use a disposable RAM disk and keep the Mac's physical storage inaccessible. Keep Windows media, firmware, credentials and logs outside Git. Only use the experimental graphics DLLs on disposable copies.

**Start here** · [Build the guest tools](#build-staging-and-verification) · [Find your Mac](docs/devices.md) · [See the J516c test record](docs/j516c-desktop.md) · [Browse the software and conformance archive](docs/references.md)

## Stack

One shared x86 stack serves all three Windows editions on `unified-windows`. Mu's AuroraCsm executes the original Windows binaries and presents PC-compatible devices. ARM64 firmware runs the physical controllers. The guest drivers use the interfaces that firmware exposes.

| Repository | Branch / Base | Role |
| :--- | :--- | :--- |
| [`aurora-silicon/Glass9x`](https://github.com/aurora-silicon/Glass9x/tree/unified-windows) *(this repo)* | **`unified-windows`** | Shared Windows 95 OSR2, 98 FE/SE, and Me guest drivers, diagnostics, desktop helpers, G9R1 graphics converters, native panel minidriver, and ARM64 firmware overlays |
| [`aurora-silicon/aura`](https://github.com/aurora-silicon/aura/tree/unified-windows) | **`unified-windows`** | EL2 bootloader, hardware handoff, volatile boot/proxy transport, and EL2 SMC power service (`CSM_SMC=1`, `hv_csm_smc.c`) |
| [`aurora-silicon/mu`](https://github.com/aurora-silicon/mu/tree/unified-windows) | **`unified-windows`** *(J516c desktop uses `b74d4ae8`)* | Project Mu UEFI firmware and [AuroraCsm](https://github.com/aurora-silicon/mu/tree/b74d4ae8663e7285572f005f0f6b9e4f8d8c3594/Silicon/Apple/AppleSiliconPkg/Application/AuroraCsm) legacy BIOS / x86 PC platform |
| [`aurora-silicon/Glass`](https://github.com/aurora-silicon/Glass/tree/unified-windows) | **`unified-windows`** | Windows 11 ARM64 drivers (`AppleAgxWddm`, `AppleBcmWifi`, DCP/RTKit/DART portable cores compiled verbatim — never vendored — by Glass9x ARM64 overlays) |
| [`aurora-silicon/mesa`](https://github.com/aurora-silicon/mesa/tree/unified-windows) | **`unified-windows`** | Offline shader compiler (`mesa_clc`, G15C CODE/USC/loader templates) used to build the optional J516c G9R1 AGX compute shader |
| [`aurora-silicon/GlassXP`](https://github.com/aurora-silicon/GlassXP) | — | Sibling project for Windows 2000, XP (x86/x64), and Server 2003 (NT 5 family) |
| [`aurora-silicon/Glass7`](https://github.com/aurora-silicon/Glass7) | — | Sibling project for Windows Vista SP2 and Windows 7 SP1 (NT 6.0/6.1) |

> [!NOTE]
> The [J516c desktop build](patches/win9x/README.md) exports a pinned public Mu tree, applies the volatile disk, BIOS, VGA, input and power changes here, then composes the edition-specific overlay. Wireless and touch firmware, Windows media and test profiles stay private. Use a disposable RAM disk and keep storage disabled. See [offline checkpoint recovery](tools/win9x/checkpoint.md) before rebooting.

---

## Highlights

- **One guest package** for Windows 95 OSR2, 98 SE and Me. The [J516c desktop tests](docs/j516c-desktop.md) cover boot, IDE, input, power, Wi-Fi and 3D rendering.
- **Apple GPU rendering** through experimental OpenGL, DirectDraw and Direct3D 7 converters. The M3 Max matched the reference renderer in [2,239 selected draws per edition](docs/j516c-desktop.md#extended-desktop-and-graphics-verification). [Game and API coverage](tools/win9x/lab/game-paths.md) remains partial.
- **Native panel mode** with a 3456 × 2234 framebuffer, 192 DPI, brightness keys and [measured DCP timing](drivers/display/panel/). A 120 Hz scanout test does not measure game frame rates.
- **Multi-device inventory** across 68 targets. [Inspect a board](docs/devices.md) and package the same two read-only probes for every edition.

## Editions and Hardware Support

### Guest Operating Systems

| Edition | Build | FAT16 disk | J516c evidence |
| --- | --- | --- | --- |
| Windows 95 OSR2 | 4.00.1111 | 504 MiB | [Installed desktop](docs/j516c-win95.md), [768 MiB and RetroZilla](docs/j516c-win95-768.md), [APM and SMC](docs/j516c-power.md) |
| Windows 98 SE | 4.10.2222 | 1008 MiB | [Installed desktop and protected-mode IDE](docs/j516c-win9x.md) |
| Windows Me | 4.90.3000 | 1008 MiB | [Installed desktop and protected-mode IDE](docs/j516c-win9x.md) |
| Windows 98 FE | 4.10.1998 | 1008 MiB | Recognized by staging tools. No hardware boot result. |

### Apple Silicon Hardware

The **16-inch MacBook Pro with Apple M3 Max** (`J516c`, `Mac15,9`, `T6031`, board `0x46`) is the only machine with a qualified desktop profile. The [device matrix](docs/devices.md#adt-coverage) lists the other 67 inventory targets, including 25 with live ADTs and 42 with restore-image evidence alone.

Physical USB hotplug, audio, suspend and resume, IDE bus-master DMA, general display mode changes and external displays remain unqualified. Follow the [driver-specific notes](#unified-drivers-and-desktop-labs) before testing a feature.

## Architecture and ADT Plumbing

Windows 95, 98, and Me run unmodified x86 binaries against a virtual PC chipset presented by AuroraCsm. A guest PCI ID alone says nothing about the physical Apple Silicon controller behind it. Glass9x enforces a strict separation between **ARM64 ADT-driven hardware ownership** and **unified x86 Win9x guest software**:

```mermaid
flowchart TB
    iboot["Apple iBoot + Apple Device Tree (ADT)"]
    aura["aura — EL2 Bootloader, Volatile Transport & SMC Service (CSM_SMC=1)"]

    subgraph fw["ARM64 Firmware Boundary (Mu AuroraCsm + Glass9x Overlays)"]
        adt["ADT Admission & Hardware Ownership (SGX/AGX · DCP/DART · MTP · Wi-Fi · SMC)"]
        csm["AuroraCsm x86 Interpreter — PC Chipset, BIOS/APM, i8042, IDE, PCnet, VGA/BGA"]
        abi["Bounded Guest ABIs: G9SM · G9TP · G9WB · G9R1 (Ports 0x50A0-0x50B0)"]
    end

    subgraph guest["Unified x86 Guest (Windows 95 OSR2 · Windows 98 SE · Windows Me)"]
        inbox["Inbox Drivers: VGA.DRV · ESDI_506.PDR · KEYBOARD/MOUSE · PCnet · VPOWERD"]
        pkg["Shared Package: G9START · G9XSMC · G9XSCRL · G9XWIFI · G9XDISP/STOR/INPT/USB/APM"]
        labs["Optional Labs: G9PANEL.DRV (3456x2234) · G9XGPU/G9XGL/G9XD3D/OPENGL32/DDRAW"]
    end

    refs["Upstream Portable Cores (Referenced Verbatim): Glass · Mesa"]

    iboot --> aura --> adt
    refs -.-> adt
    adt <--> csm
    adt <--> abi
    csm <--> inbox
    abi <--> pkg
    abi <--> labs
```

### Multi-Device ADT Plumbing

The [catalog importer](tools/win9x/import_adts.py) reads pinned revisions of the [public ADT collection](https://github.com/aurora-silicon/adt-collection) and the [Glass SKU table](https://github.com/aurora-silicon/Glass/tree/unified-windows/tools/profiles). The [selector](tools/win9x/devices.py) checks the chosen board against a reviewed [target manifest](targets/j516c/target.json) before admitting hardware backends. The firmware checks the live machine again before touching hardware.

Use the [device guide](docs/devices.md) for lookup by board, alias, chip and board ID, or a redacted public tree. The [contribution rules](AGENTS.md) explain how to add a board without forking the guest drivers.

### Unified Guest Surface & Bounded ABIs (x86 Side)

The guest tools share the same virtual PC hardware and bounded guest contracts — no Apple MMIO addresses, DMA descriptors, raw firmware blobs, or shader binaries cross into x86:

| Interface | Guest Address / Bus | Direction | Shared Win9x Consumer |
| :--- | :--- | :--- | :--- |
| **Virtual PC chipset** | PCI Bus `00` (`1234:1111` VGA/BGA, `8086:7010` PIIX3 IDE, `8086:7020` UHCI, `1022:2000` PCnet; `1B36:000D` xHCI & `8086:2922` AHCI unbound) | Emulated PC I/O | Inbox Win9x drivers + `G9XPCI.COM`, `G9XBUS.EXE`, `G9XDISP.EXE`, `G9XSTOR.EXE`, `G9XUSB.EXE` ([`docs/auroracsm-bus00.txt`](docs/auroracsm-bus00.txt)) |
| **PS/2 Input Bridge** | i8042 `0x60`/`0x64` (`IRQ 1` keyboard, `IRQ 12` 3-byte / IntelliMouse `0x03` pointer) | Apple MTP → x86 | Inbox `KEYBOARD.DRV`/`MOUSE.DRV`/`MSMOUSE.VXD` + `G9XINPT.EXE` ([`drivers/input/README.md`](drivers/input/README.md)) |
| **APM 1.2 BIOS** | `INT 15h AX=5300h..5310h` (`*PNP0C05`) | Aura SMC → BIOS → `VPOWERD` | Native `SYSTRAY.EXE` battery meter + `G9XAPM.COM` / `G9XAPM.EXE` ([`tools/g9xapm/README.md`](tools/g9xapm/README.md)) |
| **`G9SM` Telemetry** | BIOS ROM `0x000FD000` (32 B seqlock, read-only) | ARM64 → x86 | `G9XSMC.EXE` and `G9XAPM.EXE` cross-check ([`drivers/smc/README.md`](drivers/smc/README.md)) |
| **`G9TP` Scroll Counter** | BIOS ROM `0x000FD040` (16 B, read-only) | ARM64 MTP → x86 | `G9XSCRL.EXE` fallback scrolling (`WM_VSCROLL`) ([`drivers/trackpad/README.md`](drivers/trackpad/README.md)) |
| **`G9WB` Wi-Fi Control** | BIOS ROM `0x000FD070` + bounded control I/O | Bidirectional scan/status/join | `G9XWIFI.EXE` tray picker + optional Keychain auto-join ([`drivers/wifi/README.md`](drivers/wifi/README.md)) |
| **`G9R1` Graphics Protocol** | 32-bit I/O ports `0x50A0–0x50B0` (packet, data, status, adapter ID, retrace timing) | Bounded commands → ARM64 CPU or AGX | `G9XGPU.DLL`, `G9XGL.DLL`, `G9XD3D.DLL`, `OPENGL32.DLL`, `DDRAW.DLL` ([`drivers/graphics/README.md`](drivers/graphics/README.md)) |

---

## Unified Drivers and Desktop Labs

| Subsystem | Documentation | Programs and artifacts |
| --- | --- | --- |
| **Shared Win9x Package** | [`tools/win9x/`](tools/win9x/README.md) | `G9START.EXE`, `G9XBUS.EXE`, `Glass9x-J516c.zip` |
| **Display & VGA Audit** | [`drivers/display/`](drivers/display/README.md) | `G9XDISP.EXE`, `validate_inf.py`, `g9xdisp.inf` *(95-only)* |
| **Mode `12h` Palette Repair** | [`drivers/palette/`](drivers/palette/README.md) | `G9XPAL.DRV` |
| **Native Panel Lab (Opt-in)** | [`drivers/display/panel/`](drivers/display/panel/README.md) | `G9PANEL.DRV`, `G9DPI.EXE`, `G9SIZE.EXE`, `HDTEST.EXE` |
| **3D / 2D Graphics Converters** | [`drivers/graphics/`](drivers/graphics/README.md) | `G9XGPU.DLL`, `G9XGL.DLL`, `G9XD3D.DLL`, `OPENGL32.DLL`, `DDRAW.DLL` + 10 clients and two optional compatibility tools |
| **Keyboard & Pointer Input** | [`drivers/input/`](drivers/input/README.md) | `G9XINPT.EXE`, `auroracsm-mtp-keys.patch` |
| **Trackpad Scroll & Settings** | [`drivers/trackpad/`](drivers/trackpad/README.md) | `G9XSCRL.EXE`, `run_e2e.py` |
| **Storage (IDE & Persistence)** | [`drivers/storage/`](drivers/storage/README.md) · [`patches/win9x/`](patches/win9x/) | `G9XIDE.COM`, `G9XSTOR.EXE`, `auroracsm-ide-chs-identify.patch`, `ide-bios.patch`, `me-ebda.patch` |
| **USB Diagnostics & Guard** | [`drivers/usb/`](drivers/usb/README.md) | `G9XUSB.EXE` |
| **SMC Telemetry & Cooling** | [`drivers/smc/`](drivers/smc/README.md) · [`patches/win95/cooling/`](patches/win95/cooling/README.md) | `G9XSMC.EXE`, `restart-power.patch`, `aura-stationary-fans.patch` |
| **APM Acceptance Tools** | [`tools/g9xapm/`](tools/g9xapm/README.md) | `G9XAPM.COM`, `G9XAPM.EXE` |
| **Wi-Fi Picker & Radio Bridge** | [`drivers/wifi/`](drivers/wifi/README.md) · [`patches/win95/radio/`](patches/win95/radio/README.md) · [`tools/autojoin/`](tools/autojoin/README.md) | `G9XWIFI.EXE`, J516c BCM4388 ARM64 bridge, Keychain auto-join |
| **Win95 768 MiB & RetroZilla** | [`patches/win95/`](patches/win95/README.md) | `csm_ram.py`, `thermal-poll.patch`, RetroZilla shims, `G9RAM.EXE`, `G9WEB.EXE` |

### Physical J516c Verification Summary

The [hardware record](docs/j516c-desktop.md) distinguishes physical tests from host checks. The comparison runs used a disposable single-vCPU guest. The latest presentation fix was retested on all three editions on the host and on 98 SE on the J516c.

| Verification Pass (J516c Physical) | Windows 95 OSR2 (`4.00.1111`) | Windows 98 SE (`4.10.2222`) | Windows Me (`4.90.3000`) |
| :--- | :--- | :--- | :--- |
| **Installed desktop, IDE (PIO) & Wi-Fi/DHCP** | Explorer, `BOOTLOG` `ESDI_506` (128 MiB baseline) & 768 MiB + RetroZilla, BCM4388 auto-join + DHCP ACK, live APM/SMC (single boot; no restart exercise) | Explorer, 2 IDE channels / 1 ESDI disk (PIO), 8+32 MiB files retained across restart, Wi-Fi + DHCP ACK, live APM/SMC on both boots | Explorer, 2 IDE channels / 1 ESDI disk (PIO), 8+32 MiB files retained across restart, Wi-Fi + DHCP ACK, live APM/SMC on both boots |
| **G15C AGX 10-client comparison (Dec 28, 2026)** | **239/239** GPU submissions matched (11,957,248 color / 3,122,176 depth) | **239/239** GPU submissions matched (re-verified with front-buffer `G9_SHOW` fix) | **239/239** GPU submissions matched (11,957,248 color / 3,122,176 depth) |
| **Optional native panel (`3456 × 2234 × 32`, 192 DPI)** | Explorer + exercise/probe passed; 120 DCP intervals in `1.000035 s` | Explorer + exercise/probe (`0.999991 s`) and normal desktop (`1.000008 s`) | Explorer + exercise/probe passed; 120 DCP intervals in `0.999956 s` |

---

## Build, Staging, and Verification

### Prerequisites

- **Guest binaries & offline staging:** `make`, `nasm`, MinGW-w64 (`i686-w64-mingw32-gcc` and binutils), `python3` (`>= 3.10`; `>= 3.11` for radio/RetroZilla scripts), `mtools`, and `7z` (plus optional `pefile` for cabinet/import checks and `npm` for RetroZilla shims).
- **ARM64 firmware overlays (optional):** Homebrew `llvm` (`clang`, `llvm-ar`, `llvm-lib`, `llvm-nm`, `lld-link`) and unmodified local checkouts of [`Glass`](https://github.com/aurora-silicon/Glass/tree/unified-windows), [`mu`](https://github.com/aurora-silicon/mu/tree/unified-windows), [`aura`](https://github.com/aurora-silicon/aura/tree/unified-windows), and [`mesa`](https://github.com/aurora-silicon/mesa/tree/unified-windows).
- Keep all Windows disks, firmware outputs, wireless assets, and serial captures offline and outside this repository.

### Top-Level Build Targets

```sh
# List the checked-in multi-device ADT catalog (targets/adt.json)
make win9x-devices

# Read-only PCI/USB inventory archive for any indexed board (build/Glass9x-<board>-inventory.zip)
GLASS9X_TARGET=j813 make win9x-inventory

# Shared Win9x guest package (build/Glass9x-J516c.zip — 13 tools + TARGET.JSN + optional VGA/G9XPAL.DRV)
make win9x-package

# G9R1 graphics converter lab archive (build/Glass9x-G9R1-Lab.zip — 5 DLLs + 10 test clients)
make win9x-graphics-package

# Also include G9EXT.EXE and DDFSTEST.EXE in Glass9x-G9R1-Lab-Extended.zip
make win9x-graphics-extended-package

# Optional game launchers and a diagnostic DLL under drivers/graphics/build/game-lab/
make win9x-game-lab

# Optional J516c native 3456x2234 Win16 display driver and DPI helpers
make win9x-panel

# Isolated host/lab replay helpers (G9XLAB.DRV, G9XTEST.DRV, LAB.EXE, VERIFY.EXE; excluded from release)
make win9x-lab

# Windows 95 OSR2 minimal baseline (G9XPCI.COM, G9XPAL.DRV, G9XIDE.COM, G9XINPT.EXE)
make baseline
```

The [offline checks and expected hashes](docs/devices.md#verification-on-28-december-2026) use local clones in `$ADT` and `$GLASS`, a private output directory in `$PRIVATE` and an extracted Windows Setup source in `$SETUP_SOURCE`.

```sh
python3 -B tools/win9x/verify_devices.py "$ADT" "$GLASS" > build/devices.json
python3 -B drivers/trackpad/run_e2e.py --work-dir "$PRIVATE/input-e2e"
make -C drivers/usb e2e REPORT="$PRIVATE/usb-e2e.json"
python3 -B drivers/graphics/agx/verify_e2e.py "$GLASS" "$PRIVATE/agx-e2e"
python3 -B tools/win9x/check_media.py --graphics "$SETUP_SOURCE"
```

### Shared Win9x Staging (Windows 98 SE, Me & Fresh 95 OSR2)

See [`tools/win9x/README.md`](tools/win9x/README.md) for complete setup and replay steps. Use a `1008 MiB` single-partition FAT16 disk for Windows 98 / Me (`SETUP /P I` for APM) or `504 MiB` for a fresh OSR2 install, and always stage onto a new disposable copy:

```sh
make win9x-package
python3 -B tools/win9x/stage.py "$DOS" "$PRIVATE/seed.hdd" --setup 98se > "$PRIVATE/seed.json"
python3 -B tools/win9x/stage.py "$CHECKPOINT" "$PRIVATE/test.hdd" \
  --previous "$PRIVATE/seed.json" > "$PRIVATE/test.json"
python3 -B drivers/display/validate_inf.py --audit --guest-image "$PRIVATE/test.hdd@@32256"
```

- Pass `--setup me` for Windows Me or `--setup 98` for Windows 98 FE.
- Add `--vga-palette` **only** if an unmodified control boot reproduces blank-DAC Mode `12h` colors; never stage `G9XDISP.INF` into Windows 98 or Me.
- For the optional graphics lab, native panel, or persistent two-boot disk exercise, follow [`drivers/graphics/README.md`](drivers/graphics/README.md), [`drivers/display/panel/README.md`](drivers/display/panel/README.md), and [`tools/win9x/lab/README.md`](tools/win9x/lab/README.md).

### Windows 95 OSR2 Baseline Workflow

Keep the existing OSR2 seed (`504 MiB` disposable FAT16 disk image) and one-shot shell separate from the generic 98/Me staging workflow. The input exercise builds as a Windows GUI executable with subsystem version `4.0`. Review [`docs/j516c-win95.md`](docs/j516c-win95.md) before applying the two Mu patches.

| Component | Purpose |
| :--- | :--- |
| [Palette driver](drivers/palette/README.md) | Win16 installable driver (`G9XPAL.DRV`) for the blank VGA DAC on the test firmware |
| [VGA binding](drivers/display/README.md) | Optional Windows 95-only device-specific INF (`G9XDISP.INF`) for manual testing with inbox VGA |
| [Input](drivers/input/README.md) | Mu keyboard patch and Win32 exercise (`G9XINPT.EXE`) for the PS/2 keyboard and pointer |
| [Storage](drivers/storage/README.md) | Mu IDE geometry and addressing fix with a real-mode DOS sector comparison (`G9XIDE.COM`) |

```sh
make baseline
python3 drivers/display/validate_inf.py --guest-image original.hdd@@32256
python3 tools/stage-win95.py --ide-check original.hdd test.hdd > stage.json
```

The staging tool reads the original image as a regular file, checks the single-partition layout, FAT copies, kernel build, and known boot driver list, stages the files, and verifies contents before publishing a new read-only disk. Use a new output path and run only in an isolated guest with writes going to RAM or a disposable overlay:

- Without flags, staging adds only `G9XPAL.DRV` and its `SYSTEM.INI` registration.
- `--tools` also copies the DOS probes, input exercise, and optional INF to `C:\G9X` (the INF stays inactive).
- `--ide-check` includes those files and runs the read-only IDE comparison from `AUTOEXEC.BAT` before each Windows boot, replacing `C:\G9X\IDE.TXT` on the disposable copy.

Keep the boot log enabled. After a run with `--ide-check`, export an offline read-only checkpoint and verify it:

```sh
python3 tools/verify-win95.py checkpoint.hdd > report.json
```

The report compares guest files to local build outputs and checks specific boot events and DOS results; visual desktop and physical input checks remain separate. To roll back, discard the overlay and boot the untouched seed with its original firmware.

For the **768 MiB OSR2 profile and RetroZilla patch**, see [`patches/win95/README.md`](patches/win95/README.md) (repeatable memory check and local browser diagnostic), [`drivers/wifi/README.md`](drivers/wifi/README.md) (Wi-Fi picker), [`patches/win95/radio/README.md`](patches/win95/radio/README.md) (optional BCM4388 firmware bridge), [`tools/autojoin/README.md`](tools/autojoin/README.md) (optional macOS Keychain pre-boot WPA2 join), and [`docs/j516c-win95-768.md`](docs/j516c-win95-768.md) (boot, thermal-poll, and input replay results).

### PCI Inventory (DOS & Win9x)

Copy `build/G9XPCI.COM` onto a disposable real-mode DOS boot disk (for Windows Me, use external DOS boot media). At the DOS prompt, before starting Windows:

```bat
G9XPCI.COM > BUS00.TXT
TYPE BUS00.TXT
```

`G9XPCI.COM` queries the PCI BIOS and scans all device and function numbers on bus zero (including functions without a populated function zero), performs zero configuration writes, and exits with code `1` if PCI BIOS is missing or no devices answer. Inside Windows 95, 98, or Me, compare against `C:\G9X\G9XBUS.EXE` and the [sample AuroraCsm bus 00 enumeration](docs/auroracsm-bus00.txt) (11 functions returned on a single-vCPU 128 MiB DOS host run). Enumeration establishes PCI presence only; desktop and physical device functionality require separate validation per edition.

---

## Repository Layout

| Path | Purpose |
| :--- | :--- |
| [`drivers/`](drivers/) | Unified Win9x drivers, diagnostics, and labs: [`display/`](drivers/display/README.md) (+ [`panel/`](drivers/display/panel/README.md)), [`graphics/`](drivers/graphics/README.md) (+ [`agx/`](drivers/graphics/agx/README.md)), [`input/`](drivers/input/README.md), [`palette/`](drivers/palette/README.md), [`smc/`](drivers/smc/README.md), [`storage/`](drivers/storage/README.md), [`trackpad/`](drivers/trackpad/README.md), [`usb/`](drivers/usb/README.md), and [`wifi/`](drivers/wifi/README.md) |
| [`patches/`](patches/) | Firmware and guest patches: [`patches/win95/`](patches/win95/README.md) (768 MiB RAM, `thermal-poll.patch`, `restart-power.patch`, [`cooling/`](patches/win95/cooling/README.md), [`radio/`](patches/win95/radio/README.md), RetroZilla, auto-join) and [`patches/win9x/`](patches/win9x/) (`ide-bios.patch`, `me-ebda.patch`) |
| [`targets/`](targets/) | Sanitized multi-device ADT index ([`adt.json`](targets/adt.json)) and qualified target profiles ([`j516c/target.json`](targets/j516c/target.json)) |
| [`tools/`](tools/) | Packaging, ADT device selection (`devices.py`, `import_adts.py`), staging, and verification tooling: [`tools/win9x/`](tools/win9x/README.md) (+ [`lab/`](tools/win9x/lab/README.md)), [`tools/g9xapm/`](tools/g9xapm/README.md), [`tools/g9xide/`](tools/g9xide/), [`tools/g9xpci/`](tools/g9xpci/), [`tools/j516c/`](tools/j516c/), [`tools/win95/`](tools/win95/), [`tools/autojoin/`](tools/autojoin/README.md), `stage-win95.py`, and `verify-win95.py` |
| [`docs/`](docs/) | Multi-device matrix, references, architecture notes, and per-edition hardware/host verification records |
| [`Makefile`](Makefile) | Top-level targets (`baseline`, `win9x`, `win9x-devices`, `win9x-inventory`, `win9x-package`, `win9x-graphics`, `win9x-graphics-package`, `win9x-panel`, `win9x-lab`) |
| [`AGENTS.md`](AGENTS.md) | Repository working rules, E2E testing discipline, disposable-disk policy, and artifact sanitization |

---

## Documentation and References

| Document | Contents |
| :--- | :--- |
| [`AGENTS.md`](AGENTS.md) | Repository workflow, E2E verification standards, disposable-disk and artifact hygiene rules |
| [`docs/devices.md`](docs/devices.md) | Multi-device Apple Silicon hardware matrix, ADT plumbing requirements, and bring-up status |
| [`docs/references.md`](docs/references.md) | Archive.org software and conformance kits, game benchmarks, [vibe98](https://git.nhaiden.io/niklas/vibe98) and upstream references |
| [`docs/j516c-desktop.md`](docs/j516c-desktop.md) | J516c physical desktop, G15C AGX compute, game API, cooling, and restart verification records (95 OSR2, 98 SE, Me) |
| [`docs/j516c-win9x.md`](docs/j516c-win9x.md) | J516c Windows 98 SE and Me installed desktop, protected-mode IDE, archive-bit staging, and Setup results |
| [`docs/j516c-win95.md`](docs/j516c-win95.md) | J516c Windows 95 OSR2 baseline verification and [`docs/j516c-win95.json`](docs/j516c-win95.json) sanitized checkpoint |
| [`docs/j516c-win95-768.md`](docs/j516c-win95-768.md) | J516c Windows 95 OSR2 768 MiB RAM, RetroZilla, thermal-poll input stall replay, and Keychain auto-join results |
| [`docs/j516c-power.md`](docs/j516c-power.md) | J516c Windows 95 APM + SMC power verification and [`docs/j516c-apm.txt`](docs/j516c-apm.txt) filtered report |
| [`docs/win9x-display-input.md`](docs/win9x-display-input.md) | Shared Win95 / 98 FE / 98 SE / Me display, palette, input, and storage compatibility matrix and version limits |
| [`docs/win9x-identity.md`](docs/win9x-identity.md) | Dynamic `HKLM\Enum` Device Manager identity labeling rules, host attestation gates, and failure modes |
| [`docs/auroracsm-bus00.txt`](docs/auroracsm-bus00.txt) | Sample AuroraCsm PCI bus 00 inventory (11 functions) |

---

## Remaining Work and Contributing

Start with the [device guide](docs/devices.md) and [AGENTS.md](AGENTS.md). Submit changes to `unified-windows` following [Aurora’s contributor policy](https://github.com/aurora-silicon/.github/blob/main/CONTRIBUTING.md). Report the machine, firmware, OS builds, test results and gaps for Windows 95 OSR2, 98 SE and Me. Keep board-specific data out of shared x86 drivers.

Glass9x is independent experimental software and is not affiliated with or endorsed by Apple Inc. or Microsoft Corporation. Apple, Mac, MacBook Pro, and Apple Silicon are trademarks of Apple Inc. Windows, DirectDraw, and Direct3D are trademarks of Microsoft Corporation.
