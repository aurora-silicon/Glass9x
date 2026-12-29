# J516c desktop verification

On 28 December 2026 the M3 Max (Mac15,9) ran the following disposable
AuroraCsm sessions. Each used one x86 vCPU and 768 MiB of guest RAM.
Internal Apple storage was disabled. The wireless profile remained private.
See [game API checks](#game-api-checks) for the latest package. The first
table describes the original three-client baseline.

| Windows | Boots | Temporary HDD | Guest graphics | Power and disk |
| --- | ---: | ---: | --- | --- |
| 95 OSR2 | 1 | 504 MiB | G9XGFX, GLDEMO and DXDEMO passed | APM matched advancing SMC data. No restart exercise. |
| 98 SE | 2 | 1008 MiB | All three passed twice | Live power on both boots. Both scratch files survived the restart. |
| Me | 2 | 1008 MiB | All three passed twice | Live power on both boots. Both scratch files survived the restart. |

Each session recorded an onboard adapter link and DHCP acknowledgement.
Each boot returned scan results, started the picker and scroll helper,
and reported a PS/2 input bridge with the USB stack absent or disabled.
The USB check verified the internal-storage guard. Physical USB hotplug,
manual gestures and recovery from a dropped access point still need a
separate hardware exercise. Windows 98 first edition, audio, suspend,
resume and backlight control were outside this run.

## Reproduce the initial three-client baseline

1. Build the [guest package](../tools/win9x/) and the separate
   [graphics package](../drivers/graphics/) with
   `make win9x-package win9x-graphics-package win9x-lab`. The graphics-aware
   Setup media check covered 16 applications and 513 imports for each of
   98 SE and Me.
2. Build the [temporary desktop overlay](../patches/win9x/README.md) from
   the pinned public Mu sources. Use a clean build tree for each edition,
   keep the radio payload with its firmware, and disable internal storage.
   Windows media and device firmware assets must be supplied locally.
3. Use a fresh guest copy. Enable the [persistent disk exercise](../tools/win9x/lab/)
   only on 98 SE and Me. Use protected-mode IDE in PIO mode with DMA
   disabled. The second boot must retain the original RAM disk and read
   back both the 8 MiB and 32 MiB patterns. A physical reboot loses the disk.
4. Run the three graphics probes in order on every boot. Keep COM1 logs
   private. Save the JSON emitted by the following checks.

~~~sh
python3 -B tools/win9x/lab/graphics.py "$LOG95" > graphics-95.json
for edition in 98se me
do
    python3 -B tools/win9x/lab/graphics.py --rounds 2 "$PRIVATE/$edition.log" > "graphics-$edition.json"
    python3 -B tools/win9x/lab/restart_power.py "$PRIVATE/$edition.log" > "power-$edition.json"
done
~~~

Earlier 98 SE attempts retained the files while losing live power telemetry.
The guest shutdown path closed the power service and the TSO teardown also
released it. The [Mu restart handler](https://github.com/aurora-silicon/mu/blob/bfcc66a7c7e310ee66ebb27dbb039bea4c8b48d6/Tools/LegacyCsm/restart-power.patch)
keeps the service active across the in-place reset. Require advancing samples
and a comparable Windows battery reading on both sides of the reset.

## Original CPU graphics baseline

The Windows desktop still uses VGA. The 1280 × 800 × 32 mode was a temporary
firmware test surface. The app-local OpenGL and Direct3D 7 subsets rendered
on the J516c ARM64 CPU. These tests cover drawing, pixel readback, presentation
and resource lifetime. They do not qualify arbitrary applications or games.

In a separate macOS comparison an Apple M5 Max GPU matched 1,569,792 reference
pixels in ten draws per edition. This was independent of the M3 Max runs below.

## Initial J516c triangle tests

The [optional G15C overlay](../drivers/graphics/agx/firmware/) runs the
Glass9x triangle shader on the M3 Max. The firmware identified GPU
`0x07041100` with 40 cores, started RTKit, published the user page tables
and waited for retirement of each compute job. The tests used the same six
guest binaries as the CPU runs.

Each round exercised two 64 × 64 coverage draws, one 1280 × 800 shaded
triangle, one 320 × 240 OpenGL draw and six 320 × 240 Direct3D 7 draws.
In comparison mode the CPU rasterized an independent surface. The GPU
changed 369,696 pixels per round. The verifier checked every surface pixel,
including the unchanged background, plus the application readbacks and
presentation markers. A GPU boot probe followed by CPU draws failed the
hardware verifier as intended.

| Windows | Hardware check | Draws | Pixels compared |
| --- | --- | ---: | ---: |
| 95 OSR2 | One comparison round | 10 | 1,569,792 |
| 98 SE | Two comparison rounds across a guest restart | 20 | 3,139,584 |
| Me | Two comparison rounds across a guest restart | 20 | 3,139,584 |
| 95 OSR2 | GPU-only round with guest pixel checks | 10 | CPU reference omitted |

All 7,848,960 pixel comparisons passed. Each of the 50 dispatches retired
with its own generation and changed pixels in the destination surface.
Both guest restarts preserved the GPU session and passed the retained-disk
and power checks. A final Windows 95 build omitted the CPU rasterizer and
completed ten additional hardware draws, including the GL and Direct3D 7
application readback, presentation and lifetime checks.

The host tests separately
exercised the stalled-job timeout and firmware-halt paths with simulated
hardware.

The Windows 95 bring-up also ran a separate reference loader emitted by
Aurora Mesa. Its ten draws matched. That diagnostic is excluded from the
table. The earlier attempt to store the CPU reference surface in static
firmware data exceeded the initial firmware-volume memory budget.
The current build keeps that surface in reserved CPU memory.

Use the same commands in the reproduction section with the added
`--j516c-agx compare` option on the graphics checker. For an overlay
without the CPU reference, use `--j516c-agx gpu-only`. Keep the full
serial capture private. The JSON contains the command tags, surface sizes,
retirement timings and digest. Timings measure the submit call through
retirement and do not establish an application frame rate.

These tests cover the G9R1 triangle renderer and the Glass9x OpenGL and
Direct3D 7 subsets. The Windows desktop remains VGA. Applications that use
the system OpenGL ICD or DirectDraw HAL do not use this path.

### Thermal observations

During the 95 comparison boot and the Me boot, the SMC reported zero RPM
on both fans at startup and the optional fan boost disarmed before taking
ownership. On Me the hottest reported sensor had already reached 93.0 °C
before the first draw and reached 94.8 °C during the run. Both fans
eventually reported nonzero speed under system control. In the final
GPU-only 95 session the boost engaged and both fans exceeded 5,000 RPM.
This short test did not qualify sustained performance or cooling.

### Firmware identifiers

The following SHA-256 values identify the private volatile test images.
The shared GPU sources, kernel, guest binary hashes, individual job timings
and pixel counts are recorded separately in the lab JSON.

| Edition | Mode | SHA-256 |
| --- | --- | --- |
| 95 OSR2 | compare | `3a2e6436095f9aef46afe229881ca1a9f9130fcdd072ce636e51f8003f25f4e7` |
| 98 SE | compare | `e8cbabf45ab83c739449be2de3f709311bf1b8b6ea9ea8f4bfab376abaf7623f` |
| Me | compare | `e668e7591cac2f7d81de561faf6816ddf8b32d61732258b2af7e6224b0d01d60` |
| 95 OSR2 | gpu-only | `42fb453bee46b0c0c060ab580a0f121bf307b7ec7198dc57ac0f706eebf163dd` |

## Initial package identities

These hashes describe the earlier three-client runs. The extended lab
uses a new archive with five DLLs and seven executables.

| File | SHA-256 |
| --- | --- |
| Glass9x-J516c.zip | `0dc014253869eaa2521a81ca7cb4493c5e18c5c0d61b1c1e0d04d6bbeed7c64a` |
| Glass9x-G9R1-Lab.zip | `69b157a405e067763cdacee90b59f4a82da9dbd0e6d2270a34fa387f2402dad6` |

## Extended hardware tests

The earlier extended lab ran the first seven [graphics clients](../drivers/graphics/LAB.TXT).
The first three check the original G9R1 interface and the private API converters.
G9PIPE exercises textures, depth rejection, blending, fill and copy, then measures
24 fills. GLTEST, DDTEST and DXTEST use standard Windows imports. Each full
round contains 96 application operations. Separate firmware markers count
640 × 480 VGA plane conversions. They provide a lower bound on desktop frames.

For the system-directory test, use [the offline staging procedure](../drivers/graphics/)
and retain the manifest. Verify that all five library hashes resolve to
`WINDOWS/SYSTEM` and none of the same files remain in the executable directory.
Do this only on a fresh scratch copy. The converters implement a subset of the
standard API and replacing DLLs can break programs that need missing exports.

Use the [desktop builder](../patches/win9x/README.md) for each edition.
It applies Mu’s restart handler, attaches the G15C renderer and installs the
cooling guard. Build the [paired Aura revision](../patches/win95/cooling/README.md#paired-aura-change-and-remaining-limits)
with boost enabled only for supervised J516c runs. Keep all five storage
options off, the source disk read-only and guest uploads disabled.

~~~sh
python3 -B tools/win9x/lab/graphics.py --require-clients --j516c-agx compare \
    --rounds 2 "$SERIAL" > graphics.json
python3 -B tools/win9x/lab/restart_power.py "$SERIAL" > restart.json
python3 -B tools/win9x/lab/cooling.py "$SERIAL" "$CONSOLE" > cooling.json
~~~

Windows 95 uses one round and skips the retained-disk check. For a build without
the comparison rasterizer select `--j516c-agx gpu-only`. Use the firmware counter
for submit-through-completion latency. A guest tick can cover the whole fill
loop. These measurements exclude guest translation, transfer, window presentation
and comparison time. They cannot be converted into a game frame rate.

### Extended results on 28 December 2026

All seven clients passed in each round. The five graphics DLLs matched the
lab archive in every run. The Windows 95 comparison predates the duplicate-open
guard and revised fan policy. It used earlier G9XGFX and GLTEST clients.
The final 95 GPU-only run, 98 SE and Me used all twelve packaged binaries.

| Guest | Mode | Rounds | AGX operations | VGA conversions, minimum | Median 320 × 240 fill | Hottest sensor through exit |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 95 OSR2 | Compare | 1 | 96 | 128 | 610.789 µs | 84.6 °C |
| 98 SE | Compare | 2 | 192 | 512 | 617.185 µs | 88.0 °C |
| Me | Compare | 2 | 192 | 1,152 | 612.590 µs | 93.1 °C |
| 95 OSR2 | GPU only | 1 | 96 | 256 | 603.706 µs | 88.7 °C |

The 480 compared operations matched the reference across 36,874,240 color
and 4,024,320 depth values. Another 96 operations retired with the CPU
comparison rasterizer omitted. Both 98 SE and Me retained the 8 MiB and
32 MiB files across a guest restart with protected-mode IDE in PIO mode.

All three revised power sessions acknowledged closure. The SMC had already
taken control on 98 SE and Me. Aura verified release on the final 95 run.
None of those runs exercised the revised cold-start deferral. The Me peak
occurred under automatic control. Equilibrium under sustained load remains
unverified. Keep this configuration supervised.

The earlier package was missing OpenGL exports used by Cinebench 2000,
CrystalMark and Tirtanium. The mixed Tirtanium client also needed the older
`DirectDrawCreate` interface. That run did not measure a game or benchmark score. The VGA conversion count covers planar conversion only. Explorer
remains at 640 × 480 and general GDI acceleration is still outstanding.

### Replay the extended evidence

Extract `Glass9x-AGX-evidence.zip` into an empty directory. Run
`shasum -a 256 -c SHA256SUMS` there, then follow the four commands in
`README.txt` from the Glass9x root. Each command must reproduce the adjacent
`graphics.json` when parsed as JSON. The filtered events contain only
graphics markers. Use `summary.json` for the original verification digests,
binary identities and per-run timings. The archive excludes raw console
logs, firmware, installation media and wireless profiles.

| Archive | SHA-256 |
| --- | --- |
| Glass9x-G9R1-extended.zip (originally Glass9x-G9R1-Lab.zip) | `00524ee5bd7c557ac0cdb38a00b166a36c8d5ba46cf13a7a4c5786d3e94ee158` |
| Glass9x-AGX-evidence.zip | `7df40e294ac544a4ab49d5ed01e342584aa8fc96a76687d9f28b05e17998d750` |

### Failures found during the extended run

* A cold Me boot attempted boost during fan spin-up. The controller rejected
  the write and release was unconfirmed. The test stopped and the machine
  returned to the boot proxy. The revised firmware waits through the first
  pair of readings above 1,000 RPM after a low-speed sample. It stops trying
  after controller takeover or a failed transition. The temperature summary
  now includes samples where only fan policy was unknown.
* A later Me run passed the 96 graphics checks but its startup APM report
  predated the disk verifier. The verifier classified it as stale. That run
  is excluded from qualification. The updated verifier launches its own
  power probe, checks its exit code and reads a dedicated file. Both startup
  and verifier reports showed matching Windows and SMC readings in the
  corrected 98 SE and Me tests on both sides of a guest restart.
* A second surface-open request could overwrite the depth pointer if the
  renderer was unavailable. The current firmware rejects duplicate opens
  until the active surface closes.

## Game API checks

On 28 December 2026 the [nine-client lab](../drivers/graphics/LAB.TXT)
tested selected OpenGL 1.1, WGL, DirectDraw and Direct3D 7 behavior.
The [failure cases and replay commands](../tools/win9x/lab/game-paths.md)
describe what each check covers. These results do not establish full API
conformance or general game compatibility.

### Physical J516c runs

Each edition used a fresh temporary boot with the same five DLLs in the
scratch Windows system directory. The G15C ran the raster commands. The
reference renderer compared the color and depth results. Each guest also
checked API behavior and selected expected pixels independently. Matching
the CPU alone could miss a shared error in a frontend or command encoder.

| Windows | GPU submissions matched | Color values | Depth values | Peak temperature |
| --- | ---: | ---: | ---: | ---: |
| Windows 95 OSR2 | 225 | 11,899,904 | 3,122,176 | 81.3 °C |
| Windows 98 SE | 225 | 11,899,904 | 3,122,176 | 88.9 °C |
| Windows Me | 225 | 11,899,904 | 3,122,176 | 90.1 °C |

All 675 submissions matched the reference. The checks compared
35,699,712 color values and 9,366,528 depth values.
The totals cover application work. Desktop plane conversion is separate.
Each boot completed all 270 GLGAME checks and 11 DXGAME phases. Additional
probes covered primary surface handoff, DirectDraw 1 and 2, D16 attachment,
material validation and directional, point and spot lighting.

Each boot confirmed fan release. On 98 SE and Me, both fans
started under automatic control. Firmware deferred taking control for one
poll during spin-up, then verified boost on both tachometers. Both guests
also passed the 8 MiB scratch file and battery checks. No run enabled
internal storage.

The new package was tested in comparison mode on single boots. Guest
restart and GPU-only results above apply to their earlier packages.

### Application checks on the host

Separate disposable Win9x guests used the Apple OpenCL comparison backend.
Both applications loaded the tested system DLLs. These observations do
not establish game performance on the physical J516c.

* GLQuake on 95 OSR2 reached demo playback and displayed the world and
  HUD. The console recorded an inventory event. The host logged 249,309
  matching submissions. The 16-color desktop remained dark even with
  dithering. No timedemo score was verified.
  The window was 320 × 240 with gamma 0.5, nearest filtering, textures
  limited to 256 and audio and networking disabled.
* Tirtanium 1.60 on 98 SE ran the Direct3D HAL single benchmark at
  320 × 240 × 32, normal detail and normal textures, with music and
  desktop rendering off. The host logged 20,768 matching submissions.
  The result file reported 0.4 fps in this instrumented configuration.
  The application warned about vertical blank and missing fog. Its
  video memory estimate was implausible. Scene accuracy is unverified.

Six executables had no unresolved static OpenGL or DirectDraw imports.
This includes GLQuake, Cinebench 2000, CM09OGL and three Tirtanium variants.
In that build, 181 of 336 GL 1.1 names matched the reference declarations and
argument sizes. This check cannot establish API semantics or dynamic
symbol resolution. That renderer used one target up to 640 × 480,
one nearest-sampled texture stage up to 256 × 256 and affine texture
coordinates. Mipmap filtering, stencil, Direct3D fog and specular
highlights were unsupported.

### Replay the game API results

Extract `Glass9x-Game-API-evidence.zip` into an empty directory, then run
`python3 -B replay.py` from that directory. It checks the file hashes and
reconstructs all six probe runs from allowlisted events. It also checks the two
application traces for the expected GPU matches. Replay does not launch
either application or verify the appearance of its output. The archive
excludes games, guest disks, raw logs and credentials. Compare the guest package digest
against `package.sha256` and use the exact firmware and guest pair for
a new hardware run. The hardware records include the staged image and
firmware hashes.

| Archive | SHA-256 |
| --- | --- |
| Glass9x-G9R1-Lab.zip | `28842906dbdf55963ca172ba86d57b723bb2a9e6ef7fc8064b989cc023f101d6` |
| Glass9x-Game-API-evidence.zip | `7104434e10f27068435e798d133c549d9c3de4679d43a881ab333d4da76b7e58` |

### Graphics compatibility follow-up, December 28, 2026

This pass used disposable, single-vCPU guests and the AGX comparison
firmware. The [test procedure](../tools/win9x/lab/game-paths.md) covers
the public OpenGL, WGL, DirectDraw and Direct3D 7 clients, including
the expected pixel colors. Matching the CPU reference alone could miss
an error shared by both implementations.

* Windows 95 OSR2, 98 SE and Me each passed 236 submissions on the
  J516c, with 11,944,960 color and 3,122,176 depth comparisons per run.
  Each guest checked that GL_RENDERER, the DirectDraw device description
  and the Direct3D device enumeration agreed on **Apple M3 Max**. Firmware
  gates this name on T6031, board 0x46 and successful AGX startup. The
  captured hardware reported 40 cores. GL_VENDOR remains Glass9x.
  The host comparator reports Glass9x reference.
* The new checks cover half-texel filtering, wrap seams, perspective
  interpolation, an in-place mip update, RGB565 and GDI texture uploads,
  vertex fog enable and disable, and the CSM retrace interface. Retrace
  here checks the firmware timing contract. It does not measure panel
  refresh or the frame rate of a game.
* The follow-up build adds one strided texture multiplication after
  attaching a D16 surface to an idle D3D7 device. Windows 95 OSR2,
  98 SE and Me passed all 237 submissions on the host, with 11,949,056
  color comparisons each. The same check passed on the J516c under
  Windows 98 SE, including 3,122,176 depth comparisons.
* The 238-draw build added a read of the last texel in a 512 × 256
  atlas after an oversized replacement failed. The full level and command
  header occupy 33 read-only 16 KiB pages. The submission harness verified all 578
  mapped pages and their guards, including timeout and firmware halt
  runs, both normally and with address and undefined behavior sanitizers.
* The last draw in the 239-draw build binds a texture created with a
  stage-one hint to stage zero. The expected green result distinguishes the
  new texture from the previous one. The verifier rejected eight altered
  host recordings, including an incorrect adapter name and a missing
  GPU completion. Three further board replays failed as expected after
  changing the RTKit GPU ID, core count or renderer name.

#### Independent applications on the test host

GLQuake ran demo1 in a window on Windows 95. The 320 × 240 status bar
previously had 12,335 near-white pixels out of 15,360. After the update
with linear filtering and nearest mip selection the same rectangle had
none. The count measures the blank bar. It cannot certify the scene.
A 640 × 480 run on an 800 × 600 true-color desktop also showed textured
walls, a weapon and a status bar. The image remained dark and the
loading console had a white background in the 237-draw build.
The trace showed the console used a 512 × 256 texture. The 238-draw
build restored that texture and the 239-draw build uses the identical
OpenGL and GPU DLLs. A second 640 × 480 run with `-gamma 0.35` on
the final build brought out dark stonework and floor detail. The driver
does not force this setting. No timedemo score was recorded.

On Windows 98 SE, the DirectX 7 SDK Filter sample showed its two
textured panes. Lights drew frames. Lightmap advanced past device
selection into a dark room and MFCFog advanced past depth initialization
to show terrain and linear vertex fog controls. The light initially
appeared as a white square.
After preserving the texture placement hint, the SDK sample displayed a
light spot and falloff across the wall. Scene accuracy still needs a
reference capture. Tirtanium 1.60 completed its Direct3D run with a
hardware fog warning. These observations come
from separate host runs. The hardware receipts cover the test clients.

The archived HCT 9.1 and 9.6 OpenGL CONFORM executables still require
47 and 46 missing imports respectively. HCT 9.6 COVGL requires 153.
The HCT DirectDraw test application opened its interface. No complete
HCT run is claimed. The ABI audit matches 182 of 336 core GL 1.1 names
and argument sizes. Remaining gaps include trilinear filtering, stencil,
D3D mipmaps, additional texture stages and table fog.

#### Final comparison and presentation checks

The same five graphics DLLs and QUALITY.EXE passed on the J516c in
Windows 95 OSR2, 98 SE and Me. Each run matched 239 GPU submissions,
11,957,248 color pixels and 3,122,176 depth values. Built-in storage
was disabled. The firmware acknowledged power release on each exit.

The Tirtanium test uncovered a presentation race after those checks.
The game could clear the render target between Flip and the next video
tick. In the Windows 98 SE host run, 11 of 12 nonuniform submissions
reached the display as a solid color. The firmware now copies the
completed image to a front buffer on G9_SHOW. It keeps only the latest
completed image between display ticks. In a second run, all 212 display
callbacks matched the latest submission across 16,281,600 pixel checks.
That included 12 nonuniform scenes. The first scene matched the original
submitted image byte for byte. The hardware fog warning remains.

After this firmware change all three host tests and the physical 98 SE
test passed again using the same disks. Physical 95 and Me runs used
the previous presentation path. Only the host captured application
images and checked the Tirtanium display callbacks. These checks do
not measure panel refresh or certify the scene against a reference GPU.

#### Replay the December 28 graphics checks

Extract `Glass9x-Graphics-Replay.zip` into an empty directory. Run
`python3 -B replay.py` there with Python 3.10 or later. The replay
checks file digests, 15 host runs, nine device runs and the two
Tirtanium display traces. It verifies recorded events without running
Windows or launching a game. The bundle includes the GL import audit,
submission timings, selected source digests and guest package hashes.
It excludes raw logs, Windows images, game files and screenshots.

The archive SHA-256 is `5de8c45b2112a952f887a9088d2d9e8d2894c95da48c2ec21ca8d97fad946202`.

## Extended desktop and graphics verification

The December 28 follow-up used the [pinned public Mu export](../patches/win9x/README.md)
on the J516c with one x86 CPU, 768 MiB RAM and internal storage disabled.
The earlier 239-draw results above describe a different package. The new
[extended profile](../tools/win9x/lab/game-paths.md) adds GL 1.1 compatibility,
D3D7 and fullscreen recovery exercises. Each edition passed first on the
host and then on the physical M3 Max.

Each hardware run matched **2,239 draws**, **162,982,912 color comparisons**
and **3,798,016 depth comparisons** against the CPU reference. The game
clients checked 80 additional GL cases and seven D3D7 groups, including
nonzero mip sampling. DirectDraw exercised cooperative mode changes, flip
and GDI surfaces, focus loss, D3D7 recovery and return to the desktop.
These checks cover selected API paths. They do not certify conformance.

| Guest | APM checks matched | Peak sensor | Target upload bytes avoided through draw 2,176 |
| --- | ---: | ---: | ---: |
| Windows 95 OSR2 | 1 | 84.6 °C | 639,209,472 |
| Windows 98 SE | 2 | 84.3 °C | 638,877,696 |
| Windows Me | 2 | 87.8 °C | 637,980,672 |

The firmware reports cumulative savings every 64 draws. These counts
measure avoided copies, with readback still enabled. They cannot predict
game FPS. The onboard radio received DHCP acknowledgements on all three
boots. The protected-mode disk client ran on 98 SE and Me. Each explicit
CSM exit acknowledged SMC release and recorded AGX power-off code zero.
This exercises firmware teardown. Windows menu shutdown remains a separate
test.

### Reproduce the extended checks

Build `make win9x-graphics-extended-package`. The resulting 17 binaries
include the original ten clients, five DLLs, G9EXT and DDFSTEST.
[Lab instructions](../drivers/graphics/LAB.TXT) describe the order and
[probe verification](../tools/win9x/lab/game-paths.md) covers the serial
and power checks. Run one expanded suite per comparison boot. The
[offline checkpoint procedure](../patches/win9x/README.md#reproduce-the-cold-checkpoint-test)
also passed across two physical boots using a synthetic 504 MiB FAT16
image. The second boot read the expected marker and reported no dirty
blocks. No Wi-Fi session was exported.

| Package | SHA-256 |
| --- | --- |
| Glass9x-G9R1-Lab-Extended.zip | `1dc732808ab3e9bdef85ebadfc4ff22e4660ba4c5e43223ae6620d97bbfd91ff` |
| Glass9x-G9R1-Lab.zip | `3dcb69685f74d42af4d47905e7cc59fd0a2848242fce1a45968e27aab0106d48` |

### Game launch checks on the extended build

[The game lab](../tools/win9x/lab/timedemo.md) builds separate launchers
and a diagnostic transport. It requires local game files. The instrumented
transport counts successful DIB submissions, including menus and loading
screens. Neither these observations nor the AGX draw count measure FPS.

| Application | Host lab observation | J516c observation |
| --- | --- | --- |
| GLQuake | 95 OSR2 drew a demo scene, at least 320 presents | An earlier 95 build ran for 628 seconds with 512 logged retirements and no recorded GPU faults. The peak was 87.9 °C. |
| Quake II test | 95 OSR2 played demo1. Removing the adapter reproduced the local UDP socket error. | 95 OSR2 logged 32 window presentations and a prefix of 512 AGX retirements with internal DHCP. Startup needed no input or external network. No GPU error was recorded. |
| Unreal Tournament demo 348 | The Entry menu rendered on 95 OSR2 and 98 SE | On 95 OSR2 the median host-observed interval between DIB submissions fell from 7.022 s to 0.742 s in the Entry menu. Both runs logged 512 AGX retirements without a reported GPU error. |

#### Quake II startup and game performance

On the earlier offline firmware, Windows 95 had no PCnet adapter for its
TCP/IP binding. The test release opens a UDP socket even for local demo
playback. The log stopped growing at 461 bytes on the J516c, with no draw
and a modal error. Removing the adapter in the host lab reproduced
`UDP_OpenSocket: socket:` at 466 bytes. The five-byte difference comes
from the renderer names. The game had already initialized OpenGL. Disabling
CD audio alone left the problem unchanged.

The [offline games profile](../patches/win9x/README.md) keeps PCnet and
serves DHCP entirely in memory. A disconnected adapter alone reached 16
presentations after dismissing the DHCP prompt. With internal DHCP, the
same machine launched unattended. The launcher detects missing UDP
support before starting the game. Both profiles kept Wi-Fi and physical
storage disabled. Neither received a host network, a password or a boot
file. The verified launch covers the test release and local demo only.

The Unreal Tournament comparison used the same 640 × 480 window, 32-bit
800 × 600 desktop, Entry map, launcher and renderer. The only changed file
in the guest manifest was the diagnostic transport DLL. Updated firmware
batches [G9R1 transfers](../drivers/graphics/performance.md) and limits
[GPU readback](../drivers/graphics/agx/firmware/README.md) to potentially
modified spans. The figures combine these changes. They compare one run
per build using the [13 intervals from swap 3 through 16](../tools/win9x/lab/timedemo.md#measuring-host-observed-intervals).
The first 512 draw records in both runs had identical dimensions, flags
and texel counts. Their aggregate submit-to-completion times were 300.05 ms
and 299.56 ms respectively. This timer excludes presenting and copying
the image. No screen capture was taken. This remains slow for play. The
tutorial and Morpheus maps previously failed during asset loading and
remain unqualified.
No timedemo score or full game compatibility is claimed.

#### Bulk transfer and readback verification

The December 28 performance build used the same Mu revision and the
same five driver DLLs on all three editions. Each passed the host suite
and the physical J516c comparison boot. In comparison mode the firmware
also checks the optimized copies against the reference surface. The guest
checks a 1280 × 800 readback across 1,000 pages. The old scalar firmware
path passed a separate Windows 95 OSR2 host run.

| J516c guest | Matched draws | Color checks | Depth checks | Peak sensor |
| --- | ---: | ---: | ---: | ---: |
| Windows 95 OSR2 4.00.1111 | 2,239 | 162,982,912 | 3,798,016 | 81.2 °C |
| Windows 98 SE 4.10.2222 | 2,239 | 162,982,912 | 3,798,016 | 85.4 °C |
| Windows Me 4.90.3000 | 2,239 | 162,982,912 | 3,798,016 | 87.6 °C |

All three short sessions acknowledged power close and AGX shutdown.
The Me capture includes a verified cooldown release before a later SMC
takeover. The [session verifier](../tools/win9x/lab/endurance.md) checks
the release poll against the Aura console. No cooling policy changed.
Only Windows 95 OSR2 ran Quake II and UT Entry on this hardware.

The following SHA-256 values identify the rebuilt lab archives. The game
launcher and diagnostic transport DLL stay outside both packages.

| Package | SHA-256 |
| --- | --- |
| Glass9x-G9R1-Lab-Extended.zip | `24471a6bfa1a0fbeaacffc4fb6b77749fc83340addf5fc26231d1fe87fe74ab2` |
| Glass9x-G9R1-Lab.zip | `280fd7616d1b42f8ec51dfaab09825166c6c323944da1edd30dd05a2b29e1b6f` |

#### Remaining benchmark limitations

3DMark99 MAX still requires legacy DirectDraw 4 and Direct3D 3 interfaces.
The 98 SE loader can resolve the six [video memory exports](../drivers/graphics/ddraw/vidmem.md)
used by DirectSound. Its initialization still failed with error 1114 under
DDHELP, blocking 3DMark2000 before rendering. The control using the
original 98 SE DirectDraw loaded DirectSound and then encountered the
DirectX 7 requirement.
