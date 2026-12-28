"""Fail-closed persistent scratch disk and DMA verification helpers for Glass9x lab."""
import argparse
import array
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from stage import FILES, ROOT, START, check, fingerprint, layout, version

GUEST_MARKER_PATH = r"C:\G9X\PERSIST.MRK"
MARKER_FAT_PATH = "G9X/PERSIST.MRK"
REPLAY_FAT_PATH = "G9X/REPLAY.BIN"
PERSIST_FAT_PATH = "G9X/PERSIST.BIN"
BOOT1_STATE_FAT_PATH = "G9X/PERSIST.B1"
BOOT2_STATE_FAT_PATH = "G9X/PERSIST.B2"

REPLAY_SIZE = 8 * 1024 * 1024
REPLAY_SHA256 = "b4ff4cd7d62d445270298d28f099e03c076982a8c10d4b185d20414053463a09"

PERSIST_BLOCKS = 1024
PERSIST_BLOCK_DWORDS = 8192
PERSIST_SIZE = PERSIST_BLOCKS * PERSIST_BLOCK_DWORDS * 4
PERSIST_STEP = 0x9E3779B1
PERSIST_SEED = 0x50535431
PERSIST_MASK_MUL = 0x27D4EB2D
PERSIST_MASK_XOR = 0xA55A5AA5
PERSIST_SHA256 = "e412e1e2abba38e72ddfcefe3151e707d28429c934b12777a79873a088ab0070"

PERSIST_MARKER_BYTES = b"GLASS9X-DISPOSABLE-PERSIST-V1\r\nSIZE_MIB=32\r\n"
PERSIST_BOOT1_DONE_BYTES = b"GLASS9X-DISPOSABLE-PERSIST-V1\r\nPHASE=BOOT1_DONE\r\n"
PERSIST_BOOT2_DONE_BYTES = b"GLASS9X-DISPOSABLE-PERSIST-V1\r\nPHASE=BOOT2_DONE\r\n"

BOOT1_REPORTS = ("VIDEO", "STORAGE", "INPUT", "APMWIN")
BOOT2_REPORTS = ("VIDEO2", "STORAGE2", "INPUT2", "APMWIN")
RESERVED_G9X_FILES = (
    "REPLAY.BIN",
    "PERSIST.MRK",
    "PERSIST.BIN",
    "PERSIST.B1",
    "PERSIST.B2",
)
BOOT2_RESERVED_G9X_FILES = ("VIDEO2.TXT", "STORAGE2.TXT", "INPUT2.TXT")


def compute_persist_sha256():
    """Compute the deterministic 32 MiB PERSIST.BIN SHA-256 directly."""
    digest = sha256()
    for blk in range(PERSIST_BLOCKS):
        v = ((blk * PERSIST_BLOCK_DWORDS) * PERSIST_STEP + PERSIST_SEED) & 0xFFFFFFFF
        mask = ((blk * PERSIST_MASK_MUL) ^ PERSIST_MASK_XOR) & 0xFFFFFFFF
        words = array.array("I", [0] * PERSIST_BLOCK_DWORDS)
        for i in range(PERSIST_BLOCK_DWORDS):
            words[i] = v ^ mask
            v = (v + PERSIST_STEP) & 0xFFFFFFFF
        if sys.byteorder != "little":
            words.byteswap()
        digest.update(words.tobytes())
    return digest.hexdigest()


def is_clean_fat16_1008(disk):
    """Return True iff disk has a clean matching 1008 MiB FAT16 layout."""
    try:
        with disk.open("rb") as f:
            return layout(f) == 1008
    except ValueError:
        return False


def mtools_read(spec, name, after=False):
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1") if after else None
    return subprocess.check_output(["mtype", "-i", spec, "::" + name], env=env)


def mtools_try_read(spec, name, after=False):
    try:
        return mtools_read(spec, name, after=after)
    except subprocess.CalledProcessError:
        return None


def mtools_list_upper(spec, directory, after=False):
    env = dict(os.environ, MTOOLS_SKIP_CHECK="1") if after else None
    raw = subprocess.check_output(["mdir", "-a", "-b", "-i", spec, "::" + directory], env=env)
    return {p.rstrip(b"/").rsplit(b"/", 1)[-1].upper() for p in raw.splitlines()}


def mtools_try_list_upper(spec, directory, after=False):
    try:
        return mtools_list_upper(spec, directory, after=after)
    except subprocess.CalledProcessError:
        return None


def parse_report_result(data):
    if data is None:
        return "MISSING"
    match = re.search(rb"(?im)^result[=:] *([a-z_]+)\r?$", data)
    return match[1].decode() if match else "MISSING"


def storage_report_checks(data, expect_dma):
    """Verify required G9XSTOR.TXT fields and mutually exclusive DMA value."""
    check(expect_dma in (0, 1), "expect_dma must be 0 or 1")
    raw_lines = data.splitlines() if data is not None else []
    lines = set(raw_lines)
    other_dma = 1 - expect_dma
    expected_dma_field = f"PNP_ESDI_DMA_ENABLED={expect_dma}".encode()
    unexpected_dma_field = f"PNP_ESDI_DMA_ENABLED={other_dma}".encode()
    dma_lines = [line for line in raw_lines if line.startswith(b"PNP_ESDI_DMA_ENABLED=")]

    checks = {}
    for field in (
        b"IOS_NOIDE_FLAG=CLEAR",
        b"PNP_IDE_CHANNELS_STARTED=2",
        b"PNP_IDE_PORTDRV=ESDI_506",
        b"PNP_ESDI_STARTED=1",
        expected_dma_field,
        b"REASON=STORAGE_OK",
    ):
        checks[field.decode()] = field in lines
    checks["dma_field_exclusive"] = (
        len(dma_lines) == 1
        and expected_dma_field in lines
        and unexpected_dma_field not in lines
    )
    return checks


def dma_serial_ok(serial_lines, expect_dma):
    """Return True iff serial contains positive, mutually exclusive DMA markers."""
    check(expect_dma in (0, 1), "expect_dma must be 0 or 1")
    line_set = set(serial_lines)
    if expect_dma == 0:
        required = (
            b"[DISKTEST] DMA no",
            b"[DISKTEST] DMA=0 yes",
            b"[DISKTEST] DMA=1 no",
        )
        forbidden = (
            b"[DISKTEST] DMA yes",
            b"[DISKTEST] DMA=0 no",
            b"[DISKTEST] DMA=1 yes",
            b"[DISKTEST] DMA state missing",
            b"[DISKTEST] DMA state unexpected",
        )
    else:
        required = (
            b"[DISKTEST] DMA yes",
            b"[DISKTEST] DMA=1 yes",
            b"[DISKTEST] DMA=0 no",
        )
        forbidden = (
            b"[DISKTEST] DMA no",
            b"[DISKTEST] DMA=1 no",
            b"[DISKTEST] DMA=0 yes",
            b"[DISKTEST] DMA state missing",
            b"[DISKTEST] DMA state unexpected",
        )
    return all(m in line_set for m in required) and all(m not in line_set for m in forbidden)


def check_serial_markers(serial_lines, phase, expect_dma=0):
    """Validate fixed sanitized serial markers for single, boot1 or boot2."""
    check(phase in ("single", "boot1", "boot2"), "phase must be single, boot1, or boot2")
    check(expect_dma in (0, 1), "expect_dma must be 0 or 1")
    line_set = set(serial_lines)
    results = {}

    common_required = (
        b"[VERIFY] explorer",
        b"[G9START] SMC ready",
        b"[G9START] scroll ready",
        b"[G9START] picker ready",
        b"[DISKTEST] display yes",
        b"[DISKTEST] input yes",
        b"[DISKTEST] two channels yes",
        b"[DISKTEST] one ESDI yes",
        b"[DISKTEST] NoIDE clear yes",
        b"[DISKTEST] portdrv ESDI_506 yes",
        b"[DISKTEST] fallback no",
        b"[DISKTEST] storage yes",
        b"[DISKTEST] battery yes",
        b"[DISKTEST] done",
    )
    for marker in common_required:
        results[marker.decode()] = marker in line_set

    results["labels"] = (
        b"[G9NAME] complete" in line_set
        and b"[G9START] label update incomplete" not in line_set
    )
    results["probes_started"] = b"[VERIFY] launch failed" not in line_set
    results["no_missing_reports"] = b"[DISKTEST] missing report" not in line_set
    results["dma_serial"] = dma_serial_ok(serial_lines, expect_dma)

    if phase == "single":
        required = (
            b"[VERIFY] 8 MiB write and read pass",
            b"[DISKTEST] persist off",
        )
        forbidden = (
            b"[VERIFY] I/O failure",
            b"[VERIFY] 32 MiB write and read pass",
            b"[VERIFY] 32 MiB I/O failure",
            b"[DISKTEST] persist conflict",
            b"[DISKTEST] persist marker invalid",
            b"[DISKTEST] persist boot1 pass",
            b"[DISKTEST] persist boot2 pass",
        )
    elif phase == "boot1":
        required = (
            b"[VERIFY] 8 MiB write and read pass",
            b"[DISKTEST] persist phase boot1",
            b"[VERIFY] 32 MiB write and read pass",
            b"[DISKTEST] persist boot1 pass",
        )
        forbidden = (
            b"[VERIFY] I/O failure",
            b"[VERIFY] 32 MiB I/O failure",
            b"[DISKTEST] persist boot1 fail",
            b"[DISKTEST] persist space fail",
            b"[DISKTEST] persist skipped replay fail",
            b"[DISKTEST] persist conflict",
            b"[DISKTEST] persist marker invalid",
            b"[DISKTEST] persist off",
        )
    else:
        required = (
            b"[DISKTEST] persist phase boot2",
            b"[VERIFY] 8 MiB persist read pass",
            b"[VERIFY] 32 MiB persist read pass",
            b"[DISKTEST] persist boot2 pass",
        )
        forbidden = (
            b"[VERIFY] I/O failure",
            b"[VERIFY] 8 MiB persist read fail",
            b"[VERIFY] 32 MiB persist read fail",
            b"[DISKTEST] persist boot2 missing",
            b"[DISKTEST] persist boot2 fail",
            b"[DISKTEST] persist conflict",
            b"[DISKTEST] persist marker invalid",
            b"[DISKTEST] persist off",
            b"[DISKTEST] stale APM report",
        )

    for marker in required:
        results[marker.decode()] = marker in line_set
    results["no_error_markers"] = all(marker not in line_set for marker in forbidden)
    return results


def stage_installed_verifier(spec, read_fn, put_fn, persist=False):
    """Stage VERIFY.EXE, WIN.INI load=, and optional fail-closed persist marker."""
    os_name = version(read_fn("WINDOWS/SYSTEM/KERNEL32.DLL"))
    check(os_name in ("98", "98se", "me"), "expected Windows 98/Me")
    for name in FILES:
        check(read_fn("G9X/" + name) == (ROOT / "build" / name).read_bytes(), "stale " + name)

    entries = mtools_list_upper(spec, "G9X/")
    check(b"VERIFY.EXE" not in entries, "use an untouched disk without VERIFY.EXE")
    for name in RESERVED_G9X_FILES:
        check(name.encode() not in entries, "use an untouched disk without " + name)
    if persist:
        for name in BOOT2_RESERVED_G9X_FILES:
            check(name.encode() not in entries, "use an untouched disk without " + name)
    # Setup can leave an APM report behind. Remove only on the disposable copy.
    if b"APMWIN.TXT" in entries:
        subprocess.run(["mdel", "-i", spec, "::G9X/APMWIN.TXT"], check=True)
    after_del = mtools_list_upper(spec, "G9X/")
    for name in ("VIDEO.TXT", "STORAGE.TXT", "INPUT.TXT", "APMWIN.TXT"):
        check(name.encode() not in after_del,
              "use a clean seed without old diagnostic reports")

    verify_blob = (ROOT / "build/VERIFY.EXE").read_bytes()
    check(verify_blob.startswith(b"MZ"), "invalid build/VERIFY.EXE")
    put_fn("G9X/VERIFY.EXE", verify_blob)

    ini = read_fn("WINDOWS/WIN.INI")
    check(b"run=C:\\G9X\\G9START.EXE" in ini.splitlines(), "missing desktop launcher")
    ini, count = re.subn(
        rb"(?im)^load=[ \t]*\r?$",
        lambda _: b"load=C:\\G9X\\VERIFY.EXE\r",
        ini,
    )
    check(count == 1, "expected a single empty load setting")
    put_fn("WINDOWS/WIN.INI", ini, True)

    if persist:
        put_fn(MARKER_FAT_PATH, PERSIST_MARKER_BYTES)

    return os_name


def check_disk_offline(disk, phase, expect_dma=0):
    """Read-only offline inspection of a disposable scratch disk."""
    check(phase in ("single", "boot1", "boot2"), "phase must be single, boot1, or boot2")
    check(expect_dma in (0, 1), "expect_dma must be 0 or 1")
    spec = f"{disk}@@{START}"
    results = {}
    evidence = {}

    results["clean_fat16"] = is_clean_fat16_1008(disk)
    entries = mtools_try_list_upper(spec, "G9X/", after=True)

    replay = mtools_try_read(spec, REPLAY_FAT_PATH, after=True)
    if replay is not None:
        replay_digest = sha256(replay).hexdigest()
        evidence["REPLAY.BIN"] = replay_digest
        results["replay_size_8mib"] = len(replay) == REPLAY_SIZE
        results["persisted"] = replay_digest == REPLAY_SHA256
    else:
        results["replay_size_8mib"] = False
        results["persisted"] = False

    stor_name = "STORAGE2" if phase == "boot2" else "STORAGE"
    stor_data = mtools_try_read(spec, f"G9X/{stor_name}.TXT", after=True)
    results.update(storage_report_checks(stor_data, expect_dma))

    reports = BOOT2_REPORTS if phase == "boot2" else BOOT1_REPORTS
    for name in reports:
        data = mtools_try_read(spec, f"G9X/{name}.TXT", after=True)
        results[name] = parse_report_result(data)

    if phase == "single":
        results["persist_absent"] = entries is not None and all(
            f.encode() not in entries
            for f in ("PERSIST.MRK", "PERSIST.BIN", "PERSIST.B1", "PERSIST.B2")
        )
    else:
        marker = mtools_try_read(spec, MARKER_FAT_PATH, after=True)
        results["persist_marker"] = marker == PERSIST_MARKER_BYTES

        pbin = mtools_try_read(spec, PERSIST_FAT_PATH, after=True)
        if pbin is not None:
            pbin_digest = sha256(pbin).hexdigest()
            evidence["PERSIST.BIN"] = pbin_digest
            results["persist_size_32mib"] = len(pbin) == PERSIST_SIZE
            results["persist_32mib_hash"] = pbin_digest == PERSIST_SHA256
        else:
            results["persist_size_32mib"] = False
            results["persist_32mib_hash"] = False

        b1 = mtools_try_read(spec, BOOT1_STATE_FAT_PATH, after=True)
        b2 = mtools_try_read(spec, BOOT2_STATE_FAT_PATH, after=True)
        results["persist_b1_state"] = b1 == PERSIST_BOOT1_DONE_BYTES
        if phase == "boot1":
            results["persist_b2_absent"] = entries is not None and b"PERSIST.B2" not in entries
        else:
            results["persist_b2_state"] = b2 == PERSIST_BOOT2_DONE_BYTES
            for old in ("VIDEO", "STORAGE", "INPUT"):
                old_data = mtools_try_read(spec, f"G9X/{old}.TXT", after=True)
                results[f"boot1_{old}_preserved"] = parse_report_result(old_data) == "PASS"

    good = all(
        (v == "PASS" if isinstance(v, str) else bool(v))
        for v in results.values()
    )
    return good, results, evidence


def prepare_disposable_disk(seed, output, persist=False):
    """Clone an offline installed seed and stage VERIFY.EXE (and optional marker)."""
    os.umask(0o077)
    check(not os.path.lexists(output), "output already exists")
    check(not output.resolve().is_relative_to(ROOT), "choose private output outside Git")
    check(stat.S_ISREG(seed.lstat().st_mode), "expected a regular offline seed")

    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        disk = Path(tmp) / "scratch.hdd"
        with os.fdopen(os.open(seed, os.O_RDONLY | os.O_NOFOLLOW), "rb") as src:
            check(stat.S_ISREG(os.fstat(src.fileno()).st_mode), "expected regular seed")
            check(layout(src) == 1008, "expected the 1008 MiB Win98/Me disk")
            src.seek(0)
            with disk.open("xb") as dest:
                shutil.copyfileobj(src, dest, length=1 << 20)
        before = fingerprint(disk)
        spec = f"{disk}@@{START}"

        def read_fn(name):
            return mtools_read(spec, name, after=False)

        def put_fn(name, data, overwrite=False):
            subprocess.run(
                ["mcopy", "-i", spec, *(["-o"] if overwrite else []), "-", "::" + name],
                input=data,
                check=True,
            )
            check(read_fn(name) == data, "staging failure " + name)

        os_name = stage_installed_verifier(spec, read_fn, put_fn, persist=persist)
        with disk.open("rb") as f:
            check(layout(f) == 1008, "dirty FAT16 after staging")
        check(fingerprint(seed) == before, "seed changed during preparation")
        after = fingerprint(disk)
        disk.chmod(0o400)
        os.link(disk, output)

    return {
        "guest": os_name,
        "persist_enabled": persist,
        "marker_path": GUEST_MARKER_PATH if persist else None,
        "verify_sha256": fingerprint(ROOT / "build/VERIFY.EXE"),
        "seed_sha256": before,
        "output_sha256": after,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="cmd", required=True)

    sub.add_parser("info", help="print canonical guest marker path, payload and reference hashes")

    p_ser = sub.add_parser("check-serial", help="validate sanitized serial markers from a log")
    p_ser.add_argument("serial", type=Path)
    p_ser.add_argument("--phase", choices=("single", "boot1", "boot2"), required=True)
    p_ser.add_argument("--expect-dma", type=int, choices=(0, 1), default=0)

    p_dsk = sub.add_parser("check-disk", help="read-only verification of an offline scratch disk")
    p_dsk.add_argument("disk", type=Path)
    p_dsk.add_argument("--phase", choices=("single", "boot1", "boot2"), required=True)
    p_dsk.add_argument("--expect-dma", type=int, choices=(0, 1), default=0)

    p_prep = sub.add_parser("prepare", help="prepare a private disposable disk copy for lab/hardware")
    p_prep.add_argument("seed", type=Path)
    p_prep.add_argument("output", type=Path)
    p_prep.add_argument("--persist", action="store_true", help="stage fail-closed C:\\G9X\\PERSIST.MRK")

    args = parser.parse_args()
    if args.cmd == "info":
        computed = compute_persist_sha256()
        check(computed == PERSIST_SHA256, "internal 32 MiB digest mismatch")
        print(json.dumps({
            "guest_marker_path": GUEST_MARKER_PATH,
            "marker_ascii": PERSIST_MARKER_BYTES.decode("ascii"),
            "marker_sha256": sha256(PERSIST_MARKER_BYTES).hexdigest(),
            "replay_bytes": REPLAY_SIZE,
            "replay_sha256": REPLAY_SHA256,
            "persist_bytes": PERSIST_SIZE,
            "persist_sha256": PERSIST_SHA256,
        }, indent=2, sort_keys=True))
        return 0
    if args.cmd == "check-serial":
        lines = args.serial.read_bytes().splitlines()
        results = check_serial_markers(lines, args.phase, args.expect_dma)
        print(json.dumps(results, indent=2, sort_keys=True))
        return 0 if all(results.values()) else 1
    if args.cmd == "check-disk":
        good, results, evidence = check_disk_offline(args.disk, args.phase, args.expect_dma)
        print(json.dumps({"results": results, "evidence": evidence}, indent=2, sort_keys=True))
        return 0 if good else 1
    if args.cmd == "prepare":
        report = prepare_disposable_disk(args.seed, args.output, persist=args.persist)
        print(json.dumps(report, indent=2, sort_keys=True))
        return 0
    return 2


if __name__ == "__main__":
    sys.exit(main())
