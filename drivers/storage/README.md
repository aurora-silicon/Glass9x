# Windows 95, 98 FE/SE and Me IDE disk path

AuroraCsm exposes the virtual hard disk on primary Intel PIIX3 IDE (`PCI\VEN_8086&DEV_7010`, ports `0x1F0–0x1F7`/`0x3F6`, IRQ 14) and an optional ATAPI CD-ROM on secondary IDE (`0x170–0x177`/`0x376`, IRQ 15). Windows 95 OSR2, Windows 98 FE, Windows 98 SE and Windows Me all bind `8086:7010` via inbox `MSHDC.INF`, `IOS.VXD` and `ESDI_506.PDR`. The geometry and addressing fix belongs in the firmware device model; Glass9x does not add a guest Apple NVMe driver or expose internal Mac storage.

## Failure and Mu firmware fix

The unpatched ATA path interpreted cylinder, head and sector as a 28-bit linear address even when the LBA bit was clear, and reported 16,383 cylinders regardless of disk size.

[The Mu patch](auroracsm-ide-chs-identify.patch) targets Mu revision `a5c9dcd1a57a61df680bd96b765e914d1770a2ba` (`git apply --check` before `git apply`). It derives IDE physical geometry from disk size (`16` heads, `63` sectors/track, cylinders capped at `16,383`), retains `INITIALIZE DEVICE PARAMETERS` overrides on the channel, limits CHS capacity to complete cylinders while keeping remaining sectors reachable via LBA, and validates PIO, Bus Master DMA, seek and verify address ranges before scheduling transfers (returning `IDNF` with `DRQ` clear on rejection). It does not include the separate experimental J516c boot changes.

## Protected-mode IDE on the installed 98 SE and Me desktops

The [Glass9x firmware builder](../../patches/win95/radio/README.md) also applies the [BIOS disk overlay](../../patches/win9x/ide-bios.patch). With zero in the CMOS hard disk type, IOS skipped the primary disk. Filling in the geometry alone exposed a second failure. ESDI_506 issued a BIOS read and could not associate that read with the ATA ports because the hypercall read directly from the image.

Only when booting the 1008 MiB HDD with 32 logical heads and 63 sectors per track, the overlay advertises type 47 using the ATA geometry (2048/16/63) and installs a ROM INT 13h entry. A single-sector CHS read on 98 SE or a 16-byte extended read packet on Me issues READ SECTORS to the primary master. Both pass through the existing PIO model. The regular BIOS handler still handles other drives, unsupported packet layouts, bulk requests and writes. The 504 MiB Windows 95 profile is unchanged.

Use the [installed replay](../../tools/win9x/README.md#installed-desktop-and-ide-replay) to check the driver state and data together. The 98 SE and Me tests used PIO. They do not qualify DMA or internal NVMe.

## Two-boot persistent scratch verification and positive DMA checks

For opt-in multi-boot persistence and IDE robustness testing beyond the default single-boot 8 MiB `REPLAY.BIN` check, see the [lab persistence guide](../../tools/win9x/lab/README.md).

- Enabling requires an explicit fail-closed marker file at `C:\G9X\PERSIST.MRK` (`GLASS9X-DISPOSABLE-PERSIST-V1\r\nSIZE_MIB=32\r\n`) on a **disposable** scratch disk copy.
- `VERIFY.EXE` uses only ordinary Win32 file I/O with `CREATE_NEW` so existing unrelated files are never replaced, writes and verifies an additional 32 MiB deterministic file (`C:\G9X\PERSIST.BIN`, SHA-256 `e412e1e2abba38e72ddfcefe3151e707d28429c934b12777a79873a088ab0070`) across Boot 1 and Boot 2 while keeping Boot 1's probe logs intact, and preserves the default 8 MiB `REPLAY.BIN` behavior when the marker is absent.
- `VERIFY.EXE` positively reports `PNP_ESDI_DMA_ENABLED=0` vs `PNP_ESDI_DMA_ENABLED=1` over serial (`[DISKTEST] DMA=0 yes`/`[DISKTEST] DMA=1 no` vs `[DISKTEST] DMA=0 no`/`[DISKTEST] DMA=1 yes`) alongside `IOS_NOIDE_FLAG=CLEAR` and `PNP_IDE_PORTDRV=ESDI_506`, and never forces DMA on physical hardware. `VERIFY.EXE` remains excluded from the guest release package.

## Windows 98 FE, 98 SE and Me version limitations

- The volatile firmware and staging tool require 504 MiB FAT16 on 95 and 1008 MiB FAT16 on 98 or Me. The BIOS uses logical CHS, while the ATA device reports 16 heads. Use the DOS comparison before testing protected-mode I/O.
- **ICH9 AHCI (`PCI\VEN_8086&DEV_2922`)**: AuroraCsm also exposes `00:1F.2` (`8086:2922`) for NT/Vista/7 guests. Windows 95, 98 FE, 98 SE and Me have no inbox AHCI driver; leave `8086:2922` unbound or disabled in Device Manager (Code 28 / Code 22). Never force a generic IDE driver onto `8086:2922`.
- **Bus Master DMA unverified**: AuroraCsm `IDENTIFY` advertises MWDMA2 and UDMA6. Windows 95 OSR2 leaves DMA off by default, whereas Windows 98 FE/SE (if enabled by the user) and **Windows Me** (when DMA is enabled) may issue `READ DMA`/`WRITE DMA` (`0xC8`/`0xCA`). **DMA writes have not been qualified on AuroraCsm.** Start bring-up on disposable copies, inspect `PNP_ESDI_DMA_ENABLED` via `G9XSTOR.EXE`, and disable DMA in Device Manager if instability occurs until DMA is explicitly qualified.
- **Windows Me real-mode DOS removal**: Windows Me (`4.90.3000`) does **not** execute `C:\AUTOEXEC.BAT` commands before starting Windows and removes F8 "Command Prompt Only" from `C:`. Do not stage `G9XIDE.COM` into `AUTOEXEC.BAT` on Windows Me. Boot a separate real-mode DOS floppy or El Torito DOS ISO with the disposable Windows Me HDD attached to run `G9XIDE.COM`, and use `G9XSTOR.EXE` inside Windows Me.

## Read-only DOS comparison (`G9XIDE.COM`)

Build `build/G9XIDE.COM` with `make baseline` (or `nasm -f bin -Werror tools/g9xide/g9xide.asm -o build/G9XIDE.COM`).

Run `G9XIDE.COM > IDE.TXT` from **real-mode DOS** before Windows starts (on Windows Me, from a separate DOS boot disk with the disposable HDD attached). It refuses to run on non-AuroraCsm systems, refuses to run inside a Windows DOS box (`INT 2Fh AX=1600h`), rejects disks exceeding the Win9x 128 GiB LBA28 limit, and issues zero ATA writes. It supports any disposable FAT16 or FAT32 disk with a partition starting at LBA 63 (from 504 MiB up to 128 GiB):

1. Queries BIOS EDD (`INT 13h AH=41h/48h`), verifies `C0/H1/S1` (`INT 13h AH=02h`) matches EDD LBA 63 (`AH=42h`), and checks the FAT16/FAT32 VBR signature, 512-byte sector size, hidden sector count (`63`) and volume size.
2. Computes expected ATA geometry (`min(sectors / 1008, 16383) / 16 / 63`) and checks `IDENTIFY` LBA support, default/current geometry, whole-cylinder CHS capacity and LBA28 total sector count.
3. Compares all 512 bytes at LBA 63 using ATA LBA28 and CHS (`C0/H1/S1`) through the primary IDE task file.
4. Uses non-data `READ VERIFY` (`0x40`) for the last valid CHS sector, CHS spanning past the final cylinder, sectors 0 and 64, cylinder `exp_cyls`, LBA28 `total_secs`, LBA28 spanning end and post-error recovery at `total_secs - 1`.

Require four `PASS` lines (on the 504 MiB Win95 fixture, the exact four lines expected by `tools/verify-win95.py`).

## Read-only Windows storage validator (`G9XSTOR.EXE`)

Build from the repository root with i686 MinGW-w64:

~~~sh
make -C drivers/storage verify
~~~

Copy `build/G9XSTOR.EXE` to `C:\G9X` on a disposable guest and run inside Windows 95, 98 FE, 98 SE or Me:

~~~bat
C:\G9X\G9XSTOR.EXE /out:C:\G9X\STOR01.TXT
~~~

`G9XSTOR.EXE` is a zero-CRT i486 Win32 executable (PE subsystem 4.0) that performs zero raw IDE port I/O and writes only the sanitized report. It checks OS edition, Safe Mode status, AuroraCsm Option ROM presence, system drive filesystem (`FAT`/`FAT32`) and size against the 128 GiB LBA28 ceiling, `IOS\NoIDE` (catching 16-bit MS-DOS Compatibility Mode fallback), live `HKEY_DYN_DATA\Config Manager\Enum` status for PIIX3 IDE (`8086:7010`), IDE channels (`ESDI_506.PDR`), `ESDI` disk nodes, `DMACurrentlyUsed` flags, and unbound ICH9 AHCI (`8086:2922`) status.

See the [DOS sector checks and Setup results](../../docs/j516c-win9x.md). A readable FAT volume alone cannot establish that a protected-mode disk driver has started. The diagnostic leaves `NO_ESDI_DISK` visible when there is no matching disk node.
