"""Create a reproducible, guest-only Glass9x archive using an explicit file list."""
from hashlib import sha256
from pathlib import Path
import zipfile

from stage import ROOT, FILES, fingerprint


def package():
    files = {"G9X/" + name: (ROOT / "build" / name).read_bytes() for name in FILES}
    files["VGA/G9XPAL.DRV"] = (ROOT / "build/G9XPAL.DRV").read_bytes()
    files["README.TXT"] = (Path(__file__).with_name("PACKAGE.TXT").read_text("ascii")
                           .replace("\n", "\r\n").encode("ascii"))
    files["SHA256.TXT"] = "".join(f"{sha256(data).hexdigest()}  {name}\r\n"
                                  for name, data in sorted(files.items())).encode("ascii")
    target = ROOT / "build/Glass9x-J516c.zip"
    with zipfile.ZipFile(target, "w") as archive:
        for name, blob in sorted(files.items()):
            archive.writestr(zipfile.ZipInfo(name), blob, compress_type=zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(target) as archive:
        if set(archive.namelist()) != set(files) or any(archive.read(k) != v for k, v in files.items()):
            raise ValueError("archive readback failed")
    print(f"{fingerprint(target)}  {target.name}")


if __name__ == "__main__":
    package()
