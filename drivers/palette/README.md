# G9XPAL.DRV

On the J516c test firmware, Windows 95's VGA.DRV selects the expected attribute indices but all sixteen selected DAC entries read back black. AuroraCsm then displays its text fallback colors. This makes the desktop rust-colored and active title bars red.

G9XPAL is an installable Win16 driver in NE format. It runs once per DRV_ENABLE message. It obtains DPMI descriptors for the VGA option ROM and BIOS data area, checks descriptor limits, the Aurora CSM signature, the PCI header and ID, mode 12h and all sixteen attribute indices. Only if the entire selected palette reads as black does it program those DAC entries. It restores the attribute selector and DAC write index and leaves the attribute controller ready for an index. It installs no hooks and reserves no interrupt or I/O range.

Use this only in a disposable AuroraCsm guest with the tested VGA emulation. The device must permit the guest's 16-bit display stack to access the emulated VGA ports. An intentionally black palette cannot be distinguished from uninitialized entries. The driver does not handle resume, later mode changes or arbitrary VGA adapters.

The [staging tool](../../tools/stage-win95.py) copies the driver to C:\WINDOWS\SYSTEM and appends G9XPAL.DRV to the existing [boot] drivers line in SYSTEM.INI. Recovery consists of returning to the untouched seed image.

## End-to-end checks

Boot a control and a staged copy with the same firmware, RAM and CPU settings. Capture the same screen after the desktop appears. Inspect the desktop background, active title bar, gray controls and focus outline. Confirm the loaded disk contains the build's exact driver bytes, the original keyboard and mouse entries and no duplicate driver entries.

For the preservation test, use a disposable driver build named G9XREF with the same module name change in the NE header. Change the teal triplet from 0,32,32 to 16,32,8. Compare the desktop with G9XREF alone to another boot with G9XREF followed by G9XPAL. Both must show the marker color. Compare captures at the same clock minute with the pointer stationary. Keep the reference build out of normal images.
