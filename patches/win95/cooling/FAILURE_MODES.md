# J516c Win9x Cooling Reliability — Failure Modes (Pre-Implementation)

Written before implementation per workspace testing policy (`AGENTS.md`). This
document records the observed J516c cooling failure mechanism and enumerates
every failure mode that the staged `AuroraCsmUefiHost.c` cooling patch and its
patcher script must prevent or handle safely.

## 1. Observed Hardware & EL2 Failure Modes

### FM-01: EL2 fan boost disarms permanently on zero-RPM startup (especially Me)
- **Observed evidence**:
  - Filtered `[CSM-POWER]` telemetry from the physical J516c Windows Me run
    (`agxdrawme`, `guest-serial.bin`) shows normal Apple SMC zero-RPM idle at
    startup:
    - `seq=2`: `mask=3FF fan=1 hot=748` (74.8 °C), `rpm=0,0`, `guard=0`
    - `seq=4` (+2 s): `mask=3FF fan=1 hot=823` (82.3 °C), `rpm=0,0`, `guard=0`
    - `seq=24` (+22 s): `mask=3FF fan=1 hot=851` (85.1 °C), `rpm=0,0`, `guard=20000`
    - `seq=108` (+106 s): `mask=3FF fan=1 hot=927` (92.7 °C), `rpm=0,0`, `guard=20000`
    - `seq=110` (+108 s): `mask=3FF fan=1 hot=929` (92.9 °C), `rpm=262,261`, `guard=20000`
    - `seq=112..390`: `fan=1`, `rpm~1308..1478`, `hot=912..948` (peak 94.8 °C),
      `guard=20000` throughout.
  - In Aura EL2 (`unified-windows/aura`, commit `32824a70`,
    `src/hv/windows/hv_csm_smc.c`):
    - `boost_step()` waits until `hot >= 750` (75.0 °C), then calls
      `fan_limits(i, actual, &max[i])` before acquiring `Ftst` or `F0Md`/`F1Md`.
    - `fan_limits()` enforces `actual > 0 && actual <= 8000`.
    - At `seq=4` (`hot=823`, `rpm=0,0`), `actual > 0` fails, jumping directly to
      `abort:`, which latches `boost.disabled = true` permanently for the
      entire EL2 SMC session.
    - When the SMC later wakes both fans at `seq=110` (`rpm=262,261` ->
      `1444,1576` at 93.0 °C), boost cannot re-engage.
    - Because `retain*` / `agx*` keeps the EL2 SMC session open across the
      guest-only restart (`RestartGuest`), `boost.disabled` remains latched into
      Boot 2 as well.
- **Safety boundary**: The UEFI host (`AuroraCsmUefiHost.c`) **must not** call
  `AURORA_CSM_CTL_OP_POWER_CLOSE` mid-session to clear Aura's `boost.disabled`
  latch. Doing so could also clear a legitimate SMC `3/3` system-mode takeover
  disarm or an SMC transport-failure latch (`failed = true`), tear down/reopen
  RTKit mid-guest, or cause unintended SMC writes. Fixing zero-RPM boost entry
  belongs in Aura EL2; the UEFI host must keep the system thermally bounded
  **without relying on boost**.

### FM-02: SMC reclaims system mode (`3/3`) during sustained boost
- **Failure**: As documented in Aura commit `32824a70` (`docs/windows-csm-smc.md`),
  the J516c SMC can autonomously reclaim both fans to system mode (`3/3`),
  ending manual boost (`fan=2 -> fan=1`) and temporarily dropping tachometers
  to `0 RPM`.
- **Mitigation**: Never fight SMC reclamation or send additional SMC writes.
  Detect `fan` policy transitions in `[CSM-POWER]` logs immediately, and apply
  earlier, stronger UEFI workload throttling—including an extra margin when a
  valid tachometer reports `0 RPM`.

### FM-03: Late and insufficient workload throttling causes sustained >90 °C soak
- **Failure**: Original `PollLegacyPower()` applies `guard=0` (100% duty cycle)
  up to 84.9 °C and only `guard=20000` (2 ms sleep per 4 ms run = 66.7% active
  duty cycle with `thermal-poll.patch`) up to 94.9 °C. On Me (`agxdrawme`), the
  SoC climbed through 85–94.8 °C for >6 minutes without ever reaching the 95.0 °C
  (`100000`) tier.
- **Mitigation**: Introduce four graduated, strictly stronger tiers starting at
  78.0 °C (74.0 °C when any valid fan reads `0 RPM`):
  - `20000` (2 ms / 66.7% duty) at `EffHot >= 780` (74.0 °C if 0 RPM)
  - `40000` (4 ms / 50.0% duty) at `EffHot >= 830` (79.0 °C if 0 RPM)
  - `100000` (10 ms / 28.6% duty) at `EffHot >= 880` (84.0 °C if 0 RPM)
  - `160000` (16 ms / 20.0% duty) at `EffHot >= 920` (88.0 °C if 0 RPM)
  Every tier is monotonically `>=` the original delay at every temperature (zero
  cooling reduction).

## 2. UEFI Thermal Guard & Timer Failure Modes

### FM-04: Upper-tier threshold chatter (missing hysteresis at 95.0 °C)
- **Failure**: Original code had hysteresis only at the bottom tier (85.0 ->
  80.0 °C); dropping from `950` to `949` immediately cut delay from 10 ms to
  2 ms, oscillating rapidly under steady load.
- **Mitigation**: Enforce an explicit 4.0 °C step-down hysteresis band at every
  tier (`920->880`, `880->840`, `830->790`, `780->740` in `EffHot`).

### FM-05: Unthrottled runaway on lost or invalid thermal telemetry
- **Failure**: If `AURORA_CSM_CTL_OP_POWER` returns non-ACK, reserved valid bits
  (`Args.Arg1 & 0xFC00`), missing `BIT4`, or out-of-range `Hot` (`< 150` or
  `> 1450`), original code preserved a non-zero `PowerDelay` but left
  `PowerDelay == 0` permanently unthrottled (100% load with blind thermals) and
  skipped `PowerTimer` creation.
- **Mitigation**:
  - Never lower an existing `PowerDelay` on invalid telemetry.
  - Never issue any SMC write or `OP_POWER_CLOSE` on invalid telemetry (do not
    interfere with SMC automatic control).
  - After 2 consecutive invalid samples (`PowerInvalidStreak >= 2`), enforce a
    conservative 4 ms (`40000`, 50% duty) fail-safe floor and create `PowerTimer`
    outside the `HotValid` branch so the floor actually executes.
  - Reset `PowerInvalidStreak = 0` once valid `Hot` resumes.

### FM-06: Invalid fan tachometer bits corrupting temperature throttling
- **Failure**: If `BIT6` or `BIT7` is clear, raw `Rpm0` or `Rpm1` fields are
  zero even though fan telemetry is invalid. Treating invalid zero fields as
  stopped fans would misclassify missing telemetry.
- **Mitigation**: Check `(((Valid & BIT6) != 0u) && (Rpm0 == 0u)) || (((Valid & BIT7) != 0u) && (Rpm1 == 0u))`
  so only *validated* zero-RPM readings add the 4.0 °C cooling-deficit margin.
  Invalid fan bits fall back cleanly to the conservative base temperature curve
  without reducing cooling or touching SMC.

### FM-07: Broken EFI timer hang or leaked un-armed timer event
- **Failure**:
  1. Calling `WaitForEvent` on a broken firmware timer that never fires would
     hang the BSP permanently.
  2. In original code, `gBS->SetTimer (H->PowerTimer, TimerRelative, 10000)`
     return status was unchecked; if it failed, `H->PowerTimer` remained non-NULL
     with `PowerTimerReady == FALSE` forever, silently disabling throttling.
  3. Calling `WaitForEvent` with interrupts disabled (`!GetInterruptState()`)
     would deadlock.
- **Mitigation**:
  - Preserve `PowerTimerReady` first-fire probe gating and `GetInterruptState()`.
  - Never busy-spin (`Stall`) as a thermal delay (spinning increases heat).
  - Check `SetTimer` return status during creation; on failure, close
    `H->PowerTimer` and reset it to `NULL` so the next poll can retry cleanly.

### FM-08: Stale `NowNs` after `WaitForEvent` sleep
- **Failure**: Original code refreshed `H->Machine->LastPollNs = UefiNowNs (H)`
  after sleeping, but kept the pre-sleep `NowNs` local variable when evaluating
  and recording `H->PowerLastNs`, drifting poll timestamps by up to `PowerDelay`.
- **Mitigation**: Update `NowNs = UefiNowNs (H)` and assign
  `H->Machine->LastPollNs = NowNs` right after `WaitForEvent` succeeds. Also
  guard subtraction with `NowNs >= H->PowerLastNs` against non-monotonic clocks.

## 3. Reliable Return to SMC Failure Modes

### FM-09: Infinite `TempSave` failure loop strands SMC & manual fan boost
- **Failure**: If `!TempSave (H)` fails on `CSM_EXIT_REBOOT` or
  `CSM_EXIT_SHUTDOWN`, original code enters `for (;;) CpuPause ();` BEFORE
  reaching `CloseLegacyPower (H)`. Any open SMC session or manual boost stays
  locked indefinitely until hard power-off.
- **Mitigation**: Call `CloseLegacyPower (H)` immediately before entering the
  `TempSave` failure park loop.

### FM-10: Terminal shutdown / exit waits behind slow or stalling `TempSave`
- **Failure**: On `CSM_EXIT_SHUTDOWN`, `CSM_EXIT_USER_ESC`, or exhausted
  restarts (`RestartCount >= 6u`), original code runs `G9Shutdown()` and a
  multi-hundred-MiB USB `TempSave (H)` transfer BEFORE calling
  `CloseLegacyPower (H)`. If `TempSave` stalls or takes minutes, SMC fan
  return is delayed or lost.
- **Mitigation**: Whenever `ExitReason != CSM_EXIT_REBOOT || H->NumVcpus != 1 ||
  H->RamDiskHdd == NULL || H->UsbHddBlk != NULL || RestartCount >= 6u`, call
  `CloseLegacyPower (H)` immediately after `CsmMachineRun (M)` returns, before
  `G9Shutdown()` and `TempSave (H)`. On valid in-place guest restarts
  (`RestartCount < 6u`), keep the EL2 session open so active cooling is not
  dropped mid-restart and `restart_power.py` continuity is preserved.

### FM-11: Manual serial release (`|`) silently re-opens SMC 2 seconds later
- **Failure**: Pressing `|` on serial console sends `AURORA_CSM_CTL_OP_POWER_CLOSE`
  (releasing fans and clearing Aura's `boost = {0}`), but `PollLegacyPower()`
  is unaware and calls `AURORA_CSM_CTL_OP_POWER` again 2 seconds later—silently
  re-opening RTKit SMC and potentially re-arming boost against operator intent.
- **Mitigation**: Set `H->PowerReleased = TRUE` inside the `|` handler after
  calling `ReleaseLegacyPowerSession (H, TRUE)`. In `PollLegacyPower()`, keep
  enforcing any active `PowerDelay` sleep, then return before issuing
  `OP_POWER` when `H->PowerReleased` is true.

### FM-12: Unacked or skipped `CloseLegacyPower`
- **Failure**: Original `CloseLegacyPower()` gated close on
  `H->PowerSequence != 0`, never verified or logged `CloseArgs.Arg0 == ACK`,
  and could miss closing a session if `OP_POWER` had been issued before
  `PowerSequence` updated, or conversely could spam redundant closes.
- **Mitigation**: Track `H->PowerSessionOpen`, set `TRUE` right before every
  `OP_POWER` HVC and cleared `FALSE` only when `OP_POWER_CLOSE` returns
  `AURORA_CSM_CTL_ACK`. Log `[CSM-POWER] close ack=%u`. If an early close is
  unacked, the final `CloseLegacyPower (H)` at exit gets one automatic retry;
  if already acked, subsequent calls are clean no-ops while still closing
  `H->PowerTimer`.

### FM-13: `RestartGuest` races Aura's 1-second EL2 rate limit
- **Failure**: Original `RestartGuest` zeroed `H->PowerLastNs = 0`. If Boot 2
  reached its first `PollLegacyPower()` within 1.0 s of Boot 1's last poll,
  Aura's `hv_csm_power_read()` (`next_read = timeout_calculate(1000000)`)
  rejected the poll and returned `0,0,0` (`mask=0`), publishing an invalid
  all-zero `G9SM` snapshot into Boot 2 and stalling telemetry for 2 s.
- **Mitigation**: Replace `H->PowerLastNs = 0;` with `H->PowerRepublish = TRUE;`
  and wait only until `NowNs - H->PowerLastNs >= 1100000000ULL` (1.1 s) before
  republishing. If >= 1.1 s already elapsed during reset, Boot 2 republishes
  on its very first poll with a valid `mask=3FF` sample.

## 4. Compatibility & Patcher Safety Failure Modes

### FM-14: Breaking `G9SM` 32-byte BIOS ABI or `restart_power.py` log parser
- **Failure**: Modifying `G9SM` layout (`0x000FD000`, version 1, size 32,
  reserved bytes `28..31 == 0`) would break `G9XSMC.EXE` and `G9XAPM.EXE`.
  Changing `[CSM-POWER] seq=... mask=...` formatting would break
  `tools/win9x/lab/restart_power.py`.
- **Mitigation**: Keep `G9SM` 32-byte layout and `[CSM-POWER]` field format
  100% unchanged. Log `[CSM-POWER]` additionally on `PowerDelay` changes, `fan`
  policy transitions, or invalid `Hot` samples so long-run transitions after
  `seq=180` are never missed.

### FM-15: Patcher corrupts drifted, already-patched, or symlinked sources
- **Failure**: Fuzzy/regex replacement or non-atomic writes could mis-patch an
  older (`gpu*`) or drifted `AuroraCsmUefiHost.c`, double-apply hunks, follow a
  symlink into a read-only reference tree, or leave a truncated file on error.
- **Mitigation**:
  - Require exact, unique (`count == 1`) multi-line anchors for all 5 hunks
    before making any modification; fail closed with zero file changes on any
    mismatch.
  - Detect already-patched files explicitly via marker + post-patch anchors so
    double-patching is impossible.
  - Refuse symlinks and non-regular files.
  - Preserve UTF-8 and LF line endings; write via same-directory temporary file
    with `fsync` and atomic `os.replace`, preserving file permissions.
  - Provide `--check` dry-run mode and optional `--output` mode for disposable
    build copies.

## Stationary fan run on J516c

A requested timer delay can burn CPU if the platform lacks Mu's CPU2
wait callback. A timer may never have fired, an unrelated interrupt may
wake the CPU early or IRQs may be disabled. The guest poll clock must use
the actual wake time. Verify the real patched polling loop with an early
wake and a timer completion and run an extended game on the board. Compare
the measured temperature, both tachometers, application progress and release
acknowledgement. A nonzero requested delay alone does not demonstrate idle.
