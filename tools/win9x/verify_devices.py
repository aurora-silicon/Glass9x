# SPDX-License-Identifier: MIT
"""Verify board routing and the contents of real guest ZIPs. Run after make win9x."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BUILD = ROOT / "build"


def run(script, *args, reject=None):
    env = os.environ.copy()
    env.pop("GLASS9X_TARGET", None)
    cmd = [sys.executable, "-B", HERE / script, *args]
    proc = subprocess.run(cmd, capture_output=True, text=True, env=env)
    if reject:
        if proc.returncode != 2 or reject not in proc.stderr:
            raise RuntimeError(f"expected refusal: {cmd} {proc.stderr}")
    elif proc.returncode:
        raise RuntimeError(f"{cmd}: {proc.stderr}")
    return proc.stdout


def verify_inventory(name):
    archive = BUILD / f"Glass9x-{name}-inventory.zip"
    with zipfile.ZipFile(archive) as z:
        probes = ["G9XBUS.EXE", "G9XUSB.EXE"]
        files = ["TARGET.JSN", "README.TXT", "SHA256.TXT"] + ["G9X/" + p for p in probes]
        if sorted(z.namelist()) != sorted(files) or json.loads(z.read("TARGET.JSN"))["target"] != name:
            raise ValueError(f"{name}: incorrect inventory contents")
        for probe in probes:
            if z.read("G9X/" + probe) != (BUILD / probe).read_bytes():
                raise ValueError(f"{name}: guest binary diverged")
        files.remove("SHA256.TXT")
        expected = "".join(f"{sha256(z.read(f)).hexdigest()}  {f}\r\n" for f in sorted(files))
        if z.read("SHA256.TXT") != expected.encode("ascii"):
            raise ValueError(f"{name}: checksum mismatch")
    return sha256(archive.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("collection", type=Path)
    parser.add_argument("glass", type=Path)
    args = parser.parse_args()
    result = json.loads(run("import_adts.py", args.collection, args.glass))
    catalog = json.loads(run("devices.py", "--list"))
    inventory = {}
    live = []
    with tempfile.TemporaryDirectory() as tmp:
        sample = Path(tmp) / "tree.txt"
        for name, row in catalog["targets"].items():
            for kind in ("live", "extracted"):
                for version in row[kind]:
                    path = f"{kind}/{version}/{row['soc']}-{name}.txt"
                    blob = subprocess.check_output(
                        ["git", "-C", args.collection, "show", catalog["revision"] + ":" + path])
                    sample.write_bytes(blob)
                    run("package.py", "--inventory", "--adt", sample)
                    verify_inventory(name)
                    with zipfile.ZipFile(BUILD / f"Glass9x-{name}-inventory.zip") as z:
                        receipt = json.loads(z.read("TARGET.JSN"))
                    if receipt["adt_sha256"] != sha256(blob).hexdigest() or receipt["adt_kind"] != kind:
                        raise ValueError(f"{path}: incorrect ADT receipt")
                    if kind == "extracted" and name == "j516c":
                        run("package.py", "--adt", sample, reject="restore-image")
            if row["live"]:
                pair = ["--chip-id", "0x" + row["soc"][1:], "--board-id", str(row["board_id"])]
                if json.loads(run("devices.py", *pair))["target"] != name:
                    raise ValueError(f"{name}: incorrect live pair")
                live.append(name)
            run("package.py", "--inventory", "--target", name)
            inventory[name] = verify_inventory(name)
            for alias in [name.upper(), *row.get("aliases", [])]:
                run("package.py", "--inventory", "--target", alias)
                if verify_inventory(name) != inventory[name]:
                    raise ValueError(f"{name}: unstable inventory")
            if not (ROOT / "targets" / name / "target.json").exists():
                for flags in ([], ["--graphics"]):
                    run("package.py", "--target", name, *flags, reject="no qualified")
        run("package.py", "--inventory", "--adt", sample, "--target", "j516c", reject="target mismatch")
        sample.write_bytes(sample.read_bytes() + b"\n")
        run("package.py", "--inventory", "--adt", sample, reject="unknown ADT")
        run("package.py", "--inventory", reject="known target")
        run("package.py", "--target", "../j516c", reject="known target")
        run("devices.py", "--chip-id", "0x6031", "--board-id", "0x0", reject="conflicting live")
        run("devices.py", "--chip-id", "0x6031", reject="supply both")
    result.update(inventory_sha256=inventory, live_targets=live, glass_revision=catalog["glass_revision"])
    print(json.dumps(result, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
