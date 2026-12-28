# Glass9x Win32 Standard OpenGL Compatibility Layer (`OPENGL32.DLL` & `GLTEST.EXE`)

App-local Win32 i486 `OPENGL32.DLL` built directly from sibling
[`../gl/g9xgl.c`](../gl/g9xgl.c) and [`../gl/g9xgl.def`](../gl/g9xgl.def)
(without editing `../gl/`), paired with an unmodified standard Win32 OpenGL 1.1
client (`GLTEST.EXE`) linked strictly against system `-lopengl32 -lgdi32 -luser32 -lkernel32`
with zero private Glass9x headers or calls.

See [`FAILURE-MODES.md`](FAILURE-MODES.md) for the pre-implementation failure-mode
analysis and mitigations.

## Files & Build Outputs

Owned sources (`drivers/graphics/compat/`):
- [`FAILURE-MODES.md`](FAILURE-MODES.md) — Win9x DLL search, GDI32 interop, PE32/i486/ABI, and rendering failure modes.
- [`compat_wgl.c`](compat_wgl.c) — WGL 1.1 compatibility complement (conditional fail-closed stubs for WGL symbols absent from `../gl/g9xgl.def`, plus non-exported internal `GetPixelFormat`/`DescribePixelFormat` shims preventing circular `OPENGL32 <-> GDI32` recursion).
- [`gltest.c`](gltest.c) — Freestanding i486 standard unmodified Win32 OpenGL 1.1 test & bounded benchmark client.
- [`Makefile`](Makefile) — Cross-build and static PE32/i486/ABI/cross-export verifier.

Build outputs (`../build/`, gitignored):
- `../build/OPENGL32.DLL` — App-local standard Win32 `OPENGL32.DLL` (PE Export Directory `Name = OPENGL32.DLL`, image base `0x69400000`, `.reloc` preserved, zero private `g9gl*` exports, zero circular `GDI32` pixel-format/swap imports).
- `../build/GLTEST.EXE` — Unmodified standard Win32 OpenGL 1.1 client importing only `GDI32.dll`, `KERNEL32.dll`, `OPENGL32.DLL`, and `USER32.dll`.

## Build & Static Verification

Prerequisite: `../build/libg9xgpu.a` (and `../build/G9XGPU.DLL` for cross-export verification) built by `make -C drivers/graphics build/libg9xgpu.a`, plus `i686-w64-mingw32-gcc` and `i686-w64-mingw32-objdump`.

```sh
make -C drivers/graphics/compat clean verify
```

`make verify` enforces:
- PE32 (`pei-i386`), OS/subsystem `4.0` (`Windows GUI`), non-zero `BaseOfData`, `.reloc` present on `OPENGL32.DLL`.
- Zero CRT (`msvcrt`/`crtdll`/`ucrt`/`libgcc`), zero post-Win95 or NT-only (`GdiSwapBuffers`/`GdiSetPixelFormat`/`GdiDescribePixelFormat`) imports, and strict i486-only disassembly.
- `OPENGL32.DLL`: `Name = OPENGL32.DLL`, exact import DLLs (`G9XGPU.DLL`, `GDI32.dll`, `KERNEL32.dll`, `USER32.dll`), zero `@N`-decorated exports, zero private `g9gl*` exports, zero circular `GDI32` pixel-format/swap imports, zero port I/O instructions, all five `GDI32` bridge `wgl*` exports present, and every `G9XGPU.DLL` import verified against `../build/G9XGPU.DLL`.
- `GLTEST.EXE`: exact import DLLs (`GDI32.dll`, `KERNEL32.dll`, `OPENGL32.DLL`, `USER32.dll`), zero private `g9_*`/`g9gl*` imports, standard `GDI32` pixel-format/swap imports (`ChoosePixelFormat`, `DescribePixelFormat`, `GetPixelFormat`, `SetPixelFormat`, `SwapBuffers`), and every `OPENGL32.DLL` import verified against `../build/OPENGL32.DLL`'s export table.

## Win9x DLL Search & GDI32 Interop Plan (No Global System Replacement)

**Never replace `C:\WINDOWS\SYSTEM\OPENGL32.DLL`.** Stage these three files
together in one app-local directory (for example `C:\G9X\`):

```
C:\G9X\GLTEST.EXE
C:\G9X\OPENGL32.DLL
C:\G9X\G9XGPU.DLL
```

How Win95/98/98SE/Me loads and dispatches them:
1. Stock Windows 95, 98, 98 SE, and Me do **not** list `OPENGL32` in
   `HKLM\SYSTEM\CurrentControlSet\Control\SessionManager\KnownDLLs`.
2. When `GLTEST.EXE` launches, the Win9x PE loader resolves its static import
   `OPENGL32.DLL` from the executable's own directory (`C:\G9X\OPENGL32.DLL`)
   first, then resolves `G9XGPU.DLL` from the same directory before
   `WinMainCRTStartup` runs.
3. Because our `OPENGL32.DLL` sets `LIBRARY OPENGL32.DLL` in its PE Export
   Directory (`Name = OPENGL32.DLL`), Win9x's module table identifies the
   already-loaded module as `OPENGL32.DLL`.
4. When `GLTEST.EXE` calls standard GDI32 `ChoosePixelFormat`,
   `DescribePixelFormat`, `GetPixelFormat`, `SetPixelFormat`, and `SwapBuffers`,
   Win9x `GDI32.DLL` dynamically calls `LoadLibraryA("OPENGL32")` (matching the
   already-loaded app-local `C:\G9X\OPENGL32.DLL`) and dispatches to its
   undecorated `wglChoosePixelFormat`, `wglDescribePixelFormat`,
   `wglGetPixelFormat`, `wglSetPixelFormat`, and `wglSwapBuffers` exports.
5. `GLTEST.EXE` confirms end-to-end GDI32 forwarding by asserting:
   - `GetPixelFormat(hdc) == 0` before `SetPixelFormat` (proves no circular
     `GDI32 <-> OPENGL32` recursion),
   - `GetPixelFormat(hdc) == pf` after `SetPixelFormat`,
   - `glGetIntegerv(GL_DOUBLEBUFFER) == 1` (proves `GDI32!SetPixelFormat`
     actually delivered `PFD_DOUBLEBUFFER` into the active OpenGL DLL),
   - `SwapBuffers(hdc) == TRUE`.

## Compatibility Issues & Known Limits

1. **Circular `OPENGL32.DLL <-> GDI32.DLL` recursion in sibling `g9xgl.c` (mitigated in `compat_wgl.c`)**:
   - Sibling `../gl/g9xgl.c` (written to also work as standalone `G9XGL.DLL`)
     falls back to `GDI32!GetPixelFormat` and `GDI32!DescribePixelFormat` when
     `g_pf_index` is unset or `iPixelFormat != 1`.
   - When built into app-local `OPENGL32.DLL`, calling `GDI32!GetPixelFormat`
     or `GDI32!DescribePixelFormat` recurses directly back into
     `OPENGL32!wglGetPixelFormat` / `wglDescribePixelFormat` and overflows the
     stack.
   - `compat_wgl.c` neutralizes this without touching `../gl/g9xgl.c` by
     defining non-exported internal `GetPixelFormat` / `DescribePixelFormat`
     shims linked before `-lgdi32`, and `make verify` forbids those imports in
     `OPENGL32.DLL`.
2. **Surface & context limits (inherited from `G9XGL` / `G9XGPU`)**:
   - Single context per process (single-vCPU lab configuration; second context
     fails with `ERROR_BUSY`).
   - Maximum window client area `640x480` (`GLTEST.EXE` uses `320x240` with
     `CS_OWNDC` and `AdjustWindowRect`).
   - Opaque 24-bit RGB with 16-bit depth and all eight depth comparisons.
     Source-alpha, additive, inverse-source-color, multiply (`GL_DST_COLOR`/
     `GL_ZERO` & `GL_ZERO`/`GL_SRC_COLOR`), and overwrite modes work with
     single-stage 1D and 2D textures, perspective-correct UV, point/bilinear
     filtering, and nearest-level mipmaps.
   - The [shared implementation](../gl/) exports all 336 core OpenGL 1.1
     functions (plus 25 WGL functions in `OPENGL32.DLL`, including TrueType
     `wglUseFontBitmapsA`/`W` via `GDI32!GetGlyphOutlineA`), covering typed
     overloads, `GL_TEXTURE` matrix & `glTexGen`, 6 user clip planes,
     `GL_COLOR_MATERIAL`, `glColorMask`, `glPolygonMode`, `glPolygonOffset`,
     `GL_COLOR_LOGIC_OP`, full pixel store/transfer/maps/zoom, `glCopyPixels`,
     display lists, 1D/2D Bezier evaluators, and `GL_SELECT`/`GL_FEEDBACK`.
   - Stencil buffer, accumulation buffer, depth/stencil pixel readback,
     trilinear mipmaps, `GL_DECAL`/`GL_BLEND` texenv, anti-aliased smoothing,
     multi-context, layer planes, and `wglUseFontOutlines*` remain unsupported
     and fail closed.
3. **Win9x `KnownDLLs` / pre-loaded system `OPENGL32.DLL` caveat**:
   - On a stock Win95/98/98SE/Me guest, `OPENGL32` is not in `KnownDLLs` and
     Explorer does not load `OPENGL32.DLL`. If an altered guest adds `OPENGL32`
     to `KnownDLLs`, Windows will bypass the app directory and load
     `C:\WINDOWS\SYSTEM\OPENGL32.DLL`; `GLTEST.EXE` detects this via
     `[GLTEST] vendor microsoft` (and fails with exit code `10` under
     `/glass9x`).
4. **Win9x `GetTickCount()` granularity**:
   - `GetTickCount()` steps in ~54.9 ms PIT ticks on Win9x. `GLTEST.EXE` uses
     Win95 RTM `QueryPerformanceCounter`/`QueryPerformanceFrequency` (~0.84 µs
     resolution) with automatic fallback to `GetTickCount()`, reporting both
     `ms` and `us`.

## `GLTEST.EXE` Usage, Expected Events & Exit Codes

Run unattended with no dialogs (auto-exits when complete):

```bat
GLTEST.EXE
```

Optional command-line flags:
- `/glass9x` — Require `glGetString(GL_VENDOR) == "Glass9x"` (exit `10` if system OpenGL loaded instead).
- `/nomarkers` — Suppress Win9x COM1 `0x3F8` logging.
- `/nofile` — Skip writing `GLTEST.TXT`.
- `/out:<path>` — Write result file to `<path>` instead of sibling `GLTEST.TXT`.

### Exact Expected COM1 Events (Windows 9x Only)

COM1 (`0x3F8`) output is gated on `GetVersionExA` confirming Win9x
(`VER_PLATFORM_WIN32_WINDOWS`, major version `4`) and emits only fixed ASCII
markers plus numeric timings/codes (zero host paths or identifiers):

```
[GLTEST] start
[GLTEST] window ok
[GLTEST] pf ok
[GLTEST] ctx ok
[GLTEST] vendor glass9x
[GLTEST] tex ok
[GLTEST] depth ok
[GLTEST] blend ok
[GLTEST] swap ok
[GLTEST] bench 20 tris draw_ms=<N> swap_ms=<M> total_ms=<T> draw_us=<U>
[GLTEST] cleanup ok
[GLTEST] pass
```

(When run against Microsoft's stock software OpenGL for baseline comparison,
the vendor line is `[GLTEST] vendor microsoft`; any other driver emits
`[GLTEST] vendor other`. On failure, the failing stage emits
`[GLTEST] <stage> fail code=<C>` followed by `[GLTEST] cleanup ok|fail` and
`[GLTEST] fail code=<C>`.)

### Local Result File (`GLTEST.TXT`)

Written automatically beside `GLTEST.EXE` (unless `/nofile`), CRLF ASCII:
- `RESULT=PASS|FAIL`, `EXIT_CODE=<0..22>`
- `VENDOR=...`, `RENDERER=...`, `VERSION=...`
- `PIXEL_FORMAT=<n>`, `COLOR_BITS=<n>`, `DEPTH_BITS=<n>`, `DOUBLEBUFFER=<0|1>`
- `WINDOW_W=320`, `WINDOW_H=240`
- `TEX_TEST=PASS|FAIL`, `DEPTH_TEST=PASS|FAIL`, `BLEND_TEST=PASS|FAIL`, `SWAP_TEST=PASS|FAIL`
- `BENCH_TRIS=20`, `BENCH_TIMER=QPC|TICK`
- `BENCH_DRAW_MS`, `BENCH_DRAW_US`, `BENCH_SWAP_MS`, `BENCH_SWAP_US`, `BENCH_TOTAL_MS`, `BENCH_TOTAL_US`
- `BENCH_TICK_DRAW_MS`, `BENCH_TICK_TOTAL_MS`
- `CLEANUP=PASS|FAIL` (plus `FAIL_STAGE` and `FAIL_DETAIL` when `EXIT_CODE != 0`)

### Exit Codes

| Code | Constant | Meaning |
|---:|---|---|
| `0` | `EXIT_OK` | All readback tests, `SwapBuffers`, benchmark, and teardown passed |
| `1` | `EXIT_WND_CLASS` | `RegisterClassA` failed |
| `2` | `EXIT_WND_CREATE` | `CreateWindowExA` failed |
| `3` | `EXIT_WND_RECT` | `GetClientRect` failed or did not equal `320x240` |
| `4` | `EXIT_DC_GET` | `GetDC` returned `NULL` |
| `5` | `EXIT_PF_CHOOSE` | GDI32 `ChoosePixelFormat` returned `<= 0` |
| `6` | `EXIT_PF_SET` | GDI32 `SetPixelFormat` returned `FALSE` |
| `7` | `EXIT_PF_VERIFY` | Initial `GetPixelFormat != 0`, post-set mismatch, or `DescribePixelFormat` invalid |
| `8` | `EXIT_CTX_CREATE` | `wglCreateContext` returned `NULL` |
| `9` | `EXIT_CTX_CURRENT` | `wglMakeCurrent` failed or current context/DC mismatch |
| `10` | `EXIT_WRONG_VENDOR` | `/glass9x` requested but `GL_VENDOR != "Glass9x"` |
| `11` | `EXIT_GDI_INTEROP` | `GL_DOUBLEBUFFER != 1` after GDI32 `SetPixelFormat(PFD_DOUBLEBUFFER)` |
| `12` | `EXIT_INIT_GL_ERR` | OpenGL error or unexpected viewport/strings during init |
| `13` | `EXIT_TEX_GL_ERR` | OpenGL error during 2×2 RGBA `GL_NEAREST`/`GL_REPLACE` test |
| `14` | `EXIT_TEX_READBACK` | Pixel readback mismatch in 2×2 RGBA `GL_REPLACE` test |
| `15` | `EXIT_DEPTH_GL_ERR` | OpenGL error during `GL_DEPTH_TEST` / `GL_LESS` test |
| `16` | `EXIT_DEPTH_READBACK` | Pixel readback mismatch in `GL_LESS` depth pass/reject/equal-Z test |
| `17` | `EXIT_BLEND_GL_ERR` | OpenGL error during `GL_SRC_ALPHA`/`GL_ONE_MINUS_SRC_ALPHA` blend test |
| `18` | `EXIT_BLEND_READBACK` | Pixel readback mismatch in untextured or textured RGBA blend test |
| `19` | `EXIT_SWAP_FAILED` | GDI32 `SwapBuffers` failed after readback tests |
| `20` | `EXIT_BENCH_GL_ERR` | OpenGL error during 20-triangle benchmark |
| `21` | `EXIT_BENCH_SWAP` | GDI32 `SwapBuffers` failed after 20-triangle benchmark |
| `22` | `EXIT_CLEANUP_FAILED` | Context release/delete or window teardown failed |

## Verification Scope Note

- **Cross-build & static verification (completed on macOS host with `i686-w64-mingw32-gcc 16.2.0`)**:
  `make -C drivers/graphics/compat clean verify` builds `../build/OPENGL32.DLL`
  and `../build/GLTEST.EXE` and passes all PE32/Win9x/i486/no-CRT/GDI32-bridge/
  cross-export checks.
- **Host-emulated E2E pipeline verification (completed on macOS host)**:
  Compiled unmodified `gltest.c` + sibling `../gl/g9xgl.c` + `../raster.h` +
  `../render.h` with Win9x GDI32-to-WGL forwarding shims and recursion guards;
  verified `ExitProcess(0)`, exact COM1 event sequence, `GLTEST.TXT` output,
  no circular `GDI32 <-> OPENGL32` recursion, and negative mutation checks
  (`GL_MODULATE` -> exit `14`, `GL_LEQUAL` -> exit `16`, disabled `GL_BLEND` ->
  exit `17`).
- **J516c verification**. Windows 95 OSR2, 98 SE and Me ran the standard
  GL client and the optional 80-check compatibility pass on a disposable
  system-directory lab image. The [hardware results](../../../docs/j516c-desktop.md#extended-desktop-and-graphics-verification)
  use serial and AGX evidence. No benchmark text files were exported from
  the networked guests.
