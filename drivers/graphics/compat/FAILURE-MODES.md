# Glass9x Win32 OpenGL Compatibility Layer (`compat/`) — Failure Modes

Per repository testing policy (`AGENTS.md`), this document enumerates the ways
an app-local Win9x `OPENGL32.DLL` and unmodified standard Win32 client
(`GLTEST.EXE`) can fail, together with the design mitigations and verification
checks applied before writing or testing code.

---

## A. Win9x DLL Search Order & System Isolation

1. **FM-A1: Global system binary replacement**
   - *Failure*: Copying `OPENGL32.DLL` into `C:\WINDOWS\SYSTEM\` overwrites
     Microsoft's stock software OpenGL implementation, risking desktop/app
     breakage and violating Glass9x's app-local isolation invariant.
   - *Mitigation*: Never replace system DLLs. Stage `GLTEST.EXE`,
     `OPENGL32.DLL`, and `G9XGPU.DLL` together in a single app-local directory
     (e.g., `C:\G9X\`). Stock Windows 95, 98, 98 SE, and Me do not list
     `OPENGL32` in `KnownDLLs`, so the PE loader resolves `OPENGL32.dll` and
     its dependency `G9XGPU.DLL` from the executable's own directory first.

2. **FM-A2: Silent fallback to `C:\WINDOWS\SYSTEM\OPENGL32.DLL`**
   - *Failure*: If app-local `OPENGL32.DLL` is absent, malformed, or overridden
     by a custom `KnownDLLs` entry, Windows 98 SE / Me silently loads
     Microsoft's software renderer (`Microsoft Corporation` / `GDI Generic`).
     Rendering readback tests then pass without exercising Glass9x at all.
   - *Mitigation*: `GLTEST.EXE` queries standard `glGetString(GL_VENDOR)`,
     `GL_RENDERER`, and `GL_VERSION`, emits a fixed vendor classification on
     COM1 (`[GLTEST] vendor glass9x` vs `microsoft` vs `other`), writes the
     full strings to `GLTEST.TXT`, and supports `/glass9x` to fail closed with
     exit code `10` if `GL_VENDOR` is not `Glass9x`.

3. **FM-A3: PE Export Directory internal `Name` mismatch (`G9XGL.DLL` vs `OPENGL32.DLL`)**
   - *Failure*: Linking `../gl/g9xgl.def` verbatim stamps
     `IMAGE_EXPORT_DIRECTORY.Name = "G9XGL.DLL"` inside `OPENGL32.DLL`. On
     Win9x, `GDI32.DLL`'s internal `LoadLibraryA("OPENGL32")` / module-name
     matching can miss the already-loaded app-local DLL and load
     `C:\WINDOWS\SYSTEM\OPENGL32.DLL` into the same process, splitting GDI
     pixel-format/swap calls from `wglCreateContext`/`gl*` calls.
   - *Mitigation*: `compat/Makefile` derives `opengl32.def` at build time with
     `LIBRARY OPENGL32.DLL` and strips private `g9gl*` exports. `make verify`
     asserts that the PE export directory `Name` is `OPENGL32.DLL`.

4. **FM-A4: App-local `G9XGPU.DLL` missing or export version skew**
   - *Failure*: If `G9XGPU.DLL` is not beside `OPENGL32.DLL`, or exports an
     older subset than `../gl/g9xgl.c` imports (`g9_triangle_ex`, `g9_texture`,
     `g9_depth_clear`, `g9_blit`), Win9x aborts startup with a modal loader
     dialog.
   - *Mitigation*: `make verify` cross-checks every `G9XGPU.DLL` import in
     `OPENGL32.DLL` against `../build/G9XGPU.DLL`'s actual export table.

5. **FM-A5: Image base collision or stripped `.reloc` section**
   - *Failure*: If `OPENGL32.DLL` shares a preferred image base with
     `G9XGPU.DLL` (`0x6f240000`) or lacks base relocations, Win9x cannot load
     both DLLs together.
   - *Mitigation*: Link `OPENGL32.DLL` at dedicated base `0x69400000` with
     `.reloc` preserved; verify `.reloc` presence in `make verify`.

---

## B. Win9x `GDI32.DLL` <-> `OPENGL32.DLL` Interoperability

6. **FM-B1: Missing or `@N`-decorated `wgl*` exports expected by `GDI32.DLL`**
   - *Failure*: Unmodified Win32 apps import `ChoosePixelFormat`,
     `DescribePixelFormat`, `GetPixelFormat`, `SetPixelFormat`, and
     `SwapBuffers` from `GDI32.DLL`. On Win9x, `GDI32.DLL` forwards these to
     undecorated `wglChoosePixelFormat`, `wglDescribePixelFormat`,
     `wglGetPixelFormat`, `wglSetPixelFormat`, and `wglSwapBuffers` in
     `OPENGL32.DLL` via `LoadLibraryA("OPENGL32")` + `GetProcAddress`. Missing
     or stdcall-decorated (`@N`) exports make `GDI32` fail silently.
   - *Mitigation*: Link `OPENGL32.DLL` with `-Wl,--kill-at`, verify zero `@`
     characters in the PE export name table, and assert all five GDI-bridge
     `wgl*` symbols plus core `wglCreateContext`/`wglMakeCurrent`/
     `wglDeleteContext`/`wglGetCurrentContext`/`wglGetCurrentDC`/
     `wglGetProcAddress` are exported.

7. **FM-B2: Missing `CS_OWNDC` window class style on Windows 9x**
   - *Failure*: Without `CS_OWNDC`, Win9x hands out shared DCs from a small
     common pool; `GetDC` may return a different `HDC` across calls, breaking
     `g9xgl.c`'s `g_pf_hdc == hdc` pixel-format tracking and Win9x GDI/OpenGL
     surface binding.
   - *Mitigation*: `GLTEST.EXE` registers its window class with
     `CS_OWNDC | CS_HREDRAW | CS_VREDRAW`, creates the window with
     `WS_CLIPCHILDREN | WS_CLIPSIBLINGS`, acquires `GetDC(hwnd)` once, and
     holds that single `HDC` until teardown after `wglDeleteContext`.

8. **FM-B3: Split-DLL GDI forwarding (`GDI32` hitting system `OPENGL32.DLL`)**
   - *Failure*: If `GDI32!ChoosePixelFormat`/`SetPixelFormat`/`SwapBuffers`
     ever resolves system `OPENGL32.DLL` while `wglCreateContext`/`gl*` hits
     app-local `OPENGL32.DLL`, `g9xgl.c` never receives `wglSetPixelFormat`
     (leaving `double_buffer == 0`) and `SwapBuffers` hits Microsoft's DLL
     (failing or presenting an uninitialized surface).
   - *Mitigation*: `GLTEST.EXE` requests `PFD_DOUBLEBUFFER` via GDI32
     `ChoosePixelFormat`/`SetPixelFormat`, verifies `GetPixelFormat(hdc) == pf`,
     asserts `glGetIntegerv(GL_DOUBLEBUFFER)` is `1` (exit code `11` if not),
     and asserts `SwapBuffers(hdc)` returns `TRUE` (exit code `19`/`21`).

9. **FM-B4: NT-only `GDI32` imports (`GdiSwapBuffers`, `GdiSetPixelFormat`)**
   - *Failure*: Importing Windows NT internal `GDI32` entry points causes the
     classic Win98 loader error *"linked to missing export GDI32.DLL:GdiSwapBuffers"*.
   - *Mitigation*: `OPENGL32.DLL` imports only Win95 RTM `GDI32`/`USER32`/
     `KERNEL32` symbols plus `G9XGPU.DLL`. `make verify` enforces a strict
     per-DLL import allowlist for both `OPENGL32.DLL` and `GLTEST.EXE`.

10. **FM-B5: Double-buffered `glReadPixels` ordering vs `SwapBuffers`**
    - *Failure*: Per OpenGL 1.1, back-buffer contents after `SwapBuffers` are
      undefined; calling `glReadPixels` after `SwapBuffers` can read stale or
      uninitialized pixels on compliant drivers.
    - *Mitigation*: Every readback test runs `glFinish()` then `glReadPixels()`
      *before* calling `SwapBuffers(hdc)`.

11. **FM-B6: Sibling `../gl/g9xgl.c` / `.def` source drift**
    - *Failure*: Forking `g9xgl.c` or hardcoding `g9xgl.def` inside `compat/`
      diverges from ongoing sibling edits adding depth, textures, and blending,
      or causes duplicate-symbol link errors if both define WGL helpers.
    - *Mitigation*: `compat/Makefile` compiles `../gl/g9xgl.c` directly (zero
      edits to `../gl/`), generates `opengl32.def` dynamically from
      `../gl/g9xgl.def`, conditionally compiles each `compat_wgl.c` WGL stub
      only when absent from `../gl/g9xgl.def`, and cross-checks that every
      `OPENGL32.dll` import of `GLTEST.EXE` is exported by `OPENGL32.DLL`.

12. **FM-B7: Circular `OPENGL32.DLL` <-> `GDI32.DLL` pixel-format recursion**
    - *Failure*: Sibling `../gl/g9xgl.c` (originally written as standalone
      `G9XGL.DLL`) falls back to `GDI32!GetPixelFormat` and
      `GDI32!DescribePixelFormat` when `g_pf_index` is unset or `iPixelFormat != 1`.
      When compiled into app-local `OPENGL32.DLL`, `GDI32!GetPixelFormat` and
      `GDI32!DescribePixelFormat` forward straight back into
      `OPENGL32!wglGetPixelFormat` and `OPENGL32!wglDescribePixelFormat`,
      causing infinite mutual recursion and a stack overflow on any call to
      `GetPixelFormat` before `SetPixelFormat` (or probing `iPixelFormat != 1`).
    - *Mitigation*: `compat_wgl.c` provides non-exported internal
      `GetPixelFormat` and `DescribePixelFormat` shims linked ahead of
      `-lgdi32`, eliminating the circular `GDI32` imports without editing
      `../gl/g9xgl.c`. `make verify` enforces that `OPENGL32.DLL` never imports
      `ChoosePixelFormat`, `DescribePixelFormat`, `GetPixelFormat`,
      `SetPixelFormat`, or `SwapBuffers` from `GDI32.dll`, and `GLTEST.EXE`
      explicitly calls `GetPixelFormat(hdc)` before `SetPixelFormat` to
      verify it returns `0` cleanly.

---

## C. PE32, i486 ISA, Freestanding ABI & Win9x Safety

12. **FM-C1: `BaseOfData == 0` rejected by Win95/98/Me PE loader**
    - *Failure*: Binaries without an initialized writable `.data` section get
      `BaseOfData == 0`, which Win9x refuses to execute.
    - *Mitigation*: Both `OPENGL32.DLL` (`g9xgl.c`) and `GLTEST.EXE`
      (`gltest.c`) include a live `static volatile DWORD g_data_anchor` in
      `.data`; `make verify` asserts non-zero `BaseOfData`.

13. **FM-C2: Non-i486 opcodes, hidden CRT/libgcc helpers, or post-Win95 APIs**
    - *Failure*: `cmov*`, `fcomi*`, `rdtsc`, `cpuid`, `nopl`, MMX/SSE, 64-bit
      integer division (`__udivdi3`), `double->uint32` (`__fixunsdfsi`),
      `msvcrt.dll`, or NT/Win98+-only imports fail or fault on i486 Win95/98/Me.
    - *Mitigation*: Build freestanding (`-march=i486 -mtune=i486 -mno-sse
      -mno-mmx -nostdlib -ffreestanding -fno-builtin -fno-stack-protector
      -fno-tree-loop-distribute-patterns`, PE OS/subsystem `4.0`). QPC deltas
      use x87 `double` clamped to signed `int` (`fistpl`), avoiding both
      `__udivdi3` and `__fixunsdfsi`. `make verify` scans full disassembly and
      enforces exact DLL and symbol import allowlists.

14. **FM-C3: Private G9 leakage in `GLTEST.EXE`**
    - *Failure*: Including `g9xgpu.h` or `g9xgl.h` or linking `libg9xgl.a` /
      `libg9xgpu.a` invalidates the unmodified-client test.
    - *Mitigation*: `GLTEST.EXE` includes only `<windows.h>` and `<GL/gl.h>`
      and links only `-lopengl32 -lgdi32 -luser32 -lkernel32`. `make verify`
      asserts `GLTEST.EXE` imports only `GDI32.dll`, `KERNEL32.dll`,
      `OPENGL32.dll`, `USER32.dll` and zero `g9_*`/`g9gl*` symbols.

15. **FM-C4: Ring-3 port I/O fault on NT/Wine or port I/O inside `OPENGL32.DLL`**
    - *Failure*: Unconditional `outb 0x3f8` traps with
      `STATUS_PRIVILEGED_INSTRUCTION` on Windows NT/XP/Wine; direct GPU port
      I/O inside `OPENGL32.DLL` bypasses `G9XGPU.DLL` serialization.
    - *Mitigation*: `GLTEST.EXE` gates COM1 `outb 0x3f8` on `GetVersionExA`
      confirming `VER_PLATFORM_WIN32_WINDOWS` major version `4` (and absence of
      `/nomarkers`). `make verify` checks that `OPENGL32.DLL` contains zero
      `in`/`out` instructions.

---

## D. Unattended Execution, Window Lifecycle & Timing

16. **FM-D1: Outer vs client window sizing or exceeding 640×480 limit**
    - *Failure*: Passing `320x240` directly to `CreateWindowExA` makes the
      client rect smaller by titlebar/borders, shifting pixel readback
      coordinates; sizes > `640x480` fail `wglCreateContext`.
    - *Mitigation*: Use `AdjustWindowRect(&rc, style, FALSE)` for exact
      `320x240` client area at `(32, 32)` (fits inside 640×480 VGA desktop) and
      assert `GetClientRect` equals `320x240` (exit code `3`).

17. **FM-D2: Blocking dialogs or unbounded message loops**
    - *Failure*: `MessageBoxA`, system critical-error popups, or `GetMessageA`
      hang unattended guest runs.
    - *Mitigation*: Call `SetErrorMode(SEM_FAILCRITICALERRORS |
      SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX)`, never call
      `MessageBoxA`, use only bounded `PeekMessageA` message drains, and always
      clean up and call `ExitProcess(code)`.

18. **FM-D3: `GetTickCount()` ~55 ms PIT quantization on Win9x**
    - *Failure*: On Windows 95/98/Me, `GetTickCount()` steps in ~54.9 ms PIT
      ticks, often reading `0 ms` for a bounded 20-triangle benchmark.
    - *Mitigation*: Use Win95 RTM `QueryPerformanceCounter` /
      `QueryPerformanceFrequency` (~0.84 µs PIT counter resolution) with
      automatic fallback to `GetTickCount()`, reporting both millisecond and
      microsecond measurements (plus raw `GetTickCount()` delta in
      `GLTEST.TXT`).

---

## E. Rendering, Texture, Depth (`GL_LESS`), Blending & Readback

19. **FM-E1: Origin Y-flip, X-flip, UV-V-flip, or R/B channel swap masked by symmetric patterns**
    - *Failure*: Uniform or symmetric textures fail to catch axis flips or
      RGBA/BGRA swaps.
    - *Mitigation*: Test 1 uses a 2×2 RGBA texture with four asymmetric,
      distinct non-symmetric colors `(240,20,30)`, `(20,220,40)`,
      `(30,50,230)`, `(230,210,20)` and verifies all four quadrant centers
      (`u,v in {0.25, 0.75}`) plus untouched background `(16,32,48)`.

20. **FM-E2: `GL_REPLACE` vs `GL_MODULATE` masked by white vertex color**
    - *Failure*: Leaving vertex color at default `(1,1,1,1)` makes broken
      `GL_MODULATE` indistinguishable from `GL_REPLACE`.
    - *Mitigation*: Set vertex color explicitly to dark `(32,64,96,255)` during
      the `GL_REPLACE` opaque test and `(10,10,10,10)` during the `GL_REPLACE`
      + `GL_BLEND` texture-alpha test.

21. **FM-E3: Nearest texel boundary rounding & `GL_UNPACK_ALIGNMENT` traps**
    - *Failure*: Sampling near `u=0.5`/`v=0.5` causes ±1 ULP texel flips;
      calling `glPixelStorei(GL_UNPACK_ALIGNMENT, 1)` fails if a minimal GL 1.1
      frontend only supports the default unpack alignment `4`.
    - *Mitigation*: Sample strictly at texel centers `(0.25, 0.75)` on axis-
      aligned quads. A 2×2 RGBA `GL_UNSIGNED_BYTE` texture has 8 bytes/row
      (already 4-byte aligned), requiring no `GL_UNPACK_ALIGNMENT` call.

22. **FM-E4: Incomplete `GL_LESS` depth test (missing reject, depth-write, or `GL_LEQUAL` distinction)**
    - *Failure*: Drawing only one near shape over clear depth does not verify
      far rejection, depth-buffer writes, or strict `<` vs `<=`.
    - *Mitigation*: Test 2 under `glOrtho(0,320,0,240,-1,1)` +
      `glClearDepth(1.0)` + `glDepthFunc(GL_LESS)` + `glDepthMask(GL_TRUE)`
      verifies all six outcomes across 8 interior probe pixels:
      background clear, mid-Z pass (`z_win=0.50`), far-Z pass over background
      (`z_win=0.80`), far-Z reject over mid-Z, near-Z pass over mid-Z
      (`z_win=0.20`), mid-near-Z (`z_win=0.45`) reject over near-Z and pass
      over mid-Z, and equal-Z (`z_win=0.20`) strict reject over near-Z.

23. **FM-E5: Incomplete `GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA` blend verification**
    - *Failure*: Checking only one opaque or 50% vertex draw misses `alpha=0`
      no-op bugs or dropped texture alpha under `GL_REPLACE`.
    - *Mitigation*: Over base `(40,80,200)`, Test 3 verifies untextured vertex
      `alpha=128` -> `(120,100,120)`, untextured vertex `alpha=0` ->
      `(40,80,200)`, and a 2×2 RGBA `GL_REPLACE` + `GL_BLEND` texture with
      four distinct alpha values (`128`, `0`, `255`, `64`) yielding exact
      integer targets `(120,60,140)`, `(40,80,200)`, `(220,180,30)`, and
      `(80,110,160)` in both `G9Raster` integer math and IEEE-754 OpenGL 1.1.

24. **FM-E6: Unchecked `glGetError()` across stages**
    - *Failure*: Pre-update `g9xgl.c` (or partial implementations) latch
      `GL_INVALID_OPERATION` on texture/depth/blend calls; without per-stage
      error checks, failures look like generic color mismatches.
    - *Mitigation*: Drain and assert `glGetError() == GL_NO_ERROR` at every
      stage with distinct nonzero exit codes (`12`, `13`, `15`, `17`, `20`).
