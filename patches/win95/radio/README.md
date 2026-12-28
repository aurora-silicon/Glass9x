# J516c Broadcom Wi-Fi bridge

This experimental ARM64 module owns the onboard BCM4388 in the temporary J516c UEFI session. It uses the Glass FullMAC, scan and signed-boot code. The Windows 95 [tray picker](../../../drivers/wifi/README.md) sends fixed-size commands over G9WB. Windows sends Ethernet frames through the [PCnet adapter](https://github.com/aurora-silicon/mu/pull/120) and runs its own DHCP client. No network connection on the boot Mac is used.

## Build the library

Use Python 3.11+, Git and Clang with the ARM64 Windows target. Put llvm-nm and llvm-ar on PATH or set LLVM_NM and LLVM_AR. Set GLASS to a local checkout of [Glass at e9671ea](https://github.com/aurora-silicon/Glass/tree/e9671ea3a5915aa8f95ff465dbcf0c067b2fc381), FIRMWARE to the private J516c wireless input directory and OUT to private scratch space outside the repositories. Start in the Glass9x root.

~~~sh
umask 077
python3 -B patches/win95/radio/build.py "$GLASS" "$FIRMWARE" "$OUT/library"
(cd "$OUT/library" && shasum -a 256 -c evidence.sha256)
~~~

The wireless manifest must match J516c, PCI 14e4:4434 and the six local assets for firmware, NVRAM, signature, CLM, transmit limits and calibration. Only use trusted inputs from the target. The packer checks the declared SHA-256 values. It adds fresh random bytes each time, so keep j516wifi.bin together with its own G9Image.h and G9Wifi.lib. Never publish these files, the generated Glass sources, a built firmware image or the private manifest.

## Integrate with a disposable boot

The library build above is independent of the lab boot code. For a complete overlay, use the matching one-boot AuroraCsm directory with the 504 MiB volatile disk, Aura block transfer, power polling, PCnet and the [768 MiB settings](../README.md) already in place. Apply [Mu #119](https://github.com/aurora-silicon/mu/pull/119) once. The CSM patch expects the temporary disk and capture hooks. A stock Mu checkout lacks those hooks and the patch should fail there.

~~~sh
python3 -B patches/win95/radio/build.py "$GLASS" "$FIRMWARE" "$OUT/manual" --csm "$CSM"
(cd "$OUT/manual" && shasum -a 256 -c evidence.sha256)
~~~

Inspect the overlay, then copy its contents into the disposable AuroraCsm build directory only. Rebuild with the Mu command below. Check the J516c target, wireless handoff and five disabled internal storage flags in the manifest. Serve the corresponding j516wifi.bin over the trusted local boot link. Disable uploads and traces. Use one vCPU with JIT off and keep network details out of recorded results.

~~~sh
(cd "$MU" && Tools/mu-build j516c --with csm --without storage --with wireless)
~~~

The glue uses J516c-specific PCI and DART mappings and polls the radio from firmware. Never enable it on another board. Opening the mailbox disables the temporary screen and disk capture paths for the rest of that session. Use only a disposable Windows disk and a trusted test network. Check the scan, association, DHCP and continued picker polling separately. Shut down the guest and return to a known-good firmware and disk to roll back.

The default build uses the manual picker. The [optional Keychain boot profile](../../../tools/autojoin/README.md) adds association before the guest starts.

### Firmware prerequisites

The lab used a staged Mu tree based on `a5c9dcd1a57a61df680bd96b765e914d1770a2ba`
with temporary disk transport, guest restart, SMC sampling and input
changes. A pristine checkout of that revision lacks the volatile boot
hooks. Verify the staged tree contains `TempSave`, `PollLegacyPower`
and the thermal timer before applying the overlay. Keep the unmodified
Mu tree separate. The library-only command works without these hooks.

The optional stationary-fan change targets Aura
`32824a70e6eefe831a92e933018c757fff834f4c`. See the
[cooling procedure](../cooling/README.md) for patch order and checks.
When AGX is attached, a failed checkpoint requests GPU shutdown
before the firmware parks. A successful in-guest reboot keeps the GPU live.

## Power across guest restarts

With `--csm` the builder applies [restart-power.patch](../restart-power.patch)
after the radio hooks. During a single-vCPU restart of the volatile HDD,
keep the parent firmware's sampling timer and SMC session alive. Disabling
TSO in the retiring machine's destructor also ends the Aura power session.
Detach that callback on the retiring copy only and request a fresh sample
for the next BIOS. The replacement guest inherits the original operations
table. Final exit and failed initialization still release host resources.

Use [the two-boot check](../../../docs/j516c-desktop.md) with the retained
disk. A stationary battery percentage alone cannot prove a live SMC.

## Windows 98 and Me profiles

The default remains `--guest win95` with the 504 MiB disk. For [Glass9x staging](../../../tools/win9x/README.md), choose one of the following firmware builds. Use the same unpublished volatile J516c CSM test source as above. The public Mu tree alone lacks the required boot hooks. For both 98 and Me, install NASM and include the matching `roms/csm_bios.asm` and preassembled `AuroraCsmBiosRom.h` in the input CSM tree.

~~~sh
python3 -B patches/win95/radio/build.py "$GLASS" "$FIRMWARE" "$OUT/98" --csm "$CSM" --guest win98
python3 -B patches/win95/radio/build.py "$GLASS" "$FIRMWARE" "$OUT/me" --csm "$CSM" --guest winme
(cd "$OUT/98" && shasum -a 256 -c evidence.sha256)
(cd "$OUT/me" && shasum -a 256 -c evidence.sha256)
~~~

Both profiles use a 1008 MiB RAM disk with a matching dirty bitmap. Serve `win98.hdd` and `win98.iso` for 98 or `winme.hdd` and `winme.iso` for Me. Me also applies [the EBDA patch](../../win9x/me-ebda.patch) to the copies. Its EBIOS driver failed at startup on the original 1 KiB layout. The patch reserves the whole page below VGA memory, updates the BIOS memory reports and makes IRQ12 read the segment from the BIOS data area. The builder then applies the [IDE BIOS patch](../../win9x/ide-bios.patch) on both 98 and Me. It checks the original 8 KiB ROM against the NASM source, assembles the new image, repairs the checksum and regenerates the embedded bytes. Do not mix a 98 or 95 ROM with the Me overlay. Apply each overlay to its own clean scratch tree, including the ROM subdirectory. Follow the firmware rebuild, storage and radio checks above.
