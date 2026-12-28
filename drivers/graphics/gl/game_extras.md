# Glass9x G9XGL Game Extras (`game_extras.h`)

Standalone extension header included at the **end** of `g9xgl.c`, providing
these OpenGL 1.1 operations.

- **Raster position family** (`glRasterPos{2,3,4}{s,i,f,d}[v]` — 24 exports):
  full ModelView + Projection transformation, 6-plane homogeneous frustum
  clipping, viewport/depth-range mapping with clip-space `w_c`, eye-space
  raster distance, and raster color / texture-coordinate snapshots.
- **Line stippling** (`glLineStipple`, `GL_LINE_STIPPLE`): factor clamping
  `[1, 256]`, 16-bit LSB-first stipple pattern, stipple counter reset/step API,
  and a full `G9XGPU.DLL`-backed stippled line rasterizer (`game_draw_stippled_line`).
- **Polygon stippling** (`glPolygonStipple`, `glGetPolygonStipple`,
  `GL_POLYGON_STIPPLE`): 32×32 MSB-first bottom-left-anchored stipple pattern
  honoring `GL_UNPACK_ALIGNMENT` / `GL_PACK_ALIGNMENT`, plus a
  `G9XGPU.DLL`-backed scan-converted stippled triangle rasterizer
  (`game_submit_stippled_triangle`) that preserves depth-test/depth-write
  discard semantics, alpha blending without double-blending, 2D texturing,
  Gouraud/flat shading, and scissor clipping.
- **Server attribute stack** (`glPushAttrib`, `glPopAttrib`): 16-deep stack
  saving and restoring all implemented server state across `g9xgl.c` and
  `game_extras.h`, with macro hooks for sibling extension
  modules and spec-accurate `GL_STACK_OVERFLOW`, `GL_STACK_UNDERFLOW`, and
  `GL_INVALID_OPERATION` error handling.

All extra state lives in one static context (`static G9GameState g_game;`) in
`game_extras.h` with zero heap allocations, zero CRT/libgcc dependencies, and
pure i486 + x87 freestanding C99 code.

---

## Pre-Implementation Failure Mode Analysis

Written before implementing `game_extras.h` to enumerate every way the module
could fail under Cinebench, OpenGL 1.1 games, and Win9x freestanding builds.

### 1. Raster Position Family (`glRasterPos*`)

1. **Unclipped or untransformed coordinates**:
   - Storing object coordinates directly instead of transforming `eye = M * obj`,
     `clip = P * eye`, and testing `-wc <= xc, yc, zc <= wc` with `wc > 0`.
   - *Mitigation*: Always transform through current `mv_stack[mv_top]` and
     `proj_stack[proj_top]`, check finiteness and `wc > 1e-30f`, and enforce
     all six frustum planes strictly before setting `raster_valid = 1`.
2. **Wrong 4th component of `GL_CURRENT_RASTER_POSITION`**:
   - Hardcoding `raster_pos[3] = 1.0f` instead of clip-space `w_c` violates
     OpenGL 1.1 Section 2.12 under perspective (`glFrustum`).
   - *Mitigation*: Store `(xw, yw, zw, wc)` directly.
3. **Behind-camera (`wc <= 0`) or non-finite (`NaN`/`Inf`) inputs**:
   - Dividing by `wc == 0` or accepting `wc < 0` corrupts raster coordinates.
   - *Mitigation*: Reject non-finite inputs/intermediates and `!(wc > 1e-30f)`
     by setting `raster_valid = 0` without corrupting coordinates.
4. **False invalidation from `GL_SCISSOR_TEST` or zero-size viewport**:
   - In OpenGL 1.1, scissor clipping happens per fragment (in `glBitmap`/
     `glDrawPixels`), NOT during `glRasterPos*`; a zero-size viewport maps to
     `(vp_x, vp_y)` without dividing by `vp_w`/`vp_h`.
   - *Mitigation*: Do not apply scissor testing in `glRasterPos*`, and never
     divide by `vp_w` or `vp_h`.
5. **Stale or un-snapshotted associated raster data**:
   - `GL_CURRENT_RASTER_COLOR` (clamped `[0, 1]`), `GL_CURRENT_RASTER_TEXTURE_COORDS`,
     and eye-space `GL_CURRENT_RASTER_DISTANCE` must be captured at `glRasterPos*`
     time and must not change on later `glColor*`/`glTexCoord*` calls.
   - *Mitigation*: Snapshot clamped `cur_color`, `cur_texcoord`, and Euclidean
     eye-space distance `sqrt(xe^2 + ye^2 + ze^2) / |we|` on every valid
     `glRasterPos*`.
6. **Missing `glBegin`/`glEnd` or `NULL` pointer validation**:
   - `glRasterPos*` is forbidden inside `glBegin`/`glEnd` (OpenGL 1.1 Section
     2.6.3).
   - *Mitigation*: Check `ctx->in_begin` -> `GL_INVALID_OPERATION` first; for
     `*v` variants check `!v` -> `GL_INVALID_VALUE`.

### 2. Line Stipple (`glLineStipple`, `GL_LINE_STIPPLE`)

7. **Erroring instead of clamping `factor`**:
   - OpenGL 1.1 Section 3.4.2 requires clamping `factor < 1` to `1` and
     `factor > 256` to `256` with **no** `GL_INVALID_VALUE`.
   - *Mitigation*: Clamp silently to `[1, 256]`; only reject calls inside
     `glBegin`/`glEnd` with `GL_INVALID_OPERATION`.
8. **Wrong bit order (MSB-first vs LSB-first)**:
   - Unlike polygon stipple (MSB-first), line stipple tests bit `0` (`0x0001`)
     first: `(pattern >> ((s / factor) & 15)) & 1`.
   - *Mitigation*: Use LSB-first bit indexing in `game_line_stipple_step()`.
9. **Wrong stipple counter reset/continuation semantics**:
   - Counter `s` must reset to `0` at `glBegin` and before each independent
     segment of `GL_LINES`, and must **continue seamlessly** across vertices of
     `GL_LINE_STRIP` and `GL_LINE_LOOP`, with no duplicate pixel at shared joints.
   - *Mitigation*: Provide `game_line_stipple_reset()` for `glBegin` and
     per-`GL_LINES`-segment resets, use half-open diamond-exit stepping so
     adjacent strip segments do not double-draw shared endpoints, and wrap
     `s` modulo `16 * factor` so long strips cannot overflow.
10. **Wide-line counter advance & scissored fragments**:
    - On lines with `width > 1`, `s` advances once per major-axis step (not per
      replicated perpendicular pixel); scissored-out fragments still advance `s`.
    - *Mitigation*: Advance `game_line_stipple_step()` once per major-axis step
      before applying the scissor clip check.
11. **Bottom-edge coordinate off-by-one (`y_gl = 0.0`)**:
    - Mapping `y_gl = 0.0` directly via `floor(fb_height - y_gl)` yields
      `fb_height` (out of bounds) instead of bottom pixel row `fb_height - 1`.
    - *Mitigation*: Step/floor in OpenGL bottom-left `y_gl`, then convert
      integer row `iy_g9 = (int)fb_height - 1 - iy_gl`.
12. **Claiming `GL_LINE_STIPPLE` support without rendering lines**:
    - Enabling `GL_LINE_STIPPLE` when no line primitive path renders stippled
      lines would be a fake no-op.
    - *Mitigation*: Provide both `game_line_stipple_step()` (for pixel-stepping
      line renderers) and `game_draw_stippled_line()` (full `G9XGPU.DLL`
      stippled line rasterizer), and connect `GL_LINE_STIPPLE`
      into `glEnable`/`glDisable`/`glIsEnabled` **only** alongside active line
      rendering.

### 3. Polygon Stipple (`glPolygonStipple`, `glGetPolygonStipple`, `GL_POLYGON_STIPPLE`)

13. **Row stride ignoring `GL_UNPACK_ALIGNMENT` / `GL_PACK_ALIGNMENT == 8`**:
    - A 32-bit-wide row occupies 4 bytes; under alignment `8`, row stride is
      `8` bytes (4 data bytes + 4 padding bytes). `glGetPolygonStipple` must
      not clobber the 4 padding bytes.
    - *Mitigation*: Compute `stride = (4u + (align - 1u)) & ~(align - 1u)` and
      read/write exactly 4 bytes per row.
14. **Inverted bit order or Y origin**:
    - Polygon stipple is MSB-first within each byte (`(byte >> (7 - (col & 7))) & 1`)
      and row `0` corresponds to OpenGL bottom-left `y_gl % 32 == 0`
      (`((fb_height - 1 - y_g9) & 31)`).
    - *Mitigation*: Anchor bit lookups to `(x_g9 & 31)` and
      `((fb_height - 1 - y_g9) & 31)` with MSB-first bit shifts.
15. **Depth buffer corruption on discarded (`0`-bit) fragments**:
    - Implementing stippling via `G9_TEX` + `G9_BLEND` with `alpha = 0` would
      still execute `G9_ZWRITE` on discarded fragments and conflict with active
      `GL_TEXTURE_2D` or `GL_BLEND`.
    - *Mitigation*: Scan-convert stippled triangles using the exact 1/16
      fixed-point edge equations and top-left rule of `../raster.h`, and emit
      only `1`-bit pixels/horizontal runs through `g9_triangle`/`g9_triangle_ex`.
      Discarded `0`-bit pixels are never submitted, leaving both color and depth
      untouched, while kept pixels genuinely run depth test/write, alpha blend,
      and 2D texturing.
16. **Double-blending, cracks, or out-of-range attribute extrapolation on runs**:
    - Multi-pixel horizontal runs `[x0, x1)` emitted as a quad `[x0+0.25, x1-0.25] x [y+0.25, y+0.75]`
      could extrapolate `z`, color, or UV outside `[0, 1]`/`[-32, 32]` at
      `x0+0.25` or `x1-0.25` when a steep triangle edge passes near `x0+0.5`.
    - *Mitigation*: Test endpoint barycentrics `(a, b, c) >= 0`; if an endpoint
      lies outside the triangle, peel that single boundary pixel into an exact
      1-triangle single-pixel primitive evaluated at `(x + 0.5, y + 0.5)` with
      zero extrapolation. By triangle convexity, the remaining interior quad
      endpoints lie strictly inside `[x_first+0.5, x_last+0.5]` with all
      barycentrics in `[0, 1]`. Quad diagonal orientation follows `raster.h`'s
      `G9Exclusive` rule so odd-length midpoint pixels are rasterized exactly
      once.
17. **Regressing `GLDEMO.EXE`'s single-draw legacy `G9_DRAW` path**:
    - When `GL_POLYGON_STIPPLE` is disabled or the pattern is all-`0xFF`
      (default), `submit_triangle()` must emit the exact original `g9_triangle()`
      call with zero overhead.
    - *Mitigation*: Maintain `poly_stipple_class` (`ALL_ONE` / `ALL_ZERO` /
      `MIXED`) and immediately return `0` from `game_submit_stippled_triangle()`
      whenever disabled or `ALL_ONE`.

### 4. Server Attribute Stack (`glPushAttrib`, `glPopAttrib`)

18. **Rejecting `GL_ALL_ATTRIB_BITS`, `0xFFFFFFFF`, or `0`**:
    - Cinebench and games routinely call `glPushAttrib(GL_ALL_ATTRIB_BITS)` or
      `glPushAttrib(~0u)`.
    - *Mitigation*: Mask `mask &= GL_ALL_ATTRIB_BITS` without error; accept
      `mask == 0` as a valid empty stack frame.
19. **Stack overflow, underflow, and `glBegin`/`glEnd` errors**:
    - Must enforce `GL_INVALID_OPERATION` inside `glBegin`/`glEnd`,
      `GL_STACK_OVERFLOW` at depth `16`, and `GL_STACK_UNDERFLOW` at depth `0`,
      leaving `attrib_top` and all GL state untouched on error.
20. **Cross-group contamination & forgotten derived state**:
    - `GL_ENABLE_BIT` must restore only enable flags (not `depth_func`,
      `sc_x/y/w/h`, `blend_src/dst`, etc.); `GL_POLYGON_BIT` restores
      `GL_POLYGON_STIPPLE` enable but not the 32×32 pattern;
      `GL_POLYGON_STIPPLE_BIT` restores the 32×32 pattern (and recomputes
      `poly_stipple_class`) but not the enable flag; `GL_COLOR_BUFFER_BIT` must
      restore both `clear_rgba[4]` and cached `clear_argb`; `GL_LIGHTING_BIT`
      must include `shade_model`; `GL_TRANSFORM_BIT` must include `matrix_mode`
      but **not** matrix stack contents; client pixel-store alignments
      (`pack_alignment`/`unpack_alignment`) must **not** be saved/restored.
21. **Texture binding restoration after deletion (`GL_TEXTURE_BIT`)**:
    - Saving raw `bound_tex_slot` breaks if textures are deleted/reallocated
      between push and pop; texture parameters (`wrap_s`, `wrap_t`,
      `min_filter`, `mag_filter`) of the bound object must also be saved and
      restored per OpenGL 1.1 Table 6.14.
    - *Mitigation*: Save texture `name` and wrap/filter params; on pop, look up
      `find_tex_slot(ctx, name)`, re-create via `alloc_tex_slot(ctx, name)` if
      deleted (guarding table exhaustion with `GL_OUT_OF_MEMORY` and safe slot
      `0` fallback), and restore wrap/filter params.
22. **`GL_CURRENT_BIT` restoring raster position directly**:
    - Popping `GL_CURRENT_BIT` must restore `raster_pos`, `raster_valid`,
      `raster_distance`, `raster_color`, `raster_texcoord`, and `raster_index`
      directly without re-transforming through current matrices.

### 5. Win9x i486 Freestanding PE32 & Compiler Hazards

23. **Implicit `memcpy`/`memset` or `libgcc` 64-bit divide libcalls**:
    - Struct copies or non-volatile byte loops under `-Os -fno-builtin -nostdlib`
      can emit unresolved `memcpy`/`memset`; 64-bit `/` or `%` pulls in
      `__divdi3`/`__moddi3`.
    - *Mitigation*: Use `volatile unsigned char *` byte helpers and explicit
      field copies; keep triangle edge math in 32-bit `int` (max `2 * 10240 *
      7680 = 157,286,400 << INT_MAX`) and barycentric weights in hardware x87
      `double`/`float`.
24. **Strict `-Wall -Wextra -Werror -Wpedantic -Wconversion -Wshadow` & `@N` ABI**:
    - Unused optional static hooks fail `-Werror=unused-function`; Win32
      stdcall promotes `GLshort`/`GLushort` arguments to 4 stack bytes each.
    - *Mitigation*: Prefix all internal symbols with `game_`/`G9Game`, annotate
      hooks with `G9GAME_UNUSED`, cast narrowing conversions explicitly, and
      verify every `@N` decoration with `i686-w64-mingw32-nm` and `objdump`.

---

## Exported OpenGL 1.1 Functions & Win32 Stdcall `@N` Byte Counts

Total: **29 exports** to add to `g9xgl.def` (automatically inherited by
`compat/Makefile` into `OPENGL32.DLL`).

| Export (`g9xgl.def` entry) | Stack Bytes | Category |
|---|---|---|
| `glGetPolygonStipple@4` | 4 | Polygon stipple |
| `glLineStipple@8` | 8 | Line stipple |
| `glPolygonStipple@4` | 4 | Polygon stipple |
| `glPopAttrib@0` | 0 | Server attrib stack |
| `glPushAttrib@4` | 4 | Server attrib stack |
| `glRasterPos2d@16` | 16 | Raster position |
| `glRasterPos2dv@4` | 4 | Raster position |
| `glRasterPos2f@8` | 8 | Raster position |
| `glRasterPos2fv@4` | 4 | Raster position |
| `glRasterPos2i@8` | 8 | Raster position |
| `glRasterPos2iv@4` | 4 | Raster position |
| `glRasterPos2s@8` | 8 | Raster position |
| `glRasterPos2sv@4` | 4 | Raster position |
| `glRasterPos3d@24` | 24 | Raster position |
| `glRasterPos3dv@4` | 4 | Raster position |
| `glRasterPos3f@12` | 12 | Raster position |
| `glRasterPos3fv@4` | 4 | Raster position |
| `glRasterPos3i@12` | 12 | Raster position |
| `glRasterPos3iv@4` | 4 | Raster position |
| `glRasterPos3s@12` | 12 | Raster position |
| `glRasterPos3sv@4` | 4 | Raster position |
| `glRasterPos4d@32` | 32 | Raster position |
| `glRasterPos4dv@4` | 4 | Raster position |
| `glRasterPos4f@16` | 16 | Raster position |
| `glRasterPos4fv@4` | 4 | Raster position |
| `glRasterPos4i@16` | 16 | Raster position |
| `glRasterPos4iv@4` | 4 | Raster position |
| `glRasterPos4s@16` | 16 | Raster position |
| `glRasterPos4sv@4` | 4 | Raster position |

---

## Integration

The fixed-function path shares clipping and fragment state across primitive
types. `primitives.h` connects lines and points to the same backend as the
triangles. `raster_pixels.h` consumes raster positions for bitmaps and pixel
rectangles. `server_state.h` extends attribute slots with lighting, fog and
alpha state. See the [public client](../../../tools/win9x/lab/glgame.c) for
executable coverage.
