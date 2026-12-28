"""Create a reproducible, guest-only Glass9x archive using an explicit file list."""
import argparse
import json
from hashlib import sha256
from pathlib import Path
import zipfile

from devices import require_backend, resolve, selection
from stage import ROOT, FILES, fingerprint


def package(device, *, graphics=False, extended=False, inventory=False):
    if inventory:
        names = ("G9XBUS.EXE", "G9XUSB.EXE")
        files = {"G9X/" + name: (ROOT / "build" / name).read_bytes() for name in names}
        readme = Path(__file__).with_name("INVENTORY.TXT")
        target = ROOT / "build" / f"Glass9x-{device['target']}-inventory.zip"
    elif graphics or extended:
        require_backend(device, "graphics")
        directory = ROOT / "drivers/graphics/build"
        from lab.graphics_disk import APPLICATIONS, EXTENDED, LIBRARIES
        names = LIBRARIES + APPLICATIONS + (EXTENDED if extended else ())
        files = {"G9X/" + name: (directory / name).read_bytes() for name in names}
        readme = ROOT / "drivers/graphics/LAB.TXT"
        profile = "Lab-Extended" if extended else "Lab"
        target = ROOT / "build" / f"Glass9x-G9R1-{profile}.zip"
    else:
        require_backend(device, "desktop")
        files = {"G9X/" + name: (ROOT / "build" / name).read_bytes() for name in FILES}
        files["VGA/G9XPAL.DRV"] = (ROOT / "build/G9XPAL.DRV").read_bytes()
        readme = Path(__file__).with_name("PACKAGE.TXT")
        target = ROOT / "build/Glass9x-J516c.zip"
    files["TARGET.JSN"] = (json.dumps(device, indent=2, sort_keys=True) + "\r\n").encode("ascii")
    files["README.TXT"] = readme.read_text("ascii").replace("\n", "\r\n").encode("ascii")
    files["SHA256.TXT"] = "".join(f"{sha256(data).hexdigest()}  {name}\r\n"
                                  for name, data in sorted(files.items())).encode("ascii")
    target.parent.mkdir(exist_ok=True)
    with zipfile.ZipFile(target, "w") as archive:
        for name, blob in sorted(files.items()):
            archive.writestr(zipfile.ZipInfo(name), blob, compress_type=zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(target) as archive:
        if set(archive.namelist()) != set(files) or any(archive.read(k) != v for k, v in files.items()):
            raise ValueError("archive readback failed")
    print(f"{fingerprint(target)}  {target.name}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    selection(parser)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--graphics", action="store_true", help="package only the G9R1 lab clients")
    modes.add_argument("--graphics-extended", action="store_true",
                       help="include the optional compatibility and fullscreen clients")
    modes.add_argument("--inventory", action="store_true", help="only read-only PCI and USB probes")
    args = parser.parse_args()
    try:
        device = resolve(args, legacy=not args.inventory)
        package(device, graphics=args.graphics, extended=args.graphics_extended,
                inventory=args.inventory)
    except ValueError as exc:
        parser.error(str(exc))
