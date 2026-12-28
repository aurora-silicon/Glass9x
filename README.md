# Glass9x

Windows 95, Windows 98 (first and second editions) and Windows Me driver bring-up for Apple silicon. The first target is the **M3 Max, J516c**.

[Mu’s AuroraCsm](https://github.com/aurora-silicon/mu/tree/a5c9dcd1a57a61df680bd96b765e914d1770a2ba/Silicon/Apple/AppleSiliconPkg/Application/AuroraCsm) executes the x86 guest and presents PC devices. The ARM64 firmware owns the physical controller interfaces. Windows runs its original x86 binaries and loads drivers for the devices it can enumerate. A guest PCI ID alone says nothing about the physical Apple controller behind it.

## Shared Win9x drivers

Run `make win9x-package` for the [shared guest package](tools/win9x/README.md). The [verification record](docs/j516c-win9x.md) separates Setup tests from hardware results. Keep the OSR2 seed and one-shot shell in the Windows 95 workflow.

## Windows 95 baseline

| Component | Purpose |
| --- | --- |
| [Palette driver](drivers/palette) | Win16 installable driver for the blank VGA DAC on the test firmware |
| [VGA binding](drivers/display) | Optional device-specific INF for manual testing with the inbox VGA driver |
| [Input](drivers/input) | Mu keyboard patch and a Win32 exercise for the PS/2 keyboard and pointer |
| [Storage](drivers/storage) | Mu IDE geometry and addressing fix with a DOS sector comparison |

The guest runs on experimental firmware. These packages assume a working Windows 95 OSR2 boot path and a 504 MiB disposable FAT16 disk image. The two Mu patches target the revision linked above. They do not include the separate VM86, BIOS, VGA and temporary disk changes needed by the J516c boot experiment. See the [verification record](docs/j516c-win95.md) before using them.

### Build and stage

Use NASM, Make, MinGW-w64 with an i686 target, Python 3 and mtools. Keep the licensed Windows disk offline and outside the repository. The input exercise is built as a Windows GUI executable with subsystem version 4.0.

~~~sh
make baseline
python3 drivers/display/validate_inf.py --guest-image original.hdd@@32256
python3 tools/stage-win95.py --ide-check original.hdd test.hdd > stage.json
~~~

The staging tool reads the original as a regular file, checks the single-partition layout, FAT copies, kernel build and known boot driver list, then stages the driver and verifies file contents before publishing a new read-only disk. Use a new output path. Run only in an isolated guest with writes going to RAM or a disposable overlay.

- Without flags, staging adds only G9XPAL.DRV and its SYSTEM.INI registration.
- **--tools** also copies the DOS probes, input exercise and optional INF to C:\G9X. The INF stays inactive.
- **--ide-check** includes those files and runs the read-only IDE comparison from AUTOEXEC.BAT before each Windows boot. Each run replaces C:\G9X\IDE.TXT on the disposable copy.

Keep the boot log enabled. After a run with **--ide-check**, save an offline read-only checkpoint and export the checks.

~~~sh
python3 tools/verify-win95.py checkpoint.hdd > report.json
~~~

The report compares guest files to local build outputs and checks specific boot events and DOS results. A visual desktop check and physical input exercise are separate. To roll back, discard the overlay and boot the untouched seed with its original firmware.

### PCI inventory

Copy `build/G9XPCI.COM` into a disposable DOS boot disk. At the DOS prompt, before starting Windows, run the following.

```bat
G9XPCI.COM > BUS00.TXT
TYPE BUS00.TXT
```

The probe queries the PCI BIOS and scans all device and function numbers on bus zero, including functions without a populated function zero. It exits with code 1 if PCI BIOS is missing or no devices answer. It performs no configuration writes. Redirection creates the requested report.

Compare the result to the [sample enumeration](docs/auroracsm-bus00.txt). An AuroraCsm host run using a DOS boot disk, one virtual CPU and 128 MiB returned 11 functions. That sample establishes enumeration only. Windows 95 desktop, Windows 98 SE and physical device functionality each need separate validation.

## Remaining work

Qualify the remaining firmware dependencies, power management, display mode switches, USB, audio, networking and restart on each supported edition. Keep the original disk read-only and the Mac's internal storage inaccessible to the guest.

[GlassXP](https://github.com/aurora-silicon/GlassXP) covers the NT 5 family. [Glass7](https://github.com/aurora-silicon/Glass7) covers Vista and 7.

## Windows 95 OSR2 on J516c

The [768 MiB profile and RetroZilla patch](patches/win95/README.md) include a repeatable memory check and a local browser diagnostic. The [Wi-Fi picker](drivers/wifi/README.md) uses the built-in radio through the [optional firmware bridge](patches/win95/radio/README.md). The [optional Keychain profile](tools/autojoin/README.md) can join a WPA2 network before Windows requests an address. These experiments require a private, disposable guest image. See the [J516c boot and input replay results](docs/j516c-win95-768.md) for the thermal timer fix and the limits of testing.
