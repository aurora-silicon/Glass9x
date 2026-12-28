"""Bind the freestanding Glass engine, G15C-only shader and polled BSP."""

from pathlib import Path
import argparse
import hashlib
import json
import os
import subprocess
import tempfile

AGX = Path(__file__).resolve().parents[1]


def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def require(value, message):
    if not value:
        raise ValueError(message)


def embed(name, code):
    rows = (",".join(str(b) for b in code[i : i + 24]) for i in range(0, len(code), 24))
    return (
        f"static _Alignas(64) const unsigned char {name}[] = {{\n"
        + ",\n".join(rows)
        + "};\n"
    )


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    for name in ("glass", "engine", "shader", "output"):
        ap.add_argument(name, type=Path)
    ap.add_argument(
        "--probe", action="store_true", help="boot and power down without dispatch"
    )
    args = ap.parse_args()
    out = args.output.resolve()
    require(not out.is_relative_to(AGX.parents[2]), "use a private output directory")
    out.mkdir(parents=True, exist_ok=True)
    require(not (out / "gpu.lib").exists(), "choose an unused output")
    manifest = json.loads((args.engine / "manifest.json").read_bytes())
    lib = args.engine / "lib/G9AgxG15c.lib"
    require(
        digest(lib) == manifest["artifacts"]["lib"]["sha256"], "engine archive changed"
    )
    for source, expected in manifest["upstream"]["referenced_files"].items():
        require(
            digest(args.glass / source) == expected,
            "rebuild engine for this Glass tree",
        )
    arch = manifest["cflags"]
    require("--target=aarch64-windows-msvc" in arch, "wrong engine target")
    cc = os.environ.get("CLANG", "clang")
    llvm = os.environ.get("LLVM_LIB", "llvm-lib")
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        work = Path(tmp)
        inc = [
            AGX / "include/freestanding",
            AGX / "include",
            args.glass / "drivers/AppleAgxWddm/core",
            AGX / "submit",
            AGX / "dispatch",
            work,
        ]
        sources = [AGX / "firmware/platform.c"]
        if args.probe:
            arch += ["-DG9_BOOT_PROBE", "-Wno-unused-but-set-global"]
        else:
            d = json.loads((args.shader / "build.json").read_bytes())
            shader = args.shader / "triangle.code"
            require(
                d["chip"] == "G15C"
                and d["kernel_sha256"] == digest(AGX.parent / "host/triangle.cl")
                and digest(shader) == d["outputs"][shader.name],
                "incompatible kernel",
            )
            # The loader is specialized to this exact kernel's GPR count,
            # constants, workgroup size and entry point. Never silently reuse
            # a descriptor with a different compiler binary.
            outputs = {
                "triangle.code": (
                    "g9_code",
                    "8fb0940d5511bc73f9b897c8b4478a8e83a8f2b24a0e5234814e8e19203dda46",
                ),
                "usc.page": (
                    "g9_usc_page",
                    "cd0ec53481cb7b759debb77a589313a80e8c9df20619c3ff30315b14b86829f1",
                ),
                "loader.bin": (
                    "g9_loader",
                    "58718d6d871b70d28e91cfc07e8a281d5401d0365d3d12dcd7e49d0a65dc0ad1",
                ),
                "launch.bin": (
                    "g9_launch",
                    "445e6a25beba3d1185a40f5ac14cd9eecc4e611344b4511caea833aa1795b3e4",
                ),
            }
            header = ""
            for name, (symbol, fingerprint) in outputs.items():
                path = args.shader / name
                require(
                    digest(path) == d["outputs"][name] == fingerprint,
                    f"regenerate and requalify the G15C {name}",
                )
                header += embed(symbol, path.read_bytes())
            (work / "g9_code.h").write_text(header)
            sources += [AGX / "submit/g9_submit.c", AGX / "dispatch/g9_dispatch.c"]
        objs = []
        for src in sources:
            obj = work / (src.stem + ".obj")
            subprocess.run(
                [
                    cc,
                    *arch,
                    "-march=armv8.5-a",
                    *["-I" + str(p) for p in inc],
                    "-c",
                    src,
                    "-o",
                    obj,
                ],
                check=True,
            )
            objs.append(obj)
        subprocess.run([llvm, "/out:" + str(work / "gpu.lib"), *objs, lib], check=True)
        (work / "gpu.lib").rename(out / "gpu.lib")
        inputs = sources if args.probe else [*sources, AGX / "firmware/readback.h",
                                             AGX.parent / "protocol.h"]
        evidence = dict(
            probe=args.probe,
            glass_commit=manifest["upstream"]["git_head"],
            engine=digest(lib),
            source={s.name: digest(s) for s in inputs},
            kernel=None if args.probe else digest(shader),
            usc_base=None if args.probe else digest(args.shader / "usc.page"),
            loader=None if args.probe else digest(args.shader / "loader.bin"),
            launch=None if args.probe else digest(args.shader / "launch.bin"),
            library=digest(out / "gpu.lib"),
        )
        (out / "gpu.json").write_text(json.dumps(evidence, indent=2) + "\n")


if __name__ == "__main__":
    main()
