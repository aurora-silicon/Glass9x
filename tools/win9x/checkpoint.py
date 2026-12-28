# SPDX-License-Identifier: MIT
"""Safely reconstruct an offline AuroraCsm temporary disk from TempSave checkpoints."""
import argparse
from dataclasses import dataclass
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import resource
import stat
import struct
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SCHEMA = "glass9x.checkpoint.v1"

MIB = 1 << 20
VALID_DISK_MIB = (504, 1008)
SECTOR_SIZE = 512
PART_START_LBA = 63
PART_START_BYTES = PART_START_LBA * SECTOR_SIZE
FAT_SECTORS = 252
FAT_BYTES = FAT_SECTORS * SECTOR_SIZE
ZERO_MIB = b"\x00" * MIB
MAX_RECEIPT_BYTES = 1 << 20
MAX_XFER_NAME_LEN = 63

SHA256_RE = re.compile(r"^[0-9a-fA-F]{64}$")
MAP_RE = re.compile(r"^map-([0-9]+)\.bin$")
DISK_RE = re.compile(r"^disk-([0-9]+)-([0-9]+)\.raw$")
FRAME_RE = re.compile(r"^frame-([0-9]{6,})-([1-9][0-9]*)x([1-9][0-9]*)\.bgrx$")
URL_SCHEME_RE = re.compile(r"^[A-Za-z][A-Za-z0-9+.-]*://")
NORMALIZED_URI_RE = re.compile(
    r"^(?:https?|ftp|sftp|ssh|smb|cifs|nfs|afp|file|davs?|s3|gs):/",
    re.IGNORECASE,
)


class CheckpointError(ValueError):
    """Fail-closed validation or safety refusal."""


@dataclass(frozen=True)
class PinnedFile:
    name: str
    dev: int
    ino: int
    size: int
    sha256: str


@dataclass(frozen=True)
class VerifiedSequence:
    seq: int
    map_file: PinnedFile
    dirty_mibs: tuple[int, ...]
    blocks: dict[int, PinnedFile]


@dataclass(frozen=True)
class InboxScan:
    disk_mib: int
    entries: tuple[str, ...]
    sequences: dict[int, VerifiedSequence]
    verified_seqs: tuple[int, ...]
    selected_seq: int
    ignored_frame_captures: int
    ignored_trailing_sequence: int | None


def fail(message: str) -> None:
    raise CheckpointError(message)


def check(condition: bool, message: str) -> None:
    if not condition:
        fail(message)


def normalize_sha256(value: str, label: str) -> str:
    check(isinstance(value, str) and bool(SHA256_RE.fullmatch(value)), f"invalid {label} SHA-256")
    return value.lower()


def to_local_path(raw: str | Path, label: str) -> Path:
    text = raw if isinstance(raw, str) else os.fspath(raw)
    check(bool(text) and "\x00" not in text, f"invalid {label} path")
    check(
        not URL_SCHEME_RE.match(text) and not NORMALIZED_URI_RE.match(text),
        f"networked or URI path rejected for {label}",
    )
    path = Path(text)
    check(text != "/dev" and not text.startswith("/dev/"), f"device path rejected for {label}")
    dev_root = Path("/dev").resolve()
    try:
        probe = path.resolve() if os.path.lexists(path) else (path.parent.resolve() / path.name)
    except OSError:
        probe = None
    if probe is not None and (probe == dev_root or probe.is_relative_to(dev_root)):
        fail(f"device path rejected for {label}")
    return path


def reject_unsafe_path_syntax(path: str | Path, label: str) -> Path:
    return to_local_path(path, label)


def _check_regular_mode(mode: int, label: str) -> None:
    if stat.S_ISLNK(mode):
        fail(f"symlink rejected for {label}")
    if stat.S_ISBLK(mode) or stat.S_ISCHR(mode):
        fail(f"device node rejected for {label}")
    if stat.S_ISFIFO(mode) or stat.S_ISSOCK(mode):
        fail(f"special file rejected for {label}")
    if stat.S_ISDIR(mode):
        fail(f"directory rejected where regular file expected for {label}")
    check(stat.S_ISREG(mode), f"expected a regular offline file for {label}")


def open_regular_pinned(path: str | Path, label: str) -> tuple[int, os.stat_result]:
    path = reject_unsafe_path_syntax(path, label)
    try:
        lst = os.lstat(path)
    except OSError as exc:
        fail(f"cannot stat {label}: {exc.strerror or exc}")
    _check_regular_mode(lst.st_mode, label)
    flags = os.O_RDONLY | os.O_NOFOLLOW | getattr(os, "O_NONBLOCK", 0)
    try:
        fd = os.open(path, flags)
    except OSError as exc:
        fail(f"cannot open {label}: {exc.strerror or exc}")
    try:
        fst = os.fstat(fd)
        _check_regular_mode(fst.st_mode, label)
        check(
            (fst.st_dev, fst.st_ino) == (lst.st_dev, lst.st_ino),
            f"{label} changed while opening",
        )
    except Exception:
        os.close(fd)
        raise
    return fd, fst


def open_dir_pinned(path: str | Path, label: str) -> tuple[int, os.stat_result]:
    path = reject_unsafe_path_syntax(path, label)
    try:
        lst = os.lstat(path)
    except OSError as exc:
        fail(f"cannot stat {label}: {exc.strerror or exc}")
    if stat.S_ISLNK(lst.st_mode):
        fail(f"symlink rejected for {label}")
    check(stat.S_ISDIR(lst.st_mode), f"expected a directory for {label}")
    flags = os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW
    try:
        fd = os.open(path, flags)
    except OSError as exc:
        fail(f"cannot open {label}: {exc.strerror or exc}")
    try:
        fst = os.fstat(fd)
        check(stat.S_ISDIR(fst.st_mode), f"expected a directory for {label}")
        check(
            (fst.st_dev, fst.st_ino) == (lst.st_dev, lst.st_ino),
            f"{label} changed while opening",
        )
    except Exception:
        os.close(fd)
        raise
    return fd, fst


def open_inbox_file_pinned(dir_fd: int, name: str, label: str) -> tuple[int, os.stat_result]:
    try:
        lst = os.lstat(name, dir_fd=dir_fd)
    except OSError as exc:
        fail(f"cannot stat {label}: {exc.strerror or exc}")
    _check_regular_mode(lst.st_mode, label)
    flags = os.O_RDONLY | os.O_NOFOLLOW | getattr(os, "O_NONBLOCK", 0)
    try:
        fd = os.open(name, flags, dir_fd=dir_fd)
    except OSError as exc:
        fail(f"cannot open {label}: {exc.strerror or exc}")
    try:
        fst = os.fstat(fd)
        _check_regular_mode(fst.st_mode, label)
        check(
            (fst.st_dev, fst.st_ino) == (lst.st_dev, lst.st_ino),
            f"{label} changed while opening",
        )
    except Exception:
        os.close(fd)
        raise
    return fd, fst


def pread_exact(fd: int, length: int, offset: int, label: str) -> bytes:
    chunks = []
    remaining = length
    pos = offset
    while remaining > 0:
        data = os.pread(fd, remaining, pos)
        if not data:
            fail(f"{label}: truncated read ({length - remaining} < {length} bytes)")
        chunks.append(data)
        remaining -= len(data)
        pos += len(data)
    return chunks[0] if len(chunks) == 1 else b"".join(chunks)


def pwrite_all(fd: int, data: bytes, offset: int) -> None:
    view = memoryview(data)
    written = 0
    total = len(data)
    while written < total:
        n = os.pwrite(fd, view[written:], offset + written)
        if n <= 0:
            fail("short write to temporary output file")
        written += n


def read_exact_eof(fd: int, expected_size: int, label: str) -> bytes:
    chunks = []
    total = 0
    while total < expected_size:
        chunk = os.read(fd, min(MIB, expected_size - total))
        if not chunk:
            fail(f"{label}: truncated payload ({total} < {expected_size} bytes)")
        chunks.append(chunk)
        total += len(chunk)
    extra = os.read(fd, 1)
    if extra:
        fail(f"{label}: oversized payload (> {expected_size} bytes)")
    return chunks[0] if len(chunks) == 1 else b"".join(chunks)


def sha256_fd_exact(fd: int, expected_size: int, label: str) -> str:
    digest = sha256()
    offset = 0
    while offset < expected_size:
        want = min(MIB, expected_size - offset)
        chunk = pread_exact(fd, want, offset, label)
        digest.update(chunk)
        offset += len(chunk)
    if os.pread(fd, 1, expected_size):
        fail(f"{label}: file grew past expected {expected_size} bytes")
    return digest.hexdigest()


def fsync_dir(directory: Path) -> None:
    flags = os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW
    try:
        dfd = os.open(directory, flags)
    except OSError:
        return
    try:
        os.fsync(dfd)
    except OSError:
        pass
    finally:
        os.close(dfd)


def inspect_layout_fd(fd: int, *, require_clean_fat: bool, label: str) -> dict:
    size = os.fstat(fd).st_size
    check(
        size in (504 << 20, 1008 << 20),
        f"{label}: expected a 504 or 1008 MiB disk, got {size} bytes",
    )
    disk_mib = size >> 20
    sectors = (size - PART_START_BYTES) // SECTOR_SIZE
    heads = 16 if disk_mib == 504 else 32

    mbr = pread_exact(fd, SECTOR_SIZE, 0, f"{label} MBR")
    check(
        mbr[510:512] == b"\x55\xaa"
        and mbr[446] == 0x80
        and mbr[450] == 0x06
        and struct.unpack_from("<II", mbr, 454) == (PART_START_LBA, sectors)
        and not any(mbr[462:510]),
        f"{label}: expected one active FAT16 partition at LBA 63 for {disk_mib} MiB disk",
    )

    bpb = pread_exact(fd, SECTOR_SIZE, PART_START_BYTES, f"{label} BPB")
    expected_bpb = (512, heads, 1, 2, 512, 0, 248, FAT_SECTORS, 63, heads, 63, sectors)
    check(
        bpb[510:512] == b"\x55\xaa"
        and struct.unpack_from("<HBHBHHBHHHII", bpb, 11) == expected_bpb,
        f"{label}: unexpected FAT16 BPB geometry for {disk_mib} MiB disk",
    )

    fat1 = pread_exact(fd, FAT_BYTES, PART_START_BYTES + SECTOR_SIZE, f"{label} FAT1")
    fat2 = pread_exact(
        fd, FAT_BYTES, PART_START_BYTES + SECTOR_SIZE + FAT_BYTES, f"{label} FAT2"
    )
    fat_equal = fat1 == fat2
    fat_header_clean = fat1[:4] == b"\xf8\xff\xff\xff"
    fat_clean = fat_equal and fat_header_clean
    check(fat1[:2] == b"\xf8\xff", f"{label}: invalid FAT16 media descriptor")
    if require_clean_fat:
        check(
            fat_clean,
            f"{label}: dirty or inconsistent FAT16 tables; use an offline shutdown checkpoint",
        )
    return {
        "disk_mib": disk_mib,
        "disk_bytes": size,
        "fat_clean": fat_clean,
        "fat_equal": fat_equal,
        "fat_header_hex": fat1[:4].hex(),
    }


def load_receipt_pin(path: str | Path, label: str) -> tuple[str, int]:
    fd, st = open_regular_pinned(path, label)
    try:
        check(0 < st.st_size <= MAX_RECEIPT_BYTES, f"{label}: invalid receipt size")
        raw = read_exact_eof(fd, st.st_size, label)
    finally:
        os.close(fd)
    try:
        data = json.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        fail(f"{label}: malformed JSON receipt ({exc})")
    check(isinstance(data, dict), f"{label}: receipt must be a JSON object")
    digest = normalize_sha256(data.get("disk_sha256"), f"{label} disk_sha256")
    disk_mib = data.get("disk_mib")
    check(
        type(disk_mib) is int and disk_mib in VALID_DISK_MIB,
        f"{label}: receipt disk_mib must be 504 or 1008",
    )
    return digest, disk_mib


def resolve_pin(
    *,
    sha_flag: str | None,
    receipt_flag: str | Path | None,
    disk_mib_flag: int | None,
    label: str,
) -> tuple[str, int | None, str]:
    check(
        sha_flag is not None or receipt_flag is not None,
        f"must pin {label} via SHA-256 or receipt",
    )
    pinned_sha: str | None = None
    pinned_mib: int | None = disk_mib_flag
    sources = []

    if sha_flag is not None:
        pinned_sha = normalize_sha256(sha_flag, label)
        sources.append("flag")

    if receipt_flag is not None:
        rec_sha, rec_mib = load_receipt_pin(receipt_flag, f"{label} receipt")
        if pinned_sha is not None:
            check(pinned_sha == rec_sha, f"{label} SHA-256 flag disagrees with receipt")
        else:
            pinned_sha = rec_sha
        if pinned_mib is not None:
            check(pinned_mib == rec_mib, f"--disk-mib disagrees with {label} receipt")
        else:
            pinned_mib = rec_mib
        sources.append("receipt")

    assert pinned_sha is not None
    return pinned_sha, pinned_mib, "+".join(sources)


def validate_output_target(
    path: str | Path,
    label: str,
    *,
    forbid_dirs: tuple[Path, ...],
) -> tuple[Path, Path]:
    path = reject_unsafe_path_syntax(path, label)
    check(path.name not in ("", ".", ".."), f"invalid {label} filename")
    check(not os.path.lexists(path), f"{label} already exists; refusing to overwrite")

    parent = path.parent
    try:
        pst = os.lstat(parent)
    except OSError as exc:
        fail(f"{label} parent directory unavailable: {exc.strerror or exc}")
    if stat.S_ISLNK(pst.st_mode):
        fail(f"symlink rejected for {label} parent directory")
    check(stat.S_ISDIR(pst.st_mode), f"{label} parent must be a directory")

    resolved_parent = parent.resolve()
    resolved_target = resolved_parent / path.name
    repo_root = ROOT.resolve()
    check(
        not resolved_target.is_relative_to(repo_root),
        f"choose a private {label} path outside the Git repository",
    )
    for forbidden in forbid_dirs:
        fdir = forbidden.resolve()
        check(
            not resolved_target.is_relative_to(fdir),
            f"{label} path must be outside the checkpoint inbox",
        )
    return path, resolved_target


def scan_inbox(
    inbox_fd: int,
    disk_mib: int,
    *,
    requested_seq: int | None = None,
    allow_trailing_incomplete: bool = False,
) -> InboxScan:
    check(disk_mib in VALID_DISK_MIB, "disk_mib must be 504 or 1008")
    if allow_trailing_incomplete:
        check(
            requested_seq is not None,
            "--allow-trailing-incomplete requires explicit --seq",
        )
    if requested_seq is not None:
        check(requested_seq >= 1, "--seq must be >= 1")

    entries = tuple(sorted(os.listdir(inbox_fd)))
    maps: dict[int, tuple[str, os.stat_result]] = {}
    blocks: dict[int, dict[int, tuple[str, os.stat_result]]] = {}
    ignored_frames = 0

    for name in entries:
        check(
            len(name.encode("utf-8", errors="surrogateescape")) <= MAX_XFER_NAME_LEN,
            f"unexpected oversized inbox filename: {name!r}",
        )
        try:
            lst = os.lstat(name, dir_fd=inbox_fd)
        except OSError as exc:
            fail(f"cannot stat inbox entry {name}: {exc.strerror or exc}")
        _check_regular_mode(lst.st_mode, f"inbox entry {name}")

        m_map = MAP_RE.fullmatch(name)
        if m_map is not None:
            seq = int(m_map.group(1))
            check(seq >= 1 and name == f"map-{seq:04d}.bin", f"non-canonical map filename: {name}")
            maps[seq] = (name, lst)
            continue

        m_disk = DISK_RE.fullmatch(name)
        if m_disk is not None:
            seq = int(m_disk.group(1))
            idx = int(m_disk.group(2))
            check(seq >= 1, f"invalid sequence 0 in block filename: {name}")
            check(
                0 <= idx < disk_mib,
                f"disk block index {idx} out of range for {disk_mib} MiB disk: {name}",
            )
            check(
                name == f"disk-{seq:04d}-{idx:03d}.raw",
                f"non-canonical disk block filename: {name}",
            )
            blocks.setdefault(seq, {})[idx] = (name, lst)
            continue

        m_frame = FRAME_RE.fullmatch(name)
        if m_frame is not None:
            fseq = int(m_frame.group(1))
            w = int(m_frame.group(2))
            h = int(m_frame.group(3))
            check(
                fseq >= 1 and name == f"frame-{fseq:06d}-{w}x{h}.bgrx",
                f"non-canonical frame capture filename: {name}",
            )
            ignored_frames += 1
            continue

        fail(f"unexpected file in inbox: {name}")

    all_seqs = sorted(set(maps) | set(blocks))
    check(bool(all_seqs), "no TempSave checkpoint files found in inbox")

    ignored_trailing: int | None = None
    verified_candidates = all_seqs

    if allow_trailing_incomplete:
        max_seq = all_seqs[-1]
        trailing_uncommitted = (
            max_seq not in maps or maps[max_seq][1].st_size < disk_mib
        )
        if trailing_uncommitted:
            check(
                len(all_seqs) >= 2,
                f"incomplete checkpoint sequence {max_seq} with no earlier complete sequence",
            )
            ignored_trailing = max_seq
            verified_candidates = all_seqs[:-1]

    expected_seqs = list(range(1, len(verified_candidates) + 1))
    if verified_candidates != expected_seqs:
        if verified_candidates[0] != 1:
            fail(
                f"sequence gap: checkpoints must start at sequence 1, found {verified_candidates[0]}"
            )
        missing_seq = next(
            s for s in range(1, verified_candidates[-1] + 1) if s not in verified_candidates
        )
        fail(f"sequence gap: missing checkpoint sequence {missing_seq}")

    if ignored_trailing is not None:
        check(
            ignored_trailing == verified_candidates[-1] + 1,
            f"sequence gap before trailing incomplete sequence {ignored_trailing}",
        )

    verified: dict[int, VerifiedSequence] = {}
    prev_dirty: set[int] | None = None

    for seq in verified_candidates:
        if seq not in maps:
            fail(f"incomplete checkpoint sequence {seq}: missing map-{seq:04d}.bin")
        map_name, _ = maps[seq]
        mfd, mst = open_inbox_file_pinned(inbox_fd, map_name, map_name)
        try:
            if mst.st_size < disk_mib:
                fail(
                    f"truncated dirty map {map_name}: {mst.st_size} < {disk_mib} bytes"
                )
            if mst.st_size > disk_mib:
                fail(
                    f"oversized dirty map {map_name}: {mst.st_size} > {disk_mib} bytes"
                )
            raw_map = read_exact_eof(mfd, disk_mib, map_name)
        finally:
            os.close(mfd)

        for idx, val in enumerate(raw_map):
            if val not in (0, 1):
                fail(
                    f"{map_name}: invalid dirty flag 0x{val:02x} at MiB {idx}; expected 0x00 or 0x01"
                )

        dirty_mibs = tuple(idx for idx, val in enumerate(raw_map) if val == 1)
        dirty_set = set(dirty_mibs)

        if prev_dirty is not None and not prev_dirty.issubset(dirty_set):
            dropped = min(prev_dirty - dirty_set)
            fail(
                f"non-monotonic dirty map at sequence {seq}: MiB {dropped} was dirty in sequence {seq - 1} but clear in sequence {seq}"
            )
        prev_dirty = dirty_set

        seq_blocks_raw = blocks.get(seq, {})
        present_set = set(seq_blocks_raw)
        missing_blocks = dirty_set - present_set
        if missing_blocks:
            first = min(missing_blocks)
            fail(
                f"incomplete checkpoint sequence {seq}: missing disk-{seq:04d}-{first:03d}.raw"
            )
        extra_blocks = present_set - dirty_set
        if extra_blocks:
            first = min(extra_blocks)
            fail(
                f"unexpected unmapped block disk-{seq:04d}-{first:03d}.raw not marked dirty in {map_name}"
            )

        pinned_blocks: dict[int, PinnedFile] = {}
        for idx in dirty_mibs:
            bname, _ = seq_blocks_raw[idx]
            bfd, bst = open_inbox_file_pinned(inbox_fd, bname, bname)
            try:
                if bst.st_size < MIB:
                    fail(f"truncated block {bname}: {bst.st_size} < {MIB} bytes")
                if bst.st_size > MIB:
                    fail(f"oversized block {bname}: {bst.st_size} > {MIB} bytes")
                bdata = read_exact_eof(bfd, MIB, bname)
            finally:
                os.close(bfd)
            pinned_blocks[idx] = PinnedFile(
                name=bname,
                dev=bst.st_dev,
                ino=bst.st_ino,
                size=bst.st_size,
                sha256=sha256(bdata).hexdigest(),
            )

        verified[seq] = VerifiedSequence(
            seq=seq,
            map_file=PinnedFile(
                name=map_name,
                dev=mst.st_dev,
                ino=mst.st_ino,
                size=mst.st_size,
                sha256=sha256(raw_map).hexdigest(),
            ),
            dirty_mibs=dirty_mibs,
            blocks=pinned_blocks,
        )

    if requested_seq is None:
        selected_seq = verified_candidates[-1]
    else:
        check(
            requested_seq in verified,
            f"requested sequence {requested_seq} not in complete sequences 1..{verified_candidates[-1]}",
        )
        selected_seq = requested_seq

    return InboxScan(
        disk_mib=disk_mib,
        entries=entries,
        sequences=verified,
        verified_seqs=tuple(verified_candidates),
        selected_seq=selected_seq,
        ignored_frame_captures=ignored_frames,
        ignored_trailing_sequence=ignored_trailing,
    )


def reverify_inbox_unchanged(inbox_path: Path, inbox_fd: int, inbox_st: os.stat_result, scan: InboxScan) -> None:
    check_fd, check_st = open_dir_pinned(inbox_path, "inbox (recheck)")
    try:
        check(
            (check_st.st_dev, check_st.st_ino) == (inbox_st.st_dev, inbox_st.st_ino),
            "inbox directory replaced during reconstruction",
        )
        check(
            tuple(sorted(os.listdir(inbox_fd))) == scan.entries,
            "inbox contents changed during reconstruction",
        )
    finally:
        os.close(check_fd)

    for seq in scan.verified_seqs:
        vseq = scan.sequences[seq]
        mf = vseq.map_file
        mfd, mst = open_inbox_file_pinned(inbox_fd, mf.name, f"{mf.name} (recheck)")
        try:
            check(
                (mst.st_dev, mst.st_ino, mst.st_size) == (mf.dev, mf.ino, mf.size),
                f"{mf.name} changed during reconstruction",
            )
            raw = read_exact_eof(mfd, mf.size, f"{mf.name} (recheck)")
            check(
                sha256(raw).hexdigest() == mf.sha256,
                f"{mf.name} digest changed during reconstruction",
            )
        finally:
            os.close(mfd)

    selected = scan.sequences[scan.selected_seq]
    for idx in selected.dirty_mibs:
        bf = selected.blocks[idx]
        bfd, bst = open_inbox_file_pinned(inbox_fd, bf.name, f"{bf.name} (recheck)")
        try:
            check(
                (bst.st_dev, bst.st_ino, bst.st_size) == (bf.dev, bf.ino, bf.size),
                f"{bf.name} changed during reconstruction",
            )
            digest = sha256_fd_exact(bfd, bf.size, f"{bf.name} (recheck)")
            check(digest == bf.sha256, f"{bf.name} digest changed during reconstruction")
        finally:
            os.close(bfd)


def cmd_inspect(args: argparse.Namespace) -> dict:
    disk_mib = args.disk_mib
    if args.base_receipt is not None:
        _, rec_mib = load_receipt_pin(args.base_receipt, "base receipt")
        if disk_mib is not None:
            check(disk_mib == rec_mib, "--disk-mib disagrees with base receipt")
        disk_mib = rec_mib
    check(disk_mib in VALID_DISK_MIB, "specify --disk-mib (504 or 1008) or --base-receipt")

    inbox_path = to_local_path(args.inbox, "inbox")
    inbox_fd, inbox_st = open_dir_pinned(inbox_path, "inbox")
    try:
        scan = scan_inbox(
            inbox_fd,
            disk_mib,
            requested_seq=args.seq,
            allow_trailing_incomplete=args.allow_trailing_incomplete,
        )
        reverify_inbox_unchanged(inbox_path, inbox_fd, inbox_st, scan)
    finally:
        os.close(inbox_fd)

    selected = scan.sequences[scan.selected_seq]
    return {
        "schema": SCHEMA,
        "mode": "inspect",
        "disk_mib": disk_mib,
        "disk_bytes": disk_mib * MIB,
        "sequences_verified": list(scan.verified_seqs),
        "selected_seq": scan.selected_seq,
        "ignored_frame_captures": scan.ignored_frame_captures,
        "ignored_trailing_sequence": scan.ignored_trailing_sequence,
        "dirty_mib_count": len(selected.dirty_mibs),
        "dirty_mibs": list(selected.dirty_mibs),
        "map_sha256": selected.map_file.sha256,
        "sequence_maps_sha256": {
            f"{s:04d}": scan.sequences[s].map_file.sha256 for s in scan.verified_seqs
        },
        "blocks_sha256": {
            f"{idx:03d}": selected.blocks[idx].sha256 for idx in selected.dirty_mibs
        },
    }


def cmd_reconstruct(args: argparse.Namespace) -> dict:
    expected_base_sha, pinned_mib, pin_source = resolve_pin(
        sha_flag=args.base_sha256,
        receipt_flag=args.base_receipt,
        disk_mib_flag=args.disk_mib,
        label="base disk",
    )

    base_path = to_local_path(args.base, "base disk")
    inbox_path = to_local_path(args.inbox, "inbox")
    inbox_fd, inbox_st = open_dir_pinned(inbox_path, "inbox")
    try:
        output_path, resolved_out = validate_output_target(
            args.output, "output disk", forbid_dirs=(inbox_path,)
        )
        receipt_path: Path | None = None
        resolved_receipt: Path | None = None
        if args.receipt is not None:
            receipt_path, resolved_receipt = validate_output_target(
                args.receipt, "output receipt", forbid_dirs=(inbox_path,)
            )
            check(
                (resolved_out.parent, resolved_out.name.casefold())
                != (resolved_receipt.parent, resolved_receipt.name.casefold()),
                "output disk and output receipt paths must be distinct",
            )

        base_fd, base_st = open_regular_pinned(base_path, "base disk")
        try:
            base_layout = inspect_layout_fd(
                base_fd, require_clean_fat=True, label="base disk"
            )
            disk_mib = base_layout["disk_mib"]
            disk_bytes = base_layout["disk_bytes"]
            if pinned_mib is not None:
                check(
                    disk_mib == pinned_mib,
                    f"base disk is {disk_mib} MiB, expected {pinned_mib} MiB from pin",
                )

            scan = scan_inbox(
                inbox_fd,
                disk_mib,
                requested_seq=args.seq,
                allow_trailing_incomplete=args.allow_trailing_incomplete,
            )
            selected = scan.sequences[scan.selected_seq]

            with tempfile.TemporaryDirectory(
                prefix=".checkpoint-", dir=output_path.parent
            ) as tmp_dir:
                tmp_disk = Path(tmp_dir) / "reconstructed.hdd"
                tmp_fd = os.open(
                    tmp_disk,
                    os.O_RDWR | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW,
                    0o600,
                )
                try:
                    base_hasher = sha256()
                    expected_out_hasher = sha256()

                    for idx in range(disk_mib):
                        base_chunk = pread_exact(base_fd, MIB, idx * MIB, "base disk")
                        base_hasher.update(base_chunk)
                        if idx in selected.blocks:
                            bf = selected.blocks[idx]
                            bfd, bst = open_inbox_file_pinned(inbox_fd, bf.name, bf.name)
                            try:
                                check(
                                    (bst.st_dev, bst.st_ino, bst.st_size)
                                    == (bf.dev, bf.ino, bf.size),
                                    f"{bf.name} changed before read",
                                )
                                dirty_chunk = read_exact_eof(bfd, MIB, bf.name)
                            finally:
                                os.close(bfd)
                            check(
                                sha256(dirty_chunk).hexdigest() == bf.sha256,
                                f"{bf.name} content changed during reconstruction",
                            )
                            out_chunk = dirty_chunk
                        else:
                            out_chunk = base_chunk

                        expected_out_hasher.update(out_chunk)
                        if out_chunk != ZERO_MIB:
                            pwrite_all(tmp_fd, out_chunk, idx * MIB)

                    check(
                        os.fstat(base_fd).st_size == disk_bytes,
                        "base disk size changed during reconstruction",
                    )
                    actual_base_sha = base_hasher.hexdigest()
                    check(
                        actual_base_sha == expected_base_sha,
                        f"base disk SHA-256 mismatch: expected {expected_base_sha}, got {actual_base_sha}",
                    )

                    os.ftruncate(tmp_fd, disk_bytes)
                    os.fsync(tmp_fd)

                    out_layout = inspect_layout_fd(
                        tmp_fd,
                        require_clean_fat=not args.allow_dirty_fat,
                        label="reconstructed disk",
                    )
                    expected_out_sha = expected_out_hasher.hexdigest()
                    readback_sha = sha256_fd_exact(
                        tmp_fd, disk_bytes, "reconstructed disk readback"
                    )
                    check(
                        readback_sha == expected_out_sha,
                        "reconstructed disk readback SHA-256 mismatch",
                    )
                    tmp_st = os.fstat(tmp_fd)
                finally:
                    os.close(tmp_fd)

                # Re-verify base disk and inbox did not mutate during reconstruction.
                recheck_base_fd, recheck_base_st = open_regular_pinned(
                    base_path, "base disk (recheck)"
                )
                try:
                    check(
                        (recheck_base_st.st_dev, recheck_base_st.st_ino, recheck_base_st.st_size)
                        == (base_st.st_dev, base_st.st_ino, base_st.st_size),
                        "base disk replaced or resized during reconstruction",
                    )
                    recheck_base_sha = sha256_fd_exact(
                        recheck_base_fd, disk_bytes, "base disk (recheck)"
                    )
                    check(
                        recheck_base_sha == actual_base_sha,
                        "base disk content changed during reconstruction",
                    )
                finally:
                    os.close(recheck_base_fd)

                reverify_inbox_unchanged(inbox_path, inbox_fd, inbox_st, scan)

                report = {
                    "schema": SCHEMA,
                    "mode": "reconstruct",
                    "disk_mib": disk_mib,
                    "disk_bytes": disk_bytes,
                    "base_sha256": actual_base_sha,
                    "base_pin_source": pin_source,
                    "disk_sha256": readback_sha,
                    "sequences_verified": list(scan.verified_seqs),
                    "selected_seq": scan.selected_seq,
                    "ignored_frame_captures": scan.ignored_frame_captures,
                    "ignored_trailing_sequence": scan.ignored_trailing_sequence,
                    "dirty_mib_count": len(selected.dirty_mibs),
                    "dirty_mibs": list(selected.dirty_mibs),
                    "map_sha256": selected.map_file.sha256,
                    "sequence_maps_sha256": {
                        f"{s:04d}": scan.sequences[s].map_file.sha256
                        for s in scan.verified_seqs
                    },
                    "blocks_sha256": {
                        f"{idx:03d}": selected.blocks[idx].sha256
                        for idx in selected.dirty_mibs
                    },
                    "base_fat_clean": base_layout["fat_clean"],
                    "output_fat_clean": out_layout["fat_clean"],
                    "output_fat_equal": out_layout["fat_equal"],
                    "output_fat_header_hex": out_layout["fat_header_hex"],
                    "output_mode": "0400",
                }

                os.chmod(tmp_disk, 0o400)

                if receipt_path is None:
                    try:
                        os.link(tmp_disk, output_path)
                    except FileExistsError:
                        fail("output disk already exists; refusing to overwrite")
                    except OSError as exc:
                        fail(f"cannot publish output disk: {exc.strerror or exc}")
                    fsync_dir(output_path.parent)
                else:
                    receipt_bytes = (
                        json.dumps(report, indent=2, sort_keys=True) + "\n"
                    ).encode("utf-8")
                    with tempfile.TemporaryDirectory(
                        prefix=".checkpoint-rcpt-", dir=receipt_path.parent
                    ) as rtmp_dir:
                        tmp_receipt = Path(rtmp_dir) / "receipt.json"
                        rfd = os.open(
                            tmp_receipt,
                            os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW,
                            0o600,
                        )
                        try:
                            pwrite_all(rfd, receipt_bytes, 0)
                            os.fsync(rfd)
                        finally:
                            os.close(rfd)
                        os.chmod(tmp_receipt, 0o400)

                        try:
                            os.link(tmp_disk, output_path)
                        except FileExistsError:
                            fail("output disk already exists; refusing to overwrite")
                        except OSError as exc:
                            fail(f"cannot publish output disk: {exc.strerror or exc}")

                        try:
                            os.link(tmp_receipt, receipt_path)
                        except OSError as exc:
                            # Roll back our freshly linked output only if it is still our exact inode.
                            try:
                                ost = os.lstat(output_path)
                                if (ost.st_dev, ost.st_ino) == (tmp_st.st_dev, tmp_st.st_ino):
                                    os.unlink(output_path)
                            except OSError:
                                pass
                            if isinstance(exc, FileExistsError):
                                fail("output receipt already exists; refusing to overwrite")
                            fail(f"cannot publish output receipt: {exc.strerror or exc}")

                        fsync_dir(output_path.parent)
                        fsync_dir(receipt_path.parent)

                return report
        finally:
            os.close(base_fd)
    finally:
        os.close(inbox_fd)


def cmd_verify(args: argparse.Namespace) -> dict:
    expected_sha, pinned_mib, pin_source = resolve_pin(
        sha_flag=args.expected_sha256,
        receipt_flag=args.receipt,
        disk_mib_flag=args.disk_mib,
        label="checkpoint image",
    )

    fd, st = open_regular_pinned(args.image, "checkpoint image")
    try:
        info = inspect_layout_fd(
            fd,
            require_clean_fat=not args.allow_dirty_fat,
            label="checkpoint image",
        )
        if pinned_mib is not None:
            check(
                info["disk_mib"] == pinned_mib,
                f"checkpoint image is {info['disk_mib']} MiB, expected {pinned_mib} MiB from pin",
            )
        actual_sha = sha256_fd_exact(fd, info["disk_bytes"], "checkpoint image")
        check(
            actual_sha == expected_sha,
            f"checkpoint image SHA-256 mismatch: expected {expected_sha}, got {actual_sha}",
        )
    finally:
        os.close(fd)

    recheck_fd, recheck_st = open_regular_pinned(args.image, "checkpoint image (recheck)")
    try:
        check(
            (recheck_st.st_dev, recheck_st.st_ino, recheck_st.st_size)
            == (st.st_dev, st.st_ino, st.st_size),
            "checkpoint image changed during verification",
        )
    finally:
        os.close(recheck_fd)

    return {
        "schema": SCHEMA,
        "mode": "verify",
        "disk_mib": info["disk_mib"],
        "disk_bytes": info["disk_bytes"],
        "disk_sha256": actual_sha,
        "pin_source": pin_source,
        "fat_clean": info["fat_clean"],
        "fat_equal": info["fat_equal"],
        "fat_header_hex": info["fat_header_hex"],
        "read_only": not bool(st.st_mode & 0o222),
    }


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    p_inspect = sub.add_parser(
        "inspect",
        help="validate a TempSave inbox without writing any disk image",
    )
    p_inspect.add_argument("inbox", help="private per-run TempSave inbox directory")
    p_inspect.add_argument(
        "--disk-mib",
        type=int,
        choices=VALID_DISK_MIB,
        help="expected virtual disk size in MiB (504 or 1008)",
    )
    p_inspect.add_argument(
        "--base-receipt",
        help="prior stage.py or checkpoint.py JSON receipt providing disk_mib",
    )
    p_inspect.add_argument(
        "--seq",
        type=int,
        help="select a specific complete checkpoint sequence (default: latest)",
    )
    p_inspect.add_argument(
        "--allow-trailing-incomplete",
        action="store_true",
        help="explicitly ignore a single uncommitted trailing sequence (requires --seq)",
    )

    p_rec = sub.add_parser(
        "reconstruct",
        help="reconstruct an offline read-only disk from a pinned base and complete TempSave inbox",
    )
    p_rec.add_argument("base", help="verified offline 504 or 1008 MiB base disk")
    p_rec.add_argument("inbox", help="private per-run TempSave inbox directory")
    p_rec.add_argument("output", help="new private output disk path outside Git")
    p_rec.add_argument(
        "--base-sha256",
        help="expected 64-hex SHA-256 digest of the offline base disk",
    )
    p_rec.add_argument(
        "--base-receipt",
        help="prior stage.py or checkpoint.py JSON receipt pinning base disk_sha256 and disk_mib",
    )
    p_rec.add_argument(
        "--disk-mib",
        type=int,
        choices=VALID_DISK_MIB,
        help="optional explicit disk size guard (504 or 1008)",
    )
    p_rec.add_argument(
        "--seq",
        type=int,
        help="reconstruct a specific complete checkpoint sequence (default: latest)",
    )
    p_rec.add_argument(
        "--allow-trailing-incomplete",
        action="store_true",
        help="explicitly recover a committed sequence when the next transfer aborted (requires --seq)",
    )
    p_rec.add_argument(
        "--allow-dirty-fat",
        action="store_true",
        help="allow a dirty or unequal FAT16 on the reconstructed image (live-hotkey inspection only)",
    )
    p_rec.add_argument(
        "--receipt",
        help="write sanitized JSON receipt atomically (0400, no overwrite) to this private path",
    )

    p_ver = sub.add_parser(
        "verify",
        help="verify an offline checkpoint disk against its pinned SHA-256 or receipt",
    )
    p_ver.add_argument("image", help="offline 504 or 1008 MiB checkpoint disk")
    p_ver.add_argument(
        "--expected-sha256",
        help="expected 64-hex SHA-256 digest of the checkpoint disk",
    )
    p_ver.add_argument(
        "--receipt",
        help="checkpoint.py or stage.py JSON receipt pinning disk_sha256 and disk_mib",
    )
    p_ver.add_argument(
        "--disk-mib",
        type=int,
        choices=VALID_DISK_MIB,
        help="optional explicit disk size guard (504 or 1008)",
    )
    p_ver.add_argument(
        "--allow-dirty-fat",
        action="store_true",
        help="permit a dirty or unequal FAT16 when verifying a live-hotkey snapshot",
    )

    return parser


def main(argv: list[str] | None = None) -> int:
    os.umask(0o077)
    try:
        resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    except (OSError, ValueError):
        pass

    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        if args.command == "inspect":
            result = cmd_inspect(args)
        elif args.command == "reconstruct":
            result = cmd_reconstruct(args)
        elif args.command == "verify":
            result = cmd_verify(args)
        else:
            parser.error(f"unknown command: {args.command}")
    except CheckpointError as exc:
        print(f"checkpoint: error: {exc}", file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2, sort_keys=True))
    return 0


if __name__ == "__main__":
    sys.exit(main())
