# J516c GPU admission and draw verification

A guest can send malformed coordinates or dimensions. A different board,
firmware ABI, already-running ASC or missing reserved range can make a write
unsafe. Physical addresses must be scoped to the J516c ADT, the firmware
carveouts or the retained allocator. A nonidentity stage-1 mapping,
unmapped MMIO, a RAM overlap or a cacheable shared ring can cause a fault or
stale completion. The UAT walker can observe partially published PTEs.
Never start the ASC before validating ownership, mappings and available memory.
Do not free or repurpose GPU-visible storage, including after a timeout.

A valid boot handshake or a successful enqueue cannot establish rendering.
Require hardware retirement of the submitted generation, then read pixels
from the mapped result. In validation mode compare every pixel to a separate
CPU surface. A clear, an unchanged frame, an unexecuted shader or stale data
must not count as evidence of a successful draw. Fail the command on any
error. The display must remain usable for diagnosis. Validate the guest GL
and Direct3D applications from their own readback markers and correlate them
with the intervening hardware draws. A host simulation cannot satisfy this.

## Extended graphics round

Check that old clients still render unmodified. Reject incomplete uploads,
overflowing rectangles, unbound textures, out-of-range coordinates and
malformed flag combinations before a dispatch. A new owner must never see
the previous owner's uninitialized color, Z or texels. Texture loads must
stay within the committed dimensions even at negative/repeating seams.
Compare the complete color and depth buffers after draws, including depth
rejection and edges with no color changes. Probe the actual DLL loaded by
Windows using a standard client. GDI can present successfully from a software
path, so require paired hardware retirements during each client's lifetime.
Check loader/argument bytes against Mesa, scratch size, page count, buffer
guards, and actual working set. Verify that shutdown, power, restart and
the workload guard still work during sustained submissions. Keep serial
data private. Report whole guest timings separately from GPU retirement.

## Reusing the retired packet and target

A clear can overwrite just one plane. A rectangle upload aliases the packet's
texture bytes. A palette dispatch replaces both packet and target. A second
open can reuse the same addresses, even at the same resolution. A rejected
upload must preserve the bound texture. Never trust a guest hint for these
transitions. Invalidate on the CPU mutation, before an aliasing dispatch, and
on new storage acquisition. Only a retired submission with successful optional
comparison can make the next upload redundant. Exercise each transition in
the real Windows client sequence and compare every output color and active
depth plane on the board. Count the bytes skipped separately from GPU time.

## Bounded GPU-only output readback

Partial readback from write-combined GPU output memory into CPU-owned color
and depth buffers is only valid in GPU-only mode (`expected == NULL` and
`palette == NULL`) after proven hardware retirement and a full memory barrier.
Any error in dirty-span derivation silently leaves stale pixels or depth on
screen or desynchronizes future resident uploads:

- Comparison and desktop isolation: narrowing comparison mode (`expected != NULL`)
  would skip full-surface pixel/depth verification or alter `changed` counts;
  narrowing planar VGA desktop conversion (`palette != NULL`, `flags == 1024`)
  would corrupt the 640 × 480 desktop or leave `resident` stale across the
  aliasing dispatch. Keep both on the untouched full-surface readback path.
- Backing-plane residency desync: skipping untouched pixels assumes `pixels`
  (and `depth` when `flags & 4u`) already equal `PTR(dst)` outside the dirty
  spans prior to launch. `G9_CLEAR`, `G9_Z_CLEAR`, `G9_CLOSE`/`G9_OPEN` (even
  at the same dimensions), interleaved `g9_hw_desktop` palette aliasing,
  non-Z to Z-test to Z-write transitions, rejected commands, or a changed
  destination buffer pointer must never allow stale data to survive. Track
  resident buffer pointers and texture length in addition to dimensions and
  invalidate on every CPU mutation, storage acquisition, or failure path.
- Depth plane handling: `G9_FILL_RECT` and `G9_COPY_RECT` never write depth;
  `ZTEST` without `ZWRITE` (`flags & 6u == 2u`) uploads depth when nonresident
  but does not write depth; `ZWRITE` (`flags & 4u`) writes depth for the same
  covered lanes as color and must copy the matching dirty spans at offset `n*4`.
- Sub-pixel Q4 bounding and rounding: pixel centers lie at `(16*x + 8, 16*y + 8)`.
  Truncating negative division, omitting the half-pixel `+8` bias, or inverting
  floor/ceiling bounds drops leftmost, rightmost, topmost, or bottommost pixels
  on negative, clipped, or exact-center triangles.
- Triangle winding and fill rule: counter-clockwise triangles (`area < 0`)
  invert edge signs unless vertex 0 and vertex 1 are swapped identically to
  `triangle.cl` and `raster.h`. Exclusive top-left tie-breaking risks missing a
  boundary pixel if reversed; use conservative inclusive `edge >= 0` spans so
  every emitted span is a provable superset of shader writes.
- Edge-stepper and integer overflow hazards: skipping an edge's `E += 16*dx`
  row step on an empty scanline corrupts all following rows. Out-of-range Q4
  vertices (`>= 2*G9_POINT_BIAS`) can overflow 32-bit coordinates or 64-bit
  edge products; near-horizontal edges (`|dy| == 1`) produce 64-bit quotients
  above `UINT32_MAX` that would truncate if narrowed before clamping to `xr`.
  Fall back to full-surface readback on any out-of-range vertex, invalid rect,
  unrecognized flags, or small target (`w * h <= 8192`).
- Hardware launch and privacy preservation: degenerate (`area == 0`), offscreen,
  or sub-pixel-empty triangles must still encode, submit, and retire on the GPU
  so `[G9AGX]` draw counts, tags, and failure detection stay exact; only the
  post-retirement WC copy is elided. Emit no new serial records, no new extern
  symbols, and no pixel/coordinate/address telemetry.
- Coalescing and probe build safety: coalescing adjacent row spans within one
  cache line must preserve non-decreasing `0 <= start < end <= n` bounds with
  no unsigned underflow, and all readback helpers must stay inside
  `#ifndef G9_BOOT_PROBE` with zero warnings under freestanding `-Werror`.
