# Two-finger input in Windows 95

Mu's AuroraCsm translates MTP contacts into mouse input. A quick two-finger tap or a physical click with two fingers sends the right mouse button. Both work without installing this program. One finger still moves the pointer and handles primary clicks. The cursor stays put during two-finger gestures.

`G9XSCRL.EXE` adds vertical scrolling for the standard Windows 95 PS/2 driver. It runs without a visible window and sends `WM_VSCROLL` to the scrollable control under the pointer. Sliding both fingers up moves the document up to reveal later lines. Slide down to return. Applications with custom scroll handling may ignore these messages. There is no keyboard injection, horizontal scrolling or pinch zoom.

## Build and run

From the repository root, build with an i686 MinGW cross-compiler and binutils.

```sh
make -C drivers/trackpad verify
```

Copy `build/G9XSCRL.EXE` to the disposable guest disk and run it once after Windows starts. A second launch exits to avoid doubling the scroll rate. To start it automatically, place a shortcut in the guest's Startup folder. Remove that shortcut and restart Windows to disable the helper. It does not replace a mouse driver or write registry settings.

Use a legacy AuroraCsm build with the [MTP gesture changes](https://github.com/aurora-silicon/mu/commit/fe6f743faa16d1092a191487ab321759863c9d6a). If the firmware header is missing or unreadable at startup, the helper exits quietly. When a driver negotiates a PS/2 wheel, Mu sends wheel packets and disables the fallback.

## Repeatable guest check

1. Boot Windows 95 OSR2 from a disposable copy with internal storage inaccessible. Record the firmware revision, board, OS build and SHA-256 of the executable.
2. Open a text file with 100 numbered lines in Notepad. Leave the pointer over the text. Tap with two fingers, dismiss the context menu with Esc, then repeat with a physical two-finger click. Each action should open one menu without selecting text. Verify that a one-finger click still moves the caret.
3. Slide two fingers up, lift them one at a time and slide down. Verify that the line numbers advance and return, with no menu or cursor jump. Repeat after launching a second copy of the helper. Try a non-scrollable window and check for unintended input.
4. Keep before and after screenshots of the numbered lines and a sanitized result with the build identifiers. Record synthetic reports separately from physical gestures.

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

The helper samples every 40 ms and takes a fresh baseline on startup or when the flags change. It ignores implausible jumps over 64 lines and caps each burst at 12 lines. It skips disabled or hidden windows, stops at a top-level window and uses a 100 ms message timeout. Missed steps are discarded to avoid replaying a gesture over another application.
