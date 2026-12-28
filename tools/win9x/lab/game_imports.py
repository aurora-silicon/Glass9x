"""Check Win32 game imports without executing or redistributing game code.

Matching symbol names cannot establish COM behavior or dynamic lookup success.
Compare GL entry point argument sizes before the PE linker drops @N suffixes.
"""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess

import pefile

GRAPHICS = Path(__file__).resolve().parents[3] / "drivers" / "graphics"
LIBRARIES = ("opengl32.dll", "ddraw.dll")


def digest(path):
    with path.open("rb") as f:
        hasher = hashlib.sha256()
        for block in iter(lambda: f.read(1024 * 1024), b""):
            hasher.update(block)
    return hasher.hexdigest()


def exports(path):
    with pefile.PE(str(path), fast_load=True) as module:
        module.parse_data_directories(directories=[0])
        return {
            s.name.decode("ascii")
            for s in module.DIRECTORY_ENTRY_EXPORT.symbols
            if s.name
        }


def graphics_imports(path, libraries):
    results = {}
    with pefile.PE(str(path), fast_load=True) as module:
        if module.FILE_HEADER.Machine != 0x14C or module.OPTIONAL_HEADER.Magic != 0x10B:
            raise ValueError(f"{path.name} is not an i386 PE32 executable")
        module.parse_data_directories(directories=[1, 13])
        for table in ("DIRECTORY_ENTRY_IMPORT", "DIRECTORY_ENTRY_DELAY_IMPORT"):
            for entry in getattr(module, table, ()):
                name = entry.dll.decode("ascii").lower()
                if name not in libraries:
                    continue
                result = results.setdefault(
                    name, {"names": set(), "unverified_ordinals": []}
                )
                for symbol in entry.imports:
                    if symbol.name is None:
                        result["unverified_ordinals"].append(symbol.ordinal)
                    else:
                        result["names"].add(symbol.name.decode("ascii"))
    for name, record in results.items():
        names = record.pop("names")
        record["named_count"] = len(names)
        record["missing"] = sorted(names - libraries[name])
    return {"application": path.name, "sha256": digest(path), "static_imports": results}


def check_abi(symbols):
    archive = subprocess.check_output(
        ["i686-w64-mingw32-gcc", "-print-file-name=libopengl32.a"], text=True
    ).strip()
    raw = subprocess.check_output(
        ["i686-w64-mingw32-nm", "-g", "--defined-only", archive], text=True
    )
    gl = dict(re.findall(r" T _(gl[A-Z]\w*)@(\d+)\s*$", raw, re.M))
    gl.pop("glDebugEntry", None)
    if len(gl) != 336:
        raise ValueError("unexpected OpenGL 1.1 reference symbol list")
    definition = (GRAPHICS / "gl/g9xgl.def").read_text()
    declared = dict(re.findall(r"^\s*(gl[A-Z]\w*)@(\d+)\s*$", definition, re.M))
    wrong = sorted(k for k, n in declared.items() if gl.get(k) != n or k not in symbols)
    if wrong or ((gl.keys() & symbols) - declared.keys()):
        raise ValueError(f"inconsistent OpenGL stdcall declarations or exports {wrong}")
    return {
        "reference_sha256": digest(Path(archive)),
        "gl11_symbols": len(gl),
        "matching_declarations": len(declared),
        "missing_names": sorted(gl.keys() - symbols),
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("clients", type=Path, nargs="*")
    args = parser.parse_args()
    libraries = {k: exports(GRAPHICS / "build" / k.upper()) for k in LIBRARIES}
    result = {
        "scope": "Static names and GL stdcall sizes only. No runtime conformance verdict.",
        "opengl": check_abi(libraries["opengl32.dll"]),
        "libraries": {k: digest(GRAPHICS / "build" / k.upper()) for k in LIBRARIES},
        "clients": [graphics_imports(p, libraries) for p in args.clients],
    }
    print(json.dumps(result, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
