# J516c native panel

This opt-in profile targets the built-in 3456 × 2234 panel on Mac15,9
(T6031, board 0x46). Keep a separate VGA disk for recovery. Only use the
single-vCPU, RAM-disk AuroraCsm lab with internal storage disabled.

## Desktop and keys

* `G9PANEL.DRV` is a fixed-mode Win16 display minidriver using the guest's
  own DIB engine. Windows draws into a 32-bit linear framebuffer. The
  30,882,816-byte image needs the 32 MiB aperture on both the host and
  firmware builds. The default 16 MiB profile cannot hold it.
* Windows uses 192 logical DPI. The startup helper raises small caption,
  menu, message and icon fonts and increases icon spacing. It preserves
  larger choices. Fixed-pixel applications and bitmap artwork may still
  look small. This does not add per-monitor DPI virtualization.
* Plain F1 through F12 go to Windows. Fn+F1 lowers brightness and Fn+F2
  raises it in 25-nit steps, with a 20-nit floor and the board's upper
  limit. Fn+Backspace sends Delete. Fn+Left, Right, Up and Down send
  Home, End, Page Up and Page Down. Translation follows the original
  press until release. Repeated held reports do not change brightness.
* Win95 OSR2 can supply a truncated Win16 bitmap selector when saving
  the pixels under a window. The driver checks both sides of these
  packed BitBlt operations and returns failure for an undersized bitmap.
  The caller may need to repaint. The driver never enlarges a selector
  past the storage assigned by Windows.

## Build and prepare an offline disk

Use a fresh output outside the repository. Start from a clean, shutdown
Glass9x graphics lab image with the dedicated SMCTEST startup slot on
95 OSR2 or G9LAB on 98 SE and Me. The panel desktop replaces the lab
runner on this copy. Keep the original to rerun the AGX comparison suite.

~~~sh
make win9x-panel
PANEL=drivers/display/panel
bash drivers/graphics/host/build.sh --panel "$STAGED_HOST_CSM" "$PRIVATE/panel-host"
python3 -B "$PANEL/disk.py" "$LAB_HDD" "$PRIVATE/panel.hdd" \
  --host "$PRIVATE/panel-host" --iso "$LOCAL_ISO" > "$PRIVATE/disk.json"
~~~

Use the same edition for the CSM test host, FAT16 image and local
installation media. The macOS test host uses the existing synthetic
network fixture. The builder uses mtools and boots twice. It first
runs G9DPI in the disposable guest to change the four Display Settings
DPI values through registry APIs, flush and read them back, then restart.
It checks the FATs, switches the copy away from the VGA-only palette
repair, and checks native resolution, shell metrics, edge pixels and
pointer geometry on a second copy. It publishes the unbooted panel
image with G9SIZE in the startup slot. Use `--probe` for an image that
also runs the edge and cursor checks on hardware. Keep all disk images,
Windows files and unfiltered logs private.

## Firmware and hardware verification

Start with the private [G15C firmware overlay](../../graphics/agx/firmware/).
Pass AuroraCsm and AuroraCsmCore.c from the same [Mu export](../../../patches/win9x/README.md). The builder uses the neighboring Glass portable DCP,
RTKit and DART sources. Use the same LLVM setup as the G15C build.

~~~sh
python3 -B "$PANEL/build.py" "$GLASS" "$PRIVATE/compare" "$PRIVATE/panel-fw" \
  --csm "$CSM" --core "$CSM/AuroraCsmCore.c" --exercise > "$PRIVATE/panel-fw.json"
~~~

Apply the full overlay last when linking the J516c CSM firmware. In
particular, retain its AuroraCsmCore.c and AuroraCsmBridgeDeps.c. Check
the firmware hash, all five disabled ANS flags and the guest image
hash before the volatile boot. Leave uploads, screen capture and
physical disk access disabled.

ARM64 owns the DCP mailbox and inherited display DART streams. The
session uses the measured milli-nit reading at startup because the
integer report can be a placeholder. It waits for the first BGRA swap
before pausing the redundant Aura shadow conversion. DMA allocations
remain reserved through reboot. A completed cadence check enables the
120 Hz guest presentation timer and retrace emulation. Dirty desktop
updates allow one outstanding swap. The old timing is retained if
calibration fails.

For hardware qualification use both `--exercise` on firmware and
`--probe` on the image. The firmware steps brightness and restores it,
moves a marker over 120 swap intervals before the guest starts, and
replays synthetic reports through the keyboard decoder. It logs
aggregate checks only. Omit both options for everyday startup. The
normal firmware measures cadence on unchanged pixels.

~~~sh
python3 -B "$PANEL/verify.py" "$SERIAL" --physical --exercise --probe > "$PRIVATE/panel-result.json"
python3 -B "$PANEL/verify.py" "$NORMAL_SERIAL" --physical > "$PRIVATE/desktop-result.json"
~~~

These checks distinguish DCP completion rate from application frame
rate. They do not measure panel light output with a photometer, verify
physical key travel, or certify 120 FPS in games. They cover the
internal panel only. Full-screen mode changes, external displays and
other boards are unqualified.

## J516c qualification on 2026-12-28

The lab used a local Glass9x tree based on `7c1274bccf85` and
Mu `a5c9dcd1a57a`, one x86 CPU and 768 MiB. The ARM64
overlay used Glass `78315cf42627`. Each physical boot reached
Explorer at 3456 × 2234 × 32 with 192 DPI on both axes. Menu and icon
fonts reported 22 pixels, caption height 36 and icon spacing 150.

| Physical guest | Profile | Firmware SHA-256 prefix | Time for 120 DCP intervals |
| --- | --- | --- | --- |
| Windows 98 SE | exercise and probe | `17e61386ac3f24df` | 0.999991 s |
| Windows Me | exercise and probe | `6fbafaa628e8f899` | 0.999956 s |
| Windows 95 OSR2 | exercise and probe | `f45b766c19b850ad` | 1.000035 s |
| Windows 98 SE | normal | `b32079241aa0c40e` | 1.000008 s |

Each exercise run recorded the 140 → 115 → 140 nit feedback sequence,
twelve function keys, two brightness chords, five navigation chords and
successful edge and pointer probes. The first 98 SE run used the earlier
diagnostic minidriver. The normal 98 SE boot used the final minidriver and
the stricter check for a completed BGRA attachment. The three normal
desktop images were also booted with the macOS CSM test host.
All four physical sessions closed the power service and returned to
the Aura proxy. There were no guest uploads or transfer errors.

## Failure cases and hardware acceptance

* The wrong board, a missing display window, a mismatched framebuffer,
  an unsupported firmware image, occupied DART slots or an inherited
  mapping into guest memory must stop adoption before a DCP write.
  Recheck the three stream roots. Preserve all inherited mappings.
* An unacknowledged mode switch, a missing 24 MHz timestamp, a mailbox
  timeout, a stale swap ID or a DART error must never count as 120 Hz.
  Check consecutive completions against elapsed time. Report display
  cadence separately from guest frame production.
* Preserve the default framebuffer until the DCP accepts the scanout.
  DMA pages remain reserved through reboot. Never restart a failed
  session or reuse live mappings. Keep internal drives disabled.
* Exercise a bounded brightness change and restore in the temporary
  hardware lab. A submitted change alone does not prove panel response.
  Verify firmware feedback, keep a nonzero floor and check cold startup.
* F1 and F2 need both press and release events. A consumed brightness
  chord must never leak a break code into Windows when Fn changes.
  Preserve ordinary function keys, simultaneous keys and modifiers.
* A valid large mode can still overflow video memory, map the wrong
  stride, render an unreadable desktop or break the mouse cursor.
  Check the guest DC, font size, edge pixels and pointer geometry with
  the guest display driver installed on a disposable disk. Keep the
  existing VGA image as the recovery path.
