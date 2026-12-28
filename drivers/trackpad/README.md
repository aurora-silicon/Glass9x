# Two-finger input in Windows 9x (`G9XSCRL.EXE`)

Mu's AuroraCsm translates MTP contacts into mouse input. A quick two-finger tap or a physical click with two fingers sends the right mouse button. Both work without installing this program. One finger still moves the pointer and handles primary clicks. The cursor stays put during two-finger gestures.

`G9XSCRL.EXE` adds vertical scrolling when the guest uses a standard three-byte PS/2 mouse driver without native wheel support. It runs without a visible window and sends `WM_VSCROLL` to the scrollable control under the pointer. Sliding both fingers up moves the document up to reveal later lines. Slide down to return. Applications with custom scroll handling may ignore these messages. There is no keyboard injection, horizontal scrolling or pinch zoom.

## OS compatibility and duplicate-scroll prevention

| OS | Default mouse stack on AuroraCsm | `G9XSCRL.EXE` behavior |
| --- | --- | --- |
| Windows 95 OSR2 (`4.00.1111`) | 3-byte PS/2 (`*PNP0F0E`/`*PNP0F13`, `MouseId=0x00`), no native `SM_MOUSEWHEELPRESENT` | Active at 40 ms cadence, sending `WM_VSCROLL` while `G9TP` bit 0 is set. Yields automatically if Microsoft IntelliPoint (`MouseZ` / `MSH_WHEELSUPPORT_MSG`) reports active wheel support or firmware clears `G9TP` bit 0. |
| Windows 98 FE (`4.10.1998`) / 98 SE (`4.10.2222A`) — standard PS/2 | 3-byte PS/2 (`*PNP0F13`, `MouseId=0x00`, `SM_MOUSEWHEELPRESENT=0`) | Active at 40 ms cadence, sending `WM_VSCROLL` to standard scrollable controls (`Edit`, `ListBox`, `SysListView32`, `SysTreeView32`, `RichEdit`, vertical `ScrollBar`). |
| Windows 98 FE / 98 SE — PS/2 IntelliMouse or USB HID wheel | 4-byte PS/2 (`MouseId=0x03`) or USB HID wheel (`MOUHID.VXD`), `SM_MOUSEWHEELPRESENT=1` | Suppressed automatically (both via firmware clearing `G9TP` bit 0 for PS/2 `0x03` and via `GetSystemMetrics(SM_MOUSEWHEELPRESENT)` for PS/2 or USB HID wheel). Drops to 500 ms idle cadence, re-baselines `counter`, and sends zero `WM_VSCROLL` messages to prevent duplicate scrolling. |
| Windows Me (`4.90.3000`) | Inbox `MSMOUSE.VXD` probes PS/2 IntelliMouse (`0x03`) by default (`SM_MOUSEWHEELPRESENT=1`); USB HID wheel also sets `SM_MOUSEWHEELPRESENT=1` | Native `WM_MOUSEWHEEL` handles scrolling everywhere; `G9XSCRL.EXE` stays suppressed at 500 ms idle cadence with zero duplicate scrolling. Automatically activates at 40 ms with a fresh baseline only if a non-wheel 3-byte PS/2 driver is explicitly forced (`SM_MOUSEWHEELPRESENT=0` and `G9TP` bit 0 set). |

### Failure modes considered

- **Duplicate scroll when native wheel is active**: Relying only on firmware `G9TP` bit 0 misses USB HID wheel devices (where PS/2 `MouseId` remains `0x00`), third-party wheel drivers, or transient PS/2 re-init windows. On Windows 98, 98 SE and Me (`4.10+`), `G9XSCRL.EXE` also checks `GetSystemMetrics(SM_MOUSEWHEELPRESENT)` on every poll (gated off on Windows 95 `4.00`, where index `75` is unimplemented) and checks IntelliPoint `MSH_WHEELSUPPORT_MSG` on all 9x builds.
- **Stale delta replay across wheel-mode transitions**: Whenever `G9TP` bit 0 clears, `flags` changes, or native wheel support appears/disappears, `G9XSCRL.EXE` disarms (`g_armed = 0`) and records a fresh counter baseline before injecting any lines.
- **Duplicate helper instances**: A named mutex (`Glass9xTrackpadScroll`) causes a second launch to exit `0` immediately.
- **Post-Win95 imports or CPU instructions**: Built as Win95 OSR2 PE32 subsystem `4.0` (`-march=i486`, `-nostdlib`, `KERNEL32.dll` and `USER32.dll` only) and verified by `make verify`.

## Build and run

From the repository root, build with an i686 MinGW cross-compiler and binutils.

```sh
make -C drivers/trackpad verify
```

To build into a private output path without touching `build/`:

```sh
make -C drivers/trackpad OUT=/path/to/scratch/G9XSCRL.EXE all verify
```

Copy `build/G9XSCRL.EXE` to the disposable guest disk and run it once after Windows starts. A second launch exits to avoid doubling the scroll rate. To start it automatically, place a shortcut in the guest's Startup folder. Remove that shortcut and restart Windows to disable the helper. It does not replace a mouse driver or write registry settings.

Use a legacy AuroraCsm build with the [MTP gesture changes](https://github.com/aurora-silicon/mu/commit/fe6f743faa16d1092a191487ab321759863c9d6a). If the firmware header is missing or unreadable at startup, the helper exits quietly. When a driver negotiates a PS/2 wheel, Mu sends wheel packets and disables the fallback; on Windows 98, 98 SE and Me, `G9XSCRL.EXE` also suppresses fallback whenever the OS reports native wheel support.

## Repeatable guest replay per OS

Always boot from a disposable copy with internal Mac storage inaccessible. Record the Glass9x commit, Mu firmware revision, board, OS edition/build, active mouse driver in Device Manager, and SHA-256 of `G9XSCRL.EXE`. Record synthetic host-emulated reports separately from physical MTP gestures.

### Windows 95 OSR2 (`4.00.1111`)

1. Boot Windows 95 OSR2 with the inbox 3-byte PS/2 mouse driver (`*PNP0F0E` / `*PNP0F13`) and launch `G9XSCRL.EXE`.
2. Open a text file with 100 numbered lines in Notepad. Leave the pointer over the text. Tap with two fingers, dismiss the context menu with Esc, then repeat with a physical two-finger click. Each action should open one menu without selecting text. Verify that a one-finger click still moves the caret.
3. Slide two fingers up, lift them one at a time and slide down. Verify that the line numbers advance and return, with no menu or cursor jump. Repeat after launching a second copy of the helper (rate must not double). Try a non-scrollable window and check for unintended input.
4. Keep before and after screenshots of the numbered lines and a sanitized result with the build identifiers.

### Windows 98 FE (`4.10.1998`) and Windows 98 SE (`4.10.2222A`)

1. **Standard 3-byte PS/2 fallback check**: Verify Device Manager shows `Standard PS/2 Port Mouse` (no wheel driver). Launch `G9XSCRL.EXE` and repeat steps 2–4 from the Windows 95 checklist in Notepad and an Explorer file list. Confirm single-rate scrolling and no unintended input in a non-scrollable dialog.
2. **Native wheel and duplicate-scroll check**: Enable PS/2 wheel support (for example, select a Microsoft PS/2 IntelliMouse driver or enable wheel detection on the PS/2 mouse in Device Manager and reboot) or attach an emulated USB HID wheel pointer so Windows reports native wheel support. Confirm native two-finger scrolling works in Notepad (and IE/HTML Help) *before* launching `G9XSCRL.EXE`. Then launch `G9XSCRL.EXE` and repeat the same numbered-line swipe: verify scroll distance matches native-only rate (no duplicate scrolling) and launching a second copy exits cleanly.

### Windows Me (`4.90.3000`)

1. **Default native PS/2 wheel + duplicate-scroll check**: Boot Windows Me with its inbox PS/2 driver (which negotiates IntelliMouse `0x03` by default). Open the 100-line file in Notepad and confirm native two-finger scrolling works *without* `G9XSCRL.EXE`. Then launch `G9XSCRL.EXE`, repeat the same gesture, and confirm identical scroll rate (zero duplicate scroll).
2. **Optional 3-byte PS/2 fallback check**: Only if Device Manager is explicitly configured with a non-wheel 3-byte PS/2 mouse driver (so native wheel is absent), repeat the Windows 95 Notepad and Explorer scroll checks with `G9XSCRL.EXE` running.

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

The helper samples every 40 ms while fallback is active (500 ms while suppressed by firmware flags or native OS wheel support) and takes a fresh baseline on startup or whenever flags or wheel state change. It ignores implausible jumps over 64 lines and caps each burst at 12 lines. It skips disabled or hidden windows, stops at a top-level window and uses a 100 ms message timeout. Missed steps are discarded to avoid replaying a gesture over another application.

## Qualification limits

The scroll helper opened during 98 SE and Me Setup. Real two-finger scrolling, native wheel negotiation and resume still need a desktop test on J516c. See the [test record](../../docs/j516c-win9x.md).
