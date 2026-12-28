"""Check compiled Glass9x imports and the PCnet binding against a local Setup source."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

import pefile
from stage import FILES, ROOT, check, fingerprint, version

DLLS = ("advapi32.dll", "kernel32.dll", "user32.dll", "shell32.dll", "gdi32.dll",
        "comctl32.dll")


def extract(source, names, out):
    # Each spanning set must be read starting at a CAB in the right set.
    missing = set(names)
    for cab in sorted(source.iterdir(), key=lambda f: f.name.lower()):
        if cab.suffix.lower() != ".cab":
            continue
        listing = subprocess.run(["7z", "l", "-ba", cab], stdout=subprocess.PIPE,
                                 stderr=subprocess.DEVNULL, check=False).stdout.lower()
        if not any(name.encode("ascii") in listing for name in missing):
            continue
        subprocess.run(["7z", "e", "-ssc-", "-y", "-o" + str(out), cab, *sorted(missing)],
                       check=True, stdout=subprocess.DEVNULL)
        missing -= {f.name.lower() for f in out.iterdir()}
        if not missing:
            return {p.name.lower(): p for p in out.iterdir()}
    raise ValueError("missing Setup files " + ", ".join(sorted(missing)))


def check_source(source, out):
    files = extract(source, (*DLLS, "netamd.inf"), out)
    os_build = version(files["kernel32.dll"].read_bytes())
    check(os_build in ("98", "98se", "me"), "expected Windows 98 or Me")
    inf = files["netamd.inf"].read_bytes().lower()
    # Follow the generic PCI model, not a subsystem-specific OEM entry.
    text = re.sub(rb";[^\r\n]*", b"", inf).replace(b"\r", b"")
    check(re.search(rb"^\s*%[^%\n]+%\s*=\s*pcipcnet\.ndi,\s*pci\\ven_1022&dev_2000[ \t]*$", text, re.M),
          "AMD INF lacks the generic PCnet PCI model")
    sections = {}
    for match in re.finditer(rb"^\[([^\]\n]+)\]([^\[]*)", text, re.M):
        sections[match[1]] = re.sub(rb"[ \t]", b"", match[2])
    install = sections[b"pcipcnet.ndi"]
    if os_build == "me":
        check(b"copyfiles=pcntn5m.copyfiles" in install and
              b"pcntn5m.sys" in sections[b"pcntn5m.copyfiles"], "missing Me PCnet binding")
        name = "pcntn5m.sys"
    else:
        check(b"pcnet.ndi.reg" in install and
              b"devicevxds,,pcntn4m.sys" in sections[b"pcnet.ndi.reg"],
              "missing 98 PCnet binding")
        name = "pcntn4m.sys"
    files.update(extract(source, (name,), out))
    exports = {}
    for dll in DLLS:
        with pefile.PE(str(files[dll]), fast_load=True) as lib:
            lib.parse_data_directories(directories=[0])
            exports[dll] = {s.name for s in lib.DIRECTORY_ENTRY_EXPORT.symbols if s.name}
    report = {"guest": os_build, "miniport": name, "guest_inputs": {},
              "applications": {}, "total_imports": 0}
    for file, path in files.items():
        report["guest_inputs"][file] = fingerprint(path)
    for app in FILES:
        if not app.endswith(".EXE"):
            continue
        path = ROOT / "build" / app
        with pefile.PE(str(path), fast_load=True) as exe:
            exe.parse_data_directories(directories=[1])
            check(exe.FILE_HEADER.Machine == 0x14c and exe.OPTIONAL_HEADER.Magic == 0x10b,
                  "expected i386 PE32 " + app)
            count = 0
            for library in exe.DIRECTORY_ENTRY_IMPORT:
                dll = library.dll.decode("ascii").lower()
                for symbol in library.imports:
                    check(symbol.name in exports.get(dll, ()), f"{app}: missing {dll} {symbol.name}")
                    count += 1
            report["applications"][app] = {"sha256": fingerprint(path), "imports": count}
            report["total_imports"] += count
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="WIN98 or WIN9X directory containing the Setup CABs")
    args = parser.parse_args()
    os.umask(0o077)
    with tempfile.TemporaryDirectory() as tmp:
        print(json.dumps(check_source(args.source.resolve(), Path(tmp)), indent=2, sort_keys=True))
