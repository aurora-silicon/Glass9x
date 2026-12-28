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

## 5. OpenGL 1.1 Compatibility Pass Failure Modes (Pre-Implementation)

Written before adding the remaining 154 OpenGL 1.1 entry points, pixel transfer,
1D/proxy/copy textures, evaluators, selection/feedback, display lists, user clip
planes, color material, texture matrix/TexGen, color mask, polygon mode/offset,
logic ops, and post-texture hardware fog.

12. **Typed overload normalization & integer-overflow errors**:
    - Signed integer `glColor*` / `glNormal*` (`GLbyte`, `GLshort`, `GLint`)
      must normalize via Khronos Table 2.6 `(2*c + 1) / (2^b - 1)` in `double`
      precision; computing `2*c + 1` in 32-bit `int` overflows on `GL_INT`.
    - Unsigned 32-bit `GLuint` -> `double` casts on i486 freestanding builds
      can emit libgcc conversion helpers if not split into signed 32-bit x87
      loads.
    - *Mitigation*: Reuse `g9gl_arr_u32_to_double()` and exact `double`
      normalization matching `arrays.h`.

13. **Breaking existing 239-draw trace counts, packet flags, or `GLTEST`/`GLGAME`/`GLDEMO` invariants**:
    - `GLTEST` asserts `states[10:13] == [256, 256, 512]` (fast `g9_blit`
      `G9_FILL_RECT`/`G9_COPY_RECT` on `glBitmap`/`glDrawPixels`) and untextured
      fog readback; `GLGAME` expects 32 draws and `summary pass=270 fail=0`;
      `GLDEMO` expects 1 draw (`G9_DRAW`) and fail-closed `GL_STENCIL_TEST` /
      `GL_STENCIL_BUFFER_BIT`.
    - *Mitigation*: Keep untextured fog per-vertex and enable hardware `G9_FOG`
      (`G9_DRAW_FX`) only when `GL_FOG` and `G9_TEX` are both active; keep
      `glBitmap`/`glDrawPixels` on `g9_blit` when simple default state holds;
      keep `GL_STENCIL_TEST` and `GL_STENCIL_BUFFER_BIT` returning
      `GL_INVALID_OPERATION` (since `GL_STENCIL_BITS == 0`); keep `GLGAME.EXE`
      default execution untouched and put new compatibility E2E checks behind an
      opt-in `/compat` switch.

14. **Pixel store, pixel transfer, pixel maps, and pixel zoom bugs**:
    - Ignoring `ROW_LENGTH`, `SKIP_PIXELS`, `SKIP_ROWS`, `LSB_FIRST`, or
      `SWAP_BYTES` breaks sub-rectangle texture uploads (e.g. dynamic lightmap
      updates) and partial readback.
    - Overlapping `glCopyPixels` source/destination corrupts copied pixels if
      read/written row-by-row in place.
    - Non-power-of-two pixel map sizes for `I_TO_*` / `S_TO_S` or negative
      `mapsize` / `mapsize > GL_MAX_PIXEL_MAP_TABLE` must record
      `GL_INVALID_VALUE` without mutating existing maps.
    - *Mitigation*: Centralize pixel pack/unpack/transfer in `pixel_transfer.h`,
      buffer `glCopyPixels` reads in a temporary `GlobalAlloc` block before
      writing, preserve fast paths when default store/transfer/zoom apply, and
      validate all map sizes and enums before mutation.

15. **User clip planes, TexGen, and `GL_TEXTURE` matrix transform bugs**:
    - `glClipPlane` and `GL_EYE_PLANE` in `glTexGen*v` must multiply the input
      plane equation by `M^-1` (row-vector `eq * M^-1`, equivalent to
      `(M^-1)^T * eq`) at specification time in `double` precision, NOT at draw
      time.
    - Clipping polygons with `count >= 4` vertices after frustum/user-plane
      clipping can spuriously cull valid polygons if face area uses only the
      first 3 vertices.
    - *Mitigation*: Invert the full 4x4 `GL_MODELVIEW` matrix in `double`
      precision for plane equations, carry eye-space `(ex, ey, ez, ew)` through
      clipping when user planes are active, clip triangles/lines/points/
      `glRasterPos*` against enabled planes, and compute face culling area over
      the entire clipped polygon.

16. **`GL_COLOR_MATERIAL` ordering & vertex array desynchronization**:
    - Computing `GL_COLOR_MATERIAL` only inside `light_vertex()` violates
      OpenGL 1.1 when `glMaterial*` overrides a tracked material after `glColor*`
      or when `glDisable(GL_COLOR_MATERIAL)` keeps the last tracked color.
    - *Mitigation*: Sync tracked material parameter(s) immediately on
      `glColor*`, `glEnable(GL_COLOR_MATERIAL)`, `glColorMaterial` (when
      enabled), and `g9gl_arr_transfer_element` color-array transfers.

17. **`glColorMask`, `glDrawBuffer(GL_NONE)`, `glLogicOp`, and `glPolygonMode` hazards**:
    - `glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE)` (Z-prepass) must
      still update the depth buffer while preserving framebuffer RGB bit-for-bit.
    - Partial RGB `glColorMask` or non-`GL_COPY` `GL_COLOR_LOGIC_OP` must not
      silently corrupt uncovered pixels or claim success on combinations with
      depth/alpha testing that cannot be verified without depth readback.
    - `glPolygonMode(..., GL_LINE | GL_POINT)` must respect `glEdgeFlag` so
      internal quad/polygon triangulation diagonals are omitted.
    - *Mitigation*: Route all-false RGB mask without alpha test via `G9_BLEND`
      `alpha=0`; handle partial RGB mask via bounding-box snapshot/restore;
      handle `GL_COLOR_LOGIC_OP` faithfully for `GL_COPY`/`GL_NOOP` everywhere
      and all 16 bitwise ops on non-depth/alpha-tested draws (failing closed
      with `GL_INVALID_OPERATION` on unsupported bitwise+depth/alpha mixes);
      track per-edge flags through quad/polygon decomposition.

18. **Display list leaks, recursion, and compile-time dereference bugs**:
    - Recursive `glCallList` cycles can overflow the stack; unfreed list buffers
      leak memory on context deletion; compiling `glDrawArrays`/`glDrawElements`/
      `glTexImage*`/`glBitmap`/`glPolygonStipple` without copying client memory
      at compile time reads dangling pointers at call time.
    - *Mitigation*: Enforce `GL_MAX_LIST_NESTING = 64` and a 16 MiB list memory
      cap, copy client pixel/bitmap/stipple data and dereference vertex arrays
      at compile time, replace existing list contents atomically at `glEndList`,
      and free all list buffers in `wglDeleteContext` and `DLL_PROCESS_DETACH`.

19. **Evaluators, Selection/Feedback, `GL_LINE_LOOP` arrays, and UV repeat precision**:
    - Evaluators must validate `u1 != u2`, `v1 != v2`, `order in [1, 8]`,
      `stride >= k` without corrupting maps; `GL_AUTO_NORMAL` must guard zero
      cross-product length.
    - Selection/feedback must not submit GPU commands and must flush pending
      hit records on name-stack changes and `glRenderMode` exit, returning `-1`
      on overflow.
    - `glDrawArrays` / `glDrawElements` must reset line stipple and close
      `GL_LINE_LOOP` segments identically to `glBegin`/`glEnd`.
    - `normalize_tri_uv_axis` rounding `mid` can pick a shift off by 1 when
      range crosses near `[-32, 32]`; `GL_REPEAT` spans `> 64` drop triangles
      unless subdivided.
    - *Mitigation*: Use exact `ceil(hi - 32) <= floor(lo + 32)` shift selection
      and bounded midpoint subdivision (depth `<= 4`) for wide `GL_REPEAT` UVs.

20. **Honest fail-closed handling for truly absent hardware buffers**:
    - Context pixel format has `GL_ALPHA_BITS = 0`, `GL_STENCIL_BITS = 0`,
      `GL_ACCUM_*_BITS = 0`, single texture stage, no depth readback port, no
      trilinear filtering, and no anti-aliased smoothing.
    - *Mitigation*: Keep `glAccum` -> `GL_INVALID_OPERATION` (exact GL 1.1
      Section 4.2.4 when no accum buffer exists), keep `glEnable(GL_STENCIL_TEST)`
      / `glClear(GL_STENCIL_BUFFER_BIT | GL_ACCUM_BUFFER_BIT)` ->
      `GL_INVALID_OPERATION`, keep `GL_DEPTH_COMPONENT`/`GL_STENCIL_INDEX`
      `glReadPixels` and `GL_DEPTH`/`GL_STENCIL` `glCopyPixels` ->
      `GL_INVALID_OPERATION`, keep trilinear filters and `GL_DECAL`/`GL_BLEND`
      texenv -> `GL_INVALID_OPERATION`, and keep `GL_*_SMOOTH` ->
      `GL_INVALID_OPERATION`.
