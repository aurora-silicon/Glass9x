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
from stage import ROOT, START, FILES, check, fingerprint, layout, version


def run(args):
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
        env = dict(os.environ, MTOOLS_SKIP_CHECK="1") if after else None
        return subprocess.check_output(["mtype", "-i", spec, "::" + name], env=env)

    def put(name, data, overwrite=False):
        subprocess.run(["mcopy", "-i", spec, *(["-o"] if overwrite else []), "-", "::" + name],
                       input=data, check=True)
        check(read(name) == data, "staging failure " + name)

    os_name = version(read("WINDOWS/SYSTEM/KERNEL32.DLL"))
    check(os_name in ("98", "98se", "me"), "expected Windows 98/Me")
    for name in FILES:
        check(read("G9X/" + name) == (ROOT / "build" / name).read_bytes(), "stale " + name)
    if args.installed:
        check(not args.defer and not args.input, "installed replay owns its own probes")
        driver = "VERIFY.EXE"
        put("G9X/" + driver, (ROOT / "build" / driver).read_bytes())
        ini = read("WINDOWS/WIN.INI")
        check(b"run=C:\\G9X\\G9START.EXE" in ini.splitlines(), "missing desktop launcher")
        ini, count = re.subn(rb"(?im)^load=[ \t]*\r?$",
                             lambda _: b"load=C:\\G9X\\VERIFY.EXE\r", ini)
        check(count == 1, "expected a single empty load setting")
        put("WINDOWS/WIN.INI", ini, True)
        # Setup can leave an APM report behind. Remove only on the clone.
        entries = subprocess.check_output(["mdir", "-b", "-i", spec, "::G9X/"]).upper().splitlines()
        check(b"::/G9X/REPLAY.BIN" not in entries, "use an untouched disk for replay")
        if b"::/G9X/APMWIN.TXT" in entries:
            subprocess.run(["mdel", "-i", spec, "::G9X/APMWIN.TXT"], check=True)
    else:
        driver = "G9XTEST.DRV" if args.input else "G9XLAB.DRV"
        put("WINDOWS/SYSTEM/" + driver, (ROOT / "build" / driver).read_bytes())
        if args.defer:
            check(os_name == "me" and not args.input, "deferred probes require Me and no --input")
            put("G9X/WAIT.F11", b"probe after PnP")
        if not args.input:
            put("G9X/LAB.EXE", (ROOT / "build/LAB.EXE").read_bytes())
        ini = read("WINDOWS/SYSTEM.INI")
        ini, count = re.subn(rb"(?im)^(drivers=mmsystem\.dll(?: power\.drv)?(?: G9XPAL\.DRV)?)\r?$",
                             lambda m: m[1] + b" " + driver.encode() + b"\r", ini)
        check(count == 1, "unexpected boot drivers")
        put("WINDOWS/SYSTEM.INI", ini, True)
    outputs = ["TOUCH"] if args.input else ["VIDEO", "STORAGE", "INPUT", "APMWIN"]
    existing = subprocess.check_output(["mdir", "-a", "-b", "-i", spec, "::G9X/"]).upper().splitlines()
    check(not any(path.endswith(("/" + name + ".TXT").encode()) for name in outputs for path in existing),
          "use a clean seed without old diagnostic reports")
    os.mkfifo(out / "input.pipe", 0o600)
    with (out / "host.log").open("xb") as log:
        subprocess.run([args.host.resolve(), "--mode", "bios", "--boot-order", "hdd",
                        "--iso", args.iso.resolve(), "--hdd", disk, "--wire", "--pcnet",
                        "--ram", "768", "--cpus", "1", "--no-jit", "--max-secs",
                        "300" if args.installed else "465" if args.defer else "155" if args.input else "80", "--serial", "serial",
                        "--fb", "screen.ppm", "--fb-interval-ms", "900"],
                       cwd=out, stdout=log, stderr=subprocess.STDOUT, check=True)
    disk.chmod(0o400)
    serial = (out / "serial").read_bytes().splitlines()
    log = (out / "host.log").read_bytes()
    report = {"guest": os_name, "host": fingerprint(args.host), "seed": fingerprint(args.seed),
              "iso": fingerprint(args.iso), "driver": fingerprint(ROOT / "build" / driver),
              "evidence": {}, "results": {}}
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
        for marker in (b"[VERIFY] explorer", b"[VERIFY] 8 MiB write and read pass",
                       b"[G9START] SMC ready", b"[G9START] scroll ready", b"[G9START] picker ready",
                       b"[DISKTEST] done"):
            checks[marker.decode()] = marker in serial
        checks["clean_shutdown"] = b"ExitReason=1 " in log
        with disk.open("rb") as f:
            checks["clean_fat16"] = layout(f) == 1008
        checks["labels"] = (b"[G9NAME] complete" in serial and
                            b"[G9START] label update incomplete" not in serial)
        checks["probes_started"] = b"[VERIFY] launch failed" not in serial
        record = read("G9X/STORAGE.TXT", after=True).splitlines()
        for field in (b"IOS_NOIDE_FLAG=CLEAR", b"PNP_IDE_CHANNELS_STARTED=2",
                      b"PNP_IDE_PORTDRV=ESDI_506", b"PNP_ESDI_STARTED=1",
                      b"PNP_ESDI_DMA_ENABLED=0", b"REASON=STORAGE_OK"):
            checks[field.decode()] = field in record
        digest = sha256(read("G9X/REPLAY.BIN", after=True)).hexdigest()
        report["evidence"]["REPLAY.BIN"] = digest
        checks["persisted"] = digest == "b4ff4cd7d62d445270298d28f099e03c076982a8c10d4b185d20414053463a09"
        good &= all(checks.values())
    elif not args.input:
        for feature in ("smc", "scroll", "picker"):
            ready = ("[LAB] " + feature).encode() in serial
            report["results"][feature] = ready
            good &= ready
        good &= b"[LAB] launch failed" not in serial
    for name in outputs:
        dest = out / (name + ".TXT")
        data = read("G9X/" + dest.name, after=True)
        dest.write_bytes(data)
        result = re.search(rb"(?im)^result[=:] *([a-z_]+)\r?$", data)
        report["results"][name] = result[1].decode() if result else "MISSING"
        good &= report["results"][name] == "PASS"
    for path in [out / "screen.ppm", out / "host.log", out / "serial", *out.glob("*.TXT")]:
        report["evidence"][path.name] = fingerprint(path)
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
    sys.exit(run(parser.parse_args()))
