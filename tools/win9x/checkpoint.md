# Offline CSM checkpoint reconstruction (`checkpoint.py`)

`tools/win9x/checkpoint.py` implements the host-side half of safe reboot
persistence for volatile AuroraCsm temporary RAM disks on Glass9x. It
reconstructs a new, private, read-only offline disk image (`504 MiB` for
Windows 95 OSR2 or `1008 MiB` for Windows 98 / Me) by applying a verified,
complete, sequential `TempSave` checkpoint from a per-run host inbox onto a
digest-bound verified base disk.

This tool is strictly offline. It never opens physical block devices, never
performs network I/O, never modifies the base disk or inbox, never overwrites
an existing output or receipt, and never weakens the firmware `G9Private`
networking guard.

## Firmware `TempSave` ABI contract

In the volatile AuroraCsm host (`AuroraCsmUefiHost.c`, patched via
`patches/win95/radio/build.py` for `win95`, `win98`, and `winme`):

- **Fixed disk sizes and cumulative dirty map**
  - `win95`: `STATIC UINT8 DirtyMiB[504]` (`528,482,304` bytes).
  - `win98` / `winme`: `STATIC UINT8 DirtyMiB[1008]` (`1,056,964,608` bytes).
  - Every `UefiWriteDiskDirect` write to `CSM_DRIVE_HDD` sets `DirtyMiB[i] = 1`
    for each touched 1 MiB slice `i = (Off >> 20) .. ((Off + Len - 1) >> 20)`.
  - `DirtyMiB` is zero-initialized at firmware boot and **cumulative** across
    writes and in-guest restarts (`RestartGuest`): once a MiB is marked `1`,
    it remains `1` for every subsequent checkpoint in that firmware session.
- **Per-checkpoint commit order (`TempSave`)**
  - A static `UINT32 Seq` starts at `0` and increments (`Seq++`) on each
    checkpoint, so valid sequences are strictly contiguous `1, 2, ..., K`.
  - For `i = 0 .. sizeof(DirtyMiB) - 1`, whenever `DirtyMiB[i] != 0`, firmware
    calls `TempSend` to create a fresh file in the private per-run inbox named:
    `disk-%04u-%03u.raw` (`1,048,576` bytes each).
  - Note on `1008 MiB` formatting: `%03u` is a minimum width, not a truncation,
    so indices `0..999` format as three digits (`000`..`999`) and indices
    `1000..1007` format as four digits (`1000`..`1007`, e.g.
    `disk-0001-1007.raw`).
  - Only **after** every dirty 1 MiB block transfer succeeds does `TempSave`
    emit the commit marker `map-%04u.bin` containing `sizeof(DirtyMiB)` raw
    bytes (`504` or `1008` bytes, each strictly `0x00` or `0x01`), then logs
    `[TEMP] Disk checkpoint %u complete`.
  - If any `TempSend` call fails, `TempSave` returns `FALSE` without emitting
    `map-%04u.bin` (and on reboot/shutdown firmware closes SMC/GPU power and
    parks).
- **Coexisting inbox entries and privacy exclusion**
  - Periodic framebuffer captures (`frame-%06u-%ux%u.bgrx`) emitted by
    `TempSend` into the same per-run inbox are recognized as regular files and
    ignored (never read); their count is reported in `ignored_frame_captures`.
  - Any other unexpected filename, subdirectory, symlink, device node, FIFO, or
    partial/temp file in the inbox causes fail-closed rejection.
  - Once guest networking/wireless runs, firmware sets `G9Private = TRUE` and
    refuses `TempSave`. **Never export, archive, or reconstruct a networked or
    Wi-Fi-joined guest disk.**

## Disk geometry contract

Both the base disk and the reconstructed disk must match the exact BIOS FAT16
geometry enforced by [stage.py](stage.py):

| Profile | Size | Logical CHS (`C/H/S`) | Partition 1 | BPB cluster size | FAT16 tables |
| :--- | :--- | :--- | :--- | :--- | :--- |
| Windows 95 OSR2 | `504 MiB` (`528,482,304` B) | `1024 / 16 / 63` | Active (`0x80`), type `0x06`, LBA `63`, `1,032,129` sectors; slots 2–4 zero | `16` sectors (`8 KiB`) | 2 × `252` sectors (`129,024` B) |
| Windows 98 / Me | `1008 MiB` (`1,056,964,608` B) | `1024 / 32 / 63` | Active (`0x80`), type `0x06`, LBA `63`, `2,064,321` sectors; slots 2–4 zero | `32` sectors (`16 KiB`) | 2 × `252` sectors (`129,024` B) |

- The **base disk** must always have matching, clean FAT16 tables
  (`FAT1 == FAT2` and `FAT1[:4] == f8 ff ff ff`).
- By default, the **reconstructed disk** must also have matching, clean FAT16
  tables so it is safe to boot on the next session and directly accepted by
  [stage.py](stage.py).
- For forensic inspection of a live-hotkey (`` ` ``) snapshot taken while
  Windows was still running (as inspected by [verify-win95.py](../verify-win95.py)),
  pass `--allow-dirty-fat`. MBR, partition table, BPB geometry, and the `f8 ff`
  FAT media descriptor are still strictly enforced, and the JSON receipt records
  `"output_fat_clean": false`.

## Safety and fail-closed rejection rules

`checkpoint.py` runs with `umask 077`, disables core dumps (`RLIMIT_CORE = 0`),
and fails closed with exit status `1` (CLI usage errors exit `2`) before
creating any output path on any of the following conditions:

- **Unsafe paths, symlinks, devices, and network URIs**:
  - Rejects URI/network paths (`http://`, `smb://`, `nfs://`, `ssh://`,
    `file://`, etc.) and any path referencing `/dev` (raw or resolved).
  - Uses `lstat` + `O_NOFOLLOW` + `O_NONBLOCK` + `fstat` (`S_ISREG`) on every
    file and `O_DIRECTORY | O_NOFOLLOW` (`dir_fd`) on the inbox directory.
    Symlinks, block/character devices, FIFOs, sockets, and subdirectories are
    rejected immediately without blocking or following links.
  - Refuses output or receipt paths inside the Glass9x Git repository or inside
    the inbox directory.
- **Mandatory base digest binding**:
  - `reconstruct` requires `--base-sha256` and/or `--base-receipt` (accepting
    receipts from `stage.py` or a prior `checkpoint.py` run). When both are
    provided, they must agree on SHA-256 and `disk_mib`.
  - Wrong base SHA-256 or mismatched `disk_mib` fails closed with zero output.
- **Complete, ordered, monotonic checkpoint stream**:
  - Rejects empty inboxes, non-canonical filenames (including `0000`, wrong
    zero padding, wrong case, trailing `.part`/`.tmp`), and out-of-range MiB
    indices (`>= 504` or `>= 1008`).
  - Rejects sequence gaps (must be contiguous `1..K` starting at `1`).
  - Rejects missing or truncated/oversized `map-%04u.bin`, non-`0x00`/`0x01`
    bytes inside a dirty map, and non-monotonic maps (a MiB dirty in `Seq - 1`
    cleared in `Seq`).
  - Rejects missing dirty blocks, extra unmapped blocks not marked in the map,
    and truncated or oversized `disk-%04u-%03u.raw` files (`!= 1,048,576` B).
  - By default, rejects an inbox with an uncommitted trailing transfer (e.g.
    `disk-0002-*.raw` present without a complete `map-0002.bin`). An operator
    who intentionally wants to recover an earlier committed sequence `K` after
    `K + 1` aborted mid-transfer must pass **both** `--seq K` and
    `--allow-trailing-incomplete` (still rejecting gaps, tampering where a
    complete `map-(K+1)` exists with missing blocks, and all unsafe files).
- **Source/output pinning and atomic no-overwrite recovery**:
  - Every verified map and block is pinned by `(st_dev, st_ino, st_size, sha256)`
    under the pinned inbox `dir_fd`, re-verified during apply, and re-verified
    alongside a full base-disk re-hash after reconstruction (catching live
    writes or path swaps).
  - Reconstruction streams into a private `0700` temporary directory inside the
    output parent, writes sparse holes for all-zero 1 MiB slices, runs `fsync`,
    verifies output layout and full readback SHA-256, sets mode `0400`, and
    publishes atomically with `os.link` (never `os.replace`, so an existing
    file or dangling symlink is never overwritten).
  - If `--receipt` is provided, the receipt is also `fsync`ed, set to `0400`,
    and published with `os.link`; if publishing the receipt fails, the freshly
    linked output inode is unlinked cleanly.
  - Receipts contain only sanitized metadata (schema, sizes, sequence numbers,
    dirty MiB indices, FAT status, and SHA-256 digests)—never local host paths,
    volume labels, or disk contents.

## CLI usage and host integration

Run from the Glass9x repository root with `umask 077` and all disks, inboxes,
and receipts in private directories outside Git.

### 1. Inspect a completed per-run inbox (read-only)

```sh
umask 077
python3 -B tools/win9x/checkpoint.py inspect "$INBOX" --disk-mib 1008
```

### 2. Reconstruct an offline disk after clean shutdown or reboot

```sh
umask 077
python3 -B tools/win9x/checkpoint.py reconstruct \
  "$PRIVATE/seed.hdd" \
  "$PRIVATE/run1-inbox" \
  "$PRIVATE/boot1.hdd" \
  --base-sha256 "$SEED_SHA256" \
  --receipt "$PRIVATE/boot1.json"
```

Or bind directly to an existing `stage.py` or prior `checkpoint.py` receipt:

```sh
python3 -B tools/win9x/checkpoint.py reconstruct \
  "$PRIVATE/boot1.hdd" \
  "$PRIVATE/run2-inbox" \
  "$PRIVATE/boot2.hdd" \
  --base-receipt "$PRIVATE/boot1.json" \
  --receipt "$PRIVATE/boot2.json"
```

### 3. Verify a reconstructed disk before serving the next boot

```sh
python3 -B tools/win9x/checkpoint.py verify \
  "$PRIVATE/boot2.hdd" \
  --receipt "$PRIVATE/boot2.json"
```

### 4. Host launcher lifecycle for safe multi-reboot persistence

1. Keep the served base disk read-only (`0400`) and pinned by SHA-256 (or
   receipt) in a private directory outside Git.
2. Allocate a fresh, empty `0700` per-run HvXfer inbox directory for each
   non-networked boot (`G9Private == FALSE`). Never reuse an inbox across two
   firmware boots (`Seq` resets to `1` on each firmware boot).
3. Wait until the guest shuts down cleanly (or the host session exits and the
   HvXfer host bridge has closed all inbox file descriptors). Never run
   `checkpoint.py` while transfers are still in flight.
4. Run `checkpoint.py reconstruct` against the pinned base and fresh inbox to
   publish a new `0400` disk + receipt at a new path; keep the previous base
   image intact until the new image passes `checkpoint.py verify` (and optional
   `stage.py` / guest verification).
5. On the next non-networked boot, serve the newly verified `0400` image with a
   new empty inbox and chain `--base-receipt` to the previous receipt.
6. If a session requires Wi-Fi/networking, disable the HvXfer inbox in the boot
   profile (matching `tools/autojoin/boot.py` and `tools/j516c/verify.py`) and
   do not persist checkpoints from that session.

## Limits

- **Offline only**: `checkpoint.py` does not talk to Aura HvXfer, USB, network
  endpoints, or live firmware. It assumes the host transfer daemon has already
  flushed and closed all inbox files.
- **No filesystem-level repair or content inspection**: `checkpoint.py`
  validates MBR, partition table, BPB geometry, and FAT1/FAT2 equality + clean
  shutdown header (`stage.py` invariants), but does not run `fsck`/ScanDisk on
  directory chains or Windows registry hives, and never inspects or extracts
  guest files.
- **Single-session inbox assumption**: Because `TempSave` resets `Seq` to `1`
  and `DirtyMiB` to all zeroes on every firmware boot, each inbox directory must
  belong to exactly one firmware boot session. Mixing two runs into one inbox
  fails monotonicity/completeness or cannot be disambiguated.
- **No per-block cryptographic authentication from firmware**: `TempSave`
  transfers raw 1 MiB blocks and a raw dirty map without firmware-signed MACs;
  integrity during transport relies on the trusted local USB HvXfer link plus
  `TempSave`'s block-before-map commit ordering and `checkpoint.py`'s size,
  sequence, monotonicity, layout, and base-digest checks.
- **POSIX local filesystem assumptions**: Atomic no-overwrite publish uses
  `os.link` and `dir_fd` (`O_NOFOLLOW`), targeting local POSIX filesystems
  (such as macOS APFS) and is not intended for FAT/exFAT or remote mounts.
