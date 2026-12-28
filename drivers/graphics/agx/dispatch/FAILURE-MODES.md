# Failure Modes: Freestanding ARM64 G15C Compute Command Encoder (`Glass9x/drivers/graphics/agx/dispatch`)

The original encoder plan below is historical. The current encoder reads
the immutable loader and launch template emitted by Mesa. See
[the packer](../../pack_g15c.c) and [runtime encoder](g9_dispatch.c).

Written prior to implementing `g9_dispatch.h` and `g9_dispatch.c` (per `AGENTS.md`).
Grounded in:

- Verified J516c compiler artifacts:
  `g15c-verified/{triangle.code,libagx_shaders.h,build.json}` (`g9_triangle`,
  `AGX_CHIP_G15C`, `nr_gprs=102`, `workgroup_size=[8,8,1]`,
  `agx3_staging_halfs=0`, `rodata.base_uniform=24`, `rodata.size_16=6`)
- Upstream Mesa (`unified-windows/mesa/src/aurora/` and matching compiler tree
  `native-tools-ebfe71e46171-r2/tools/src/src/asahi/`):
  `lib/agx_abi.h`, `lib/agx_chip.{h,c}`, `lib/agx_linker.c`,
  `lib/agx_ioto_load_core.{h,c}`, `lib/agx_ioto_state_core.{h,c}`,
  `lib/agx_ioto_program_core.{h,c}`, `lib/agx3_compute_program_core.{h,c}`,
  `lib/agx3_cdm_direct_launch_semantic_core.{h,c}`, `lib/agx3_cdm_decode_core.{h,c}`,
  `compiler/agx3_compute_program.c`, `compiler/agx3_ioto_uniform_program.c`,
  `compiler/agx3_ioto_load_packer.c`, `drm-shim/asahi_agx3b_stream_validator.c`
- Upstream KMD (`AuroraSilicon/drivers/AppleAgxWddm/core/`):
  `agxw_g15_job.{h,c}`, `agxw_agx3_compute.{h,c}`, `agxw_job_common.c`,
  `agxw_agx3_params.c`, `agxw_agx3_uapi.h`
- Glass9x caller and sibling submitter:
  `drivers/graphics/agx/firmware/platform.c`, `drivers/graphics/agx/submit/FAILURE-MODES.md`

---

## 1. USC Window, Code Container, and Helper-Page Failure Modes

1. **Clobbering the Submitter's USC Base Helper Page at `usc + 0x3c000`**:
   On J516c (4 clusters x 10 cores), Mesa's `g17p_default_profile_prefix` executes
   `cndcall 0x100_0000_0100 + 16 * (16 * cluster + core)` on every dispatch.
   When the submitter maps `G9_USC_VA = 0x100_0010_0000`, it populates the last
   16 KiB page of the 256 KiB `usc` backing (`usc + 0x3c000..0x3ffff`) with the
   G15C USC window base helper page and maps that page at `0x100_0000_0000`.
   Zeroing the entire 256 KiB `usc` buffer inside `g9_dispatch()` would destroy
   the helper page and cause an immediate GPU hang or fault on clusters 2-3.
   - *Mitigation*: Strictly confine `g9_dispatch()` writes inside `usc` to the
     lower 240 KiB (`[0x00000, 0x3c000)`) when `usc_va != 0x100_0000_0000`, and
     never touch `[0x3c000, 0x40000)`. When `usc_va == 0x100_0000_0000`, place
     the G15C USC base page at `+0x0000`, zeroed guard page at `+0x4000`, code
     container at `+0x8000`, and Ioto loader at `+0x18000` (still leaving
     `[0x3c000, 0x40000)` untouched). Also export `g9_dispatch_init_usc_base_page()`
     so any caller can build the exact G15C base page cleanly.
2. **Wrong Code Entry Offset or Rodata Offset**:
   `triangle.code` is an AGX3 code container (`0x340` lead + `0x40` block header +
   `0x40` constant program + 64-byte-padded main shader + 12-byte rodata padded to
   16 bytes). Pointing `LDSHDR` at container base (`+0x000`) instead of `+0x3c0`
   (960) or hardcoding `rodata_offset` without deriving `0x340 + block_size`
   executes helper NOPs or binds garbage constants (breaking the fixed-point edge
   bias `-131072` and alpha `0xff000000`).
   - *Mitigation*: Derive `shader_va = code_base_va + 0x3c0` and
     `rodata_va = code_base_va + 0x340 + block_size`, and validate the entire
     container framing before writing any GPU memory.
3. **Accepting Corrupt, Truncated, Non-G15C, or Oversized Compiler Output**:
   Passing a G17P/M5/G18G container, truncated blob, bad block size, missing
   AGX3b stop terminator, non-zero trailing code padding, or truncated rodata
   tail would execute arbitrary instructions on silicon.
   - *Mitigation*: Perform bounded, fail-closed validation of `code`/`code_bytes`:
     - Exact match of the 832-byte (`0x340`) G15C 10-slot container lead (dword
       `0x340`, zero header padding, `0x0006` NOP filler, both 10-slot helper
       tables + 2 terminals each, trailing NOPs).
     - CODE block header at `+0x340`: `block_size >= 0xc0`, `(block_size & 63) == 0`,
       `block_size <= code_bytes - 0x340`, zero header bytes `+0x344..+0x37f`.
     - Exact 64-byte compute constant program at `+0x380..+0x3bf` (16-byte Apple
       compute constant program + 48 `0x0006` NOP bytes).
     - Bounded main shader span `shader_span = block_size - 0x80`: non-zero
       entry word at `+0x3c0`, valid AGX3b 4-byte `stop` (`0x0e 0x00 0x00 0x00`)
       immediately preceding all-zero trailing padding within `shader_span`.
     - Bounded rodata tail at `rodata_off = 0x340 + block_size`:
       `code_bytes - rodata_off >= 12` and `<= 64`, with any padding bytes past
       the 12-byte `g9_triangle` rodata zeroed.
     - Container + 64-byte-aligned Ioto loader fits strictly below `0x3c000`.
4. **Missing Bit 40 on USC Program VA**:
   Hardware requires bit 40 set on the Ioto program VA (`usc_va` inside the 4 GiB
   window `[0x100_0000_0000, 0x101_0000_0000)`). Below `2^40`, CDM launch word 3
   low byte is 0 and G15C/G17P hardware faults before the first instruction.
   - *Mitigation*: Reject any `usc_va` outside
     `[0x100_0000_0000, 0x101_0000_0000 - 0x40000]` or not 16 KiB aligned.

## 2. G15C GPU0 Ioto State Loader & Uniform ABI Failure Modes

5. **Wrong Uniform Base Offset (`start_halfs = 0` vs `12`)**:
   AGX3 precompiled OpenCL kernels rebase arguments by
   `AGX_ABI_AGX3_PRECOMP_ARG_HALFS = 12` (preserving texture pointers `0..7` and
   hardware-preloaded shared base `8..11`). Loading `packet`/`dst`/`width`/`height`
   into halves `0..11` corrupts the ABI and causes the kernel to read uninitialized
   uniforms and fault on address 0.
   - *Mitigation*: Bind `args` (24 bytes = 12 halves) to uniform halves `12..23`
     and `rodata` (12 bytes = 6 halves) to uniform halves `24..29`.
6. **Wrong `LDIMM` Short/Long Form Selection**:
   Mesa's GPU0 Ioto `agx_ioto_load_pack_ldimm()` emits 2-byte `LDIMM_EP0` when
   `dest_half < 32 && immediate < 128` (for example, `args_va >> 32 == 0x10 < 128`
   at `dest_half = 2`), and 8-byte `LDIMM_EP1` otherwise. Always emitting 8 bytes
   or mis-scattering immediate bits causes instruction-stream desync or wrong
   64-bit load addresses.
   - *Mitigation*: Implement exact GPU0 `LDIMM_EP0`/`LDIMM_EP1` bit scattering
     matching `agx_ioto_load_pack_ldimm()` and verify byte-for-byte against
     Mesa across both short- and long-immediate addresses.
7. **Base/Data Register Overlap or Missing Completion-Slot Drain**:
   Landing `LDDEV` loaded data onto the base-address GPRs or omitting the 4 GPU0
   NOPs (first NOP waiting on physical completion slot 2: `0x0806`, then 3x
   `0x0006`) corrupts pointer registers or copies stale GPRs into uniform halves.
   - *Mitigation*: Reserve disjoint base/data GPR ranges identical to Mesa's
     `agx_ioto_load_core` (`base=0/data=4` for chunk 0, cached `base=0/data=16`
     with `+16` byte offset for chunk 1, `base=20/data=24` for rodata chunk 2),
     emit sorted 14-byte inline `LDDEV`s on completion slot 2, followed by the
     exact 8-byte GPU0 NOP drain, 28-byte Type-0 tail (`SPECLM` + `LDSHDR` +
     `SPECTPR` with `compiler_d = 0, spill = 0`), 48-byte
     `g17p_default_profile_prefix`, 9x 4-byte `COPY_EP0`, 10-byte
     `g17p_default_profile_suffix`, and 4-byte `0x0e` terminator.

## 3. CDM Stream & `agxw_g15_job_submit_compute` Payload Failure Modes

8. **Wrong G15C Direct Launch Layout or Grid Mode**:
   For G15C (`AGX_CHIP_G15C`) without thread-invariant spill (`word1_payload == 0`),
   Mesa's matching compiler oracle (`native-tools-ebfe71e46171-r2`) and
   `asahi_g15s_stream_gate.c` emit and validate the 40-byte G15 direct launch
   record (`word0 = 0x00080000`; `word1 = (uint32_t)(program_va >> 32) << 16`;
   `word2 = (uint32_t)(program_va >> 6)`; `word3 = 0x00000040`;
   `global = {width, height, 1}` in global threads; `local = {8, 8, 1}`).
   Using wrong upper-address packing, wrong `word3`, or workgroup-count grid
   dimensions corrupts dispatch geometry or causes stream-gate rejection.
   - *Mitigation*: Emit the exact G15C direct-launch encoding and global-thread
     grid (`AGX3_CDM_DIRECT_GRID_GLOBAL_THREADS`), matching Mesa's G15C oracle
     and `asahi_g15s_stream_gate_compute()` byte-for-byte.
9. **Missing G15C Wide-Visibility Barrier (`0x600215fe`)**:
   Without the post-dispatch G15C strong wide-visibility barrier (`flags=5`,
   `wide_visibility=true` -> `0x600215fe`), pixel writes to `dst_va` remain in
   GPU VA-tagged caches after compute stamp retirement, causing CPU readback to
   observe stale pixels.
   - *Mitigation*: Always append `0x600215fe` immediately after the 40-byte
     direct launch record, followed by the 4-byte CDM stream terminator
     `0x40000000` (48 bytes total).
10. **Wrong `cdm_ctrl_stream_end` or Payload Size for `agxw_g15_job_submit_compute`**:
    `agxw_g15_job.c` validates `payload_bytes` against
    `AGXW_G17_UAPI_COMPUTE_SIZE` (200 bytes = `drm_asahi_cmd_compute_with_prior`),
    requires `cdm_ctrl_stream_base < cdm_ctrl_stream_end` with 4-byte alignment
    and writes `cdm_ctrl_stream_end - 4` as the CDM terminator VA (`+0x7a0`).
    Setting `end = base + 44` points the terminator register at the barrier word
    instead of `0x40000000` and truncates termination; setting wrong payload
    size fails `agxw_g17_parse_compute_command()`.
    - *Mitigation*: Populate the exact 200-byte `drm_asahi_cmd_compute_with_prior`
      payload with `flags=0`, `sampler_count=0`, `cdm_ctrl_stream_base = cdm_va`,
      `cdm_ctrl_stream_end = cdm_va + 48`, all remaining fields zero, and write
      `*payload_bytes = 200` on success (rejecting input `*payload_bytes < 200`
      or `> 4096`? Wait: reject `< 200`, accept up to caller's 4096-byte buffer).

## 4. Bounds, Alignment, VA-Hole, and Freestanding ABI Failure Modes

11. **Out-of-Bounds Dimensions or 4 MiB Surface Overflow**:
    `width == 0`, `height == 0`, `width > 1280`, `height > 800`, or
    `width * height * 4 > 4 MiB` would cause out-of-bounds GPU stores past the
    mapped 4 MiB `dst` buffer or illegal zero-sized CDM grids.
    - *Mitigation*: Enforce `1 <= width <= 1280`, `1 <= height <= 800`, and
      `(uint64_t)width * height * 4 <= 4 MiB` before writing any output.
12. **Invalid, Unaligned, Overlapping, or KMD-Hole Virtual Addresses**:
    `arena_va`, `packet_va`, or `dst_va` landing in J516c KMD Hole 1
    `[0x10_0200_0000, 0x10_8000_0000)` or Hole 2
    `[0x70_0000_0000, 0x71_0000_0000)`, outside 42-bit user VA space
    `[0x4000, (1ULL<<42) - 0x8000)`, unaligned, wrapping 64-bit arithmetic, or
    overlapping each other causes KMD rejection or GPU memory corruption.
    - *Mitigation*: Validate every VA range (no wrap, proper alignment, within
      valid J516c user range, outside both KMD holes, pairwise disjoint across
      `arena`, `usc`, `packet`, and `dst`) and fail closed without touching
      caller buffers on error.
13. **Freestanding ARM64 EDK II ABI Violations**:
    Using libc outside `memcpy`/`memset`/`memmove`/`memcmp`, floating-point,
    large stack frames (`__chkstk`), or unaligned typed pointer stores breaks
    EDK II linking (`-ffreestanding -fno-builtin -mstrict-align`) or traps on
    device/non-cached memory.
    - *Mitigation*: Use pure C11 freestanding code with `<stddef.h>`,
      `<stdint.h>`, `<string.h>` only, bytewise little-endian stores, minimal
      stack usage (< 512 bytes), and verify with the exact `agx/build.py`
      `aarch64-windows-msvc` flags and `llvm-nm` undefined-symbol audit.
