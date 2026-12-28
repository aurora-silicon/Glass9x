# Optional Windows 95 VGA binding

The J516c guest already boots through the Windows 95 Standard Display Adapter. Keep that working path for recovery. The separate [palette driver](../palette) works with it.

G9XDISP.INF is a manual installation experiment for an existing Windows 95 OSR2 VGA installation. The only PCI match is `PCI\VEN_1234&DEV_1111`. Other emulators also present this ID. Do not add this INF to a system-wide search path or a distribution image.

The package reuses VGA.DRV and the color mode from the guest's MSDISP.INF. It limits registry cleanup to the selected device. It supplies no binaries, PCI resource overrides, acceleration or high-resolution modes.

## Check the package

From the repository root, point mtools at a licensed offline image. The check compares the device-local cleanup, mode, duplicate ID and driver entries with the guest's own declarations.

~~~sh
python3 drivers/display/validate_inf.py --guest-image win95.hdd@@32256
~~~

This check cannot confirm Windows Setup accepts the package. On a disposable copy with a working VGA driver, open the existing adapter's Driver page in Device Manager. Choose Change Driver or Update Driver, then Have Disk and select C:\G9X\G9XDISP.INF. Choose AuroraCsm Standard VGA Display Adapter. Record the selected ID, resources and a 640×480 16-color redraw after restarting. Check there is one display adapter and no resource conflict. Revert by discarding that copy.
