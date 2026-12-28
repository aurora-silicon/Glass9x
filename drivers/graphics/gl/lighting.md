# Glass9x G9XGL Fixed-Function Vertex Lighting & Fog (`lighting.h`)

Pre-implementation failure-mode analysis, design specification, integration
contract, and end-to-end verification notes for OpenGL 1.1 fixed-function
vertex lighting and fog in `drivers/graphics/gl/lighting.h` (included at the
end of `drivers/graphics/gl/g9xgl.c`).

---

## 1. Failure Modes (Documented Before Implementation)

### 1.1 Coordinate-Space, Matrix-Timing & Normal-Transform Failures

1. **Transforming light `GL_POSITION` or `GL_SPOT_DIRECTION` at draw time instead of specification time**:
   - OpenGL 1.1 Section 2.13.2 requires `GL_POSITION` to be multiplied by the
     current `GL_MODELVIEW` matrix `M` at the exact time `glLightfv`/`glLightiv`
     is called, and `GL_SPOT_DIRECTION` to be multiplied by the upper-left 3x3
     `M_u` at specification time. Transforming them inside `light_vertex()`
     breaks world/eye-space lights whenever objects subsequently push/rotate/
     translate `GL_MODELVIEW`.
   - *Mitigation*: Transform and store both `position` (`M * p`) and
     `spot_direction` (`M_u * d`) in eye coordinates inside `glLightfv`/
     `glLightiv`, preserving those eye-space values for `glGetLight*`.

2. **Wrong normal transformation matrix or `float` determinant underflow**:
   - Multiplying surface normals by `M_u` instead of `(M_u^-1)^T` tilts normals
     under non-uniform scaling (e.g. `glScalef(2, 1, 1)`).
   - Computing the 3x3 cofactor/determinant in single-precision `float`
     underflows to `0` on valid small uniform scales (e.g. `1e-12`), dividing
     by `|det|` instead of signed `det` breaks reflections (`glScalef(-1,1,1)`),
     and dividing by `0` on singular matrices (`glScalef(1, 1, 0)`) produces
     `NaN`/`Inf`.
   - *Mitigation*: Compute the cofactor matrix `cof(M_u)` and signed `det` in
     `double` precision (`(M_u^-1)^T = cof(M_u) / det`). When `|det| > 1e-300`,
     scale by `1.0 / det`; on singular `M_u`, fall back to `cof(M_u) * n`
     without dividing by zero.

3. **Stale normal matrix cache due to `ctx->mvp_dirty` clearing in `glBegin`**:
   - `g9xgl.c` calls `update_mvp(ctx)` inside `glBegin()`, clearing
     `ctx->mvp_dirty = 0` before `emit_vertex()` calls `light_vertex()`.
   - *Mitigation*: Never key normal-matrix invalidation off `ctx->mvp_dirty`.
     Cache the 9 floats of `M_u` inside the static lighting state and recompute
     the inverse-transpose whenever any entry differs (and invalidate in
     `light_reset()`).

4. **Incorrect `GL_NORMALIZE` semantics or zero-length normal division by zero**:
   - Normalizing unconditionally breaks apps expecting scaled normals when
     `GL_NORMALIZE` is disabled; failing to normalize when `GL_NORMALIZE` is
     enabled breaks scaled meshes; dividing by zero on `(0, 0, 0)` emits `NaN`.
   - *Mitigation*: Normalize `n_e` only when `GL_NORMALIZE` is enabled, and
     guard `len > 1.0e-30f` (yielding `(0, 0, 0)` on zero normals).

### 1.2 Lighting Equation, Material & Unsupported-Mode Failures

5. **Wrong OpenGL 1.1 initial defaults**:
   - `GL_LIGHT0` defaults to `GL_DIFFUSE = (1,1,1,1)`, `GL_SPECULAR = (1,1,1,1)`,
     while `GL_LIGHT1..7` default to `(0,0,0,1)`. All lights default to
     `GL_AMBIENT = (0,0,0,1)`, `GL_POSITION = (0,0,1,0)`,
     `GL_SPOT_DIRECTION = (0,0,-1)`, `GL_SPOT_EXPONENT = 0`,
     `GL_SPOT_CUTOFF = 180`, `(k0, k1, k2) = (1, 0, 0)`.
   - Light model defaults to `GL_LIGHT_MODEL_AMBIENT = (0.2,0.2,0.2,1.0)`,
     `GL_LIGHT_MODEL_LOCAL_VIEWER = 0`, `GL_LIGHT_MODEL_TWO_SIDE = 0`.
   - Front and back materials default to `GL_AMBIENT = (0.2,0.2,0.2,1.0)`,
     `GL_DIFFUSE = (0.8,0.8,0.8,1.0)`, `GL_SPECULAR = (0,0,0,1)`,
     `GL_EMISSION = (0,0,0,1)`, `GL_SHININESS = 0`.
   - *Mitigation*: Initialize every field explicitly in `light_reset()`, invoked
     from `init_context_state()` on every context creation.

6. **Vertex color / alpha leakage under lighting**:
   - When `GL_LIGHTING` is enabled (and `GL_COLOR_MATERIAL` is disabled),
     `glColor*` must not leak into lit RGB, and vertex alpha must equal
     `clamp01(front_mat.diffuse[3])` rather than `cur_color[3]` or summed light
     alpha (OpenGL 1.1 Section 2.13.1).
   - When `GL_LIGHTING` is disabled, `vertex->r/g/b/a` from `ctx->cur_color`
     must remain untouched by lighting.

7. **Directional vs positional light, spotlight sign, and `0^0` specular errors**:
   - Directional lights (`P_eye.w == 0`) must not apply distance attenuation or
     spotlight cutoff.
   - Spotlight cosine uses `(-L) . normalize(D)` where `L` points from vertex
     to light and `D` is `GL_SPOT_DIRECTION`; using `+L . D` inverts the cone.
   - Specular contribution applies only when `N . L > 0`; when `shininess == 0`
     (or `spot_exponent == 0`), OpenGL 1.1 defines `0^0 = 1`.
   - *Mitigation*: Branch cleanly on `P_eye.w == 0`, compute `-L . D`, check
     `ndotl > 0.0f` before specular, and handle `exp == 0.0f -> 1.0f` in the
     freestanding power helper.

8. **Rejecting `glMaterial*` inside `glBegin`/`glEnd`**:
   - OpenGL 1.1 Section 2.6.3 explicitly allows `glMaterial*` inside
     `glBegin`/`glEnd`, whereas `glLight*`, `glLightModel*`, `glFog*`,
     `glGetLight*`, and `glGetMaterial*` must fail with `GL_INVALID_OPERATION`.
   - *Mitigation*: Omit the `ctx->in_begin` rejection on `glMaterial{f,fv,i,iv}`
     while enforcing it on all other entry points.

9. **False success on unsupported modes**:
   - `GL_LIGHT_MODEL_TWO_SIDE != 0`: `ClipVert` / `ScreenVert` carry only one
     vertex color and front/back orientation is unknown until `submit_triangle()`
     after projection; accepting nonzero `GL_LIGHT_MODEL_TWO_SIDE` would render
     front-lit back faces silently.
   - `GL_COLOR_MATERIAL`: `glColor*` lives in core `g9xgl.c` without a material
     tracking callback; faking it inside `light_vertex()` would violate OpenGL
     ordering semantics when `glMaterial*` or `glDisable(GL_COLOR_MATERIAL)`
     follows `glColor*`.
   - `GL_COLOR_INDEXES` and `GL_FOG_INDEX`: context is strictly RGBA
     (`GL_RGBA_MODE == 1`).
   - *Mitigation*: Record `GL_INVALID_OPERATION` (and leave state unchanged) for
     `GL_LIGHT_MODEL_TWO_SIDE != 0`, `GL_COLOR_INDEXES`, and `GL_FOG_INDEX`.
     Leave `GL_COLOR_MATERIAL` unhandled by `light_enable()` so `g9xgl.c`
     records `GL_INVALID_OPERATION` on `glEnable(GL_COLOR_MATERIAL)`.

### 1.3 Fog Distance, Formula, Alpha & Ordering Failures

10. **Wrong fog distance metric in orthographic/2D views**:
    - Using Euclidean distance `sqrt(x_e^2 + y_e^2 + z_e^2)` instead of
      eye-space `|z_e|` (`|z_e / w_e|`) fails scenes such as `compat/gltest.c`
      (`glOrtho(0,320,0,240,-1,1)`, vertex at `(120, 24, -0.5)` with linear fog
      `[0, 1]` expecting `f = 0.5` -> RGB `(128, 0, 128)`).
    - *Mitigation*: Compute `c = |z_e|` (dividing by `w_e` when `w_e != 1` and
      `|w_e| > 1e-30`).

11. **Wrong fog defaults, zero-span linear divide, alpha corruption, or clamping**:
    - Default `GL_FOG_MODE` is `GL_EXP` (not `GL_LINEAR`), `GL_FOG_DENSITY = 1`,
      `GL_FOG_START = 0`, `GL_FOG_END = 1`, `GL_FOG_COLOR = (0, 0, 0, 0)`.
    - `GL_FOG_START == GL_FOG_END` divides by zero in `(end - c)/(end - start)`.
    - Fog must blend only RGB and leave `vertex->a` unchanged (OpenGL 1.1
      Section 3.10).
    - Fog factor `f` must be clamped to `[0, 1]` before blending, and
      `GL_FOG_COLOR` must be clamped to `[0, 1]` when stored.
    - When both `GL_LIGHTING` and `GL_FOG` are enabled, fog must apply after
      lighting.
    - *Mitigation*: Implement all three modes (`GL_LINEAR`, `GL_EXP`, `GL_EXP2`)
      with explicit `start == end` guard, freestanding `exp`, RGB-only blend,
      and lighting-before-fog ordering.

12. **Per-vertex fog vs textured `GL_REPLACE`/`GL_MODULATE` backend boundary**:
    - `G9XGPU` (`raster.h` / `g9_triangle_ex`) has no per-fragment fog register
      or post-texture fog blend stage. Per-vertex fog modifies `vertex->r/g/b`
      prior to clipping and rasterization, so untextured primitives interpolate
      fogged colors smoothly, while `GL_TEXTURE_2D` + `GL_MODULATE` modulates
      the fogged vertex color and `GL_REPLACE` ignores vertex color. Documented
      explicitly as a remaining backend limitation.

### 1.4 Error Checking, NaN Handling & State-Query Failures

13. **Missing error checks or partial state mutation on error**:
    - Scalar functions (`glLightf`/`i`, `glMaterialf`/`i`, `glLightModelf`/`i`,
      `glFogf`/`i`) must reject vector-only pnames with `GL_INVALID_ENUM`.
    - Range checks (`GL_SHININESS` in `[0, 128]`, `GL_SPOT_EXPONENT` in
      `[0, 128]`, `GL_SPOT_CUTOFF` in `[0, 90]` or `== 180`, attenuation `>= 0`,
      `GL_FOG_DENSITY >= 0`) must catch `NaN` via negated comparisons
      (`!(v >= 0.0f)`) and must not mutate state on error.
    - `glGetMaterial*` must reject `GL_FRONT_AND_BACK` and
      `GL_AMBIENT_AND_DIFFUSE` with `GL_INVALID_ENUM`.
    - `glFogf(GL_FOG_MODE, ...)` must reject non-enum floats instead of silently
      rounding invalid floats into valid enums.
    - `g9xgl.c`'s `clamp01f(NaN)` returns `NaN`; `lighting.h` must use
      `!(v > 0.0f) ? 0.0f : ...` so `NaN` never propagates into `ClipVert`.

14. **Query shadowing and `glIsEnabled` mismatch in `g9xgl.c`**:
    - Existing `g9xgl.c` has hardcoded `case GL_LIGHTING: params[0] = 0;` in
      `glGetIntegerv` and `glGetBooleanv` that would shadow `light_get()` if
      not removed.
    - Routing `glIsEnabled()` directly through `light_get()` would falsely
      accept non-capability pnames like `GL_FOG_START` or `GL_MAX_LIGHTS`.
    - *Mitigation*: Provide `light_get(pname, values)` for `glGet*v` queries and
      `static inline int light_is_enabled(GLenum cap, GLboolean *out)` for
      `glIsEnabled()`, and document exact wiring instructions for `g9xgl.c`.

### 1.5 Freestanding i486 PE32, ABI & Regression Failures

15. **CRT / `libm` / `libgcc` / non-i486 / `-Werror` build failures**:
    - Using `expf`, `powf`, `fabsf`, `memcpy`, `memset`, `= {0}` struct
      initializers, or 64-bit integer divisions breaks `-ffreestanding
      -fno-builtin -nostdlib` or pulls forbidden imports.
    - Compiler flags include `-std=c99 -Os -march=i486 -mtune=i486 -mno-sse
      -mno-mmx -Wall -Wextra -Werror -Wpedantic -Wconversion -Wshadow`.
    - Defining `glNormal*` would collide with the core/sibling owner.
    - *Mitigation*: Use pure freestanding IEEE-754/x87 C99 math (`g9l_expf`,
      `g9l_powf`, `g9_sqrtf`, `g9_sincos_deg`), `zero_bytes()`/explicit loops,
      `g9l_`-prefixed internal names, `static inline` for optional helper
      `light_is_enabled`, and verify both `G9XGL.DLL` and `compat/OPENGL32.DLL`
      cross-builds plus `objdump` PE32/i486/import/export checks in a private
      temp copy.

16. **Legacy `GLDEMO.EXE` regression**:
    - When `GL_LIGHTING` and `GL_FOG` are both disabled, `light_vertex()` must
      return immediately so legacy `G9_DRAW` packets and pixel output stay
      bit-identical.

## Integration

The OpenGL entry points call the lighting hooks in `g9xgl.c`. The attribute
stack lives in `server_state.h`. The GLTEST public client verifies a directional
light, fog and pixel readback through the Windows loader. See the
[game-path checks](../../../tools/win9x/lab/game-paths.md) for the scope of
the guest tests.

## Supported vs Remaining Unsupported Behavior

### Supported
- **8 fixed-function lights** (`GL_LIGHT0`..`GL_LIGHT7`, `GL_MAX_LIGHTS = 8`)
  with exact OpenGL 1.1 initial defaults (`GL_LIGHT0` diffuse/specular white,
  `GL_LIGHT1..7` black, position `(0,0,1,0)`, spot direction `(0,0,-1)`,
  spot cutoff `180`, attenuation `(1,0,0)`).
- **Directional and positional lights**: `GL_POSITION` transformed by full 4x4
  current `GL_MODELVIEW` at `glLightfv`/`glLightiv` call time; `GL_SPOT_DIRECTION`
  transformed by upper-left 3x3 `GL_MODELVIEW` at specification time; distance
  attenuation (`k0 + k1*d + k2*d^2`) and spotlight cone (`GL_SPOT_CUTOFF`,
  `GL_SPOT_EXPONENT`) for positional lights (`w != 0`).
- **Materials & light model**: `GL_AMBIENT`, `GL_DIFFUSE`,
  `GL_AMBIENT_AND_DIFFUSE`, `GL_SPECULAR`, `GL_EMISSION`, `GL_SHININESS`
  (`[0, 128]`), `GL_LIGHT_MODEL_AMBIENT`, `GL_LIGHT_MODEL_LOCAL_VIEWER`
  (infinite vs local viewer half-vector), `glMaterial*` permitted inside
  `glBegin`/`glEnd`, and lit alpha sourced strictly from `front_mat.diffuse[3]`.
- **Normals**: Inverse-transpose 3x3 normal matrix `(M_u^-1)^T` computed in
  `double` precision (handles rotations, non-uniform scale, reflections, small
  scales, and singular fallback) with exact 9-float `M_u` cache invalidation
  and `GL_NORMALIZE` toggle.
- **Per-vertex fog**: `GL_LINEAR`, `GL_EXP` (default), and `GL_EXP2` using
  eye-space `|z_e|` (`|z_e / w_e|`), `GL_FOG_DENSITY`, `GL_FOG_START`,
  `GL_FOG_END` (including `start == end` guard), clamped `GL_FOG_COLOR`,
  lighting-before-fog ordering, and RGB-only blend preserving vertex alpha.
- **Queries & strict error checks**: `glGetLight{fv,iv}`,
  `glGetMaterial{fv,iv}`, `light_get` for all lighting/fog `glGet*v` pnames,
  `light_is_enabled` for `glIsEnabled`, `in_begin` checks, range/NaN checks,
  scalar-vs-vector `GL_INVALID_ENUM`, and zero state mutation on error.

### Explicitly Unsupported (No False Success)
| Feature / Request | Behavior |
|---|---|
| `GL_LIGHT_MODEL_TWO_SIDE` nonzero | Records `GL_INVALID_OPERATION` and remains `0` (`0` is accepted as no-op); single-color `ClipVert` pipeline cannot carry dual front/back lit colors past clipping. |
| `GL_COLOR_MATERIAL` | Left unhandled by `light_enable()` so `glEnable(GL_COLOR_MATERIAL)` records `GL_INVALID_OPERATION`, `glIsEnabled` stays `GL_FALSE`, `glDisable` is a benign no-op; `glColor*` lives in core without a material-tracking callback. |
| `GL_COLOR_INDEXES` (`glMaterial*` / `glGetMaterial*`) | Records `GL_INVALID_OPERATION` (RGBA-only context). |
| `GL_FOG_INDEX` (`glFog*`) | Records `GL_INVALID_OPERATION` (RGBA-only context). |
| Post-texture fragment fog (`GL_FOG` + `GL_TEXTURE_2D`) | `G9XGPU` (`raster.h`) has no hardware fragment fog register; fog blends vertex RGB prior to rasterization (`GL_MODULATE` multiplies the fogged vertex color; `GL_REPLACE` ignores vertex color). |
| `GL_RESCALE_NORMAL` (OpenGL 1.2) | Not part of OpenGL 1.1; rejected by core capability dispatch. |

---
