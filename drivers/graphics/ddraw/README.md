# Glass9x DirectDraw 7 Frontend (`DDRAW.DLL` and `DDTEST.EXE`)

Original Win32 i486 DirectDraw 7 (`DirectDrawCreateEx`, `IDirectDraw7`,
`IDirectDrawSurface7`, `IDirectDrawClipper`, and optional `IDirect3D7` bridge)
for Windows 95, Windows 98 SE, and Windows Me, backed by `G9XGPU.DLL`
(`../g9xgpu.h`) and optional sibling `G9XD3D.DLL` (`../d3d/g9xd3d.h`).

App-local build outputs live in `../build/` (`DDRAW.DLL`, `libddraw.a`,
`DDTEST.EXE`). System DLLs and other repository sources are not modified.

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

### Interfaces and Methods

- **`IDirectDraw7` (all 30 vtable slots):**
  - `QueryInterface` (`IID_IUnknown`, `IID_IDirectDraw7`, and `IID_IDirect3D7`
    when `G9XD3D.DLL` is present), `AddRef`, `Release`
  - `SetCooperativeLevel` (`DDSCL_NORMAL` windowed, `DDSCL_EXCLUSIVE |
    DDSCL_FULLSCREEN` fullscreen), `TestCooperativeLevel`
  - `CreateSurface` (32-bit XRGB `DDSCAPS_PRIMARYSURFACE`, optional
    fullscreen 1-backbuffer `DDSCAPS_FLIP | DDSCAPS_COMPLEX`,
    `DDSCAPS_OFFSCREENPLAIN` up to `2048x2048` with optional
    `DDSCAPS_3DDEVICE`, and `DDSCAPS_TEXTURE | DDSCAPS_SYSTEMMEMORY` up to
    `256x256` with no mipmaps). The two Direct3D 7 texture management flags
    select a retained CPU copy with an upload when the texture is bound.
    Explicit video or system memory cannot be combined with managed mode.
  - `CreateClipper`, `GetCaps` (truthful HAL + HEL caps), `GetDisplayMode`,
    `SetDisplayMode` (32bpp up to `1280x800`), `RestoreDisplayMode`,
    `EnumDisplayModes`, `GetFourCCCodes`, `GetGDISurface`,
    `GetAvailableVidMem`, `GetDeviceIdentifier`, `RestoreAllSurfaces`,
    `FlipToGDISurface`, `Compact`
  - Explicitly failing unsupported slots (`CreatePalette`, `DuplicateSurface`,
    `EnumSurfaces`, `GetMonitorFrequency`, `GetScanLine`,
    `GetVerticalBlankStatus`, `WaitForVerticalBlank`, `GetSurfaceFromDC`,
    `StartModeTest`, `EvaluateMode`).
- **`IDirectDrawSurface7` (all 49 vtable slots):**
  - `QueryInterface` (`IID_IUnknown`, `IID_IDirectDrawSurface7`), `AddRef`,
    `Release`
  - `Blt` (`DDBLT_COLORFILL` solid fill via `g9_blit(..., NULL, 0)`, 1:1
    rectangle copy / `SRCCOPY` via tiled `<= 256 x 256` `g9_blit`, windowed
    `IDirectDrawClipper` `ClientToScreen` translation & clipping, and
    automatic presentation to the window `HDC` via `g9_present`)
  - `BltFast` (1:1 copy without clipper; returns `DDERR_BLTFASTCANTCLIP` when
    a clipper is attached)
  - `Lock` / `Unlock` (full-surface and sub-rect `lpSurface` + `lPitch`;
    live `g9_read` readback on primary non-write-only lock; tiled `g9_blit` +
    `g9_present` flush on primary non-read-only unlock)
  - `GetSurfaceDesc`, `GetPixelFormat`, `GetCaps`, `GetClipper`, `SetClipper`,
    `GetDDInterface`, `GetAttachedSurface`, `Flip`, `GetBltStatus`,
    `GetFlipStatus`, `IsLost`, `Restore`, `PageLock`, `PageUnlock`
  - RGB565 texture locks use padded 16-bit rows. GetDC and ReleaseDC support
    GDI uploads to RGB565 and standard XRGB or ARGB texture surfaces.
    The DC holds the surface busy until release.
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

```sh
make -C drivers/graphics/ddraw clean
make -C drivers/graphics/ddraw verify
```

Outputs:
- `drivers/graphics/build/DDRAW.DLL`
- `drivers/graphics/build/libddraw.a`
- `drivers/graphics/build/DDTEST.EXE`

### Historical verification record

- **Type:** Cross-build and static PE32 / COM ABI / import / export / i486 ISA verification only (no host Win32 emulation or on-device Win9x guest run performed in this step).
- **Glass9x base commit:** `7c1274bccf85fdd37fe1ea69e6e5f9a14993b91a`
- **Target OS / architecture:** Windows 95 / Windows 98 SE / Windows Me (`Win32 PE32`, subsystem `4.0`, Intel `i486`)
- **Compiler:** `i686-w64-mingw32-gcc (GCC) 16.2.0` (`-std=gnu99 -Os -march=i486 -mtune=i486 -mno-sse -mno-mmx -nostdlib`)
- **Verified artifacts:**
  - `../build/DDRAW.DLL` (`20,992` bytes, `sha256: d22e870dc213cb7e36260943233f4b554d92b4b31de0b8c0e480866ad14f05e6`) — imports only `G9XGPU.DLL` (`g9_begin`, `g9_blit`, `g9_end`, `g9_present`, `g9_read`), `GDI32.dll`, `KERNEL32.dll`, `USER32.dll`; exports 7 undecorated DirectDraw entry points; `.reloc` present; zero CRT imports; zero non-i486 opcodes; zero port I/O instructions.
  - `../build/libddraw.a` (`7,252` bytes, `sha256: 4359045a5a25cfd78a4c31689256657a20a262ff5f9972b5d91bf3e7ba507172`)
  - `../build/DDTEST.EXE` (`14,848` bytes, `sha256: db74c4f15fddee9fded76a1ad1c6872e299b87d174c1256905a5ce61865479e7`) — imports only `DDRAW.DLL` (`DirectDrawCreateEx`, `DirectDrawCreateClipper`, `DirectDrawEnumerateA`), `GDI32.dll`, `KERNEL32.dll`, `USER32.dll`; zero private calls; zero CRT imports; zero non-i486 opcodes.
- **On-device / guest E2E step:** Copy `G9XGPU.DLL`, `DDRAW.DLL`, `DDTEST.EXE` (and optionally `G9XD3D.DLL` for the D3D7 integration check) to a disposable Win95/98SE/Me G9R1 guest image, run `DDTEST.EXE`, and verify exit code `0` with `[G9DD] PASS` and `[G9DD] done` on COM1.


### DirectX 7 texture placement

The SDK Lightmap sample creates a managed texture for stage 1 even
when it draws with a single stage. Preserve an explicit DDSD_TEXTURESTAGE
hint from 0 through 7 on texture surface queries. The sample copies that
descriptor into its staging surface, uploads a bitmap and binds both
textures in turn at stage 0. IDirect3DDevice7 still exposes a single
sampler. QUALITY checks both the resulting pixel and the refusal to bind
a second stage.
