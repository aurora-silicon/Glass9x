"""Export only checks and build hashes from an offline J516c guest checkpoint."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import subprocess

REPO = Path(__file__).resolve().parents[1]
EXPECTED = [
    "IDENTIFY 1024/16/63 PASS", "LBA 63 matches BIOS PASS",
    "CHS 0/1/1 matches BIOS PASS", "CHS/LBA28 bounds PASS",
]


def require(ok, reason):
    if not ok:
        raise SystemExit(reason)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkpoint", type=Path)
    args = parser.parse_args()
    source = args.checkpoint
    st = source.lstat()
    require(stat.S_ISREG(st.st_mode) and st.st_size == 504 << 20,
            "Expected a 504 MiB regular checkpoint file")
    require(not st.st_mode & 0o222, "Use a read-only offline checkpoint")
    image = str(source.resolve()) + "@@32256"

    def read(name):
        # A RAM checkpoint may have the FAT dirty flag set. Only use mtype here.
        return subprocess.check_output(["mtype", "-i", image, "::" + name],
                                       env=dict(os.environ, MTOOLS_SKIP_CHECK="1"))

    files = {}
    for folder, name in (("WINDOWS/SYSTEM/", "G9XPAL.DRV"), ("G9X/", "G9XIDE.COM"),
                         ("G9X/", "G9XINPT.EXE"), ("G9X/", "G9XPCI.COM")):
        data = read(folder + name)
        require(data == (REPO / "build" / name).read_bytes(), "Different build of " + name)
        files[name] = hashlib.sha256(data).hexdigest()
    ini = read("WINDOWS/SYSTEM.INI").lower()
    require(ini.count(b"g9xpal.drv") == 1 and re.search(
        rb"(?m)^drivers\s*=[^\r\n]*[ \t]g9xpal\.drv[ \t]*\r?$", ini), "Missing palette entry")
    lines = read("G9X/IDE.TXT").decode("ascii").splitlines()
    require(lines == EXPECTED, "Boot-time IDE comparison failed or incomplete")
    boot = read("BOOTLOG.TXT").lower()
    checks = {
        "LoadSuccess": ["keyboard.drv", "mouse.drv", "vga.drv"],
        "InitCompleteSuccess": ["IOS", "ESDI_506"],
        "InitDone": ["Final USER", "Installable Drivers"],
    }
    for action, names in checks.items():
        for name in names:
            pattern = rb"(?im)^(?:\[[0-9a-f]+\]\s*)?" + action.encode()
            pattern += rb"[ \t]*=[ \t]*" + re.escape(name.encode()) + rb"[ \t]*\r?$"
            require(re.search(pattern, boot), "Missing boot event for " + name)
    power_failed = bool(re.search(rb"loadfailed\s*=\s*vpowerd\b", boot))
    print(json.dumps(dict(files_sha256=files, ide=lines, boot_events=checks,
                          vpowerd_load_failed=power_failed), indent=2))


if __name__ == "__main__":
    main()
