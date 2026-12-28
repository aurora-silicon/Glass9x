# Win9x game API checks

The public-import clients exercise the portable GL 1.1 and Direct3D 7 subset.
They cannot establish full conformance. Use a disposable guest with the
extended graphics protocol. Leave production OS libraries unchanged.

## Failure modes to detect

* A forwarded or missing entry point can prevent launch. A mismatched
  stdcall decoration can return through a corrupt stack. Check PE imports,
  exports and entry points before boot. Confirm both process exit and client
  markers on the guest. Do not infer rendering from export counts.
* Old DirectDraw object methods have different signatures. Check the old
  bootstrap before using a version 7 interface. Exercise device discovery,
  noncommuting transforms, clipping and surface readback.
* Legacy discovery may call DirectDrawCreate with the default adapter GUID,
  request IDirectDraw2 and create a primary surface through version 1 before
  querying later surface interfaces. Test descriptor bounds, shared IUnknown
  identity, reference lifetime, and pointer-based Unlock with readback through
  version 7. The v2 display-mode method has two extra arguments.
* An idle windowed primary can prevent a second object from starting
  exclusive rendering. A locked primary must refuse the handoff. After
  unlocking, check a distinct pixel across the handoff and keep both
  interfaces valid until each caller releases them.
* A renderer that enumerates no Z formats exits before creating its device.
  Select an advertised D16 surface. Reject D24, size mismatch, duplicate
  attachment and CPU locking, then release the caller's reference and draw
  overlapping geometry through the attachment held by the render target.
* A material setter can accept bad data or return success without changing
  the draw. Reject a NaN, retrieve the previous material, light one triangle
  and disable its directional light for a second triangle. Check both colors
  and an untouched background pixel. A point light with known distances
  tests attenuation. A negative coefficient must leave the old light intact.
  At 45 degrees a spotlight with a 180-degree outer cone, zero inner
  angle and unit falloff should give half intensity after the diffuse
  term. Reversing the light must leave only the emissive component.
* A managed texture can lose its CPU copy, report the wrong caps or have
  incorrect pixel data at bind time. Load it through the public surface
  interface and verify the same four texels as the system-memory path.
* Vertex strides and indices can fetch the wrong data. A texture or depth
  buffer can leak between draws. Check expected colors at interior pixels
  and preserve uncovered pixels as controls.
* A GL query can report a capability that has no effect. Test normals,
  a directional light, linear fog, matrix restoration and resulting colors.
  Raster text can use the wrong color, origin, bit order, row stride or
  cursor advance. Check covered and uncovered pixels, scissor, rejected
  raster positions and the next image in the same window.
* Missing or stale serial events, an interrupted draw, a failing process
  after readback or mixing boots can all resemble a pass. Require ordered
  markers and GPU completions associated with the correct executable.
* The CPU and GPU can agree on the same incorrect input. Compare to
  independently specified client expectations as well as the reference
  rasterizer. Preserve legacy receipts without certifying them for new paths.
* Masked sprites must compare the post-texture alpha value at the threshold
  and leave both color and Z unchanged on rejection. Test an equal-alpha
  foreground draw followed by a farther opaque draw. A missed comparison or
  an early Z write obscures that farther draw. Unknown packet flags, display
  conversion and rectangle opcodes must remain disjoint from triangle state.
* A generated texture name is reserved until it is first bound. Cached
  textures can vanish after bitmap uploads, and deleted names must no longer
  be objects. Check the lifetime through the GL loader in the demo.
* An old game may request functions dynamically, fail before opening a
  window, hit a display mode limit, or never submit a frame. Use a local
  unmodified client on a disposable guest with sound and networking off.
  Keep game files separate from the driver packages.
* Selective client state pushes must restore only requested array descriptors,
  pointer values, enables or pixel-store rules. Verify mixed-depth pushes and
  query the same viewport through the double precision entry point.
* For particles and HUD lines, missing endpoints, an upside-down Y transform,
  ignoring scissor or resetting the stipple counter on each strip segment
  can silently break overlays. Verify a clipped strip with a missing pixel
  at a shared endpoint, the subsequent surviving pixel, a separate indexed
  point and a neighboring control. Invalid sizes must preserve prior state.
* A real game's alternating depth range uses GEQUAL. Leaving the previous
  comparison enabled can hide every other frame. Test all four additional
  comparisons, including equality immediately after a write and a rejected
  draw that would have corrupted the next pass.
* Multipass lightmaps use ZERO and ONE_MINUS_SRC_COLOR. Dynamic lights use
  ONE and ONE. A no-op or a stale source-alpha state washes out the scene.
  Test different RGB factors, saturation and nonzero destination values.
  The new flags must leave the 8-bit alpha reference and special opcodes
  untouched and be rejected if used without their enabling operation.

## Running the checks

Build and stage the [graphics lab](../../../drivers/graphics/README.md).
Keep the host comparison and J516c receipts separate. In the guest, run the
ten clients from the [package manifest](../../../drivers/graphics/LAB.TXT)
in order. A complete pass of the current build requires 239 submissions, including 14 in QUALITY.
GLGAME checks 270 conditions. Before its 11 independently reported phases,
DXGAME negotiates DirectDraw 1 and 2 using a zero primary adapter GUID.
It checks COM identity, lock data across surface versions, a sentinel after
the legacy descriptor and resource lifetime after releasing the first view.
The material probe draws five triangles and checks point attenuation,
spotlight falloff and the back of the cone. Use `--require-lightmap` for this
build. Recheck older captures with `--require-atlas` for 238 draws,
`--require-multipass` for 237 draws or `--require-quality` for 236 draws. The older `--require-games` option
also accepts captures predating the legacy surface probe.
An initial DirectDrawCreate failure remains a failure even if DirectDrawCreateEx
allows later phases to run. A rendered image alone cannot certify loader,
COM, capability, error and cleanup semantics.

From the repository root, verify recorded output using the command for
the backend under test. Add `--rounds 2` only for a guest restart
captured in a single trace.

~~~sh
python3 -B tools/win9x/lab/graphics.py --require-lightmap \
  --apple-gpu-log "$PRIVATE/host.log" "$PRIVATE/serial"
python3 -B tools/win9x/lab/graphics.py --require-lightmap \
  --j516c-agx compare "$PRIVATE/guest-serial.bin"
python3 -B tools/win9x/lab/game_imports.py "$PRIVATE"/clients/*.exe
~~~

The third command needs pefile and the i686 MinGW tools. It reports declared
symbols, missing names, unresolved ordinals and mismatched argument sizes.
Dynamic lookup, surface interface negotiation, display modes and rendering
require separate tests. The package contains no third-party games.

The strict replay must reject an older capture, any missing depth,
legacy or lighting result, a duplicate spotlight result, swapped point
and spotlight markers, and a missing GPU match. To check the verifier,
edit copies of the extracted host events in a separate directory and
rerun the first command against those files.

## Application runs

Use separate scratch images and your own application files. Confirm the
application and loaded DLL hashes against the staged files. Keep each
application's host GPU log separate from the ten-client sequence.

For GLQuake use the Win95 OSR2 copy with an existing model cache. Run
the command from the game directory. Confirm the vendor string, a demo
event and the appearance of the scene and HUD. Slow startup or a missing
timedemo result should be reported separately from rendering.

~~~text
GLQUAKE.EXE -window -gamma 0.5 -nosound -nocdaudio -noipx -noudp -nomouse -nojoy -width 320 -height 240 -condebug +gl_max_size 256 +gl_texturemode GL_LINEAR_MIPMAP_NEAREST +timedemo demo1
~~~

For the true-color check, use the 800 × 600 test desktop and replace the
window dimensions with `-width 640 -height 480`. Leave the other options
alone for the initial capture. Check the console during loading as well
as the final HUD. The game uploads its 512 × 256 console before the
command-line texture cap takes effect. For a separate brightness check,
use `-gamma 0.35`. This is a game setting, so keep the two runs separate.

For Tirtanium 1.60 use the combined D3D/GL executable on the 98 SE
copy. Disable desktop rendering and music. Choose the enumerated D3D7 HAL,
320 × 240 × 32, normal detail and normal textures. Run Single Bench
in a directory without a previous `BENCH.RES`. Check the new file and
the status window for missing functionality. An application can produce
a result even with missing effects. CPU comparison and x86 emulation
make these runs unsuitable for performance measurements.

On 16-color VGA, inspect both the dark playfield and the HUD in a disposable
guest. Compare the window to high-precision readback. Thresholding belongs
only in the temporary display copy, after the GPU comparison.

## Archived compatibility checks

Use local extracts of [HCT 9.1](https://archive.org/details/msdn-disc3-january-2000-x05-37153),
[HCT 9.6](https://archive.org/details/msdn-disc3-august-2000-x05-97897) and
[DirectX 7 SDK](https://archive.org/details/MicrosoftDirectX7SDK).
Keep test binaries, media, bitmaps and screenshots outside the repository.
The two HCT discs include i386 CONFORM.EXE and COVGL.EXE. First check
their imports against the actual DLLs. An unresolved import prevents launch.
Matching imports alone cannot certify API behavior.

~~~sh
python3 -B tools/win9x/lab/game_imports.py \
  "$HCT91/hct/Device/Video/i386/conform.exe" \
  "$HCT96/HCT/HCT/Device/Video/i386/conform.exe" \
  "$HCT96/HCT/HCT/Device/Video/i386/covgl.exe" \
  "$HCT91/hct/vidauto/ddraw/X86/ddtest.exe" \
  "$DX7/DXF/samples/multimedia/d3dim/bin/filter.exe" \
  "$DX7/DXF/samples/multimedia/d3dim/bin/lights.exe" > "$PRIVATE/abi.json"
~~~

Run each SDK sample in a fresh disposable 98 SE session. Keep FILTER.BMP
in the working directory with FILTER.EXE. Both panes should show the color
test pattern. A window with two white planes fails this check. The SDK
samples and the HCT DirectDraw utility are independent of the Glass9x
clients. Keep their results separate from formal conformance claims.

## References

The GL reference is the [OpenGL 1.1 specification](https://registry.khronos.org/OpenGL/specs/gl/glspec11.pdf).
For Direct3D 7 see the [MultiplyTransform method](https://library.thedatadungeon.com/directx7/devdoc/live/directx/imref_1smc.content.htm).
See the [DirectDraw surface capabilities](https://learn.microsoft.com/en-us/windows/win32/api/ddraw/ns-ddraw-ddscaps2)
and [DirectX 7 material color sources](https://library.thedatadungeon.com/directx7/devdoc/live/directx/imref_192c.content.htm).
Public clients compile against the standard Windows headers. Compare expected
interior pixels separately from the full CPU versus GPU surface comparison.
The [spotlight factor equations](https://learn.microsoft.com/en-us/windows/win32/direct3d9/attenuation-and-spotlight-factor)
provide the geometric reference for the cone test.

## Texture and adapter qualification

Exercise both APIs from ordinary Win32 binaries. A working startup screen
can hide any of these failures.

* A 2×2 red, green, blue, white texture can have wrong channel order,
  half-texel offsets, affine UVs, broken wrap seams or stale point state.
  Check the four-texel average, the repeat seam and a receding triangle
  against independent pixel expectations. Compare full color and Z planes
  on the device as well. Reversed winding must keep each reciprocal W.
* A clipped edge can lose its reciprocal W. A GL lightmap can overwrite
  its base layer or a large 2D HUD atlas can be rejected. Replay a real
  demo on a true-color desktop and inspect both the HUD and the walls.
* D3D can accept fog state without using specular alpha, blend fog before
  texturing, fog alpha or ignore a later disable. Check TL output and read
  the states back. Retrace waits can hang or return on the wrong edge.
* Do not identify the host comparator, a failed GPU, or an old firmware
  session as the target. Compare GL_RENDERER, DirectDraw identifiers and
  D3D descriptions to the independently verified firmware boot result.
  Keep the driver vendor, file name and device class separate.
* Old packets must not inherit previous weights or admit extension flags.
  Keep all sampler reads inside the selected tile, including both neighbors
  at negative coordinates and the last texel of a one-pixel-wide tile.

The archived DX7 SDK Filter sample uses texture format enumeration, a GDI
bitmap transfer and a blit into a managed surface. A blank white plane can
result from refusing RGB565, treating the padded row as 32-bit storage,
reversing scanlines, losing writes on ReleaseDC or dropping a managed blit.
Check red and green native words, busy/DC lifetime, a two-row GDI transfer,
and final filtered pixels in the public client.

For GL mipmaps, a matching base upload can mask a missing level or an
incorrect texture cache key. Supply a distinct 1×1 mip, force minification,
modify only that level and sample again. Check level width and both colors.
Treat an incomplete mip chain as incomplete rather than inventing levels.

For verifier replay, retain the clean passing guest logs. In separate
copies test a missing mip replacement, a mismatched hardware identity,
a failed process exit despite a pass marker, a reordered sampler test,
missing multiply, atlas or stage hint markers and one missing GPU
completion. Each modified
run must fail verification.

The SDK Lightmap sample can reject a device without ZERO/SRCCOLOR,
or show the wrong wall texture if the single-stage fallback rejects an
unused second coordinate set in a strided draw. The MFC Fog sample creates
a D16 attachment after device creation and reselects the same target.
Check the multiplication result over a nonwhite destination, and reject
attachment during a scene while allowing an idle attachment.

A 512 × 256 RGBA level occupies exactly 512 KiB. The 24 control words
can push the last texels across a 16 KiB mapping boundary. Read a distinct
color at the very last texel with nearest sampling. A 512 × 257 call must
fail on size before accessing its source and leave the previous image and
query dimensions intact. Run through OPENGL32 in a guest, compare full
surfaces and require the exact texel count in the AGX trace. Keep bulk
copies limited to their own tile size. Recheck page permissions, the guard
after the packet, and timeout and firmware halt handling in the submit lab.

In the SDK Lightmap fallback, the application creates a managed texture
with dwTextureStage set to 1, then draws it using stage 0. If creation
fails, the light sprite can appear as a white square. Keep the hint on
surface queries and through creation of a staging copy. Reject an invalid hint and an attempt to bind stage 1. Multiply by a second, solid
green texture bound at stage 0 and check the resulting pixel. This catches
both a lost texture and reuse of the previous surface.

Exclusive DirectDraw presentation can show a solid clear color even when
the GPU reference checks pass. A game can clear its drawing surface after
Flip, before the firmware display callback runs. Capture the 320 × 240
contents for each show request and independently at the display callback
on the offline host. Compare each delivered frame with the last complete
request. Check for replaced frames, mixed pixels, a retained image after
close or timeout, and presentation interleaved with readback or commands.
Require a nonuniform game frame to reach the callback. Recheck the ordinary
guest comparison runs and 1280 × 800 presentation path. Keep scanout storage
separate from the guest, uploaded textures and CPU reference.

## Extended graphics run

Use a private, disposable staged disk with an existing Glass9x startup
and a matched J516c comparison build. Do this separately for 95 OSR2,
98 SE and Me. Use a unique output and serial log for every boot.

~~~sh
make -C drivers/graphics extended
python3 -B tools/win9x/lab/graphics_disk.py "$SEED" "$NEW_DISK" \
  --system-lab --extended > "$PRIVATE/staged.json"
~~~

In the same guest session run the normal graphics clients in order.
Use the lab launcher or start each process in `C:\G9X` and wait for exit.
If launching manually, preserve separate evidence of each process exit.

~~~bat
G9XGFX.EXE
GLDEMO.EXE
DXDEMO.EXE
G9PIPE.EXE
GLTEST.EXE
DDTEST.EXE
DXTEST.EXE
GLGAME.EXE
DXGAME.EXE
QUALITY.EXE
G9EXT.EXE
~~~

The last process emits the three additional G9LAB start/exit pairs.
It runs `GLGAME /compat /nofile` (80 checks), `DXGAME /compat` (including
nonzero mip-level sampling), then `DDFSTEST` (cooperative levels, flip
and GDI, focus and D3D7 recovery). A skipped mip chain or skipped D3D7
recovery is a failure. The extra logic-op and write-mask paths can use
many small draws. The comparison firmware records at most 4096 draws.
The GPU-only game build retains the 512-draw limit. No throughput claim
can be inferred from the number of trace records.

~~~sh
python3 -B tools/win9x/lab/graphics.py --require-gl-compat \
  --j516c-agx compare "$SERIAL" > "$PRIVATE/graphics.json"
python3 -B tools/win9x/lab/endurance.py --mode session --require-gpu-power-off --gpu agx-compare \
  "$SERIAL" "$CONSOLE" > "$PRIVATE/power.json"
~~~

The power check requires the final firmware close and AGX shutdown markers.
For a host comparison substitute `--apple-gpu-log "$HOST_LOG"` for
`--j516c-agx compare` and keep the results separate from the hardware
receipts. Keep raw logs and disk images private. See also
[physical thermal qualification](endurance.md) and [game playback](timedemo.md).
