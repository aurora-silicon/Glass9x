# Glass9x Lab Persistent Disk & IDE Robustness Verification

Lab-only verification tools for disposable Windows 98 / Me installations on the J516c AuroraCsm IDE path (`PCI\VEN_8086&DEV_7010`, inbox `MSHDC.INF`, `IOS.VXD`, `ESDI_506.PDR`). `VERIFY.EXE` and `PERSIST.MRK` are excluded from the guest release package and never staged by `tools/win9x/stage.py`.

For the [graphics lab](../../../drivers/graphics/), keep the raw captures private.
Use `graphics.py --require-spot --j516c-agx compare` for the current
[nine graphics clients](game-paths.md). For the earlier seven clients, use
`--require-clients` instead. Run the graphics check on the serial log and
`cooling.py` with both serial and Aura console logs. The graphics parser
also accepts a manual run in the documented order. Add `--rounds 2` to
the graphics command for the retained-disk exercise.

## Design & Safety Rules

- **Default behavior preserved**: Without the opt-in marker file, `VERIFY.EXE` runs the existing single-boot 8 MiB `C:\G9X\REPLAY.BIN` write/flush/reopen/verify check (SHA-256 `b4ff4cd7d62d445270298d28f099e03c076982a8c10d4b185d20414053463a09`) and emits all existing serial markers.
- **Ordinary Windows file I/O only**: `VERIFY.EXE` uses only standard Win32 4.0 APIs (`CreateFileA`, `WriteFile`, `FlushFileBuffers`, `ReadFile`, `SetFilePointer`, `GetFileSize`, `GetFileAttributesA`, `FindFirstFileA`/`FindClose`, `GetDiskFreeSpaceA`, `CloseHandle`). Zero raw IDE/ATA port accesses, zero `DeviceIoControl`, and zero registry edits.
- **Fail-closed & non-destructive**: Every file created by `VERIFY.EXE` (`REPLAY.BIN`, `PERSIST.BIN`, `PERSIST.B1`, `PERSIST.B2`) uses `CREATE_NEW`. It never truncates, deletes, or replaces existing unrelated files. Pre-existing conflicting files or malformed markers abort the persistent test without modifying disk state.
- **No forced DMA on physical hardware**: Neither `VERIFY.EXE`, `G9XSTOR.EXE`, `run.py`, nor `persist.py` ever writes `DMACurrentlyUsed` or alters Device Manager DMA settings. `--expect-dma` only selects which observed `PNP_ESDI_DMA_ENABLED` value (`0` default PIO, or `1` on a separately configured lab-only DMA copy) is asserted.
- **Preserved earlier logs**: On Boot 2, `VERIFY.EXE` directs `G9XDISP.EXE`, `G9XSTOR.EXE`, and `G9XINPT.EXE` to `VIDEO2.TXT`, `STORAGE2.TXT`, and `INPUT2.TXT` (leaving Boot 1's `VIDEO.TXT`, `STORAGE.TXT`, and `INPUT.TXT` intact on disk) and launches a dedicated `G9XAPM.EXE /labcheck` process. Its successful exit and flushed `APMTEST.TXT` report establish freshness on each boot. Startup keeps its independent `APMWIN.TXT` report. This avoids a race when graphics testing takes longer than the startup probe. On the host, `run.py --installed --persist` stores Boot 1 and Boot 2 artifacts in separate `out/boot1/` and `out/boot2/` directories and never mutates `lab.hdd` between Boot 1 and Boot 2.

## Opt-In Guest Marker File

To enable the two-boot 32 MiB persistent scratch exercise on a **disposable** scratch disk copy, place the exact ASCII marker file at:

- **Guest path**: `C:\G9X\PERSIST.MRK` (FAT16 image path: `::G9X/PERSIST.MRK`)
- **Canonical bytes (44 bytes, CRLF; LF also accepted by `VERIFY.EXE`)**:

~~~text
GLASS9X-DISPOSABLE-PERSIST-V1
SIZE_MIB=32
~~~

- **Canonical CRLF SHA-256**: `e31fd32fe52de6ab59dc8d50c295d158a6f2ec87a18918d675e97bd05b36d0f0` (verify with `python3 -B tools/win9x/lab/persist.py info`)

Activation is strictly fail-closed:
- Absent `C:\G9X\PERSIST.MRK` -> persistent 32 MiB test is **off** (`[DISKTEST] persist off`); default 8 MiB `REPLAY.BIN` check runs as before.
- Directory, empty file, extra lines/bytes, or wrong payload at `C:\G9X\PERSIST.MRK` -> rejected (`[DISKTEST] persist marker invalid`); zero persistent files created.
- Valid `C:\G9X\PERSIST.MRK` with pre-existing `PERSIST.BIN`, `REPLAY.BIN` (before Boot 1), unexpected `PERSIST.B1`/`PERSIST.B2`, or pre-existing `VIDEO2.TXT`/`STORAGE2.TXT`/`INPUT2.TXT` (before Boot 2) -> rejected (`[DISKTEST] persist conflict`); zero files created or modified.
- Less than 48 MiB free on `C:\` on Boot 1 -> rejected (`[DISKTEST] persist space fail`) so the 32 MiB write cannot exhaust disk space.

## Deterministic Guest Files & Reference Hashes

| Guest path | Size | Created on | Verification | Expected SHA-256 |
| --- | --- | --- | --- | --- |
| `C:\G9X\REPLAY.BIN` | 8 MiB (`8,388,608` B) | Boot 1 / single (`CREATE_NEW`) | Sequential 32 KiB blocks + exact size + EOF; re-verified read-only on Boot 2 | `b4ff4cd7d62d445270298d28f099e03c076982a8c10d4b185d20414053463a09` |
| `C:\G9X\PERSIST.BIN` | 32 MiB (`33,554,432` B) | Boot 1 (`CREATE_NEW`) | Sequential 1024 × 32 KiB blocks + exact size + EOF + 5 non-sequential `SetFilePointer` seek checks (`1023, 512, 255, 1, 0`); re-verified read-only on Boot 2 | `e412e1e2abba38e72ddfcefe3151e707d28429c934b12777a79873a088ab0070` |
| `C:\G9X\PERSIST.B1` | 49 B | End of passing Boot 1 (`CREATE_NEW`) | `GLASS9X-DISPOSABLE-PERSIST-V1\r\nPHASE=BOOT1_DONE\r\n` | Readback verified after flush |
| `C:\G9X\PERSIST.B2` | 49 B | End of passing Boot 2 (`CREATE_NEW`) | `GLASS9X-DISPOSABLE-PERSIST-V1\r\nPHASE=BOOT2_DONE\r\n` | Readback verified after flush |

Writing 8 MiB (`REPLAY.BIN`) + 32 MiB (`PERSIST.BIN`) = 40 MiB exceeds the staged 32 MiB `MaxFileCache=32768` VCache cap, forcing real disk I/O during Boot 1 and full cold-disk readback on Boot 2.

## Expected Sanitized Fixed Serial Strings

All strings below are fixed ASCII sent to COM1 (`0x3F8`) with zero volume labels, serial numbers, user identifiers, or network credentials.

### Existing Preserved Markers (Single-Boot & Boot 1 / Boot 2)

| Serial line | Meaning |
| --- | --- |
| `[VERIFY] explorer` | `Shell_TrayWnd` appeared |
| `[VERIFY] physical bytes <N>` | `GlobalMemoryStatus.dwTotalPhys` |
| `[VERIFY] 8 MiB write and read pass` | Single-boot / Boot 1 `REPLAY.BIN` write, flush, reopen, verify passed |
| `[VERIFY] I/O failure` | Single-boot / Boot 1 `REPLAY.BIN` failed |
| `[VERIFY] launch failed` | `WinExec` failed to start a probe |
| `[VERIFY] shell absent` | `Shell_TrayWnd` timed out |
| `[DISKTEST] display yes` / `no` | `VIDEO.TXT` (Boot 2: `VIDEO2.TXT`) contains `RESULT=PASS` |
| `[DISKTEST] input yes` / `no` | `INPUT.TXT` (Boot 2: `INPUT2.TXT`) contains `RESULT=PASS` |
| `[DISKTEST] two channels yes` / `no` | `PNP_IDE_CHANNELS_STARTED=2` |
| `[DISKTEST] one ESDI yes` / `no` | `PNP_ESDI_STARTED=1` |
| `[DISKTEST] DMA yes` / `no` | Legacy check for `PNP_ESDI_DMA_ENABLED=1` |
| `[DISKTEST] fallback yes` / `no` | `REASON=NO_ESDI_DISK` (expect `no`) |
| `[DISKTEST] storage yes` / `no` | `RESULT=PASS` in storage report |
| `[DISKTEST] battery yes` / `no` | Exit code zero and `result: PASS` in `APMTEST.TXT` |
| `[DISKTEST] missing report` | A probe output file could not be opened |
| `[DISKTEST] done` | `VERIFY.EXE` finished all checks |

### Positive DMA=0 vs DMA=1 & IDE Robustness Markers

Emitted on every run from `STORAGE.TXT` (Boot 1 / single) or `STORAGE2.TXT` (Boot 2):

| Observed `G9XSTOR` state | Expected exact serial lines |
| --- | --- |
| PIO (`PNP_ESDI_DMA_ENABLED=0`, unique line) | `[DISKTEST] DMA no`, `[DISKTEST] DMA=0 yes`, `[DISKTEST] DMA=1 no` |
| DMA (`PNP_ESDI_DMA_ENABLED=1`, unique line) | `[DISKTEST] DMA yes`, `[DISKTEST] DMA=0 no`, `[DISKTEST] DMA=1 yes` |
| Storage report missing | `[DISKTEST] missing report`, `[DISKTEST] DMA state missing` |
| Field absent, duplicated, or value not `0`/`1` | `[DISKTEST] DMA no`, `[DISKTEST] DMA=0 no`, `[DISKTEST] DMA=1 no`, `[DISKTEST] DMA state unexpected` |
| `IOS_NOIDE_FLAG=CLEAR` | `[DISKTEST] NoIDE clear yes` (else `no`) |
| `PNP_IDE_PORTDRV=ESDI_506` | `[DISKTEST] portdrv ESDI_506 yes` (else `no`) |

### Opt-In Two-Boot Persistent Scratch Markers

| Mode / Condition | Expected exact serial lines |
| --- | --- |
| Default single-boot (`PERSIST.MRK` absent) | `[DISKTEST] persist off` |
| Boot 1 pass | `[VERIFY] 8 MiB write and read pass`, `[DISKTEST] persist phase boot1`, `[VERIFY] 32 MiB write and read pass`, `[DISKTEST] persist boot1 pass` |
| Boot 2 pass | `[DISKTEST] persist phase boot2`, `[VERIFY] 8 MiB persist read pass`, `[VERIFY] 32 MiB persist read pass`, `[DISKTEST] persist boot2 pass` |
| Boot 3+ (already completed) | `[DISKTEST] persist phase done`, `[DISKTEST] persist already complete`, `[DISKTEST] done` |
| Malformed/directory `PERSIST.MRK` | `[DISKTEST] persist marker invalid` |
| Pre-existing conflicting file(s) | `[DISKTEST] persist conflict`, `[DISKTEST] done` |
| Insufficient free space (< 48 MiB) | `[DISKTEST] persist phase boot1`, `[DISKTEST] persist space fail`, `[DISKTEST] persist boot1 fail` |
| Boot 1 8 MiB failure | `[VERIFY] I/O failure`, `[DISKTEST] persist phase boot1`, `[DISKTEST] persist skipped replay fail`, `[DISKTEST] persist boot1 fail` |
| Boot 1 32 MiB or `PERSIST.B1` failure | `[VERIFY] 32 MiB I/O failure`, `[DISKTEST] persist boot1 fail` |
| Boot 2 missing `PERSIST.BIN` | `[DISKTEST] persist boot2 missing`, `[VERIFY] 32 MiB persist read fail`, `[DISKTEST] persist boot2 fail` |
| Boot 2 8 MiB or 32 MiB mismatch | `[VERIFY] 8 MiB persist read fail` and/or `[VERIFY] 32 MiB persist read fail`, `[DISKTEST] persist boot2 fail` |
| New APM child failed or timed out | `[DISKTEST] battery no` |

## Usage

Rebuild `build/VERIFY.EXE` before running host or hardware tests:

~~~sh
make build/VERIFY.EXE
~~~

### Isolated Synthetic Host Replay (`run.py`)

Default single-boot 8 MiB PIO replay (unchanged output layout):

~~~sh
python3 -B tools/win9x/lab/run.py "$HOST" "$ISO" "$PRIVATE/installed.hdd" "$PRIVATE/replay" --installed
~~~

Opt-in two-boot 32 MiB persistent scratch PIO replay (preserves Boot 1 under `out/boot1/` and Boot 2 under `out/boot2/`):

~~~sh
python3 -B tools/win9x/lab/run.py "$HOST" "$ISO" "$PRIVATE/installed.hdd" "$PRIVATE/persist" --installed --persist
~~~

1. Wait for `[DISKTEST] done` in `$PRIVATE/persist/boot1/serial`, then trigger a clean Windows shutdown via `$PRIVATE/persist/boot1/input.pipe`.
2. `run.py` verifies Boot 1 offline (clean FAT16, 8 MiB and 32 MiB SHA-256 digests, `PERSIST.B1`, `STORAGE.TXT`, serial markers). Only if Boot 1 is clean does it boot Boot 2 on the exact unmodified `lab.hdd`.
3. Wait for `[DISKTEST] done` in `$PRIVATE/persist/boot2/serial`, then trigger a clean Windows shutdown via `$PRIVATE/persist/boot2/input.pipe`.
4. Inspect `$PRIVATE/persist/report.json`.

For a separate lab-only disposable copy where DMA was manually enabled in Device Manager inside the guest (never forced by scripts or on physical hardware), pass `--expect-dma 1`:

~~~sh
python3 -B tools/win9x/lab/run.py "$HOST" "$ISO" "$PRIVATE/dma-seed.hdd" "$PRIVATE/persist-dma" --installed --persist --expect-dma 1
~~~

### Physical J516c / Manual Disposable Scratch Workflow (`persist.py`)

~~~sh
python3 -B tools/win9x/lab/persist.py info
python3 -B tools/win9x/lab/persist.py prepare "$PRIVATE/installed.hdd" "$PRIVATE/j516c-persist.hdd" --persist
~~~

Boot a writable disposable copy of `$PRIVATE/j516c-persist.hdd`, wait for `[DISKTEST] done` in Boot 1 serial, perform a clean Windows restart (or shutdown + second boot of the same scratch disk), wait for `[DISKTEST] done` in Boot 2 serial, and validate each captured serial log offline:

~~~sh
python3 -B tools/win9x/lab/persist.py check-serial "$PRIVATE/boot1.serial" --phase boot1 --expect-dma 0
python3 -B tools/win9x/lab/persist.py check-serial "$PRIVATE/boot2.serial" --phase boot2 --expect-dma 0
~~~

For an offline post-shutdown scratch disk image, verify FAT16 integrity, hashes, and reports read-only:

~~~sh
python3 -B tools/win9x/lab/persist.py check-disk "$PRIVATE/scratch.hdd" --phase boot2 --expect-dma 0
~~~
