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
