"""Attach the J516c G15C BSP and library to a private G9R1 CSM overlay."""

from pathlib import Path
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[3] / "tools/win9x"))
from devices import backend_args



def replace(body, anchor, replacement):
    if body.count(anchor) != 1:
        raise ValueError("incompatible G9R1 overlay near " + anchor[:50])
    return body.replace(anchor, replacement)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("overlay", type=Path)
    p.add_argument("library", type=Path)
    p.add_argument("output", type=Path)
    p.add_argument("--probe", action="store_true")
    p.add_argument("--compare", action="store_true")
    args = backend_args(p, "graphics")
    src = args.overlay.resolve()
    dest = args.output.resolve()
    if dest.exists() or dest.is_relative_to(src) or dest.is_relative_to(HERE.parents[3]):
        p.error("choose a new output directory outside the input and Glass9x")
    if args.compare and args.probe:
        p.error("boot probe does not render")
    receipt = args.library.with_name("gpu.json")
    if receipt.is_file():
        build = json.loads(receipt.read_bytes())
        if (
            build["probe"] != args.probe
            or build["library"] != hashlib.sha256(args.library.read_bytes()).hexdigest()
        ):
            p.error("GPU archive and mode must match the build receipt")
    if any(q.is_symlink() for q in src.rglob("*")):
        p.error("refusing links inside the overlay")
    hdr = (src / "AuroraCsmMachine.h").read_text()
    if "G9Surface G9;" not in hdr:
        p.error("apply graphics/overlay.py first")
    host = (src / "AuroraCsmUefiHost.c").read_text()
    hook = '#include "G9Radio.inc"'
    host = replace(host, hook, hook + "\n" + (HERE / "host.inc").read_text())
    hook = "  G9Startup(H);"
    host = replace(
        host, hook, "  G9GpuStart (H);\n" + ("  g9_hw_stop ();\n" if args.probe else "") + hook
    )
    hook = "  PollLegacyPower (H, NowNs);"
    host = replace(host, hook, hook + "\n  if (G9GpuAdmitted) g9_hw_idle ();")
    # The normal GCD guard does not cover T6031 at 0x408000000. The fallback
    # descriptor walk can include that window, so split at the GPU boundary.
    # Preserve the coarse-window and active-device checks. Apply the guard
    # to the portions on either side of the live GPU window separately.
    begin = "          if (!EFI_ERROR (CpuArch->SetMemoryAttributes (\n                                     CpuArch, GBase, GLen,"
    end = "            GuardedCount++;\n          }"
    start = host.index(begin)
    block = host[start : host.index(end, start) + len(end)]
    guard = "\n".join("  " + line for line in block.splitlines())
    host = replace(
        host,
        block,
        """          UINT64 End = REnd;
          UINT64 Start = GBase;
          BOOLEAN Split = G9GpuAdmitted && Start < 0x40a46c000ULL && End > 0x408000000ULL;
          for (UINTN Part = 0; Part <= (UINTN)Split && GuardedCount < 32u; ++Part) {
            GBase = Part == 0 ? Start : 0x40a46c000ULL;
            REnd = (Split && Part == 0) ? 0x408000000ULL : End;
            if (GBase >= REnd) continue;
            GLen = REnd - GBase;
"""
        + guard
        + "\n          }",
    )
    for indent in ("    ", "  "):
        hook = "\n" + indent + "CloseLegacyPower (H);"
        host = replace(host, hook, "\n" + indent + "g9_hw_stop ();" + hook)
    # A failed checkpoint parks forever and bypasses normal teardown.
    # Keep the GPU running through successful in-guest restarts and the
    # final framebuffer present on ordinary shutdown.
    park = "\n        for (;;) CpuPause ();"
    host = replace(host, park, "\n        g9_hw_stop ();" + park)
    dev = (src / "AuroraCsmDevices.c").read_text()
    if not args.probe:
        reference = (HERE.parents[1] / "raster.h").read_text()
        shim = (HERE / "draw.h").read_text()
        if args.compare:
            shim = (
                "#define G9Raster G9Reference\n"
                + reference
                + "\n#undef G9Raster\n#define G9_VERIFY_PIXELS 1\n"
                + shim
            )
        dev = replace(dev, reference, shim)
        # Expand planar mode 12 in one GPU dispatch. Retain the original VGA
        # console if the GPU is unavailable. A draw failure remains fatal to
        # the graphics qualification checker. No readback leaves the device.
        start = "      for (CSM_U32 Y = 0; Y < 480u; Y++) {"
        present = "      M->Host.PresentFb (M->Host.Ctx, Dst, 640u, 480u, 640u);"
        before = """      extern int g9_hw_desktop(const unsigned char *, const unsigned *, unsigned *, int);
"""
        if args.compare:
            dev = replace(dev, present, before +
                "      g9_hw_desktop(M->Vram, Pal16, Dst, 1);\n" + present)
        else:
            dev = replace(dev, start, before +
                "      if (!g9_hw_desktop(M->Vram, Pal16, Dst, 0))\n" + start)
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        work = Path(tmp) / "overlay"
        shutil.copytree(src, work)
        (work / "AuroraCsmUefiHost.c").write_text(host)
        (work / "AuroraCsmDevices.c").write_text(dev)
        # Keep the Mu source manifest unchanged. Only replace the aggregate
        # link archive in this private copy, using the original radio objects.
        subprocess.run(
            [
                os.environ.get("LLVM_LIB", "llvm-lib"),
                "/out:" + str(work / "G9Wifi.lib"),
                str(src / "G9Wifi.lib"),
                str(args.library.resolve()),
            ],
            check=True,
        )
        work.rename(dest)


if __name__ == "__main__":
    main()
