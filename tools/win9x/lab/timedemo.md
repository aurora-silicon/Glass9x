# Game launchers for disposable Windows 9x lab images

`tools/win9x/lab/timedemo.c` is a freestanding, no-CRT i486 Windows 95 PE32
test launcher staged as `C:\G9X\SMCTEST.EXE` on disposable Windows 95 OSR2,
Windows 98 SE and Windows Me guests for J516c graphics verification.

The default profile launches a locally supplied `C:\Q\GLQUAKE.EXE` (`demo1` timedemo in a
`320x240` window with `-condebug`), parses `C:\Q\ID1\QCONSOLE.LOG` or
`C:\Q\QCONSOLE.LOG` for authentic measured results, shuts down GLQuake cleanly
even when the game does not exit on its own, recovers display state on timeout
or error, and emits only fixed allowlisted ASCII markers and bounded decimal
digits to `COM1` (`0x3F8`).

No game executables, WAD/PAK files, or generated PE binaries are kept in Git.

## Qualification status

| Guest OS | Build | Compilation | Host parser check | Physical J516c boot |
| --- | --- | --- | --- | --- |
| Windows 95 OSR2 | 4.00.1111 | Host-built (`i686-w64-mingw32-gcc`) | Exercised | GLQuake launch on an earlier build. UT Entry and Quake II demo1 each reached at least 32 window presentations. See [the hardware results](../../../docs/j516c-desktop.md#quake-ii-startup-and-game-performance). |
| Windows 98 SE | 4.10.2222 | Host-built (`i686-w64-mingw32-gcc`) | Exercised | Untested |
| Windows Me | 4.90.3000 | Host-built (`i686-w64-mingw32-gcc`) | Exercised | Untested |

Windows 98 FE (4.10.1998) detection is preserved (`os=98fe`); FE runs cannot
substitute for SE.

## Compile procedure

Run `make win9x-game-lab` from the root. Under
`drivers/graphics/build/game-lab/`, select **one** of `GLQDEMO.EXE` (GLQuake),
`Q2DEMO.EXE` (Quake II playback) or `UTENTRY.EXE` (Unreal Tournament front
end) to stage as `SMCTEST.EXE`. The optional diagnostic G9XGPU.DLL is built
in this directory only. Never replace a DLL in a regular distribution.
No game content is included.

For a separate GLQuake build, use a private scratch directory outside Git
(`umask 077`). Add `-DG9_Q2TEST` or `-DG9_UTENTRY` for a different client.

```sh
umask 077
SCRATCH="$(mktemp -d "${TMPDIR:-/tmp}/g9x-timedemo.XXXXXX")"

i686-w64-mingw32-gcc \
  -Wall -Wextra -Werror -Os -march=i486 -mtune=i486 \
  -ffreestanding -fno-builtin -fno-stack-protector \
  -fno-asynchronous-unwind-tables -fno-ident \
  -fno-tree-loop-distribute-patterns -nostdlib -s \
  -Wl,--major-os-version,4,--minor-os-version,0,--subsystem,windows:4.0,--no-insert-timestamp,--entry,_WinMainCRTStartup@0 \
  -o "$SCRATCH/SMCTEST.EXE" \
  tools/win9x/lab/timedemo.c \
  -luser32 -lgdi32 -lkernel32
```

Verify the PE32 headers, imports (Win95 RTM `KERNEL32.dll`, `USER32.dll` and
`GDI32.dll` ANSI exports only; zero CRT), deterministic output, and i486-only
ISA before staging:

```sh
i686-w64-mingw32-objdump -p "$SCRATCH/SMCTEST.EXE"
i686-w64-mingw32-objdump -d "$SCRATCH/SMCTEST.EXE" | \
  grep -E '\b(cmov|cpuid|rdtsc|fcomi|fucomi|xmm|mm[0-7]|chkstk|bswap|cmpxchg8b|sysenter)\b' \
  || echo "ISA_CLEAN_I486"
shasum -a 256 "$SCRATCH/SMCTEST.EXE"
```

## Staging procedure (disposable guest image)

Always work on a private copy of a disposable disk image (`chmod 0600`, outside
Git) and never pass physical host block devices to staging tools.

1. Copy the disposable seed image (e.g. `cp -c <seed>.hdd "$WORK/system.hdd"`
   and `chmod 0600 "$WORK/system.hdd"`). Verify the seed image SHA-256 first.
2. Stage the locally supplied GLQuake client and data onto the FAT partition
   (example partition offset `32256` bytes = sector 63; adjust for your image's
   actual partition offset):

   ```sh
   IMG="$WORK/system.hdd@@32256"
   mmd -i "$IMG" ::Q ::Q/ID1
   mcopy -i "$IMG" "$LOCAL_GLQUAKE/glquake.exe" ::Q/GLQUAKE.EXE
   mcopy -i "$IMG" "$LOCAL_GLQUAKE/id1/pak0.pak" ::Q/ID1/PAK0.PAK
   ```

   Optional: if you maintain a locally generated `glquake` mesh precache
   directory for `ID1`, copy it under `::Q/ID1/` to shorten first-run mesh
   generation time.
3. Stage the Glass9x OpenGL driver DLLs being tested (from your private build
   output) into `::WINDOWS/SYSTEM/`:

   ```sh
   mcopy -o -i "$IMG" "$GFX_OUT/OPENGL32.DLL" ::WINDOWS/SYSTEM/OPENGL32.DLL
   mcopy -o -i "$IMG" "$GFX_OUT/G9XGPU.DLL"   ::WINDOWS/SYSTEM/G9XGPU.DLL
   ```

4. Stage the launcher binary as `C:\G9X\SMCTEST.EXE` (and do not include it in
   release guest packages):

   ```sh
   mcopy -o -i "$IMG" "$SCRATCH/SMCTEST.EXE" ::G9X/SMCTEST.EXE
   ```

5. Boot trigger per edition:
   - **Windows 95 OSR2 (504 MiB one-shot shell):** configure
     `C:\WINDOWS\SYSTEM.INI` `[boot]` `shell=C:\G9X\SMCTEST.EXE`. On boot,
     `SMCTEST.EXE` immediately restores `shell=Explorer.exe`, launches
     `EXPLORER.EXE`, waits up to 90 s for `Shell_TrayWnd`, starts
     `SYSTRAY.EXE 1` and `C:\G9X\G9START.EXE` (if present), logs
     `[G9LAB] Explorer`, and runs GLQuake.
   - **Windows 98 SE and Windows Me (1008 MiB workflow):** trigger
     `C:\G9X\SMCTEST.EXE` asynchronously after Explorer starts (e.g. via the
     Startup folder, non-blocking `Run`, or manual invocation). **Do not** use
     synchronous `HKLM\...\RunOnce`, because Explorer blocks `Shell_TrayWnd`
     creation while `RunOnce` executes and `SMCTEST.EXE` waits for
     `Shell_TrayWnd`.
   - Optional timeout override: `C:\G9X\SMCTEST.EXE -t <seconds>` overrides the
     default 900 s timeout (clamped to `10..3600` seconds). Zero arguments use
     the default 900 s timeout.

## Runtime behavior

1. **OS guard and port-I/O safety:** Checks `GetModuleHandleA("ntdll.dll") == NULL`,
   `GetVersion()` Win9x bit, and `GetVersionExA` (`VER_PLATFORM_WIN32_WINDOWS`,
   major 4) before executing any `outb 0x3F8` instruction or touching
   `SYSTEM.INI`. On Windows NT or Wine (even in Win9x compatibility mode), it
   performs zero port I/O, zero INI writes, and exits with code `10`.
2. **Pre-flight checks (fail closed):** Verifies `C:\Q\GLQUAKE.EXE`,
   `C:\Q\ID1\PAK0.PAK` (or `C:\Q\ID1\GFX.WAD`), `OPENGL32.DLL` (`C:\Q`,
   `<windir>\SYSTEM`, or `PATH`), deletes any stale `C:\Q\ID1\QCONSOLE.LOG` and
   `C:\Q\QCONSOLE.LOG` (failing closed if a stale log cannot be removed), and
   changes working directory to `C:\Q`.
3. **Known-good GLQuake launch:** Captures initial desktop `(w, h, bpp)`, sets
   `SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX)`
   so child GPFs or missing-DLL faults do not hang unattended boots on a modal
   system dialog, and launches:

   ```text
   C:\Q\GLQUAKE.EXE -window -gamma 0.5 -nosound -nocdaudio -noipx -noudp -nomouse -nojoy -width 320 -height 240 -condebug +gl_max_size 256 +gl_texturemode GL_NEAREST +timedemo demo1
   ```

4. **Live `QCONSOLE.LOG` monitoring and clean shutdown:** Standard GLQuake does
   not exit after `+timedemo demo1`; it prints
   `%i frames %5.1f seconds %5.1f fps\n` via `Con_DebugLog` (which flushes each
   write) and remains open at the console. `SMCTEST.EXE` polls both
   `C:\Q\ID1\QCONSOLE.LOG` and `C:\Q\QCONSOLE.LOG` every 500 ms using
   Win9x-compatible `FILE_SHARE_READ | FILE_SHARE_WRITE` (never NT-only
   `FILE_SHARE_DELETE`), requiring complete newline-terminated lines while the
   process is live so half-written lines are never parsed. Once a valid
   timedemo line appears:
   - Waits 250 ms in case the client exits on its own.
   - Posts `WM_CLOSE` to GLQuake's top-level window(s).
   - Because stock GLQuake (`vid_wgl.c`) responds to `WM_CLOSE` with a
     `"Confirm Exit"` `#32770` `MB_YESNO` dialog, `SMCTEST.EXE` detects a
     visible `#32770` dialog owned by the child PID containing `IDYES` and
     posts `WM_COMMAND(IDYES)` so GLQuake executes `Sys_Quit()` /
     `VID_Shutdown()`.
   - If the process does not exit within the grace period (5 s on completion,
     3 s on timeout), `TerminateProcess` terminates it cleanly.
5. **Modal error dialog detection:** If a visible `#32770` dialog owned by the
   child PID with `IDOK` and no `IDYES` (such as Quake's `Sys_Error` box)
   persists for 5 s without producing a timedemo result, `SMCTEST.EXE` posts
   `IDOK` (falling back to `TerminateProcess`) and fails cleanly with
   `reason=dialog` instead of waiting out the full timeout.
6. **Safe restoration:** Always restores `SetErrorMode`, working directory, and
   `ClipCursor(NULL)`. If desktop `(w, h, bpp)` changed or the process had to
   be killed, restores the display via `ChangeDisplaySettingsA(NULL, 0)` (with
   explicit pre-launch `DEVMODEA` fallback) and repaints via
   `InvalidateRect(NULL, NULL, TRUE)`. Unnecessary modesets are skipped on
   clean windowed runs whose display mode did not change.

## Allowlisted COM1 output protocol

Every emitted line consists solely of static allowlisted ASCII literals and
bounded unsigned decimal digits (no raw log text, no paths containing user
data, no host identifiers, and no fabricated numbers):

```text
[TD] start os=<95|98fe|98se|me|9x|non9x> build=<u16>
[TD] shell=restored
[G9LAB] Explorer
[TD] mode w=<u32> h=<u32> bpp=<u32>
[TD] launch game=glquake demo=demo1 w=320 h=240 timeout=<10..3600>
[TD] wait=<sec> log_bytes=<0..4194304>
[TD] parsed_live=1 elapsed=<sec>
[TD] dialog=error elapsed=<sec>
[TD] timeout=1 elapsed=<sec>
[TD] stop=self elapsed=<sec> rc=<u32>
[TD] stop=graceful rc=<u32>
[TD] stop=killed
[TD] restore_display=<ok|restart|badmode|failed|err>
[TD] log=<id1|root|none> bytes=<0..4194304>
[TD] result frames=<1..9999999> sec=<pos_dec> [fps=<pos_dec>]
[TD] status=pass
[TD] status=fail reason=<os|shell|no_exe|no_pak|no_module|no_gl|udp|stale_log|chdir|spawn|timeout|dialog|no_log|empty_log|no_result>
```

### Exit codes

| Code | Meaning |
| --- | --- |
| `0` | Valid measured timedemo result parsed (`status=pass`) |
| `3` | Explorer `Shell_TrayWnd` did not appear within 90 s (`reason=shell`) |
| `10` | Non-Win9x host detected (NT or Wine); zero port I/O performed (`reason=os`) |
| `11` | `C:\Q\GLQUAKE.EXE` missing (`reason=no_exe`) |
| `12` | Neither `C:\Q\ID1\PAK0.PAK` nor `C:\Q\ID1\GFX.WAD` present (`reason=no_pak`) |
| `13` | `OPENGL32.DLL` not found (`reason=no_gl`) |
| `14` | Pre-existing `QCONSOLE.LOG` could not be deleted (`reason=stale_log`) |
| `15` | `SetCurrentDirectoryA("C:\Q")` failed (`reason=chdir`) |
| `16` | `CreateProcessA` failed (`launch_err=<GetLastError>`, `reason=spawn`) |
| `17` | Quake II could not create and close a local UDP socket (`reason=udp`) |
| `20` | Timedemo timed out; process stopped and desktop restored (`reason=timeout`) |
| `21` | Persistent child modal error dialog detected (`reason=dialog`) |
| `22` | Process exited without creating `QCONSOLE.LOG` (`reason=no_log`) |
| `23` | `QCONSOLE.LOG` created but empty (`reason=empty_log`) |
| `24` | `QCONSOLE.LOG` present with data, no valid timedemo line (`reason=no_result`) |

## Failure modes documented and handled

- **Stale `QCONSOLE.LOG` false pass:** `Con_DebugLog` uses `O_APPEND`; pre-run
  deletion with fail-closed verification prevents reporting prior-run results.
- **Win9x `FILE_SHARE_DELETE` failure:** Polling uses only
  `FILE_SHARE_READ | FILE_SHARE_WRITE`.
- **Half-written timedemo line during live poll:** Live scans require `\r` or
  `\n` line termination; unterminated EOF lines are only considered after
  process exit.
- **Chunk boundary split & huge log protection:** 4 KiB streaming read with a
  512-byte line buffer handles lines straddling 4 KiB boundaries and caps total
  scan length at 4 MiB.
- **Malformed/invalid metrics (`0.0`, `1.#INF`, `nan`, negatives, overflow):**
  Fixed-point ASCII parser rejects zero frames, zero duration, zero FPS,
  non-digits, exponents, and values exceeding digit bounds; fractional leading
  zeros (e.g. `0.05`) are preserved verbatim without floating-point CRT calls.
- **GLQuake `WM_CLOSE` Confirm Exit stall:** Detected via `#32770` + `IDYES`
  and confirmed cleanly before falling back to `TerminateProcess`.
- **Unattended GPF / missing DLL modal hang:** Suppressed via inherited
  `SetErrorMode` flags; remaining app-level `Sys_Error` dialogs are detected
  and dismissed after 5 s.
- **Ring-3 `outb` fault on NT/Wine:** Prevented by `ntdll.dll` + Win9x version
  checks before any port I/O.
- **Hidden CRT / `libgcc` / i586 codegen:** Verified no-CRT, no 64-bit
  division, stack frames well under 4 KiB (no `___chkstk_ms`), and i486-only
  disassembly.

## Quake II test release

For an offline J516c run use [the desktop overlay](../../../patches/win9x/README.md)
with `--offline --offline-pcnet`. Keep a TCP/IP binding to the lab PCnet
adapter in the scratch guest. Mu supplies an in-memory DHCP lease so Windows
95 can start without a DHCP warning. It never forwards game traffic.
The test release opens UDP even during local playback. Removing the adapter
can leave it in a modal `UDP_OpenSocket: socket:` error before a draw. The
launcher now checks local socket creation before starting the game. A failure
leaves the desktop up and records `reason=udp` without logging any address.

The `-DG9_Q2TEST` profile uses `+set s_initsound 0` and `+set nocdaudio 1` for silent, windowed
`demo1.dm2` playback on a disposable disk. Use locally supplied
`Q2TEST.EXE`, `REF_GL.DLL`, `GAMEX86.DLL` in `C:\Q` and
`BASEQ2\PAK0.PAK` below it. Use the system Glass9x OpenGL library.
The extended local server timeout accommodates slow startup under
the interpreter. This uses `demomap`, so an exit does not yield a score.
Check the launch marker, independent AGX retirements, and rendered scene
separately. Use a bounded host watchdog for playback.

### Unreal Tournament demo 348

Use a private copy of the demo under `C:\UT` with the original System,
Maps, Textures and Sounds directories. In System, start `UT_GL.INI` from
the bundled game configuration. Set both GameRenderDevice and
WindowedRenderDevice to `OpenGLDrv.OpenGLRenderDevice`, set UseSound to
False and select a 640 × 480 window with 32-bit color. Keep OpenGLDrv.dll
and UnrealTournament.exe together. Use the disposable system-directory
graphics profile. The launcher opens `Entry.unr` with a visible log window and
a dedicated `UT_GL.LOG`. Sound and joystick input are disabled. The entry
map opens the menu. This probe does not benchmark a match. The map, game
and user configuration must remain outside the repository.

## Limitations

- **Physical coverage** requires a separate run per guest and driver revision.
  A launch, log growth or AGX retirement alone does not qualify a timedemo.
- **Fixed client layout:** Expects `C:\Q\GLQUAKE.EXE`, `C:\Q\ID1\PAK0.PAK` (or
  `GFX.WAD`), and `demo1` in `320x240` windowed mode; does not support custom
  game paths, mods (`-game`), or multi-run averaging.
- **Raw `0x3F8` COM1 logging:** Assumes virtual/emulated COM1 (`0x3F8`) as in
  AuroraCsm/QEMU without hardware 16550 flow-control polling (`LSR` THRE). On a
  physical legacy PC UART with a slow baud rate, rapid bursts could overrun a
  1-byte THR without THRE waiting.
- **Win9x shell/driver deadlocks:** If a kernel-mode display driver or GPU
  firmware submission hard-hangs the Win9x kernel itself, user-mode timeout and
  recovery cannot execute; host-side serial watchdog monitoring of `[TD] wait=`
  heartbeats is still required.
- **Timedemo format assumption:** Recognizes Quake 1 / GLQuake
  `<frames> frames <sec> seconds [<fps> fps]` (with minor spacing/comma/colon/
  `sec` variants); engines that only draw FPS on screen or use different log
  formats are not parsed.

## Optional authentic Direct3D benchmark support (discussion)

Adding an authentic Direct3D benchmark path is feasible as a separate opt-in
profile later, reusing the same Win9x OS guard, shell bootstrap, COM1
allowlisted protocol, `SetErrorMode`, process monitoring, timeout kill, and
display-mode restoration. It was intentionally kept out of the initial
`SMCTEST.EXE` build so the GLQuake harness remains small, deterministic, and
free of unverified DirectDraw/Direct3D assumptions.

Practical candidates and trade-offs on Win95 OSR2 / 98 SE / Me:

1. **DirectX 5/6/7 SDK samples (`tunnel.exe`, `d3dtex.exe`, `dolphin.exe`):**
   Very small and easy to fit on the 504 MiB Win95 OSR2 disk, and windowed
   modes exist, but stock SDK binaries only display FPS in the title bar or HUD
   and never exit on their own. Automating them without scraping arbitrary UI
   text requires either a thin locally built benchmark binary or an authentic
   client that writes a structured result file.
2. **Small real D3D demos/benchmarks (e.g. *Final Reality 1.01*, *Forsaken*
   demo `-benchmark`, *Expendable* demo `-timedemo`):**
   More compact than full games (~15–40 MiB) and authentic real-world Win9x
   Direct3D workloads, with several offering text/CSV/console result files.
   However, most default to fullscreen DirectDraw exclusive mode
   (`DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN`), require DirectX 5/6/7 runtime DLLs
   (`DDRAW.DLL`, `D3DIM.DLL` / `D3DIM700.DLL`) installed on the guest, and pose
   higher display-recovery risk during early GPU bring-up than windowed OpenGL.
3. **Full D3D games (*Unreal* with `D3DDrv` + `timedemo 1`, *Half-Life*
   `-d3d -window -condebug +timedemo`) or 3DMark99 MAX / 3D WinBench:**
   Strong real-world coverage (*Half-Life* even uses `-window -condebug`), but
   install sizes (100–400+ MiB) exceed the 504 MiB Win95 OSR2 seed image and
   suites like 3DMark99/WinBench add heavy installer, registry, and ActiveX/COM
   dependencies better suited to dedicated 1008 MiB+ 98 SE / Me test disks.

If an optional D3D client is added later:

- Gate it behind an explicit opt-in switch or dedicated client profile (never
  silently fall back between OpenGL and D3D).
- Require an authentic client that writes a deterministic result file, delete
  stale output before launch, parse strictly with bounded integer/fixed-point
  digits, and verify DirectX runtime + display-mode restoration independently on
  Windows 95 OSR2, 98 SE and Me.

### Optional presentation diagnostics

A loading screen can submit thousands of draws without displaying a game
frame. A failed swap, timer wrap, interleaved serial output or a restarted
process can also make a simple count misleading. On a disposable lab copy
with just one OpenGL client, build a separate G9XGPU.DLL as follows.
Keep the normal package and its five DLLs unchanged.

```sh
make win9x-game-lab
# Use drivers/graphics/build/game-lab/G9XGPU.DLL in the scratch guest.
```

On this build only, a completed windowed DIB presentation from a WGL swap
emits a bounded COM1 record. The trace excludes direct overlays. A second
client of G9XGPU could emit the same records, so run only the game.
Both fields in `[G9SWAP] <count> <tick>` are eight hexadecimal digits.
Tick is guest GetTickCount in milliseconds, subject to guest timer drift.
The first 16 swaps and every 16th swap through 4096 are logged. Treat
missing, repeated or out-of-order samples as inconclusive. The counts
include startup screens and menus. They measure DIB submissions. They cannot establish
panel refresh, gameplay FPS or a finished timedemo. Use the game result
line for a score. Never install the diagnostic DLL on a permanent system.

### Measuring host-observed intervals

Start the recorder before a new capture exists. Use the same game, map,
display mode, logging and build settings for both runs. On the cable host,
use a private directory and keep the serial log local.

```sh
umask 077
python3 -B tools/win9x/lab/presents.py "$SERIAL" "$PRIVATE/swaps.json" --record 600
# After clean shutdown, verify the samples against the completed log.
python3 -B tools/win9x/lab/presents.py "$SERIAL" "$PRIVATE/swaps.json" >"$PRIVATE/intervals.json"
```

The verifier requires one launch, 16 contiguous swap records and increasing
host timestamps. It matches the counts and guest ticks against the serial
log, drops the first two startup submissions and reports the median of the
13 intervals between swaps 3 and 16. The recorder polls every 50 ms. If
several records arrive together the timing is inconclusive. Pair this
report with [the hardware verifier](endurance.md) for GPU and shutdown
evidence. A swap marker alone cannot confirm hardware execution.
