"""Stage the baseline on a new copy of the J516c Windows 95 OSR2 FAT16 image."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import struct
import subprocess
import tempfile

REPO = Path(__file__).resolve().parents[1]
SIZE, START = 504 << 20, 63 * 512
INI = "::WINDOWS/SYSTEM.INI"
DRIVER = "G9XPAL.DRV"


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def digest(f):
    f.seek(0)
    h = hashlib.sha256()
    for block in iter(lambda: f.read(1 << 20), b""):
        h.update(block)
    return h.hexdigest()


def check_disk(f):
    require(os.fstat(f.fileno()).st_size == SIZE, "Expected a 504 MiB image")
    f.seek(0)
    mbr = f.read(512)
    size = (SIZE - START) // 512
    require(mbr[510:] == b"\x55\xaa" and mbr[446] == 128 and mbr[450] == 6
            and struct.unpack_from("<II", mbr, 454) == (63, size)
            and not any(mbr[462:510]), "Expected one active FAT16 partition at LBA 63")
    f.seek(START)
    bpb = f.read(512)
    require(bpb[510:] == b"\x55\xaa" and
            struct.unpack_from("<HBHBHHBHHHII", bpb, 11) ==
            (512, 16, 1, 2, 512, 0, 248, 252, 63, 16, 63, size),
            "Unexpected FAT16 layout")
    fat = f.read(252 * 512)
    require(fat[:4] == b"\xf8\xff\xff\xff" and fat == f.read(len(fat)),
            "Dirty or mismatched FAT copies. Start with a clean offline image.")


def register(ini):
    lines = ini.splitlines(keepends=True)
    boot = False
    slots = []
    require(DRIVER.encode() not in ini.upper(), "Already registered in SYSTEM.INI")
    for i, line in enumerate(lines):
        key = line.strip().lower()
        if key.startswith(b"["):
            boot = key == b"[boot]"
        if boot and re.match(rb"drivers\s*=", key):
            slots.append(i)
    require(len(slots) == 1, "Expected a single [boot] drivers= entry")
    i = slots[0]
    require(re.fullmatch(rb"(?i)drivers[ \t]*=[ \t]*mmsystem\.dll[ \t]+power\.drv[ \t]*\r\n",
                         lines[i]), "Unknown boot driver list. Refusing to edit it.")
    lines[i] = lines[i][:-2] + b" " + DRIVER.encode() + b"\r\n"
    return b"".join(lines)


def install(path, include_tools, ide_check):
    image = str(path) + "@@" + str(START)

    def read(name):
        return subprocess.check_output(["mtype", "-i", image, name])

    def put(name, data, replace=False):
        options = ["-o"] if replace else ["-D", "s"]
        subprocess.run(["mcopy", *options,
                        "-i", image, "-", name], input=data, check=True)
        require(read(name) == data, "Read-back failed for " + name)
        files[name] = hashlib.sha256(data).hexdigest()

    files = {}
    require(read("::WINDOWS/WIN.COM") and read("::WINDOWS/SYSTEM/VGA.DRV").startswith(b"MZ"),
            "Expected the Windows VGA stack")
    version = struct.pack("<4I", 0xFEEF04BD, 0x10000, 0x40000, 1111)
    require(version in read("::WINDOWS/SYSTEM/KERNEL32.DLL"), "Expected Windows 95 build 1111")
    ini = register(read(INI))
    listing = subprocess.check_output(["mdir", "-a", "-b", "-i", image, "::WINDOWS/SYSTEM/"])
    require(DRIVER.encode() not in listing.upper(), "Driver already exists")
    put("::WINDOWS/SYSTEM/" + DRIVER, (REPO / "build" / DRIVER).read_bytes())
    if include_tools:
        subprocess.run(["mmd", "-i", image, "::G9X"], check=True)
        for name in ("G9XINPT.EXE", "G9XPCI.COM", "G9XIDE.COM"):
            put("::G9X/" + name, (REPO / "build" / name).read_bytes())
        put("::G9X/G9XDISP.INF", (REPO / "drivers/display/g9xdisp.inf").read_bytes())
    if ide_check:
        auto = read("::AUTOEXEC.BAT")
        require(auto.upper().startswith(b"@ECHO OFF\r\n") and b"G9XIDE" not in auto.upper(),
                "Unrecognized startup script")
        command = b"@C:\\G9X\\G9XIDE.COM >C:\\G9X\\IDE.TXT\r\n"
        put("::AUTOEXEC.BAT", command + auto, replace=True)
    put(INI, ini, replace=True)
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--tools", action="store_true", help="also copy optional files to C:\\G9X")
    parser.add_argument("--ide-check", action="store_true",
                        help="include tools and run the read-only IDE comparison before Windows")
    args = parser.parse_args()
    os.umask(0o077)
    require(not os.path.lexists(args.output), "Output already exists")
    require(stat.S_ISREG(args.source.lstat().st_mode), "Source must be a regular file")
    fd = os.open(args.source, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    with os.fdopen(fd, "rb") as src, tempfile.TemporaryDirectory(dir=args.output.parent) as work:
        require(stat.S_ISREG(os.fstat(fd).st_mode), "Source must be a regular file")
        check_disk(src)
        seed = digest(src)
        src.seek(0)
        copy = Path(work).resolve() / "stage.hdd"
        with copy.open("x+b") as f:
            shutil.copyfileobj(src, f, 1 << 20)
            require(digest(f) == seed, "Source changed while copying")
        files = install(copy, args.tools or args.ide_check, args.ide_check)
        with copy.open("rb") as f:
            check_disk(f)
            result = digest(f)
        require(digest(src) == seed, "Source changed during staging")
        copy.chmod(0o400)
        os.link(copy, args.output)  # Publish only after verification, never replace a path.
    print(json.dumps(dict(source_sha256=seed, output_sha256=result, files=files), indent=2))


if __name__ == "__main__":
    main()
