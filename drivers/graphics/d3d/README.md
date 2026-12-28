# Glass9x Direct3D 7 Converter (`G9XD3D.DLL` and `DXDEMO.EXE`)

Original Win32 i486 Direct3D 7 fixed-function XYZ and pretransformed (TL) vertex
converter for Windows 95, Windows 98 SE, and Windows Me. Does not replace any
system DirectX DLL and does not reuse third-party display drivers.

## Scope

- **Converter DLL:** `../build/G9XD3D.DLL` (import library `../build/libg9xd3d.a`)
- **Demo / E2E verification client:** `../build/DXDEMO.EXE`
- **Backend dependency:** `#include "../g9xgpu.h"`, linked against `../build/libg9xgpu.a` (`G9XGPU.DLL`, cdecl)
- **Context limits:** one active `IDirect3DDevice7` per process, max `640x480`, 32-bit color target (`0xFFRRGGBB`), 16-bit depth buffer with `ZBIAS` (`0..16`), all eight Z and alpha comparisons, opaque (`ONE/ZERO`), source alpha (`SRCALPHA/INVSRCALPHA`, `BOTHSRCALPHA`), additive (`ONE/ONE`), lightmap (`ZERO/SRCCOLOR`, `DESTCOLOR/ZERO`, `ZERO/INVSRCCOLOR`), and depth-only (`ZERO/ONE` without alpha test) blending, single-stage point or linear textures up to `256x256` with COM mipmap chains (`D3DTFP_NONE`/`D3DTFP_POINT`, `MAXMIPLEVEL`, `MIPMAPLODBIAS`), up to 8 UV sets with camera-space texgen and `TEXTURE0` 2D transforms, up to 6 world-space user clip planes, 32 light definition slots (max 8 active), `D3DFOG_LINEAR`/`EXP`/`EXP2` + `RANGEFOGENABLE` vertex fog, StateBlocks, `Load`, and `ComputeSphereVisibility`; no stencil buffer, no table fog, no trilinear mip filtering, no hardware T&L, no audio.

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
  - Pretransformed `XYZRHW` vertices and `XYZ` layouts with optional normal, diffuse/specular colors (`D3DLVERTEX` included), and `0..8` 2D texture coordinate sets (`D3DFVF_TEX0..D3DFVF_TEX8`). For unlit geometry, disable lighting. Lit XYZ vertices require normals.
    The software vertex stage applies inverse-transpose world normals,
    material emission, ambient color, `D3DMCS_MATERIAL`/`COLOR1`/`COLOR2`, and
    up to 8 simultaneously enabled directional, point, or spot lights (out of
    32 definable slots) before clipping. Specular lighting highlights remain
    unsupported. The software transform stage applies world, view, and
    projection, clips to the 6-plane D3D frustum plus up to 6 active world-space
    user clip planes (`SetClipPlane`/`GetClipPlane`/`CLIPPLANEENABLE`), and maps
    through the current viewport.
  - Backend dispatch: when state is default (no depth test, no alpha blend, no active texture, no fog, no Z bias), calls legacy `g9_triangle()` unchanged; otherwise calls `g9_triangle_ex()` / `g9_triangle_fx()` with exact `G9_*` flags
  - Validation: atomic pre-pass before rasterization rejecting out-of-scene draws, invalid flags, invalid FVFs (`D3DERR_INVALIDVERTEXFORMAT`), unsupported line/point primitives (`DDERR_UNSUPPORTED`), invalid/unsupported texture-stage combinations, out-of-range vertex/index counts, out-of-bounds indices, NaN/Inf, `|sx|,|sy| > 8191`, `sz` outside `[0,1]`, `rhw <= 0`, and (when texturing is active) `tu`/`tv` outside `[-32, 32]` or non-finite
- The device accepts in-bounds subviewports. `WORLD`, `VIEW`, `PROJECTION`, and `TEXTURE0` support `SetTransform`, `GetTransform`, and `MultiplyTransform`. The public `DXGAME` client checks multiplication order, perspective, clipping, and target readback.
- Textures (`SetTexture` / `GetTexture` / `SetTextureStageState` / `GetTextureStageState` / `Load`):
  - Single stage (`stage == 0`; `stage 1..7` rejects `SetTexture` and non-`DISABLE` stage ops with `DDERR_UNSUPPORTED`, `stage >= 8` returns `DDERR_INVALIDPARAMS`)
  - Accepts `IDirectDrawSurface7` textures via COM `GetSurfaceDesc` and `Lock`/`Unlock`, supporting `R5G6B5`, 16-bit `A1R5G5B5`/`X1R5G5B5`/`A4R4G4B4`, and 32-bit `A8R8G8B8`/`X8R8G8B8` (and byte-order `A8B8G8R8`/`X8B8G8R8`) up to `256x256` (respecting `lPitch`, forcing alpha `0xFF` for XRGB/X1R5G5B5, upholding COM `AddRef`/`Release` including self-rebind safety, and uploading via `g9_texture`). `EnumTextureFormats` enumerates only the 3 formats currently creatable by `DDRAW.DLL` (`A8R8G8B8`, `X8R8G8B8`, `R5G6B5`) so games never attempt unsupported DDraw surface creation.
  - Mipmaps: when a texture carries `DDSCAPS_MIPMAP` or `dwMipMapCount > 1`, `SetTexture` walks attached levels via COM `IDirectDrawSurface7::GetAttachedSurface` (`DDSCAPS_TEXTURE | DDSCAPS_MIPMAP`, with `DDSCAPS2_MIPMAPSUBLEVEL` fallback on level 1), validating halving dimensions, matching pixel format, non-cyclic pointers, and declared mip count into ping-pong `.bss` banks (preserving the prior live texture atomically on any failure). Supports `D3DTSS_MIPFILTER` = `D3DTFP_NONE` / `D3DTFP_POINT` (rejects trilinear `D3DTFP_LINEAR` with `DDERR_UNSUPPORTED`), `D3DTSS_MAXMIPLEVEL`, and `D3DTSS_MIPMAPLODBIAS` (plus legacy `D3DRENDERSTATE_MIPMAPLODBIAS`), selecting the nearest mip level per triangle from `g9_footprint2` and uploading lazily to `G9XGPU` only when the active level changes.
  - Stage 0 ops: `D3DTOP_DISABLE`, `D3DTOP_SELECTARG1`, `D3DTOP_SELECTARG2`, `D3DTOP_MODULATE` over `D3DTA_TEXTURE`, `D3DTA_DIFFUSE`, `D3DTA_CURRENT`, `D3DTA_TFACTOR` (`D3DRENDERSTATE_TEXTUREFACTOR`), plus `D3DTA_COMPLEMENT` and `D3DTA_ALPHAREPLICATE` on non-texture arguments (including untextured `TFACTOR` draws). Texture modifiers, `MODULATE(TEX, TEX)`, `MODULATE(DIFFUSE, DIFFUSE)`, and RGBA texture alpha discard remain honestly rejected.
  - Addressing: independent `D3DTSS_ADDRESSU` / `D3DTSS_ADDRESSV` (and combined `D3DTSS_ADDRESS`) supporting `D3DTADDRESS_WRAP` (`G9_REPEAT_U`/`G9_REPEAT_V`, default) and `D3DTADDRESS_CLAMP`.
  - Filtering, UVs, and texgen: stage 0 accepts point and linear minification/magnification, `D3DTSS_TEXCOORDINDEX` passthru `0..7` or camera-space `CAMERASPACEPOSITION` / `CAMERASPACENORMAL` (inverse-transpose of `W*V`) / `CAMERASPACEREFLECTIONVECTOR`, and `D3DTSS_TEXTURETRANSFORMFLAGS` = `D3DTTFF_DISABLE` / `D3DTTFF_COUNT2` with `D3DTRANSFORMSTATE_TEXTURE0` (rejecting `D3DTTFF_PROJECTED` with `DDERR_UNSUPPORTED`). Strided draws validate `textureCoords[uv_idx]` only when stage 0 actively reads that passthru stream, preserving `QUALITY.EXE`'s `D3DFVF_TEX2` fallback.
  - `Load`: copies matching-format regions (full surface, subrects, `POINT` destination offset, self-copy overlap, and full mipmap chains) via COM `GetSurfaceDesc`/`Lock`/`Unlock`/`GetAttachedSurface`, automatically refreshing `dev->tex0` when the bound texture or one of its mip sublevels is updated.
- Render states (`SetRenderState` / `GetRenderState`):
  - Cull mode, flat and Gouraud shading, solid fill, clipping, depth testing, depth writes, and `D3DRENDERSTATE_ZBIAS` (`0..16`, `D3DPRASTERCAPS_ZBIAS`). All eight depth comparisons operate on 16-bit Z. A matching D16 surface can be attached to the current target while the device is idle. The lab checks that an in-scene attachment fails.
  - Alpha testing supports all eight comparisons with an 8-bit reference. Blending supports `ONE/ZERO`, `SRCALPHA/INVSRCALPHA`, `BOTHSRCALPHA`, `ONE/ONE`, `ZERO/SRCCOLOR`, `DESTCOLOR/ZERO`, `ZERO/INVSRCCOLOR`, and depth-only `ZERO/ONE` (rejected when `ALPHATESTENABLE == TRUE`). Unsupported combinations fail at validation or draw.
  - Perspective correction defaults on. `TEXTUREPERSPECTIVE` can disable it.
  - Legacy D3D6 aliases: `TEXTUREMAG`, `TEXTUREMIN` (`NEAREST`/`LINEAR`/`MIPNEAREST`/`MIPLINEAR`; rejects `LINEARMIPNEAREST`/`LINEARMIPLINEAR`), `TEXTUREMAPBLEND` (`DECAL`/`COPY`/`MODULATE`/`MODULATEALPHA`), `MIPMAPLODBIAS`, `ANISOTROPY` (`1`), `SUBPIXEL` (`TRUE`), `ROP2` (`R2_COPYPEN`), `PLANEMASK` (`0xFFFFFFFF`), `MONOENABLE` (`FALSE`), `WRAPU`/`WRAPV` (`FALSE`).
  - Fog: TL vertices and `D3DLVERTEX` / `XYZ | SPECULAR` vertices supply fog in specular alpha when `FOGVERTEXMODE == NONE`; untransformed `XYZ` vertices support `D3DFOG_LINEAR`, `D3DFOG_EXP`, `D3DFOG_EXP2`, `FOGDENSITY`, `RANGEFOGENABLE` (Euclidean eye distance), and `D3DSHADE_FLAT` provoking-vertex fog preserved through clipping (`D3DPRASTERCAPS_FOGVERTEX | FOGRANGE`, `D3DPSHADECAPS_FOGFLAT | FOGGOURAUD`). The GPU applies fog to RGB after texturing and before blending. Table fog (`D3DPRASTERCAPS_FOGTABLE`), specular lighting, and stencil remain honestly unsupported.
  - `SetMaterial` and `GetMaterial` store and retrieve the fixed-function material.
    `SetLight`, `GetLight`, `LightEnable` and `GetLightEnable` manage 32
    definable light slots with up to 8 simultaneously active lights. The stage
    supports normal normalization, global ambient color, and selection between
    material, diffuse (`COLOR1`), and specular (`COLOR2`) vertex colors for
    diffuse, ambient, and emissive inputs. See [the lighting stage](g9xd3d_lighting.h).
  - StateBlocks (`BeginStateBlock`, `EndStateBlock`, `CreateStateBlock` for `D3DSBT_ALL`/`PIXELSTATE`/`VERTEXSTATE`, `ApplyStateBlock`, `CaptureStateBlock`, `DeleteStateBlock`): static 16-slot `.bss` pool (zero heap allocations / zero new Win32 imports) tracking render states, stage-0 TSS, stage-0 texture (with COM refcount management), transforms, viewport, material, 32 lights + enables, and 6 clip planes. See [the stateblock module](g9xd3d_stateblock.h).
  - `ComputeSphereVisibility`: tests model-space bounding spheres against the 6 frustum planes derived from `W*V*P` and active world-space user clip planes.
  - Some inactive default values succeed for compatibility. Enabling an
    unsupported effect fails.

Explicitly unsupported entry points (return `DDERR_UNSUPPORTED`):
- `GetDirect3D`, `SetRenderTarget`, `GetRenderTarget`, `PreLoad`, `SetClipStatus`, `GetClipStatus`, `DrawPrimitiveVB`, `DrawIndexedPrimitiveVB`, `GetInfo`.

## Failure Modes Analyzed Before Implementation

1. **PE32 / Win95 loader failures:** zero `BaseOfData` (prevented via non-zero `.data` anchor), subsystem/OS version > 4.0, accidental CRT imports or compiler-synthesized `memset`/`memcpy`/`__chkstk_ms` (avoided by placing the `256x256` texture upload scratch buffer in `.bss` rather than on the stack), non-i486 opcodes (`cmov*`, `fcomi*`, MMX/SSE, `cpuid`, `rdtsc`), missing `.reloc` on DLL, or decorated `@N` stdcall export names.
2. **COM / x86 stdcall ABI failures:** vtable slot drift on `IDirect3DDevice7` or `IDirectDrawSurface7`, wrong stack cleanup on unsupported stubs, `QueryInterface` failing to zero `*ppvObject` or `AddRef`, `GetTexture` forgetting `AddRef` on non-NULL out-pointer, `SetTexture(0, same_surface)` releasing before `AddRef` (use-after-free when refcount is 1), leaking a bound texture on final `IDirect3DDevice7::Release`, Win95 `InterlockedIncrement` sign-only return value quirk (avoided via i486 `lock xaddl`), or calling external COM `Release` under loader lock in `DllMain`.
3. **Default-state & legacy ABI regressions:** changing exported DLL names/ordinals, routing default untextured/unblended/no-Z draws through `g9_triangle_ex` instead of `g9_triangle`, activating `G9_ZWRITE` when `ZENABLE == D3DZB_FALSE`, emitting extra GPU draws or COM1 markers in default `DXDEMO.EXE` (breaking the exact 6-draw AGX verification sequence), or losing opaque `0xFF` alpha for `RGB_MAKE(r,g,b)` (`0x00RRGGBB`) vertices when blending is disabled.
4. **Depth clear & Z test/write failures:** partial clear when `D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER` is given NaN or out-of-`[0,1]` `z` (prevented by validating `z` before invoking `g9_clear`), confusing D3D7 default `D3DCMP_LESSEQUAL` with G9 backend default `LESS` (must set `G9_LEQUAL` when `z_func == D3DCMP_LESSEQUAL`), accepting unsupported `D3DZB_USEW` or out-of-range comparison values, or omitting `D3DPMISCCAPS_MASKZ` / `D3DPRASTERCAPS_ZTEST` / `DDBD_16` from `GetCaps`.
5. **Alpha blending & texture stage alpha mismatches:** accepting unsupported blend pairs or `ZERO/ONE` with active alpha test (which cannot discard depth without color write on G9R1), losing vertex alpha when `ALPHABLENDENABLE == TRUE`, failing to preserve `texA` under D3D7 default `COLOROP = MODULATE, ALPHAOP = SELECTARG1(TEXTURE)` when diffuse color has zero alpha (resolved by forcing vertex alpha `0xFF` in modulate mode so `texA * 1 = texA`), silently producing wrong alpha when an RGBA texture is paired with `ALPHAOP = SELECTARG2(DIFFUSE)` while blending (rejected in `ValidateDevice` and `Draw*Primitive`), or flattening `tu`/`tv` under `D3DSHADE_FLAT` (only color and fog are flat; UV stays interpolated).
6. **Texture, mipmap, and `Load` failures:** overlapping channel masks, short pitches, unsupported formats/dimensions, missing `Unlock` calls, cyclic or incomplete `DDSCAPS_MIPMAP` attachment chains, stale uploads after a failed bind (prevented via ping-pong `.bss` mip banks so failed `SetTexture` preserves the previous live texture atomically), bad XRGB/X1R5G5B5 alpha, overlapping self-copy in `Load`, stale bound texture after sublevel `Load`, or lost reciprocal W during clipping.
7. **D3D7 conversion, fog, texgen, clip-plane, and StateBlock failures:** silently accepting unsupported states/clears/viewports, inverted Y-down screen-space culling sign, unflipped odd triangle-strip winding, wrong triangle-fan flat-shading provoking vertex, losing flat-shaded fog across polygon clipping, NaN/Inf/out-of-range coordinates overflowing backend `G9_POINT_BIAS` (`131072 / 16 = 8192`), partial drawing on mid-batch bad index/vertex, leaking COM texture refs held in StateBlocks on device `Release`, or calling external COM `Release` under loader lock in `DllMain`.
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
~2 seconds for visual inspection, or `/ext` to run the opt-in extended E2E
suite (depth test/write, alpha blending, padded RGBA/XRGB textures, 3-level
COM mipmap chains + `MIPMAPLODBIAS` + `MAXMIPLEVEL` + cyclic/incomplete chain
rejection + `Load`, 16-bit `A4R4G4B4`/`A1R5G5B5` decoding, `TEXTUREFACTOR`,
`BOTHSRCALPHA`, `EXP` + `RANGEFOGENABLE` vertex fog, user clip plane,
`ComputeSphereVisibility`, and StateBlocks). Default invocation emits the exact
6 legacy `g9_triangle` draws and unchanged COM1 markers, presents, verifies,
and exits with exit code `0` (pass) or `1` (fail).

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

### Verification record

- **Type:** Private temp-archive Win32 i486 cross-build + static PE32/ABI/ISA/IAT/stack verification AND host native `clang -fsanitize=address,undefined` E2E against the real `g9xd3d.c` + `drivers/graphics/raster.h` (`G9Raster`). No physical J516c or Windows 95 OSR2 / 98 SE / Me guest execution was performed by the implementation step (deferred to the physical J516c harness).
- **Target OS / architecture:** Windows 95 / Windows 98 SE / Windows Me (`Win32 PE32`, subsystem `4.0`, Intel `i486`)
- **Compiler:** `i686-w64-mingw32-gcc` (`-march=i486 -mtune=i486 -mno-sse -mno-mmx -nostdlib`)
- **Verified binaries (private temp build):**
  - `G9XD3D.DLL`: `50,176` bytes, SHA-256 `589fb8d79c69f82bd61fbfff328e4bdee89a75fff5c3fbb26f565a19540d8095`, `BaseOfData=0x0000c000`, max stack `628` bytes, imports strictly `G9XGPU.DLL` (11 symbols) and `KERNEL32.dll` (`DisableThreadLibraryCalls`).
  - `DXDEMO.EXE`: `26,112` bytes, SHA-256 `f7348d707970b4ff8ce0b4bf4606cfff85daa23c847754425b6fbf4d1d84b881`, `BaseOfData=0x00007000`, max stack `1020` bytes, imports strictly `G9XD3D.DLL` (3 symbols), `GDI32.dll`, `KERNEL32.dll`, `USER32.dll`.
- **On-device / guest E2E step:** Copy `G9XGPU.DLL`, `G9XD3D.DLL`, and `DXDEMO.EXE` into the same directory on a disposable Win95/98SE/Me G9R1 guest image, run `DXDEMO.EXE` (default 6-draw protocol) and optionally `DXDEMO.EXE /ext`, and verify COM1 emits `[G9D3D] com pass`, `[G9D3D] validation pass`, `[G9D3D] draw pass`, `[G9D3D] pixels pass`, `[G9D3D] present pass`, `[G9D3D] lifecycle pass`, `[G9D3D] PASS`, `[G9D3D] done` with exit code `0`.
