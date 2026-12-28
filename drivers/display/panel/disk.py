"""Create a native-resolution disk from an offline Glass9x graphics lab fixture."""

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/win9x"))
from devices import backend_args
from stage import ROOT, START, check, fingerprint, layout, version

BUILD = ROOT / "build"


def switch(ini):
    """Replace just the known VGA boot entries. Keep other driver lines intact."""
    pattern = rb"(?ims)^\[boot\][ \t]*\r?\n(.*?)(?=^\[|\Z)"
    blocks = list(re.finditer(pattern, ini))
    check(len(blocks) == 1, "expected one boot section")
    boot = blocks[0]
    text = boot[1]
    check(
        len(re.findall(rb"(?im)^[ \t]*display\.drv[ \t]*=", text)) == 1,
        "missing or ambiguous display driver",
    )
    text, n = re.subn(rb"(?im)^display\.drv=pnpdrvr\.drv\r?$", b"display.drv=G9PANEL.DRV\r", text)
    check(n == 1, "unexpected display stack")
    text, n = re.subn(rb"(?i)[ \t]+G9XPAL\.DRV(?=\s|$)", b"", text)
    check(n <= 1 and b"g9xpal.drv" not in text.lower(), "ambiguous palette driver")
    ini = ini[: boot.start(1)] + text + ini[boot.end(1) :]
    return re.sub(rb"(?im)^aspect=100,96,96\r?$", b"aspect=100,192,192\r", ini)


def run_host(host, iso, disk, prep):
    # The first boot changes the registry via Windows itself. Require a
    # completed guest restart, never copy a live or dirty FAT volume.
    serial = disk.with_suffix(".serial")
    log = disk.with_suffix(".log")
    cmd = [
        host,
        "--mode",
        "bios",
        "--boot-order",
        "hdd",
        "--iso",
        iso,
        "--hdd",
        disk,
        "--pcnet",
        "--wire",
        "--ram",
        "768",
        "--cpus",
        "1",
        "--no-jit",
        "--max-secs",
        "360",
        "--serial",
        serial,
    ]
    with log.open("xb") as out, subprocess.Popen(
        cmd, cwd=disk.parent, stdin=subprocess.DEVNULL, stdout=out, stderr=out
    ) as proc:
        try:
            end = time.monotonic() + 390
            while proc.poll() is None and time.monotonic() < end:
                time.sleep(1)
                if not prep and serial.is_file() and b"[G9HD] done" in serial.read_bytes():
                    break
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    proc.kill()
    s = serial.read_bytes()
    if prep:
        # The shared serial port can interleave other startup output. The
        # guest removes G9PREP.FLG only after durable registry readback.
        check(
            b"[G9DPI] refused" not in s
            and b"[G9DPI] reboot refused" not in s
            and b"ExitReason=2 " in log.read_bytes(),
            "DPI preparation did not restart",
        )
    else:
        from verify import desktop

        return desktop(s, probe=True)


def prepare(args):
    source, dest = args.source, args.output
    for path in (source, args.host, args.iso):
        check(path.is_file() and not path.is_symlink(), "require regular local input files")
    check(
        not dest.exists() and not dest.is_symlink() and not dest.resolve().is_relative_to(ROOT),
        "choose a new private disk outside Glass9x",
    )
    original = fingerprint(source)
    with tempfile.TemporaryDirectory(dir=dest.resolve().parent) as tmp:
        work = Path(tmp)
        disk = work / "prep.hdd"
        shutil.copyfile(source, disk)
        disk.chmod(0o600)
        check(fingerprint(disk) == original, "source changed during copy")
        with disk.open("rb") as f:
            size = layout(f)

        def run(cmd, *params):
            return subprocess.check_output([cmd, "-i", f"{disk}@@{START}", *params])

        def put(data, path):
            temp = work / "payload"
            temp.write_bytes(data)
            run("mcopy", "-o", temp, path)
            check(run("mtype", path) == data, "readback failed for " + path)

        ed = version(run("mtype", "::WINDOWS/SYSTEM/KERNEL32.DLL"))
        check(ed in ("95osr2", "98se", "me"), "untested edition")
        listing = run("mdir", "-a", "-b", "::G9X/").upper().splitlines()
        slot = "SMCTEST.EXE" if ed == "95osr2" else "G9LAB.EXE"
        for filename in ("G9START.EXE", slot):
            check(("::/G9X/" + filename).encode() in listing, "expected graphics lab startup slot")
        check(b"::/G9X/G9PREP.FLG" not in listing, "unfinished previous preparation")
        switch(run("mtype", "::WINDOWS/SYSTEM.INI"))
        target = "::G9X/" + slot
        put((BUILD / "G9DPI.EXE").read_bytes(), target)
        put(b"Glass9x DPI preparation\r\n", "::G9X/G9PREP.FLG")
        run_host(args.host.resolve(), args.iso.resolve(), disk, True)
        with disk.open("rb") as f:
            check(layout(f) == size, "changed geometry")
        check(
            b"::/G9X/G9PREP.FLG" not in run("mdir", "-a", "-b", "::G9X/").upper().splitlines(),
            "missing preparation acknowledgement",
        )
        put(switch(run("mtype", "::WINDOWS/SYSTEM.INI")), "::WINDOWS/SYSTEM.INI")
        put((BUILD / "G9PANEL.DRV").read_bytes(), "::WINDOWS/SYSTEM/G9PANEL.DRV")
        put((BUILD / "HDTEST.EXE").read_bytes(), target)
        test = work / "probe.hdd"
        shutil.copyfile(disk, test)
        result = run_host(args.host.resolve(), args.iso.resolve(), test, False)
        if not args.probe:
            put((BUILD / "G9SIZE.EXE").read_bytes(), target)
        with disk.open("rb") as f:
            check(layout(f) == size, "changed geometry after driver installation")
        check(fingerprint(source) == original, "source changed")
        record = {
            "device": args.device,
            "edition": ed,
            "profile": "probe" if args.probe else "desktop",
            "host_probe": result,
            "source": original,
            "image": fingerprint(disk),
            "host": fingerprint(args.host),
            "driver": fingerprint(BUILD / "G9PANEL.DRV"),
        }
        os.link(disk, dest)
        return record


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--host", type=Path, required=True, help="32 MiB LFB CSM test host")
    parser.add_argument("--iso", type=Path, required=True)
    parser.add_argument("--probe", action="store_true", help="keep the GDI probe in the output")
    print(json.dumps(prepare(backend_args(parser, "panel")), indent=2, sort_keys=True))
