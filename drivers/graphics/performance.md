# G9XGPU Client Transport Performance (`drivers/graphics/g9xgpu.c`)

This document records the failure modes, invariants, client-side transport
optimizations, isolated PE32/E2E verification evidence, expected guest impact,
and limitations for `drivers/graphics/g9xgpu.c`.

## Original client cache work and invariants

The original client cache measurements below predate the optional
[bulk transfer path](#bulk-transfers-on-the-one-vcpu-desktop). The public
DLL exports and G9R1 draw layouts stay unchanged.

- **No draw combining or trace alteration**: every `g9_triangle`, `g9_triangle_ex`,
  `g9_triangle_fx`, and `g9_blit` submits its exact G9R1 draw/rect command, so
  `[G9AGX]` draw counts, sequence tags, flags, texel counts, and pixel/depth
  outputs remain one-for-one identical. Every `g9_present(NULL, 0, 0)` submits
  `G9_SHOW` so the firmware's 2-second VGA lease always renews.
- **No checksum-only equality, fake caps, or silent fallbacks**: texture bind
  elision compares exact `(width, height)` and every single 32-bit texel
  (`0 .. w * h - 1`) against a private shadow copy.

## Failure Modes Documented Before Implementation

Every way client-side transport caching, cursor tracking, buffer reuse, or
pre-validation could fail was enumerated prior to changing `g9xgpu.c` and
exercised directly against baseline `HEAD` in an isolated source-level E2E
oracle wired to the real `protocol.h`/`state.h`/`raster.h`/`render.h` state
machine:

1. **FM1 — Single-bit or checksum-colliding texture mutation**:
   In-place edits (e.g., `glTexSubImage2D`, D3D7 `g_tex_upload` buffer reuse,
   last-texel atlas edits at `512 * 256 - 1`, or XOR/sum-preserving pair edits)
   would be missed by pointer or checksum keys.
   *Mitigation*: Compare all `w * h` 32-bit words against a private copy
   (`tex_cache`). On a cache miss, snapshot the texels and send that exact
   snapshot. If memory is unavailable, send the source and invalidate the cache.
2. **FM2 — Dimension transposition with equal texel count**:
   `64 x 32` vs `32 x 64` share `2048` words but differ in `s->tw`/`s->th`.
   *Mitigation*: Require exact `tex_w == w && tex_h == h`.
3. **FM3 — Read-cursor out-of-bounds aliasing (`x == width`)**:
   After reading `(width - 1, 0)`, host `s->cursor == width == 0 * width + width`.
   *Mitigation*: Validate `!argb || !current() || x >= width || y >= height`
   before computing `pos = y * width + x` or inspecting `read_cursor`.
4. **FM4 — Read-cursor desynchronization across G9R1 commands**:
   In `render.h`, every write to `G9_BASE` resets `s->cursor = s->width * s->height`,
   and every `G9_DATA` read increments `s->cursor++`.
   *Mitigation*: Invalidate `read_cursor = ~0u` inside `submit()` (before every
   `G9_BASE` doorbell) and in `g9_begin()`/`g9_end()`. Only set `read_cursor`
   after `submit(G9_READ)` succeeds, and advance it immediately after `get(G9_DATA)`.
5. **FM5 — 4-bit VGA dithering leaking into `g9_read` or 32-bit DC `g9_present`**:
   The spatial threshold applies only to the temporary DIB sent to a 4-bit
   `OBJ_DC` / `DT_RASDISPLAY` screen DC; `g9_read` and 32-bit DCs require full
   precision.
   *Mitigation*: Track `present_state` in `{PRESENT_INVALID, PRESENT_RAW, PRESENT_DITHER4}`.
   `g9_read` and 32-bit `g9_present` only reuse `PRESENT_RAW`; `PRESENT_DITHER4`
   to `PRESENT_RAW` always re-reads full-precision pixels from `G9_DATA`.
6. **FM6 — `G9_OPEN` zero-alpha pixels vs `G9_CLEAR(0)` opaque-alpha pixels**:
   `G9_OPEN` zeroes `s->pixels` (`0x00000000u`), whereas `G9_CLEAR(0)` writes
   `0xff000000u`.
   *Mitigation*: Leave `color_uniform = 0` on `g9_begin()`; set `color_uniform = 1`
   with `clear_color = argb | 0xff000000u` only after `submit(G9_CLEAR)` succeeds.
7. **FM7 — Stale uniform depth tracking across `G9_ZWRITE` or invalid `z`**:
   Skipping `g9_depth_clear()` after a depth-writing draw corrupts Z-testing;
   skipping validation admits `NaN` or out-of-range `z`.
   *Mitigation*: Validate `!current() || !(z >= 0 && z <= 1)` first; initialize
   `depth_uniform = 1, clear_depth = 65535u` on `g9_begin()` (matching `render.h`);
   clear `depth_uniform = 0` before any `g9_triangle_fx` with `flags & G9_ZWRITE`.
8. **FM8 — Texture survival across `g9_blit` copies and invalid uploads**:
   `G9_COPY_RECT` writes `s->planes->upload` without modifying `s->planes->texture`,
   `s->tw`, or `s->th`. Oversized copy rects (`w > G9_TILE || h > G9_TILE`) or
   invalid textures (`512 x 257`) must fail without corrupting the bound texture.
   *Mitigation*: Pre-validate `src && (w > G9_TILE || h > G9_TILE)` before
   `upload()`; keep `tex_w`/`tex_h` across valid `g9_blit` calls; invalidate
   `tex_w`/`tex_h` before overwriting or uncached streaming in `g9_texture()`.
9. **FM9 — Host fault / `submit()` failure leaving stale client caches**:
   A rejected command (`G9_STATUS != 1`) could leave cached state out of sync.
   *Mitigation*: Call `invalidate_caches()` inside `submit()` whenever
   `get(G9_STATUS) != 1`. Keep `tex_bound` monotonic per session because
   `render.h` preserves `s->tw` across failed uploads/commands until `G9_CLOSE`.
10. **FM10 — Cross-thread access, unowned calls, and multi-session leakage**:
    Unowned or wrong-thread calls must return `0` with zero port I/O; `g9_end()`
    must release `present_buf` and `tex_cache` cleanly with zero leaks.
    *Mitigation*: Keep `current()` on every entry point; free both buffers and
    reset all state in `g9_end()`.
11. **FM11 — Non-Aurora / stock PC fail-closed gate**:
    `g9_renderer()`, `g9_timing()`, and `g9_begin()` must execute zero port I/O
    when `j516c_probe_host()` rejects the host and never cache failure.
    *Mitigation*: Only set `host_known = 1` after `recognized()` succeeds; keep
    full `j516c_probe_host()` in `g9_begin()`; always read live `G9_BASE`,
    `G9_ADAPTER`, and `G9_TIMING` ports.
12. **FM12 — `GlobalAlloc` OOM graceful degradation (including cache growth)**:
    If `GlobalAlloc` fails when growing `tex_cache` (e.g., `2 x 2` -> `64 x 64`),
    `g9_texture()` must still succeed via uncached streaming AND invalidate the
    old `2 x 2` cache entry (`tex_w = tex_h = 0`) so rebinding the old `2 x 2`
    texture later cannot falsely hit. If `GlobalAlloc` fails in `g9_present(hdc)`,
    it must return `0` cleanly and recover once memory is available.
    *Mitigation*: Invalidate `tex_w = tex_h = 0` unconditionally before streaming
    in `g9_texture()`; check `GlobalAlloc` before freeing old buffers.
13. **FM13 — Exclusive fullscreen `G9_SHOW` lease renewal**:
    Eliding consecutive `g9_present(NULL, 0, 0)` calls would expire the 2-second
    VGA lease in `G9Present`.
    *Mitigation*: Never elide `g9_present(NULL, 0, 0)`; always submit `G9_SHOW`.
14. **FM14 — `g9_triangle_fx` pre-validation vs `tex_bound`**:
    Rejecting `(flags & G9_TEX) && !tex_bound` or `!(flags & G9_TEX) && (flags & 224u)`
    before PIO writes must match `render.h` and still allow draws after a failed
    second `g9_texture()` when an earlier bind succeeded.
    *Mitigation*: Reset `tex_bound = 0` only on `g9_begin()`/`g9_end()`, set
    `tex_bound = 1` on successful `G9_BIND`.
15. **FM15 — Win9x demand-paged FIFO safety and `-nostdlib` i486 codegen**:
    On legacy firmware `get(G9_DATA)` completes into a register before storing to `present_buf[i]`,
    and loops must emit zero CRT libcalls and zero post-i486 instructions.
    *Mitigation*: Preserve `"memory"` barriers on `inl`/`outl`, keep read/store
    separation, and audit `objdump -p` / `objdump -d` on the compiled PE32 DLL.
16. **FM16 — Uniform-clear 4-bit VGA dithering exactness**:
    Uniform dark clears (`!(clear_color & 0x00808080u)`) presented to a 4-bit
    VGA screen DC must match the exact 4×4 Bayer threshold pattern; bright clears
    (`clear_color & 0x00808080u`) must preserve the full 32-bit word unchanged.
    *Mitigation*: Share `dither4_dark()` across uniform and in-place
    4-bit VGA paths and compare every output DIB pixel bit-for-bit against baseline.
17. **FM17 — Distinct caller pointers with identical texels & mid-buffer 1-bit edit**:
    Two distinct caller buffers with identical texels safely hit; flipping 1 LSB
    at the midpoint (`count / 2`) misses and uploads.
18. **FM18 — `g9_triangle_fx` non-Z path still validates `z in [0, 1]`**:
    Sending `0u` for unused `z` when `!(flags & (G9_ZTEST | G9_ZWRITE))` (matching
    `u`/`v` when `!(flags & G9_TEX)` and `raster.h`/`triangle.cl`'s `flags & 6u`
    guard) must still reject `z < 0`, `z > 1`, and `NaN` before any PIO write.

## Implemented Optimizations (`drivers/graphics/g9xgpu.c`)

1. **Exact-match bound texture shadow cache (`g9_texture`)**:
   - Lazily grows `tex_cache` (`GlobalAlloc`, up to `512 KiB`, freed in `g9_end()`).
   - Skips `G9_UPLOAD`, `w * h` PIO `outl` traps, `G9_BIND`, and the host
     `upload -> texture` copy when `(w, h)` and all `w * h` 32-bit texels match
     bit-for-bit.
   - Eliminates redundant texture floods in D3D7 (`drivers/graphics/d3d/g9xd3d.c:dev_SetTexture`
     calls `g9_texture()` on every `SetTexture(0, surf)` without caching) and in
     OpenGL after `glDrawPixels` (which clears `gpu_tex_valid` despite `G9_COPY_RECT`
     preserving the bound texture).
2. **Sequential read-cursor tracking & clean-buffer readback (`g9_read`)**:
   - Exploits `render.h`'s auto-incrementing `s->cursor` to omit the 4 `G9_READ`
     seek PIOs (`outl(x)`, `outl(y)`, `outl(G9_READ)`, `inl(G9_STATUS)`) on
     consecutive pixels across scanlines and full-width locks (`5 -> 1` PIO/pixel).
   - Serves `g9_read()` in `0` PIOs when `color_uniform == 1` or `present_state == PRESENT_RAW`.
3. **Persistent present buffer, clean-frame reuse & single-pass 4-bit VGA dithering (`g9_present`)**:
   - Reuses a per-session `present_buf` (`GlobalAlloc` once, `GlobalFree` in
     `g9_end()`), eliminating per-frame `GlobalAlloc`/`GlobalFree` VMM churn and
     75 (`320 x 240`) to 300 (`640 x 480`) Win9x demand-zero page faults per frame.
   - Reuses `present_buf` in `0` PIOs when unchanged since the prior matching
     `g9_present`, fills uniform-cleared frames in RAM in `0` PIOs, converts
     `PRESENT_RAW -> PRESENT_DITHER4` in-place without re-reading, and applies
     4-bit VGA Bayer thresholding in place after reading the raw pixels (skipping the helper
     call on bright pixels with `value & 0x00808080u`).
4. **Redundant full-surface clear elision (`g9_clear`, `g9_depth_clear`)**:
   - Tracks uniform opaque color clears and uniform 16-bit depth (initialized to
     `65535u` on `g9_begin()`, invalidated only by `G9_ZWRITE` draws or failures),
     skipping redundant `w * h` host fills and PIO doorbells.
5. **Pre-upload validation, immutable probe sharing & tighter i486 loops**:
   - Rejects `src && (w > G9_TILE || h > G9_TILE)` in `g9_blit()` and invalid
     texture/flag combinations in `g9_triangle_fx()` before PIO writes.
   - Shares the immutable `host_known` boot-probe cache between `g9_timing()` and
     `g9_renderer()` while still checking live `G9_BASE`/`G9_ADAPTER` and keeping
     full `j516c_probe_host()` in `g9_begin()`.
   - Uses a flat loop for contiguous `pitch == w` uploads, `(unsigned)(int)(...)`
     to avoid 64-bit `fistp QWORD` on i486 for bounded `[0, 65536]` depth/UV
     conversions, and skips computing unused `depth(v[i].z)` when `!(flags & 6u)`
     after validating `z in [0, 1]`.

## Build and PE32 ABI Verification

Built in a private `umask 077` temporary directory populated via `git archive HEAD`
with the modified `drivers/graphics/g9xgpu.c` overlaid:

- `make -C drivers/graphics all` succeeded with `-Wall -Wextra -Werror` across
  all 15 graphics targets (`G9XGPU.DLL`, `G9XGL.DLL`, `OPENGL32.DLL`, `G9XD3D.DLL`,
  `DDRAW.DLL`, `G9XGFX.EXE`, `G9PIPE.EXE`, `GLDEMO.EXE`, `GLTEST.EXE`,
  `DXDEMO.EXE`, `DDTEST.EXE`, `DXTEST.EXE`, `GLGAME.EXE`, `DXGAME.EXE`,
  `QUALITY.EXE`), including all `gl`, `d3d`, `ddraw`, and `compat` `verify`
  targets.
- `i686-w64-mingw32-objdump -p` / `-d` audit on `build/G9XGPU.DLL` (`18 KiB`):
  - Format: `pei-i386`, non-zero `BaseOfData` (`0x4000`), `MajorOSystemVersion 4`,
    `MinorOSystemVersion 0`, `MajorSubsystemVersion 4`, `MinorSubsystemVersion 0`,
    `Windows GUI`.
  - Exports: exact 13 symbols (`g9_begin` through `g9_triangle_fx`), identical
    ordinals to baseline `HEAD`.
  - Imports: exact same `ADVAPI32.dll`, `GDI32.dll`, and `KERNEL32.dll` symbol
    set as baseline `HEAD`; zero CRT/libgcc or post-Win95 imports.
  - ISA: zero non-i486 instructions (`cmov*`, `fcmov*`, `fcomi*`, `rdtsc`,
    `cpuid`, `cmpxchg8b`, `ud2`, `emms`, `sysenter`, `syscall`, `nopl`/`nopw`,
    MMX/SSE).

## Isolated Source-Level Transport E2E Evidence

Measured in a private `umask 077` scratch directory exporting baseline `HEAD`
via `git archive HEAD` and compiling both unmodified baseline `g9xgpu.c` and the
modified `g9xgpu.c` directly against the real `drivers/graphics/{protocol,state,raster,render}.h`
state machine (with each workload executed in a fresh process for uncontaminated
static state):

- **Failure-mode oracle (`FM1–FM18` + `G9PIPE` sequence)**: **PASS**.
  All 19 GPU draws, every API return value, every `g9_read()` pixel, every
  32-bit and 4-bit VGA `SetDIBitsToDevice` DIB buffer, and every `G9_SHOW`
  frontbuffer matched baseline `HEAD` bit-for-bit, with `0` leaked allocations
  (`live_allocs == 0`) and `0` PIOs on rejected non-Aurora / wrong-thread /
  oversized-copy calls (`667,438 -> 426,633` total PIOs).

| Workload (fresh process each) | GPU Draws (exact trace parity) | Total PIOs (Base -> Opt) | PIO Reduction | `G9_BIND`s (Base -> Opt) | `G9_READ` Seeks (Base -> Opt) | `GlobalAlloc` Calls / Bytes (Base -> Opt) | Host `probe_host` Calls (Base -> Opt) | Native Host Sim Median (Base -> Opt) |
| --- | ---: | ---: | ---: | ---: | ---: | --- | ---: | ---: |
| **D3D7 game loop** (`320x240`, 30f, 256²/128² `SetTexture` rebinds, `G9_SHOW`, 3 full `Lock` readbacks) | `270 == 270` | `10,989,829 -> 2,694,358` | **-75.48% (4.08×)** | `240 -> 60` (`-7.37M` host words) | `230,400 -> 3` | `0 / 0 B -> 1 / 256 KiB` | `7 -> 2` | `26.83 ms -> 17.48 ms` (**1.53×**) |
| **Windowed GL on 4-bit VGA** (`320x240`, 30f, HUD blit + tex resync, 2D HUD frames, `glReadPixels`, redundant flush/present) | `215 == 215` | `4,935,946 -> 2,589,377` | **-47.54% (1.91×)** | `60 -> 1` (`-967K` host words) | `230,436 -> 750` | `36 / 10.55 MiB -> 2 / 364 KiB` | `1 -> 1` | `20.18 ms -> 19.03 ms` (**1.06×**) |
| **DirectDraw Lock/Blit + windowed present** (`640x480`, 10f, adapter enum, 32-bit present + full `Lock` readbacks) | `25 == 25` | `18,473,263 -> 4,649,283` | **-74.83% (3.97×)** | `0 -> 0` | `3,072,010 -> 15` | `10 / 11.72 MiB -> 1 / 1.17 MiB` | `9 -> 2` | `35.87 ms -> 15.95 ms` (**2.25×**) |
| **Worst-case unique streaming** (`320x240`, 20f, unique clear/tex/draw/VGA4 present every frame) | `20 == 20` | `1,864,427 -> 1,864,424` | **0.00% (no regression)** | `20 -> 20` | `20 -> 20` | `20 / 5.86 MiB -> 2 / 364 KiB` | `1 -> 1` | `7.89 ms -> 8.15 ms` (`0.97×`, see notes) |

### Expected Guest & AGX Hardware Gains

- In the native ARM64 host simulation above, a PIO exit is a ~2 ns C call and
  `GlobalAlloc` is libc `malloc`, so the `1.06×–2.25×` native speedups are a
  **lower bound**.
- Under emulated x86 in AuroraCsm on Win95 OSR2 / Win98 SE / WinMe, every `inl`/
  `outl` exits x86 execution into ARM64 `CsmIoReadUnlocked`/`CsmIoWriteUnlocked`,
  and every per-frame `300 KiB–1.2 MiB` `GlobalAlloc`/`GlobalFree` triggers Win9x
  VMM page commits and 75–300 demand-zero page faults.
- Eliminating **47–75% of PIO exits** on D3D7 texture-rebind, windowed GL, and
  DirectDraw lock/readback loops—plus **90–94% of per-frame heap allocations**
  and single-pass 4-bit VGA dithering—should translate directly into lower x86
  emulation/PIO overhead per frame on real AGX game workloads (such as Tirtanium
  1.60 D3D7 loops, GLQuake windowed runs, and DirectDraw/D3D lock-readback paths).
- In the worst-case unique-streaming benchmark (zero redundant texture binds,
  zero redundant presents, zero `g9_read` locks), PIO count does not regress
  (`-3` PIOs from initial `g9_depth_clear(1.0f)`), `GlobalAlloc` churn drops by
  `90%` (`-18` full-frame VMM alloc/free cycles), and the extra in-RAM copy
  into `tex_cache` (~13 µs/frame in native sim) is negligible relative to
  16,384+ emulated x86 `outl` exits and a GPU compute dispatch.

## Limitations and Qualification Status

- **Qualification status**:
  - Cross-compilation (`i686-w64-mingw32-gcc`) & PE32/i486 ABI checks: **host-built, PASS**.
  - Source-level G9R1 transport E2E against `protocol.h`/`state.h`/`raster.h`/`render.h`: **host-emulated transport E2E, PASS** (`FM1–FM18` + 4 workloads, 100% bit-exact parity).
  - For the integrated guest runs, see the [J516c test record](../../docs/j516c-desktop.md).
    Client-side reductions are distinct from the [firmware upload counters](agx/firmware/README.md#reuse-across-completed-draws).
    Neither measures game frame rate.
- **Workload boundaries**:
  - Workloads that alternate between two *different* textures on every draw call
    still incur full `G9_UPLOAD + G9_BIND` because G9R1 has one bound texture
    slot (`s->planes->texture`).
  - Exclusive fullscreen games that submit unique draws with zero `Lock()`
    readbacks and unique textures on every `SetTexture()` see gains mainly from
    redundant clear elision, pre-upload validation, and tighter i486 packet
    emission; their remaining bottleneck is per-draw AGX dispatch and protocol
    PIO volume.
  - Peak client memory overhead per active `g9_begin()` session is bounded to
    at most `width * height * 4` bytes (only if windowed `g9_present(hdc)` is
    called; `300 KiB` at `320x240`, `1.2 MiB` at `640x480`) plus up to
    `w * h * 4` bytes (only if `g9_texture()` is called; max `512 KiB`), all
    released on `g9_end()`.

## Bulk transfers on the one-vCPU desktop

After a successful OPEN, the client sends the empty command
`G9_QUERY_STREAM` (13). Only a `G9_STREAM_V1` response authorizes
`rep insl` and `rep outsl`. Firmware created without the CPU overlay
rejects the command and the client continues with scalar I/O. A fresh
OPEN always negotiates again. The packet format and number of words
on the wire stay the same. Only the interpreter batches transfers.

The desktop builder and the host lab pass the matching AuroraCsmCpu.c
to `overlay.py --stream-cpu`. G9R1 remains a port interface. Windows
supplies no host address, and the implementation has no access to a
different device's FIFO. The diagnostic DLL emits `[G9STREAM] enabled`
on its first successful window presentation when the capability was
negotiated. The shipping DLL emits no trace.

Failure cases and checks follow.

- Old firmware can consume a FIFO word before a guest page fault. Require the
  stream capability after OPEN and keep scalar I/O on unknown implementations.
  INS must restore the failed word, OUTS must read successfully before sending.
- A string can cross a page, segment, packet, image or CPU scheduling boundary.
  Only copy complete dwords within a warm, permitted RAM page and the current
  payload. Fall back to the CPU for cold pages, code writes, non-RAM, reverse
  direction, unaligned buffers, unexpected modes and packet tails.
- A blit can have row padding. The bound texture, the upload scratch plane and
  the DIB must remain independent. Never stream padding or quantize live color.
- Compare the same sealed guest on the legacy and updated hosts. Exercise
  windowed presents, strided blits, readbacks, depth, texture changes and
  texture reuse on 95, 98 SE and Me. Compare AGX output in verification mode
  and measure successive windowed DIB completions in GPU-only mode separately.
