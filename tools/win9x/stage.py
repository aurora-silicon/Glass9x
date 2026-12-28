"""Stage application-level drivers in a fresh copy of a Win9x J516c disk."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shutil
import stat
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
START = 63 * 512
VERSIONS = {(0, 1111): "95osr2", (10, 1998): "98", (10, 2222): "98se", (90, 3000): "me"}
FILES = ("G9START.EXE", "G9XBUS.EXE", "G9XUSB.EXE", "G9XWIFI.EXE", "G9XAPM.EXE", "G9XSMC.EXE",
         "G9XSCRL.EXE", "G9XDISP.EXE", "G9XSTOR.EXE", "G9XINPT.EXE", "G9XIDE.COM", "G9XPCI.COM", "G9XAPM.COM")


def check(ok, message):
    if not ok:
        raise ValueError(message)


def fingerprint(path):
    with path.open("rb") as f:
        return sha256_stream(f)


def sha256_stream(f):
    digest = sha256()
    for chunk in iter(lambda: f.read(1 << 20), b""):
        digest.update(chunk)
    return digest.hexdigest()


def layout(f):
    size = os.fstat(f.fileno()).st_size
    check(size in (504 << 20, 1008 << 20), "expected a J516c 504 or 1008 MiB disk")
    mbr = f.read(512)
    sectors = (size - START) // 512
    heads = 16 if size == 504 << 20 else 32
    check(mbr[510:] == b"\x55\xaa" and mbr[446] == 128 and mbr[450] == 6
          and struct.unpack_from("<II", mbr, 454) == (63, sectors)
          and not any(mbr[462:510]), "expected one active FAT16 partition at LBA 63")
    f.seek(START)
    bpb = f.read(512)
    check(bpb[510:] == b"\x55\xaa" and struct.unpack_from("<HBHBHHBHHHII", bpb, 11)
          == (512, heads, 1, 2, 512, 0, 248, 252, 63, heads, 63, sectors),
          "unexpected FAT geometry")
    fat = f.read(252 * 512)
    check(fat[:4] == b"\xf8\xff\xff\xff" and fat == f.read(len(fat)),
          "dirty or inconsistent FATs, use an offline shutdown copy")
    return size >> 20


def version(data):
    check(data.startswith(b"MZ"), "expected KERNEL32.DLL")
    found = [name for (minor, build), name in VERSIONS.items()
             if struct.pack("<4I", 0xFEEF04BD, 0x10000, 0x40000 + minor, build) in data]
    check(len(found) == 1, "unsupported or ambiguous Win9x kernel version")
    return found[0]


def setting(data, section, key, value):
    # Retain local encoding and unrelated comments. Refuse ambiguous values.
    lines = data.splitlines(keepends=True)
    inside = False
    start = slot = None
    for i, line in enumerate(lines):
        clean = line.split(b";", 1)[0].strip().lower()
        if clean.startswith(b"["):
            inside = clean == section.lower()
            if inside:
                check(start is None, "duplicate INI section")
                start = i + 1
        elif inside and clean.partition(b"=")[0].strip() == key.lower():
            check(slot is None and b"=" in clean, "ambiguous INI entry")
            slot = i
    entry = key + b"=" + value + b"\r\n"
    if slot is not None:
        old = lines[slot].split(b"=", 1)[1].strip()
        check(not old or old.lower() == value.lower(),
              f"preserve existing {key.decode()} value, review before staging")
        lines[slot] = entry
    elif start is not None:
        lines.insert(start, entry)
    else:
        # DOS uses control-Z as an end-of-file marker.
        return data.rstrip(b"\x1a") + b"\r\n" + section + b"\r\n" + entry
    return b"".join(lines)


def palette(ini):
    """Preserve existing boot drivers. Refuse unfamiliar display stacks."""
    blocks = list(re.finditer(rb"(?im)^\[boot\][ \t]*\r?\n((?:[^\[\r\n]*\r?\n)*)", ini))
    check(len(blocks) == 1, "ambiguous boot section")
    block = blocks[0]
    drivers = list(re.finditer(rb"(?im)^[ \t]*drivers[ \t]*=[ \t]*([^\r\n;]+)", block[1]))
    check(len(drivers) == 1, "expected one boot driver list")
    tokens = drivers[0][1].lower().split()
    check(tokens in ([b"mmsystem.dll"], [b"mmsystem.dll", b"power.drv"]),
          "unexpected boot drivers, review before using the palette repair")
    display = re.findall(rb"(?im)^\s*display\.drv\s*=\s*([^;\r\n]+)", block[1])
    check(len(display) <= 1 and all(item.strip().lower() in (b"vga.drv", b"pnpdrvr.drv")
                                    for item in display), "unexpected display driver")
    at = block.start(1) + drivers[0].end(1)
    return ini[:at] + b" G9XPAL.DRV" + ini[at:]


def stage(disk, args):
    spec = str(disk) + "@@" + str(START)
    files = {}

    def read(name):
        return subprocess.check_output(["mtype", "-i", spec, "::" + name])

    def names(directory):
        result = subprocess.check_output(["mdir", "-a", "-b", "-i", spec, "::" + directory])
        return {p.rstrip(b"/").rsplit(b"/", 1)[-1].upper() for p in result.splitlines()}

    def write(name, data, replace=False):
        cmd = ["mcopy", "-i", spec]
        if replace:
            cmd.append("-o")
        subprocess.run([*cmd, "-", "::" + name], input=data, check=True)
        check(read(name) == data, "readback mismatch for " + name)
        files[name] = sha256(data).hexdigest()

    def disable_logo():
        # The boot bitmap leaves a nonempty DAC. The palette driver must
        # continue to preserve *any* programmed palette, including a theme.
        name = "MSDOS.SYS"
        original = read(name)
        check(re.search(rb"(?im)^\[Options\]\s*$", original), "unrecognized MSDOS.SYS")
        updated = setting(original, b"[Options]", b"Logo", b"0")
        if updated == original:
            return
        attr = ["mattrib", "-i", spec]

        def attributes():
            # mtools can print the archive bit in a separate column from SHR.
            fields = subprocess.check_output([*attr, "::" + name]).split()
            check(fields and fields[-1].upper() in (b"::/MSDOS.SYS", b"::MSDOS.SYS"),
                  "unexpected mattrib output for MSDOS.SYS")
            return b"".join(fields[:-1])

        flags = attributes()
        check(flags in (b"SHR", b"ASHR"), "unexpected MSDOS.SYS attributes")
        subprocess.run([*attr, "-s", "-h", "-r", "::" + name], check=True)
        write(name, updated, True)
        subprocess.run([*attr, "+s", "+h", "+r", "+a" if b"A" in flags else "-a",
                        "::" + name], check=True)
        check(attributes() == flags, "MSDOS.SYS attributes changed")

    with disk.open("rb") as f:
        size = layout(f)
    top = names("/")
    prior = {}
    if args.previous:
        receipt = json.loads(args.previous.read_text())
        # Receipts predating multi-board support were exclusively J516c.
        prior_device = receipt.get("device")
        if "device" not in receipt:
            check(args.device["target"] == "j516c", "legacy receipt requires J516c")
        else:
            check(isinstance(prior_device, dict) and all(
                prior_device.get(k) == args.device[k] for k in ("target", "soc", "board_id", "model")
            ), "staging receipt belongs to a different device")
        check(b"G9X" in top and receipt["disk_mib"] == size, "wrong staging receipt")
        prior = {name: digest for name, digest in receipt["files"].items()
                 if name.startswith("G9X/")}
        check(prior and set(prior) <= {"G9X/" + name for name in FILES},
              "unknown files in staging receipt")
        for name, digest in prior.items():
            check(sha256(read(name)).hexdigest() == digest, "changed file: " + name)
        for name in names("G9X/"):
            if name in {n.encode() for n in FILES}:
                check("G9X/" + name.decode() in prior, "unexpected file in G9X")
    else:
        check(b"G9X" not in top, "G9X exists, supply the previous staging receipt")
    system = "WINDOWS/SYSTEM/"
    if args.setup:
        check(size == 1008 and b"WINDOWS" not in top, "expected an uninstalled 1008 MiB seed")
        folder = "WIN9X" if args.setup == "me" else "WIN98"
        check({b"SETUP.EXE", b"PRECOPY1.CAB"} <= names(folder + "/"),
              "missing local Setup source")
        guest = "setup-" + args.setup
    else:
        guest = version(read(system + "KERNEL32.DLL"))
        check((guest == "95osr2") == (size == 504), "firmware profile and OS disagree")
        if prior:
            check(receipt["profile"] in (guest, "setup-" + guest),
                  "installed OS and previous staging receipt disagree")
        ini = read("WINDOWS/SYSTEM.INI")
        check(not re.search(rb"(?im)^\s*(MaxPhysPage|MinFileCache)\s*=", ini),
              "review existing memory settings")
        ini = setting(ini, b"[vcache]", b"MaxFileCache", b"32768")
        if args.vga_palette:
            check(b"G9XPAL.DRV" not in names(system), "palette driver already present")
            ini = palette(ini)
            disable_logo()
            write(system + "G9XPAL.DRV", (ROOT / "build/G9XPAL.DRV").read_bytes())
        write("WINDOWS/SYSTEM.INI", ini, True)
        if not args.manual:
            win = setting(read("WINDOWS/WIN.INI"), b"[windows]", b"run", b"C:\\G9X\\G9START.EXE")
            write("WINDOWS/WIN.INI", win, True)
        # Retail Setup can leave an empty section in place of the staged
        # J516c identity. Match the whole stub so existing OEM data survives.
        info = system + "OEMINFO.INI"
        present = b"OEMINFO.INI" in names(system)
        if not present or (guest in ("98se", "me") and
                           read(info) == b"[Support Information]\r\n\r\n"):
            oem = (ROOT / "tools" / args.device["target"] / "oeminfo.ini").read_text(encoding="ascii")
            oem = oem.replace("Windows 95 OSR2", {"98": "Windows 98", "98se": "Windows 98 SE",
                              "me": "Windows Me", "95osr2": "Windows 95 OSR2"}[guest])
            write(info, oem.replace("\n", "\r\n").encode("ascii") + b"\x1a", present)

    if not prior:
        subprocess.run(["mmd", "-i", spec, "::G9X"], check=True)
    for name in FILES:
        data = (ROOT / "build" / name).read_bytes()
        check(data and (not name.endswith(".EXE") or data[:2] == b"MZ"), "bad " + name)
        write("G9X/" + name, data, "G9X/" + name in prior)
    with disk.open("rb") as f:
        layout(f)
    return dict(profile=guest, device=args.device, disk_mib=size, files=files,
                startup="manual" if args.setup or args.manual else "WIN.INI")


def main():
    from devices import require_backend, resolve, selection
    parser = argparse.ArgumentParser(description=__doc__)
    selection(parser)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--setup", choices=("98", "98se", "me"),
                      help="copy tools only to a DOS disk containing local Setup CABs")
    mode.add_argument("--manual", action="store_true", help="preserve Windows startup")
    parser.add_argument("--previous", type=Path,
                        help="prior staging JSON to verify installed files before updating them")
    parser.add_argument("--vga-palette", action="store_true",
                        help="disable the boot logo and repair Mode 12h colors on AuroraCsm")
    args = parser.parse_args()
    try:
        args.device = resolve(args, legacy=True)
        require_backend(args.device, "desktop")
    except ValueError as exc:
        parser.error(str(exc))
    if args.vga_palette and args.setup:
        parser.error("--vga-palette requires a Windows installation")
    if args.previous and args.setup:
        parser.error("--previous expects an installed Windows disk")
    os.umask(0o077)
    check(not os.path.lexists(args.output), "output already exists")
    check(not args.output.resolve().is_relative_to(ROOT), "choose private output outside Git")
    check(stat.S_ISREG(args.source.lstat().st_mode), "expected a regular offline disk")
    with tempfile.TemporaryDirectory(dir=args.output.parent) as tmp:
        disk = Path(tmp) / "scratch.hdd"
        with os.fdopen(os.open(args.source, os.O_RDONLY | os.O_NOFOLLOW), "rb") as src:
            check(stat.S_ISREG(os.fstat(src.fileno()).st_mode), "expected regular source")
            layout(src)
            src.seek(0)
            with disk.open("xb") as dest:
                shutil.copyfileobj(src, dest, length=1 << 20)
        before = fingerprint(disk)
        report = stage(disk, args)
        check(fingerprint(args.source) == before, "source changed during staging")
        report.update(source_sha256=before, disk_sha256=fingerprint(disk))
        disk.chmod(0o400)
        os.link(disk, args.output)
    print(json.dumps(report, sort_keys=True, indent=2))


if __name__ == "__main__":
    main()
