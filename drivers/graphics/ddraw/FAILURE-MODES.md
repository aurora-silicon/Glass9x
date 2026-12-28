# Glass9x DirectDraw P0 Fullscreen & P1 DirectDraw Failure Modes

Pre-implementation failure-mode analysis (per repository testing policy in
`AGENTS.md`) for the Win9x P0 fullscreen and P1 DirectDraw 1/2/7 pass in
`drivers/graphics/ddraw/`.

## 1. Fullscreen Mode Switching, Display Settings & Restore (P0)

1. **FM-FS1: Display mode switch leaving stale G9R1 scanout (`G9_SHOW`) or stuck desktop**
   - *Failure*: Calling `RestoreDisplayMode`, switching `SetCooperativeLevel`
     back to `DDSCL_NORMAL`, calling `FlipToGDISurface`, losing focus, or
     releasing the last `IDirectDraw*` reference while `G9_SHOW` is active
     leaves the frozen fullscreen frame on screen for up to the 2-second G9R1
     lease, hiding the Windows desktop, Alt-Tab switcher, or Win32 dialogs.
   - *Mitigation*: Suspend/close the G9R1 session (`g9_end()` -> `G9_CLOSE`,
     which clears `s->visible = 0` and dirties desktop scanout immediately) on
     every `RestoreDisplayMode`, `EXCLUSIVE -> NORMAL` transition,
     `FlipToGDISurface`, focus loss, window destruction, and final `Release`.
     Track `gpu_thread` so off-thread notifications defer `g9_end()` safely
     rather than silently dropping the release.

2. **FM-FS2: Failing fullscreen on fixed-mode display drivers (`VGA.DRV`, `G9PANEL.DRV`)**
   - *Failure*: Requiring `ChangeDisplaySettingsA` to succeed breaks all
     fullscreen games on inbox `VGA.DRV` (640x480x4) and fixed-mode
     `G9PANEL.DRV` (3456x2234x32); calling `ChangeDisplaySettingsA` without
     `CDS_TEST` risks `DISP_CHANGE_RESTART` or unnecessary desktop flicker.
   - *Mitigation*: Only attempt `ChangeDisplaySettingsA(&dm, CDS_FULLSCREEN)`
     when the target window is visible, current desktop metrics differ, and
     `ChangeDisplaySettingsA(&dm, CDS_TEST | CDS_FULLSCREEN)` first returns
     `DISP_CHANGE_SUCCESSFUL`. On `DISP_CHANGE_BADMODE` / `DISP_CHANGE_BADFLAGS`
     / `DISP_CHANGE_RESTART` / `DISP_CHANGE_FAILED`, leave GDI untouched and
     use native G9R1 `G9_SHOW` scanout. Whenever `ChangeDisplaySettingsA` did
     succeed (`cds_changed != 0`), always restore with
     `ChangeDisplaySettingsA(NULL, 0)` on `RestoreDisplayMode`, focus loss,
     `DDSCL_NORMAL`, window destroy, and final `Release`.

3. **FM-FS3: Window style, border, Z-order, or placement corruption after fullscreen**
   - *Failure*: Entering exclusive fullscreen without saving original
     `GWL_STYLE`, `GWL_EXSTYLE`, and window `RECT`, or failing to restore them
     on `RestoreDisplayMode` / `DDSCL_NORMAL` / `Release`, leaves windowed apps
     stuck borderless or `HWND_TOPMOST`. Modifying windows when
     `DDSCL_NOWINDOWCHANGES` is set violates caller control.
   - *Mitigation*: Save original window style, extended style, and window rect
     once before modifying an exclusive window; skip all window mutations when
     `DDSCL_NOWINDOWCHANGES` is set; keep hidden windows hidden until shown;
     guard internal `SetWindowLongA`/`SetWindowPos`/`ShowWindow` calls with a
     re-entrancy flag (`in_wnd_change`); restore exact original style, rect,
     and `HWND_NOTOPMOST` on exit/restore.

4. **FM-FS4: Mid-session resolution change (`SetDisplayMode` with live primary/flip chain)**
   - *Failure*: Changing resolution (e.g. `320x240` -> `640x480`) while a
     primary surface exists leaves `staging`, backbuffers, and G9R1 stuck at
     the old dimensions, or leaks memory on partial reallocation failure.
   - *Mitigation*: Reject `SetDisplayMode` with `DDERR_LOCKEDSURFACES` if any
     surface on that `IDirectDraw*` is locked (or `DDERR_SURFACEBUSY` inside a
     3D scene); mark that object's video-memory surfaces lost and suspend G9R1
     on mode change; on `Primary->Restore()`, atomically allocate all new
     buffers before swapping pointers and re-open `g9_begin(new_w, new_h)` (or
     return `DDERR_WRONGMODE` if an active D3D7 device or attached Z-buffer has
     mismatched dimensions).

5. **FM-FS5: `GetDisplayMode` and `EnumDisplayModes` untruthfulness**
   - *Failure*: `GetDisplayMode` returning the client rect of a small window
     instead of desktop or active fullscreen dimensions; `EnumDisplayModes`
     omitting common <= `1280x800` 32bpp game resolutions or ignoring
     `DDEDM_REFRESHRATES` / `DDSD_REFRESHRATE` filters; accepting unsupported
     color depths or impossible refresh rates.
   - *Mitigation*: Return active fullscreen mode when set, else live desktop
     `SM_CXSCREEN x SM_CYSCREEN` (32bpp XRGB); enumerate authentic 32bpp modes
     within `G9_MAX_W x G9_MAX_H` (`320x200` through `1280x800`); report live
     `g9_timing() >> 24` refresh rate under `DDEDM_REFRESHRATES`; reject
     non-32bpp modes and mismatched refresh rates with `DDERR_UNSUPPORTEDMODE`.

## 2. Cooperative Level & Focus Loss (P0 / P1)

6. **FM-CL1: Duplicate exclusive owners or stubbed `TestCooperativeLevel`**
   - *Failure*: Two DirectDraw objects both claiming `DDSCL_EXCLUSIVE |
     DDSCL_FULLSCREEN`, or `TestCooperativeLevel` unconditionally returning
     `DD_OK` while focus is lost or another object owns exclusive mode.
   - *Mitigation*: Track process-wide `g_excl_dd`; reject competing exclusive
     requests with `DDERR_EXCLUSIVEMODEALREADYSET`; return
     `DDERR_NOEXCLUSIVEMODE` from `TestCooperativeLevel` when an exclusive
     object has lost focus/activation or been minimized,
     `DDERR_EXCLUSIVEMODEALREADYSET` to a windowed object while another object
     holds active exclusive mode, and `DDERR_WRONGMODE` if desktop mode changed
     out from under a windowed primary.

7. **FM-CL2: Broken `DDSCL_SETFOCUSWINDOW` / `DDSCL_SETDEVICEWINDOW` / `DDSCL_CREATEDEVICEWINDOW` or Alt+Enter transitions**
   - *Failure*: Games or DX7 frameworks separating focus and device windows
     fail `SetCooperativeLevel` with `DDERR_UNSUPPORTED`, or switching
     `EXCLUSIVE | FULLSCREEN` -> `NORMAL` -> `EXCLUSIVE | FULLSCREEN` leaks
     subclasses, owned device windows, or `g_excl_dd`.
   - *Mitigation*: Validate flag conflicts (`SETFOCUSWINDOW | SETDEVICEWINDOW`,
     `FPUSETUP | FPUPRESERVE`, missing prior focus window -> `DDERR_NOFOCUSWINDOW`,
     changing exclusive HWND without returning to `NORMAL` -> `DDERR_HWNDALREADYSET`);
     track `focus_hwnd`, `hwnd`, and `owned_device_hwnd` separately and tear
     down cleanly on `NORMAL` and final `Release`.

8. **FM-CL3: Window subclassing crashes, chained-proc corruption, or dangling `HWND`**
   - *Failure*: Unconditionally overwriting `GWL_WNDPROC` when an app
     subclassed on top of `DDRAW.DLL`, subclassing a foreign-process window,
     or accessing a destroyed window during `dd_Release` crashes Win9x.
   - *Mitigation*: Verify `GetWindowThreadProcessId(fw, &pid)` matches
     `GetCurrentProcessId()`; track subclasses in a linked `G9DDSubclass` node
     list; only restore `GWL_WNDPROC` when our proc is still at the head of
     the chain (otherwise detach `node->dd = NULL` and forward safely until
     `WM_NCDESTROY`); handle `WM_DESTROY` by triggering focus loss, releasing
     G9R1, restoring GDI mode, and detaching before `dd_Release`.

9. **FM-CL4: Missed focus loss or false focus loss on hidden probe windows**
   - *Failure*: Relying solely on `WM_ACTIVATEAPP` misses focus loss in apps
     that do not pump messages continuously; blindly checking
     `GetForegroundWindow() != hwnd` on creation falsely triggers focus loss on
     hidden windows (such as `DXGAME.EXE` `probe_legacy_surfaces` or games
     calling `SetDisplayMode` before `ShowWindow`).
   - *Mitigation*: Combine subclass event handling (`WM_ACTIVATEAPP`,
     `WM_ACTIVATE`, `WM_SIZE(SIZE_MINIMIZED/RESTORED)`, `WM_SHOWWINDOW`,
     `WM_DESTROY`, `WM_DISPLAYCHANGE`) with active polling in
     `dd_refresh_focus_state()`. Start exclusive mode active with
     `focus_observed = 0`; set `focus_observed = 1` once the window is actually
     visible and foreground; detect focus loss immediately on minimization,
     destruction, deactivation to an unowned window, or foreground theft after
     `focus_observed == 1`.

## 3. Lost Surfaces & Recovery (P1)

10. **FM-LS1: Surfaces never becoming lost or silently succeeding while lost**
    - *Failure*: Stubbed `IsLost`/`Restore`/`RestoreAllSurfaces` prevent games
      from detecting focus loss or reloading video assets; allowing `Lock`,
      `Blt`, `BltFast`, `Flip`, `GetDC`, or D3D7 `BeginScene`/`Clear`/`Draw*`
      on a lost surface corrupts state or hangs G9R1.
    - *Mitigation*: Mark video-memory surfaces (`PRIMARY`, `BACKBUFFER`,
      `VIDEOMEMORY` offscreen, `ZBUFFER`) as `lost = 1` on focus loss,
      `RestoreDisplayMode`, `EXCLUSIVE -> NORMAL`, or `SetDisplayMode` change,
      while keeping `SYSTEMMEMORY` surfaces and managed textures intact. Return
      `DDERR_SURFACELOST` from all rendering/access operations and `IsLost()`
      until restored.

11. **FM-LS2: Premature `Restore` while inactive, wrong implicit-surface restore, or broken D3D7 texture recovery**
    - *Failure*: `Restore()` succeeding while minimized/unfocused causes DDraw
      1/2 games to re-render into an inactive display; calling `Restore()` on
      an implicit backbuffer failing to report `DDERR_IMPLICITLYCREATED` or
      failing to restore all chain buffers via `Primary->Restore()`; restoring
      a D3D7 fullscreen target after `g9_end()` leaving the G9R1 texture slot
      unbound (`tw = th = 0`).
    - *Mitigation*: Reject `Restore()` / `RestoreAllSurfaces()` with
      `DDERR_NOEXCLUSIVEMODE` while focus is lost (and `DDERR_WRONGMODE` when
      display mode no longer matches); return `DDERR_IMPLICITLYCREATED` when
      `Restore()` is called directly on an implicit backbuffer; restore the
      entire flipping chain atomically on `Primary->Restore()`; on D3D7
      recovery, re-open `g9_begin(target->w, target->h)` and re-bind any live
      stage-0 texture via `IDirect3DDevice7_GetTexture`/`SetTexture`.

## 4. Flip Chain, GDI Handoff & DirectDraw 1/2/7 Parity (P1)

12. **FM-FC1: Single-backbuffer limit, copy-instead-of-rotate `Flip`, and cyclic refcount leaks**
    - *Failure*: Rejecting `dwBackBufferCount = 2` (triple buffering) or `3`
      breaks real games; copying `Back1 -> Primary` instead of rotating buffers
      breaks dirty-rect / multi-buffer games and `Flip(override)`; holding
      cyclic `AddRef` pointers between `Primary` and backbuffers leaks memory
      on teardown.
    - *Mitigation*: Support `dwBackBufferCount` `1..3` within a truthful 16 MiB
      bounded video-memory budget (`G9DD_VIDMEM_TOTAL = 16 MiB`); store strong
      refs only from `Primary` to `flip_chain[1..N]` with weak `flip_primary`
      back-pointers cleared on `Primary` destruction; perform O(1) buffer
      pointer rotation on `Flip(NULL)` and `Flip(override)`; avoid unnecessary
      full-screen `g9_read` PIO loops when `Primary` has not been modified
      directly (`staging_dirty == 0`), while syncing before rotation whenever
      `Primary` was modified directly.

13. **FM-FC2: `FlipToGDISurface`, `GetGDISurface`, `GetAttachedSurface`, `EnumAttachedSurfaces`, `EnumSurfaces`, and `GetDC` gaps across DDraw 1/2/7**
    - *Failure*: `FlipToGDISurface` leaving `G9_SHOW` covering Win32 dialogs;
      `dd1_GetGDISurface` / `dd2_GetGDISurface` returning `DDERR_UNSUPPORTED`;
      `GetAttachedSurface` failing to traverse `Back1 -> Back2 -> Primary`;
      `EnumAttachedSurfaces` and `EnumSurfaces` returning `DDERR_UNSUPPORTED`;
      `GetDC`/`ReleaseDC` failing on primary, backbuffer, and offscreen plain
      surfaces.
    - *Mitigation*: Track `gdi_surface_idx` across flips; make
      `FlipToGDISurface` rotate the GDI surface to front, suspend `G9_SHOW`
      without losing surfaces, lower `HWND_TOPMOST`, and transparently resume
      G9R1 on the next `Flip()`; return matching v1/v7 interface views from
      `GetGDISurface`, `GetAttachedSurface`, `EnumAttachedSurfaces`, and
      `EnumSurfaces`; extend `GetDC`/`ReleaseDC` (plus `GetSurfaceFromDC`) to
      primary, backbuffer, and offscreen plain surfaces.

## 5. Compatibility & Regression Guards

14. **FM-RG1: Breaking existing 239-draw lab suite (`DDTEST`, `DXTEST`, `DXGAME`, `QUALITY`) or Win95 ABI**
    - *Failure*: Adding extra GPU draws to `DDTEST.EXE` (must stay exactly 13)
      or `DXGAME.EXE` `probe_legacy_surfaces` (must keep exact 1-draw launcher
      handoff where windowed `s4` stays readable in staging across `game`
      fullscreen `SetDisplayMode` + `CreateSurface`); importing Win98+-only
      APIs (`GetAncestor`, `ChangeDisplaySettingsExA`, `EnumDisplayDevicesA`,
      `GetMonitorInfoA`); emitting non-i486 opcodes, CRT imports, or port I/O
      in `DDRAW.DLL`; breaking D3D7 ABI or `G9R1` protocol.
    - *Mitigation*: Leave `ddtest.c` and `ddraw.def` unchanged; keep new E2E
      tests strictly opt-in; never mark another DD object's windowed launcher
      primary lost during same-process handoff; verify imports, exports, PE32
      headers, i486 ISA, exact `DDTEST` (13) and `DXGAME` handoff (1) draw
      counts, and full P0/P1 behavior in an isolated scratch archive from
      `git archive HEAD` + local changes with ASan/UBSan host E2E execution.
