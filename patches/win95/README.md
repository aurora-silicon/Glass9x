# Windows 95 OSR2 guest profile and browser patch

These changes target the English Windows 95 OSR2 4.00.1111 scratch disk on the J516c. Build from the Glass9x root. Keep the output, npm cache, firmware, Windows media, captures and disk images outside the repository. All disk tools here work with offline image files. The source disk stays unchanged.

## Firmware and memory

Run the patch generator on the final AuroraCsm source **after** applying the temporary boot changes. It recognizes the [Mu base](https://github.com/aurora-silicon/mu/tree/a5c9dcd1a57a61df680bd96b765e914d1770a2ba/Silicon/Apple/AppleSiliconPkg/Application/AuroraCsm) and the corresponding 128 MiB one-boot variant. Use a dedicated Win95 build. This overrides the RAM setting for every boot of that particular firmware image.

~~~sh
csm="$MU/Silicon/Apple/AppleSiliconPkg/Application/AuroraCsm"
python3 -B patches/win95/csm_ram.py "$csm/AuroraCsmUefiHost.c" "$OUT/host-768.c"
# In the disposable Win95 build tree only
cp "$OUT/host-768.c" "$csm/AuroraCsmUefiHost.c"
# Only on the J516c one-boot branch with the thermal timer described below
git -C "$MU" apply --check "$PWD/patches/win95/thermal-poll.patch"
git -C "$MU" apply "$PWD/patches/win95/thermal-poll.patch"
(cd "$MU" && Tools/mu-build j516c --with csm --without storage --with wireless)
~~~

The CSM requests 768 MiB, then tries 512, 448, 256 and 128 MiB in descending order if allocation fails. Check the boot log for the actual allocation and the guest report for usable RAM. No Windows kernel binary or XMS driver is patched. The disk tool sets MaxFileCache to 32768 KiB in the vcache section of SYSTEM.INI. It rejects preexisting conflicting memory settings. Paging stays enabled under the seed's normal policy. Only the diagnostic memory disk disables it.

The [input timing change](thermal-poll.patch) targets the temporary J516c firmware with PollLegacyPower and the EFI thermal timer. Skip both git commands if the timer is absent or if [Mu #119](https://github.com/aurora-silicon/mu/pull/119) is already applied. On the bring-up branch, check for source drift if the patch does not apply. A successful wait now starts a fresh 4 ms input interval. Previously an overdue timer could trigger another wait almost immediately and the guest could fall behind on PS/2 interrupts. This keeps the temperature thresholds and requested delays intact. It changes the duty cycle, so monitor temperature and fan speed during hardware checks.

This patch alone does not provide the guest disk transport, PCnet adapter or Broadcom radio firmware. Those must come from the matching J516c bring-up build. Check that the boot manifest excludes internal storage before using it. Restore the original firmware build and original seed to roll back.

## Browser inputs

Use Python 3.11+, npm, mtools and the i686 MinGW GCC/binutils tools. Download the [RetroZilla 2.3 English Win32 ZIP](https://github.com/rn10950/RetroZilla/releases/tag/2.3-release) locally. The tested ZIP SHA-256 is `186579ffe158d892aabe68cff8af620ffc8ff4207de37d1d2c25a5ac70121a76`. Set RZ to its extracted retrozilla directory. Set OUT to a new private work area. The patcher verifies the original JAR and all five package archives before building. It uses no npm install scripts.

~~~sh
mkdir -p "$OUT/npm"
(cd "$OUT/npm" && npm pack --ignore-scripts json3@3.3.3 promise-polyfill@8.3.0 \
    classlist.js@1.1.20150312 sizzle@2.3.10 whatwg-fetch@2.0.4)
sh patches/win95/retrozilla/prepare.sh "$RZ" "$OUT/npm" "$OUT/overlay"
~~~

For an existing Glass9x seed, use the staging command below. For a separate manual installation, copy the original extracted application into C:\RETRO on a private disk copy, then overlay the generated RETRO and G9X directories at C:\. Start C:\G9X\WEB.EXE. The app-local OLE adapter supplies the missing SafeArrayGetVartype import. The system OLEAUT32.DLL is unchanged.

The patch updates the browser's [location handler](https://github.com/rn10950/RetroZilla/blob/2.3-release/xpfe/browser/resources/content/nsBrowserStatusHandler.js) in comm.jar. It inserts a fixed ordinary page script into newly created top-level HTML documents on HTTP, HTTPS and the exact local test page. The script runs with page privileges. No content code is evaluated by the chrome handler. Third-party notices are in GLASS9X-LICENSES.txt inside the resulting JAR. To disable the web changes, restore the original comm.jar while the browser is closed.

The tested additions cover JSON, CSS selector queries, closest, classList, iteration, Promises and an XMLHttpRequest-based fetch implementation. Selector lists are arrays. Support for headers and responses is limited by legacy XHR. Gecko 1.8 still lacks modern language syntax, layout and many web APIs. The patch leaves certificate validation and the browser's origin policy intact. Use only public pages on a disposable system. Avoid credentials and sensitive data.

## Optional Mozilla.org script experiment

The [additional patch](experimental/mozilla.patch) is for an offline test copy. It adds Object.keys, a partial Object.defineProperty for legacy getters and setters, and classList.replace. Property attributes such as writable and enumerable are not enforced. Do not rely on this emulation for access control or install it over the working browser profile. It was tested with four saved public scripts, without a live site or user data.

~~~sh
cp -R patches/win95/retrozilla "$OUT/experiment"
(cd "$OUT/experiment" && patch -p1) < patches/win95/experimental/mozilla.patch
python3 -B "$OUT/experiment/build.py" "$RZ/chrome/comm.jar" "$OUT/npm" "$OUT/experimental.jar"
~~~

For a replay, put the experimental JAR in the test copy as RETRO/chrome/comm.jar. On a local RETRO/START.HTM, attach window.onerror before loading the site script in the head. Load lib, m24-ui and m24-animation in that order in the body. Three seconds after script execution, check the loaded class on the document element and count uncaught errors. Keep a copy of the framebuffer and script hashes for comparison.

## Stage and test

The staging tool expects a FAT16 first partition at LBA 63 and a clean Glass9x seed with C:\RETRO, the app-local OLE fix, C:\G9X\WEB.EXE and the existing Windows 95 desktop helpers. Choose a new output filename each time.

~~~sh
sh drivers/wifi/build.sh
sh tools/win95/build.sh
python3 -B patches/win95/stage.py "$SEED" "$OUT/win95.hdd" \
    --cache "$OUT/npm" --wifi build/G9XWIFI.EXE
sh tools/win95/verify.sh "$HOST" "$SEED" "$ISO" "$OUT/npm" "$OUT/check"
~~~

For the J516c desktop run `sh tools/j516c/build.sh` and add `--j516c build` to the staging command with the picker. This replaces the known temporary launcher, adds the MacBook Pro model in OEMINFO.INI and labels matching devices when the desktop starts. The English device descriptions and instance numbers are specific to this OSR2 seed. The hardware IDs and driver bindings stay intact. The two monitor records refer to the same internal display. The [optional boot profile](../../tools/autojoin/README.md) handles Wi-Fi before DHCP.

Omit the cache and Wi-Fi arguments for a disk with just the memory setting. Add `--desktop build` for the one-shot on-device diagnostic with the known desktop shell. That variant starts the local browser check before the Wi-Fi picker. The browser reports readiness through a fixed window title. The guest helper sends memory counts and fixed events over COM1. It does not collect arbitrary titles, network names or input.

HOST must be an AuroraCsm host runner with the Win95 fixes, serial output, copy-on-write disks and an isolated PCnet wire fixture. The verifier boots two scratch disks with one vCPU at 768 MiB. The memory probe allocates 52 blocks of 8 MiB, writes different boundary markers on each 4 KiB page and checks all 106,496 pages in reverse order before freeing them. The web probe waits for the local JavaScript checks and checks for a DHCP acknowledgment. Inspect web.ppm and verify evidence.sha256 from the same working directory. The exact RAM check is specific to this OS build.

A local page pass does not establish Internet access. Verify a public page separately on the physical machine after joining Wi-Fi. Keep screenshots and disk capture disabled once network selection starts.

See the [J516c verification record](../../docs/j516c-win95-768.md) for the tested builds and limitations.
