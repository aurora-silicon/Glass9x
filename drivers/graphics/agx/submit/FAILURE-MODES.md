# Failure Modes: Freestanding ARM64 G15C User UAT Mapping & Compute Submission (`Glass9x/drivers/graphics/agx/submit`)

The original mapping sizes below refer to the triangle-only prototype.
The [current contract](g9_submit.h) reserves a 528 KiB packet and 8 MiB
output for color and depth. The end-to-end check walks 578 pages.

Written prior to implementing `g9_submit.h` / `g9_submit.c` (per `AGENTS.md`).
Grounded in:

- `AuroraSilicon/drivers/AppleAgxWddm/core/`: `agxw_g15_boot.{h,c}`,
  `agxw_g15_job.{h,c}`, `agxw_boot_common.{h,c}`, `agxw_job_common.{h,c}`,
  `agxw_kernel_uat.{h,c}`, `agx_uat.{h,c}`, `agxw_profile.{h,c}`,
  `agxw_agx3_compute.{h,c}`, `kmd_uapi.h`
- `AuroraSilicon/drivers/AppleAgxWddm/km/`: `AppleAgxWddmUnifiedGpu.c`,
  `AppleAgxWddmUnifiedRender.c`, `AppleAgxWddmUat.c`
- `Glass9x/drivers/graphics/agx/`: `FAILURE-MODES.md`, `include/g9_agx_platform.h`,
  `src/g9_agx_g15c_compat.c`

---

## 1. Upstream ABI & Callback Mismatch Failure Modes

1. **Struct/Field Name Drift (`ops->opaque` vs `ops->context`)**:
   Upstream `struct agxw_g17_job_ops` (`agxw_agx3_job.h`) names its platform
   pointer field `context`, not `opaque` (matching `agxw_g17_boot_ops.context`
   and `agxw_kernel_uat_ops.context`).
   - *Mitigation*: Use the real upstream types `struct agxw_g17_boot` and
     `struct agxw_g17_job_ops` (`ops->context`) directly, and document the field
     name explicitly for the caller.
2. **Missing Mandatory Boot, UAT, or Job Callbacks**:
   Calling `agxw_kernel_uat_configure_geometry()`, `agxw_g15_boot_publish_context()`,
   or `agxw_g15_job_open_compute()` with incomplete `boot->ops`,
   `boot->config.uat_ops`, or `ops` crashes or silently skips PoC cache cleaning
   on non-snooping T6031.
   - *Mitigation*: Fail closed in `g9_submit_init()` before mutating any state if
     `boot` is not a live, un-faulted G15C boot (`boot->running && !boot->faulted
     && !boot->powered_off && boot->g15 != NULL && boot->config.is_g15c == 1u`),
     or if any required callback in `boot->ops` (`barrier`, `tlbi_all`,
     `clean_poc`, `sleep_us`, `stall_us`, `counter`), `boot->config.uat_ops`
     (`context`, `allocate_page`, `free_page`, `read64`, `write64`, `sync_tlbi`,
     `resolve_page`), or `ops` (`allocate`, `read_physical`) is NULL.
3. **Opaque `cpu_cookie` Dereference on User Root Pages**:
   `struct agxw_kernel_uat_page::cpu_cookie` is owned by `boot->config.uat_ops`;
   assuming it can always be cast to a raw host pointer breaks platforms where
   `uat_ops.read64`/`write64` mediate page-table access.
   - *Mitigation*: Allocate user L1 roots (`ttb0`, `ttb1`) via
     `boot->config.uat_ops.allocate_page(ctx, 1u, &root)` (falling back to
     `ops->allocate(ops->context, AGXW_G17_JOB_MEM_ROOT, 0x4000, &mem)` only if
     `allocate_page` rejects `level == 1`), and clear/PoC-clean every L1 entry
     through `boot->config.uat_ops.write64` on the primary path.

## 2. User VA Placement, Mapping & UAT Capacity Failure Modes

4. **VA Collision with G15C KMD Driver Holes or Missing USC Window Placement**:
   Mapping any renderer buffer inside KMD Hole 1
   `[0x10_0200_0000, 0x10_8000_0000)` or Hole 2
   `[0x70_0000_0000, 0x71_0000_0000)` collides with `agxw_g15_job_open_compute()`'s
   464 internal KMD mappings (`VA_PRE_META_BASE`, `VA_PB_PAGES`, `VA_RPOOL`,
   `VA_CPOOL`, `VA_TPC`, `VA_TILEMAP`, `VA_CT`, `VA_PB_HEAP`, `VA_CP_WORK`).
   Placing `G9_USC_VA` outside `[0x100_0000_0000, 0x101_0000_0000)` or at zero
   offset from `G15_USC_BASE` breaks 32-bit USC offset addressing.
   - *Mitigation*: Place all 4 VAs strictly inside `AGXW_PROFILE_J516C` user VA
     space with unmapped guard gaps and natural >= size alignment:
     - `G9_ARENA_VA      = 0x0010_0080_0000` (256 KiB, compact window below Hole 1, RW)
     - `G9_PACKET_VA     = 0x0040_0000_0000` (16 KiB, `data_start`, 4080 KiB guard, RO)
     - `G9_DST_VA        = 0x0040_0040_0000` (4 MiB, 4 MiB-aligned, 1280x800x4 fits, RW)
     - `G9_USC_HELPER_VA = 0x0100_0000_0000` (16 KiB, exact USC base, UX/RO alias to `usc_pa + 0x3c000`)
     - `G9_USC_VA        = 0x0100_0010_0000` (256 KiB, +1 MiB inside 1 TiB USC window, UX/RO)
     Verify via `_Static_assert` and runtime `agxw_profile_user_range()`, and
     re-verify all 5 mappings survive `agxw_g15_job_open_compute()` intact.
5. **Under-Sized `dst` Mapping (`2 MiB` vs `4 MiB`)**:
   A `1280 x 800 x 4 = 4,096,000 B` surface overflows a 2 MiB mapping and causes
   an immediate GPU GMMU page fault on pixel stores past row 409.
   - *Mitigation*: Map exactly `4 MiB` (`256 x 16 KiB = 0x400000 B`) at
     `G9_DST_VA` in a single `agxw_kernel_uat_map_pages()` call (using a 256-entry
     static BSS page list and journal) and verify every one of the 256 leaves.
6. **Exceeding `AGXW_KERNEL_UAT_MAX_MAPPINGS` (512) or `AGXW_KERNEL_UAT_MAX_TABLES` (256)**:
   `agxw_g15_job_open_compute()` consumes 464 mapping entries and ~63 table pages
   in the user mapper on T6031. Splitting our 4 buffers into per-page mappings
   (`16 + 16 + 1 + 256 = 289` mappings) would exhaust the 512-entry limit during
   `agxw_g15_job_open_compute()` (`464 + 289 = 753 > 512`).
   - *Mitigation*: Map each buffer as ONE contiguous `agxw_kernel_uat_map_pages()`
     call (4 mapping entries total: `4 + 464 = 468 <= 512`) and group `packet` +
     `dst` inside the same 32 MiB L3 span (6 table pages total for all 4 buffers).
7. **Invalid, Overlapping, Misaligned, or Carveout-Colliding Physical Buffers**:
   Passing non-16-KiB-aligned PAs, PAs `>= 1ULL << 42` (outside 42-bit T6031 OAS),
   mutually overlapping `arena`/`usc`/`packet`/`dst` buffers, or buffers
   overlapping any of the 7 iBoot carveouts causes silent corruption or SError.
   - *Mitigation*: Validate alignment, 42-bit bounds, non-zero base, pairwise
     disjointness across all 4 buffers, and disjointness from all populated iBoot
     regions in `boot->config` before allocating or mutating anything.
8. **Incorrect User UAT Protection Bits**:
   Wrong AP/OS/nG/AttrIndex bits fail `agxw_job_check_range()` (which requires
   `OS=1, AP=2, nG=1`) or allow firmware/GPU permission violations.
   - *Mitigation*: Encode protections exclusively via upstream
     `ntasi_agx_uat_user_protection()`: RW (`true, true`) for `arena` and `dst`,
     RO (`true, false`) for `usc` and `packet`. Verify every leaf PTE matches
     `ntasi_agx_uat_pte_encode()` bit-for-bit.

## 3. Non-Snooping Cache Coherency, Job Creation & Polling Failure Modes

9. **Faking a Render Job Instead of Using Compute-Only Open**:
   Calling `agxw_g15_job_open()` with a fabricated render command allocates/checks
   render state unnecessarily and violates the compute-only contract.
   - *Mitigation*: Use upstream `agxw_g15_job_open_compute()` directly with a
     minimal valid `struct ntasi_kmd_uapi_cmd_compute` pointing at `[G9_ARENA_VA,
     G9_ARENA_VA + 4)` (validated for session admission, never executed on GPU).
10. **Non-Snooping T6031 CPU Cache Stale Data Before Submit or After Retire**:
    T6031 GPU DMA and UAT walkers do not snoop CPU write-back caches.
    - *Mitigation*: Clean user UAT writes via `boot->config.uat_ops.write64` and
      TTBAT via `agxw_g15_boot_publish_context()`; issue `agxw_boot_clean_poc()`
      on `arena`, `usc`, `packet`, `dst` plus `agxw_boot_barrier()` prior to
      `agxw_g15_job_submit_compute()`, and `agxw_boot_barrier()` after proven
      retirement. Document that `dst` must be mapped `EFI_MEMORY_WC` (or
      invalidated by the caller after `g9_submit_compute()` if WB-cached).
11. **Unbounded Polling, Fake Retirement, or Stale Tag Match**:
    Polling without both time and iteration bounds can hang the BSP forever if
    `CNTPCT_EL0` stalls or ASC stops responding; accepting `SERVICE_IDLE` or a
    mismatched tag masks lost work.
    - *Mitigation*: Initialize `retired_tag = ~(uint64_t)tag`, poll
      `agxw_g15_job_service()` in 50 us steps bounded by both a 10 s counter
      deadline and 200,000-iteration backstop, require `AGXW_G17_JOB_SERVICE_RETIRED`
      with `retired_tag == (uint64_t)tag`, `job.compute_generation == expected_gen`,
      `agxw_g15_job_compute_generation_retired_proven()`, and
      `agxw_g15_job_retirement_proven()`.
12. **Wedged / Half-Failed Session After Timeout or Firmware Halt**:
    Leaving `boot` running or `g_submit` accepting new submits after a timeout
    or firmware halt risks DMA corruption on subsequent calls.
    - *Mitigation*: On any timeout, firmware halt, or unexpected `IDLE` while in
      flight, invoke `agxw_g15_job_fail_stop()` (which captures GMMU/CDM fault
      diagnostics and stops ASC while retaining all allocations), latch
      `g_submit.faulted = 1u`, and refuse all subsequent `g9_submit_compute()`
      calls.
13. **UEFI Stack Overflow or Freestanding ARM64 Codegen Violations**:
    Placing `struct agxw_g17_job` (~480 KiB), `struct agxw_kernel_uat_mapper`
    (~12.4 KiB), or the 256-entry UAT journal (~14 KiB) on a UEFI stack overflows
    immediately; emitting `__chkstk`, `_fltused`, CRT imports, or unaligned SIMD
    stores breaks EDK II linking or traps on hardware.
    - *Mitigation*: Keep all persistent state in static `.bss`, compile with the
      exact `agx/build.py` `aarch64-windows-msvc` freestanding flags, audit
      symbols/disassembly/stack frames, and verify ARM64 PE32+ `EFI_APPLICATION`
      closed-link via `lld-link /nodefaultlib`.
