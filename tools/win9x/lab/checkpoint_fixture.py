"""Generate two known synthetic offline disks for checkpoint testing. Never take a seed."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile

SIZE = 504 << 20
SECTORS = (2047, 2048, SIZE // 512 - 1)


def generate(out):
    out.mkdir(mode=0o700)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        sector = Path(tmp) / "boot.bin"
        subprocess.run(["nasm", "-f", "bin", "-o", sector,
                        Path(__file__).with_name("checkpoint.asm")], check=True)
        code = sector.read_bytes()
    if len(code) != 512 or code[-2:] != b"\x55\xaa":
        raise ValueError("bad test MBR")
    # The checkpoint tool requires both copies of a clean FAT16 allocation
    # table. The three test sectors are in otherwise unused space.
    bpb = bytearray(512)
    bpb[:11] = b"\xeb\xfe\x90GLASS9X "
    struct.pack_into("<HBHBHHBHHHII", bpb, 11, 512, 16, 1, 2, 512, 0, 248,
                     252, 63, 16, 63, SIZE // 512 - 63)
    bpb[36:62] = b"\x80\0\x29\x01\0\0\0NO NAME    FAT16   "
    bpb[510:] = b"\x55\xaa"
    hashes = {}
    for name in ("blank.hdd", "expected.hdd"):
        disk = out / name
        with disk.open("x+b") as f:
            f.write(code)
            f.seek(63 * 512)
            f.write(bpb)
            for fat in (64, 64 + 252):
                f.seek(fat * 512)
                f.write(b"\xf8\xff\xff\xff")
            f.truncate(SIZE)
            if name == "expected.hdd":
                for lba in SECTORS:
                    f.seek(lba * 512)
                    f.write(b"\x50\x9a" * 256)
            f.seek(0)
            hashes[name] = hashlib.file_digest(f, "sha256").hexdigest()
        disk.chmod(0o400)
    (out / "fixture.json").write_text(json.dumps(hashes, indent=2) + "\n")


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    generate(args.out.resolve())
