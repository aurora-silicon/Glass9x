"""Compose a J516c desktop overlay from the public Mu export and local build inputs."""
import argparse
import runpy
import os
from pathlib import Path
import subprocess
import sys

from volatile import CSM, TOOLS, verify

HERE = Path(__file__).resolve().parent
WIN95 = HERE.parent / "win95"
GRAPHICS = HERE.parents[1] / "drivers/graphics"
PANEL = GRAPHICS.parent / "display/panel"


def run(script, *args, **kwargs):
    subprocess.run([sys.executable, "-B", script, *args], check=True, **kwargs)


def compose(args):
    source = args.source.resolve()
    out = args.out.resolve()
    inputs = (source, args.radio.resolve(), args.glass.resolve(), HERE.parents[1])
    if out.exists() or any(out.is_relative_to(d) for d in inputs):
        raise ValueError("use a new output directory outside the inputs")
    verify(source, args.guest)
    services = source / TOOLS
    csm = source / CSM
    out.mkdir(mode=0o700)
    run(WIN95 / "radio/build.py", args.glass, args.radio, out / "wireless",
        "--guest", args.guest, "--target", "j516c", "--csm", csm, "--autojoin")
    run(services / "graphics/overlay.py", out / "wireless/overlay", out / "graphics",
        "--core", GRAPHICS,
        "--stream-cpu", csm / "AuroraCsmCpu.c")
    run(GRAPHICS / "agx/firmware/attach.py", out / "graphics", args.gpu, out / "agx",
        *(["--compare"] if args.compare else []))
    host = out / "agx/AuroraCsmUefiHost.c"
    run(services / "patch_cooling.py", host)
    run(WIN95 / "csm_ram.py", host, out / "ram.c")
    host.write_bytes((out / "ram.c").read_bytes())
    configure = runpy.run_path(str(services / "services.py"))["configure"]
    configure(host, offline=args.offline, pcnet=args.offline_pcnet,
              jit=False, render=False)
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
