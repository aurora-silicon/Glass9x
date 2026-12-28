# Failure Modes: Freestanding ARM64 EDK II Port of G15C AGX Core (`Glass9x/drivers/graphics/agx`)

Written prior to implementing any code in `Glass9x/drivers/graphics/agx/` (per
`AGENTS.md`). Grounded in:

- Upstream public `AuroraSilicon/drivers/AppleAgxWddm/core/` (`agxw_g15_boot.{h,c}`,
  `agxw_g15_job.{h,c}`, `agx_uat.{h,c}`, `agxw_kernel_uat.{h,c}`,
  `G15C-26B123-FAILURE-MODEL.md`)
- Upstream `AuroraSilicon/drivers/AppleAgxWddm/km/AppleAgxWddmUnifiedGpu.c` and
  `AppleAgxWddmUnifiedRender.c`
- Project Mu `AuroraCsm.inf`, `AuroraCsmUefiHost.c`, and
  `AuraGenericGpuDevice.c`
- Glass9x `patches/win95/radio/build.py` and `port/build_port.py`
- Mesa AGX (`src/asahi/lib/agx_va_runtime_hole.h`, `drm-shim/asahi_g15s_stream_gate.h`)

---

## 1. Build, Provenance & Packaging Failure Modes

1. **Accidental Vendoring or Stale Upstream Copies**: Copying `AppleAgxWddm/core/*.{c,h}`
   or generated `.obj`/`.lib`/`.efi` files into `Glass9x/drivers/graphics/agx/` violates
   the reference-only contract and causes silent drift from upstream Glass fixes.
   - *Mitigation*: `build.py` reads upstream files strictly by absolute path under
     `--glass` (`AuroraSilicon/drivers/AppleAgxWddm/core`), refuses any `--out` inside
     `Glass9x` or the `--glass` tree, records SHA-256 digests of every referenced
     upstream `.c` and `.h` in `manifest.json`, and `verify_e2e.py` asserts zero
     vendored upstream files or build artifacts exist in `Glass9x/drivers/graphics/agx/`.
2. **Silent Upstream Drift / Missing Expected Units**: Renaming or deleting an upstream
   core source file could produce a partial archive that compiles but fails later in Mu.
   - *Mitigation*: `build.py` asserts every required upstream `.c` and `.h` exists before
     compiling, builds with `-Wall -Wextra -Werror`, and runs an actual ARM64 PE32+
     `lld-link /subsystem:efi_application /nodefaultlib` closed-link check targeting
     every required entrypoint (`agxw_g15_boot_run`, `agxw_g15_job_open`,
     `agxw_g15_job_submit`, `agxw_g15_job_service`, UAT, and profile).

## 2. ARM64 EDK II (`CLANGPDB`) ABI & Codegen Failure Modes

3. **Unintended CRT / Stack-Probe / Floating-Point Dependencies**: Compiling for
   `aarch64-windows-msvc` without `-ffreestanding -fno-builtin -fno-stack-protector
   -mno-stack-arg-probe` can emit references to `__chkstk`, `__security_cookie`,
   `__security_check_cookie`, or `_fltused` that do not exist in a freestanding EDK II
   link.
   - *Mitigation*: Compile with exact Mu-compatible flags (`--target=aarch64-windows-msvc
     -std=c11 -O2 -fshort-wchar -ffreestanding -fno-builtin -fno-stack-protector
     -mno-stack-arg-probe -mstrict-align -ffunction-sections -fdata-sections`). Audit
     all `.obj` symbols with `llvm-nm` and fail if ANY undefined symbol outside
     `{memcpy, memmove, memset, memcmp}` remains in `G9AgxG15c.lib`, or if ANY
     undefined symbol remains in `G9AgxG15cStandalone.lib`.
4. **Duplicate `memcpy`/`memset`/`memmove`/`memcmp` Symbols in Mu**: Project Mu / EDK II
   tool chains or `AuroraCsm` may already supply `memcpy`/`memset` via compiler-rt or
   `BaseMemoryLib` glue; unconditionally packing them into `G9AgxG15c.lib` would break
   linking with duplicate-symbol errors, while omitting them breaks `/nodefaultlib`
   standalone links.
   - *Mitigation*: Follow `patches/win95/radio/port/`'s exact pattern: keep
     `g9_agx_libc_compat.obj` separate. Produce both `G9AgxG15c.lib` (without libc
     compat, for Mu/AuroraCsm links that already provide them) and
     `G9AgxG15cStandalone.lib` (with `g9_agx_libc_compat.obj`, verified by real
     `/nodefaultlib` `lld-link` PE32+ EFI linking).
5. **Alignment Faults on Packed Firmware Records**: Apple AGX firmware ABI records place
   64-bit fields at 4-byte or odd offsets; without `-mstrict-align`, Clang can fold
   bytewise copies into unaligned wide `STR`/`STUR`/`STP` instructions that trap if
   `SCTLR_EL1.A == 1` or on Device/NC memory.
   - *Mitigation*: Compile all objects with `-mstrict-align` and audit disassembly with
     `llvm-objdump` for alignment-faulting wide stores (`str/stur/stp xN/dN` at non-8-byte
     offsets and unaligned `stur qN`).
6. **Excessive UEFI Stack Frame / Heap Confusion**: `struct agxw_g17_boot` and
   `struct agxw_g17_job` are tens of kilobytes each (containing `agxw_kernel_uat_mapper`,
   `journal[]`, `generations[]`, `trace`); placing them on a finite UEFI stack will
   overflow immediately, and deep single-function frames can also threaten UEFI stacks.
   - *Mitigation*: Document exact `sizeof(struct agxw_g17_boot)`,
     `sizeof(struct agxw_g17_job)`, and `sizeof(struct agxw_g15_boot_state)`, forbid
     stack allocation in `g9_agx_platform.h`, and automatically measure and report the
     largest ARM64 stack frames in `codegen_audit.json`.
7. **Semantic Divergence in the 5-Symbol G15C Bridge (`g9_agx_g15c_compat.c`)**:
   Omitting `agxw_agx3_boot.c` and `agxw_agx3_job.c` (to avoid pulling G14/G16X/G17/G18
   and ~375 KiB of J813 generated graphs) requires supplying 5 tiny shared helpers
   (`agxw_g17_boot_sleep`, `agxw_g17_boot_invalidate`, `agxw_g17_boot_invalidate_asid`,
   `agxw_g17_boot_read_context`, `agxw_g17_job_compute_evidence`). A mismatch in null
   handling, `powered_off` gating, volatile TTBAT read, or refusal layout would break
   `agxw_g15_job.c` or `agxw_job_common.c`.
   - *Mitigation*: Delegate `sleep`/`invalidate`/`invalidate_asid` directly to
     `agxw_boot_common.h` (`agxw_boot_sleep_us`, `agxw_boot_tlbi_all`,
     `agxw_boot_tlbi_asid`), read TTBAT via `agxw_vol_ld64` with bounds checks matching
     `agxw_agx3_boot.c:2229`, and verify all 5 paths in the live E2E lifecycle harness
     under plain and ASan/UBSan builds.

## 3. J516c Hardware, Carveout & Memory-Model Failure Modes

8. **Wrong SoC / MMIO Window Admission**: Running G15C boot on a non-T6031 board or
   passing mismatched SGX/ASC bases (`!= 0x408000000/0x2000000`, `!= 0x40a400000/0x6c000`)
   or non-disjoint carveouts causes SError or corrupts UEFI/OS RAM.
   - *Mitigation*: `g9_agx_j516c_validate_resources()` enforces exact T6031 SGX and ASC
     bases/sizes, 16 KiB alignment on all 7 carveouts, exact firmware segment sizes
     (`gfx-text == 0x60000`, `gfx-data == 0x12c000`, `gfx-data-shared-ro == 0x8000`),
     minimum sizes for `handoff`/`ttbs`/`pagetables`/`shared_l2`, pairwise disjointness,
     42-bit DRAM bounds `[0x100_0000_0000, 0x400_0000_0000)`, and an optional caller
     OS-RAM overlap check before `g9_agx_j516c_init_boot_config()` will succeed.
9. **Missing `clean_poc` (`dc cvac`) or Cacheable WB Firmware Buffers on Non-Snooping
   T6031 UAT/ASC**: T6031 G15C UAT table walkers and ASC firmware do not snoop CPU
   write-back caches. Writing UAT PTEs without `clean_poc`, or handing back WB-cached
   `AllocateAlignedPages()` memory for firmware-shared rings/stamps/descriptors without
   Write-Combined (`EFI_MEMORY_WC`) attributes, stalls RTKit/DevCtl/stamp retirement.
   - *Mitigation*: `g9_agx_j516c_init_boot_config()` fails closed if `ops->clean_poc == NULL`;
     `g9_agx_platform.h` and `README.md` explicitly specify `EFI_MEMORY_WC` for
     firmware-visible `graph_ops`/`job_ops` allocations (except `AGXW_G17_JOB_MEM_HOST`)
     and mandatory `dc cvac` inside `uat_ops.write64`.
10. **AuroraCsm Stage-1 TTBR0 MMIO Guard Collision**: In `AuroraCsmUefiHost.c`
    (lines 3188-3230), volatile J516c boots with `UsbHddBlk == NULL` mark unused TTBR0
    Device mappings `>= 0x400000000` with `AF=0` (`EFI_MEMORY_RP`), which traps accesses
    to T6031 SGX (`0x408000000`) and ASC (`0x40a400000`).
    - *Mitigation*: Do NOT touch firmware MMIO mappings in this task; document this exact
      guard window and required future exemption explicitly in `README.md`.
11. **Under-Provisioned Retained Physical Memory for `agxw_g15_job_open`**: T6031 G15C
    `agxw_g15_job_open` allocates ~1.37 GiB of physically contiguous, 16-KiB-aligned,
    retained-until-reboot memory below `1ULL << 42` (`96 MiB` PB heap + `384 MiB` render
    UMA + `432 MiB` compute UMA + `16 * 32 MiB = 512 MiB` TPC/Tilemap/CT + compute/kernel
    slots). Calling it without reserving >= 1.5 GiB of UEFI DRAM fails mid-open and
    retains partial allocations.
    - *Mitigation*: Document the exact byte breakdown from `agxw_g15_job.c` in
      `README.md` and verify full `agxw_g15_job_open` allocation accounting in
      `e2e_g15c_lifecycle.c`.
12. **User VA Colliding with KMD Driver Reservations or Mesa G15C Layout**: Mapping user
    buffers into `[0x10_0200_0000, 0x10_8000_0000)` or `[0x70_0000_0000, 0x71_0000_0000)`
    collides with `agxw_g15_job.c`'s fixed internal slots (`VA_PB_PAGES`, `VA_RPOOL`,
    `VA_CPOOL`, `VA_TPC`, `VA_TILEMAP`, `VA_CT`, `VA_PB_HEAP`). Placing VDM streams
    outside `[0x10_0000_0000, 0x90_0000_0000)` or shaders outside the 4 GiB USC window
    at `0x100_0000_0000` fails `validate_render_cmd()`.
    - *Mitigation*: Expose `g9_agx_j516c_user_va_valid()` backed directly by upstream
      `agxw_profile_lookup(AGXW_PROFILE_J516C)` + `agxw_profile_user_range()`, and verify
      boundary rejection in `e2e_g15c_lifecycle.c`.
13. **Faking Unsupported Firmware/Encoder APIs**: Stubbing out MMIO access, ADT parsing,
    a G9R1-to-G15C shader/VDM encoder, or returning fake success from unimplemented hooks
    would mask real bring-up gaps.
    - *Mitigation*: Implement zero fake hardware or encoder stubs. Unresolved AuroraCsm
      platform hooks and the missing user-space G15C VDM/USC command encoder are declared
      honestly as unresolved prerequisites in `g9_agx_platform.h` and `README.md`.
