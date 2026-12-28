# Two-finger input and trackpad options in Windows 9x (`G9XSCRL.EXE`)

Mu's AuroraCsm translates MTP contacts into PS/2 mouse input. A quick two-finger tap or a physical click with two fingers sends the right mouse button. Both work without installing this program. One finger moves the pointer (with Mu's confirmed 1/5 legacy scaling) and handles primary clicks. The cursor stays put during two-finger gestures.

`G9XSCRL.EXE` runs silently in the background (`Glass9xTrackpadScroll` hidden window class), adds vertical two-finger scrolling (`WM_VSCROLL`) when the guest uses a standard 3-byte PS/2 mouse driver without native wheel support, and provides persistent per-guest **pointer speed** and **scroll behavior** controls through a Win9x notification-area icon, native Settings window, optional global keyboard shortcuts, and non-interactive CLI.

When unconfigured (no `G9XSCRL.INI`, or options at `default`), `G9XSCRL.EXE` performs zero disk writes, makes zero `SystemParametersInfoA` mutations, preserves the confirmed default one-finger pointer speed, preserves default `1x` natural two-finger scrolling (`SB_LINEDOWN` when sliding both fingers up), and preserves automatic native wheel suppression on Windows 95 (IntelliPoint), Windows 98 FE/SE, and Windows Me.

## OS compatibility and duplicate-scroll prevention

| OS | Default mouse stack on AuroraCsm | `G9XSCRL.EXE` scroll path & pointer/wheel controls |
| --- | --- | --- |
| Windows 95 OSR2 (`4.00.1111`) | 3-byte PS/2 (`*PNP0F0E`/`*PNP0F13`, `MouseId=0x00`), no native `SM_MOUSEWHEELPRESENT` | Fallback `WM_VSCROLL` active at 40 ms cadence while `G9TP` bit 0 is set and user scroll is enabled. Yields automatically if Microsoft IntelliPoint (`MouseZ` / `MSH_WHEELSUPPORT_MSG`) reports wheel support or firmware clears `G9TP` bit 0. Pointer speed uses `SPI_SETMOUSE` (`MouseThreshold1/2`, `MouseSpeed`); `SPI_GETMOUSESPEED`/`SPI_GETWHEELSCROLLLINES` are gated off on Win95 `4.00`. |
| Windows 98 FE (`4.10.1998`) / 98 SE (`4.10.2222A`) — standard 3-byte PS/2 | 3-byte PS/2 (`*PNP0F13`, `MouseId=0x00`, `SM_MOUSEWHEELPRESENT=0`) | Fallback `WM_VSCROLL` active at 40 ms cadence with configurable speed, direction, and pause/resume. Pointer speed updates `SPI_SETMOUSE` and `SPI_SETMOUSESPEED` (when supported). |
| Windows 98 FE / 98 SE — PS/2 IntelliMouse or USB HID wheel | 4-byte PS/2 (`MouseId=0x03`) or USB HID wheel (`MOUHID.VXD`), `SM_MOUSEWHEELPRESENT=1` | Fallback `WM_VSCROLL` is suppressed automatically (500 ms idle cadence, fresh counter baseline, zero `WM_VSCROLL` injection). Pointer speed (`SPI_SETMOUSE` + `SPI_SETMOUSESPEED`) and native wheel line count (`SPI_SETWHEELSCROLLLINES`, when non-default) remain configurable. |
| Windows Me (`4.90.3000`) | Inbox `MSMOUSE.VXD` probes PS/2 IntelliMouse (`0x03`) by default (`SM_MOUSEWHEELPRESENT=1`) | Native `WM_MOUSEWHEEL` handles scrolling; `G9XSCRL.EXE` stays suppressed at 500 ms idle cadence with zero duplicate scrolling. Pointer speed and native `SPI_SETWHEELSCROLLLINES` remain configurable. Fallback activates only if a non-wheel 3-byte PS/2 driver is explicitly forced (`SM_MOUSEWHEELPRESENT=0` and `G9TP` bit 0 set). |

## Configurable pointer speed and scroll behavior

### Presets

- **Pointer speed** (`PointerSpeed` in `G9XSCRL.INI`, `/ptr:`):
  - `slow`: Linear (`SPI_SETMOUSE {0, 0, 0}`, no acceleration; `SPI_SETMOUSESPEED=6` on 98/Me)
  - `gentle`: Low acceleration (`{10, 0, 1}`; `SPI_SETMOUSESPEED=8` on 98/Me)
  - `default`: **Untouched system baseline** (never calls `SPI_SETMOUSE`/`SPI_SETMOUSESPEED` at startup; restores captured boot-time values when returning from a non-default preset)
  - `fast`: High acceleration (`{4, 12, 2}`; `SPI_SETMOUSESPEED=14` on 98/Me)
  - `fastest`: Maximum acceleration (`{2, 6, 2}`; `SPI_SETMOUSESPEED=18` on 98/Me)
  - Non-default presets apply live with `SPIF_SENDCHANGE` only (never `SPIF_UPDATEINIFILE`), so removing `G9XSCRL.EXE` from Startup automatically restores Windows' own Control Panel defaults on the next boot.
- **Scroll speed** (`ScrollSpeed` in `G9XSCRL.INI`, `/scroll:`):
  - `slow`: `0.5x` in fallback mode (1 line per 2 `G9TP` ticks with direction-resetting fractional carry) / `1` line via `SPI_SETWHEELSCROLLLINES` on 98/Me
  - `default`: **Exact `1x` baseline** (1 `WM_VSCROLL` line per `G9TP` tick, max burst 12) / untouched `SPI_SETWHEELSCROLLLINES` on 98/Me
  - `medium`: `2x` in fallback mode (max burst 16) / `5` lines on 98/Me
  - `fast`: `3x` in fallback mode (max burst 18) / `8` lines on 98/Me
  - `page`: `SB_PAGEDOWN`/`SB_PAGEUP` (1 page per 2 `G9TP` ticks, max burst 4) / `WHEEL_PAGESCROLL` on 98/Me
- **Fallback scroll direction** (`ScrollDirection`, `/dir:`): `natural` (default, matches macOS) or `classic` (reversed). Applies to `G9XSCRL` fallback scrolling only; native Windows wheel direction is owned by the OS wheel driver.
- **Fallback scroll enable** (`ScrollEnabled`, `/enable:1|0`): Pause or resume `G9XSCRL` fallback scrolling without unloading pointer settings or tray controls. Resuming always takes a fresh `G9TP` counter baseline so ticks accumulated while paused are never replayed.
- **Global shortcuts** (`HotkeysEnabled`, `/hotkeys:1|0`): Optional `Ctrl+Alt` chords (all silent, zero audio):
  - `Ctrl+Alt+T`: Open / close the Settings window
  - `Ctrl+Alt+-` / `Ctrl+Alt+=`: Pointer speed slower / faster
  - `Ctrl+Alt+Down` / `Ctrl+Alt+Up`: Scroll speed slower / faster
  - `Ctrl+Alt+D`: Toggle fallback scroll direction (`natural` <-> `classic`)
  - `Ctrl+Alt+0`: Reset all options to defaults

### Tray icon, Settings UI, persistence, and CLI

- **Notification area (tray)**: Appears automatically once `Shell_TrayWnd` exists (handles both `TaskbarCreated` on 98/Me and delayed Explorer startup on stock Win95 OSR2). Left-click opens the 16-color VGA-safe keyboard-navigable Settings window (`Tab`, `Alt+P/S/N/E/G/R/C`, `Esc`); right-click opens a quick menu. Closing the Settings window leaves the background helper running.
- **Per-guest persistence (`G9XSCRL.INI`)**: Stored alongside `G9XSCRL.EXE` (e.g., `C:\G9X\G9XSCRL.INI`, pure 8.3 FAT16 filename) with automatic fallback to `%WINDIR%\G9XSCRL.INI` if the executable directory is read-only. Every save calls `WritePrivateProfileStringA(NULL, NULL, NULL, path)` to flush Win9x's INI cache immediately. No file is written until the user changes an option. No registry keys are written.
- **CLI & IPC**:
  - `G9XSCRL.EXE` (no args): Start silently in background; exits `0` immediately if `G9TP` is absent or an instance is already running (duplicate-launch safe).
  - `G9XSCRL.EXE /settings`: Open/focus the Settings window on the running instance (or start with UI open).
  - `G9XSCRL.EXE /ptr:<preset> /scroll:<preset> /dir:<natural|classic> /enable:<1|0> /hotkeys:<1|0>`: Save options to INI and live-reload the running instance via IPC.
  - `G9XSCRL.EXE /reset`: Reset INI to defaults and restore captured boot-time OS pointer/wheel settings on the running instance.
  - `G9XSCRL.EXE /status:<file>`: Write a read-only `KEY=VALUE` status snapshot (OS, `G9TP` state, native wheel status, active INI config, live `SPI_GETMOUSE`/`SPI_GETMOUSESPEED`/`SPI_GETWHEELSCROLLLINES`) without spawning a background instance.
  - `G9XSCRL.EXE /exit`: Stop the running helper cleanly and restore any overridden OS pointer/wheel settings.
  - Optional `/ini:<path>` overrides the INI file location for isolated testing.

### Failure modes guarded against

- **Breaking default one-finger speed**: Zero `SPI_SETMOUSE`/`SPI_SETMOUSESPEED` calls when `PointerSpeed=default`; boot-time OS values are captured lazily before the first non-default change and restored on reset or explicit exit.
- **Duplicate scroll when native wheel is active**: Checked on every poll via `G9TP` bit 0, `GetSystemMetrics(SM_MOUSEWHEELPRESENT)` (gated to 98/Me `4.10+`), and IntelliPoint `MSH_WHEELSUPPORT_MSG`. Suppressed mode always disarms, clears fractional remainder, re-baselines `counter`, drops to 500 ms idle, and sends zero `WM_VSCROLL`.
- **Stale delta replay / wrong-way remainder**: Any mode/flag/pause/config change disarms and zeroes fractional scroll remainder; reversing direction in `0.5x` or `page` mode clears opposite-sign remainder immediately.
- **Duplicate helper instances**: Named mutex `Glass9xTrackpadScroll` causes a second bare launch to exit `0` immediately without stealing focus or doubling scroll rate.
- **Post-Win95 imports, ABI drift, or non-i486 instructions**: Built as Win95 OSR2 PE32 subsystem `4.0` (`-march=i486`, `-nostdlib`, 88-byte Win95 `NOTIFYICONDATAA` compile-time assertion, strict Win95 OSR2 imported-symbol allowlist across `GDI32.dll`, `KERNEL32.dll`, `SHELL32.dll`, `USER32.dll`), verified by `make verify`.

## Interface assessment: palm rejection and backlight/brightness keys

Evaluated directly against Mu's `AuroraMtpInput.c`, `AuroraCsmUefiHost.c`, `AuroraCsmDevices.c`, `AuroraCsmDsdt.asl`, and `AuroraKblHwLib`:

- **Palm rejection — NOT implemented in guest Win9x**:
  - AuroraCsm translates Apple MTP trackpad reports into standard i8042 PS/2 relative packets (`dx`, `dy`, buttons, optional wheel) plus the read-only 16-byte `G9TP` scroll counter at `0x000FD040`. Raw MTP contact geometry (`TouchMajor`, contact coordinates, edge zones, finger count) and firmware typing-suppression controls are not exposed to Win9x.
  - Windows 95, 98, and Me lack `WH_KEYBOARD_LL`, `WH_MOUSE_LL`, and `GetLastInputInfo`; `WH_MOUSE` cannot suppress hardware PS/2 cursor movement in `MOUSE.DRV`/`VMOUSE` and would require injecting a system-wide hook DLL; Ring-3 i8042 `0xA7` port writes race unsafely with `VKD`/`VMOUSE`.
  - Genuine palm rejection belongs in **Mu firmware** (`AuroraMtpDecodeTrackpadReport`), which sees both raw MTP keyboard timestamps and per-contact `(X, Y, TouchMajor)` before emitting PS/2 packets.
- **Keyboard backlight & display brightness keys — NOT implemented in guest Win9x**:
  - `AuroraMtpDecodeKeyboardReport` explicitly drops all non-`0x01` HID reports (`Fn`/Consumer/Vendor report IDs `0x0C`, `0xFF`), so MacBook brightness/backlight consumer keys never reach the guest i8042 keyboard.
  - Although `AuroraKblHwLib` (FPWM0) exists in Mu for `AuroraBios` Setup, `AuroraCsm` never calls it and exposes no runtime keyboard-backlight or DCP panel-brightness interface to legacy guests (neither in `G9SM`, `G9TP`, `AuroraCsmDsdt.asl` `_BCL`/`_BCM`/`_BQC`, VGA/BGA registers, nor guest-accessible HVCs). Software VGA palette dimming is not genuine backlight control and breaks Mode `12h` / `G9XPAL.DRV`.
  - Genuine backlight/brightness key support belongs in **Mu `AuroraCsm`** (handling MTP Consumer reports directly on ARM64 to drive `AuroraKblHwSetBrightness` and a DCP backlight path, requiring no Win9x guest driver).
- **Audio**: Out of scope; `G9XSCRL.EXE` never emits beeps or touches audio APIs.

## Build and host-automated E2E verification

Build into a separate temporary output path without touching `build/`:

```sh
make -C drivers/trackpad OUT=/tmp/g9x-trackpad/G9XSCRL.EXE all verify
```

Run the repeatable host-automated E2E suite (dual reproducible cross-builds of `G9XSCRL.EXE` and `G9XINPT.EXE` into a separate temp directory, strict Win95 OSR2 PE32 import/ISA verification, and 100+ simulated Win95 OSR2, Win98 SE 3-byte/IntelliMouse, WinMe native wheel, reboot persistence, UI/tray/hotkey/CLI, and edge-case assertions compiled directly against `g9xscrl.c`):

```sh
python3 -B drivers/trackpad/run_e2e.py --work-dir /tmp/glass9x-input-e2e
```

This writes a verifiable JSON artifact at `/tmp/glass9x-input-e2e/e2e-evidence.json` containing binary SHA-256 hashes, full DLL/import inventories, reproducibility status, and simulated E2E pass/fail counts.

## Repeatable guest replay per OS

Always boot from a disposable copy with internal Mac storage inaccessible. Record the Glass9x commit, Mu firmware revision, board, OS edition/build, active mouse driver in Device Manager, and SHA-256 of `G9XSCRL.EXE` and `G9XINPT.EXE`. Record synthetic host-emulated reports separately from physical MTP gestures.

### Windows 95 OSR2 (`4.00.1111`)

1. **Unconfigured baseline check**: Stage `G9XSCRL.EXE` into `C:\G9X\` with no `G9XSCRL.INI`, boot with inbox 3-byte PS/2 (`*PNP0F0E`/`*PNP0F13`), and start `G9XSCRL.EXE`. Run `C:\G9X\G9XSCRL.EXE /status:C:\G9X\TP0.TXT` and `C:\G9X\G9XINPT.EXE /probe /out:C:\G9X\INP0.TXT`. Confirm `INI_EXISTS=0`, `CFG_POINTER_SPEED=default`, `SCROLL_MODE=FALLBACK_ACTIVE`, `SPI_MOUSESPEED_98=-1`, and untouched default `SPI_MOUSE_T1`/`T2`/`ACCEL`.
2. **Baseline gestures & duplicate launch**: Open a 100-line numbered file in Notepad. Verify one-finger pointer speed matches baseline, two-finger tap/click opens one context menu, two-finger up/down slides advance and return lines (`1x` natural), and launching a second bare `G9XSCRL.EXE` exits `0` without doubling scroll rate or opening UI.
3. **Configurable pointer speed, scroll behavior & persistence**: Open Settings via the tray icon (or `Ctrl+Alt+T` or `C:\G9X\G9XSCRL.EXE /settings`). Switch Pointer Speed to `Slow` (verify slower linear one-finger motion) and then `Fast` (verify quicker sweep), set Scroll Speed to `Medium (2x)` and uncheck `Natural scroll direction` (classic). Verify doubled reversed scrolling in Notepad and run `C:\G9X\G9XSCRL.EXE /status:C:\G9X\TP1.TXT`.
4. **Reboot persistence & reset**: Restart Windows cleanly, confirm `C:\G9X\G9XSCRL.INI` persisted and `C:\G9X\G9XSCRL.EXE /status:C:\G9X\TP2.TXT` still reports `fast`, `medium`, `classic`, and `SPI_MOUSE_T1=4`. Press `Ctrl+Alt+0` (or click **Reset Defaults** / run `/reset`), run `/status:C:\G9X\TP3.TXT`, and confirm boot-time `SPI_MOUSE_*` and `1x` natural scrolling are restored.

### Windows 98 FE (`4.10.1998`) and Windows 98 SE (`4.10.2222A`)

1. **Standard 3-byte PS/2 fallback check**: Verify Device Manager shows `Standard PS/2 Port Mouse` (`SM_MOUSEWHEELPRESENT=0`). Repeat steps 1–4 from Windows 95 OSR2, confirming `SPI_MOUSESPEED_98` updates alongside `SPI_MOUSE_T1`/`T2`/`ACCEL` and restores to `10` on `/reset`.
2. **Native wheel and duplicate-scroll check**: Enable PS/2 IntelliMouse (`MouseId=0x03`) or attach a USB HID wheel (`SM_MOUSEWHEELPRESENT=1`). Confirm native scrolling works in Notepad *before* launching `G9XSCRL.EXE`. Launch `G9XSCRL.EXE`, run `/status:C:\G9X\TP_NW0.TXT` (`SCROLL_MODE=NATIVE_SUPPRESSED`), and verify identical scroll distance (zero duplicate scrolling). Open Settings, confirm fallback-only direction/enable checkboxes are disabled, adjust Pointer Speed and Scroll Speed (`SPI_WHEEL_LINES`), verify reboot persistence and `/reset` restoration, and confirm zero duplicate scroll throughout.

### Windows Me (`4.90.3000`)

1. **Default native PS/2 wheel + persistence check**: Boot Windows Me with its inbox PS/2 driver (`MouseId=0x03`, `SM_MOUSEWHEELPRESENT=1`). Launch `G9XSCRL.EXE` (via `G9START.EXE` or manually), run `/status:C:\G9X\TP_ME0.TXT`, and confirm `SCROLL_MODE=NATIVE_SUPPRESSED`, `INI_EXISTS=0`, untouched default speed/wheel lines, and identical scroll distance in Notepad compared to running without `G9XSCRL.EXE` (zero duplicate scroll).
2. **Pointer speed & native wheel line persistence**: Change Pointer Speed (e.g., `Gentle` or `Fast`) and Scroll Speed (e.g., `Slow` -> `1` line or `Medium` -> `5` lines) via tray/UI/hotkeys, reboot cleanly, verify persistence with `/status:C:\G9X\TP_ME1.TXT` and zero duplicate scroll, then `/reset` and verify boot defaults (`SPI_WHEEL_LINES=3`, `SPI_MOUSESPEED_98=10`) return cleanly.
3. **Optional 3-byte PS/2 fallback check**: Only if Device Manager is explicitly configured with a non-wheel 3-byte PS/2 mouse driver (`SM_MOUSEWHEELPRESENT=0`), repeat the Windows 95 fallback Notepad and persistence checks.

## Firmware layout

The guest reads a 16-byte little-endian block at physical address `0x000FD040`.

| Offset | Type | Meaning |
| --- | --- | --- |
| 0 | u32 | ASCII `G9TP` (`0x50543947`) |
| 4 | u8 | Version 1 |
| 5 | u8 | Size 16 |
| 6 | u16 | Bit 0 enables the three-byte PS/2 fallback |
| 8 | u32 | Cumulative lines modulo 2³². Positive deltas scroll down, negative deltas scroll up. |
| 12 | u32 | Reserved, zero |

The helper samples every 40 ms while fallback is active (500 ms while paused or suppressed by firmware flags or native OS wheel support) and takes a fresh baseline on startup or whenever flags, options, or wheel state change. It ignores implausible jumps over 64 raw ticks, caps bursts safely (`12` lines at `0.5x`/`1x`, `16`–`18` lines at `2x`/`3x`, `4` pages in `page` mode), skips disabled or hidden windows, stops at a top-level window, and uses a 100 ms message timeout.

## Qualification limits

Host-automated E2E verification covers PE32 Win95/98/Me binary ABI/reproducibility and simulated desktop workflows across Win95 OSR2, Win98 SE, and WinMe. Real two-finger scrolling, pointer feel, reboot persistence, native wheel negotiation, and resume still need desktop verification on physical J516c hardware. See the [test record](../../docs/j516c-win9x.md).
