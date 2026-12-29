# G15C compute in the J516c Windows 9x lab

The opt-in renderer accepts bounded G9R1 commands from
the Glass9x DLLs. The firmware owns the physical M3 Max GPU. It supplies all
GPU addresses, the shader, the command stream and the result buffer. The
Windows process supplies validated vertices, texture data or rectangles. No guest pointer is mapped into
the GPU. A job must retire with the submitted tag and generation before
readback. A failed draw returns failure to the application. There is no
automatic CPU fallback.

The firmware dispatches a compute shader for textured triangles, 16-bit Z,
8-bit alpha comparison, blending, additive lighting, lightmaps, rectangle operations and 640 × 480 VGA plane conversion.
The desktop retains its CPU conversion as a recovery path. In comparison
mode it also provides the reference pixels. The application draw path fails
closed if submission or readback fails. Clears, upload, window presentation
and scanout still involve the CPU. The path serializes one job at a time.

## Build a private overlay

Use the [Glass engine build](../README.md) with an unmodified public Glass
checkout and the [native Mesa compiler](../../README.md) with matching
sources. The J516c lab uses Glass commit
`78315cf42627554afe978f2772367aa3c7eb40d3`, Mesa `ebfe71e46171` and
Mu `f868b59b1eaf0139c66b9bb896fa5cf1a0cae5de`. Use LLVM clang, llvm-lib,
llvm-ar, llvm-nm and lld-link. Keep outputs outside the repositories.

The comparison builds used Aurora Mesa `ebfe71e4617165995738b09719e2172923b02c74`
with Homebrew clang 23.1.6 on macOS. The source digest for `asahi_clc.c`
was `099af38d02f9884e33a8ae7c2a0c4408d9a74f51494b47ae459b1ffe2fab9d0f`.
See [the compiler step](../../README.md#g15c-target) for the expected
directory layout. The script accepts both `src/asahi` and `src/aurora`
layouts. The firmware builder still requires all four pinned payload
hashes. Other revisions and Linux hosts have not been qualified.

For a Homebrew LLVM installation, select its tools before building.

~~~sh
export PATH="$(brew --prefix llvm)/bin:$PATH"
export CLANG=clang LLVM_LIB=llvm-lib LLVM_AR=llvm-ar
~~~

From the Glass9x root, set `BASE` to the staged single-vCPU J516c overlay
containing the radio archive and CPU G9R1 implementation. Use a fresh
private output directory. The code and helper-page fingerprints in
`build.py` require explicit requalification if the compiler output changes.

~~~sh
AGX=drivers/graphics/agx
python3 -B "$AGX/verify_e2e.py" "$GLASS" "$PRIVATE/engine"
python3 -B drivers/graphics/compile_g15c.py "$MESA_NATIVE_TOOLS" "$PRIVATE/g15c"
python3 -B "$AGX/firmware/build.py" "$GLASS" "$PRIVATE/engine/arm64" \
  "$PRIVATE/g15c" "$PRIVATE/hardware"
python3 -B "$AGX/firmware/attach.py" "$BASE" "$PRIVATE/hardware/gpu.lib" \
  "$PRIVATE/compare" --compare
~~~

The resulting overlay replaces the CPU draw path. In comparison mode an
independent reference surface stays in CPU-only memory. Only GPU pixels
reach the caller. Omit `--compare` when attaching for GPU-only draws.
For an initialization and power-off check, pass `--probe` to both build
and attach. That profile keeps the CPU rasterizer for Windows.

For the supervised thermal profile, apply the
[workload guard](../../../../patches/win95/cooling/) after attachment.
Build the [paired Aura service](https://github.com/aurora-silicon/aura/blob/04149b730ff4ec393541b5bcbbbebb3ef9db1e79/docs/windows-csm-smc.md) at `04149b730ff4ec393541b5bcbbbebb3ef9db1e79`. Verify both power
and console logs after each session with `tools/win9x/lab/cooling.py`.

Build the selected overlay in a disposable Mu tree from the [pinned Mu export](../../../../patches/win9x/README.md) and the matching edition's radio firmware.
Use `Tools/mu-build j516c --with csm --without storage --with wireless`.
Check that all five ANS switches are off. Boot through Aura's J516c
temporary profile with a read-only source image, RAM disk and uploads off.
Do not flash the firmware or attach an installed system disk.

## Verify a hardware capture

Run [all nine clients](../../LAB.TXT) in order. Keep COM1 private. The checker emits recognized events, counts,
timings and a digest. Use one round for Windows 95 and two for the 98 SE
and Me restart images. Require the mode used during the build.

~~~sh
python3 -B tools/win9x/lab/graphics.py --j516c-agx compare --require-games --rounds 1 \
  "$SERIAL" > "$PRIVATE/graphics.json"
~~~

Each complete round has 96 ordered application submissions and retirements.
The separate desktop counter reports the first four frames and then every
128th frame. Its last value is a lower bound. Comparison mode requires
a full pixel match on every draw and compares every active depth plane.
An occluded draw must preserve existing color. The checker also accepts
historical ten-draw captures when the client requirement is omitted.

`--j516c-agx gpu-only` instead checks retirement and the Windows demos'
readback and presentation results. Elapsed ticks cover the submit call
through completion, including polling. They exclude guest work, the
initial upload, presentation and the CPU comparison. They are not FPS.

## Ownership and lifetime

The BSP verifies T6031 board 0x46, the firmware identity and revision,
the SGX and ASC device windows, the seven AppleDT carveouts and their
separation from ordinary RAM. The manual translation checks assume the
identity-mapped Aura lab profile. The driver reserves 1,600 MiB for
firmware-visible allocations and a 32 MiB cached tail for host job state
and the optional reference surface. The first 9 MiB contain depth,
texture, upload and front-buffer storage. The following 9 MiB hold the
reference surface and its planes. Cached job state uses the rest.
This is separate from Windows RAM. The GPU never maps the front buffer.

The 42-bit user UAT maps a command arena, executable USC code, kernel
arguments, a 528 KiB packet area, an 8 MiB color and depth result and a
helper page at the USC window base. The 578 mapped pages include the
helper alias. Mesa emits the loader and launch template offline. Only
dimensions and bounded runtime arguments change at submission.
There is no interrupt handler. The BSP services RTKit between submissions.
An in-place guest restart retains the session. On failure or terminal exit
the firmware requests power-off and retains all allocations until a full
reboot. A failed power-off does not release GPU-visible memory.

### Reuse across completed draws

The firmware can reuse the previous color, depth and bound texture planes
after a completed draw. The CPU still receives the result of every draw.
Clear, CPU writes, texture binding and backing-store changes invalidate
the corresponding plane. A transient rectangle copy must never alias
the bound texture. Use comparison mode to exercise transitions.
`[G9UPLOAD]` records cumulative target and texture upload bytes avoided for the
logged draw prefix. These counters measure upload traffic only. They
cannot establish rendering throughput or game frame rate.

### Readback after retirement

The ARM64 backend copies only spans that a completed draw could have
modified. Rectangles use their validated extent. Triangles use inclusive
edge tests at pixel centers so the copy also covers shared edges. Small
surfaces and uncertain bounds take the full-copy path. A depth test alone
does not dirty depth. Only a depth write copies depth back.

The comparison profile checks every active GPU word against the independent
rasterizer, runs the same span copy and checks the resulting CPU planes
before recording a match. It retains its full readback. Desktop palette
expansion always uses full readback. The optimized path changes no GPU
dispatch, resource ownership, shader, or synchronization rules.
