"""Compose a J516c desktop overlay from the public Mu export and local build inputs."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

from volatile import CSM, PIN

HERE = Path(__file__).resolve().parent
WIN95 = HERE.parent / "win95"
GRAPHICS = HERE.parents[1] / "drivers/graphics"
PANEL = GRAPHICS.parent / "display/panel"


def run(script, *args, **kwargs):
    subprocess.run([sys.executable, "-B", script, *args], check=True, **kwargs)


def replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError(f"unexpected CSM profile near {old!r}")
    return text.replace(old, new)


def compose(args):
    source = args.source.resolve()
    out = args.out.resolve()
    inputs = (source, args.radio.resolve(), args.glass.resolve(), HERE.parents[1])
    if out.exists() or any(out.is_relative_to(d) for d in inputs):
        raise ValueError("use a new output directory outside the inputs")
    info = json.loads((source / "source.json").read_bytes())
    if info["mu"] != PIN or info["target"] != "j516c":
        raise ValueError("wrong Mu source or board")
    for name, digest in info["files"].items():
        file = source / name
        if not file.resolve().is_relative_to(source) or hashlib.sha256(file.read_bytes()).hexdigest() != digest:
            raise ValueError("modified Mu export")
    csm = source / CSM
    out.mkdir(mode=0o700)
    run(WIN95 / "radio/build.py", args.glass, args.radio, out / "wireless",
        "--guest", args.guest, "--target", "j516c", "--csm", csm, "--autojoin")
    run(GRAPHICS / "overlay.py", out / "wireless/overlay", out / "graphics",
        "--stream-cpu", csm / "AuroraCsmCpu.c")
    run(GRAPHICS / "agx/firmware/attach.py", out / "graphics", args.gpu, out / "agx",
        *(["--compare"] if args.compare else []))
    host = out / "agx/AuroraCsmUefiHost.c"
    run(WIN95 / "cooling/patch_cooling.py", host)
    run(WIN95 / "csm_ram.py", host, out / "ram.c")
    text = (out / "ram.c").read_text()
    # No automatic frame uploads, even during a disk-only recovery test.
    if "STATIC BOOLEAN CaptureOff = TRUE;" not in text or "CaptureOff = FALSE;" in text:
        raise ValueError("automatic frame upload must remain disabled")
    if args.offline:
        text = replace(text, "  G9Startup(H);\n  G9BootJoin(H);",
                       "  (VOID)G9Startup;\n  (VOID)G9BootJoin;")
        if args.offline_pcnet:
            # The Win95 TCP/IP provider needs its bound adapter even for local
            # sockets. Expose the same PCI function with no external transport.
            anchor = "  Ops.HwMmuVecPage    = H->HwMmuVecPage;"
            text = replace(text, anchor, """  // Use Mu's in-memory lab network for DHCP. No boot file, PXE,
  // radio, SNP or host network forwarding. GetOps replaces every callback
  // and sets its own context (never pass that context to UefiGetTicksNs).
  STATIC CSM_PXE_TEST_SERVER OfflineNetwork;
  CsmPxeTestServerInit(&OfflineNetwork, "", NULL, 0);
  CsmPxeTestServerGetOps(&OfflineNetwork, &Ops.Net);
  Ops.UsePcnet = 1;
  Ops.DisableNic = 0;
  Ops.DisablePxe = 1;
""" + anchor)
    host.write_text(text)
    with (out / "panel.json").open("x") as report:
        run(PANEL / "build.py", args.glass, out / "agx", out / "overlay",
            "--target", "j516c", "--csm", csm, "--core", csm / "AuroraCsmCore.c",
            stdout=report)


if __name__ == "__main__":
    os.umask(0o077)
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "glass", "radio", "gpu", "out"):
        p.add_argument(name, type=Path)
    p.add_argument("--guest", required=True, choices=("win95", "win98", "winme"))
    p.add_argument("--compare", action="store_true", help="check AGX output against the reference")
    p.add_argument("--offline", action="store_true", help="omit radio startup and Keychain handoff")
    p.add_argument("--offline-pcnet", action="store_true",
                   help="use only the in-memory PCnet lab network for local Winsock and DHCP")
    args = p.parse_args()
    if args.offline_pcnet and not args.offline:
        p.error("--offline-pcnet requires --offline")
    compose(args)
