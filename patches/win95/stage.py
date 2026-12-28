"""Create a disposable OSR2 disk from the Glass9x FAT16 seed (mtools)."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from retrozilla import build

INI = "::WINDOWS/SYSTEM.INI"
JAR = "::RETRO/CHROME/COMM.JAR"
HOME = "::RETRO/START.HTM"
PROBE = "::G9X/SMCTEST.EXE"


def setting(data, section, key, value):
    # Preserve the original code page, comments and Windows line endings.
    lines = data.splitlines(keepends=True)
    current = None
    position = None
    for i, raw in enumerate(lines):
        line = raw.strip().lower()
        if line.startswith(b"["):
            current = line.split(b";", 1)[0].rstrip()
            if current == section:
                if position is not None:
                    raise ValueError(f"duplicate {section!r}")
                position = i + 1
        elif current == section and line.partition(b"=")[0].strip() == key.lower():
            raise ValueError(f"existing {key!r} requires manual inspection")
    if position is None:
        raise ValueError(f"missing {section!r}")
    lines.insert(position, key + b"=" + value + b"\r\n")
    return b"".join(lines)


def stage(args, tmp):
    dst = tmp / "win95.hdd"
    if not args.seed.is_file() or args.seed.is_symlink():
        raise ValueError("expected an offline regular file")
    shutil.copyfile(args.seed, dst)
    with dst.open("rb") as disk:
        mbr = disk.read(512)
    if (mbr[510:] != b"\x55\xaa" or mbr[450] not in (4, 6, 14) or
            int.from_bytes(mbr[454:458], "little") != 63):
        raise ValueError("expected a FAT16 first partition at LBA 63")
    image = str(dst) + "@@32256"

    def read(name):
        return subprocess.check_output(["mtype", "-i", image, name])

    def write(name, data):
        subprocess.run(["mcopy", "-o", "-i", image, "-", name], input=data, check=True)
        if read(name) != data:
            raise ValueError(f"readback failed: {name}")

    ini = read(INI)
    if re.search(rb"(?im)^\s*(MaxPhysPage|MinFileCache)\s*=", ini):
        raise ValueError("review existing RAM/cache limits before staging")
    ini = setting(ini, b"[vcache]", b"MaxFileCache", b"32768")
    if args.probe or args.desktop or args.j516c:
        if not re.search(rb"(?im)^shell=C:\\G9X\\SMCTEST\.EXE\r?$", ini):
            raise ValueError("expected the temporary Glass9x shell")
        if args.desktop or args.j516c:
            # Only replace the known one-shot Win95 session launcher.
            if hashlib.sha256(read(PROBE)).hexdigest() != (
                    "fcdd936f974602fe27b51a022c0eee506242a48878be9667f454ac98d9cf14fc"):
                raise ValueError("unrecognized desktop shell")
            if args.j516c:
                launcher = (args.j516c / "G9J516C.EXE").read_bytes()
                if not launcher.startswith(b"MZ"):
                    raise ValueError("expected the J516c desktop executable")
                oem = Path(__file__).resolve().parents[2] / "tools/j516c/oeminfo.ini"
                files = subprocess.check_output(
                    ["mdir", "-b", "-a", "-i", image, "::WINDOWS/SYSTEM/"])
                if b"/OEMINFO.INI" in files.upper():
                    raise ValueError("existing OEM information must be preserved")
                write("::WINDOWS/SYSTEM/OEMINFO.INI",
                      oem.read_text(encoding="ascii").replace("\n", "\r\n").encode("ascii") + b"\x1a")
                write(PROBE, launcher)
            else:
                write("::G9X/G9FIRST.EXE", (args.desktop / "G9FIRST.EXE").read_bytes())
                write(PROBE, (args.desktop / "G9DESK.EXE").read_bytes())
        else:
            write(PROBE, args.probe.read_bytes())
        if args.memory_test:
            ini = setting(ini, b"[386enh]", b"Paging", b"off")
        elif args.probe or args.desktop:
            # Leave the normal desktop on the seed homepage.
            write(HOME, (build.HERE / "START.HTM").read_bytes())
    if args.wifi:
        picker = args.wifi.read_bytes()
        if not picker.startswith(b"MZ"):
            raise ValueError("expected a Win32 picker executable")
        for path in ("::G9X/G9XWIFI.EXE", "::WINDOWS/DESKTOP/Wi-Fi.exe"):
            write(path, picker)
    if args.cache:
        original = tmp / "original.jar"
        original.write_bytes(read(JAR))
        build.build(original, args.cache, tmp / "comm.jar")
        write(JAR, (tmp / "comm.jar").read_bytes())
    write(INI, ini)
    dst.chmod(0o400)
    # A hard link publishes a complete file without overwriting existing paths.
    os.link(dst, args.output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("seed", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--cache", type=Path, help="also patch the installed browser")
    parser.add_argument("--wifi", type=Path, help="update both copies of G9XWIFI.EXE")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--desktop", type=Path, help="Glass9x build directory for one-shot desktop check")
    mode.add_argument("--probe", type=Path, help="test shell EXE, diagnostic disks only")
    mode.add_argument("--j516c", type=Path, help="J516c build directory for the labelled desktop")
    parser.add_argument("--memory-test", action="store_true", help="disable paging for the RAM probe")
    args = parser.parse_args()
    if args.j516c and not args.wifi:
        parser.error("--j516c requires --wifi")
    if args.desktop and not args.cache:
        parser.error("--desktop requires --cache")
    if args.memory_test and not args.probe:
        parser.error("--memory-test requires --probe")
    os.umask(0o077)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as work:
        stage(args, Path(work))
    with args.output.open("rb") as disk:
        print(hashlib.file_digest(disk, "sha256").hexdigest(), args.output)
