"""Prepare the standard-import graphics experiment on a new Win9x lab disk.

The system profile tests global DLL resolution on a disposable copy only.
This is an API subset, not a production replacement for the Microsoft runtime.
Never write the source or copy these experimental DLLs onto an installed OS.
"""

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from stage import ROOT, START, check, fingerprint, layout, version

LIBRARIES = ("OPENGL32.DLL", "DDRAW.DLL", "G9XGPU.DLL", "G9XD3D.DLL", "G9XGL.DLL")
EXTENDED = ("G9EXT.EXE", "DDFSTEST.EXE")
APPLICATIONS = (
    "G9XGFX.EXE",
    "GLDEMO.EXE",
    "DXDEMO.EXE",
    "G9PIPE.EXE",
    "GLTEST.EXE",
    "DDTEST.EXE",
    "DXTEST.EXE",
    "GLGAME.EXE",
    "DXGAME.EXE",
    "QUALITY.EXE",
)


def prepare(source, output, system=False, extended=False):
    check(
        source.is_file() and not source.is_symlink(),
        "require an offline regular disk image",
    )
    check(not output.exists() and not output.is_symlink(), "output must be a new file")
    check(
        not output.resolve().is_relative_to(ROOT), "keep Windows media outside Glass9x"
    )
    build = ROOT / "drivers/graphics/build"
    original = fingerprint(source)
    with tempfile.TemporaryDirectory(dir=output.parent) as scratch:
        disk = Path(scratch) / "copy.hdd"
        shutil.copyfile(source, disk)
        disk.chmod(0o600)
        check(fingerprint(disk) == original, "source changed during copy")
        with disk.open("rb") as f:
            size = layout(f)

        def run(cmd, *args):
            return subprocess.check_output([cmd, "-i", f"{disk}@@{START}", *args])

        edition = version(run("mtype", "::WINDOWS/SYSTEM/KERNEL32.DLL"))
        names = set(run("mdir", "-a", "-b", "::G9X/").upper().splitlines())
        check(b"::/G9X/G9START.EXE" in names, "expected a staged Glass9x lab disk")
        files = {}
        optional = EXTENDED if extended else ()
        for name in (*LIBRARIES, *APPLICATIONS, *optional):
            src = build / name
            check(src.is_file() and not src.is_symlink(), f"build {name} first")
            directory = "WINDOWS/SYSTEM" if system and name in LIBRARIES else "G9X"
            if system and name in LIBRARIES and f"::/G9X/{name}".encode() in names:
                # An app-local DLL could mask a failure of system resolution.
                run("mdel", f"::G9X/{name}")
            dest = f"{directory}/{name}"
            run("mcopy", "-o", src, "::" + dest)
            check(
                run("mtype", "::" + dest) == src.read_bytes(),
                f"readback failed for {name}",
            )
            files[dest] = fingerprint(src)
        if system:
            check(
                not any(
                    line.upper().endswith(b".DLL")
                    and line.rsplit(b"/", 1)[-1].upper().decode("ascii", "replace")
                    in LIBRARIES
                    for line in run("mdir", "-a", "-b", "::G9X/").splitlines()
                ),
                "unexpected app-local DLL",
            )
        with disk.open("rb") as f:
            check(layout(f) == size, "changed geometry")
        check(fingerprint(source) == original, "source changed during staging")
        disk.chmod(0o400)
        result = dict(
            edition=edition,
            scope="system-lab" if system else "app-local",
            source=original,
            image=fingerprint(disk),
            files=files,
        )
        os.link(disk, output)
        return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument(
        "--system-lab",
        action="store_true",
        help="replace OpenGL and DirectDraw in the throwaway copy only",
    )
    parser.add_argument("--extended", action="store_true",
                        help="include G9EXT and the fullscreen recovery probe")
    args = parser.parse_args()
    print(json.dumps(prepare(args.source, args.output, args.system_lab, args.extended), indent=2))
