# Glass9x DDRAW `VidMem*` Heap Manager ABI & Failure Modes

Pre-implementation ABI record and failure-mode analysis (per repository testing
policy in `AGENTS.md`) for the six `DDRAW.DLL` video-memory heap exports
required by retail Windows 98 SE `DSOUND.DLL`.

## 1. Established Win98 SE ABI & Calling Convention

Verified directly against retail Windows 98 SE `DSOUND.DLL` (imports from
`DDRAW.dll` and all call sites) and retail Windows 98 SE `DDRAW.DLL`
(`BASE4.CAB`, 1999-04-23, `ImageBase = 0xbaaa0000`), cross-checked with
`<dmemmgr.h>` (`VMEMHEAP`, `VMEML`, `VMEMR`).

All six functions use the **`WINAPI` (`__stdcall`)** calling convention and are
exported **undecorated** from `DDRAW.DLL` (declared with `@N` in `ddraw.def`
and stripped via `-Wl,--kill-at` / `dlltool -k`):

| Export | `.def` entry | Callee stack pop | Prototype |
|---|---|---|---|
| `VidMemInit` | `VidMemInit@20` | `ret 0x14` (20 B) | `LPVMEMHEAP WINAPI VidMemInit(DWORD flags, FLATPTR start, FLATPTR width_or_end, DWORD height, DWORD pitch)` |
| `VidMemFini` | `VidMemFini@4` | `ret 0x04` (4 B) | `void WINAPI VidMemFini(LPVMEMHEAP pvmh)` |
| `VidMemAlloc` | `VidMemAlloc@12` | `ret 0x0c` (12 B) | `FLATPTR WINAPI VidMemAlloc(LPVMEMHEAP pvmh, DWORD width, DWORD height)` |
| `VidMemFree` | `VidMemFree@8` | `ret 0x08` (8 B) | `void WINAPI VidMemFree(LPVMEMHEAP pvmh, FLATPTR ptr)` |
| `VidMemAmountFree` | `VidMemAmountFree@4` | `ret 0x04` (4 B) | `DWORD WINAPI VidMemAmountFree(LPVMEMHEAP pvmh)` |
| `VidMemLargestFree` | `VidMemLargestFree@4` | `ret 0x04` (4 B) | `DWORD WINAPI VidMemLargestFree(LPVMEMHEAP pvmh)` |

### Verified Retail Semantics

1. **Heap mode flags (`VMEMHEAP.dwFlags`)**:
   - `VMEMHEAP_LINEAR` (`0x1`): 1D linear byte heap over `[start, width_or_end]`
     where `width_or_end` is an **inclusive end address** (`dwTotalSize =
     (end - start) + 1`, verified in Win98 SE `linVidMemInit` at `0xbaad3752`:
     `sub esi, ebx; inc esi; mov [edi+0x10], esi`). `height` and `pitch` are
     unused (`DSOUND.DLL` passes `0, 0`).
   - `VMEMHEAP_RECTANGULAR` (`0x2`): 2D rectangular heap starting at `start`
     with `width = (DWORD)width_or_end`, `height`, and byte `stride = pitch`
     (`dwTotalSize = height * pitch`, verified in Win98 SE `rectVidMemInit` at
     `0xbaad3170`).
   - `VMEMHEAP_ALIGNMENT` (`0x4`): optional modifier flag permitted alongside
     `VMEMHEAP_LINEAR` or `VMEMHEAP_RECTANGULAR`.
2. **Retail `DSOUND.DLL` call patterns**:
   - `VidMemInit(VMEMHEAP_LINEAR, fpStart, fpEnd, 0, 0)` -> `NULL` maps to
     `E_OUTOFMEMORY` (`0x8007000E`).
   - `VidMemAlloc(pvmh, size + pad, 1)` -> `0` maps to `E_OUTOFMEMORY`.
   - `VidMemFree(pvmh, ptr)` -> frees previously allocated `FLATPTR`.
   - `VidMemAmountFree(pvmh)` -> reports total free bytes (`DSCAPS::dwFreeHwMemBytes`).
   - `VidMemLargestFree(pvmh)` -> reports largest contiguous free block
     (`DSCAPS::dwMaxContigFreeHwMemBytes`).
   - `VidMemFini(pvmh)` -> destroys heap on device teardown.
3. **Allocation rounding & query semantics**:
   - Linear `VidMemAlloc(pvmh, width, height)` rounds `width * height` up to a
     4-byte multiple (`((width * height) + 3) & ~3`), verified in Win98 SE
     `linVidMemAlloc` (`0xbaad3932`).
   - Rectangular `VidMemAlloc(pvmh, width, height)` rounds `width` up to a
     4-byte multiple, rejects `width >= 0x7fff` or `height >= 0xffff`, and
     computes `ptr = start + y * stride + x`.
   - `VidMemAmountFree` sums `VMEML.size` for linear heaps and sums
     `VMEMR.cx * VMEMR.cy` for rectangular heaps.
   - `VidMemLargestFree` returns the largest single free block size for linear
     heaps and `0` for rectangular heaps (verified in Win98 SE `0xbaabf311`).
4. **Public `VMEMHEAP` / `VMEML` / `VMEMR` prefix compatibility**:
   - `G9VidMemHeap` embeds `VMEMHEAP` at offset `0` so `dwFlags` (`+0x00`),
     `stride` (`+0x04`), `freeList` (`+0x08`), `allocList` (`+0x0C`),
     `dwTotalSize` (`+0x10`), and `Alignment` (`+0x24`) match `<dmemmgr.h>` and
     retail Win98 SE `DDRAW.DLL` (`dwFlags`..`dwTotalSize` verified at
     `+0x00..+0x10`).
   - Linear `freeList` / `allocList` use `VMEML` nodes (`next` `+0`, `ptr` `+4`,
     `size` `+8`).
   - Rectangular `freeList` / `allocList` use `VMEMR` circular doubly-linked
     lists with sentinel `size == 0x7FFFFFFF` matching retail Win98 SE.

## 2. Failure Modes & Mitigations

1. **FM-VM1: Calling convention, stack cleanup, or export-name mismatch**
   - *Failure*: `cdecl` linkage, wrong parameter count, or decorated `@N`
     exports cause Win9x loader `ERROR_GEN_FAILURE` (31) when loading
     `DSOUND.DLL` (blocking `3DMark2000.exe` via `sndmfc.dll -> DSOUND.DLL ->
     DDRAW.DLL`) or corrupt caller ESP on return.
   - *Mitigation*: Define all 6 exports as `WINAPI` with exact parameter lists,
     append `VidMemInit@20`, `VidMemFini@4`, `VidMemAlloc@12`, `VidMemFree@8`,
     `VidMemAmountFree@4`, `VidMemLargestFree@4` to `ddraw.def` (`--kill-at`),
     assert `VidMemAlloc`/`VidMemFree` prototype identity against `<dmemmgr.h>`,
     and verify undecorated export names and `ret 0x..` stack pops in the built
     PE32 binary.

2. **FM-VM2: Linear inclusive-end off-by-one and 32-bit wraparound**
   - *Failure*: Computing `end - start` instead of `(end - start) + 1` drops 1
     byte from every linear heap; omitting `end < start`, `start == 0`, or
     `end - start == 0xFFFFFFFF` checks causes underflow/overflow or returns
     `FLATPTR 0` (indistinguishable from allocation failure and unfreeable).
   - *Mitigation*: Reject `start == 0`, `end < start`, and
     `(end - start) == 0xFFFFFFFFu`. Check `width > (0xFFFFFFFFu - 3u) / height`
     before computing `((width * height) + 3u) & ~3u`. Perform neighbor
     adjacency checks using unsigned subtraction (`blk->ptr >= f->ptr &&
     (blk->ptr - f->ptr) == f->size`) so end addresses up to `0xFFFFFFFF` never
     wrap.

3. **FM-VM3: Invalid flags or rectangular dimension / address overflow**
   - *Failure*: `flags == 0`, both `LINEAR` and `RECTANGULAR` set, unknown flag
     bits, zero `width`/`height`/`pitch`, `width > pitch`, `width >= 0x7fff`,
     `height >= 0xffff`, or `height * pitch` / `start + total_size - 1`
     overflowing 32 bits corrupts `VMEMR.size` (colliding with sentinel
     `0x7FFFFFFF`) or wraps `FLATPTR`.
   - *Mitigation*: Require `(flags & ~0x7u) == 0u` and exactly one of
     `VMEMHEAP_LINEAR` or `VMEMHEAP_RECTANGULAR`. Validate `start != 0`,
     `0 < width <= pitch`, `width < 0x7fffu`, `0 < height < 0xffffu`,
     `height <= 0xFFFFFFFFu / pitch`, and `start <= 0xFFFFFFFFu - (total - 1u)`.

4. **FM-VM4: Unbounded metadata growth or partial-failure list corruption**
   - *Failure*: Unbounded node allocation under fragmentation exhausts process
     memory or creates unbounded scan/coalesce latency; OOM mid-split after
     unlinking a free block loses address space permanently.
   - *Mitigation*: Cap active heaps (`G9VM_MAX_HEAPS = 64u`) via i486
     `lock xaddl` and cap metadata nodes per heap (`G9VM_MAX_NODES = 4096u`).
     Allocate all required split nodes **before** mutating `freeList` or
     `allocList` so `VidMemAlloc` is atomic on OOM or cap exhaustion. Exact-fit
     allocations and `VidMemFree` reuse/free existing nodes and never allocate.

5. **FM-VM5: Incomplete coalescing or fragmentation leakage**
   - *Failure*: Merging only one neighbor on `VidMemFree` (e.g. freeing the
     middle block between two free blocks) permanently fragments the heap so
     `VidMemLargestFree` never recovers to `dwTotalSize`. Failing to maintain
     ascending size order breaks best-fit allocation.
   - *Mitigation*: Linear `VidMemFree` merges with both left and right adjacent
     free blocks in a single pass and re-inserts in ascending `(size, ptr)`
     order. Rectangular `VidMemFree` iteratively merges exact shared horizontal
     or vertical edges until fixpoint (strictly decreasing `node_count` on each
     merge) and keeps `freeList` sorted by area.

6. **FM-VM6: NULL handle, invalid/double free, or use-after-`VidMemFini`**
   - *Failure*: Passing `NULL`, a freed heap, `ptr == 0`, an unallocated
     address, or freeing the same `FLATPTR` twice crashes or double-inserts a
     region into `freeList` (causing overlapping future allocations and
     `VidMemAmountFree > dwTotalSize`).
   - *Mitigation*: Validate `pvmh != NULL` and private magic
     (`G9VM_MAGIC_HEAP`) in every entry point; clear magic before freeing in
     `VidMemFini`. `VidMemFree` ignores `ptr == 0` and only frees an exact
     `allocList` match.

7. **FM-VM7: Concurrency races and Win95 i486 freestanding PE32 constraints**
   - *Failure*: Concurrent `VidMem*` calls race on linked lists; accidental CRT
     calls (`memset`/`memcpy`), non-i486 opcodes (`cmov`/`rdtsc`/`xmm`),
     post-Win95 imports, or port I/O break `DDRAW.DLL` verification and Win95
     compatibility.
   - *Mitigation*: Guard per-heap state with Win95-safe `CRITICAL_SECTION`
     (`InitializeCriticalSection` / `EnterCriticalSection` /
     `LeaveCriticalSection` / `DeleteCriticalSection` from `KERNEL32.dll`) and
     metadata allocations with `GlobalAlloc(GPTR, ...)` / `GlobalFree(...)`.
     Avoid CRT/builtins and verify compiled `DDRAW.DLL` with the full `Makefile`
     `verify` criteria (i486 ISA, Win95 imports only, zero CRT, undecorated
     exports, `.reloc`, PE32 `BaseOfData != 0`).

8. **FM-VM8: Linear 4-byte rounding vs unaligned heap sizes**
   - *Failure*: Requesting `9` bytes from a `10`-byte linear heap rounds to `12`
     bytes; subtracting without checking `node->size >= alloc_size` underflows.
   - *Mitigation*: Compute rounded `alloc_size = (bytes + 3u) & ~3u` up front
     and strictly require `node->size >= alloc_size` before splitting or
     removing.

## 3. Integration and verification

The [DirectDraw build](Makefile) links [vidmem.c](vidmem.c) into DDRAW.DLL
and checks all six undecorated exports. Verify the i486 PE32 binary with
`make -C drivers/graphics` from the Glass9x root.

The Windows 98 SE offline exercise resolved all six exports. Allocation,
free and reuse succeeded. Resolving these imports alone does not establish
audio support. On the same test image the system DirectSound library still
failed to initialize with error 1114 during DDHELP startup. Loading it
worked in a control run with the original Windows 98 SE DirectDraw library.
3DMark2000 did not complete a benchmark on Glass9x.
