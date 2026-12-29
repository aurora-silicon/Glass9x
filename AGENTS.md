# Working in this repository

## Shared firmware

- Keep BIOS, virtual devices and reusable desktop firmware in Mu. Keep fan control in Aura. This tree owns guest drivers, board adapters and assembly of the client profile. Never import tools or headers from a sibling legacy Glass checkout.
- Update the Mu commit and SHA-256 of each deterministic `source.json` together. Rebuild each supported export from the exact Git archive and review its file list before changing the pins. Reject modified inputs and test an offline disposable boot before any live hardware session. Keep RAM boot, lab display access, network and cooling opt-in.
- Record the firmware hashes, guest edition, stage results, thermal samples and shutdown evidence for each physical test. Separate host verification from hardware qualification.

## Privacy, local assets, and storage safety

- Keep Windows media, keys, firmware, calibration blobs, raw Apple Device Trees, private dumps, DDKs/WDKs, credentials and generated binaries local and outside Git.
- Inspect all diagnostic artifacts, logs, manifests and reports for identifiers before publication (never publish serial numbers, MLB, ECID/die IDs, Wi-Fi or Bluetooth MACs, SSIDs/passphrases, volume labels, calibration data, raw memory dumps or local user paths).
- Use disposable disk copies for bring-up (`umask 077`, private output paths outside the repo). Keep physical internal Mac storage inaccessible to experimental guests (verify all ANS/storage flags stay disabled in volatile Mu/Aura builds and never pass physical block devices to staging tools).

## One driver stack for Windows 95 OSR2, Windows 98 SE and Windows Me

- Target `unified-windows`. Every shared driver, probe, package and firmware interface must work on **95 OSR2 (4.00.1111), 98 SE (4.10.2222) and Me (4.90.3000)**. Preserve existing 98 FE detection. FE results cannot substitute for SE.
- Extend the canonical drivers in `drivers/`. Never fork them by OS, model or chip. Gate genuine differences by guest build, observed capability or measured hardware quirk in shared code. Keep common files identical across editions.
- Keep the Win95 ABI floor for Win32 programs. Use i486 PE32, subsystem 4.0, ANSI entry points and no CRT. Verify imports against actual guest exports. Keep Win16 and DOS probes compatible with their original loaders.
- Preserve the [504 MiB OSR2 seed and one-shot shell](patches/win95/README.md) and the [1008 MiB 98 SE and Me workflow](tools/win9x/README.md). Keep the display INF 95-only. Use the palette repair only for a verified blank Mode 12h DAC. Me needs external DOS media for real-mode probes.
- ARM64 owns physical controllers and DMA. x86 uses enumerated PC devices and bounded interfaces (`G9SM`, `G9TP`, `G9WB`, `G9R1`). Validate versions, lengths, offsets, ownership and stale data on both sides. Never pass host pointers or physical MMIO addresses to a guest.

## Adding a Mac

1. Read [the device guide](docs/devices.md) and the [Glass architecture](https://github.com/aurora-silicon/Glass/blob/unified-windows/docs/driver-unification.md). Check siblings with the same chip, a different board, or different integrated peripherals.
2. Use public reviewed trees from [adt-collection](https://github.com/aurora-silicon/adt-collection) and the pinned Glass SKU data. Refresh `targets/adt.json` with `tools/win9x/import_adts.py`. Never hand-edit generated rows. Resolve source disagreements before enabling a backend. Missing values stay unknown.
3. Start with `make win9x-inventory GLASS9X_TARGET=j813` as an example. Replace j813 with the intended board. Use the two probes on all three guests when available. Guest PCI identities only describe the virtual devices.
4. Add `targets/<board>/target.json` with measured identity and required ADT nodes. Bind each reviewed capability explicitly in `tools/win9x/devices.py`. Reuse Glass family code and keep measured exceptions narrow. Never copy another board’s register table and rename it. A new board must not inherit J516c labels, battery, panel or radio by default.
5. In firmware, check live `/chosen/chip-id` and `/chosen/board-id`, controller nodes, resource bounds, firmware ABI, RAM ownership and conflicts before any hardware write. Use [GPU admission](drivers/graphics/agx/firmware/host.inc) and [DCP admission](drivers/display/panel/panel.inc) as examples. On the guest, check OS, AuroraCsm and live service headers before any device I/O or registry write. Keep device names accurate.
6. Exercise the selected board, a same-chip sibling, an unknown target, a conflicting receipt and missing resources. Verify failed selections leave disks untouched. Preserve the J516c path. Keep unsupported boards inventory-only until the applicable code and evidence exist.

### No guessed hardware support

- **Never guess, extrapolate or silently enable unverified hardware.** Sharing a SoC die or marketing name does not guarantee identical panel timing, DCP DART stream IDs, wireless chip/OTP, fan count, GPU firmware UUID/InitData layout or carveouts.
- Require explicit verification before enabling any hardware-backed path:
  - **AGX compute (`drivers/graphics/agx/`)**: verified chip/board ID, recognized GPU firmware UUID/InitData layout, verified MMIO/carveouts, matching `../AuroraSilicon` GPU core family and a matching Mesa shader target (never reuse `drivers/graphics/compile_g15c.py` G15C code on another GPU generation).
  - **Native DCP panel (`drivers/display/panel/`)**: verified `asi_dcp_board_*` descriptor, exact GOP geometry/pixel format, verified inherited DART streams and a framebuffer aperture covering `XRES * YRES * 4` (keep VGA 640x480 as the recovery path).
  - **Wireless (`patches/win95/radio/`)**: verified radio family, PCI ID, DART partition/RID, OTP identity and user-extracted per-machine firmware manifest; never bind Broadcom glue to Apple N1/Centauri or unsupported radios.
  - **SMC and cooling (`patches/win95/cooling/`, `drivers/smc/`)**: never assume dual-fan `J516c` curves on single-fan, fanless (e.g. MacBook Air) or desktop Macs, and never write SMC keys from Win9x.
  - **Identity (`tools/j516c/identity.c`, `OEMINFO.INI`, `G9_ADAPTER`)**: never stamp another Mac's model, GPU, display or radio label onto an unrecognized or unverified machine; leave unknown capabilities generic or absent.
- Report qualification status honestly (`untested`, host-built, host-emulated, or hardware-verified); never claim physical support without on-device runs.

### Reuse family code

Compile the portable cores from the caller's Glass checkout. See the [AGX](drivers/graphics/agx/build.py), [panel](drivers/display/panel/build.py) and [wireless](patches/win95/radio/build.py) builders. Keep Mesa shader generation offline. Do not vendor upstream source trees or commit compiler outputs.

### Packaging

- Keep guest archives reproducible, guest-only and shared across Win95 OSR2, Win98 SE and WinMe (`make win9x-package` via `tools/win9x/package.py` with deterministic ordering, `README.TXT`, `SHA256.TXT` and archive readback verification). Follow [docs/devices.md](docs/devices.md) for any device-selected packaging rules or commands.
- Keep opt-in artifacts separate from the baseline package: `make win9x-graphics-package` (`tools/win9x/package.py --graphics`) for the graphics lab DLLs/clients and `make win9x-panel` for native panel guest files, preserving VGA as the recovery profile.
- Exclude lab-only binaries and markers (`VERIFY.EXE`, `LAB.EXE`, `G9XLAB.DRV`, `G9XTEST.DRV`, `PERSIST.MRK`), Microsoft Windows/WDK files, Apple firmware/radio/calibration blobs, built UEFI/Aura images and credentials from Git and guest archives.
- Keep guest filenames 8.3 FAT16-safe under `C:\G9X\` and `C:\WINDOWS\SYSTEM\` and stage only into new private read-only copies outside Git (`tools/win9x/stage.py`).

### Failure behavior

- **Fail closed before side effects.** Any mismatch in OS version, AuroraCsm signature, `chip-id`/`board-id`, SMBIOS/registry target, ADT node, firmware UUID, carveout/RAM overlap, occupied DART slot, SHA-256 digest, disk geometry, FAT16 consistency or existing INI/registry values must stop cleanly with zero MMIO writes, zero port I/O, zero registry writes and zero disk mutations. Never silently fall back to another board's descriptor or constants.
- **No silent CPU or unsafe hardware fallback.** On an AGX hardware draw error, timeout, fault or comparison mismatch, return failure to the caller without silently falling back to CPU rendering (`drivers/graphics/agx/firmware/platform.c`).
- **Retain live DMA until reboot.** Keep firmware-visible GPU/UAT/DCP allocations reserved until full reboot; never free, unmap or recycle live DMA pages after an error, and never retry a failed hardware boot in the same session.
- **Preserve recovery and thermal safety.** Keep the VGA framebuffer intact until DCP scanout adoption succeeds (`drivers/display/panel/panel.c`), release open SMC/fan sessions cleanly on every terminal exit and error path without bypassing firmware thermal limits or disarm latches (`patches/win95/cooling/`), and never write SMC keys from Win9x.
- **Degrade safely in guest utilities.** Validate headers, seqlocks, validity masks and value ranges; report `Unavailable`, `STALE` or `RANGE ERROR` (or exit cleanly) when host services are absent; never execute unguarded Ring-3 port I/O on NT/Wine or non-Aurora hosts and never clobber custom Device Manager names or bindings.

## Testing

- Prefer end-to-end tests and produce a repeatable, verifiable artifact. Never write unit tests after writing code. Before isolated testing, document how the system could fail. Establish actual E2E coverage before deleting a redundant test and keep tests that catch distinct failures. Split test cleanup among parallel agents with separate file ownership.
- Run `make win9x-package`, affected lab targets and the [catalog and archive checks](docs/devices.md#reproduce-the-catalog-and-package-checks). Check real Setup exports with `tools/win9x/check_media.py` and audit the [display INF](drivers/display/validate_inf.py). Run affected [host exercises](README.md#build-staging-and-verification).
- Report 95 OSR2, 98 SE and Me separately. Include machine, SoC, OS build, firmware, exact source revisions, tested capabilities, repeatable steps and sanitized evidence. Distinguish compilation, emulator runs and physical boots. Mark untested combinations explicitly. A collected ADT, API export or screenshot cannot establish working hardware.
- Follow [Aurora's contribution policy](https://github.com/aurora-silicon/.github/blob/main/CONTRIBUTING.md), including human DCO certification. Include cross-device and cross-edition risks in the PR.
