# J516c Win95 / Win98 SE / WinMe Cooling Reliability Patch

Narrowly safe in-place patcher for staged `AuroraCsmUefiHost.c` overlays on
J516c (MacBook Pro M3 Max, `T6031` board `0x46`) builds that already include
Mu’s thermal polling and restart hooks (`retain95`, `retain98`,
`retainme`, and `agx*` siblings).

See [FAILURE_MODES.md](FAILURE_MODES.md) for the full pre-implementation
failure-mode enumeration.

## Root Cause: Why Fan Boost Disarms Before High-Temperature Loads (Especially Me)

Cross-checking Aura EL2 (`unified-windows/aura`, commit `32824a70`,
`src/hv/windows/hv_csm_smc.c`) against filtered `[CSM-POWER]` telemetry from
the physical J516c Windows Me run (`agxdrawme`) identifies the exact failure
chain:

1. **Zero-RPM startup triggers permanent boost disarm in Aura EL2 (`hv_csm_smc.c`)**:
   - On J516c, Apple's SMC normally holds both fans at `0 RPM` under automatic/
     system control until its own thermal curve wakes them.
   - In the Windows Me `agxdrawme` boot:
     - `seq=2`: `hot=748` (74.8 °C), `rpm=0,0`, `fan=1`, `guard=0` — below
       Aura's 75.0 °C (`750`) boost threshold.
     - `seq=4` (+2 s): `hot=823` (82.3 °C), `rpm=0,0`, `fan=1`, `guard=0` —
       crosses `hot >= 750` while both fans are still at `0 RPM`.
   - Inside Aura `boost_step()` (`hv_csm_smc.c` lines 167–183), both entry paths
     call `fan_limits(i, actual_rpm, &max[i])`.
   - `fan_limits()` (lines 103–104) enforces `actual > 0 && actual <= 8000`.
     When `actual == 0`, `fan_limits()` returns `false`, jumping straight to
     `abort:` (lines 194–198), which sets `boost.disabled = true` **for the
     entire EL2 power session** before acquiring `Ftst` or `F0Md`/`F1Md`.
   - When the SMC finally starts the fans 106 seconds later at `seq=110`
     (`hot=929`, `rpm=262,261` -> `1444,1576`, settling at `~1335..1478 RPM`),
     `boost.disabled` is already latched `true`, so boost never engages.
   - Because `retain*` / `agx*` retains the EL2 power session across in-place
     guest restarts (`RestartGuest`), `boost.disabled` stays latched into Boot 2
     as well.
   - Conversely, boots that started while the chassis was already warm from a
     prior run (fans already spinning, `actual > 0` when `hot >= 750` was first
     sampled, such as 98 SE and GPU-only 95) passed `fan_limits()` and boosted
     above 5,000 RPM.

2. **Compounding UEFI-side throttling & SMC-release gaps in `AuroraCsmUefiHost.c`**:
   - **Late, weak workload throttling**: Original `PollLegacyPower()` stayed at
     `guard=0` (100% duty cycle) up to 84.9 °C and only `guard=20000` (2 ms
     sleep per 4 ms run = 66.7% active duty cycle after `thermal-poll.patch`)
     all the way to 94.9 °C. On Me, `hot` climbed through 85.1–94.8 °C for over
     six minutes (`seq=24..390`) without ever tripping the 95.0 °C (`100000`)
     tier.
   - **Missing upper-tier hysteresis**: Original code stepped down from `100000`
     to `20000` immediately at `949` (0.1 °C below `950`).
   - **Telemetry-loss gap**: Lost/invalid `Hot` kept a non-zero delay, but left
     `PowerDelay == 0` permanently unthrottled and skipped timer creation.
   - **SMC release gaps**:
     - `!TempSave (H)` entered `for (;;) CpuPause ();` *before* calling
       `CloseLegacyPower (H)`, stranding any open SMC/manual fan session.
     - Terminal `CSM_EXIT_SHUTDOWN` / `CSM_EXIT_USER_ESC` / exhausted restarts
       waited behind `G9Shutdown()` and a potentially slow/stalling `TempSave()`
       before calling `CloseLegacyPower (H)`.
     - Pressing `|` on serial called `OP_POWER_CLOSE`, but `PollLegacyPower()`
       silently re-opened the SMC 2 seconds later.
     - `CloseLegacyPower()` gated on `PowerSequence != 0`, did not track or log
       `OP_POWER_CLOSE` ACK, and `RestartGuest` zeroed `PowerLastNs = 0`, racing
       Aura's 1.0 s EL2 `next_read` rate limit.

## What This Patch Changes (Strictly UEFI Host, Zero SMC Writes)

This patch modifies **only** the staged `AuroraCsmUefiHost.c` host code and
never writes SMC keys, never adds new HVC ops, never overrides firmware limits,
never interferes with automatic control on invalid telemetry, and never uses
`OP_POWER_CLOSE` mid-session to bypass Aura's `boost.disabled` latch.

### 1. Earlier, Graduated, Hysteretic Workload Throttling
Given valid SoC temperature `Hot` (`BIT4`, `150..1450` deci-°C), define:
- `AnyFanStopped = ((Valid & BIT6) && Rpm0 == 0) || ((Valid & BIT7) && Rpm1 == 0)`
- `EffHot = Hot + (AnyFanStopped ? 40 : 0)` (4.0 °C earlier head start only on
  *validated* zero-RPM fans; invalid fan bits add 0 and use the base curve).

| Tier | `PowerDelay` (100 ns) | Sleep / 4 ms slice | Active Duty | Engage (`Hot`, spinning / 0 RPM) | Relax only at `<=` (spinning / 0 RPM) |
| --- | ---: | ---: | ---: | --- | --- |
| 0 | `0` | 0 ms | 100.0% | — | `74.0 °C` / `70.0 °C` |
| 1 | `20,000` | 2 ms | 66.7% | `78.0 °C` / `74.0 °C` | `79.0 °C` / `75.0 °C` (from Tier 2) |
| 2 | `40,000` | 4 ms | 50.0% | `83.0 °C` / `79.0 °C` | `84.0 °C` / `80.0 °C` (from Tier 3) |
| 3 | `100,000` | 10 ms | 28.6% | `88.0 °C` / `84.0 °C` | `88.0 °C` / `84.0 °C` (from Tier 4) |
| 4 | `160,000` | 16 ms | 20.0% | `92.0 °C` / `88.0 °C` | — |

- Strictly `>=` the original `0 / 20,000 / 100,000` curve at every temperature
  (zero cooling reduction).
- Exact 4.0 °C cooldown hysteresis at every tier (eliminates boundary chatter).
- **Telemetry-loss fail-safe**: Never lowers an active `PowerDelay` on invalid
  `Hot` or non-ACK HVC; after 2 consecutive invalid samples, enforces at least a
  4 ms (`40,000`, 50% duty) workload floor and creates `PowerTimer` outside the
  `HotValid` branch while making zero SMC writes.
- **Timer & clock hardening**: Preserves `PowerTimerReady` first-fire probe and
  `GetInterruptState()`; closes `PowerTimer` on `SetTimer` failure instead of
  leaking an un-armed event; refreshes `NowNs` alongside `Machine->LastPollNs`
  after the guarded idle loop. Mu can spin in `WaitForEvent` without a CPU2
  sleep provider. With a proven timer and interrupts enabled, the BSP
  now uses `CpuSleep` between interrupts and checks both the timer event
  and elapsed time. Unrelated interrupts cannot finish the delay early.

### 2. Reliable Return to SMC
- Tracks `PowerSessionOpen` (set before `OP_POWER`, cleared only on
  `OP_POWER_CLOSE` ACK) and logs `[CSM-POWER] close ack=%u`.
- Releases SMC via `CloseLegacyPower (H)` immediately after `CsmMachineRun (M)`
  on every terminal exit (`CSM_EXIT_SHUTDOWN`, `CSM_EXIT_USER_ESC`, non-RAM-disk,
  or `RestartCount >= 6u`), **before** `G9Shutdown()` and `TempSave (H)`.
- Releases SMC via `CloseLegacyPower (H)` before `for (;;) CpuPause ();` if
  `TempSave (H)` fails on any reboot or shutdown.
- Fixes serial `|` release: sets `PowerReleased = TRUE` so `PollLegacyPower()`
  never re-opens SMC 2 seconds later while continuing to enforce any active
  workload `PowerDelay`.
- Fixes `RestartGuest` republish: replaces `H->PowerLastNs = 0;` with
  `H->PowerRepublish = TRUE;` (1.1 s minimum gap) so Boot 2 does not race Aura's
  1.0 s `next_read` rate limit and publish a spurious `mask=0` snapshot.
- Preserves the 32-byte `G9SM` ABI and `[CSM-POWER]` log format (while also
  logging transitions of `guard`, `fan` policy, or invalid telemetry past
  `seq=180`).

## Usage (Private Build Copies Only)

Set `BASE` to a verified [Mu export](../../win9x/README.md). The desktop builder runs the guard automatically. For a manual diagnostic, run from the `Glass9x` root against **disposable private build copies** of the
staged `AuroraCsmUefiHost.c` (Win95, Win98 SE, and WinMe):

```sh
# 1. Dry-run and inspect exact diff before modifying anything
python3 -B "$BASE/Tools/LegacyCsm/patch_cooling.py" --check --diff \
    "$BUILD95/overlay/AuroraCsmUefiHost.c" \
    "$BUILD98/overlay/AuroraCsmUefiHost.c" \
    "$BUILDME/overlay/AuroraCsmUefiHost.c"

# 2. Patch staged copies in place (two-phase: validates all before writing any)
python3 -B "$BASE/Tools/LegacyCsm/patch_cooling.py" \
    "$BUILD95/overlay/AuroraCsmUefiHost.c" \
    "$BUILD98/overlay/AuroraCsmUefiHost.c" \
    "$BUILDME/overlay/AuroraCsmUefiHost.c"
```

Or emit a new file without modifying the input:

```sh
python3 -B "$BASE/Tools/LegacyCsm/patch_cooling.py" \
    "$STAGED/AuroraCsmUefiHost.c" --output "$OUT/AuroraCsmUefiHost.c"
```

Exit codes: `0` = success (`--check` valid or patched), `2` = already patched
(all 5 post-patch anchors verified; pass `--allow-already-patched` to exit `0`),
`1` = error / drifted baseline (fail-closed, zero files modified).

## End-to-End Verification

Verify patching, fail-closed rejection, compilation (`cc -std=c11 -Wall -Wextra
-Werror`), real Me thermal trace replay, hysteresis, telemetry-loss fail-safe,
EFI timer guards, and all SMC release paths on isolated copies without modifying
the reference tree:

```sh
python3 -B patches/win95/cooling/verify_cooling.py --source "$BASE" \
    --artifact "$OUT/cooling-e2e-artifact.json" \
    "$REF95/overlay/AuroraCsmUefiHost.c" \
    "$REF98/overlay/AuroraCsmUefiHost.c" \
    "$REFME/overlay/AuroraCsmUefiHost.c" \
    "$REFAGXME/overlay/AuroraCsmUefiHost.c"
```

## Paired Aura change and remaining limits

Use [Aura’s SMC implementation](https://github.com/aurora-silicon/aura/blob/a98efeca8d666b60caea5e3e8f16db91301a548a/docs/windows-csm-smc.md) at `a98efeca8d666b60caea5e3e8f16db91301a548a`. Build `WINDOWS=1 RELEASE=1 CSM_SMC=1` for telemetry. Add `CSM_BOOST=1` only during supervised J516c tests and verify return to automatic control before reboot. The base version disabled boost when either
rotor was stopped. A first fix that waited for any nonzero reading still
ran into a rejected mode command during cold spin-up. The revised version
defers acquisition while either fan is below 1,000 RPM and waits through
the first poll above that threshold after a slow sample. On rejection
it disarms the session. It can confirm automatic control by reading back
both modes if the transport remains healthy.

Use the public numeric summary command on private logs. It reports hot
samples with the temperature bit set even when the policy bit is clear.
It fails on a disarm or an unconfirmed release. A controller takeover
and a verified explicit release are counted separately.

~~~sh
python3 -B tools/win9x/lab/cooling.py "$SERIAL" "$CONSOLE" > cooling.json
~~~

- **Not a hardware thermal cutoff**: `PowerDelay` throttles only the x86 BSP
  interpreter loop via the UEFI timer; it does not replace Apple SMC
  thermal protection or add an independent hardware watchdog.
- **Guest timing under heavy throttling**: At Tier 3 (10 ms) and Tier 4 (16 ms)
  the guest runs at ~28.6% / ~20.0% duty cycle (~71 Hz / ~50 Hz input poll).
  PS/2 input remains drained on every 4 ms slice through Mu’s input polling path,
  but Win9x software timings and graphics probe durations will run slower while
  hot (intended thermal trade-off).
- **J516c hardware observations, 28 December 2026.** The revised Windows 95,
  98 SE and Me sessions all returned `[CSM-POWER] close ack=1`. Aura verified
  release on 95. On 98 SE and Me the SMC had already reclaimed the fans.
  Both fans reached over 5,000 RPM in each session. With automatic control
  active, Me still reached 93.1 °C. These supervised runs did not exercise
  the new cold-start deferral or establish steady-state temperatures. See
  the [hardware record](../../../docs/j516c-desktop.md#extended-results-on-28-december-2026).
