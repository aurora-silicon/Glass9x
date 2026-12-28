# Glass9x G9XGL (`G9XGL.DLL` & `GLDEMO.EXE`)

Original app-local Win32 i486 OpenGL 1.1-style fixed-function frontend for Windows 95, 98, 98 SE, and Me, dynamically backed by Glass9x's shared `G9XGPU.DLL` backend (`../g9xgpu.h`, `../build/libg9xgpu.a`).

- Link an app-local client against `../build/libg9xgl.a` (and place `G9XGL.DLL` and `G9XGPU.DLL` beside it), or compile `g9xgl.c` into the sibling app-local `../compat/` `OPENGL32.DLL` wrapper beside `G9XGPU.DLL`. Keep the system OpenGL installation intact.
- **Win9x i486 PE32, no CRT**: Built freestanding (`-nostdlib`, `-march=i486 -mtune=i486 -mno-sse -mno-mmx`, PE subsystem `4.0`, non-zero `BaseOfData`) with zero CRT (`msvcrt`/`ucrt`), zero `libm`, zero `libgcc`, and zero `OPENGL32.DLL` dependencies.

## Files & Build Outputs

Source directory (`drivers/graphics/gl/`):
- `g9xgl.h` — Public app-local header (`<GL/gl.h>` compatible + WGL pixel-format/swap and offscreen helpers).
- `g9xgl.def` — Win32 `__stdcall` export table (emits undecorated DLL export names via `--kill-at` and `@N` stdcall import library via `dlltool --kill-at`).
- `g9xgl.c` — `G9XGL.DLL` implementation dynamically linking `G9XGPU.DLL` (also compiled directly into `../compat/` `OPENGL32.DLL`).
- `gldemo.c` — Independent illustrative E2E client (`GLDEMO.EXE`) dynamically linking `G9XGL.DLL` and `G9XGPU.DLL`.
- `FAILURE-MODES.md` — Pre-implementation failure mode analysis for fixed-function texture, depth, blend, and GDI interop.
- `Makefile` — Self-contained cross-build and PE32/ABI/i486 verifier.

Build artifacts produced under `../build/`:
- `../build/G9XGL.DLL` — App-local Win32 i486 GL 1.1 frontend DLL (128 undecorated exports).
- `../build/libg9xgl.a` — MinGW-w64 stdcall import library for `G9XGL.DLL`.
- `../build/GLDEMO.EXE` — Independent E2E client executable.

## Supported Fixed-Function Subset

- **WGL context, GDI pixel-format interop & presentation**:
  - `wglChoosePixelFormat`, `wglDescribePixelFormat`, `wglGetPixelFormat`, `wglSetPixelFormat` (1 RGBA 24-bit color / 16-bit depth / 0-bit alpha / 0-bit stencil format).
  - Standard Win9x GDI interop: if an EXE chose and set a pixel format through `GDI32!ChoosePixelFormat` / `SetPixelFormat` without calling `wglSetPixelFormat`, `wglCreateContext(hdc)` queries `GDI32!GetPixelFormat(hdc)` and `GDI32!DescribePixelFormat(...)` (with a reentrancy guard so Win9x `GDI32` <-> app-local `OPENGL32.DLL` forwarding cannot recurse) to detect `PFD_DOUBLEBUFFER`, and `wglGetPixelFormat(hdc)` falls back to `GDI32!GetPixelFormat(hdc)`.
  - `wglCreateContext` (sizes surface from Window DC via `WindowFromDC`+`GetClientRect` or bitmap/DIB DC via `GetCurrentObject`+`GetObjectA`, backed by `g9_begin(w, h)`).
  - `wglMakeCurrent`, `wglDeleteContext` (frees texture storage and calls `g9_end()`), `wglGetCurrentContext`, `wglGetCurrentDC`, `wglSwapBuffers` (calls `g9_present(hdc, 0, 0)`), `wglGetProcAddress` (returns `NULL`).
  - App-local helpers: `g9glCreateOffscreenContext(width, height)` and `g9glPresentOverlay()` (calls `g9_present(NULL, 0, 0)`).
- **Viewport, scissor, clear, flush, readback**:
  - `glViewport`, `glDepthRange`, `glScissor`, `glClearColor`, `glClearDepth` (default `1.0`), `glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT)`:
    - Unscissored (or full-surface) clears call `g9_clear()` and `g9_depth_clear()` (depth clear obeys `glDepthMask`).
    - Scissored color-only clears use legacy `g9_triangle()`; scissored color+depth clears use `g9_triangle_ex(..., G9_ZWRITE)`; scissored depth-only clears use `g9_triangle_ex(..., G9_ZWRITE | G9_BLEND)` with `alpha = 0` to preserve existing RGB bit-for-bit while clearing depth inside the scissor box.
  - `glFlush`, `glFinish` (presents on single-buffered contexts when an `HDC` is bound).
  - `glPixelStorei(GL_PACK_ALIGNMENT | GL_UNPACK_ALIGNMENT, 1|2|4|8)` and `glReadPixels` (`GL_RGB`, `GL_RGBA`, `GL_BGR_EXT`, `GL_BGRA_EXT` with `GL_UNSIGNED_BYTE`), converting OpenGL bottom-left rows `(x, y)` to backend top-left `(x, fb_height - 1 - y)` via `g9_read`.
- **16-bit depth testing (`G9_ZTEST`, `G9_ZWRITE`, `G9_LEQUAL`)**:
  - `glEnable`/`glDisable`/`glIsEnabled(GL_DEPTH_TEST)`, `glDepthFunc` (all eight comparisons, default `GL_LESS`), `glDepthMask(GL_TRUE | GL_FALSE)` (default `GL_TRUE`), `glClearDepth`, `glDepthRange`.
  - When `GL_DEPTH_TEST` is disabled, neither depth testing nor depth writes occur regardless of `glDepthMask`.
- **Alpha blending (`G9_BLEND`)**:
  - `glEnable`/`glDisable`/`glIsEnabled(GL_BLEND)`, `glBlendFunc(GL_ONE, GL_ZERO)` (GL 1.1 default, exact opaque overwrite), additive ONE/ONE, lightmap ZERO/ONE_MINUS_SRC_COLOR and `glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)` (hardware `G9_BLEND`).
  - Full 8-bit vertex alpha (`glColor4*`) is preserved and interpolated on extended draws (`g9_triangle_ex`), modulating texture alpha under `GL_MODULATE`.
- **2D fixed-function textures (`G9_TEX`, `G9_REPLACE`, `G9_REPEAT_U`, `G9_REPEAT_V`)**:
  - `glEnable`/`glDisable`/`glIsEnabled(GL_TEXTURE_2D)`, `glGenTextures`, `glDeleteTextures`, `glBindTexture`, `glIsTexture` (up to 2,047 named texture objects plus default object `0`, with a shared 32 MiB image budget, lazy backend sync via `g9_texture()`).
  - `glTexImage2D` and `glTexSubImage2D` (`border = 0`, up to 131,072 texels per level and 1,024 on one axis at level zero, `GL_UNSIGNED_BYTE` with `GL_RGBA`, `GL_RGB`, `GL_BGRA_EXT`, `GL_BGR_EXT`, `GL_LUMINANCE`, `GL_LUMINANCE_ALPHA`, `GL_ALPHA`, respecting `GL_UNPACK_ALIGNMENT`).
  - `glTexParameter{i,f,iv,fv}` & `glGetTexParameter{iv,fv}`: `GL_TEXTURE_MIN_FILTER` / `GL_TEXTURE_MAG_FILTER` (point or linear, plus nearest-level mip selection for minification), `GL_TEXTURE_WRAP_S` / `GL_TEXTURE_WRAP_T` (`GL_REPEAT` default, `GL_CLAMP`, `GL_CLAMP_TO_EDGE`).
  - `glTexEnvi`/`glTexEnvf`/`glTexEnviv`/`glTexEnvfv` & `glGetTexEnv{iv,fv}`: `GL_TEXTURE_ENV` / `GL_TEXTURE_ENV_MODE` supporting `GL_MODULATE` (default) and `GL_REPLACE`.
  - `glTexCoord2{f,fv,d,dv,i,iv,s,sv}`: normalized perspective-correct triangle UVs interpolated through 6-plane homogeneous frustum clipping and 2D screen/scissor clipping; out-of-range `[-32, 32]` UVs under `GL_REPEAT` with per-triangle span `<= 64` are shifted by an exact common integer before `g9_triangle_ex`.
  - Incomplete textures (enabled `GL_TEXTURE_2D` with no image uploaded to the bound object) draw untextured without error per OpenGL 1.1.
- **Immediate-mode triangle geometry, matrices & legacy fast path**:
  - `glBegin` / `glEnd` supporting `GL_TRIANGLES`, `GL_TRIANGLE_STRIP` (alternating winding parity), `GL_TRIANGLE_FAN`, `GL_QUADS`, `GL_QUAD_STRIP`, `GL_POLYGON`.
  - `glColor{3,4}{f,fv,d,dv,ub,ubv}`, `glVertex{2,3,4}{f,fv,d,dv}`, `glVertex{2,3}{i,iv,s,sv}`, `glShadeModel(GL_SMOOTH | GL_FLAT)`.
  - Homogeneous 6-plane frustum clipping (near plane clipped first to eliminate `w <= 0`), OpenGL y-up face culling (`GL_CULL_FACE`, `glCullFace`, `glFrontFace`), 2D framebuffer/scissor clipping, and top-left pixel-boundary transform (`y_g9 = fb_height - y_gl`, `z` clamped to `[0, 1]`).
  - Draws with no active depth, blend, or texture state (`flags == 0`) continue to call legacy `g9_triangle()`, preserving the existing `G9_DRAW` packet path and `GLDEMO.EXE` behavior.
  - Fixed-function `GL_MODELVIEW` (32 deep) and `GL_PROJECTION` (8 deep) matrix stacks (`glLoadIdentity`, `glLoadMatrix{f,d}`, `glMultMatrix{f,d}`, `glPushMatrix`, `glPopMatrix`, `glTranslate*`, `glScale*`, `glRotate*`, `glOrtho`, `glFrustum`).
- **State, errors & queries**:
  - `glGetError` (first-error latching), `glHint`, `glPolygonMode(..., GL_FILL)`, `glGetString` (`GL_EXTENSIONS = "GL_EXT_bgra"`), `glGetIntegerv`, `glGetFloatv`, `glGetBooleanv` (including `GL_DEPTH_BITS = 16`, `GL_MAX_TEXTURE_SIZE = 256`, `GL_DEPTH_TEST`, `GL_DEPTH_WRITEMASK`, `GL_DEPTH_FUNC`, `GL_DEPTH_CLEAR_VALUE`, `GL_BLEND`, `GL_BLEND_SRC`, `GL_BLEND_DST`, `GL_TEXTURE_2D`, `GL_TEXTURE_BINDING_2D`, `GL_CURRENT_TEXTURE_COORDS`, `GL_UNPACK_ALIGNMENT`).

## Game paths

The standard import DLL and app-local DLL share the same implementation.
The [public client](../../../tools/win9x/lab/glgame.c) exercises interleaved
arrays, indexed draws, raster and attribute state, and readback. The
[lighting](lighting.h) and [array](arrays.h) implementations run before
the same clipping and fragment path as immediate-mode geometry. Named
textures occupy up to 2,047 slots plus texture zero. The image storage
budget is 32 MiB per context. The alpha comparison uses the post-texture
8-bit alpha and runs before any depth write.

## Explicit Limitations & Unsupported Handling

Matches backend limits (`width <= 640`, `height <= 480`, single context per process, 16-bit depth, opaque framebuffer alpha `0xFF`, textures up to 131,072 texels with UV in `[-32, 32]`):

| Feature / Request | Behavior / Limitation |
|---|---|
| Second concurrent `wglCreateContext` / `g9glCreateOffscreenContext` | Returns `NULL`, `SetLastError(ERROR_BUSY)` |
| Surface `width == 0`, `height == 0`, `width > 640`, or `height > 480` | Context creation returns `NULL` (`ERROR_INVALID_PARAMETER`) |
| Texture sampling & projection | Point and bilinear triangle samples, perspective correction, repeat or edge clamp. The guaranteed square size is 256 × 256. |
| Texture filtering / mipmaps / borders | GL_NEAREST_MIPMAP_NEAREST and GL_LINEAR_MIPMAP_NEAREST select a supplied level per triangle. Incomplete chains disable texturing. Trilinear filtering and nonzero borders remain unsupported. |
| Texture UV span | Triangles with UV outside `[-32, 32]` that cannot be shifted by an integer (`REPEAT`, span `> 64`) or clamped outside `[0, 1]` (`CLAMP`) fail `g9_triangle_ex` with `GL_INVALID_OPERATION` |
| `GL_REPLACE` + `GL_RGB` texture + `GL_BLEND` | Backend `G9_REPLACE` uses texel alpha (`0xFF` for `GL_RGB`) rather than OpenGL 1.1's vertex alpha `Af`; use `GL_RGBA` textures or `GL_MODULATE` when blending with vertex alpha |
| `GL_TEXTURE_ENV_MODE` other than `GL_MODULATE` / `GL_REPLACE` | `GL_DECAL`, `GL_BLEND`, `GL_TEXTURE_ENV_COLOR` record `GL_INVALID_OPERATION` |
| Depth comparison | All eight comparisons operate on 16-bit Z. Reversed depth ranges are supported. |
| Blending | ONE/ZERO, SRC_ALPHA/ONE_MINUS_SRC_ALPHA, ONE/ONE and ZERO/ONE_MINUS_SRC_COLOR. Other valid pairs return `GL_INVALID_OPERATION`. |
| Destination alpha (`GL_ALPHA_BITS`) | Framebuffer stores opaque `0xFFRRGGBB` (`GL_ALPHA_BITS = 0`) |
| `GL_TEXTURE` matrix stack | `glMatrixMode(GL_TEXTURE)` records `GL_INVALID_OPERATION` |
| `glEnable` on unsupported caps (`GL_STENCIL_TEST`, `GL_DITHER`, `GL_TEXTURE_1D`, etc.) | Records `GL_INVALID_OPERATION`; `glIsEnabled` stays `GL_FALSE`; `glDisable` is a benign no-op |
| `glClear` with `GL_STENCIL_BUFFER_BIT` or `GL_ACCUM_BUFFER_BIT` | Records `GL_INVALID_OPERATION` (unknown bits record `GL_INVALID_VALUE`) |
| Aliased points and lines | Rounded raster sizes 1 through 8 and major-axis line stepping. Stipple counts advance through scissor rejection. Exact diamond-exit coverage is unverified. |
| `glPolygonMode` with `GL_LINE` or `GL_POINT` | Records `GL_INVALID_OPERATION` |
| Display lists | Unsupported. Calls record `GL_INVALID_OPERATION`. |
| Unknown enum values / invalid `glBegin` nesting | Record `GL_INVALID_ENUM` / `GL_INVALID_OPERATION` without corrupting state |

## How to Build & Exercise

### 1. Host Cross-Build & Static PE32/ABI/i486 Verification

Prerequisite: `../g9xgpu.h` and `../build/libg9xgpu.a` from `drivers/graphics/`, plus `i686-w64-mingw32-gcc`, `i686-w64-mingw32-dlltool`, `i686-w64-mingw32-objdump`, and `i686-w64-mingw32-nm`.

```sh
make -C drivers/graphics/gl clean verify
```

This builds `../build/G9XGL.DLL`, `../build/libg9xgl.a`, and `../build/GLDEMO.EXE`, then verifies PE32 subsystem/OS versions `4.0`, non-zero `BaseOfData`, exact import allowlists (`G9XGPU.DLL`, `GDI32.dll`, `KERNEL32.dll`, `USER32.dll`), undecorated DLL export names, stdcall import library thunks, absence of port I/O in `G9XGL.DLL`, and strict i486-only instructions.

### 2. Exercising on a Win9x Guest (App-Local `GLDEMO.EXE`)

Stage `G9XGPU.DLL`, `G9XGL.DLL`, and `GLDEMO.EXE` together in the same directory on a Windows 95/98SE/Me guest with the Glass9x G9R1 backend active, then run:

```bat
GLDEMO.EXE
```

Optional flags:
- `GLDEMO.EXE /nomarkers` — Suppress COM1 `0x3F8` markers on Windows 9x.
- `GLDEMO.EXE /show` — After passing the automated DIBSection E2E probe, open a `320x240` Win32 window displaying the RGB-interpolated triangle (`ESC` or close to exit).

`GLDEMO.EXE` verifies pixel format (`cColorBits = 24`, `cDepthBits = 16`), `GL_DEPTH_BITS = 16`, `GL_MAX_TEXTURE_SIZE = 256`, depth/blend/texture state toggles and unsupported-feature errors, single-draw Gouraud RGB triangle readback via both `g9_read()` and `glReadPixels()`, `wglSwapBuffers()`, and clean teardown, emitting the fixed sanitized `[G9GL]` COM1 markers expected by `tools/win9x/lab/graphics.py`:
- `[G9GL] start`
- `[G9GL] ctx ok` / `[G9GL] ctx fail`
- `[G9GL] err ok` / `[G9GL] err fail`
- `[G9GL] draw ok` / `[G9GL] draw fail`
- `[G9GL] readback ok` / `[G9GL] readback fail`
- `[G9GL] glread ok` / `[G9GL] glread fail`
- `[G9GL] present ok` / `[G9GL] present fail`
- `[G9GL] cleanup ok` / `[G9GL] cleanup fail`
- `[G9GL] pass` / `[G9GL] fail`

### 3. Exercising Textures, Depth, Blending & Standard GDI Interop (`compat/GLTEST.EXE`)

To exercise the new 2D texture (`GL_NEAREST`, `GL_REPLACE`), 16-bit `GL_LESS` depth buffer, `GL_SRC_ALPHA / GL_ONE_MINUS_SRC_ALPHA` blending, and standard `GDI32` `ChoosePixelFormat`/`SetPixelFormat`/`SwapBuffers` path end-to-end with an unmodified Win32 OpenGL client, build `../compat/` (`OPENGL32.DLL` compiled directly from `g9xgl.c` + `compat_wgl.c`, plus `GLTEST.EXE`), stage `G9XGPU.DLL`, `OPENGL32.DLL`, and `GLTEST.EXE` in one app-local directory on the Win9x guest, and run:

```bat
GLTEST.EXE /glass9x
```

For custom app-local clients linking `libg9xgl.a` directly:
- **Textures**: `glGenTextures` -> `glBindTexture(GL_TEXTURE_2D, id)` -> `glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER/MAG_FILTER, GL_NEAREST)` -> `glTexParameteri(..., GL_TEXTURE_WRAP_S/T, GL_REPEAT | GL_CLAMP)` -> `glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE | GL_REPLACE)` -> `glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data)` -> `glEnable(GL_TEXTURE_2D)` -> `glTexCoord2f(u, v)` + `glVertex*`.
- **Depth**: `glClearDepth(1.0)` -> `glDepthMask(GL_TRUE)` -> `glDepthFunc(GL_LESS | GL_LEQUAL)` -> `glEnable(GL_DEPTH_TEST)` -> `glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT)`.
- **Blending**: `glEnable(GL_BLEND)` -> `glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)` -> `glColor4f` / `glColor4ub` or `GL_RGBA` textures.

## Verification Scope Note

- **Completed in this environment (host cross-build & host reference emulation)**:
  - Cross-build & static PE32/ABI/i486 verification (`make -C drivers/graphics/gl clean verify`) with `i686-w64-mingw32-gcc`: verified `../build/G9XGL.DLL`, `../build/libg9xgl.a`, and `../build/GLDEMO.EXE`.
  - Cross-compiled `g9xgl.c` alongside `../compat/compat_wgl.c` into a scratch `OPENGL32.DLL` and verified every `GLTEST.EXE` `OPENGL32.dll` import resolves against undecorated exports.
  - Host-compiled E2E pipeline verification linking `g9xgl.c` directly against parent `../protocol.h`, `../state.h`, `../raster.h`, and `../render.h` (`G9Put` + `G9Raster`): verified `GLDEMO` exact single-draw legacy `G9_DRAW` pixels (`0xFF102030`, `0xFFF00708`, `0xFF08E414`, `0xFF0814E4`, `0xFF545556`), GDI `GetPixelFormat`/`DescribePixelFormat` interop and recursion guard, `GLTEST` exact 2×2 RGBA `GL_NEAREST`/`GL_REPLACE` texture readback, `GL_LESS`/`GL_LEQUAL`/depth-mask/depth-disabled invariants, untextured + textured `GL_SRC_ALPHA`/`GL_ONE_MINUS_SRC_ALPHA` blend readback, `GL_MODULATE` + `GL_REPEAT` UV integer-shift (`> 32`), lazy texture upload cache + `glTexSubImage2D`, incomplete texture handling, scissored depth-only `glClear` bit-exact RGB preservation, frustum near-plane UV clipping, and zero texture memory leaks.
- **Pending on-device / Win9x guest E2E run**: Executing `G9XGFX.EXE`, `GLDEMO.EXE`, `DXDEMO.EXE`, and `compat/GLTEST.EXE` inside a live Windows 95/98SE/Me guest with AuroraCSM G9R1 active on hardware.
