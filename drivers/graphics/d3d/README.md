# Glass9x Direct3D 7 Converter (`G9XD3D.DLL` and `DXDEMO.EXE`)

Original Win32 i486 Direct3D 7 fixed-function XYZ and pretransformed (TL) vertex
converter for Windows 95, Windows 98 SE, and Windows Me. Does not replace any
system DirectX DLL and does not reuse third-party display drivers.

## Scope

- **Converter DLL:** `../build/G9XD3D.DLL` (import library `../build/libg9xd3d.a`)
- **Demo / E2E verification client:** `../build/DXDEMO.EXE`
- **Backend dependency:** `#include "../g9xgpu.h"`, linked against `../build/libg9xgpu.a` (`G9XGPU.DLL`, cdecl)
- **Context limits:** one active `IDirect3DDevice7` per process, max `640x480`, 32-bit color target (`0xFFRRGGBB`), 16-bit depth buffer, all eight Z and alpha comparisons, opaque (`ONE/ZERO`), source alpha (`SRCALPHA/INVSRCALPHA`), additive (`ONE/ONE`) and lightmap (`ZERO/INVSRCCOLOR`) blending, single-stage point or linear RGB565 and RGBA/XRGB textures up to `256x256` (UV in `[-32, 32]`), no stencil buffer, no hardware T&L, no audio.

### Exported Entry Points (`G9XD3D.DLL`)

All exports preserve the original Win32 `WINAPI` (`__stdcall`) ABI with undecorated export names:

- `HRESULT WINAPI G9D3DCreateDevice7(DWORD width, DWORD height, IDirect3DDevice7 **ppDevice)`
- `HRESULT WINAPI G9D3DPresent(IDirect3DDevice7 *pDevice, HDC hdc, INT x, INT y)`
- `HRESULT WINAPI G9D3DReadPixel(IDirect3DDevice7 *pDevice, DWORD x, DWORD y, D3DCOLOR *pColor)`

### `IDirect3DDevice7` COM ABI Coverage (All 49 Vtable Slots)

Every slot in `IDirect3DDevice7Vtbl` has an exact-signature `STDMETHODCALLTYPE`
function matching `<d3d.h>` so x86 callee-cleaned stacks are never corrupted
even when a client invokes an unsupported method.

Supported methods:
- `IUnknown`: `QueryInterface` (`IID_IUnknown`, `IID_IDirect3DDevice7`), `AddRef`, `Release` (releases any bound stage-0 texture and calls `g9_end()` on final release)
- Scene lifecycle: `BeginScene`, `EndScene` (enforces `D3DERR_SCENE_IN_SCENE` / `D3DERR_SCENE_NOT_IN_SCENE`)
- Clear the viewport or a validated list of rectangles. The viewport clips each rectangle. A stencil request fails. Z must be finite and inside [0, 1].
- Triangle draws accept interleaved or strided data and optional 16-bit indices.
  - Primitive types: `D3DPT_TRIANGLELIST`, `D3DPT_TRIANGLESTRIP` (flips odd-triangle winding, preserves `v[i]` provoking vertex), `D3DPT_TRIANGLEFAN` (uses `v[i+1]` provoking vertex for D3D7 flat shading)
  - Pretransformed `XYZRHW` vertices and selected `XYZ` layouts with optional diffuse color and one 2D texture coordinate set. For unlit geometry, disable lighting. Lit XYZ vertices require normals.
    The software vertex stage applies inverse-transpose world normals,
    material emission, ambient color and up to eight directional, point or spot
    lights before clipping. Specular highlights are unsupported. The software transform stage applies world, view and projection, clips to the D3D volume and maps through the current viewport.
  - Backend dispatch: when state is default (no depth test, no alpha blend, no active texture), calls legacy `g9_triangle()` unchanged; otherwise calls `g9_triangle_ex()` with exact `G9_*` flags
  - Validation: atomic pre-pass before rasterization rejecting out-of-scene draws, invalid flags, invalid FVFs (`D3DERR_INVALIDVERTEXFORMAT`), unsupported line/point primitives (`DDERR_UNSUPPORTED`), invalid/unsupported texture-stage combinations, out-of-range vertex/index counts, out-of-bounds indices, NaN/Inf, `|sx|,|sy| > 8191`, `sz` outside `[0,1]`, `rhw <= 0`, and (when texturing is active) `tu`/`tv` outside `[-32, 32]` or non-finite
- The device accepts in-bounds subviewports. World, view and projection support SetTransform, GetTransform and MultiplyTransform. The public DXGAME client checks multiplication order, perspective, clipping and target readback.
- Textures (`SetTexture` / `GetTexture` / `SetTextureStageState` / `GetTextureStageState`):
  - Single stage (`stage == 0`; `stage 1..7` rejects `SetTexture` and non-`DISABLE` stage ops with `DDERR_UNSUPPORTED`, `stage >= 8` returns `DDERR_INVALIDPARAMS`)
  - Accepts `IDirectDrawSurface7` textures via COM `GetSurfaceDesc` and `Lock`/`Unlock`, supporting `R5G6B5` and 32-bit `A8R8G8B8`/`X8R8G8B8` (and byte-order `A8B8G8R8`/`X8B8G8R8`) up to `256x256` (respecting `lPitch`, forcing alpha `0xFF` for XRGB, upholding COM `AddRef`/`Release` including self-rebind safety, and uploading via `g9_texture`)
  - Stage 0 ops: `D3DTOP_DISABLE`, `D3DTOP_SELECTARG1`, `D3DTOP_SELECTARG2`, `D3DTOP_MODULATE` over `D3DTA_TEXTURE`, `D3DTA_DIFFUSE`, `D3DTA_CURRENT` (mapping cleanly to `G9_TEX` modulate or `G9_TEX | G9_REPLACE`)
  - Addressing: independent `D3DTSS_ADDRESSU` / `D3DTSS_ADDRESSV` (and combined `D3DTSS_ADDRESS`) supporting `D3DTADDRESS_WRAP` (`G9_REPEAT_U`/`G9_REPEAT_V`, default) and `D3DTADDRESS_CLAMP`
  - Stage zero accepts point and linear minification and magnification. Keep mip filtering and texture transforms disabled. Use texture coordinate set zero. Strided XYZ draws may also declare TEX2 for a multipass fallback. Only the first coordinate stream feeds stage zero.
- Render states (`SetRenderState` / `GetRenderState`):
  - Cull mode, flat and Gouraud shading, solid fill, clipping, depth testing and depth writes. All eight depth comparisons operate on 16-bit Z. A matching D16 surface can be attached to the current target while the device is idle. The lab checks that an in-scene attachment fails.
  - Alpha testing supports all eight comparisons with an 8-bit reference. Blending supports ONE/ZERO, SRCALPHA/INVSRCALPHA, ONE/ONE, ZERO/SRCCOLOR and ZERO/INVSRCCOLOR. These operations share the texture stage's resulting alpha. Unsupported combinations fail at validation or draw.
  - Perspective correction defaults on. TEXTUREPERSPECTIVE can disable it.
  - TL vertices supply fog in specular alpha. XYZ vertices support linear eye-space fog. The GPU applies fog to RGB after texturing and before blending. Table fog, specular lighting and stencil remain unsupported.
  - `SetMaterial` and `GetMaterial` store and retrieve the fixed-function material.
    `SetLight`, `GetLight`, `LightEnable` and `GetLightEnable` control eight
    light slots. The stage supports normal normalization, global ambient
    color and selection between material and diffuse vertex color for
    diffuse, ambient and emissive inputs. See [the lighting stage](g9xd3d_lighting.h).
  - Some inactive default values succeed for compatibility. Enabling an
    unsupported effect fails.

Explicitly unsupported entry points (return `DDERR_UNSUPPORTED`):
- `GetDirect3D`, `SetRenderTarget`, `GetRenderTarget`, `BeginStateBlock`, `EndStateBlock`, `ApplyStateBlock`, `CaptureStateBlock`, `DeleteStateBlock`, `CreateStateBlock`, `PreLoad`, `SetClipStatus`, `GetClipStatus`, `DrawPrimitiveVB`, `DrawIndexedPrimitiveVB`, `ComputeSphereVisibility`, `Load`, `SetClipPlane`, `GetClipPlane`, `GetInfo`.

## Failure Modes Analyzed Before Implementation

1. **PE32 / Win95 loader failures:** zero `BaseOfData` (prevented via non-zero `.data` anchor), subsystem/OS version > 4.0, accidental CRT imports or compiler-synthesized `memset`/`memcpy`/`__chkstk_ms` (avoided by placing the `256x256` texture upload scratch buffer in `.bss` rather than on the stack), non-i486 opcodes (`cmov*`, `fcomi*`, MMX/SSE, `cpuid`, `rdtsc`), missing `.reloc` on DLL, or decorated `@N` stdcall export names.
2. **COM / x86 stdcall ABI failures:** vtable slot drift on `IDirect3DDevice7` or `IDirectDrawSurface7`, wrong stack cleanup on unsupported stubs, `QueryInterface` failing to zero `*ppvObject` or `AddRef`, `GetTexture` forgetting `AddRef` on non-NULL out-pointer, `SetTexture(0, same_surface)` releasing before `AddRef` (use-after-free when refcount is 1), leaking a bound texture on final `IDirect3DDevice7::Release`, Win95 `InterlockedIncrement` sign-only return value quirk (avoided via i486 `lock xaddl`), or calling external COM `Release` under loader lock in `DllMain`.
3. **Default-state & legacy ABI regressions:** changing exported DLL names/ordinals, routing default untextured/unblended/no-Z draws through `g9_triangle_ex` instead of `g9_triangle`, activating `G9_ZWRITE` when `ZENABLE == D3DZB_FALSE`, emitting extra GPU draws or COM1 markers in default `DXDEMO.EXE` (breaking the exact 6-draw AGX verification sequence), or losing opaque `0xFF` alpha for `RGB_MAKE(r,g,b)` (`0x00RRGGBB`) vertices when blending is disabled.
4. **Depth clear & Z test/write failures:** partial clear when `D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER` is given NaN or out-of-`[0,1]` `z` (prevented by validating `z` before invoking `g9_clear`), confusing D3D7 default `D3DCMP_LESSEQUAL` with G9 backend default `LESS` (must set `G9_LEQUAL` when `z_func == D3DCMP_LESSEQUAL`), accepting unsupported `D3DZB_USEW` or out-of-range comparison values, or omitting `D3DPMISCCAPS_MASKZ` / `D3DPRASTERCAPS_ZTEST` / `DDBD_16` from `GetCaps`.
5. **Alpha blending & texture stage alpha mismatches:** accepting unsupported blend pairs such as `DESTCOLOR/ZERO`, losing vertex alpha when `ALPHABLENDENABLE == TRUE`, failing to preserve `texA` under D3D7 default `COLOROP = MODULATE, ALPHAOP = SELECTARG1(TEXTURE)` when diffuse color has zero alpha (resolved by forcing vertex alpha `0xFF` in modulate mode so `texA * 1 = texA`), silently producing wrong alpha when an RGBA texture is paired with `ALPHAOP = SELECTARG2(DIFFUSE)` while blending (rejected in `ValidateDevice` and `Draw*Primitive`), or flattening `tu`/`tv` under `D3DSHADE_FLAT` (only color is flat, UV stays interpolated).
6. Texture failures include overlapping channel masks, short pitches, unsupported formats and dimensions, missing Unlock calls, stale uploads after a failed bind, bad XRGB alpha and lost reciprocal W during clipping. RGB565 rows can have padding. A failed SetTexture must preserve the previous live texture.
7. **D3D7 conversion & validation failures:** silently accepting unsupported states/clears/viewports, inverted Y-down screen-space culling sign, unflipped odd triangle-strip winding, wrong triangle-fan flat-shading provoking vertex, NaN/Inf/out-of-range coordinates overflowing backend `G9_POINT_BIAS` (`131072 / 16 = 8192`), or partial drawing on mid-batch bad index/vertex.
8. **Win9x windowed presentation failure:** `CW_USEDEFAULT` placing a `320x240` window partly off-screen on a `640x480` VGA desktop (avoided by placing at `(32, 32)`).

## Fixed Sanitized COM1 Markers (`DXDEMO.EXE`)

`DXDEMO.EXE` writes only fixed constant ASCII strings to COM1 (`0x3F8`) — no
paths, usernames, machine strings, memory addresses, or audio:

- `[G9D3D] start`
- `[G9D3D] com pass` / `[G9D3D] com fail`
- `[G9D3D] validation pass` / `[G9D3D] validation fail`
- `[G9D3D] draw pass` / `[G9D3D] draw fail`
- `[G9D3D] pixels pass` / `[G9D3D] pixels fail`
- `[G9D3D] present pass` / `[G9D3D] present fail`
- `[G9D3D] lifecycle pass` / `[G9D3D] lifecycle fail`
- `[G9D3D] create fail` (only if `G9D3DCreateDevice7` fails)
- `[G9D3D] PASS` / `[G9D3D] FAIL`
- `[G9D3D] done`

Pass `/hold` on the command line to keep the rendered `320x240` window open for
~2 seconds for visual inspection; default invocation presents, verifies, and
exits immediately with exit code `0` (pass) or `1` (fail).

## Repeatable Build and Verification

Cross-build and binary/ABI verification on host:

```sh
make -C drivers/graphics/d3d clean
make -C drivers/graphics/d3d verify
```

`make verify` checks both `../build/G9XD3D.DLL` and `../build/DXDEMO.EXE` for:
- `pei-i386` PE32 format, non-zero `BaseOfData`, OS/subsystem version `4.0`, Windows GUI subsystem
- zero CRT / runtime imports (`G9XD3D.DLL` imports only `G9XGPU.DLL` and `KERNEL32.dll`; `DXDEMO.EXE` imports only `G9XD3D.DLL`, `GDI32.dll`, `KERNEL32.dll`, `USER32.dll`)
- undecorated export names and `.reloc` presence on `G9XD3D.DLL`, matching stdcall import library `../build/libg9xd3d.a`
- zero non-i486 instructions in full disassembly

### Historical verification record

- **Type:** Cross-build and static PE32/ABI/ISA verification only (no host Win32 emulation or on-device Win9x guest run performed in this step).
- **Glass9x base commit:** `7c1274bccf85fdd37fe1ea69e6e5f9a14993b91a`
- **Target OS / architecture:** Windows 95 / Windows 98 SE / Windows Me (`Win32 PE32`, subsystem `4.0`, Intel `i486`)
- **Compiler:** `i686-w64-mingw32-gcc (GCC) 16.2.0` (`-march=i486 -mtune=i486 -mno-sse -mno-mmx -nostdlib`)
- **On-device / guest E2E step:** Copy `G9XGPU.DLL`, `G9XD3D.DLL`, and `DXDEMO.EXE` into the same directory on a disposable Win95/98SE/Me G9R1 guest image, run `DXDEMO.EXE`, and verify COM1 emits `[G9D3D] com pass`, `[G9D3D] validation pass`, `[G9D3D] draw pass`, `[G9D3D] pixels pass`, `[G9D3D] present pass`, `[G9D3D] lifecycle pass`, `[G9D3D] PASS`, `[G9D3D] done` with exit code `0`.
