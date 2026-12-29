# J516c Windows 9x package

Glass9x owns 95, both editions of 98 and Me. The first test machine is the M3 Max MacBook Pro (Mac15,9). The ARM64 firmware operates the Apple controllers. These x86 tools use the services that firmware presents to Windows. See the [verification record](../../docs/j516c-win9x.md) for the limits of the evidence.

The [device guide](../../docs/devices.md) covers board selection and the
inventory-only package for additional machines. The regular and graphics
ZIPs include a checksummed `TARGET.JSN`. Keep the matching staging receipt
with each private image. Retain the original disk until verification finishes.

## Build and check the local media

Use Make, NASM, i686 MinGW-w64, Python 3.10+, mtools and 7-Zip. The optional media check uses the Python pefile package. Keep images and reports outside Git. Run commands from the repository root.

~~~sh
umask 077
make win9x-package
python3 -B tools/win9x/check_media.py "$SOURCE" > "$PRIVATE/imports.json"
~~~

The archive under build contains the guest tools, an optional palette driver, instructions and checksums. Supply the extracted WIN98 or WIN9X directory from a local CD as SOURCE. The check compares each named import to a real guest export and verifies the PCnet model and miniport in the Setup cabinets. It cannot establish that a device was started.

## Prepare a copy

Use the [95-specific workflow](../../patches/win95/README.md) for the existing OSR2 seed. The generic tool also accepts a fresh OSR2 installation on the 504 MiB layout. For 98 and Me, use a 1008 MiB BIOS disk with one active FAT16 partition at LBA 63, 32 logical heads, 63 sectors per track and 32 sectors per cluster. Keep guest writes isolated. Do not pass a physical device.

1. For a new installation, prepare a blank DOS-bootable disk with a local WIN98 or WIN9X Setup directory. Use the same media for all reboots. In the lab we used a Windows 98 startup disk to transfer the DOS boot files for both installers. Me uses its own files once Setup starts.
2. Optionally run the first command below to preload the utilities. Run Setup from the matching local directory. Use the APM installation path (`SETUP /P I`) with one CPU and no JIT. Preserve the normal agreement and key prompts. Use the OS's own Plug and Play drivers.
3. Stop at a clean restart or shutdown and use a new disk copy. When the utilities were preloaded, supply the matching receipt. For a fresh installation without G9X, omit `--previous`. The tool rejects unknown replacements, dirty FATs, unexpected geometry and conflicting startup or memory settings.

~~~sh
python3 -B tools/win9x/stage.py "$DOS" "$PRIVATE/seed.hdd" --setup 98se > "$PRIVATE/seed.json"
python3 -B tools/win9x/stage.py "$CHECKPOINT" "$PRIVATE/test.hdd" \
  --previous "$PRIVATE/seed.json" > "$PRIVATE/test.json"
python3 -B drivers/display/validate_inf.py --audit --guest-image "$PRIVATE/test.hdd@@32256"
~~~

Use `--setup me` for Me or `--setup 98` for the first edition of 98. Staging does not partition a disk or finish Windows Setup. The installed mode caps VCache at 32 MiB, preserves Explorer and uses the WIN.INI run entry for G9START. Use `--manual` to preserve that entry. The launcher waits for Explorer and checks the guest version, Aurora firmware and live interface headers. Windows 95's original one-shot shell should remain separate.

After the first desktop login, shut down cleanly and repeat installed staging on a copy with the previous receipt. Omit `--vga-palette` if it was already applied. Retail 98 SE and Me Setup can leave a 25-byte `OEMINFO.INI` with just an empty `[Support Information]` section. G9START needs a J516c identity to launch the desktop helpers. Staging writes the model information when the file is missing or matches that exact Setup stub on those two editions. It preserves populated files. Check for the model label and tray tools on the next boot.

On the J516c test VGA ROM, an orange or red title bar and distorted colors in Mode 12h indicate a possible palette problem. Only on this path, add `--vga-palette` to installed staging. It preserves the system, hidden and read-only flags on `MSDOS.SYS` and retains the archive bit if set. It disables the DOS boot logo on the copy and loads G9XPAL after the existing multimedia drivers. The logo can leave unrelated nonzero DAC values. G9XPAL intentionally leaves a nonempty palette alone. Keep the manual Windows 95 display INF out of 98 and Me.

## Boot and verify

Use [matching volatile firmware](../../patches/win95/radio/README.md). Windows 98 uses the profile `win98` and Me uses `winme`. Me requires its own EBDA layout. Use the matching ISO, RAM disk and radio bundle. Never enable internal storage or substitute another model. A lab test uses isolated PCnet traffic, a synthetic radio and simulated SMC readings.

- Run the [real-mode checks](../../drivers/storage/README.md) from an external DOS boot disk before Windows. Compare G9XPCI output to G9XBUS in Windows.
- Check [VGA, IDE and input](../../docs/win9x-display-input.md) after Plug and Play. Before enumeration completes, the Windows probes can report missing nodes even when Setup is drawing and reading the disk.
- Check [power](../g9xapm/README.md), the [SMC monitor](../../drivers/smc/README.md), [scrolling](../../drivers/trackpad/README.md) and the [tray picker](../../drivers/wifi/README.md) separately. Confirm the real battery percentage and fan data on the target. Test a real scan, association and DHCP independently.

## Setup-time lab replay

Use `make win9x-lab` only for an isolated x86 host test. The launcher is a temporary Win16 installable driver that queues the test after USER starts. It never closes the wizard, accepts an agreement, installs an INF or replaces the shell. The release archive excludes it. Use a lab-only AuroraCsm host with the PCnet wire fixture, synthetic G9SM and G9TP records and a G9WB responder for scan and status. Use a host compiled with the Me BIOS patch for Me. Never run these capture tests with live network credentials.

~~~sh
python3 -B tools/win9x/lab/run.py "$HOST" "$ISO" "$PRIVATE/test.hdd" "$PRIVATE/companions"
python3 -B tools/win9x/lab/run.py "$HOST" "$ISO" "$PRIVATE/test.hdd" "$PRIVATE/input" --input
~~~

Each invocation needs a fresh output directory. In the input exercise, use the lab host's PS/2 input transport to press and release Tab, move the pointer and click the target. The lab runner saves a private report and hashes. A failed power or device probe returns a nonzero status even if the helpers launched. Discard the lab disks after inspecting reports. Resume only from the clean, read-only staging copy.

For the delayed Me exercise, add `--defer` to the companion command. The lab process registers F11 and waits. Once the isolated wire shows a complete DHCP exchange and Setup displays the user information page, send F11 through the host input pipe. Check for the deferred-probes marker. This runs the diagnostics again on a separate copy after network detection, without advancing the wizard. Keep the resulting status distinct from the earlier probe.

## Installed desktop and IDE replay

Use a private, **shut down** 1008 MiB installation with `G9START.EXE` already on the desktop startup path. Keep the installed seed read-only. Build `make win9x-lab`. Compile the host with the same [IDE BIOS overlay](https://github.com/aurora-silicon/mu/blob/bfcc66a7c7e310ee66ebb27dbb039bea4c8b48d6/Tools/LegacyCsm/win9x/disk.py) and, on Me, the matching EBDA changes. Use the synthetic radio, SMC and PCnet lab configuration above.

~~~sh
python3 -B tools/win9x/lab/run.py "$HOST" "$ISO" "$PRIVATE/installed.hdd" "$PRIVATE/replay" --installed
~~~

Wait for `[DISKTEST] done` in the private serial log, then shut down from the Start menu via the lab input pipe. The lab allows five minutes for startup, probes and shutdown. It modifies only its new copy. It clears an earlier APM report on that copy, refuses existing disk, input and video results, and adds a separate test process to an empty WIN.INI load setting. The regular startup launcher still owns the tray tools. VERIFY.EXE is excluded from the guest package.

Read `report.json` after exit. It records the input and output hashes, checks clean matching FAT16 tables, label completion, synthetic radio status and scan requests, both IDE channels and one started ESDI disk, requires the PIO configuration and verifies the entire 8 MiB file again from FAT16 after shutdown. A file that reads correctly through compatibility mode alone cannot pass. Keep reports, serial logs, screen images and disks private. Physical wireless tests use only the fixed diagnostic markers and never copy a joined guest disk back to the host.
