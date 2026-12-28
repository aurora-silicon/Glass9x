# Glass9x graphics for AuroraCsm

The guest libraries translate selected Win32 graphics calls into the
same bounded G9R1 commands. [OpenGL and WGL](gl/) handle immediate-mode and
indexed geometry, lighting, fog, clipping, bitmaps and readback. [DirectDraw 7](ddraw/) provides
surfaces, clipping, fill, copy, Lock and a bridge to [Direct3D 7](d3d/)
for pretransformed vertices and selected XYZ formats. [OPENGL32](compat/) supports standard Win32
imports. The public API clients work without linking a private Glass9x API.

The optional [G15C overlay](agx/firmware/) uses the J516c GPU for coverage,
color interpolation, point and bilinear texture sampling, perspective
correction with 10-bit relative reciprocal W, vertex fog, 16-bit depth
testing and writes, alpha testing before depth writes, source-alpha blending,
additive lighting, multiplicative and inverse-source-color lightmaps,
rectangle fills, image copies and
planar VGA conversion. The default overlay uses the ARM64 CPU. Both expose
one active surface, with 640 × 480 contexts and a separate temporary
1280 × 800 × 32 presentation probe. Presentation still uses firmware or GDI.
Explorer remains at 640 × 480 in mode 12. The display driver, resolution
and general GDI drawing operations remain unchanged.

These are partial implementations. There is no registered OpenGL ICD or
DirectDraw HAL. The DirectDraw 1, 2 and 7 interfaces share surface data.
The software vertex stage supports directional, point and spot lights with
ambient, diffuse and emissive material colors. Direct3D 7 supports vertex
and range fog. Both GL and D3D can select a single supplied mip level per
triangle. DirectDraw exposes linked texture levels for D3D, which supports
a maximum mip level and LOD bias. Hardware transform and lighting, table
fog and trilinear sampling remain unavailable. See the [D3D details](d3d/)
and [fullscreen and mipmap checks](../../tools/win9x/lab/game-paths.md).
The sampler accepts 131,072 texels per image. Long GL atlases may use
up to 1,024 texels on one axis within that bound. D3D retains a 256 × 256
limit and accepts RGB565, XRGB and ARGB.
Using the system directory on a
disposable image exercises DLL resolution and can break other applications
on that image. Windowed presentation dithers dark colors on a four-bit
desktop. The GPU and application readback keep the original XRGB values.

For an exclusive DirectDraw flip, G9_SHOW copies the completed pixels
to a CPU-only front buffer. The next display tick presents that image
even if the application has cleared or drawn into the next render target.
Two shows before a tick leave the most recent completed image pending.
The VGA lease still ends on close or after two seconds without a show.
Windowed rendering uses the HDC path.

The shared DLL checks J516c identity and the G9R1 signature before opening a
surface. It submits bounded packets over 32-bit I/O ports 0x50a0, 0x50a4
and 0x50a8. Two read-only ports report the adapter (0x50ac) and CSM scanout
phase (0x50b0). The firmware reports Apple M3 Max only after the
T6031 and board 0x46 checks and successful GPU startup. GL_RENDERER and
both DirectX APIs share this identity. GL_VENDOR identifies Glass9x.
The host comparator reports Glass9x reference. PCI IDs remain unchanged.
The protocol
accepts no guest addresses or shader binaries. A Win32 mutex serializes the
single surface, and calls belong to its creating thread. The firmware validates
each packet independently. Use only with the single-vCPU test configuration.

The desktop builder installs [restartable string I/O](performance.md#bulk-transfers-on-the-one-vcpu-desktop)
for window readback and uploads. The stand-alone overlay below retains scalar
transfers unless given `--stream-cpu "$CSM/AuroraCsmCpu.c"` from the same
source tree. The client renegotiates on every new surface.

## Build and run the lab

Use a private, disposable guest with the [staged radio and power
overlay](../../patches/win95/radio/). The volatile CSM base and Windows
media must already be available locally. Keep internal storage disabled.
Build the staged CSM copy through the same Mu profile, replacing its
AuroraCsm source files with the output of the following command.

~~~sh
python3 -B drivers/graphics/overlay.py "$STAGED_CSM" "$PRIVATE/graphics-csm"
make win9x-graphics-package
make win9x-lab
python3 -B tools/win9x/check_media.py --graphics "$SETUP_SOURCE"
~~~

The media check requires pefile and 7-Zip. It resolves the guest package
and all fourteen graphics binaries against the target Setup files and the
five lab DLLs. Use [the archive instructions](LAB.TXT) for manual app-local
staging. To create a fresh image from a previously staged guest, run

~~~sh
python3 -B tools/win9x/lab/graphics_disk.py "$SEED" "$PRIVATE/test.hdd" \
  --system-lab > "$PRIVATE/staging.json"
~~~

Omit `--system-lab` to keep all files in `G9X`. The option places only
the DLLs in the copy's Windows system directory and removes shadows in
the application directory. Check the manifest and boot the new image
as a temporary RAM disk. Never install these DLLs system-wide on a real
installation. Run G9XGFX, GLDEMO, DXDEMO, G9PIPE, GLTEST, DDTEST, DXTEST,
GLGAME, DXGAME and QUALITY in order on each boot. Preserve the manifest to distinguish system
directory tests from app-local tests. A serial log alone cannot do this.

[GLGAME and DXGAME](../../tools/win9x/lab/game-paths.md) use public Win32
imports. Their exit codes, ordered checkpoints, expected render target
sizes and per-draw GPU records catch different failures. On older firmware
the alpha state will be rejected. Pair the guest DLLs with an overlay from
the same tree. Use the older `--require-clients` option for archived traces
without these two applications.

Save only the verification JSON for sharing. The raw serial stream is private.

~~~sh
python3 -B tools/win9x/lab/graphics.py --require-lightmap --j516c-agx compare \
  "$PRIVATE/serial" > graphics.json
python3 -B tools/win9x/lab/graphics.py --require-lightmap --j516c-agx compare \
  --rounds 2 "$PRIVATE/reboot-serial" > graphics-reboot.json
python3 -B tools/win9x/lab/restart_power.py "$PRIVATE/reboot-serial" > restart.json
~~~

The two-round checks expect complete graphics sequences before and after
a guest-only restart. The power check also requires the [persistent-disk
lab](../../tools/win9x/lab/), full SMC samples, matching Windows power
data and protected-mode IDE on both boots. This is persistence across a
guest restart within one RAM-backed firmware session. A physical power
cycle discards the temporary disk.

## Apple GPU comparison on macOS

This optional backend runs the same guest commands on the development
Mac's GPU. It builds the [triangle kernel](host/triangle.cl) with Apple
OpenCL. For every draw, it runs the firmware reference rasterizer into
a separate buffer, dispatches the kernel, requires a completed GPU event
and compares the entire surface before returning GPU pixels to Windows.
Missing GPU support or any difference fails the draw. No CPU fallback is
permitted in this build. The uploaded surface and readback on every draw
make this a correctness test, unsuitable for benchmarking.

Use the private host lab tree containing e2e_host_main.c and the synthetic
wire and input fixtures. Boot a fresh copy of the prepared disk for each run.

~~~sh
bash drivers/graphics/host/build.sh "$STAGED_HOST_CSM" "$PRIVATE/gpu-host"
"$PRIVATE/gpu-host" --mode bios --boot-order hdd --hdd "$DISPOSABLE_COPY" \
  --iso "$LOCAL_ISO" --pcnet --wire --ram 768 --cpus 1 --no-jit \
  --serial "$PRIVATE/serial" --max-secs 325 >"$PRIVATE/host.log" 2>&1
python3 -B tools/win9x/lab/graphics.py "$PRIVATE/serial" \
  --apple-gpu-log "$PRIVATE/host.log" > apple-gpu.json
~~~

## G15C target

The [freestanding AGX core](agx/) references the public Glass implementation.
The separate compiler step takes a trusted, prebuilt Aurora Mesa native-tools
directory with bin/mesa_clc, a Meson build directory named build and the
matching source tree named src. It reuses that build's Ninja compiler and
linker invocations. It builds an isolated compiler for one kernel and one
target, leaving the Mesa checkout and its normal shader list unchanged.

~~~sh
python3 -B drivers/graphics/compile_g15c.py "$MESA_NATIVE_TOOLS" "$PRIVATE/g15c"
~~~

The macOS tool emits SPIR-V, Mesa shader metadata, G15C CODE, a USC helper
page, a loader, a compute launch template and a JSON receipt. It uses Mesa's chip-specific helper tables and CODE block builder.
The fixed 8 × 8 workgroup kernel takes two 64-bit GPU addresses and two
32-bit dimensions. The host must supply the addresses. Bounded fixed-point
interpolation avoids a general 64-bit divide. The packer
rejects a kernel requiring thread-private scratch.

The compiler and macOS OpenCL checks run independently of the firmware.
To test hardware execution, build the [J516c overlay](agx/firmware/) and
verify the Windows application log with `graphics.py --j516c-agx compare`.
