# Glass9x DirectDraw 1/2/7 Frontend (`DDRAW.DLL`, `DDTEST.EXE`, and opt-in `DDFSTEST.EXE`)

Original Win32 i486 DirectDraw 1/2/7 (`DirectDrawCreate`, `DirectDrawCreateEx`,
`IDirectDraw`, `IDirectDraw2`, `IDirectDraw7`, `IDirectDrawSurface` v1..v4/v7,
`IDirectDrawClipper`, and optional `IDirect3D7` bridge)
for Windows 95, Windows 98 SE, and Windows Me, backed by `G9XGPU.DLL`
(`../g9xgpu.h`) and optional sibling `G9XD3D.DLL` (`../d3d/g9xd3d.h`).

App-local default build outputs live in `../build/` (`DDRAW.DLL`, `libddraw.a`,
`DDTEST.EXE`). Opt-in fullscreen E2E targets (`DDFSTEST.EXE` and
`ddraw_host_e2e`) are excluded from default `all`/`verify` so the existing
239-draw lab suite and `Glass9x-G9R1-Lab.zip` remain unchanged. System DLLs
and other repository sources are not modified.

See [`FAILURE-MODES.md`](FAILURE-MODES.md) for the full Win9x P0 fullscreen and
P1 DirectDraw failure-mode analysis written prior to implementation.

## Failure Modes Analyzed Before Implementation

1. **PE32 / Win95/98SE/Me loader & i486 ISA failures:**
   - Zero PE32 `BaseOfData` rejected by the Win9x loader (prevented via
     non-zero initialized writable `g_data_anchor` touched at startup).
   - Subsystem or OS version > `4.0`, missing `.reloc` section on `DDRAW.DLL`,
     or decorated `@N` stdcall export names preventing real DirectDraw clients
     from resolving `DirectDrawCreateEx` (prevented via subsystem `4.0`,
     image base `0x69400000`, `-Wl,--kill-at`, and `dlltool -k`).
   - Accidental CRT/libgcc imports or compiler-synthesized `memset`/`memcpy` /
     `__chkstk_ms`, or post-Win95 Win32 API imports (prevented via `-nostdlib`,
     `-fno-builtin`, `-fno-tree-loop-distribute-patterns`, volatile byte loops,
     and strict import-table verification).
   - Non-i486 instructions (`cmov*`, `nopl`, `fcomi*`, SSE/MMX, `cpuid`,
     `rdtsc`) or direct x86 port I/O (`in`/`out`) inside `DDRAW.DLL`
     (prevented via `-march=i486 -mtune=i486 -mno-sse -mno-mmx` and full
     disassembly verification in `make verify`).

2. **COM ABI & lifetime failures:**
   - Vtable slot drift or mismatched x86 stdcall parameter cleanup on any of
     the 30 `IDirectDraw7`, 49 `IDirectDrawSurface7`, 9 `IDirectDrawClipper`,
     8 `IDirect3D7`, or 49 `IDirect3DDevice7` slots (prevented by compiling
     against `<ddraw.h>` / `<d3d.h>` vtable structs with `-Werror` and
     compile-time struct-layout assertions).
   - Windows 95 `InterlockedIncrement`/`InterlockedDecrement` returning only
     the sign instead of the exact reference count (prevented via i486
     `lock xaddl`).
   - `QueryInterface` failing to clear `*ppvObject` on `E_NOINTERFACE`, missing
     `AddRef`, or violating COM identity between `IDirectDraw7` and
     `IDirect3D7` (prevented by embedding `IDirect3D7` inside `G9DirectDraw7`
     with a shared refcount and common `IUnknown` identity).
   - Use-after-free or teardown ordering bugs when a client releases
     `IDirectDraw7` before its surfaces, releases the primary surface before
     an `IDirect3DDevice7`, re-attaches the same clipper, or exits without
     releasing objects (prevented via child-to-parent `AddRef` ownership,
     add-before-release on `SetClipper`, live-object tracking against foreign
     pointers, and `DllMain` detaching only on explicit `FreeLibrary`).

3. **G9XGPU backend (`g9_blit`, `g9_begin`, `g9_read`, `g9_present`) failures:**
   - Untiled source blit exceeding `g9_blit`'s `w <= 256 && h <= 256` limit
     (prevented by tiling every `src != NULL` blit to `<= 256 x 256` chunks
     and verifying across the `x = 256` seam in `DDTEST.EXE`).
   - Passing `lPitch` in bytes instead of pixels to `g9_blit` (prevented by
     always passing row stride in pixels = `src_surf->w`, while exposing
     `lPitch = surf->w * 4` in `DDSURFACEDESC2`).
   - Integer overflow, zero-size rect, or out-of-frame coordinates sent to
     `g9_blit` or `g9_read` (prevented by strict pre-validation and clipping).
   - Single-context `g9_begin` contention between `DDRAW.DLL`'s primary
     surface and `G9XD3D.DLL`'s `G9D3DCreateDevice7` (prevented by clean
     `g9_end()` handoff before `G9D3DCreateDevice7` and re-opening `g9_begin`
     upon `IDirect3DDevice7::Release` while the primary remains alive).
   - Win9x `g9_present` failure (`SetDIBitsToDevice` returning fewer than
     `height` scanlines) if the G9XGPU surface is larger than the visible
     window or placed off-screen (prevented by sizing a windowed primary
     surface to the window's client rect and placing `DDTEST.EXE` at
     `(32, 32)` on the desktop).
   - Stale primary pixels on `Lock` after `g9_blit` or D3D7 draws (prevented
     by reading the locked rect live via `g9_read` on non-write-only locks
     and flushing via tiled `g9_blit` + `g9_present` on non-read-only unlocks).
   - Overlapping self-blit corruption on offscreen-to-offscreen or
     primary-to-primary blits (prevented by directional row copy in RAM and
     temporary staging copy for primary self-blits).

4. **DirectDraw 7 semantics & truthfulness failures:**
   - Silently accepting unsupported pixel formats (8/16/24bpp, alpha, FourCC),
     stretched blits, color keys, alpha blits, non-`SRCCOPY` ROPs, overlays,
     invalid depth formats, palettes, or `BltFast` on a clipped surface (prevented by
     returning explicit DirectDraw error HRESULTs and advertising only real
     capabilities in `GetCaps`).
   - Returning surface origin instead of sub-rect pointer on `Lock(&rect, ...)`
     or setting `lPitch` to rect width instead of full surface pitch
     (prevented by `lpSurface = base + r.top * w + r.left` and
     `lPitch = w * 4`).
   - Windowed `IDirectDrawClipper` screen-coordinate mismatch on
     `primary->Blt(&rcScreen, ...)` (prevented by translating destination rect
     by `-ClientToScreen(clipper->hwnd, (0, 0))` and clipping both destination
     and source rectangles to `[0, 0, w, h)`).
   - Non-opaque XRGB fill/write values (`0x00RRGGBB`) mismatching G9XGPU's
     opaque `0xFFRRGGBB` pixels (prevented by normalizing top byte to `0xFF`
     and reporting `DDPF_RGB` with `dwRGBAlphaBitMask = 0`).

5. **Standard-client E2E (`DDTEST.EXE`) failures:**
   - Private DLL imports (`G9XGPU.DLL` / `G9XD3D.DLL`), modal dialogs, or
     unbounded waits breaking automated runs (prevented by importing only
     `DDRAW.DLL`, `GDI32.dll`, `KERNEL32.dll`, `USER32.dll`, zero dialogs,
     Win9x-guarded COM1 markers, automatic exit `0` / `1`, and `< 10s`
     runtime).

## Scope and Supported Subset

### Exported Entry Points (`DDRAW.DLL`)

All exports use Win32 `WINAPI` (`__stdcall`) with undecorated names:

- `DirectDrawCreateEx` — creates `IDirectDraw7` (`IID_IDirectDraw7` only;
  accepts `NULL`, the zero GUID, the adapter GUID or `DDCREATE_HARDWAREONLY`; rejects `pUnkOuter != NULL`
  with `CLASS_E_NOAGGREGATION`, `DDCREATE_EMULATIONONLY` with
  `DDERR_NOEMULATION`, unknown GUIDs with `DDERR_INVALIDDIRECTDRAWGUID`).
- `DirectDrawCreateClipper` — creates a standalone `IDirectDrawClipper`.
- `DirectDrawEnumerateA` / `DirectDrawEnumerateExA` — enumerates the single
  Glass9x G9R1 primary display driver.
- `DirectDrawCreate` returns the version 1 interface. It has its own
  method table and shares COM identity and lifetime with versions 2 and 7.
  Versions 1 and 2 create legacy surface objects. The same surface can be
  queried as versions 1, 2, 3, 4 and 7. The first three use the 108-byte
  descriptor, the original caps structure and pointer-based unlock. Versions
  4 and 7 use the 124-byte descriptor and rectangle-based unlock. All views
  share storage and a reference count. Unimplemented methods return errors.
- Unicode enumeration is unsupported on this ANSI path.

The six [legacy video memory functions](vidmem.md) manage bounded heaps.
Resolving these imports alone does not establish DirectSound compatibility.

### Interfaces and Methods

- **`IDirectDraw7` (all 30 vtable slots) + `IDirectDraw` (v1) / `IDirectDraw2` (v2) parity:**
  - `QueryInterface` (`IID_IUnknown`, `IID_IDirectDraw`, `IID_IDirectDraw2`,
    `IID_IDirectDraw7`, and `IID_IDirect3D7` when `G9XD3D.DLL` is present),
    `AddRef`, `Release`
  - `SetCooperativeLevel`: `DDSCL_NORMAL`, `DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN`,
    `DDSCL_NOWINDOWCHANGES`, `DDSCL_ALLOWREBOOT`, `DDSCL_ALLOWMODEX`,
    `DDSCL_MULTITHREADED`, `DDSCL_FPUSETUP`, `DDSCL_FPUPRESERVE` (mutually
    exclusive), `DDSCL_SETFOCUSWINDOW`, `DDSCL_SETDEVICEWINDOW`, and
    `DDSCL_CREATEDEVICEWINDOW`; enforces process-wide exclusive arbitration
    (`DDERR_EXCLUSIVEMODEALREADYSET`), `DDERR_HWNDALREADYSET`, and clean
    Alt+Enter `EXCLUSIVE <-> NORMAL` transitions.
  - `TestCooperativeLevel`: tracks active focus, minimize/background focus loss
    (`DDERR_NOEXCLUSIVEMODE`), peer exclusive ownership
    (`DDERR_EXCLUSIVEMODEALREADYSET`), and windowed desktop mode changes
    (`DDERR_WRONGMODE`).
  - Focus loss & window lifecycle: installs a safe chained window subclass on
    the focus window (`WM_ACTIVATEAPP`, `WM_ACTIVATE` ignoring owned dialogs,
    `WM_SIZE`, `WM_SHOWWINDOW`, `WM_DISPLAYCHANGE`, `WM_DESTROY`,
    `WM_NCDESTROY`) plus active polling fallback; immediately suspends G9R1
    scanout via `g9_end()` (`G9_CLOSE`), restores any active display mode /
    window style, marks video-memory surfaces (`PRIMARY`, `BACKBUFFER`,
    `VIDEOMEMORY` offscreen, `ZBUFFER`) lost while preserving `SYSTEMMEMORY`
    surfaces and managed textures, and cleanly recovers via `Restore` /
    `RestoreAllSurfaces` (including re-uploading live bound D3D7 stage-0
    textures on resume). Hidden windows (such as `DXGAME.EXE` probes) stay
    hidden and defer `ChangeDisplaySettingsA`.
  - `CreateSurface`: 32-bit XRGB `DDSCAPS_PRIMARYSURFACE`, fullscreen complex
    flip chains with `1..3` backbuffers (`DDSCAPS_FLIP | DDSCAPS_COMPLEX`,
    double/triple/quad buffering within the 16 MiB video-memory budget),
    `DDSCAPS_OFFSCREENPLAIN` up to `2048x2048` with optional
    `DDSCAPS_3DDEVICE`, non-lockable D16 `DDSCAPS_ZBUFFER`, and
    `DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY` (or managed) up to `256x256` with
    optional mip chains. Use `DDSCAPS_COMPLEX | DDSCAPS_MIPMAP` with
    `DDSCAPS_TEXTURE`. Omitting `DDSD_MIPMAPCOUNT` builds down to 1×1.
    Each level owns the next smaller surface. Enumerating or requesting a
    sublevel gives the caller its own reference. Managed textures retain
    CPU memory and cannot request explicit video or system memory.
  - `GetDisplayMode`, `SetDisplayMode` (10 authentic 32bpp modes from `320x200`
    to `1280x800`, refresh-rate validation against `g9_timing() >> 24`,
    `DDERR_LOCKEDSURFACES` check, optional `ChangeDisplaySettingsA` probed
    first with `CDS_TEST | CDS_FULLSCREEN` and cleanly restored on fixed-mode
    `VGA.DRV`/`G9PANEL.DRV`, plus saved/restored window style/rect/Z-order),
    `RestoreDisplayMode`, `EnumDisplayModes` (`DDEDM_REFRESHRATES` + v1/v2/v7)
  - `EnumSurfaces` (`DDENUMSURFACES_DOESEXIST` with `ALL`/`MATCH`/`NOMATCH` on
    v1/v2/v7), `GetGDISurface` (tracks rotated GDI surface across flips on
    v1/v2/v7), `FlipToGDISurface` (rotates GDI surface to front and suspends
    `G9_SHOW` without losing surfaces; resumes transparently on next `Flip` or
    D3D draw), `GetSurfaceFromDC`, `RestoreAllSurfaces`
  - `CreateClipper`, `GetCaps` (truthful HAL + HEL caps), `GetFourCCCodes`,
    `GetAvailableVidMem` (live accounting across vidmem surfaces + D16 Z-buffer
    budget), `GetDeviceIdentifier`, `GetMonitorFrequency`, `GetScanLine`,
    `GetVerticalBlankStatus`, `WaitForVerticalBlank`, `Compact`
  - Explicitly failing unsupported slots (`CreatePalette`, `DuplicateSurface`,
    `StartModeTest`, `EvaluateMode`).
- **`IDirectDrawSurface7` (all 49 vtable slots) + legacy v1..v4 views:**
  - `QueryInterface` (`IID_IUnknown`, `IDirectDrawSurface`, `IDirectDrawSurface2`,
    `IDirectDrawSurface3`, `IDirectDrawSurface4`, `IDirectDrawSurface7`),
    `AddRef`, `Release`
  - `Blt` (`DDBLT_COLORFILL` solid fill via `g9_blit(..., NULL, 0)`, 1:1
    rectangle copy / `SRCCOPY` via tiled `<= 256 x 256` `g9_blit`, windowed
    `IDirectDrawClipper` `ClientToScreen` translation & clipping, and
    automatic presentation to the window `HDC` via `g9_present`)
  - `BltFast` (1:1 copy without clipper; returns `DDERR_BLTFASTCANTCLIP` when
    a clipper is attached)
  - `Lock` / `Unlock` (full-surface and sub-rect `lpSurface` + `lPitch`;
    live `g9_read` readback on primary non-write-only lock; tiled `g9_blit` +
    `g9_present` flush on primary non-read-only unlock)
  - `Flip` (O(1) pointer rotation across `1..3` backbuffers, NULL default and
    explicit target override, `DDFLIP_NOVSYNC` / `DDFLIP_DONOTWAIT` /
    `DDFLIP_INTERVAL2..4` VSync pacing via `g9_timing()`, `staging_dirty`
    tracking to avoid unnecessary `g9_read` PIO loops when flipping backbuffers,
    and zero-extra-blit direct `G9_SHOW` when flipping an active D3D7
    backbuffer)
  - `GetAttachedSurface` (walks `Primary -> Back1 -> Back2 -> ... -> Primary`
    plus attached `DDSCAPS_ZBUFFER`), `AddAttachedSurface`,
    `DeleteAttachedSurface` (rejects implicit backbuffers with
    `DDERR_CANNOTDETACHSURFACE`), `EnumAttachedSurfaces` (v1..v4/v7)
  - `IsLost` / `Restore` (rejects inactive exclusive with
    `DDERR_NOEXCLUSIVEMODE`, rejects implicit backbuffers with
    `DDERR_IMPLICITLYCREATED`, atomically restores the full flip chain and
    resizes chain buffers on mid-session `SetDisplayMode` changes, returns
    `DDERR_WRONGMODE` on mismatched D3D/Z-buffer targets)
  - `GetDC` / `ReleaseDC` on primary, backbuffer, offscreen plain, and RGB565 /
    XRGB / ARGB texture surfaces (holds surface busy until `ReleaseDC` and
    resolves via `IDirectDraw7::GetSurfaceFromDC`).
  - `GetSurfaceDesc`, `GetPixelFormat`, `GetCaps`, `GetClipper`, `SetClipper`,
    `GetDDInterface`, `GetBltStatus`, `GetFlipStatus`, `PageLock`, `PageUnlock`
  - RGB565 texture locks use padded 16-bit rows.
  - Retrace status, scanline and blocking waits use the CSM timing pulse.
    Event waits are unavailable. This timing cannot certify physical refresh.
  - Explicitly failing unsupported slots (color keys,
    palettes, overlays, private data, priority/LOD, etc.).
- **`IDirectDrawClipper` (all 9 vtable slots):**
  - `QueryInterface`, `AddRef`, `Release`, `SetHWnd`, `GetHWnd`,
    `IsClipListChanged`; clean unsupported returns on arbitrary region lists.
- **`IDirect3D7` + `IDirect3DDevice7` bridge (optional, dynamic `G9XD3D.DLL`):**
  - Exposed via `IDirectDraw7::QueryInterface(IID_IDirect3D7)` when
    `G9XD3D.DLL` can be loaded via `LoadLibraryA`.
  - `IDirect3D7::EnumDevices` advertises `IID_IDirect3DHALDevice` with
    truthful `G9XD3D.DLL` TL + system-memory texture + Z-buffer caps.
  - `EnumZBufferFormats` offers one non-lockable D16 format. A same-sized
    `DDSCAPS_3DDEVICE` target holds the attachment reference. The active
    device uses the G9XGPU depth plane. Attach or detach before device
    creation or after release. CPU depth mapping and depth blits fail.
  - A second DirectDraw object can take over the GPU from an idle windowed
    primary. Its earlier contents remain readable in the original surface.
    A locked surface, exclusive owner or active 3D device blocks takeover.
  - `IDirect3D7::CreateDevice` validates a `DDSCAPS_3DDEVICE` primary or
    offscreen surface (`<= 640x480`), cleanly hands off G9XGPU ownership to
    `G9D3DCreateDevice7`, forwards `SetTexture` / `GetTexture` and all 49
    `IDirect3DDevice7` methods, presents primary targets to the window `HDC`
    on `EndScene` (or reads back offscreen targets into RAM), and restores
    primary G9XGPU ownership when the D3D7 device is released.

## Fixed Sanitized COM1 Markers (`DDTEST.EXE`)

On Windows 9x (guarded by `GetVersionExA`; suppressed with `/nomarkers`),
`DDTEST.EXE` emits only fixed constant ASCII strings to COM1 (`0x3F8`):

- `[G9DD] start`
- `[G9DD] com pass` / `[G9DD] com fail`
- `[G9DD] caps pass` / `[G9DD] caps fail`
- `[G9DD] unsupported pass` / `[G9DD] unsupported fail`
- `[G9DD] fill pass` / `[G9DD] fill fail`
- `[G9DD] blit pass` / `[G9DD] blit fail`
- `[G9DD] bltfast pass` / `[G9DD] bltfast fail`
- `[G9DD] clipper pass` / `[G9DD] clipper fail`
- `[G9DD] lockwrite pass` / `[G9DD] lockwrite fail`
- `[G9DD] lifecycle pass` / `[G9DD] lifecycle fail`
- `[G9DD] d3d7 pass` / `[G9DD] d3d7 skip` / `[G9DD] d3d7 fail`
- `[G9DD] PASS` / `[G9DD] FAIL`
- `[G9DD] done`

Pass `/hold` to keep the `320x240` window visible for ~2 seconds after checks;
default invocation runs headless/automated with no dialogs and exits
immediately with status `0` (pass) or `1` (fail).

## Repeatable Build and Verification

Default targets (preserves the 239-draw lab suite unchanged):

```sh
make -C drivers/graphics/ddraw clean
make -C drivers/graphics/ddraw verify
```

Outputs:
- `drivers/graphics/build/DDRAW.DLL`
- `drivers/graphics/build/libddraw.a`
- `drivers/graphics/build/DDTEST.EXE`

Opt-in fullscreen E2E targets (excluded from default `all`/`verify` and lab zips):

```sh
# Win32 i486 PE32 guest E2E client emitting [G9DDFS] COM1 markers:
make -C drivers/graphics/ddraw e2e-fullscreen
# Output: drivers/graphics/build/DDFSTEST.EXE

# Host ASan + UBSan E2E harness compiling ddraw.c directly across 11 suites:
make -C drivers/graphics/ddraw host-e2e
```

### Opt-in Fullscreen Guest E2E Markers (`DDFSTEST.EXE`)

On Windows 9x (suppressed with `/nomarkers`), `DDFSTEST.EXE` emits constant
ASCII markers on COM1 (`0x3F8`) and exits `0` (pass) or `1` (fail) with no
dialogs:

- `[G9DDFS] start`
- `[G9DDFS] coop pass` / `[G9DDFS] coop fail`
- `[G9DDFS] mode pass` / `[G9DDFS] mode fail`
- `[G9DDFS] flip pass` / `[G9DDFS] flip fail`
- `[G9DDFS] focus pass` / `[G9DDFS] focus fail`
- `[G9DDFS] d3d7 pass` / `[G9DDFS] d3d7 skip` / `[G9DDFS] d3d7 fail`
- `[G9DDFS] PASS` / `[G9DDFS] FAIL`
- `[G9DDFS] done`

### Verification

Use `make -C drivers/graphics extended` for i486 PE32 checks and
`make -C drivers/graphics/ddraw host-e2e` for the instrumented host.
Exercise the Windows path with [the extended lab run](../../../tools/win9x/lab/game-paths.md#extended-graphics-run).
The standard suite remains available for comparison with older builds.

- **Host E2E coverage (`make host-e2e`):** Verified exact `DDTEST.EXE` 13-draw
  count, exact `DXGAME.EXE` 1-draw launcher handoff (hidden window never
  triggers CDS or false focus loss), cooperative-level arbitration & Alt+Enter
  transitions, CDS multi-mode vs fixed-mode fallback, triple/quad flip chain
  rotation & override flip, `GetGDISurface` (v1/v2/v7), `FlipToGDISurface`,
  `GetDC`/`ReleaseDC`/`GetSurfaceFromDC`, `EnumAttachedSurfaces` (v1..v4/v7) &
  `EnumSurfaces`, focus loss via minimize / foreground switch / owned-dialog
  preservation / chained window subclassing / `WM_DISPLAYCHANGE`, mid-session
  `SetDisplayMode` resize, D3D7 fullscreen focus-loss recovery with automatic
  stage-0 texture re-upload and minimized teardown, `DDSCL_SETFOCUSWINDOW` +
  `DDSCL_CREATEDEVICEWINDOW`, quad-buffered vidmem accounting, and explicit
  `FreeLibrary` (`DllMain`) desktop/mode cleanup with zero leaks.

### Known Limitations

- **Pixel formats & display modes:** 32-bit XRGB only (`320x200`..`1280x800`);
  8-bit palettized, 16-bit, and 24-bit display modes (`IDirectDrawPalette`,
  `DDPF_PALETTEINDEXED8`, Mode X) are not implemented and return explicit
  DirectDraw errors.
- **Blitter capabilities:** 1:1 `SRCCOPY` and `DDBLT_COLORFILL` only; no
  stretch blits, source/destination color keys, alpha blits, arbitrary ROPs, or
  hardware overlays.
- **Legacy interfaces:** `IDirectDraw` (v1), `IDirectDraw2` (v2),
  `IDirectDraw7`, and `IDirectDrawSurface` v1/v2/v3/v4/v7 are supported;
  `IDirectDraw4` and `IDirectDrawGammaControl` are not implemented.
- **Single-process exclusive arbitration:** `g_excl_dd` arbitrates multiple
  DirectDraw objects within a process; cross-process exclusive arbitration is
  not coordinated via shared memory.
- **G9R1 overlay suspend semantics:** Because G9R1 currently has `G9_SHOW` and
  `G9_CLOSE` (no separate `G9_HIDE` opcode), focus loss and `FlipToGDISurface`
  drop the scanout overlay immediately via `g9_end()` (`G9_CLOSE`) and reopen
  `g9_begin()` on `Restore` / `Flip` (re-uploading any bound D3D7 stage-0
  texture).
- **Physical mode change / panel scaling:** `DDRAW.DLL` probes
  `ChangeDisplaySettingsA(..., CDS_TEST | CDS_FULLSCREEN)` and uses real Win9x
  mode switches when the installed display driver supports them; on fixed-mode
  `VGA.DRV` / `G9PANEL.DRV`, it falls back cleanly to G9R1 `G9_SHOW` scanout
  without failing `SetDisplayMode`. Fullscreen scaling to the J516c panel
  depends on the firmware/panel path.


### DirectX 7 texture placement

The SDK Lightmap sample creates a managed texture for stage 1 even
when it draws with a single stage. Preserve an explicit DDSD_TEXTURESTAGE
hint from 0 through 7 on texture surface queries. The sample copies that
descriptor into its staging surface, uploads a bitmap and binds both
textures in turn at stage 0. IDirect3DDevice7 still exposes a single
sampler. QUALITY checks both the resulting pixel and the refusal to bind
a second stage.
