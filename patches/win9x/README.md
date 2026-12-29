# J516c temporary desktop build

The shared build starts from public [Mu f868b59b](https://github.com/aurora-silicon/mu/commit/f868b59b1eaf0139c66b9bb896fa5cf1a0cae5de).
Use a disposable checkout at that commit, including its submodules and
build prerequisites. Never install this image to flash or copy this boot
manager into a general-purpose firmware build. It selects the temporary CSM
path with Secure Boot disabled. The J516c hardware profile must disable
all five ANS storage flags. The operating system runs on a RAM copy.

The [exporter](volatile.py) reads committed objects with `git archive`,
runs [Mu’s desktop exporter](https://github.com/aurora-silicon/mu/blob/f868b59b1eaf0139c66b9bb896fa5cf1a0cae5de/Tools/LegacyCsm/export.py) and verifies both ROMs with NASM.
The pinned SHA-256 of `source.json` authenticates the selected guest and all
exported sources and tools. Recreate the export if any file changes.
Mu supplies the common VM86 and IDE fixes. The explicit Win9x profile adds
virtual VGA access for the protected-mode display driver. Only 98 SE and Me
use the 1008 MiB disk profile. Only Me needs the enlarged EBDA. The [desktop builder](desktop.py) checks the export and
composes the shared radio, graphics, cooling, RAM and panel overlays.
Use Python 3.12+, NASM, LLVM and the prerequisites in the [AGX build
guide](../../drivers/graphics/agx/firmware/README.md) and [radio
guide](../win95/radio/README.md). The J516c wireless and touch firmware,
guest media, test disks and boot profiles stay local.

## Build from the Glass9x root

Use a new private directory outside all checkouts. Set MU to a local
public clone, FRESH_MU to the disposable pinned build tree, GLASS to
the qualified Glass source, RADIO to the private firmware staging
directory and MESA_NATIVE_TOOLS to the shader tools. Use a fresh Mu tree
for each edition. The radio packager can generate different image hashes
on successive runs. Pair each build with its own radio payload.

~~~sh
set -eu
umask 077
export CLANG=clang LLVM_AR=llvm-ar LLVM_LIB=llvm-lib
guest=win95  # win98 for 98 SE, winme for Me
python3 -B patches/win9x/volatile.py "$MU" "$PRIVATE/base" --guest "$guest"
AGX=drivers/graphics/agx
python3 -B "$AGX/verify_e2e.py" "$GLASS" "$PRIVATE/engine"
python3 -B drivers/graphics/compile_g15c.py "$MESA_NATIVE_TOOLS" "$PRIVATE/g15c"
python3 -B "$AGX/firmware/build.py" "$GLASS" "$PRIVATE/engine/arm64" \
  "$PRIVATE/g15c" "$PRIVATE/hardware"

test "$(git -C "$FRESH_MU" rev-parse HEAD)" = f868b59b1eaf0139c66b9bb896fa5cf1a0cae5de
test -z "$(git -C "$FRESH_MU" status --porcelain)"
python3 -B patches/win9x/desktop.py "$PRIVATE/base" "$GLASS" "$RADIO" \
  "$PRIVATE/hardware/gpu.lib" "$PRIVATE/$guest" --guest "$guest" --compare --offline
cp -R "$PRIVATE/base/Silicon/." "$FRESH_MU/Silicon/"
cp -R "$PRIVATE/$guest/overlay/." \
  "$FRESH_MU/Silicon/Apple/AppleSiliconPkg/Application/AuroraCsm/"
(cd "$FRESH_MU" && Tools/mu-build j516c --with csm --without storage --with wireless)
~~~

Use the [SMC and cooling instructions](../win95/cooling/README.md)
for Aura `04149b730ff4ec393541b5bcbbbebb3ef9db1e79`. Check the target, firmware digest, storage
flags, service ABI and a successful close before reusing the proxy.
Keep the two boot modes separate.

* **Offline recovery** uses `--offline`, which omits radio startup and
  boot join. The build still links the wireless library. Use a guest
  without the picker, supply no Keychain data and restrict uploads to
  a new private checkpoint inbox. Screen uploads start disabled.
* **Offline games** add `--offline-pcnet` to `--offline` on a disposable
  disk that already has the PCnet TCP/IP binding installed. The firmware
  uses Mu's in-memory DHCP test service with no boot file, no PXE boot and
  no external interface. Local sockets can open before the game starts.
  Leave the Keychain, radio, checkpoint inbox and all uploads disabled.
  This option does not change the normal recovery or Wi-Fi builds.
* **Network testing** omits `--offline` and uses the [boot join
  service](../../tools/autojoin/README.md) and the matching
  `wireless/j516wifi.bin`. Disable the inbox and all uploads. Never use
  a joined session for checkpointing. Opening the mailbox latches privacy
  for the remainder of that session.

Use `--compare` for correctness runs. Omit it for GPU-only game tests.
Score the two paths separately with [graphics.py](../../tools/win9x/lab/graphics.py)
and [endurance.py](../../tools/win9x/lab/endurance.md).

## Reproduce the cold checkpoint test

Generate a blank, synthetic 504 MiB FAT16 fixture. No installed disk or
credentials are needed. Boot its read-only `blank.hdd` as the RAM seed on
the offline profile. After `[G9TEST] checkpoint written`, request a single
save with the CSM backtick command. Wait for the final map before closing
the SMC session and restarting the machine.

~~~sh
python3 -B tools/win9x/lab/checkpoint_fixture.py "$PRIVATE/fixture"
# Perform the first boot above with its own empty inbox before reconstruction.
cd "$PRIVATE/fixture"
base=$(python3 -c 'import json; print(json.load(open("fixture.json"))["blank.hdd"])')
python3 -B "$GLASS9X/tools/win9x/checkpoint.py" reconstruct blank.hdd \
  "$INBOX" recovered.hdd --base-sha256 "$base" --receipt checkpoint.json
cmp recovered.hdd expected.hdd
~~~

Set GLASS9X to the absolute repo root and INBOX to the first transfer
directory. The code writes LBAs 2047, 2048 and the final sector. Only
MiB indices 0, 1 and 503 should be present. Cold boot the reconstructed
image with a different empty inbox. Require `[G9TEST] checkpoint restored`
and a clean bitmap. A restart within one CSM instance cannot establish
persistence. This exercise checks sector fidelity. A live Windows
filesystem still needs a clean shutdown or independent consistency checks.
See [checkpoint recovery](../../tools/win9x/checkpoint.md).
