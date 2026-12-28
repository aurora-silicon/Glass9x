#!/usr/bin/env python3
"""Repeatable E2E verification for Glass9x/drivers/graphics/agx/submit/.

Verifies:
  1. Freestanding ARM64 COFF compilation of submit/g9_submit.c with the exact
     EDK II / CLANGPDB flags from agx/build.py (zero warnings, zero __chkstk,
     zero stur qN, bounded stack frames, expected platform/upstream undefs only).
  2. Real ARM64 PE32+ EFI_APPLICATION closed-link of g9_submit.obj +
     g9_submit_efi_probe.obj against G9AgxG15cStandalone.lib via lld-link
     /nodefaultlib /opt:ref (0 DLL imports, live submit & G15C compute symbols).
  3. Host E2E execution (plain -O2 and ASan/UBSan) of lifecycle (578-page
     TTBAT[ctx] walk including 8 MiB dst + 16 KiB UX helper at 0x10000000000,
     2 real compute dispatches + retirement fence + gpu_off), 1 GHz timeout
     fail-stop, and firmware-halt fail-stop.
  4. Repeatable e2e_report.json + evidence.sha256 in caller-chosen output dir
     outside the repository trees.
"""

from __future__ import annotations

import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

SUBMIT_DIR = Path(__file__).resolve().parent
AGX_DIR = SUBMIT_DIR.parent
GLASS9X_ROOT = SUBMIT_DIR.parents[3]

TARGET_CFLAGS = (
    "--target=aarch64-windows-msvc",
    "-std=c11",
    "-O2",
    "-fshort-wchar",
    "-ffreestanding",
    "-fno-builtin",
    "-fno-stack-protector",
    "-mno-stack-arg-probe",
    "-mstrict-align",
    "-ffunction-sections",
    "-fdata-sections",
    "-Wall",
    "-Wextra",
    "-Werror",
)

UPSTREAM_HOST_SOURCES = (
    "agxw_g15_boot.c",
    "agxw_g15_job.c",
    "agxw_boot_common.c",
    "agxw_rtkit_common.c",
    "agxw_job_common.c",
    "agx_uat.c",
    "agxw_kernel_uat.c",
    "agxw_agx3_translate.c",
    "agxw_agx3_compute.c",
    "agxw_agx3_render.c",
    "agxw_agx3_sksm.c",
    "agxw_profile.c",
    "agxw_contract.c",
)

REQUIRED_EFI_MAP_SYMBOLS = (
    "EfiMain",
    "g9_submit_init",
    "g9_submit_compute",
    "g9_submit_get_status",
    "g9_hw_log",
    "agxw_g15_boot_publish_context",
    "agxw_g15_job_open_compute",
    "agxw_g15_job_check_compute",
    "agxw_g15_job_submit_compute",
    "agxw_g15_job_service",
    "agxw_g15_job_fail_stop",
    "agxw_g15_job_retirement_proven",
    "agxw_kernel_uat_configure_geometry",
    "agxw_kernel_uat_map_pages",
    "agxw_kernel_uat_translate",
    "ntasi_agx_uat_user_protection",
    "ntasi_agx_uat_pte_encode",
)


def resolve_tool(env_name: str, candidates: tuple[str, ...]) -> str:
    env_val = os.environ.get(env_name)
    if env_val:
        found = shutil.which(env_val) or (env_val if Path(env_val).is_file() else None)
        if found:
            return found
        raise RuntimeError(f"{env_name}={env_val!r} not executable")
    for cand in candidates:
        p = Path(cand)
        if p.is_absolute():
            if p.is_file() and os.access(p, os.X_OK):
                return str(p)
        else:
            found = shutil.which(cand)
            if found:
                return found
    raise RuntimeError(f"missing tool for {env_name}: {candidates}")


def run_checked(cmd: list[str]) -> str:
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        detail = (res.stdout + "\n" + res.stderr).strip()
        raise RuntimeError(f"command failed (rc={res.returncode}): {' '.join(cmd)}\n{detail}")
    return res.stdout


def file_sha256(path: Path) -> str:
    return sha256(path.read_bytes()).hexdigest()


def verify(glass: Path, out: Path, force: bool = False) -> dict:
    glass = glass.resolve()
    core_dir = glass / "drivers" / "AppleAgxWddm" / "core"
    if not core_dir.is_dir():
        raise RuntimeError(f"missing upstream core dir: {core_dir}")

    out = out.resolve()
    for forbidden in (GLASS9X_ROOT, glass):
        if out == forbidden or out.is_relative_to(forbidden):
            raise RuntimeError(f"refusing output directory inside repo tree: {out}")
    if out.exists():
        if not force:
            raise RuntimeError(f"output directory exists (pass --force): {out}")
        shutil.rmtree(out)
    out.mkdir(parents=True)

    llvm_bin = "/opt/homebrew/opt/llvm/bin"
    clang = resolve_tool("CLANG", (f"{llvm_bin}/clang", "clang"))
    llvm_nm = resolve_tool("LLVM_NM", (f"{llvm_bin}/llvm-nm", "llvm-nm"))
    llvm_objdump = resolve_tool("LLVM_OBJDUMP", (f"{llvm_bin}/llvm-objdump", "llvm-objdump"))
    llvm_readobj = resolve_tool("LLVM_READOBJ", (f"{llvm_bin}/llvm-readobj", "llvm-readobj"))
    llvm_size = resolve_tool("LLVM_SIZE", (f"{llvm_bin}/llvm-size", "llvm-size"))
    lld_link = resolve_tool("LLD_LINK", ("/opt/homebrew/bin/lld-link", f"{llvm_bin}/lld-link", "lld-link"))
    host_cc = resolve_tool("HOST_CC", ("/usr/bin/clang", f"{llvm_bin}/clang", "clang"))

    # 1. Build base G9AgxG15cStandalone.lib using unmodified agx/build.py.
    base_dir = out / "arm64-base"
    run_checked([sys.executable, "-B", str(AGX_DIR / "build.py"), str(glass), str(base_dir)])
    standalone_lib = base_dir / "lib" / "G9AgxG15cStandalone.lib"

    # 2. Compile g9_submit.c and g9_submit_efi_probe.c for ARM64 freestanding.
    arm64_dir = out / "arm64-submit"
    arm64_dir.mkdir()
    submit_obj = arm64_dir / "g9_submit.obj"
    probe_obj = arm64_dir / "g9_submit_efi_probe.obj"
    for src, obj in (
        (SUBMIT_DIR / "g9_submit.c", submit_obj),
        (SUBMIT_DIR / "g9_submit_efi_probe.c", probe_obj),
    ):
        run_checked([
            clang,
            *TARGET_CFLAGS,
            "-I", str(AGX_DIR / "include" / "freestanding"),
            "-I", str(SUBMIT_DIR),
            "-I", str(core_dir),
            "-c", str(src),
            "-o", str(obj),
        ])

    # Audit g9_submit.obj: machine, codegen, stack frames, .bss size, symbols.
    hdr = run_checked([llvm_readobj, "--file-headers", str(submit_obj)])
    if "IMAGE_FILE_MACHINE_ARM64" not in hdr:
        raise RuntimeError("g9_submit.obj is not IMAGE_FILE_MACHINE_ARM64")
    dis = run_checked([llvm_objdump, "-d", str(submit_obj)])
    if re.search(r"\bstur\s+q[0-9]+|\bbl\b.*__chkstk", dis):
        raise RuntimeError("disallowed ARM64 codegen (stur qN or __chkstk) in g9_submit.obj")
    frames: dict[str, int] = {}
    cur_fn: str | None = None
    for line in dis.splitlines():
        m_fn = re.match(r"^[0-9a-fA-F]+ <([^>]+)>:$", line)
        if m_fn:
            cur_fn = m_fn.group(1)
            frames[cur_fn] = 0
            continue
        if cur_fn is not None:
            for val in re.findall(r"\bsub\s+sp,\s*sp,\s*#(0x[0-9a-fA-F]+|[0-9]+)", line):
                frames[cur_fn] += int(val, 0)
            for val in re.findall(r"\[sp,\s*#-(0x[0-9a-fA-F]+|[0-9]+)\]!", line):
                frames[cur_fn] += int(val, 0)
    if max(frames.values(), default=0) > 1024:
        raise RuntimeError(f"excessive ARM64 stack frame in g9_submit.obj: {frames}")

    nm_out = run_checked([llvm_nm, "--no-sort", str(submit_obj)])
    undefs = sorted(
        parts[1] for line in nm_out.splitlines()
        for parts in [line.split()] if len(parts) == 2 and parts[0] == "U"
    )
    if "g9_hw_log" not in undefs:
        raise RuntimeError("expected _M_ARM64 g9_hw_log error diagnostic import")
    bad_undefs = [
        s for s in undefs
        if s not in {"g9_hw_log", "memcpy", "memset", "memmove", "memcmp"}
        and not s.startswith(("agxw_", "ntasi_"))
    ]
    if bad_undefs:
        raise RuntimeError(f"unexpected unresolved symbols in g9_submit.obj: {bad_undefs}")

    size_lines = run_checked([llvm_size, str(submit_obj)]).strip().splitlines()
    size_cols = size_lines[-1].split()
    obj_sizes = {"text": int(size_cols[0]), "data": int(size_cols[1]), "bss": int(size_cols[2])}

    # 3. Closed-link ARM64 PE32+ EFI_APPLICATION probe.
    efi_path = arm64_dir / "g9_submit_probe.efi"
    map_path = arm64_dir / "g9_submit_probe.map"
    run_checked([
        lld_link,
        "/machine:arm64",
        "/subsystem:efi_application",
        "/entry:EfiMain",
        "/nodefaultlib",
        "/opt:ref",
        "/opt:icf",
        "/Brepro",
        f"/map:{map_path}",
        f"/out:{efi_path}",
        str(probe_obj),
        str(submit_obj),
        str(standalone_lib),
    ])
    ro_out = run_checked([llvm_readobj, "--file-headers", "--coff-imports", str(efi_path)])
    if ("IMAGE_FILE_MACHINE_ARM64" not in ro_out or
            "IMAGE_SUBSYSTEM_EFI_APPLICATION" not in ro_out or
            "Import {" in ro_out):
        raise RuntimeError("ARM64 EFI closed-link header/import verification failed")
    map_text = map_path.read_text(encoding="utf-8")
    missing_syms = [
        s for s in REQUIRED_EFI_MAP_SYMBOLS
        if not re.search(rf"(?<![A-Za-z0-9_]){re.escape(s)}(?![A-Za-z0-9_])", map_text)
    ]
    if missing_syms:
        raise RuntimeError(f"EFI link map missing live symbols: {missing_syms}")

    # 4. Build and run host E2E (plain -O2 and ASan+UBSan).
    host_dir = out / "host-e2e"
    host_dir.mkdir()
    host_srcs = [
        str(SUBMIT_DIR / "e2e_g9_submit.c"),
        str(SUBMIT_DIR / "g9_submit.c"),
        str(AGX_DIR / "src" / "g9_agx_g15c_compat.c"),
        str(AGX_DIR / "src" / "g9_agx_j516c_contract.c"),
        *(str(core_dir / s) for s in UPSTREAM_HOST_SOURCES),
    ]
    host_results: dict[str, dict] = {}
    for variant, extra in (
        ("plain", ("-O2",)),
        ("asan_ubsan", ("-O1", "-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer")),
    ):
        bin_path = host_dir / f"e2e_g9_submit_{variant}"
        run_checked([
            host_cc,
            "-std=c11",
            *extra,
            "-Wall",
            "-Wextra",
            "-Werror",
            "-I", str(SUBMIT_DIR),
            "-I", str(AGX_DIR / "include"),
            "-I", str(core_dir),
            *host_srcs,
            "-o", str(bin_path),
        ])
        mode_out = {}
        for mode in ("lifecycle", "timeout", "fw_halt"):
            mode_out[mode] = json.loads(run_checked([str(bin_path), mode]))
        host_results[variant] = mode_out

    report = {
        "schema": "g9-submit-e2e-v1",
        "arm64_submit_obj": {
            "path": str(submit_obj),
            "sha256": file_sha256(submit_obj),
            "sizes": obj_sizes,
            "stack_frames": frames,
            "undefined_symbols": undefs,
        },
        "arm64_efi_closed_link": {
            "path": str(efi_path),
            "bytes": efi_path.stat().st_size,
            "sha256": file_sha256(efi_path),
            "imports": 0,
            "verified_live_symbols": list(REQUIRED_EFI_MAP_SYMBOLS),
        },
        "host_e2e": host_results,
    }
    (out / "e2e_report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    ev_files = sorted(p for p in out.rglob("*") if p.is_file() and p.name != "evidence.sha256")
    (out / "evidence.sha256").write_text(
        "".join(f"{file_sha256(p)}  {p.relative_to(out)}\n" for p in ev_files),
        encoding="utf-8",
    )
    return report


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("glass", type=Path, help="AuroraSilicon checkout path")
    ap.add_argument("out", type=Path, help="output directory outside repo trees")
    ap.add_argument("--force", action="store_true")
    args = ap.parse_args()
    rep = verify(args.glass, args.out, force=args.force)
    lc = rep["host_e2e"]["plain"]["lifecycle"]
    print(
        f"OK g9_submit.obj: text={rep['arm64_submit_obj']['sizes']['text']}B "
        f"bss={rep['arm64_submit_obj']['sizes']['bss']}B "
        f"max_stack={max(rep['arm64_submit_obj']['stack_frames'].values())}B"
    )
    print(
        f"OK ARM64 EFI closed-link: {rep['arm64_efi_closed_link']['bytes']}B, "
        f"imports={rep['arm64_efi_closed_link']['imports']}, "
        f"live_syms={len(rep['arm64_efi_closed_link']['verified_live_symbols'])}"
    )
    print(
        f"OK Host E2E (plain + ASan/UBSan): pages={lc['verified_pages']} "
        f"dst={lc['dst_bytes']}B helper={lc['usc_helper_va']} "
        f"retirements={lc['retirements']} gpu_off={lc['gpu_off']}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
