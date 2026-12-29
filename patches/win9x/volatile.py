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
PIN = "f868b59b1eaf0139c66b9bb896fa5cf1a0cae5de"
RECEIPTS = {
    "win95": "938bef554de94c78d106bb52620131d0ac73350a5440083a4f94ea5c6287fdd5",
    "win98": "c70078ab0c536f9bee82346afcccd5fa1f6ad02f29550a71c071ddef5fd24376",
    "winme": "44767f82f6b5b5631e6b5aac61dc2db683a247a493800febf7eec4589baa122b"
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
