"""Export and authenticate Mu's opt-in desktop profile before loading any tools."""
import argparse
from hashlib import sha256
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile

HERE = Path(__file__).resolve().parent
PIN = "bfcc66a7c7e310ee66ebb27dbb039bea4c8b48d6"
RECEIPTS = {
    "win95": "511cd1f95a018de3082383fbee3d37a52ac3ff53ad4aa06e004a3f7c517c4d49",
    "win98": "07d5eb3328b289670ac0896c573f9126e9bcf7f9741e1a8ab241f8096e2ae4bf",
    "winme": "e604808942e9f91aa05a0423660bf5165dcd4172ab3ed98286bda1bbcf4e4763"
}
PKG = Path("Silicon/Apple/AppleSiliconPkg")
CSM = PKG / "Application/AuroraCsm"
TOOLS = Path("Tools/LegacyCsm")
INPUTS = (CSM, PKG / "Application/AuroraBios/AuroraMtpInput.c",
          PKG / "Library/DeviceBootManagerLib/DeviceBootManagerLib.c", TOOLS)


def verify(source, guest):
    # An editable source.json by itself cannot authenticate executable helpers.
    raw = (source / "source.json").read_bytes()
    if sha256(raw).hexdigest() != RECEIPTS[guest]:
        raise ValueError("unexpected Mu export, guest or revision")
    info = json.loads(raw)
    if (info["schema"], info["mu"], info["target"], info["guest"]) != (1, PIN, "j516c", guest):
        raise ValueError("wrong firmware profile")
    files = {}
    for entry in sorted(source.rglob("*")):
        if entry.is_symlink() or not (entry.is_file() or entry.is_dir()):
            raise ValueError("unexpected link or special file in Mu export")
        if entry.is_file() and entry != source / "source.json":
            files[str(entry.relative_to(source))] = sha256(entry.read_bytes()).hexdigest()
    if files != info["files"]:
        raise ValueError("modified Mu export")
    return info


def export(mu, out, guest):
    if out.exists() or out.is_symlink() or any(out.is_relative_to(d)
                                               for d in (mu, HERE.parents[1])):
        raise ValueError("select a new private directory outside both repositories")
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        tree = Path(tmp) / "mu"
        tree.mkdir(mode=0o700)
        data = subprocess.check_output(["git", "--no-replace-objects", "-C", mu, "archive",
                                        "--format=tar", PIN, *INPUTS])
        with tarfile.open(fileobj=io.BytesIO(data)) as archive:
            if any(not (item.isfile() or item.isdir()) for item in archive):
                raise ValueError("unexpected link or special file in Mu sources")
            archive.extractall(tree, filter="data")
        subprocess.run([sys.executable, "-B", tree / TOOLS / "export.py", PIN, "j516c", guest],
                       cwd=tree, check=True)
        verify(tree, guest)
        tree.rename(out)


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mu", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--guest", choices=tuple(RECEIPTS), default="win95")
    args = parser.parse_args()
    export(args.mu.resolve(), args.out.resolve(), args.guest)
    print(args.out / CSM)
