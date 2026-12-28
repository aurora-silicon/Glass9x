# Glass9x Win32 OpenGL 1.1 Game Client (`GLGAME.EXE`) — Failure Modes & Test Specification

Per repository testing policy (`AGENTS.md`), this document records failure modes
first (before implementing `glgame.c`), followed by the standard Khronos OpenGL 1.1
end-to-end test design, allowed ABI/symbol boundaries, serial log format, and
cross-compilation command for `tools/win9x/lab/glgame.c`.

`GLGAME.EXE` is an unmodified standard Win32 OpenGL 1.1 client linked strictly
against `-lopengl32 -lgdi32 -luser32 -lkernel32` (Win95–Me i486 PE32, no CRT,
entry `WinMainCRTStartup@0`, zero private Glass9x headers or calls), using the
same `320x240` `CS_OWNDC` window, GDI32 pixel-format interop, and Win9x-only
COM1 `0x3F8` logging discipline as `drivers/graphics/compat/gltest.c`.

---

## 1. Failure Modes (Recorded Pre-Implementation)

### A. Win9x PE32, i486 ISA, Freestanding ABI & Symbol Import Failures

1. **FM-A1: Unexported OpenGL 1.1 symbol import breaks app-local `OPENGL32.DLL` load**
   - *Failure*: Importing convenience or optional OpenGL 1.1 symbols not exported
     by Glass9x's app-local `OPENGL32.DLL` (such as `glInterleavedArrays`,
     `glArrayElement`, `glGetPointerv`, `glNormalPointer`, `glIndexPointer`,
     `glEdgeFlagPointer`, `glPushClientAttrib`, `glPopClientAttrib`,
     `glRasterPos2f`/`3f`/`4f`, `glGetDoublev`, `glColorMask`, `glBitmap`) fails
     at Win9x PE load time or during `compat/Makefile` cross-export verification.
   - *Mitigation*: Restrict `OPENGL32.dll` imports strictly to existing
     `drivers/graphics/gl/g9xgl.def` exports + core vertex arrays
     (`glEnableClientState`, `glDisableClientState`, `glVertexPointer`,
     `glColorPointer`, `glTexCoordPointer`, `glDrawArrays`, `glDrawElements`) +
     `glPushAttrib`, `glPopAttrib`, `glRasterPos2i`, `glLineStipple`,
     `glPolygonStipple`, `glGetPolygonStipple`. Interleaved vertex buffers are
     bound through separate `glVertexPointer` / `glColorPointer` /
     `glTexCoordPointer` calls with explicit non-zero byte stride.

2. **FM-A2: Freestanding / i486 / Win95 RTM ABI regressions (`BaseOfData == 0`, `___chkstk_ms`, `memcpy`, CRT/libgcc)**
   - *Failure*: Zero `.data` causes `BaseOfData == 0` (rejected by Win9x); stack
     frames >= 4 KiB cause MinGW-w64 to emit `___chkstk_ms`; struct zero-init or
     copies emit `memset`/`memcpy`; `float->unsigned` casts emit `__fixunssfsi`;
     `wsprintfA` does not support `%f`; non-i486 opcodes (`cmov*`, `fcomi*`,
     `nopl`, MMX/SSE) fault on i486; unconditional `outb 0x3f8` faults on NT/Wine.
   - *Mitigation*: Keep `static volatile DWORD g_data_anchor` in `.data`; place
     large vertex arrays and report buffers in file-scope `static` storage so all
     stack frames stay < 1 KiB; use explicit `volatile`-byte `zero_bytes` /
     `copy_bytes` helpers; format floats via signed `int` fixed-point scaling;
     gate COM1 `outb 0x3f8` on `GetVersionExA` confirming Win9x major 4 (and
     absence of `/nomarkers`); verify scratch cross-build PE headers, imports,
     and full disassembly with `i686-w64-mingw32-objdump`.

3. **FM-A3: Win9x GDI32 <-> app-local `OPENGL32.DLL` split-DLL or recursion failure**
   - *Failure*: Missing `CS_OWNDC`, skipping initial `GetPixelFormat(hdc) == 0`
     probe, calling `wglChoosePixelFormat`/`wglSetPixelFormat`/`wglSwapBuffers`
     directly instead of GDI32, or failing to check `GL_DOUBLEBUFFER == 1` and
     `GL_VENDOR` can hide split-DLL forwarding or silent fallback to Microsoft's
     system `OPENGL32.DLL`.
   - *Mitigation*: Follow `gltest.c`'s exact `CS_OWNDC` window, `AdjustWindowRect`
     (`320x240` at `(32,32)` within `640x480`), GDI32 `GetPixelFormat`/`ChoosePixelFormat`/
     `SetPixelFormat`/`DescribePixelFormat`/`SwapBuffers`, `GL_DOUBLEBUFFER == 1`,
     vendor classification, `/glass9x` flag, and `glFinish()` -> `glReadPixels()`
     before `SwapBuffers()` ordering.

4. **FM-A4: Stopping on first failure hides downstream regressions**
   - *Failure*: Aborting on the first mismatched assertion masks secondary bugs
     in `glDrawElements`, `glPushAttrib`, `glRasterPos2i`, or `glPolygonStipple`
     during a single guest boot.
   - *Mitigation*: Once the GL context is active, run every stage independently
     with clean GL state reset between stages, log every individual failing
     assertion with `[GLGAME] FAIL <stage>.<check>: <detail>`, accumulate
     pass/fail counts, emit `[GLGAME] PASS` only when zero assertions failed
     (exit code `0`), and emit `[GLGAME] FAIL ...` with nonzero exit code
     otherwise.

---

### B. Vertex Array & Interleaved Geometry Failures

5. **FM-B1: Byte stride ignored, miscomputed as element count, or assumed tightly packed**
   - *Failure*: Treating `stride` as zero, multiplying `stride` by component
     size, or advancing by `size * sizeof(type)` instead of byte offset `i * stride`
     reads corrupted vertices/colors/UVs after index 0.
   - *Mitigation*: Use a 28-byte `GameVert` struct (`3*GLfloat` pos, `4*GLubyte`
     RGBA, `2*GLfloat` UV, `4`-byte sentinel padding so `stride == 28 != 24`)
     bound via separate `glVertexPointer`/`glColorPointer`/`glTexCoordPointer`,
     plus tightly-packed (`stride == 0`) 3-byte `GL_UNSIGNED_BYTE` RGB and
     2-component `GL_SHORT`/`GL_INT` vertex arrays.

6. **FM-B2: `glDrawArrays` `first` offset ignored or `GL_TRIANGLE_STRIP` winding parity broken**
   - *Failure*: Ignoring `first > 0` draws from vertex 0 instead of `first * stride`.
     Failing to alternate winding parity on odd strip triangles causes the second
     triangle of a `GL_TRIANGLE_STRIP` quad to be culled under `GL_CULL_FACE`.
   - *Mitigation*: Draw a `GL_TRIANGLE_STRIP` floor quad with `GL_CULL_FACE`
     (`GL_BACK`, `GL_CCW`) enabled and probe interior pixels of BOTH triangles,
     and draw a second geometry block using `glDrawArrays(..., first = 4, count = 6)`.

7. **FM-B3: `glDrawElements` index type bugs (signed byte sign-extension, 8-bit truncation, 16-bit stride confusion)**
   - *Failure*: Reading `GL_UNSIGNED_BYTE` via signed `char` sign-extends indices
     `>= 128` to negative offsets; truncating `GL_UNSIGNED_SHORT` to 8 bits wraps
     indices `>= 256`; reading `GL_UNSIGNED_INT` with 2-byte stride reads the
     high halfword `0` of index 0 as index 1.
   - *Mitigation*: Exercise all three Khronos GL 1.1 index types with
     non-trivial indices: `GL_UNSIGNED_BYTE` at `{128,129,130,131}`,
     `GL_UNSIGNED_SHORT` at `{256,257,258,259}` (plus shared-vertex mesh indices),
     and `GL_UNSIGNED_INT` at `{18..21}` and `{260..263}`.

8. **FM-B4: `GL_VERTEX_ARRAY` / `GL_COLOR_ARRAY` / `GL_TEXTURE_COORD_ARRAY` enable gating & indeterminate current color**
   - *Failure*: Drawing when `GL_VERTEX_ARRAY` is disabled (should emit zero
     vertices with `GL_NO_ERROR`); reading bound `glColorPointer` when
     `GL_COLOR_ARRAY` is disabled instead of current `glColor*`; assuming
     `GL_CURRENT_COLOR` is preserved after a color-array draw (Khronos GL 1.1
     specifies it is indeterminate).
   - *Mitigation*: Explicitly verify disabled `GL_VERTEX_ARRAY` leaves target
     pixels untouched with `GL_NO_ERROR`; explicitly re-issue `glColor4ub` before
     drawing with `GL_COLOR_ARRAY` disabled and verify the current color overrides
     decoy dark colors in the bound vertex array; verify both `GL_REPLACE` (with
     contrasting dark array color) and `GL_MODULATE` (with half-intensity array
     color) on textured indexed crates.

9. **FM-B5: Component conversion & type coverage (`GL_SHORT`, `GL_INT`, `GL_FLOAT`, `GL_DOUBLE`, `GL_UNSIGNED_BYTE`)**
   - *Failure*: Accepting only `GL_FLOAT` vertices or omitting `/ 255.0f`
     normalization on `GL_UNSIGNED_BYTE` colors, or failing to default missing
     components (`z = 0, w = 1` for `size = 2`; `a = 1` for `size = 3` color).
   - *Mitigation*: Exercise `(3, GL_FLOAT)` + `(4, GL_UNSIGNED_BYTE)`,
     `(2, GL_SHORT)` + `(3, GL_FLOAT)`, `(2, GL_INT)` + `(3, GL_UNSIGNED_BYTE)`,
     and `(3, GL_DOUBLE)` + `(4, GL_FLOAT)` across `GL_TRIANGLES`,
     `GL_TRIANGLE_STRIP`, `GL_TRIANGLE_FAN`, `GL_QUADS`, `GL_QUAD_STRIP`, and
     `GL_POLYGON`.

10. **FM-B6: Invalid pointer/draw arguments corrupting state or missing Khronos error codes**
    - *Failure*: Invalid `size`, `type`, negative `stride`, negative `count`,
      unknown `mode`, invalid `glEnableClientState` enum, or calling
      `glDrawArrays`/`glDrawElements` inside `glBegin`/`glEnd` either fails to
      set the exact Khronos error (`GL_INVALID_VALUE`, `GL_INVALID_ENUM`,
      `GL_INVALID_OPERATION`) or mutates previously bound valid pointer state.
    - *Mitigation*: Query pointer state before and after every invalid call to
      confirm both the exact Khronos error and unchanged valid state. Never pass
      `NULL` data pointers on non-zero draw/stipple calls (UB per Khronos).

---

### C. `glPushAttrib` / `glPopAttrib` Failures

11. **FM-C1: Ignoring `mask` (blind full-context save/restore) or single-slot non-stack storage**
    - *Failure*: Saving/restoring the entire context regardless of `mask`
      clobbers unmasked mutations on `glPopAttrib()`; storing only a single
      saved snapshot breaks nested push/pop.
    - *Mitigation*: Execute a 2-level nested push (`GL_ALL_ATTRIB_BITS` at level 1,
      `GL_DEPTH_BUFFER_BIT | GL_SCISSOR_BIT` at level 2), mutate both masked and
      unmasked groups at level 2, verify level-2 pop restores ONLY depth/scissor
      while preserving level-2 cull/stipple mutations, and verify level-1 pop
      restores all level-0 state.

12. **FM-C2: Empty mask `glPushAttrib(0)`, stack depth tracking, overflow & underflow**
    - *Failure*: Treating `mask == 0` as an error or no-op (Khronos GL 1.1
      requires it to push an empty frame and increment `GL_ATTRIB_STACK_DEPTH`);
      failing to emit `GL_STACK_UNDERFLOW` at depth 0 or `GL_STACK_OVERFLOW`
      past `GL_MAX_ATTRIB_STACK_DEPTH` (>= 16); corrupting stack depth on error.
    - *Mitigation*: Verify initial `GL_ATTRIB_STACK_DEPTH == 0`,
      `GL_MAX_ATTRIB_STACK_DEPTH >= 16`, `glPushAttrib(0)` depth `0 -> 1 -> 0`
      without reverting mutations, underflow at depth 0, and overflow past
      `GL_MAX_ATTRIB_STACK_DEPTH` (when `<= 64`).

13. **FM-C3: Client state erroneously reverted by server `glPushAttrib`/`glPopAttrib`**
    - *Failure*: Saving vertex array enable flags (`GL_VERTEX_ARRAY`, etc.)
      inside `glPushAttrib(GL_ALL_ATTRIB_BITS)` violates Khronos GL 1.1 (vertex
      arrays are client state, not server attrib state).
    - *Mitigation*: Toggle `GL_VERTEX_ARRAY` inside `glPushAttrib(GL_ALL_ATTRIB_BITS)`
      ... `glPopAttrib()` and assert the toggle persists after `glPopAttrib()`.

14. **FM-C4: Restored state reflected in getters but not in live rendering pipeline**
    - *Failure*: `glPopAttrib()` updates cached query fields without invalidating
      derived backend/render state (viewport, scissor, clear color, depth func,
      cull mode, bound texture/env).
    - *Mitigation*: Sabotage clear color, viewport, scissor, depth func
      (`GL_NEVER`), cull (`GL_FRONT_AND_BACK`), and texture state inside
      `glPushAttrib(GL_ALL_ATTRIB_BITS)` ... `glPopAttrib()`, then clear, draw a
      textured indexed crate, and verify restored pixels via `glReadPixels()`.

---

### D. `glRasterPos2i` & Stipple State Failures

15. **FM-D1: `glRasterPos2i` missing MVP/viewport/depth-range transform or 6-plane clip invalidation**
    - *Failure*: Storing raw `(x, y)` without applying `GL_MODELVIEW`,
      `GL_PROJECTION`, `GL_VIEWPORT`, and `GL_DEPTH_RANGE`; failing to clip
      against all 6 frustum planes (`-w <= x,y,z <= w`); treating clipped raster
      positions as a GL error instead of setting `GL_CURRENT_RASTER_POSITION_VALID = GL_FALSE`
      with `GL_NO_ERROR`; failing to recover `GL_TRUE` on a subsequent in-bounds
      call; or aliasing `GL_CURRENT_RASTER_COLOR`/`TEXTURE_COORDS` to live
      `cur_color`/`cur_texcoord` instead of latching them at `glRasterPos2i` time.
    - *Mitigation*: Verify initial `(0,0,0,1)` / `TRUE` / `(1,1,1,1)` / `(0,0,0,1)`,
      ortho identity transform, latched color/texcoord immunity to later
      `glColor4f`/`glTexCoord2f`, combined `glTranslatef` + sub-viewport +
      non-default `glDepthRange(0.2, 0.8)`, all 5 out-of-frustum invalidations
      (`-X`, `+X`, `-Y`, `+Y`, near-Z) with recovery, `GL_CURRENT_BIT` push/pop,
      and `GL_INVALID_OPERATION` inside `glBegin`/`glEnd`.

16. **FM-D2: `glLineStipple` clamping vs error, and `glPolygonStipple` 128-byte alignment/layout**
    - *Failure*: Rejecting out-of-range `factor` (`<= 0` or `> 256`) with an error
      instead of clamping to `[1, 256]` per Khronos GL 1.1; sign-extending
      16-bit pattern `>= 0x8000` in `glGetIntegerv(GL_LINE_STIPPLE_PATTERN)`;
      corrupting byte/row order or failing to initialize the 32x32 polygon
      stipple mask to 128 bytes of `0xFF`; or misaligning rows when
      `GL_PACK_ALIGNMENT`/`GL_UNPACK_ALIGNMENT` is `8`.
    - *Mitigation*: Set `GL_UNPACK_ALIGNMENT` / `GL_PACK_ALIGNMENT` in `{1, 4}`
      (4 bytes/row = 128 bytes); verify initial `0xFFFF` / `1` and all-`0xFF`
      128-byte polygon stipple; test `factor` clamping (`0 -> 1`, `-12 -> 1`,
      `500 -> 256`, `7 -> 7`) with high-bit patterns (`0xA55A`, `0xF00D`);
      verify asymmetric 128-byte `glPolygonStipple` / `glGetPolygonStipple`
      round-trips; test `GL_LINE_BIT` and `GL_POLYGON_STIPPLE_BIT` isolation;
      verify `glEnable(GL_LINE_STIPPLE)` / `glEnable(GL_POLYGON_STIPPLE)`
      self-consistently (either Khronos enable + push/pop or fail-closed
      `GL_INVALID_OPERATION` with `glIsEnabled == GL_FALSE`); and test
      `GL_INVALID_OPERATION` inside `glBegin`/`glEnd`.

---

## 2. Test Stages & Expected Interior Pixels

All rendering uses a `320x240` client window (`<= 640x480`), `GL_RGBA` / `GL_RGB`
`GL_UNSIGNED_BYTE` readback via `glReadPixels()` after `glFinish()` and before
`SwapBuffers()`, and only supported `glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT)`
and fixed-function states (`GL_NEAREST`, `GL_CLAMP`, `GL_REPLACE`/`GL_MODULATE`,
`GL_LESS`, `GL_SRC_ALPHA`/`GL_ONE_MINUS_SRC_ALPHA`).

| Stage | Marker | What is Verified |
|---|---|---|
| Setup | `window`, `pf`, `ctx`, `vendor` | `320x240` `CS_OWNDC` window, GDI32 PF interop (`GetPixelFormat==0` pre-set, `GL_DOUBLEBUFFER==1`), WGL context, vendor classification (`tol_exact=1, tol_blend=2` on Glass9x; `8/10` otherwise) |
| 1 | `defaults` | Initial GL 1.1 query values for vertex/color/texcoord arrays, attrib stack depth/max (`0`, `>=16`), raster pos/valid/color/texcoord, line stipple (`0xFFFF`, `1`), 128-byte polygon stipple (`0xFF`) |
| 2 | `scene` | Interleaved 28-byte `GameVert` (separate `glVertexPointer`/`glColorPointer`/`glTexCoordPointer` with non-zero stride `28`): sky clear `(20,30,50)`, `glDrawArrays(GL_TRIANGLE_STRIP)` floor with `GL_CULL_FACE` (both triangles probed), `glDrawArrays` with `first=4` pad `(40,80,200)`, `glDrawElements(GL_UNSIGNED_SHORT)` far ridge depth reject/pass, `glDrawElements(GL_UNSIGNED_SHORT)` textured `GL_REPLACE` crate (all 4 texel centers), `glDrawElements(GL_UNSIGNED_INT)` textured `GL_MODULATE` crate under `glPushMatrix`/`glTranslatef`/`glPopMatrix` (all 4 texels), `glDrawArrays(GL_QUADS)` blended HUD visor `(120,100,120)`, disabled `GL_COLOR_ARRAY` constant-color beacon `(220,160,40)`, disabled `GL_VERTEX_ARRAY` no-op, `GL_RGB` + `GL_RGBA` readback, and `SwapBuffers(hdc)` |
| 3 | `arrays_ext` | `GL_UNSIGNED_BYTE` indices `{128..131}`, `GL_UNSIGNED_SHORT` indices `{256..259}`, `GL_UNSIGNED_INT` indices `{260..263}`, `stride=0` `(2, GL_SHORT)` + `(3, GL_FLOAT)` `GL_TRIANGLE_FAN`, `stride=0` `(2, GL_INT)` + `(3, GL_UNSIGNED_BYTE)` `GL_QUAD_STRIP`, interleaved `(3, GL_DOUBLE)` + `(4, GL_FLOAT)` `GL_POLYGON`, textured `glDrawArrays(GL_QUADS)` with `stride=0` texcoords, zero-count `DrawArrays`/`DrawElements` no-ops |
| 4 | `rasterpos` | `glRasterPos2i` ortho transform, color/texcoord latching vs later mutations, `glTranslatef` + sub-viewport + `glDepthRange(0.2,0.8)`, out-of-frustum invalidation on `-X`, `+X`, `-Y`, `+Y`, near-Z and recovery, plus `glFrustum` perspective `w_clip = 2.0` and behind-camera `w_clip < 0` invalidation |
| 5 | `stipple` | `glLineStipple` clamping (`0->1`, `-12->1`, `500->256`, `7->7`) & pattern queries, asymmetric 128-byte `glPolygonStipple` / `glGetPolygonStipple` round-trips, `GL_LINE_STIPPLE` / `GL_POLYGON_STIPPLE` enable consistency |
| 6 | `attrib` | `glPushAttrib(0)`, underflow at depth 0, 2-level nested LIFO with selective mask isolation (`GL_DEPTH_BUFFER_BIT | GL_SCISSOR_BIT` inside `GL_ALL_ATTRIB_BITS`), `GL_CURRENT_BIT` / `GL_TEXTURE_BIT` / `GL_LINE_BIT` / `GL_POLYGON_STIPPLE_BIT` / `GL_POLYGON_BIT` / `GL_VIEWPORT_BIT` / `GL_COLOR_BUFFER_BIT` / `GL_LIGHTING_BIT` / `GL_TRANSFORM_BIT` restore, client-state independence, stack overflow past `GL_MAX_ATTRIB_STACK_DEPTH`, and end-to-end rendered pixel proof after `glPopAttrib()` |
| 7 | `errors` | Invalid `glEnableClientState`/`glDisableClientState` enums, invalid `Vertex`/`Color`/`TexCoord` pointer size/type/stride with unchanged-state checks, invalid `DrawArrays`/`DrawElements` mode/count/type, and `GL_INVALID_OPERATION` inside `glBegin`/`glEnd` for `DrawArrays`, `DrawElements`, `PushAttrib`, `PopAttrib`, `RasterPos2i`, `LineStipple`, `PolygonStipple`, `GetPolygonStipple` |

---

## 3. Command-Line Switches, Serial Output & Exit Codes

Optional switches (matching `gltest.c`):
- `/glass9x` — Require `GL_VENDOR == "Glass9x"` (exit `10` otherwise).
- `/nomarkers` — Suppress Win9x COM1 `0x3F8` output.
- `/nofile` — Skip writing `GLGAME.TXT`.
- `/out:<path>` — Write text report to `<path>` instead of sibling `GLGAME.TXT`.

Expected Win9x COM1 markers on a passing run:

```text
[GLGAME] start
[GLGAME] window ok
[GLGAME] pf ok
[GLGAME] ctx ok
[GLGAME] vendor glass9x
[GLGAME] defaults ok
[GLGAME] scene ok
[GLGAME] arrays_ext ok
[GLGAME] rasterpos ok
[GLGAME] stipple ok
[GLGAME] attrib ok
[GLGAME] errors ok
[GLGAME] cleanup ok
[GLGAME] summary pass=<P> fail=0
[GLGAME] PASS
```

On any assertion failure, `GLGAME.EXE` emits a detailed line
`[GLGAME] FAIL <stage>.<check>: <detail>` without stopping subsequent checks,
marks `[GLGAME] <stage> fail count=<N>`, writes full diagnostics to `GLGAME.TXT`,
emits `[GLGAME] FAIL code=<C> fails=<F>`, and exits with a nonzero code (`0` on
complete pass).

---

## 4. Compilation Command

Cross-compile on macOS/Linux with MinGW-w64 `i686-w64-mingw32-gcc` (Win95–Me
i486 PE32, no CRT, strict warnings, standard Win32 OpenGL 1.1 imports only):

```sh
i686-w64-mingw32-gcc \
  -std=c99 -Os -march=i486 -mtune=i486 -mno-sse -mno-mmx \
  -Wall -Wextra -Werror -Wpedantic -Wconversion -Wshadow \
  -ffreestanding -fno-builtin -fno-stack-protector \
  -fno-asynchronous-unwind-tables -fno-unwind-tables \
  -fno-ident -fno-tree-loop-distribute-patterns \
  -DWINVER=0x0400 -D_WIN32_WINDOWS=0x0400 -D_WIN32_WINNT=0x0400 \
  -DWIN32_LEAN_AND_MEAN \
  tools/win9x/lab/glgame.c \
  -o build/GLGAME.EXE \
  -nostdlib -s \
  -Wl,--subsystem,windows:4.0 \
  -Wl,--major-os-version,4,--minor-os-version,0 \
  -Wl,--major-subsystem-version,4,--minor-subsystem-version,0 \
  -Wl,--no-insert-timestamp \
  -Wl,-e,_WinMainCRTStartup@0 \
  -lopengl32 -lgdi32 -luser32 -lkernel32
```

For runtime execution on Windows 95/98/98 SE/Me, stage `GLGAME.EXE` beside the
app-local `OPENGL32.DLL` and `G9XGPU.DLL` (never replacing
`C:\WINDOWS\SYSTEM\OPENGL32.DLL`).

---

## 5. Opt-In Extended OpenGL 1.1 Compatibility Suite (`/compat`)

Passing `/compat` runs an independent end-to-end verification pass for the
expanded OpenGL 1.1 compatibility layer **without** altering the default 32-draw
trace, default COM1 markers, or `[GLGAME] summary pass=270 fail=0` contract.

### Pre-Implementation Failure Modes Covered by `/compat`

- **FM-E1: Typed overload & `glRect*` math bugs**: Signed integer normalization
  (`glColor3b`/`4s`/`4i`, `glNormal3b`/`3s`), unsigned `glColor4us`/`4ui`,
  `glTexCoord{1,3,4}*` projective `q` divide, `glVertex4i`/`4s`, `glEdgeFlag`,
  `glIndex*`, and `glRect{i,f,d,s}` winding/fill.
- **FM-E2: Texture matrix, `glTexGen*`, 1D/proxy/copy textures, `GL_INTENSITY`, & `GL_DST_COLOR`**:
  `GL_TEXTURE` matrix translation/scale, `GL_OBJECT_LINEAR`/`GL_EYE_LINEAR`/
  `GL_SPHERE_MAP`, `GL_TEXTURE_1D` upload/sample + 2D precedence over 1D,
  `GL_PROXY_TEXTURE_2D` valid vs oversized queries, `glCopyTexImage2D`/
  `glCopyTexSubImage2D`/`glGetTexImage`, `GL_INTENSITY` internal format,
  `glPrioritizeTextures`/`glAreTexturesResident`, `glBlendFunc(GL_DST_COLOR, GL_ZERO)`,
  and post-texture hardware `GL_FOG` on textured triangles (`GL_REPLACE` and `GL_MODULATE`).
- **FM-E3: User clip planes, `GL_COLOR_MATERIAL`, `glColorMask`, `glPolygonMode`, `glPolygonOffset`, `glLogicOp`**:
  `glClipPlane`/`glGetClipPlane` eye-space transform & half-plane clipping,
  `glColorMaterial` tracking and material-override ordering, Z-prepass
  `glColorMask(0,0,0,0)` and partial-channel `glColorMask(1,0,0,1)`,
  wireframe `glPolygonMode(GL_FRONT_AND_BACK, GL_LINE)` honoring `glEdgeFlag`,
  `glPolygonOffset` coplanar depth separation, and `GL_COLOR_LOGIC_OP` (`GL_XOR`/`GL_INVERT`).
- **FM-E4: Pixel transfer, pixel maps, pixel store sub-rects, pixel zoom, `glCopyPixels`**:
  `GL_UNPACK_ROW_LENGTH`/`SKIP_PIXELS`/`SKIP_ROWS` sub-rectangle upload,
  `GL_PACK_ROW_LENGTH`/`SKIP_PIXELS`/`SKIP_ROWS` + `GL_FLOAT` readback,
  `glPixelTransferf` scale/bias, `glPixelMapfv` + `GL_MAP_COLOR` channel remap,
  `glPixelZoom` magnification/flip, and overlapping `glCopyPixels`.
- **FM-E5: Display lists, selection, feedback, evaluators, and `GL_LINE_LOOP` arrays**:
  `glGenLists`/`glNewList`/`glCallList`/`glCallLists`/`glListBase`/`glIsList`/
  `glDeleteLists` (including compile-time vertex-array dereference & nesting),
  `glSelectBuffer`/`glRenderMode(GL_SELECT)` hit records + name stack + min/max Z,
  `glFeedbackBuffer`/`glRenderMode(GL_FEEDBACK)` tokens + `glPassThrough`,
  `glMap1f`/`glMap2f`/`glEvalCoord*`/`glEvalMesh*` + `GL_AUTO_NORMAL`,
  `glDrawArrays(GL_LINE_LOOP)` closing segment, and `glAccum` / stencil fail-closed checks.

Expected `/compat` markers: `[GLGAME] compat_overloads ok`,
`[GLGAME] compat_tex_fog ok`, `[GLGAME] compat_clip_mat_mask ok`,
`[GLGAME] compat_pixels ok`, `[GLGAME] compat_dlist_eval_sf ok`,
followed by `[GLGAME] compat summary pass=<P> fail=0` and `[GLGAME] PASS`.
