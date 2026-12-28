# Glass9x

Windows 95 and Windows 98 Second Edition driver bring-up for Apple silicon. The first target is the **M3 Max, J516c**.

[Mu’s AuroraCsm](https://github.com/aurora-silicon/mu/tree/a5c9dcd1a57a61df680bd96b765e914d1770a2ba/Silicon/Apple/AppleSiliconPkg/Application/AuroraCsm) executes the x86 guest and presents PC devices. The ARM64 firmware owns the physical controller interfaces. Windows runs its original x86 binaries and loads drivers for the devices it can enumerate. A guest PCI ID alone says nothing about the physical Apple controller behind it.

## First measurement

Build the read-only DOS PCI inventory with NASM and Make.

```sh
make
```

Copy `build/G9XPCI.COM` into a disposable DOS boot disk. At the DOS prompt, before starting Windows, run the following.

```bat
G9XPCI.COM > BUS00.TXT
TYPE BUS00.TXT
```

The probe queries the PCI BIOS and scans all device and function numbers on bus zero, including functions without a populated function zero. It exits with code 1 if PCI BIOS is missing or no devices answer. It performs no configuration writes. Redirection creates the requested report.

Compare the result to the [sample enumeration](docs/auroracsm-bus00.txt). An AuroraCsm host run using a DOS boot disk, one virtual CPU and 128 MiB returned 11 functions. That sample establishes enumeration only. Windows 95 desktop, Windows 98 SE and physical device functionality each need separate validation.

## First driver milestones

1. Capture the DOS report and Windows Device Manager resources from the same firmware revision. Check VGA, the IDE controller and PS/2 input before adding a driver.
2. Keep a working VGA recovery path. Verify the 640×480 planar modes, palette, cursor and redraw on both systems before trying an accelerated display driver.
3. Validate a minimal x86 VxD against one documented guest interface. Record the I/O range, interrupt and reset behavior. Test cold boot, warm restart and removal on a disposable disk.
4. Evaluate WDM support on 98 SE separately. Keep the Windows 95 path independent of WDM.

Use a private working copy of licensed media. Record the OS release, firmware commit and changes, machine, probe hash and a sanitized result. Keep the original disk read-only and leave the Mac’s internal storage inaccessible to the guest.

[GlassXP](https://github.com/aurora-silicon/GlassXP) covers Me and the NT 5 family. [Glass7](https://github.com/aurora-silicon/Glass7) covers Vista and 7.

## Windows 95 OSR2 on J516c

The [768 MiB profile and RetroZilla patch](patches/win95/README.md) include a repeatable memory check and a local browser diagnostic. The [Wi-Fi picker](drivers/wifi/README.md) uses the built-in radio through the [optional firmware bridge](patches/win95/radio/README.md). The [optional Keychain profile](tools/autojoin/README.md) can join a WPA2 network before Windows requests an address. These experiments require a private, disposable guest image. See the [J516c boot and input replay results](docs/j516c-win95-768.md) for the thermal timer fix and the limits of testing.
