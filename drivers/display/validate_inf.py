#!/usr/bin/env python3
"""Validate the Win95-only VGA INF and audit Win95/98/Me guest display state."""
import argparse
import json
import os
from pathlib import Path
import re
import stat
import struct
import subprocess

HWID = r"pci\ven_1234&dev_1111"
PCI_VGA_CC = r"pci\cc_0300"
FAT_PART_TYPES = {0x04, 0x06, 0x0B, 0x0C, 0x0E}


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


def check_inf_self(inf_path):
    raw = inf_path.read_bytes()
    require(raw.isascii() and not re.search(rb"(?<!\r)\n|\r(?!\n)", raw), "Use ASCII and CRLF")
    inf = sections(raw)
    require("aurora.mfg" in inf and len(inf["aurora.mfg"]) == 1 and
            inf["aurora.mfg"][0].partition("=")[2].strip() == "auroravga, " + HWID,
            "Expected a single explicit AuroraCsm VGA match")
    require(inf.get("auroravga") == ["delreg=auroravga.delreg", "addreg=auroravga.addreg"],
            "Only device registry changes are expected")
    require(inf.get("auroravga.posdup") == ["*pnp0900"], "Expected legacy *PNP0900 PosDup")
    delreg = inf.get("auroravga.delreg", [])
    addreg = inf.get("auroravga.addreg", [])
    require(delreg and all(s.startswith("hkr,") for s in delreg),
            "DelReg must stay strictly device-local (HKR)")
    require(addreg and all(s.startswith("hkr,") for s in addreg),
            "AddReg must stay strictly device-local (HKR)")
    require("hkr,default,drv,,vga.drv" in addreg and "hkr,default,vdd,,*vdd" in addreg,
            "Expected inbox VGA.DRV and *vdd bindings")
    return inf


def resolve_image_spec(spec):
    if "@@" in spec:
        return spec
    path = Path(spec)
    st = path.lstat()
    require(stat.S_ISREG(st.st_mode), "Guest image must be a regular file")
    with path.open("rb") as f:
        mbr = f.read(512)
    require(len(mbr) == 512 and mbr[510:] == b"\x55\xaa", "Missing MBR signature (or pass image@@offset)")
    # Detect raw partition boot sector vs MBR partition table.
    bpb_bps = struct.unpack_from("<H", mbr, 11)[0]
    if bpb_bps == 512 and (mbr[54:57] == b"FAT" or mbr[82:85] == b"FAT"):
        return str(path)
    best = None
    for idx in range(4):
        off = 446 + idx * 16
        boot_flag, ptype = mbr[off], mbr[off + 4]
        lba, count = struct.unpack_from("<II", mbr, off + 8)
        if ptype in FAT_PART_TYPES and lba > 0 and count > 0:
            if boot_flag == 0x80:
                best = lba * 512
                break
            if best is None:
                best = lba * 512
    require(best is not None, "No FAT16/FAT32 partition found in MBR (or pass image@@offset)")
    return f"{path}@@{best}"


def mtype_optional(image, member):
    proc = subprocess.run(
        ["mtype", "-i", image, member],
        stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL,
        env=dict(os.environ, MTOOLS_SKIP_CHECK="1"),
    )
    return proc.stdout if proc.returncode == 0 else None


def detect_kernel32_version(k32_bytes):
    sig = struct.pack("<II", 0xFEEF04BD, 0x00010000)
    pos = k32_bytes.find(sig)
    if pos < 0 or pos + 16 > len(k32_bytes):
        return None
    ms, ls = struct.unpack_from("<II", k32_bytes, pos + 8)
    major = (ms >> 16) & 0xFFFF
    minor = ms & 0xFFFF
    build = ls & 0xFFFF
    if (major, minor) == (4, 0):
        edition = "Windows 95 OSR2" if build >= 1111 else "Windows 95"
    elif (major, minor) == (4, 10):
        if build >= 2222:
            edition = "Windows 98 SE"
        elif build >= 1998:
            edition = "Windows 98 FE"
        else:
            edition = "Windows 98"
    elif (major, minor) == (4, 90):
        edition = "Windows Me"
    else:
        edition = "Unknown"
    return {
        "edition": edition,
        "major": major,
        "minor": minor,
        "build": build,
    }


def inspect_system_ini(raw):
    if raw is None:
        return {
            "present": False,
            "display_drv_class": "MISSING",
            "g9xpal_registered": False,
            "boot_drivers_has_mmsystem": False,
            "boot_drivers_has_power": False,
        }
    boot = False
    display_drv = ""
    drivers_val = ""
    for line in raw.decode("latin-1").splitlines():
        s = line.strip()
        if not s or s.startswith(";"):
            continue
        low = s.lower()
        if low.startswith("[") and low.endswith("]"):
            boot = low == "[boot]"
            continue
        if not boot or "=" not in low:
            continue
        key, _, val = low.partition("=")
        key = key.strip()
        val = val.strip()
        if key == "display.drv":
            display_drv = val
        elif key == "drivers":
            drivers_val = val

    if not display_drv:
        disp_class = "MISSING"
    elif "vga.drv" in display_drv:
        disp_class = "VGA_DRV"
    elif "framebuf.drv" in display_drv:
        disp_class = "FRAMEBUF_DRV"
    elif "pnpdrvr.drv" in display_drv:
        disp_class = "PNPDRVR_DRV"
    else:
        disp_class = "CUSTOM"

    tokens = drivers_val.split()
    return {
        "present": True,
        "display_drv_class": disp_class,
        "g9xpal_registered": any(t.endswith("g9xpal.drv") for t in tokens),
        "boot_drivers_has_mmsystem": any(t.endswith("mmsystem.dll") for t in tokens),
        "boot_drivers_has_power": any(t.endswith("power.drv") for t in tokens),
    }


def audit_image(image):
    k32 = mtype_optional(image, "::WINDOWS/SYSTEM/KERNEL32.DLL")
    require(k32 is not None, "Missing ::WINDOWS/SYSTEM/KERNEL32.DLL")
    os_info = detect_kernel32_version(k32)
    require(os_info is not None, "Could not locate VS_FIXEDFILEINFO in KERNEL32.DLL")

    inf_name = "MILLDISP.INF" if os_info["minor"] == 90 else "MSDISP.INF"
    display_raw = mtype_optional(image, "::WINDOWS/INF/" + inf_name)
    display_sec = sections(display_raw) if display_raw is not None else {}
    has_cc0300 = any(PCI_VGA_CC in line for lines in display_sec.values() for line in lines)
    has_1234 = any(HWID in line for lines in display_sec.values() for line in lines)
    has_vga_drv_ref = any("vga.drv" in line for lines in display_sec.values() for line in lines)

    vga_drv = mtype_optional(image, "::WINDOWS/SYSTEM/VGA.DRV")
    sys_ini = inspect_system_ini(mtype_optional(image, "::WINDOWS/SYSTEM.INI"))
    g9xpal_present = mtype_optional(image, "::WINDOWS/SYSTEM/G9XPAL.DRV") is not None
    inf_in_wininf = (
        mtype_optional(image, "::WINDOWS/INF/G9XDISP.INF") is not None
        or mtype_optional(image, "::WINDOWS/INF/OTHER/G9XDISP.INF") is not None
    )

    is_98_or_me = os_info["major"] == 4 and os_info["minor"] >= 10
    hazards = []
    if inf_in_wininf:
        hazards.append("G9XDISP.INF found in WINDOWS/INF (risk of unintended PCI\\VEN_1234&DEV_1111 takeover)")
    # Before PnP, Setup uses VGA.DRV implicitly. Never extend this
    # exception to an unknown display driver or a missing VGA binary.
    setup_vga = (sys_ini["display_drv_class"] == "MISSING" and has_vga_drv_ref
                 and has_cc0300 and vga_drv and vga_drv.startswith(b"MZ")
                 and mtype_optional(image, "::WINDOWS/WININIT.INI") is not None)
    if sys_ini["g9xpal_registered"] and not g9xpal_present:
        hazards.append("Missing registered G9XPAL.DRV")
    if (is_98_or_me and sys_ini["g9xpal_registered"] and not setup_vga
            and sys_ini["display_drv_class"] not in ("VGA_DRV", "PNPDRVR_DRV")):
        hazards.append("G9XPAL.DRV registered in SYSTEM.INI while display.drv is not standard VGA/PnP")

    if is_98_or_me:
        recs = {
            "g9xdisp_inf": f"DO_NOT_INSTALL (95-only INF; use inbox {inf_name} PCI\\CC_0300)",
            "g9xpal_drv": (
                "OPT_IN_ONLY_IF_BLANK_DAC_OBSERVED "
                "(verify unmodified control boot in Mode 12h first; omit if colors are normal or using VBE/LFB)"
            ),
        }
    else:
        recs = {
            "g9xdisp_inf": "OPTIONAL_MANUAL_ONLY_IN_C_G9X (never place in WINDOWS\\INF)",
            "g9xpal_drv": "STAGE_FOR_UNFIXED_DAC_MODE12H",
        }

    return {
        "os": os_info,
        "inbox_display_inf": {
            "name": inf_name,
            "present": display_raw is not None,
            "has_pci_cc_0300": has_cc0300,
            "has_exact_1234_1111": has_1234,
            "references_vga_drv": has_vga_drv_ref,
        },
        "vga_drv_present": bool(vga_drv and vga_drv.startswith(b"MZ")),
        "system_ini": sys_ini,
        "g9xpal_drv_present": g9xpal_present,
        "g9xdisp_inf_in_windows_inf": inf_in_wininf,
        "hazards": hazards,
        "recommendations": recs,
    }, display_sec


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--guest-image", help="mtools spec (image@@offset) or regular FAT16/FAT32 disk image")
    parser.add_argument("--audit", action="store_true",
                        help="audit Win95/98/Me display and palette staging state as JSON (read-only)")
    parser.add_argument("--check-inf", action="store_true",
                        help="self-check g9xdisp.inf syntax and invariants without a guest image")
    args = parser.parse_args()

    inf_path = Path(__file__).with_name("g9xdisp.inf")
    inf = check_inf_self(inf_path)

    if args.check_inf and not args.guest_image:
        print("PASS g9xdisp.inf self-check (ASCII, CRLF, Win95 device-local VGA binding)")
        return

    require(args.guest_image is not None, "Pass --guest-image <spec> or --check-inf")
    image = resolve_image_spec(args.guest_image)
    report, base = audit_image(image)

    if args.audit:
        print(json.dumps(report, indent=2))
        require(not report["hazards"], "Display staging hazard detected: " + "; ".join(report["hazards"]))
        return

    os_info = report["os"]
    if os_info["major"] != 4 or os_info["minor"] != 0:
        cc_note = "already matches PCI\\CC_0300" if report["inbox_display_inf"]["has_pci_cc_0300"] else "differs from Win95"
        raise SystemExit(
            f"REFUSED: {os_info['edition']} ({os_info['major']}.{os_info['minor']}.{os_info['build']}) "
            f"detected. g9xdisp.inf is Windows 95-only and must not take over PCI\\VEN_1234&DEV_1111 "
            f"on Windows 98 FE/SE or Me (guest {report['inbox_display_inf']['name']} {cc_note}). Re-run with --audit to inspect."
        )

    require(not report["g9xdisp_inf_in_windows_inf"],
            "G9XDISP.INF must not be installed in WINDOWS/INF")
    require(report["inbox_display_inf"]["present"], "Missing ::WINDOWS/INF/MSDISP.INF")
    require(not report["inbox_display_inf"]["has_exact_1234_1111"],
            "The guest already has an exact match")
    require(inf["auroravga.posdup"] == base.get("vga.posdup"), "Legacy duplicate ID differs")
    local = [s for s in base.get("prev.delreg", []) if s.startswith("hkr,")]
    require(local and inf["auroravga.delreg"] == local, "Cleanup must stay on this device")
    color = [s for s in base.get("vga.addreg", []) if not s.startswith('hkr,"modes\\1\\')]
    require(color and inf["auroravga.addreg"] == color, "Mismatch with inbox color VGA settings")
    require("vga.drv" in base.get("vga.copy", []), "Missing VGA.DRV in guest VGA install section")
    print(
        f"PASS {os_info['edition']} ({os_info['major']}.{os_info['minor']}.{os_info['build']}) "
        "inbox VGA binding, 16 colors, device-local registry entries"
    )


if __name__ == "__main__":
    main()
