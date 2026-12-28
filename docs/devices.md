# Device selection and bring-up

Glass9x uses one x86 driver stack for **Windows 95 OSR2, Windows 98 SE and Windows Me**. Board differences belong in ARM64 firmware and its resource descriptions. A Windows PCI ID describes what AuroraCsm presents to the guest. It cannot identify the Mac or authorize access to a physical controller.

**J516c is the only board with a desktop profile and physical test results.** See [what ran on that Mac](j516c-desktop.md). All other entries support building an inventory archive. Their inclusion says nothing about whether the Mac boots an x86 guest.

## Find a board

The checked-in [index](../targets/adt.json) works offline. From the repository root, try these equivalent ways to inspect the M3 Max target.

~~~sh
python3 -B tools/win9x/devices.py --target j516c
python3 -B tools/win9x/devices.py --target mbp16-m3max
python3 -B tools/win9x/devices.py --chip-id 0x6031 --board-id 0x46
python3 -B tools/win9x/devices.py --adt "$ADT/live/27.2/t6031-j516c.txt"
~~~

The last example uses a file from [Aurora's public, redacted ADT collection](https://github.com/aurora-silicon/adt-collection/tree/95ab72681e49537014eccc4dcb8ae57774313e9b). Only exact, indexed file hashes match. For a new machine, read the numeric pair locally from the live tree or follow the collection's redaction and review process. Never supply a private capture as a public fixture.

### Collect a first inventory

~~~sh
make win9x-devices
make win9x-inventory GLASS9X_TARGET=j813
unzip -p build/Glass9x-j813-inventory.zip TARGET.JSN
~~~

The ZIP contains two guest probes, instructions, a target receipt and checksums. If a disposable Windows guest already boots, follow [INVENTORY.TXT](../tools/win9x/INVENTORY.TXT) to inspect guest PCI and USB. No launcher, OEM labels, graphics DLLs, panel code or radio assets are included. Inspect reports for identifiers before sharing.

### Package and stage a desktop

~~~sh
make win9x-package GLASS9X_TARGET=j516c
make win9x-graphics-package GLASS9X_TARGET=j516c
python3 -B tools/win9x/stage.py --target j516c "$CHECKPOINT" "$PRIVATE/test.hdd" \
    --previous "$PRIVATE/seed.json" > "$PRIVATE/test.json"
~~~

Follow the [edition and disk requirements](../tools/win9x/README.md) first. The 95 one-shot shell has its [own staging instructions](../patches/win95/README.md). The staging receipt records the device separately from the Windows build. Reusing a receipt for a different identity fails. Historical receipts without a device field belong to J516c.

Use `--target` or `GLASS9X_TARGET` with the package, staging, radio, AGX attachment and DCP overlay tools. The command-line name takes precedence over the environment. If a public `--adt` is supplied as well, the board must agree. Restore-image ADTs can select inventory only. The original J516c desktop and firmware commands retain their J516c default when **no selector** is given. An unknown selector never falls back. New inventory invocations require an explicit selector.

The receipt identifies the intended target. At boot the [GPU host](../drivers/graphics/agx/firmware/host.inc), [panel bridge](../drivers/display/panel/panel.inc) and [Wi-Fi bridge](../patches/win95/radio/G9Radio.inc) still inspect the running machine. A package label cannot bypass those checks.

## ADT coverage

The index pins 34 live and 209 restore-image ADTs for 68 targets. It records SHA-256 per release, including releases with identical content. A file lives at `<kind>/<release>/<soc>-<target>.txt` in the collection. The table groups boards by the SoC recorded by that collection.

| SoC | Live ADT available | Restore-image evidence only |
| --- | --- | --- |
| t6000 | j316s | j314s |
| t6001 | — | j314c, j316c, j375c |
| t6002 | — | j375d |
| t6020 | j414s | j416s, j474s |
| t6021 | — | j414c, j416c, j475c |
| t6022 | — | j180d, j475d |
| t6030 | j514s, j516s | — |
| t6031 | j516c | j514c |
| t6032 | — | j575d |
| t6034 | — | j514m, j516m |
| t6040 | j614s, j616s, j773s | — |
| t6041 | j616c | j575c, j614c |
| t6050 | j714s, j716c, j873s, k114s, k116s | j714c, j716s, j775c, j775d, k114c, k116c |
| t8027 | — | j273, j273a, t485 |
| t8103 | j274, j313 | j293, j456, j457 |
| t8112 | j413, j473 | j415, j493 |
| t8122 | j615 | j433, j434, j504, j613 |
| t8132 | j713, j773g | j604, j623, j624, j715 |
| t8140 | j700 | — |
| t8142 | j813, j815 | j704 |
| t8152 | j804, j873g | j833ct |

The [Glass SKU table](https://github.com/aurora-silicon/Glass/blob/e9671ea3a5915aa8f95ff465dbcf0c067b2fc381/tools/profiles/skus.json) supplies aliases, form factors and family hints for 60 boards. Windows 11 driver lists and qualification status do not transfer. For **j714c, j716c and j775c**, Glass names the family `t6051` while the ADT collection uses `t6050`. The index preserves both fields, omits those aliases and blocks hardware profiles pending reconciliation. Missing models and board IDs stay null. Restore images frequently have zero-filled `/chosen` fields.

## Add a device

1. Start with the [public collection](https://github.com/aurora-silicon/adt-collection) and the [Glass profiles](https://github.com/aurora-silicon/Glass/tree/unified-windows/tools/profiles). Check the model, SoC and board against a live tree. Look for siblings with the same chip and different boards. Preserve prior releases and aliases.
2. Regenerate the index from reviewed public commits. The importer reads Git objects, so local changes in those repositories are ignored. Review the diff, check all identities and update the table above. Keep raw dumps, credentials, calibration and vendor payloads out of Git.
3. Build the inventory archive. Compare guest PCI and USB results with the actual AuroraCsm configuration on each edition. Keep the board at inventory status until firmware and guest checks are in place.
4. Add `targets/<board>/target.json` following the [J516c schema](../targets/j516c/target.json). The directory, target, SoC, numeric board ID and model must match. List the direct `/arm-io` nodes the backend requires. The importer retains only allowlisted node names present in **every** indexed live capture of that board. Extend the allowlist deliberately. Never infer register addresses or firmware compatibility from node presence.
5. Extend the matching backend in [devices.py](../tools/win9x/devices.py) only for the capabilities implemented. Reuse shared Glass family code. Gate every physical operation using live ADT resources and the actual firmware ABI. Check mapping bounds, ownership and teardown. Keep guest identity, package names and OEM data tied to the admitted machine. A new manifest alone cannot activate another board's drivers.
6. Run the commands below and the [unified driver checks](../AGENTS.md) on 95 OSR2, 98 SE and Me. Include refusals for a sibling, wrong board ID and missing resources. Record exact revisions, tested capabilities, outstanding gaps and a repeatable sanitized artifact. Retest the existing J516c path before claiming parity.

### Reproduce the catalog and package checks

Use a local clone of each upstream containing the pinned commits. No firmware, Mac, Windows media or network connection is required after cloning and installing the [build tools](../README.md#prerequisites).

~~~sh
git clone https://github.com/aurora-silicon/adt-collection.git "$ADT"
git clone https://github.com/aurora-silicon/Glass.git "$GLASS"
python3 -B tools/win9x/import_adts.py "$ADT" "$GLASS"
make win9x
python3 -B tools/win9x/verify_devices.py "$ADT" "$GLASS" > build/devices.json
~~~

The [end-to-end check](../tools/win9x/verify_devices.py) rebuilds the index in memory, selects each public tree through the packaging CLI, reads back the ZIP, checks its guest files and digests, resolves live pairs and aliases, and exercises refusal paths. The JSON contains each inventory archive hash and both upstream revisions. This verifies routing and packaging only.

To refresh the pins, set both variables to reviewed full commit IDs, then rerun the checks above.

~~~sh
python3 -B tools/win9x/import_adts.py "$ADT" "$GLASS" \
  --update "$ADT_COMMIT" --glass-revision "$GLASS_COMMIT"
~~~

## Verification on 28 December 2026

Two builds on macOS, including a clean source export, reproduced the following results with Python 3.13.18, i686 MinGW-w64 GCC 16.2.0 and NASM 3.02. Use `make win9x-package win9x-graphics-package` and the verification command above, then run `shasum -a 256 build/Glass9x-J516c.zip build/Glass9x-G9R1-Lab.zip build/devices.json`.

| Artifact | SHA-256 |
| --- | --- |
| Glass9x-J516c.zip | `338fbe6e1a011c3840764b890a72d6f7610fe612a61c67a73a8157c2bbfa4ac3` |
| Glass9x-G9R1-Lab.zip | `f6d8dbeaf3735bf4a11dcb08e504796f7981ead77318fdcb38d4d9f832b1ebc6` |
| devices.json | `eb145f14d60e0ec8e1f43c4af12f5216c7f53d5de4dcf7ecd1fc38809ba7cfca` |

All 243 public trees selected their expected inventory archives. All 26 live chip/board pairs and 60 aliases resolved. All 67 inventory-only targets refused desktop and graphics packages. The J514c sibling also refused panel, radio, AGX attachment and disk staging. A changed board ID in a previous staging receipt failed without publishing a disk.

The macOS OpenCL host (Apple M5 Max) ran 15 freshly rebuilt graphics binaries on separate disposable Windows 95 OSR2, 98 SE and Me guests. Each passed 239 comparisons covering 11,957,248 pixels. Each 98 SE and Me media audit resolved 859 imports in 25 programs and libraries. Both installed copies staged and passed the display INF audit.

The [J516c physical results](j516c-desktop.md) predate this packaging pass. The final presentation change ran on hardware on 98 SE only. The checkpoint failure path was exercised in the compiled host harness with and without AGX. Applying the cooling and AGX overlays in either order produced identical host source. The new teardown path still needs an on-device check. No physical tests on other boards are implied.
