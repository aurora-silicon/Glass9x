# Glass9x Direct3D 7 Game-Path Probe (`DXGAME.EXE`)

Standard Win32 i486 DirectDraw 7 / Direct3D 7 end-to-end verification probe
for Windows 95, Windows 98 SE, and Windows Me (`tools/win9x/lab/dxgame.c`).
Imports only standard `-lddraw -ldxguid` and Win32 system libraries with zero
CRT and zero private Glass9x headers or entry points, following the structure
and known hardware/runtime capabilities of `tools/win9x/lab/dxclient.c`.

---

## Practical Failure Modes Analyzed Before Implementation

Per repository testing policy (`AGENTS.md`), every practical failure mode across
the Win9x PE32/i486 client, legacy DirectDraw bootstrap, D3D7 device
enumeration, unlit `XYZ + DIFFUSE` transform pipeline, viewport/frustum
clipping, depth/indexed rasterization, real game frame transitions, and error
recovery is listed below before writing code.

### A. Win9x PE32, i486 ISA, No-CRT & Standard-Imports Failure Modes

1. **FM-A1: Zero PE32 `BaseOfData` rejected by Win9x loader**
   - *Failure*: Freestanding executables without an initialized writable `.data`
     section emit `BaseOfData == 0`, which Windows 95/98/Me refuses to launch.
   - *Probe mitigation*: Maintain a live `static volatile DWORD g_data_anchor`
     mutated at `WinMainCRTStartup` entry and verify non-zero `BaseOfData` via
     `objdump -p`.

2. **FM-A2: Accidental CRT, `libgcc`, or post-Win95 imports / non-i486 opcodes**
   - *Failure*: Struct zero-initialization (`= {0}`), large stack frames
     (`> 4 KiB`), `float`-to-unsigned casts (`__fixunssfsi`), 64-bit divisions
     (`__udivdi3`), or post-i486 codegen (`cmov*`, `fcomi*`, `nopl`, MMX/SSE)
     introduce unresolved CRT/libgcc dependencies or `#UD` faults on i486 Win9x.
   - *Probe mitigation*: Use explicit volatile byte helpers (`zero_bytes`,
     `copy_bytes`), small stack frames, signed-integer float conversions only,
     `-march=i486 -mtune=i486 -mno-sse -mno-mmx -ffreestanding -fno-builtin -nostdlib`,
     and static `objdump -p` / `objdump -d` verification on the crossbuilt PE32.

3. **FM-A3: Private Glass9x API leakage or blocking UI**
   - *Failure*: Including `g9xgpu.h`/`g9xd3d.h` or linking private libraries
     bypasses the public `DDRAW.DLL` path; modal error popups hang unattended
     lab boots; unguarded `outb 0x3f8` faults on non-Win9x hosts.
   - *Probe mitigation*: Include only `<windows.h>` and `<d3d.h>`, link only
     `-lddraw -ldxguid` + Win32 system DLLs, call
     `SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX)`,
     never call `MessageBoxA`, and gate COM1 (`0x3F8`) output on Win9x
     (`GetVersionExA` reporting `VER_PLATFORM_WIN32_WINDOWS` major `4`).

### B. Legacy `DirectDrawCreate` -> `QueryInterface(IID_IDirectDraw7)` Bootstrap

4. **FM-B1: Legacy `DirectDrawCreate` unimplemented or returning `DDERR_UNSUPPORTED`**
   - *Failure*: Real Win9x DirectX 7 games frequently bootstrap via
     `DirectDrawCreate(NULL, &dd1, NULL)` followed by
     `IDirectDraw::QueryInterface(IID_IDirectDraw7)` instead of
     `DirectDrawCreateEx`. Returning `DDERR_UNSUPPORTED` breaks startup before
     a single frame is drawn.
   - *Check*: Assert `DirectDrawCreate(NULL, &dd1, NULL)` succeeds with non-NULL
     `dd1`, and `QueryInterface(IID_IDirectDraw7)` returns a valid `IDirectDraw7 *`.

5. **FM-B2: Premature teardown when releasing legacy `IDirectDraw` before using `IDirectDraw7`**
   - *Failure*: If `QueryInterface(IID_IDirectDraw7)` omits `AddRef` or
     `IDirectDraw::Release` destroys the shared object while `IDirectDraw7` is
     still held, all subsequent DirectDraw/D3D7 calls use-after-free or return
     `DDERR_INVALIDOBJECT`.
   - *Check*: `AddRef`/`Release` round-trip `dd1`, QI `IID_IDirectDraw7`,
     immediately `IDirectDraw_Release(dd1)`, and execute the entire suite on the
     surviving `IDirectDraw7`.

6. **FM-B3: Missing `DirectDrawCreate` / `IDirectDraw` argument and error validation**
   - *Failure*: Accepting non-NULL `pUnkOuter`, NULL output pointer, bogus
     adapter GUID, or unknown `QueryInterface` IID without zeroing `*ppvObject`,
     or allowing `CreateSurface` before `SetCooperativeLevel`.
   - *Check*: Assert failure and cleared out-pointers for non-NULL `pUnkOuter`,
     NULL `lplpDD`, bogus GUID, unknown QI IID on `dd1`, and pre-coop
     `CreateSurface` on the bootstrapped `IDirectDraw7`.

### C. `IDirect3D7` Device Enumeration & Creation

7. **FM-C1: Missing or malformed HAL entry in `IDirect3D7::EnumDevices`**
   - *Failure*: Zero enumerated devices, NULL/empty name or description strings,
     missing `IID_IDirect3DHALDevice`, missing `D3DDEVCAPS_DRAWPRIMTLVERTEX` /
     `DDBD_32` / `D3DPRASTERCAPS_ZTEST` / `D3DPCMPCAPS_LESS | LESSEQUAL`, or
     ignoring `D3DENUMRET_CANCEL`.
   - *Check*: Enumerate all devices verifying strings and HAL caps, verify a
     second `EnumDevices` stops after 1 callback on `D3DENUMRET_CANCEL`, and
     verify `EnumDevices(NULL, NULL)` fails.

8. **FM-C2: `CreateDevice` accepting invalid CLSIDs or non-3D surfaces**
   - *Failure*: Succeeding on a bogus CLSID or a plain offscreen surface lacking
     `DDSCAPS_3DDEVICE`, or leaking device/GPU state after a failed `CreateDevice`.
   - *Check*: Verify rejected `CreateDevice` calls fail with NULL out-pointer,
     then verify real `IID_IDirect3DHALDevice` creation, `GetCaps`,
     `GetRenderTarget`, `GetDirect3D`, and default `GetViewport`.

### D. Matrix Transforms (`WORLD`/`VIEW`/`PROJECTION`), `MultiplyTransform` Order & `LIGHTING`

9. **FM-D1: Uninitialized (all-zero) default transform matrices**
   - *Failure*: Fresh D3D7 devices must initialize `WORLD`, `VIEW`, and
     `PROJECTION` to the 4x4 identity matrix; zero matrices collapse all `XYZ`
     vertices to `(0, 0, 0, 0)`.
   - *Check*: Immediately after `CreateDevice`, assert `GetTransform` for
     `WORLD`, `VIEW`, and `PROJECTION` equals `I_4`.

10. **FM-D2: `SetTransform`/`GetTransform` slot aliasing, truncation, or transposition**
    - *Failure*: Writing `WORLD` into `VIEW`, dropping translation row 4
      (`_41.._43`), or transposing rows/columns during storage or readback.
    - *Check*: Write three distinct asymmetric matrices to `WORLD`, `VIEW`, and
      `PROJECTION` and verify all 16 float elements of each via `GetTransform`.

11. **FM-D3: Inverted `MultiplyTransform` order (`State * M` instead of D3D7 `M * State`) or stale cached `WVP`**
    - *Failure*: Direct3D 7 specifies `New = pMatrix * Current` (pre-multiply
      for row-vector hierarchies `v * (M_local * M_parent)`). Computing
      `Current * pMatrix` places scaled/rotated objects in the wrong screen
      location; updating stored matrices without invalidating a cached composite
      `W * V * P` passes `GetTransform` while rendering at the old location.
    - *Check*: Test non-commuting pairs in both orders (`S * T` vs `T * S` on
      `WORLD`, `Rz(+90°) * T` on `VIEW`, `S * T` on `PROJECTION`), asserting
      BOTH exact `GetTransform` elements AND disjoint rendered pixel positions
      via `Lock` readback.

12. **FM-D4: Wrong `W * V * P` composition order, column-vector multiply, or missing perspective divide**
    - *Failure*: Multiplying `P * V * W`, multiplying `M * v` instead of
      `v * M`, omitting `VIEW` or `PROJECTION`, or failing to divide `(x, y, z)`
      by `w_c` (breaking perspective foreshortening and depth ordering).
    - *Check*: Render identical local quads through non-trivial `WORLD`,
      camera `VIEW = T(0, 0, +2)`, and left-handed perspective `PROJECTION`
      (`z_n = 1.0, z_f = 5.0, Q = 1.25`), verifying exact projected screen
      bounds, 2x foreshortening between `z_view = 2` and `z_view = 4`, and
      exact perspective depth occlusion (`z_ndc = 0.25 < 0.625 < 0.9375`).

13. **FM-D5: `D3DRENDERSTATE_LIGHTING` mishandling on unlit `XYZ | DIFFUSE`**
    - *Failure*: Rejecting `SetRenderState(LIGHTING, FALSE)`, corrupting diffuse
      colors when `LIGHTING == FALSE`, or silently accepting `LIGHTING == TRUE`
      and still rendering unlit diffuse colors without lighting.
    - *Check*: Explicitly set `D3DRENDERSTATE_LIGHTING = FALSE` and verify
      `GetRenderState` reads `0` and diffuse colors render accurately. Also
      probe `SetRenderState(LIGHTING, TRUE)` to verify it either fails cleanly
      without mutating state, fails at `XYZ | DIFFUSE` draw time, or actually
      applies zero-light lighting (never silently drawing unlit diffuse color),
      then restore `LIGHTING = FALSE`.

### E. Viewport & Homogeneous Frustum Clipping

14. **FM-E1: Sub-viewport ignored, Y-axis unflipped, or pixels bleeding outside viewport**
    - *Failure*: `SetViewport` stores fields without applying `(dwX, dwY,
      dwWidth, dwHeight)` to transformed `XYZ` vertices, fails to flip `+Y_ndc`
      to screen top (`dwY`), swaps width/height on a non-square render target
      (`96 x 64`), or skips X/Y frustum clipping so triangles bleed into outer
      margins (critical on `G9XGPU`, which clips rasterization only to full
      surface bounds).
    - *Check*: On a `96 x 64` render target, set sub-viewport
      `{24, 16, 48, 32, 0.25f, 0.75f}`, render oversized `XYZ | DIFFUSE` quads
      spanning NDC `[-2, +2] x [-2, +2]`, and verify interior coverage plus
      untouched background on all four margins (left, right, top, bottom).

15. **FM-E2: Viewport `dvMinZ` / `dvMaxZ` ignored in Z-buffer writes**
    - *Failure*: Writing raw `z_ndc` to the depth buffer instead of
      `dvMinZ + z_ndc * (dvMaxZ - dvMinZ)`.
    - *Check*: Under `dvMinZ = 0.25f, dvMaxZ = 0.75f`, draw `z_ndc = 0.0f`
      (must write `sz = 0.25f`) and `z_ndc = 0.75f` (must write `sz = 0.625f`),
      restore full viewport `{0, 0, 96, 64, 0, 1}` without clearing Z, and
      bracket both depths with `XYZRHW` probe quads (`0.125` beats `0.25`,
      `0.375` loses to `0.25`; `0.50` beats `0.625`, `0.6875` loses to `0.625`).

16. **FM-E3: Invalid viewport accepted or corrupting active viewport**
    - *Failure*: Accepting NULL pointer, zero dimensions, out-of-bounds rects,
      `dvMinZ > dvMaxZ`, out-of-`[0, 1]` Z range, or NaN, or partially mutating
      stored viewport state before failing.
    - *Check*: Reject all invalid viewport configurations and confirm
      `GetViewport` remains unchanged.

17. **FM-E4: Missing/broken near-plane (`w_c <= 0`, `z_c < 0`) and far-plane (`z_c > w_c`) clipping**
    - *Failure*: Dividing by negative `w_c` draws inverted phantom geometry;
      trivially discarding partially behind-near triangles punches holes in
      nearby 3D walls/floors; dropping the second triangle of a 4-vertex clipped
      quad leaves half the wall missing; missing far-plane clipping fails
      `G9XGPU`'s `z <= 1` check or draws geometry beyond `z_f`.
    - *Check*:
      - Under `D3DCULL_NONE`, verify trivial rejection of triangles completely
        behind camera (`w_c < 0`), before near plane (`z_c < 0`), beyond far
        plane (`z_c > w_c`), and outside left/right frustum leaves all `96 x 64`
        pixels untouched.
      - Under `D3DCULL_CCW`, verify exact clipped pixel coverage and boundaries
        for: (a) 1 vertex behind camera (`w_c = -1`) + 2 inside (`z = 3`,
        clipped 4-vertex quad), (b) 2 vertices behind camera + 1 inside
        (clipped triangle), and (c) far-plane straddle (`z = 2` to `z = 8`
        across `z_f = 5`).

### F. Depth, Culling, Shading, `DrawIndexedPrimitive`, `XYZRHW` & Game State Transitions

18. **FM-F1: Depth comparison & `ZWRITEENABLE` regressions**
    - *Failure*: Confusing `D3DCMP_LESS` with `D3DCMP_LESSEQUAL` on coplanar
      decals, or writing depth when `ZWRITEENABLE == FALSE` during a translucent
      3D pass (wrongly occluding subsequent geometry between the translucent
      surface and the opaque background).
    - *Check*: Verify `LESS` rejects equal Z, `LESSEQUAL` accepts equal Z, and a
      translucent 3D pass (`ALPHABLENDENABLE=TRUE, ZWRITEENABLE=FALSE`) blends
      over deeper opaque geometry, is occluded by nearer opaque geometry, and
      does NOT block a subsequent opaque draw at intermediate depth.

19. **FM-F2: `DrawIndexedPrimitive` indexing, strip flip, fan assembly, and culling/shading bugs**
    - *Failure*: Ignoring the index array, omitting odd-triangle winding
      reversal on `D3DPT_TRIANGLESTRIP`, dropping fan wedges on
      `D3DPT_TRIANGLEFAN`, inverting `D3DCULL_CCW`/`D3DCULL_CW` after NDC Y-flip,
      or flattening/breaking `D3DSHADE_FLAT` vs `D3DSHADE_GOURAUD`.
    - *Check*: Verify scrambled-index `TRIANGLELIST`, 4-index `TRIANGLESTRIP`
      under `D3DCULL_CCW` (probing both even and odd triangles), 4-index
      `TRIANGLEFAN` (probing both wedges), `D3DCULL_CCW` vs `D3DCULL_CW` vs
      `D3DCULL_NONE`, and `D3DSHADE_FLAT` vs `D3DSHADE_GOURAUD` on `XYZ | DIFFUSE`.

20. **FM-F3: State leakage across real multi-pass game frames (`XYZ` <-> `XYZRHW`)**
    - *Failure*: Applying `W/V/P` matrices to `XYZRHW` HUD overlays, leaking a
      bound HUD texture into the next frame's untextured `XYZ | DIFFUSE` pass,
      forgetting to clear the Z-buffer between frames (blocking Frame 2's
      farther geometry), or `Lock` returning stale Frame 1 pixels after Frame 2
      `EndScene`.
    - *Check*: Run a 2-frame loop: Frame 1 renders an opaque 3D world
      (`XYZ | DIFFUSE`, Z ON) followed by a textured 2D HUD overlay
      (`XYZRHW | DIFFUSE | TEX1`, Z OFF) overlapping the 3D world and verifies
      both layers via `Lock`; Frame 2 clears target + Z, unbinds texture,
      switches back to `XYZ | DIFFUSE`, draws a farther 3D quad (`z_view = 4`
      vs Frame 1's `z_view = 2`), and verifies fresh untextured pixels via `Lock`.

21. **FM-F4: Unclean error paths, partial mid-batch draws, and teardown leaks**
    - *Failure*: Mid-batch out-of-bounds index drawing earlier triangles before
      failing; rejected `Clear`/`SetTransform`/`Draw*`/`Lock` calls corrupting
      active device state; releasing the D3D7 device failing to release
      `G9XGPU`'s single-context ownership so a second session fails to initialize.
    - *Check*: Verify out-of-scene, nested-scene, invalid-clear, invalid-matrix,
      invalid-stage, invalid-lock, invalid-FVF, and mid-batch out-of-bounds
      indexed draws all fail cleanly with zero pixel corruption and allow a
      subsequent valid draw in the same scene; then tear down all COM objects
      and complete a fresh `DirectDrawCreateEx` -> `IDirect3D7` ->
      `IDirect3DDevice7` render-and-readback cycle.

---

## Independent Phases & Sanitized COM1 Diagnostics

On Windows 9x (`VER_PLATFORM_WIN32_WINDOWS` major `4`), `DXGAME.EXE` emits
fixed `[DXGAME]` ASCII diagnostics to COM1 (`0x3F8`), never printing paths,
pointers, or machine identifiers. Each phase runs independently where possible
(even if an earlier phase fails) and no failure is masked:

| Phase | Pass marker | Failure marker pattern |
| --- | --- | --- |
| 1 | `[DXGAME] bootstrap pass` | `[DXGAME] bootstrap fail ...` |
| 2 | `[DXGAME] enum_dev pass` | `[DXGAME] enum_dev fail ...` |
| 3 | `[DXGAME] xyzrhw pass` | `[DXGAME] xyzrhw fail ...` |
| 4 | `[DXGAME] xform_state pass` | `[DXGAME] xform_state fail ...` |
| 5 | `[DXGAME] wvp_persp pass` | `[DXGAME] wvp_persp fail ...` |
| 6 | `[DXGAME] viewport pass` | `[DXGAME] viewport fail ...` |
| 7 | `[DXGAME] clipping pass` | `[DXGAME] clipping fail ...` |
| 8 | `[DXGAME] indexed_prim pass` | `[DXGAME] indexed_prim fail ...` |
| 9 | `[DXGAME] game_loop pass` | `[DXGAME] game_loop fail ...` |
| 10 | `[DXGAME] error_paths pass` | `[DXGAME] error_paths fail ...` |
| 11 | `[DXGAME] lifecycle pass` | `[DXGAME] lifecycle fail ...` |
| Final | `[DXGAME] PASS` (exit `0`) | `[DXGAME] FAIL` (exit `1`) |

The [game API checks](game-paths.md) add required probes to these phases.
Expect `handoff pass` and `legacy pass` before bootstrap, `d16 pass`
before `enum_dev pass`, then `point pass`, `spot pass` and `material pass`
before `xyzrhw pass`. A failed probe counts as a failure. Successful
probes leave the number of main phases at 11.

Every run also emits `[DXGAME] start` at entry and
`[DXGAME] summary pass=<P> fail=<F>` before the final `[DXGAME] PASS` or
`[DXGAME] FAIL` line.

---

## Crossbuild Command & Static Verification

Standard Glass9x graphics Makefile-compatible crossbuild command (using normal
`-lddraw -ldxguid` imports, matching `build/DXTEST.EXE`):

```sh
i686-w64-mingw32-gcc \
  -Os -march=i486 -mtune=i486 -mno-sse -mno-mmx \
  -ffreestanding -fno-builtin -fno-ident -fno-stack-protector \
  -fno-asynchronous-unwind-tables -fno-unwind-tables \
  -fno-tree-loop-distribute-patterns \
  -Wall -Wextra -Werror -s -nostdlib \
  -Wl,--major-os-version,4,--minor-os-version,0 \
  -Wl,--major-subsystem-version,4,--minor-subsystem-version,0 \
  -Wl,--subsystem,windows:4.0,--no-insert-timestamp \
  -Wl,--entry,_WinMainCRTStartup@0 \
  -o DXGAME.EXE tools/win9x/lab/dxgame.c \
  -lddraw -ldxguid -ladvapi32 -lgdi32 -luser32 -lkernel32
```

Also compiles cleanly with the exact `drivers/graphics/Makefile` rule flags:

```sh
i686-w64-mingw32-gcc \
  -Os -march=i486 -ffreestanding -fno-ident -fno-stack-protector \
  -Wall -Wextra -Werror -s -nostdlib \
  -Wl,--major-os-version,4,--minor-os-version,0,--subsystem,windows:4.0,--no-insert-timestamp \
  -Wl,--entry,_WinMainCRTStartup@0 \
  -o DXGAME.EXE tools/win9x/lab/dxgame.c \
  -lddraw -ldxguid -ladvapi32 -lgdi32 -luser32 -lkernel32
```

### Verification Record

- **Type:** Private scratch crossbuild and static PE32 / IAT / i486 ISA / stack-frame verification only (no hardware/guest execution or repository build integration performed).
- **Compiler:** `i686-w64-mingw32-gcc (GCC) 16.2.0`
- **Target:** Win32 PE32 (`pei-i386`), OS/subsystem `4.0` (`Windows GUI`), Intel `i486`, no CRT, entry `_WinMainCRTStartup@0`.
- **Verified scratch binary (`DXGAME.EXE`):**
  - Size: `59,392` bytes, SHA-256 `c1f09efccacdd93ea020c476bf798a3a6fefdf9fd3c400dcc0ddd5c56259f4e9` (identical under both `drivers/graphics/Makefile` flags and strict `-std=gnu99 -Wconversion -Wshadow -mno-sse -mno-mmx -fno-builtin` flags).
  - Non-zero PE32 `BaseOfData` (`0x00008000`).
  - Imports strictly standard Win95 RTM / DirectX 7 symbols:
    - `ddraw.dll`: `DirectDrawCreate`, `DirectDrawCreateEx`
    - `KERNEL32.dll`: `ExitProcess`, `GetModuleHandleA`, `GetVersionExA`, `SetErrorMode`
    - `USER32.dll`: `CreateWindowExA`, `DestroyWindow`
  - Zero CRT, `libgcc`, post-Win95, or private Glass9x imports; zero non-i486 opcodes; maximum stack frame `756` bytes (`< 4096`).
