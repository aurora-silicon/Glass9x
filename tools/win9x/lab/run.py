"""Replay a driver exercise under an isolated, synthetic AuroraCsm host."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from stage import FILES, ROOT, START, check, fingerprint, layout, version

sys.path.insert(0, str(Path(__file__).resolve().parent))
from persist import (
    BOOT1_REPORTS,
    BOOT1_STATE_FAT_PATH,
    BOOT2_REPORTS,
    BOOT2_STATE_FAT_PATH,
    MARKER_FAT_PATH,
    PERSIST_BOOT1_DONE_BYTES,
    PERSIST_BOOT2_DONE_BYTES,
    PERSIST_FAT_PATH,
    PERSIST_MARKER_BYTES,
    PERSIST_SHA256,
    PERSIST_SIZE,
    REPLAY_FAT_PATH,
    REPLAY_SHA256,
    REPLAY_SIZE,
    check_serial_markers,
    dma_serial_ok,
    is_clean_fat16_1008,
    mtools_list_upper,
    mtools_read,
    mtools_try_list_upper,
    mtools_try_read,
    parse_report_result,
    stage_installed_verifier,
    storage_report_checks,
)


def launch_host(args, disk, run_dir, max_secs):
    """Run one isolated AuroraCsm boot inside run_dir without clobbering earlier logs."""
    os.mkfifo(run_dir / "input.pipe", 0o600)
    with (run_dir / "host.log").open("xb") as log:
        subprocess.run(
            [
                args.host.resolve(),
                "--mode", "bios",
                "--boot-order", "hdd",
                "--iso", args.iso.resolve(),
                "--hdd", disk.resolve(),
                "--wire", "--pcnet",
                "--ram", "768",
                "--cpus", "1",
                "--no-jit",
                "--max-secs", str(max_secs),
                "--serial", "serial",
                "--fb", "screen.ppm",
                "--fb-interval-ms", "900",
            ],
            cwd=run_dir,
            stdout=log,
            stderr=subprocess.STDOUT,
            check=True,
        )


def collect_boot_evidence(run_dir, extra):
    evidence = dict(extra)
    for path in [run_dir / "screen.ppm", run_dir / "host.log", run_dir / "serial",
                 *sorted(run_dir.glob("*.TXT"))]:
        if path.is_file():
            evidence[path.name] = fingerprint(path)
    return evidence


def evaluate_persist_boot(spec, disk, run_dir, phase, expect_dma, boot1_dir=None):
    """Evaluate one boot of the opt-in two-boot persistent scratch exercise."""
    serial = (run_dir / "serial").read_bytes().splitlines()
    log = (run_dir / "host.log").read_bytes()
    checks = {}
    extra_evidence = {}

    checks["synthetic_status_and_scan"] = all(
        f"[FIXTURE] request {op}".encode() in log for op in (4, 6)
    )
    checks.update(check_serial_markers(serial, phase, expect_dma))
    checks["clean_shutdown"] = b"ExitReason=1 " in log
    checks["clean_fat16"] = is_clean_fat16_1008(disk)

    entries = mtools_try_list_upper(spec, "G9X/", after=True)
    stor_name = "STORAGE2" if phase == "boot2" else "STORAGE"
    stor_data = mtools_try_read(spec, f"G9X/{stor_name}.TXT", after=True)
    checks.update(storage_report_checks(stor_data, expect_dma))

    replay = mtools_try_read(spec, REPLAY_FAT_PATH, after=True)
    if replay is not None:
        digest8 = sha256(replay).hexdigest()
        extra_evidence["REPLAY.BIN"] = digest8
        checks["replay_size_8mib"] = len(replay) == REPLAY_SIZE
        checks["persisted"] = digest8 == REPLAY_SHA256
    else:
        checks["replay_size_8mib"] = False
        checks["persisted"] = False

    pbin = mtools_try_read(spec, PERSIST_FAT_PATH, after=True)
    if pbin is not None:
        digest32 = sha256(pbin).hexdigest()
        extra_evidence["PERSIST.BIN"] = digest32
        checks["persist_size_32mib"] = len(pbin) == PERSIST_SIZE
        checks["persist_32mib_hash"] = digest32 == PERSIST_SHA256
    else:
        checks["persist_size_32mib"] = False
        checks["persist_32mib_hash"] = False

    checks["persist_marker"] = mtools_try_read(spec, MARKER_FAT_PATH, after=True) == PERSIST_MARKER_BYTES
    checks["persist_b1_state"] = mtools_try_read(spec, BOOT1_STATE_FAT_PATH, after=True) == PERSIST_BOOT1_DONE_BYTES
    if phase == "boot1":
        checks["persist_b2_absent"] = entries is not None and b"PERSIST.B2" not in entries
    else:
        checks["persist_b2_state"] = (
            mtools_try_read(spec, BOOT2_STATE_FAT_PATH, after=True) == PERSIST_BOOT2_DONE_BYTES
        )
        if boot1_dir is not None:
            for name in ("VIDEO", "STORAGE", "INPUT"):
                prev = boot1_dir / f"{name}.TXT"
                cur = mtools_try_read(spec, f"G9X/{name}.TXT", after=True)
                checks[f"boot1_{name}_preserved"] = prev.is_file() and cur == prev.read_bytes()

    reports = BOOT2_REPORTS if phase == "boot2" else BOOT1_REPORTS
    for name in reports:
        dest = run_dir / f"{name}.TXT"
        data = mtools_try_read(spec, f"G9X/{name}.TXT", after=True)
        if data is not None:
            dest.write_bytes(data)
        checks[name] = parse_report_result(data)

    extra_evidence[f"disk_after_{phase}"] = fingerprint(disk)
    evidence = collect_boot_evidence(run_dir, extra_evidence)
    good = all((v == "PASS" if isinstance(v, str) else bool(v)) for v in checks.values())
    return good, checks, evidence


def run(args):
    if args.persist:
        check(args.installed, "--persist requires --installed")
    if args.expect_dma != 0:
        check(args.installed, "--expect-dma requires --installed")
    if args.max_secs is not None:
        check(args.max_secs > 0, "--max-secs must be positive")

    os.umask(0o077)
    out = args.output.resolve()
    check(not out.is_relative_to(ROOT), "choose a private path outside the repository")
    out.mkdir(mode=0o700)
    disk = out / "lab.hdd"
    check(args.seed.is_file() and not args.seed.is_symlink(), "expected offline seed file")
    shutil.copyfile(args.seed, disk)
    with disk.open("rb") as f:
        check(layout(f) == 1008, "expected the Win98/Me disk")
    spec = f"{disk}@@{START}"

    def read(name, after=False):
        # A stopped host can leave its disposable scratch FAT marked dirty.
        # Never mount or write that image again. Read only the named reports.
        return mtools_read(spec, name, after=after)

    def put(name, data, overwrite=False):
        subprocess.run(
            ["mcopy", "-i", spec, *(["-o"] if overwrite else []), "-", "::" + name],
            input=data,
            check=True,
        )
        check(read(name) == data, "staging failure " + name)

    if args.installed:
        check(not args.defer and not args.input, "installed replay owns its own probes")
        driver = "VERIFY.EXE"
        os_name = stage_installed_verifier(spec, read, put, persist=args.persist)
    else:
        os_name = version(read("WINDOWS/SYSTEM/KERNEL32.DLL"))
        check(os_name in ("98", "98se", "me"), "expected Windows 98/Me")
        for name in FILES:
            check(read("G9X/" + name) == (ROOT / "build" / name).read_bytes(), "stale " + name)
        driver = "G9XTEST.DRV" if args.input else "G9XLAB.DRV"
        put("WINDOWS/SYSTEM/" + driver, (ROOT / "build" / driver).read_bytes())
        if args.defer:
            check(os_name == "me" and not args.input, "deferred probes require Me and no --input")
            put("G9X/WAIT.F11", b"probe after PnP")
        if not args.input:
            put("G9X/LAB.EXE", (ROOT / "build/LAB.EXE").read_bytes())
        ini = read("WINDOWS/SYSTEM.INI")
        ini, count = re.subn(
            rb"(?im)^(drivers=mmsystem\.dll(?: power\.drv)?(?: G9XPAL\.DRV)?)\r?$",
            lambda m: m[1] + b" " + driver.encode() + b"\r",
            ini,
        )
        check(count == 1, "unexpected boot drivers")
        put("WINDOWS/SYSTEM.INI", ini, True)
        outputs = ["TOUCH"] if args.input else list(BOOT1_REPORTS)
        existing = mtools_list_upper(spec, "G9X/")
        check(
            not any((name + ".TXT").encode() in existing for name in outputs),
            "use a clean seed without old diagnostic reports",
        )

    if args.persist:
        check(is_clean_fat16_1008(disk), "dirty FAT16 after staging")
        max_secs = args.max_secs if args.max_secs is not None else 600
        report = {
            "guest": os_name,
            "host": fingerprint(args.host),
            "seed": fingerprint(args.seed),
            "iso": fingerprint(args.iso),
            "driver": fingerprint(ROOT / "build" / driver),
            "expect_dma": args.expect_dma,
            "persist": True,
            "evidence": {"disk_before_boot1": fingerprint(disk)},
            "results": {},
        }
        try:
            boot1_dir = out / "boot1"
            boot1_dir.mkdir(mode=0o700)
            launch_host(args, disk, boot1_dir, max_secs)
            good1, checks1, ev1 = evaluate_persist_boot(
                spec, disk, boot1_dir, "boot1", args.expect_dma
            )
            report["boot1"] = {"results": checks1, "evidence": ev1}

            can_boot2 = (
                checks1.get("clean_shutdown")
                and checks1.get("clean_fat16")
                and checks1.get("persisted")
                and checks1.get("persist_32mib_hash")
                and checks1.get("persist_b1_state")
            )
            if can_boot2:
                disk_between = fingerprint(disk)
                check(
                    disk_between == ev1["disk_after_boot1"],
                    "scratch disk changed between Boot 1 and Boot 2",
                )
                boot2_dir = out / "boot2"
                boot2_dir.mkdir(mode=0o700)
                launch_host(args, disk, boot2_dir, max_secs)
                disk.chmod(0o400)
                good2, checks2, ev2 = evaluate_persist_boot(
                    spec, disk, boot2_dir, "boot2", args.expect_dma, boot1_dir=boot1_dir
                )
                report["boot2"] = {"results": checks2, "evidence": ev2}
            else:
                disk.chmod(0o400)
                good2 = False
                report["boot2"] = {"skipped": True, "reason": "boot1_not_clean"}
        finally:
            if disk.exists():
                disk.chmod(0o400)

        report["results"] = {
            "boot1": bool(good1),
            "boot2": bool(good2),
        }
        good = bool(good1 and good2)
        (out / "report.json").write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")
        print(json.dumps(report["results"], sort_keys=True))
        return 0 if good else 1

    outputs = ["TOUCH"] if args.input else list(BOOT1_REPORTS)
    default_secs = 300 if args.installed else 465 if args.defer else 155 if args.input else 80
    max_secs = args.max_secs if args.max_secs is not None else default_secs
    try:
        launch_host(args, disk, out, max_secs)
    finally:
        if disk.exists():
            disk.chmod(0o400)

    serial = (out / "serial").read_bytes().splitlines()
    log = (out / "host.log").read_bytes()
    report = {
        "guest": os_name,
        "host": fingerprint(args.host),
        "seed": fingerprint(args.seed),
        "iso": fingerprint(args.iso),
        "driver": fingerprint(ROOT / "build" / driver),
        "evidence": {},
        "results": {},
    }
    good = True
    if args.defer:
        report["results"]["deferred"] = b"[LAB] deferred probes" in serial
        good &= report["results"]["deferred"]
    if not args.input:
        scan = all(f"[FIXTURE] request {op}".encode() in log for op in (4, 6))
        report["results"]["synthetic_status_and_scan"] = scan
        good &= scan
    if args.installed:
        checks = report["results"]
        for marker in (
            b"[VERIFY] explorer",
            b"[VERIFY] 8 MiB write and read pass",
            b"[G9START] SMC ready",
            b"[G9START] scroll ready",
            b"[G9START] picker ready",
            b"[DISKTEST] done",
        ):
            checks[marker.decode()] = marker in serial
        checks["clean_shutdown"] = b"ExitReason=1 " in log
        checks["clean_fat16"] = is_clean_fat16_1008(disk)
        checks["labels"] = (
            b"[G9NAME] complete" in serial
            and b"[G9START] label update incomplete" not in serial
        )
        checks["probes_started"] = b"[VERIFY] launch failed" not in serial
        checks["dma_serial"] = dma_serial_ok(serial, args.expect_dma)
        checks["noide_serial"] = b"[DISKTEST] NoIDE clear yes" in serial
        checks["portdrv_serial"] = b"[DISKTEST] portdrv ESDI_506 yes" in serial
        entries = mtools_try_list_upper(spec, "G9X/", after=True)
        checks["persist_disabled"] = (
            b"[DISKTEST] persist off" in serial
            and entries is not None
            and b"PERSIST.BIN" not in entries
            and b"PERSIST.B1" not in entries
            and b"PERSIST.B2" not in entries
        )
        stor_data = mtools_try_read(spec, "G9X/STORAGE.TXT", after=True)
        checks.update(storage_report_checks(stor_data, args.expect_dma))
        replay_data = mtools_try_read(spec, REPLAY_FAT_PATH, after=True)
        if replay_data is not None:
            digest = sha256(replay_data).hexdigest()
            report["evidence"]["REPLAY.BIN"] = digest
            checks["persisted"] = len(replay_data) == REPLAY_SIZE and digest == REPLAY_SHA256
        else:
            checks["persisted"] = False
        good &= all(checks.values())
    elif not args.input:
        for feature in ("smc", "scroll", "picker"):
            ready = ("[LAB] " + feature).encode() in serial
            report["results"][feature] = ready
            good &= ready
        good &= b"[LAB] launch failed" not in serial
    for name in outputs:
        dest = out / (name + ".TXT")
        data = mtools_try_read(spec, "G9X/" + dest.name, after=True)
        if data is not None:
            dest.write_bytes(data)
        report["results"][name] = parse_report_result(data)
        good &= report["results"][name] == "PASS"
    report["evidence"].update(collect_boot_evidence(out, {}))
    (out / "report.json").write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")
    print(json.dumps(report["results"], sort_keys=True))
    return 0 if good else 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for param in ("host", "iso", "seed", "output"):
        parser.add_argument(param, type=Path)
    parser.add_argument("--defer", action="store_true", help="Me only, run probes on F11")
    parser.add_argument("--installed", action="store_true", help="test Explorer and IDE on a completed install")
    parser.add_argument("--input", action="store_true", help="interactive PS/2 exercise")
    parser.add_argument(
        "--persist",
        action="store_true",
        help="opt-in two-boot disposable scratch persistence check (32 MiB in C:\\G9X; requires --installed)",
    )
    parser.add_argument(
        "--expect-dma",
        type=int,
        choices=(0, 1),
        default=0,
        help="expected PNP_ESDI_DMA_ENABLED value (0=PIO default, 1=DMA; requires --installed, never forces DMA)",
    )
    parser.add_argument(
        "--max-secs",
        type=int,
        default=None,
        help="override per-boot host timeout in seconds",
    )
    sys.exit(run(parser.parse_args()))
