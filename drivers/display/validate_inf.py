#!/usr/bin/env python3
"""Check the optional device binding against the user's actual Windows 95 VGA INF."""
import argparse
from pathlib import Path
import re
import subprocess


def require(ok, reason):
    if not ok:
        raise SystemExit(reason)


def sections(raw):
    result = {}
    current = []
    for line in raw.decode("latin-1").splitlines():
        line = line.partition(";")[0].strip().lower()
        if line.startswith("[") and line.endswith("]"):
            current = result.setdefault(line[1:-1], [])
        elif line:
            current.append(line)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--guest-image", required=True, help="mtools spec, e.g. win95.hdd@@32256")
    image = parser.parse_args().guest_image
    raw = Path(__file__).with_name("g9xdisp.inf").read_bytes()
    require(raw.isascii() and not re.search(rb"(?<!\r)\n|\r(?!\n)", raw), "Use ASCII and CRLF")
    inf = sections(raw)
    base = sections(subprocess.check_output(["mtype", "-i", image, "::WINDOWS/INF/MSDISP.INF"]))
    hwid = r"pci\ven_1234&dev_1111"
    require(len(inf["aurora.mfg"]) == 1 and
            inf["aurora.mfg"][0].partition("=")[2].strip() == "auroravga, " + hwid,
            "Expected a single explicit AuroraCsm VGA match")
    require(not any(hwid in line for lines in base.values() for line in lines),
            "The guest already has an exact match")
    require(inf["auroravga"] == ["delreg=auroravga.delreg", "addreg=auroravga.addreg"],
            "Only device registry changes are expected")
    require(inf["auroravga.posdup"] == base["vga.posdup"], "Legacy duplicate ID differs")
    local = [s for s in base["prev.delreg"] if s.startswith("hkr,")]
    require(local and inf["auroravga.delreg"] == local, "Cleanup must stay on this device")
    color = [s for s in base["vga.addreg"] if not s.startswith('hkr,"modes\\1\\')]
    require(color and inf["auroravga.addreg"] == color, "Mismatch with inbox color VGA settings")
    require("vga.drv" in base["vga.copy"], "Missing VGA.DRV in guest VGA install section")
    print("PASS Windows 95 inbox VGA binding, 16 colors, device-local registry entries")


if __name__ == "__main__":
    main()
