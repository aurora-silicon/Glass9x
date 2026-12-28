#!/usr/bin/env python3
"""Repeatable E2E verification for the freestanding ARM64 G15C AGX static library.

Verifies end-to-end (producing a deterministic evidence bundle in --out):
  1. Zero vendored upstream AGX sources or built binaries inside drivers/graphics/agx/.
  2. Reference-only ARM64 EDK II (CLANGPDB / aarch64-windows-msvc) build via build.py:
     - G9AgxG15c.lib (only memcpy/memmove/memset unresolved)
     - G9AgxG15cStandalone.lib (zero unresolved symbols)
     - Symbol duplicate audit, ARM64 machine verification, strict-align/stack audit
     - Real ARM64 PE32+ UEFI closed-link via lld-link (/subsystem:efi_application
       /nodefaultlib /opt:ref) with all 35 live G15C/UAT/profile/contract symbols
  3. Host E2E lifecycle execution (plain C11 -Werror + ASan/UBSan) exercising the
     real upstream agxw_g15_boot_run -> agxw_g15_boot_publish_context ->
     agxw_g15_job_open -> agxw_g15_job_submit -> agxw_g15_job_service ->
     agxw_g15_boot_gpu_off and fail-closed contract checks with zero hardware touching.
"""

from __future__ import annotations

import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
GLASS9X_ROOT = HERE.parents[2]

sys.path.insert(0, str(HERE))
import build as agx_build  # noqa: E402


EXPECTED_LOCAL_FILES = frozenset(
    {
        "FAILURE-MODES.md",
        "README.md",
        "build.py",
        "verify_e2e.py",
        "firmware/FAILURE-MODES.md",
        "firmware/README.md",
        "firmware/attach.py",
        "firmware/build.py",
        "firmware/draw.h",
        "firmware/host.inc",
        "firmware/platform.c",
        "firmware/readback.h",
        "dispatch/FAILURE-MODES.md",
        "dispatch/g9_dispatch.c",
        "dispatch/g9_dispatch.h",
        "submit/FAILURE-MODES.md",
        "submit/g9_submit.c",
        "submit/g9_submit_efi_probe.c",
        "submit/verify_e2e.py",
        "submit/e2e_g9_submit.c",
        "submit/g9_submit.h",
        "include/freestanding/string.h",
        "include/g9_agx_platform.h",
        "src/g15c_sim.h",
        "src/e2e_g15c_lifecycle.c",
        "src/g9_agx_efi_link_probe.c",
        "src/g9_agx_g15c_compat.c",
        "src/g9_agx_j516c_contract.c",
        "src/g9_agx_libc_compat.c",
    }
)


def assert_no_vendoring() -> list[str]:
    found = sorted(
        str(p.relative_to(HERE))
        for p in HERE.rglob("*")
        if p.is_file() and "__pycache__" not in p.parts
    )
    bad_ext = [
        f
        for f in found
        if f.endswith((".obj", ".o", ".lib", ".a", ".efi", ".dll", ".sys", ".exe", ".bin"))
    ]
    if bad_ext:
        raise RuntimeError(f"built binary artifact(s) found inside repo dir: {bad_ext}")
    vendored = [
        f for f in found if Path(f).name.startswith(("agxw_", "agx_", "kmd_uapi"))
    ]
    if vendored:
        raise RuntimeError(f"vendored upstream AGX file(s) found inside repo dir: {vendored}")
    unexpected = sorted(set(found) - EXPECTED_LOCAL_FILES)
    if unexpected:
        raise RuntimeError(f"unexpected file(s) in drivers/graphics/agx/: {unexpected}")
    return found


def run_host_e2e(
    host_clang: str,
    core_dir: Path,
    out_dir: Path,
    label: str,
    extra_cflags: list[str],
    env_override: dict[str, str] | None = None,
) -> dict:
    bin_path = out_dir / f"e2e_g15c_lifecycle_{label}"
    sources = [
        *(core_dir / name for name in agx_build.UPSTREAM_SOURCES),
        *(HERE / rel for rel in agx_build.LOCAL_LIB_SOURCES),
        HERE / "src" / "e2e_g15c_lifecycle.c",
    ]
    cmd = [
        host_clang,
        "-std=c11",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        *extra_cflags,
        "-I",
        str(HERE / "include"),
        "-I",
        str(core_dir),
        *(str(s) for s in sources),
        "-o",
        str(bin_path),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(
            f"host E2E compile ({label}) failed:\n{res.stdout}\n{res.stderr}"
        )

    run_env = os.environ.copy()
    if env_override:
        run_env.update(env_override)
    run_res = subprocess.run([str(bin_path)], capture_output=True, text=True, env=run_env)
    if run_res.returncode != 0:
        raise RuntimeError(
            f"host E2E run ({label}) failed (rc={run_res.returncode}):\n"
            f"{run_res.stdout}\n{run_res.stderr}"
        )
    data = json.loads(run_res.stdout)
    if data.get("verdict") != "PASS":
        raise RuntimeError(f"host E2E ({label}) did not report PASS: {data}")
    (out_dir / f"e2e_{label}.json").write_text(
        json.dumps(data, indent=2) + "\n", encoding="utf-8"
    )
    return data


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "glass",
        type=Path,
        help="path to AuroraSilicon checkout containing drivers/AppleAgxWddm/core",
    )
    parser.add_argument(
        "out",
        type=Path,
        help="fresh output directory outside Glass9x and AuroraSilicon",
    )
    parser.add_argument(
        "--force",
        action="store_true",
        help="replace an existing output directory (still refused inside repo trees)",
    )
    args = parser.parse_args()

    glass = args.glass.resolve()
    out = args.out.resolve()
    for forbidden in (GLASS9X_ROOT, glass):
        if out == forbidden or out.is_relative_to(forbidden):
            raise RuntimeError(
                f"refusing output directory inside source/repo tree: {out}"
            )
    if out.exists():
        if not args.force:
            raise RuntimeError(
                f"output directory already exists (use --force or choose a fresh path): {out}"
            )
        shutil.rmtree(out)
    out.mkdir(parents=True)

    local_files = assert_no_vendoring()

    arm64_dir = out / "arm64"
    build_manifest = agx_build.build(glass, arm64_dir, force=True)

    host_dir = out / "host-e2e"
    host_dir.mkdir(parents=True)
    host_clang = agx_build.resolve_tool(
        "HOST_CLANG", ("/usr/bin/clang", "/opt/homebrew/opt/llvm/bin/clang", "clang")
    )
    core_dir = glass / "drivers" / "AppleAgxWddm" / "core"

    plain_res = run_host_e2e(host_clang, core_dir, host_dir, "plain", [])
    san_res = run_host_e2e(
        host_clang,
        core_dir,
        host_dir,
        "asan_ubsan",
        ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"],
        env_override={"UBSAN_OPTIONS": "halt_on_error=1", "ASAN_OPTIONS": "detect_leaks=0"},
    )

    report = {
        "schema": "g9-agx-g15c-e2e-v1",
        "verdict": "PASS",
        "vendoring_check": {
            "vendored_upstream_files": 0,
            "local_files": local_files,
        },
        "arm64_build_and_efi_closed_link": {
            "lib_bytes": build_manifest["artifacts"]["lib"]["bytes"],
            "lib_sha256": build_manifest["artifacts"]["lib"]["sha256"],
            "lib_unresolved": build_manifest["artifacts"]["lib"]["unresolved_symbols"],
            "standalone_lib_bytes": build_manifest["artifacts"]["standalone_lib"]["bytes"],
            "standalone_lib_sha256": build_manifest["artifacts"]["standalone_lib"]["sha256"],
            "standalone_unresolved": build_manifest["artifacts"]["standalone_lib"]["unresolved_symbols"],
            "efi_probe": build_manifest["artifacts"]["efi_closed_link_probe"],
            "header_checks": build_manifest["header_checks"],
            "g15_entry_stack_frames": build_manifest["codegen_audit"]["g15_entry_stack_frames"],
            "upstream_referenced_file_count": len(
                build_manifest["upstream"]["referenced_files"]
            ),
        },
        "host_e2e_plain": plain_res,
        "host_e2e_asan_ubsan": san_res,
    }
    report_path = out / "e2e_report.json"
    report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")

    ev_files = sorted(
        p for p in out.rglob("*") if p.is_file() and p.name != "evidence.sha256"
    )
    (out / "evidence.sha256").write_text(
        "".join(
            f"{sha256(p.read_bytes()).hexdigest()}  {p.relative_to(out)}\n"
            for p in ev_files
        ),
        encoding="utf-8",
    )

    print("g9-agx-g15c E2E: PASS")
    print(f"  report: {report_path}")
    print(
        f"  ARM64 lib: {report['arm64_build_and_efi_closed_link']['lib_bytes']} B "
        f"(undefs={report['arm64_build_and_efi_closed_link']['lib_unresolved']})"
    )
    print(
        f"  ARM64 EFI closed-link: "
        f"{report['arm64_build_and_efi_closed_link']['efi_probe']['efi_bytes']} B, "
        f"imports=0, live_symbols="
        f"{len(report['arm64_build_and_efi_closed_link']['efi_probe']['verified_live_symbols'])}"
    )
    print(
        f"  Host E2E (plain + ASan/UBSan): boot_stage={plain_res['boot_stage']}, "
        f"cores={plain_res['total_cores']}, retired_gen={plain_res['render_generation_retired']}, "
        f"job_alloc_bytes={plain_res['allocations']['job_bytes']}, "
        f"clean_poc_calls={plain_res['arch_hooks']['clean_poc_calls']}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
