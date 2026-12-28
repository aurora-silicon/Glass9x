# Glass9x G9XGL Fixed-Function Texture, Depth, Blend & GDI Interop Failure Plan

Written before implementing fixed-function 2D textures, 16-bit depth testing,
alpha blending, and standard GDI pixel-format interop in `g9xgl.c` against
`../g9xgpu.h`, `../render.h`, `../raster.h`, and `../host/triangle.cl`.

## 1. Backend Packet & Flag Validation Failures (`G9_DRAW_EX` / `render.h`)

1. **Texture flags set without a bound/uploaded backend texture**:
   - `render.h` rejects `G9_DRAW_EX` when `(flags & G9_TEX)` and `s->tw == 0`,
     and rejects `G9_DRAW_EX` when `!(flags & G9_TEX)` and
     `(flags & (G9_REPLACE | G9_REPEAT_U | G9_REPEAT_V)) != 0`.
   - *Mitigation*: Only set `G9_TEX` when `GL_TEXTURE_2D` is enabled **and**
     the bound texture object has an uploaded image (`width > 0 && height > 0`).
     Lazily sync the active texture to `g9_texture(w, h, argb)` before draw.
     Only emit `G9_REPLACE`, `G9_REPEAT_U`, `G9_REPEAT_V` when `G9_TEX` is set.

2. **UV out of `[-32, 32]` or non-finite UV**:
   - `g9_triangle_ex` rejects `G9_TEX` vertices with `u` or `v` outside
     `[-32, 32]` or `NaN`/`Inf` (`render.h` enforces `q <= 65536`).
   - *Mitigation*: Interpolate `u, v` through homogeneous 6-plane frustum
     clipping and 2D screen/scissor clipping. Reject non-finite UVs cleanly.
     For `G9_REPEAT_U`/`G9_REPEAT_V`, if a clipped triangle's U or V exceeds
     `[-32, 32]` but has span `<= 64`, shift all three vertices by an exact
     common integer so `frac(u)`/`frac(v)` is preserved inside `[-32, 32]`.
     For clamp mode, if all three vertices lie entirely `<= 0` or `>= 1`, clamp
     to `0` or `1`. Otherwise let `g9_triangle_ex` reject and latch
     `GL_INVALID_OPERATION`.

3. **Depth range / depth-mask / depth-disabled invariant violations**:
   - In OpenGL 1.1, when `GL_DEPTH_TEST` is disabled, depth writes must **not**
     occur even if `glDepthMask(GL_TRUE)` is active.
   - `g9_depth_clear` rejects values outside `[0, 1]`; `g9_triangle_ex`
     rejects `z` outside `[0, 1]`.
   - *Mitigation*: Only set `G9_ZTEST`/`G9_ZWRITE`/`G9_LEQUAL` when
     `GL_DEPTH_TEST` is enabled. Map:
     - `GL_LESS`: `G9_ZTEST | (depth_mask ? G9_ZWRITE : 0)`
     - `GL_LEQUAL`: `G9_ZTEST | G9_LEQUAL | (depth_mask ? G9_ZWRITE : 0)`
     - `GL_ALWAYS`: `depth_mask ? G9_ZWRITE : 0` (skips depth test, writes Z if
       enabled)
     - `GL_NEVER`: discard triangle before backend submission (neither color
       nor depth written).
     Clamp `clear_depth` and vertex `z` to `[0, 1]`. Obey `glDepthMask` during
     `glClear(GL_DEPTH_BUFFER_BIT)`.

4. **Scissored `glClear` corrupting color or depth**:
   - `g9_clear` and `g9_depth_clear` always clear the entire surface.
   - When `GL_SCISSOR_TEST` restricts the clear area:
     - Color-only clear uses legacy `g9_triangle` (`flags == 0`), leaving depth
       untouched.
     - Color+depth clear (with `depth_mask == 1`) uses `g9_triangle_ex` with
       `flags = G9_ZWRITE` (unconditional write to color and depth inside the
       scissor box).
     - Depth-only clear (with `depth_mask == 1`) uses `g9_triangle_ex` with
       `flags = G9_ZWRITE | G9_BLEND` and `argb = 0x00000000u`: because
       `(0*src + 255*dst + 127) / 255 == dst` exactly for all `dst` in `0..255`,
       destination RGB is preserved bit-for-bit while depth is cleared in the
       scissor rect.

## 2. Channel, Alpha, Texture Orientation & Blending Failures

5. **Hardcoded `0xFF` vertex alpha breaking `GL_BLEND` and `GL_MODULATE`**:
   - Old `pack_argb` hardcoded alpha to `0xFF`, breaking `glColor4f`/`glColor4ub`
     alpha blending and alpha modulation.
   - *Mitigation*: Preserve full 8-bit alpha in `pack_argba(r, g, b, a)` for
     `g9_triangle_ex` (both `GL_SMOOTH` and `GL_FLAT` provoking-vertex colors),
     while keeping `0xFF000000u` opaque alpha on the legacy `g9_triangle` path.

6. **Blend function ordering & unsupported blend factors**:
   - Standard GL 1.1 initializes blend factors to `(GL_ONE, GL_ZERO)` and apps
     frequently call `glEnable(GL_BLEND)` before `glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)`.
   - *Mitigation*: Default to `(GL_ONE, GL_ZERO)` (exact opaque no-op: does not
     set `G9_BLEND`). Accept both `(GL_ONE, GL_ZERO)` and
     `(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA)` (sets `G9_BLEND`). Reject other
     known GL 1.1 blend factor pairs with `GL_INVALID_OPERATION` and unknown
     enums with `GL_INVALID_ENUM`.

7. **Texture orientation, row alignment, format packing, and object lifecycle**:
   - Row 0 of `glTexImage2D` corresponds to `t = 0`, matching `raster.h` /
     `triangle.cl` `ty = G9Sample(t, th, ...) -> texture[ty * tw + tx]`.
   - Non-4-byte row widths fail if `GL_UNPACK_ALIGNMENT` (default 4; valid
     1, 2, 4, 8) is ignored.
   - Uploading `GL_RGB` with `internalformat = GL_RGB` must force texel alpha
     to `0xFF` even if `format == GL_RGBA`.
   - `glDeleteTextures` on the bound or currently-uploaded texture must rebind
     texture `0`, free `GlobalAlloc` pixel memory, and invalidate the backend
     upload cache. Context teardown (`wglDeleteContext` and `DLL_PROCESS_DETACH`)
     must free all texture buffers.
   - Texture size `> 256` or `< 0` must fail with `GL_INVALID_VALUE` and leave
     any existing texture intact; `level > 0` or `border != 0` must fail with
     `GL_INVALID_OPERATION` (or `GL_INVALID_VALUE` for negative values).

8. **`GL_REPLACE` with `GL_RGB` texture + `GL_BLEND`**:
   - Backend `G9_REPLACE` replaces all four ARGB channels from the texture
     (alpha becomes `0xFF` for `GL_RGB` textures rather than vertex alpha).
     Documented explicitly as a backend limitation.

## 3. Legacy `GLDEMO.EXE`, Hardware Trace & GDI Pixel-Format Interop Failures

9. **Breaking `graphics.py` single-draw expectation or legacy `G9_DRAW` path**:
   - `tools/win9x/lab/graphics.py` verifies exact `[G9GL]` COM1 markers and
     exactly **1** GPU triangle draw (`320x240`) for `GLDEMO.EXE`.
   - *Mitigation*: Route draws with `flags == 0` through legacy `g9_triangle()`
     so `GLDEMO.EXE` produces the exact same `G9_DRAW` packet and pixel output.
     Update `gldemo.c` assertions for `cDepthBits == 16`, `GL_DEPTH_BITS == 16`,
     and newly supported depth/blend/texture state toggles without adding extra
     GPU draws.

10. **Standard Win9x EXEs choosing pixel format via GDI32 instead of `wglSetPixelFormat`**:
    - Standard Win32/Win9x OpenGL EXEs (including compatibility-shimmed clients)
      call `GDI32!ChoosePixelFormat` + `GDI32!SetPixelFormat` and never call
      `G9XGL!wglSetPixelFormat`.
    - *Mitigation*: In `wglCreateContext(hdc)`, when no `wglSetPixelFormat`
      record exists for `hdc`, query `GDI32!GetPixelFormat(hdc)` and (if > 0)
      `GDI32!DescribePixelFormat(hdc, pf, sizeof(pfd), &pfd)` to pick up
      `PFD_DOUBLEBUFFER`, while still allowing context creation when no GDI
      format is recorded (e.g. memory DIB DCs). In `wglGetPixelFormat(hdc)`,
      fall back to `GDI32!GetPixelFormat(hdc)`. In `wglSetPixelFormat`, accept
      format `1` directly or any GDI-validated format index `> 1`. Guard all
      `GDI32` pixel-format queries with `g_in_gdi_pf_query` so linking `g9xgl.c`
      into an app-local `OPENGL32.DLL` (where Win9x `GDI32!GetPixelFormat` /
      `DescribePixelFormat` dynamically forward back into `OPENGL32!wgl*`)
      cannot infinitely recurse.

## 4. Win9x i486 Freestanding PE32 & ABI Failures

11. **Forbidden imports, non-i486 instructions, or missing `BaseOfData`**:
    - Using `malloc`/`free`, `floorf`, `fmodf`, `memcpy`, or 64-bit integer
      division drags in CRT/libgcc or fails `-nostdlib`.
    - *Mitigation*: Use only Win95-safe `GlobalAlloc`/`GlobalFree`
      (`KERNEL32.dll`) and `GetPixelFormat`/`DescribePixelFormat` (`GDI32.dll`),
      pure freestanding C99 math helpers (no 64-bit divides), and run
      `make -C drivers/graphics/gl clean verify` to enforce PE32 subsystem 4.0,
      non-zero `BaseOfData`, exact DLL import allowlists, undecorated exports,
      zero port I/O in `G9XGL.DLL`, and i486-only instructions.
