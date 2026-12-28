# J516c G15C graphics for AuroraCsm

The [optional firmware overlay](firmware/) handles actual hardware ownership,
user address translation, compute dispatch and readback. The standalone
library and lifecycle checks below build against the WDK-free Glass engine
and run offline. They cannot establish that a draw reached the GPU.

## Layout

| Path | Purpose |
| --- | --- |
| `firmware/` | Hardware admission, memory and cache handling, GPU lifecycle, overlay builder and G9R1 draw hook. |
| `dispatch/` | Encode the Mesa G15C loader, compute command stream and kernel arguments. |
| `submit/` | Map the GPU buffers, submit and retire each job, and exercise timeout and firmware-halt handling offline. |
| `src/g15c_sim.h` | Shared simulated T6031 registers, memory, mailbox and control rings for the two host executables. |
| `build.py` | Reference-only ARM64 `CLANGPDB` COFF compiler, archiver (`G9AgxG15c.lib`, `G9AgxG15cStandalone.lib`), symbol/alignment/stack auditor, and `lld-link` PE32+ UEFI closed-link probe. |
| `verify_e2e.py` | Repeatable end-to-end verification: no-vendoring gate, `build.py` ARM64 COFF + PE32+ EFI closed-link, and host E2E lifecycle run (plain C11 `-Werror` + ASan/UBSan). |
| `include/freestanding/string.h` | Minimal `<string.h>` declarations (`memcpy`/`memmove`/`memset`/`memcmp`) for `-ffreestanding -fno-builtin`. |
| `include/g9_agx_platform.h` | Public J516c freestanding contract, constants, struct-size query, and platform callback specification. |
| `src/g9_agx_g15c_compat.c` | Minimal 5-symbol bridge (`agxw_g17_boot_sleep`, `agxw_g17_boot_invalidate`, `agxw_g17_boot_invalidate_asid`, `agxw_g17_boot_read_context`, `agxw_g17_job_compute_evidence`) avoiding the multi-SoC G14/G16X/G17/G18 dispatchers and J813 generated graphs. |
| `src/g9_agx_j516c_contract.c` | Pure, fail-closed J516c resource/carveout validator, `agxw_g17_boot_config` builder, and Mesa/Glass user-VA / VDM range checks. |
| `src/g9_agx_libc_compat.c` | Optional `-ffunction-sections` `memcpy`/`memmove`/`memset`/`memcmp` object omitted from `G9AgxG15c.lib` and included in `G9AgxG15cStandalone.lib`. |
| `src/g9_agx_efi_link_probe.c` | Freestanding ARM64 `EFI_APPLICATION` (`EfiMain`) closed-link probe exercising all required G15C/UAT/profile/contract symbols across `/opt:ref`. |
| `src/e2e_g15c_lifecycle.c` | Zero-hardware host E2E lifecycle driver exercising real upstream `agxw_g15_boot_run`, `agxw_g15_boot_publish_context`, `agxw_g15_job_open`, `agxw_g15_job_submit`, `agxw_g15_job_service`, and `agxw_g15_boot_gpu_off` against an in-memory UAT-walking T6031 responder. |

---

## Referenced Upstream Units (Compiled Verbatim, Never Vendored)

From `<AURORA_SILICON>/drivers/AppleAgxWddm/core/`:

- Boot / RTKit / transport: `agxw_g15_boot.c`, `agxw_boot_common.c`, `agxw_rtkit_common.c`
- Job / UAPI command parsing: `agxw_g15_job.c`, `agxw_job_common.c`, `agxw_agx3_translate.c`, `agxw_agx3_compute.c`, `agxw_agx3_render.c`, `agxw_agx3_sksm.c`
- UAT page tables: `agx_uat.c`, `agxw_kernel_uat.c`
- J516c VA profile & contract: `agxw_profile.c`, `agxw_contract.c`

All units compile cleanly under:

```sh
clang --target=aarch64-windows-msvc -std=c11 -O2 -fshort-wchar \
  -ffreestanding -fno-builtin -fno-stack-protector -mno-stack-arg-probe \
  -mstrict-align -ffunction-sections -fdata-sections -Wall -Wextra -Werror
```

Because `g9_agx_g15c_compat.obj` supplies the 5 shared symbols otherwise
defined in `agxw_agx3_boot.c`/`agxw_agx3_job.c`, do **not** link `G9AgxG15c.lib`
together with `agxw_agx3_boot.obj` or `agxw_agx3_job.obj`.

---

## Build and E2E Verification

Choose a fresh output directory outside `Glass9x` and `AuroraSilicon`:

```sh
# Build ARM64 EDK II static libraries + ARM64 PE32+ UEFI closed-link probe
python3 -B drivers/graphics/agx/build.py \
  ../AuroraSilicon \
  /tmp/g9-agx-build

# Run full E2E verification (no-vendoring + ARM64 build + PE32+ EFI closed-link
# + plain & ASan/UBSan G15C lifecycle execution) and produce verifiable artifacts
python3 -B drivers/graphics/agx/verify_e2e.py \
  ../AuroraSilicon \
  /tmp/g9-agx-e2e

# Exercise compute retirement, guard pages, timeout and firmware halt
python3 -B drivers/graphics/agx/submit/verify_e2e.py \
  ../AuroraSilicon \
  /tmp/g9-submit-e2e

# Verify artifact integrity
(cd /tmp/g9-submit-e2e && shasum -a 256 -c evidence.sha256)
(cd /tmp/g9-agx-e2e && shasum -a 256 -c evidence.sha256)
```

Outputs in `<OUT>/arm64/`:

- `lib/G9AgxG15c.lib` — EDK II / `AuroraCsm` static library (unresolved symbols
  limited strictly to `memcpy`, `memmove`, `memset`; zero WDK/CRT/`__chkstk`/
  `_fltused` references).
- `lib/G9AgxG15cStandalone.lib` — self-contained archive including
  `g9_agx_libc_compat.obj` (zero unresolved symbols).
- `probe/g9_agx_link_probe.efi` & `.map` — real ARM64 PE32+ `EFI_APPLICATION`
  linked by `lld-link /machine:arm64 /subsystem:efi_application /entry:EfiMain
  /nodefaultlib /opt:ref /opt:icf` proving closed-link for `agxw_g15_boot_run`,
  `agxw_g15_job_open`, `agxw_g15_job_submit`, `agxw_g15_job_service`, UAT, and
  J516c profile/contract entrypoints with 0 DLL imports.
- `symbols.txt`, `codegen_audit.json`, `manifest.json`, `evidence.sha256`.

---

## Actual J516c Prerequisites (Hardware, Memory, Mesa/Glass ABI)

1. **Board & MMIO Identity (`T6031` / `Mac15,9` / G15C)**
   - `/chosen/chip-id == 0x6031`, `/chosen/board-id == 0x46`.
   - Fixed MMIO windows: `SGX` at `0x408000000` (`0x2000000` B) and `ASC` at
     `0x40a400000` (`0x6c000` B).
   - Cold admission requires `ASC_CPU_CONTROL (+0x44)` `RUN` bit (`0x10`) clear,
     PMGR `AFR` (`+0xe80100`) then `GFX` (`+0xe80110`) active (`0xf`),
     `SGX_START_POKE = 0x70001` (`+0xd14000`), hardware identity
     `ID_VERSION == 0x07041100`, `ID_COUNTS_1 == 0x0021040a` (4 clusters x 10
     cores, up to 40 active cores), and `GFXCAXI2AF` bit 0 set at
     `+0x1000104/+0x1000108`.
2. **7 iBoot Carveouts (16 KiB-aligned, pairwise disjoint, in `[0x100_0000_0000, 0x400_0000_0000)`, disjoint from OS/UEFI RAM)**
   - From `/arm-io/sgx`: `gfx-handoff` (`>= 0x648`), `gpu-region` (`>= 0x400`,
     TTBAT), `gfx-shared-region` (`>= 0x40000`, PTPB — must be zeroed before
     `ASC RUN`), `gfx-shared-l2-region` (`>= 0x4000`), `gfx-data` (`== 0x12c000`,
     **never written by host**), `gfx-data-shared-ro` (`== 0x8000`).
   - From `/arm-io/gfx-asc/segment-ranges[0]`: `gfx-text` (`== 0x60000`,
     **never written by host**; optional read-only peek at `+0x200` detects
     macOS 27.3 `RTKit-3514.60+` via `agxw_g17_fw_text_is_v27_3()`).
3. **Retained Physical Memory Budget (`agxw_g15_job_open`)**
   - Every firmware-visible page allocated after `ASC RUN` MUST remain retained
     until reboot (never freed or unmapped while ASC may have walked it).
   - `agxw_g15_boot_run` allocates **58** graph objects (**1,769,472 B / ~1.69 MiB**);
     `agxw_g15_job_open` for T6031 G15C allocates **548** job objects totaling
     **1,523,630,080 B (~1,453 MiB)** of physically contiguous, 16-KiB-aligned
     memory below `1ULL << 42` (`96 MiB` PB heap + `384 MiB` render UMA pool +
     `432 MiB` compute UMA pool + `16 x 32 MiB = 512 MiB` TPC/Tilemap/CT +
     compute/kernel slots), plus **~76** 16-KiB UAT page-table pages
     (**~1.19 MiB**). Reserve >= `1.5 GiB` (`G9_AGX_J516C_JOB_OPEN_RECOMMENDED_BYTES`)
     of free UEFI DRAM (disjoint from guest RAM and volatile RAM disk) before
     opening a G15C job session.
4. **Non-Snooping Cache Coherency (CRITICAL on T6031 G15C)**
   - The T6031 UAT table walker and ASC firmware do **not** snoop CPU write-back
     caches.
   - `ops.clean_poc` (`dc cvac` + `dsb sy`) is mandatory and enforced by
     `g9_agx_j516c_init_boot_config()`.
   - `uat_ops.write64` MUST clean each written PTE to PoC (`dc cvac`).
   - Firmware-shared buffers returned by `graph_ops.allocate` and
     `job_ops.allocate` (all purposes except `AGXW_G17_JOB_MEM_HOST`, which is
     CPU-only cached) MUST be mapped Write-Combined (`EFI_MEMORY_WC` via
     `EFI_CPU_ARCH_PROTOCOL.SetMemoryAttributes`, matching WDDM's
     `MmWriteCombined`) — leaving polled rings/stamps/work containers as WB
     cached without per-poll invalidation causes silent stalls on hardware.
5. **User-VM & Mesa/Glass AGX Address Layout (`AGXW_PROFILE_J516C`)**
   - 42-bit IAS / 42-bit OAS 3-level 16-KiB UAT (`ntasi_agx_uat_params_g15plus`).
   - Dual 32-MiB-aligned KMD-reserved driver ranges (matching Linux `g15/hw.rs`,
     `agxw_profile.c`, and Mesa `src/asahi/lib/agx_va_runtime_hole.h`):
     - Hole 1: `[0x10_0200_0000, 0x10_8000_0000)` (`PB_PAGE_LIST` & pass slots)
     - Hole 2: `[0x70_0000_0000, 0x71_0000_0000)` (`CLIENT_APERTURE`: UMA/PB/TPC/Tilemap/CT/work)
   - User VDM streams must live in `[0x10_0000_0000, 0x90_0000_0000)` outside
     the KMD holes (e.g. Mesa's compact alias window `[0x10_0080_0000, 0x10_0200_0000)`).
   - User USC shader base is fixed at `0x100_0000_0000` (1 TiB, `G15_USC_BASE`).
   - User VM context IDs for `agxw_g15_job_open` must lie in `5..62` with
     `TTBAT[ctx]` published beforehand via `agxw_g15_boot_publish_context()`.
6. **Stack & Threading Constraints**
   - Never place `struct agxw_g17_boot` (**51,496 B**) or `struct agxw_g17_job`
     (**479,992 B**) on a UEFI stack (`struct agxw_g15_boot_state` is
     **5,456 B**, allocated via `graph_ops.allocate`); use
     `g9_agx_j516c_struct_sizes()` and allocate from UEFI pool/pages.
   - Largest single G15C call frames on ARM64: `encode_fs_work` (`1488 B`),
     `agxw_g15_boot_run` (`1344 B`), `encode_ta_work` (`1312 B`), `open_common`
     (`1280 B`), `validate_render_cmd` (`1136 B`), `agxw_g15_job_submit`
     (`1088 B`), `agxw_g15_job_service` (`128 B`).
   - Single-threaded BSP polling only (matching `G9Radio.inc`); never call from
     secondary APs (which run with DRAM-only TTBR0 and zero MMIO).
   - No hardware interrupts (`ops.rx_pop = NULL`); `IRQ 992` (`agx_mbox`) stays
     masked and `IRQ 993` (`dcp_mbox`) / `AppleDisplay` remain untouched.
