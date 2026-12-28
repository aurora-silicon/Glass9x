# Glass9x G9XGL (`G9XGL.DLL` & `GLDEMO.EXE`)

Original app-local Win32 i486 OpenGL 1.1-style fixed-function frontend for Windows 95, 98, 98 SE, and Me, dynamically backed by Glass9x's shared `G9XGPU.DLL` backend (`../g9xgpu.h`, `../build/libg9xgpu.a`).

- Link an app-local client against `../build/libg9xgl.a` (and place `G9XGL.DLL` and `G9XGPU.DLL` beside it), or compile `g9xgl.c` into the sibling app-local `../compat/` `OPENGL32.DLL` wrapper beside `G9XGPU.DLL`. Keep the system OpenGL installation intact.
- **Win9x i486 PE32, no CRT**: Built freestanding (`-nostdlib`, `-march=i486 -mtune=i486 -mno-sse -mno-mmx`, PE subsystem `4.0`, non-zero `BaseOfData`) with zero CRT (`msvcrt`/`ucrt`), zero `libm`, zero `libgcc`, and zero `OPENGL32.DLL` dependencies.

## Files & Build Outputs

Source directory (`drivers/graphics/gl/`):
- `g9xgl.h` — Public app-local header (`<GL/gl.h>` compatible + WGL pixel-format/swap and offscreen helpers).
- `g9xgl.def` — Win32 `__stdcall` export table (all 336 core OpenGL 1.1 symbols + 13 WGL/`g9gl*` symbols; emits undecorated DLL export names via `--kill-at` and `@N` stdcall import library via `dlltool --kill-at`).
- `g9xgl.c` — `G9XGL.DLL` core implementation dynamically linking `G9XGPU.DLL` (also compiled directly into `../compat/` `OPENGL32.DLL`), including sibling headers:
  - `lighting.h` — Fixed-function lighting (`GL_LIGHT0..7`, `GL_COLOR_MATERIAL`), fog (per-vertex untextured + hardware post-texture `G9_FOG` when textured).
  - `arrays.h` — Vertex arrays (`glVertexPointer`, `glColorPointer`, `glTexCoordPointer`, `glNormalPointer`, `glEdgeFlagPointer`, `glIndexPointer`, `glInterleavedArrays`, `glDrawArrays`, `glDrawElements`, `glArrayElement`, `glPushClientAttrib`/`glPopClientAttrib`, `glGetPointerv`).
  - `server_state.h` — Full `glPushAttrib`/`glPopAttrib` stack (depth 16) across all server attribute groups.
  - `game_extras.h` — `glRasterPos*`, line/polygon stipple, texture/raster helpers.
  - `primitives.h` — Aliased points and lines with stipple, clip planes, polygon offset, color mask, logic op, and select/feedback dispatch.
  - `raster_pixels.h` — `glDrawBuffer`/`glReadBuffer`, `glBitmap`, `glDrawPixels`, `glCopyPixels`.
  - `pixel_transfer.h` — Full `GL_PACK_*`/`GL_UNPACK_*` pixel store, `glPixelTransfer*`, `glPixelMap*`/`glGetPixelMap*`, `glPixelZoom`, all GL 1.1 formats/types, 1D/proxy/copy textures, `glGetTexImage`, `glGetTexLevelParameter*`, `glPrioritizeTextures`, `glAreTexturesResident`.
  - `select_feedback.h` — `GL_SELECT` and `GL_FEEDBACK` render modes (`glRenderMode`, `glSelectBuffer`, name stack, `glFeedbackBuffer`, `glPassThrough`).
  - `evaluators.h` — 1D and 2D Bezier evaluators (`glMap1*`, `glMap2*`, `glGetMap*`, `glEvalCoord*`, `glMapGrid*`, `glEvalPoint*`, `glEvalMesh*`, analytical `GL_AUTO_NORMAL`).
  - `display_list.h` — Display list compiler and executor (`glGenLists`, `glDeleteLists`, `glIsList`, `glNewList`, `glEndList`, `glCallList`, `glCallLists`, `glListBase`, nesting depth 64, 16 MiB budget, compile-time dereferencing of pixel/array data).
- `gldemo.c` — Independent illustrative E2E client (`GLDEMO.EXE`) dynamically linking `G9XGL.DLL` and `G9XGPU.DLL`.
- `FAILURE-MODES.md` — Pre-implementation failure mode analysis for fixed-function texture, depth, blend, GDI interop, and OpenGL 1.1 compatibility.
- `Makefile` — Self-contained cross-build and PE32/ABI/i486 verifier.

Build artifacts produced under `../build/`:
- `../build/G9XGL.DLL` — App-local Win32 i486 GL 1.1 frontend DLL (349 undecorated exports: all 336 core GL 1.1 functions + 13 WGL/`g9gl*` functions).
- `../build/libg9xgl.a` — MinGW-w64 stdcall import library for `G9XGL.DLL`.
- `../build/GLDEMO.EXE` — Independent E2E client executable.

## Supported OpenGL 1.1 Fixed-Function Coverage

All 336 core OpenGL 1.1 entry points are exported with exact Win32 `__stdcall` signatures matching MinGW `libopengl32.a`:

- **WGL context, GDI pixel-format interop & presentation**:
  - `wglChoosePixelFormat`, `wglDescribePixelFormat`, `wglGetPixelFormat`, `wglSetPixelFormat` (1 RGBA 24-bit color / 16-bit depth / 0-bit alpha / 0-bit stencil / 0-bit accum format).
  - Standard Win9x GDI interop: if an EXE chose and set a pixel format through `GDI32!ChoosePixelFormat` / `SetPixelFormat` without calling `wglSetPixelFormat`, `wglCreateContext(hdc)` queries `GDI32!GetPixelFormat(hdc)` and `GDI32!DescribePixelFormat(...)` (with a reentrancy guard so Win9x `GDI32` <-> app-local `OPENGL32.DLL` forwarding cannot recurse) to detect `PFD_DOUBLEBUFFER`, and `wglGetPixelFormat(hdc)` falls back to `GDI32!GetPixelFormat(hdc)`.
  - `wglCreateContext` (sizes surface from Window DC via `WindowFromDC`+`GetClientRect` or bitmap/DIB DC via `GetCurrentObject`+`GetObjectA`, backed by `g9_begin(w, h)`).
  - `wglMakeCurrent`, `wglDeleteContext` (frees texture and display-list storage and calls `g9_end()`), `wglGetCurrentContext`, `wglGetCurrentDC`, `wglSwapBuffers` (calls `g9_present(hdc, 0, 0)`), `wglGetProcAddress` (returns `NULL`).
  - App-local helpers: `g9glCreateOffscreenContext(width, height)` and `g9glPresentOverlay()` (calls `g9_present(NULL, 0, 0)`).
- **Viewport, scissor, clear, buffers, flush, pixel transfer & readback**:
  - `glViewport`, `glDepthRange`, `glScissor`, `glClearColor`, `glClearDepth` (default `1.0`), `glDrawBuffer` (`GL_BACK`/`GL_FRONT`/`GL_NONE`/single-buffer `GL_FRONT_AND_BACK`), `glReadBuffer`, `glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT)`.
  - `glColorMask`: Z-prepass (`0,0,0,0`) via `G9_BLEND` alpha=0 (preserving RGB bit-for-bit) and partial RGB channel masking via clipped bounding-box snapshot/restore tiled through `G9_COPY_RECT`.
  - `glColorLogicOp` / `glLogicOp`: all 16 bitwise ops on color-only draws (and `GL_COPY`/`GL_NOOP` everywhere); bitwise ops combined with depth/alpha tests fail closed with `GL_INVALID_OPERATION`.
  - Full `glPixelStore{i,f}` (all 12 `GL_PACK_*`/`GL_UNPACK_*` params), `glPixelTransfer{f,i}`, `glPixelMap{f,ui,us}v` / `glGetPixelMap{f,ui,us}v` (all 10 maps, `GL_MAX_PIXEL_MAP_TABLE = 256`), `glPixelZoom`, `glDrawPixels`, `glCopyPixels` (overlap-safe), `glBitmap`, and `glReadPixels` across all GL 1.1 color formats (`GL_RED`/`GREEN`/`BLUE`/`ALPHA`/`RGB`/`RGBA`/`BGR_EXT`/`BGRA_EXT`/`LUMINANCE`/`LUMINANCE_ALPHA`/`COLOR_INDEX`) and types (`GL_UNSIGNED_BYTE`/`BYTE`/`UNSIGNED_SHORT`/`SHORT`/`UNSIGNED_INT`/`INT`/`FLOAT`/`BITMAP`), keeping the zero-overhead `G9_FILL_RECT`/`G9_COPY_RECT` fast path for default byte transfers.
- **16-bit depth testing, polygon offset & alpha testing**:
  - `glEnable`/`glDisable`/`glIsEnabled(GL_DEPTH_TEST)`, `glDepthFunc` (all eight comparisons, default `GL_LESS`), `glDepthMask(GL_TRUE | GL_FALSE)`, `glClearDepth`, `glDepthRange`.
  - `glPolygonOffset` (`GL_POLYGON_OFFSET_FILL`, `GL_POLYGON_OFFSET_LINE`, `GL_POLYGON_OFFSET_POINT`).
  - `glAlphaFunc` / `GL_ALPHA_TEST` (post-texture 8-bit alpha test running before depth writes).
- **Alpha blending (`G9_BLEND`)**:
  - `glEnable`/`glDisable`/`glIsEnabled(GL_BLEND)`, `glBlendFunc` supporting `(GL_ONE, GL_ZERO)`, `(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)`, `(GL_ONE, GL_ONE)`, `(GL_ZERO, GL_ONE_MINUS_SRC_COLOR)`, `(GL_ZERO, GL_SRC_COLOR)`, `(GL_DST_COLOR, GL_ZERO)` (`G9_MULTIPLY` lightmaps), plus `GL_DST_ALPHA` / `GL_ONE_MINUS_DST_ALPHA` canonicalization (constant `1.0`/`0.0` for `GL_ALPHA_BITS = 0`).
- **1D & 2D fixed-function textures, `GL_TEXTURE` matrix & `glTexGen`**:
  - `GL_TEXTURE_1D` and `GL_TEXTURE_2D` (2D takes precedence over 1D per GL 1.1), up to 2,047 named texture objects plus default object `0`, 32 MiB shared image budget, `glGenTextures`, `glDeleteTextures`, `glBindTexture`, `glIsTexture`, `glPrioritizeTextures`, `glAreTexturesResident`.
  - `glTexImage1D`/`2D`, `glTexSubImage1D`/`2D`, `glCopyTexImage1D`/`2D`, `glCopyTexSubImage1D`/`2D`, `GL_PROXY_TEXTURE_1D`/`2D`, `glGetTexImage`, `glGetTexLevelParameter{iv,fv}` (including `GL_INTENSITY`/`GL_INTENSITY4..16` and full mipmap completeness checking by base format class).
  - `glTexParameter{i,f,iv,fv}` & `glGetTexParameter{iv,fv}`, `glTexEnv{i,f,iv,fv}` & `glGetTexEnv{iv,fv}` (`GL_MODULATE`, `GL_REPLACE`).
  - Real `GL_TEXTURE` matrix stack (depth 8) and `glTexGen{i,f,d}[v]` / `glGetTexGen{i,f,d}v` (`GL_OBJECT_LINEAR`, `GL_EYE_LINEAR`, `GL_SPHERE_MAP`).
  - Perspective-correct triangle UVs with exact integer UV shifting under `GL_REPEAT` plus bounded midpoint subdivision (depth up to 4) for wide repeating UV spans (`> 64`).
- **Geometry, typed overloads, lighting, fog, clip planes, polygon modes & arrays**:
  - Complete GL 1.1 immediate-mode typed overloads (`glVertex{2,3,4}{s,i,f,d}[v]`, `glColor{3,4}{b,s,i,f,d,ub,us,ui}[v]`, `glNormal3{b,s,i,f,d}[v]`, `glTexCoord{1,2,3,4}{s,i,f,d}[v]`, `glRect{s,i,f,d}[v]`, `glEdgeFlag[v]`, `glIndex{s,i,f,d,ub}[v]` + `glClearIndex`/`glIndexMask`).
  - All 6 user clip planes (`glClipPlane`, `glGetClipPlane`, `GL_CLIP_PLANE0..5`), transformed by 4×4 double-precision inverse modelview at specification time and clipped across triangles, lines, points, and `glRasterPos*`.
  - `glPolygonMode` (`GL_FILL`, `GL_LINE`, `GL_POINT`) honoring `glEdgeFlag` (no spurious quad/polygon interior diagonals).
  - Fixed-function lighting (`GL_LIGHT0..7`, `glLight*`, `glLightModel*`, `glMaterial*`, `glColorMaterial` / `GL_COLOR_MATERIAL`, `GL_NORMALIZE`) and fog (`GL_LINEAR`/`GL_EXP`/`GL_EXP2`, per-vertex when untextured, hardware post-texture `G9_FOG` via `g9_sampled` when textured).
  - Full client vertex arrays (`glVertexPointer`, `glColorPointer`, `glTexCoordPointer`, `glNormalPointer`, `glEdgeFlagPointer`, `glIndexPointer`, `glInterleavedArrays`, `glArrayElement`, `glDrawArrays`, `glDrawElements` including `GL_LINE_LOOP` closing segment, `glPushClientAttrib`/`glPopClientAttrib`, `glGetPointerv`).
  - Display lists (`glGenLists`, `glDeleteLists`, `glIsList`, `glNewList`, `glEndList`, `glCallList`, `glCallLists`, `glListBase`), 1D/2D Bezier evaluators (`glMap1*`/`glMap2*`/`glEvalCoord*`/`glMapGrid*`/`glEvalPoint*`/`glEvalMesh*`, `GL_AUTO_NORMAL`), and `GL_SELECT` / `GL_FEEDBACK` render modes (`glRenderMode`, `glSelectBuffer`, `glInitNames`/`glPushName`/`glPopName`/`glLoadName`, `glFeedbackBuffer`, `glPassThrough`).
  - Full `glGet{Boolean,Integer,Float,Double}v`, `glPushAttrib`/`glPopAttrib` (depth 16), `glHint`, `GL_DITHER` (default `GL_TRUE`), and `glGetString` (`GL_EXTENSIONS = "GL_EXT_bgra"`).
  - Draws with no active depth, blend, or texture state (`flags == 0`) continue to call legacy `g9_triangle()`, preserving the existing `G9_DRAW` packet path and `GLDEMO.EXE` behavior.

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
| Texture sampling & projection | 1D and 2D point/bilinear samples, perspective correction, repeat or edge clamp. Guaranteed square size is 256 × 256 (up to 131,072 texels / 1,024 per axis). Single texture stage (`GL_MAX_TEXTURE_SIZE = 256`). |
| Texture filtering / mipmaps / borders | `GL_NEAREST_MIPMAP_NEAREST` and `GL_LINEAR_MIPMAP_NEAREST` select a supplied level per triangle. Incomplete chains disable texturing. Trilinear filtering (`*_MIPMAP_LINEAR`) and nonzero borders remain unsupported (`GL_INVALID_OPERATION`). |
| Texture UV span | Under `GL_REPEAT`, spans `<= 64` are shifted by an exact common integer and wider spans subdivide recursively (depth up to 4, covering up to `1024` repeats); extreme UV spans that still exceed `[-32, 32]` fail with `GL_INVALID_OPERATION`. |
| `GL_REPLACE` + `GL_RGB` texture + `GL_BLEND` | Backend `G9_REPLACE` uses texel alpha (`0xFF` for `GL_RGB`) rather than OpenGL 1.1's vertex alpha `Af`; use `GL_RGBA` textures or `GL_MODULATE` when blending with vertex alpha. |
| `GL_TEXTURE_ENV_MODE` other than `GL_MODULATE` / `GL_REPLACE` | `GL_DECAL`, `GL_BLEND`, `GL_TEXTURE_ENV_COLOR` record `GL_INVALID_OPERATION`. |
| Blending | `(ONE, ZERO)`, `(SRC_ALPHA, ONE_MINUS_SRC_ALPHA)`, `(ONE, ONE)`, `(ZERO, ONE_MINUS_SRC_COLOR)`, `(ZERO, SRC_COLOR)`, `(DST_COLOR, ZERO)` (plus `DST_ALPHA`/`ONE_MINUS_DST_ALPHA` canonicalization). Other valid pairs record `GL_INVALID_OPERATION`. |
| Destination alpha (`GL_ALPHA_BITS = 0`) | Framebuffer stores opaque `0xFFRRGGBB`. |
| Stencil buffer (`cStencilBits = 0`) | `glClearStencil`, `glStencilFunc`, `glStencilMask`, `glStencilOp`, queries, and `GL_STENCIL_BUFFER_BIT` save/restore state, while `glEnable(GL_STENCIL_TEST)` and `glClear(GL_STENCIL_BUFFER_BIT)` fail closed with `GL_INVALID_OPERATION`. |
| Accumulation buffer (`cAccumBits = 0`) | `glClearAccum` and `GL_ACCUM_BUFFER_BIT` save/restore state, while `glAccum` and `glClear(GL_ACCUM_BUFFER_BIT)` fail closed with `GL_INVALID_OPERATION` per GL 1.1 4.2.4. |
| Depth/stencil pixel readback & draw | `glReadPixels`/`glDrawPixels`/`glCopyPixels` with `GL_DEPTH_COMPONENT`/`GL_STENCIL_INDEX`/`GL_DEPTH`/`GL_STENCIL` fail closed with `GL_INVALID_OPERATION` (G9R1 has no depth readback command). |
| Bitwise `GL_COLOR_LOGIC_OP` + depth/alpha | `GL_COPY` and `GL_NOOP` work in all modes; bitwise ops combined with `GL_DEPTH_TEST` or `GL_ALPHA_TEST` fail closed with `GL_INVALID_OPERATION`. |
| Anti-aliased smoothing (`GL_POINT_SMOOTH`, `GL_LINE_SMOOTH`, `GL_POLYGON_SMOOTH`) | Unsupported; `glEnable` records `GL_INVALID_OPERATION`. |
| Aliased points and lines | Rounded raster sizes 1 through 8 and major-axis line stepping. Stipple counts advance through scissor rejection. Exact diamond-exit coverage is unverified. |
| Unknown enum values / invalid `glBegin` nesting | Record `GL_INVALID_ENUM` / `GL_INVALID_OPERATION` without corrupting state. |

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
  - Cross-build & static PE32/ABI/i486 verification (`make -C drivers/graphics all` including `gl` and `compat` `verify` targets) in an isolated temp archive: verified all 15 guest binaries (`G9XGL.DLL`, `OPENGL32.DLL`, `GLDEMO.EXE`, `GLTEST.EXE`, `GLGAME.EXE`, `QUALITY.EXE`, etc.), 336/336 core GL 1.1 + 25/25 WGL exports against MinGW `libopengl32.a`, zero CRT/libgcc, strict i486 opcodes.
  - Host-compiled E2E pipeline verification (both `-O2` and `-fsanitize=address,undefined`) linking `g9xgl.c` + `compat_wgl.c` directly against parent `../protocol.h`, `../state.h`, `../raster.h`, and `../render.h` (`G9Put` + `G9Raster`): verified `GLDEMO.EXE` (1 draw, exact `[G9GL]` markers), `GLTEST.EXE /glass9x` (59 draws, exact alpha/raster/lightmap state vectors and changed flags), `QUALITY.EXE` GL section (7 draws, exact effect/texel vectors), `GLGAME.EXE /glass9x` default (32 draws of 320×240, `[GLGAME] summary pass=270 fail=0`), opt-in `GLGAME.EXE /glass9x /compat` (all 5 compat stages, `pass=80 fail=0`), and `wglUseFontBitmapsA`/`W` glyph rendering + raster advance.
- **J516c verification**. Windows 95 OSR2, 98 SE and Me ran the standard
  GL client and the optional 80-check compatibility pass on a disposable
  system-directory lab image. The [hardware results](../../../docs/j516c-desktop.md#extended-desktop-and-graphics-verification)
  use serial and AGX evidence. No benchmark text files were exported from
  the networked guests.
