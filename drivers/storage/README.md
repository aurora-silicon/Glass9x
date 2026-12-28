# Windows 95 IDE disk path

AuroraCsm exposes the virtual hard disk on primary IDE. Windows uses IOS and ESDI_506.PDR. The correction belongs in the device model. It does not add a guest Apple NVMe driver or expose an internal disk.

## Failure and fix

The original ATA path interpreted cylinder, head and sector as a 28-bit linear address even when the LBA bit was clear. It also returned 16,383 cylinders for a 504 MiB disk. On our FAT16 fixture, BIOS sector C0/H1/S1 and LBA 63 yielded the same partition boot sector. The IDE CHS command returned different bytes. This is a separate bug from the Windows protection error.

[The Mu patch](auroracsm-ide-chs-identify.patch) derives the IDE geometry from the disk size, caps default cylinders at 16,383 and keeps changes from INITIALIZE DEVICE PARAMETERS on the channel. The CHS capacity covers complete cylinders only. LBA commands retain access to the remaining sectors. The common address check covers IDE PIO, bus-master requests, seek and verify before scheduling transfers. A rejected range sets IDNF and clears DRQ. It leaves the AHCI address and data paths alone.

Apply to a fresh Mu tree at a5c9dcd1a57a61df680bd96b765e914d1770a2ba. Run git apply --check before git apply. The patch does not include the experimental Windows boot firmware.

## Read-only comparison

Run **G9XIDE.COM** at a DOS prompt before Windows starts, on a disposable 504 MiB guest disk with a single FAT16 partition starting at LBA 63. Use **G9XIDE.COM > IDE.TXT** to record the result. It checks the AuroraCsm VGA ROM and fixture size before the ATA comparisons. It issues no ATA writes. Never run it on a physical controller or in a Windows DOS box.

1. Read C0/H1/S1 through INT 13h. Check the boot sector signature, hidden sector count and volume size.
2. Check IDENTIFY default and current geometry, the CHS capacity and LBA sector count.
3. Compare all 512 bytes using LBA28 and CHS through the primary IDE task file.
4. Use READ VERIFY for the last valid sector, a range spanning the end, sectors 0 and 64, cylinder 1024, out-of-range LBA28 and recovery after an error.

Require four PASS lines. The probe returns nonzero on failure and may stop at the first data mismatch. The test does not qualify DMA writes, media changes, LBA48 boundary cases, other disk sizes or other operating systems.
