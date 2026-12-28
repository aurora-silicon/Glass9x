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
