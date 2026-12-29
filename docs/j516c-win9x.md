# J516c Windows 98 SE and Me verification

On 2026-12-28 the installed English retail editions reached Explorer on a physical MacBook Pro (J516c, Mac15,9, M3 Max). Both started the inbox protected-mode IDE driver and verified a new 8 MiB file. The earlier Setup and compatibility-mode results below are retained for comparison.

## Physical J516c test

| Check | Windows 98 SE 4.10.2222 | Windows Me 4.90.3000 |
| --- | --- | --- |
| Firmware SHA-256 | `8989dc30727f3e596cc53a4c8f5892914afc935a5f1bc706b357fc38538c79ff` | `f5a63eb95c3c14e3dee3d016bed1bc2c84416d764fa17816244c54255e853c8c` |
| Guest-reported memory (bytes) | 800583680 | 800595968 |
| IDE channels / ESDI disks started | 2 / 1 | 2 / 1 |
| Storage probe, write, flush, reopen and compare | Pass, PIO | Pass, PIO |
| Display and input probes, MTP initialization | Pass | Pass |
| SMC monitor, scroll helper, tray picker and label completion | Pass | Pass |
| Win32 power comparison | Pass | Pass |
| Onboard association before guest entry, DHCP ACK and scan results | Pass | Pass |
| Guest uploads / transfer errors | 0 / 0 | 0 / 0 |

The overlays require an unpublished volatile J516c test tree. They cannot be applied directly to the stock Mu revision. These tests used Aura `32824a70` and the experimental volatile AuroraCsm configuration based on Mu `a5c9dcd1` with the J516c Windows 95 bring-up changes, radio integration, auto-join and the [98/Me BIOS overlays](../patches/win95/radio/README.md). Each run used one x86 CPU, 768 MiB RAM and its own 1008 MiB RAM-backed disk. All five internal storage options were off. Each boot read one transient profile. No joined guest image or screen was captured.

For each system, stage the matching retail installation on a clean clone. Start the [installed desktop replay](../tools/win9x/README.md#installed-desktop-and-ide-replay) probes at login. Verify the serial markers for Explorer, both channels, one ESDI disk, storage, input, display, battery and the 8 MiB data comparison. Check the radio link before guest entry, followed by a DHCP ACK and a completed scan. For the independent host replay, use the corresponding patched ROM with synthetic services and shut down normally. Both initial host runs passed all 19 checks. IOS no longer reported unit 02 using real-mode drivers. The post-shutdown hashes matched the reference below.

We repeated installed staging with `--vga-palette` on disposable FAT16 copies of both editions without `Logo=0`. With the archive bit set, mtools printed `A  SHR` in separate columns and the original staging command rejected the disk. The corrected command preserved both valid attribute bytes (`0x27` and `0x07`) and rejected copies missing the system bit. The source hashes stayed unchanged.

We booted both archive-bit outputs on the host and shut down through Windows. Each passed all 22 checks, including clean matching FAT16 copies, completed hardware labels, and synthetic radio status and scan requests. Both 8 MiB file hashes matched the reference. This rerun changed only host tools and documentation. The J516c results above use the original disks.

On 98 SE the optional supervised boost accelerated both fans. On Me the SMC retained control and the boost disarmed. The fans initially reported zero and later exceeded 1300 RPM each. The guest kept running after the firmware enabled thermal delays. This does not establish sustained cooling under load.

## Earlier installed retail desktops on the host


Use the [staging workflow](../tools/win9x/README.md) and the same host configuration below. Each desktop ran with its own inbox drivers, the guarded VGA palette repair and a 32 MiB VCache limit. The guest package SHA-256 was `00098ff77bf5caf106d493193646f6b7273d206e876fc8878da88ec3734c8804`.

| Check | Windows 98 SE 4.10.2222 | Windows Me 4.90.3000 |
| --- | --- | --- |
| Retail ISO SHA-256 | `cfd158cdfdaf07e3a4d0ad735d6c6fd49a8152b9b642c798182826f697173981` | `147316e775bb7f9394f8847fced5a082920278a9244d8fa124010eff20a7783a` |
| VGA at 640 × 480, 16 colors | MSDISP, passed | MILLDISP, passed |
| Keyboard and mouse | Started, PS/2 exercise passed | Started, PS/2 exercise passed |
| PCnet on isolated wire | PCNTN4M, DHCP and renewal | PCNTN5M, DHCP and renewal |
| IDE | Two channels started, no ESDI disk | Two channels started, no ESDI disk |

Retail Setup left a 25-byte placeholder in OEMINFO.INI. Restaging restored the J516c identity. A separate copy with a populated support line retained that line on both systems. G9START updated six device labels and launched the SMC monitor, scroll helper and Wi-Fi picker. The picker requested status and scan results from the synthetic radio.

On 98 SE, the first automatic power sample preceded Systray and reported no battery. The updated launcher starts the desktop tools first and waits up to 15 seconds for Systray before launching the power probe on 98 SE and Me. On both test copies, three Win32 samples matched the simulated 65% charging state and three later samples matched the 56% discharging state. Me displayed a COMCTL32.DLL startup warning during the first login. The file matched the retail cabinet, and the warning did not recur on two subsequent boots.

To repeat, use a fresh clone after shutdown. Run [the Windows probes](win9x-display-input.md) after Explorer appears. Feed Tab, pointer travel and a left click through the host PS/2 input path. Save the startup APM report before repeating it after the simulated power change. For the disk exercise, write unsigned 32-bit integers 0 through 2097151 in little-endian order to a new file in 32 KiB blocks. Flush, close, reopen and compare each block. After shutdown, extract the file with mtools and compare again. Both 8 MiB files matched SHA-256 `b4ff4cd7d62d445270298d28f099e03c076982a8c10d4b185d20414053463a09`.

**Before the BIOS fix**, both storage probes reported `NO_ESDI_DISK`. IOS logged real-mode access for units 00, 01 and 02 despite the two started channels. The file checks establish data integrity for this workload only. The [BIOS fix](../drivers/storage/README.md) addresses protected-mode discovery. DMA remains unqualified.

## Host environment and earlier OEM runs

The host was an Apple Silicon Mac. The first file-copy phase ran under QEMU TCG. First boot used the AuroraCsm interpreter, one vCPU, JIT disabled, 768 MiB of guest RAM and a private 1008 MiB FAT16 copy per run. Setup used the APM path. A local PCnet peer handled DHCP. The lab supplied deterministic SMC readings and simulated wireless scan and status responses. The host could not associate with a real network through that fixture.

The ARM64 firmware builds used the J516c scratch CSM changes on Mu `a5c9dcd1a57a61df680bd96b765e914d1770a2ba` and the radio code from Glass `e9671ea3a5915aa8f95ff465dbcf0c067b2fc381`. Both passed Aura's offline profile validation. Each manifest had all five internal-storage settings disabled and each profile had uploads disabled. No new firmware was loaded on the laptop.

| Input | Windows 98 SE | Windows Me |
| --- | --- | --- |
| English OEM kernel | 4.10.2222 | 4.90.3000 |
| ISO SHA-256 | `2adfb46df8a9c7bbd2f67bff07461cc2f9d9ec8e01f0e112cb044c9e3e62f607` | `aa7b36e0249e3fe4f100a976a98d2e06f94635cbd6b247610001a4f37ccb67c4` |
| Firmware SHA-256 | `a85982bb909165acea8db454a2684762e7e8178e9822183b451df8df259079d6` | `b45a90784b9e1f26d7e23ee6f011bd9562f1daccd97b779c7ef2967a6725202e` |
| Inbox VGA INF | MSDISP.INF | MILLDISP.INF |
| PCnet miniport | PCNTN4M.SYS | PCNTN5M.SYS |

The hashes identify these particular inputs. Each new private radio bundle incorporates fresh random bytes. Recheck the matching manifest and radio bundle after rebuilding.

## Results

- The [package checks](../tools/win9x/README.md) resolved all 278 named imports across nine PE32 programs against each edition's Setup cabinets. Both inbox display INFs cover the VGA class. Neither image contains the Windows 95 display INF.
- Both external DOS runs found VGA, PIIX3 IDE and PCnet. The four IDE checks passed, including LBA and CHS agreement at the partition start and out-of-range handling. APM 1.2 reported the simulated 65% charging battery.
- Separate Windows input runs passed Tab down/up, pointer travel and a click inside the target in both editions. The host fed the PS/2 interface. The SMC monitor, scroll helper and Wi-Fi picker launched in both, and both pickers requested scan and status from the lab responder.
- Early in Setup the display probe found no started display device and the storage probe found no ESDI disk on either guest. All three SMC samples advanced on each. Win32 power queries failed on 98 SE and disagreed with the simulated battery on Me. The SMC fallback tray icon was tested on the OSR2 desktop with APM deliberately disabled.
- Windows 98 SE showed incorrect VGA colors on the control disk. Suppressing the logo alone did not correct them. With the logo disabled and the guarded palette driver enabled, Setup drew the normal colors.
- Me hit a protection error in EBIOS at 128, 256 and 768 MiB. With the [Me BIOS fix](https://github.com/aurora-silicon/Glass9x/blob/fec1c2dc47fe22f687b453295f761f7db4d468dc/patches/win9x/me-ebda.patch), the 8192-byte ROM reassembled byte-for-byte with a zero checksum. At 768 MiB the boot log recorded successful EBIOS, VPOWERD and VMOUSE initialization and loading VGA.DRV. PCnet completed discover, offer, request and acknowledgment on the isolated wire with zero reported DMA errors.
- The 95 OSR2 control used the same launcher on a 504 MiB copy with an explicit J516c marker. The lab started it alongside Explorer. Eight hardware labels read back, all three helpers opened, the display and input probes passed, DHCP completed and all three Win32 power samples matched. The storage probe reported `NO_ESDI_DISK` despite two started legacy IDE channels. The recognized monitor no longer counts as a duplicate display adapter.

## Me after network detection

The delayed probe ran on a separate copy at the user information page, after the isolated DHCP exchange and before the agreement. It returned a failure. Setup selected the inbox VGA, standard PS/2 mouse, APM, dual IDE and PCnet sections. The working wizard and the earlier pointer test do not prove these drivers are ready for the desktop.

| Check | Observed |
| --- | --- |
| Input | Keyboard started. The mouse reported [problem 1](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/cm-prob-not-configured) with MSMOUSE.INF selected. |
| Display | MILLDISP.INF and VGA.DRV were selected. The adapter reported [problem 14](https://learn.microsoft.com/en-us/windows-hardware/drivers/install/cm-prob-need-restart), which requires a restart. |
| Storage | The PIIX3 controller started. Both IDE channels reported problems, no ESDI disk was started and IOS logged real-mode access. |
| Power | Setup detected APM. Win32 reported no battery during all three polls while simulated G9SM had changed to 56% on battery. |
| Desktop helpers | The picker showed both simulated networks and signal bars. The SMC and scroll windows were present. Explorer and Systray had not started. |

These are first-boot findings. Recheck after Setup completes its own restart before attributing them to a permanent driver failure. Do not force the 95 INF, disable detection or modify the original installation media.

## Remaining checks

Test sustained disk I/O and DMA separately. On the 98 SE and Me desktops, check physical gestures, long-running thermal behavior and Internet access beyond DHCP. Windows 98 first edition has not been booted. Preserve the clean pre-first-boot images and keep the isolated test launcher off all deployment images.
