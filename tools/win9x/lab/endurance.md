# J516c Win9x Thermal, Power, and GPU Endurance Verifier

Offline, fail-closed P0 verifier ([endurance.py](endurance.py)) for physical
J516c (MacBook Pro M3 Max, `T6031` board `0x46`) Windows 95 OSR2, Windows 98 SE,
and Windows Me sessions running the AuroraCsm power/cooling guard, paired Aura
EL2 SMC service, and optional G15C AGX compute path.

It verifies both the Glass9x graphics lab suite and **real J516c games and
sustained workloads** (windowed planar VGA, VBE/SVGA, exclusive fullscreen
DirectDraw/`G9_SHOW`, native DCP panel, single-boot, and retained-disk
guest-only restart runs), and produces a deterministic, sanitized JSON artifact
containing no raw logs, host paths, machine identifiers, or wireless/profile
data.

## Design Goals

1. **Prevent short-sample promotion**: Default `--mode endurance` requires at
   least 600 seconds (10 minutes) of continuous CSM sequence / timestamp
   coverage and active GPU coverage, and refuses lowering `--min-duration-s`
   below 600 s. Short probe sessions can only be inspected via explicit
   `--mode session`, whose artifact always stamps `endurance_qualified: false`
   and `promotable_to_endurance: false`.
2. **Enforce real thermal and cooling-guard safety**: Check sequence/timestamp-
   weighted duration above thermal thresholds, peak SoC and battery pack
   ceilings, tail thermal equilibrium (detecting unbounded hot climb), and
   per-sample compliance with the UEFI cooling reliability patch
   ([patches/win95/cooling/](../../../patches/win95/cooling/)).
3. **Require confirmed SMC release and cold-start safety**: Cross-check host
   `[CSM-POWER] close ack=1` against Aura EL2 `console.log` fan-ownership
   transitions, cold fan spin-up 1-poll deferral (Aura SMC boost),
   and non-reacquisition after SMC takeover.
4. **Match host, console, and GPU evidence**: Reject cross-paired serial and
   console logs, macOS host OpenCL captures (`[G9GPU]`), AGX faults/mismatches,
   premature GPU power-off, and idle soaks with no sustained GPU activity.
5. **Support real J516c games beyond the 512-draw log cap**: Firmware
   `drivers/graphics/agx/firmware/platform.c` logs per-draw `submit`/`state`/
   `retired`/`matched` only for draws `1..512` on GPU-only builds or `1..4096` in extended comparison mode, while continuing to log every
   128th planar `desktop`/`desktop-checked` frame with the cumulative GPU
   `generation` tag, and always logging every fault (`submit-failed`,
   `mismatch`, `z-mismatch`, `encode-failed`, `poll-error`) and `power-off`.
   The verifier handles both `compare` and `gpu-only` builds, capped `>512`
   draw game runs, and non-planar fullscreen/VBE/DCP game sessions without
   hardcoding the lab probe executables.

## Failure Modes Enumerated Before Implementation

Per workspace testing policy (`AGENTS.md`), every failure mode below is
explicitly checked fail-closed before producing a `PASS` verdict.

### 1. Duration, Sequence, and Short-Sample Promotion

- **FM-01: Short capture promoted as sustained endurance**: A 1–4 minute lab
  probe (such as `agxlightpanelprobe95`/`98`/`me`, spanning ~56–238 s) passes
  basic cooling checks and is mistakenly cited as sustained thermal
  qualification.
  - *Detection*: Default `--mode endurance` enforces `effective_elapsed_s >=
    min_duration_s` (default `600.0` s; CLI rejects values `< 600.0` in
    `endurance` mode). Explicit `--mode session` marks
    `endurance_qualified: false` and `promotable_to_endurance: false`.
- **FM-02: Sample-count illusion under post-180 decimation**: `PollLegacyPower`
  logs every poll (`+2`) for `seq < 180`, then logs only when `seq % 30 == 0`,
  `!HotValid`, `guard` changes, or `fan` policy changes. Counting lines
  overstates short runs and understates long runs.
  - *Detection*: Derive duration from actual CSM sequence progression (each
    `+2` poll is gated by `>= 2.0 s`, or `>= 1.0 s` across an in-place guest
    restart, giving `seq_min_elapsed_s = (last_seq - first_seq) - restarts`)
    and optional serial timestamps, using `min(seq_min_elapsed_s,
    serial_timestamp_elapsed_s)` for promotion gating.
- **FM-03: Truncated start, spliced gaps, or non-monotonic sequence**: Splicing
  `seq=2` to `seq=1200` or clipping the beginning of a boot hides cold spin-up,
  early disarms, or thermal spikes while faking a long span.
  - *Detection*: Require `first_seq == 2`, positive even strictly increasing
    `seq`, exact `+2` stepping while `seq < 180`, no skipped `seq % 30 == 0`
    heartbeat and `delta_seq <= 30` for `seq >= 180`.
- **FM-04: Clock contradiction or polling stall (timestamped captures)**: Host
  wrapper timestamps regress, claim less time than the firmware's 2 s rate
  limit allows, or show long stalls (`> max(60 s, 4 * delta_seq)`) where CSM
  stopped polling SMC.
  - *Detection*: When serial lines carry leading timestamps (`[sec.usec]`,
    ISO-8601, or epoch float), require all `[CSM-POWER]` lines to be
    timestamped monotonically, check `ts_elapsed_s >= seq_min_elapsed_s * 0.95
    - 2.0`, and fail on polling stalls.
- **FM-05: Idle soak masquerading as GPU endurance**: A guest boots, runs a
  10-second probe, then sits idle for 10 minutes (or vice versa).
  - *Detection*: In `endurance` mode with GPU required, enforce
    `post_gpu_start_duration_s >= min_gpu_duration_s` (default `>= 300 s` or
    50% of `min_duration_s`). When the draw count is below the active trace cap (firmware draw logger
    not saturated), also require `logged_gpu_work_span_s >= min_gpu_duration_s`
    so an early brief burst followed by idle fails closed.

### 2. Thermal Safety, Cooling Guard, and Power Integrity

- **FM-06: Excess peak SoC or battery pack temperature**: SoC reaches the
  `95.0 °C` `very_high` zone or battery pack overheats.
  - *Detection*: Fail if `peak_c > max_peak_c` (default `94.5 °C`) or
    `pack_max_c > max_pack_c` (default `50.0 °C`).
- **FM-07: Sustained `>= 90 °C` thermal soak**: Using raw sample counts masks
  multi-minute `>= 90 °C` soaking after `seq=180` decimation.
  - *Detection*: Compute sequence/timestamp-weighted time at `>= 90.0 °C` and
    fail if it exceeds `--max-hot-soak-s` (default `120.0` s).
- **FM-08: Unbounded thermal climb / non-equilibrium tail**: Temperature is
  still climbing rapidly while already hot near the end of an endurance run, or
  the tail sits saturated at Tier 4 (`>= 92.0 °C`).
  - *Detection*: In `endurance` mode, evaluate the tail window (`180..300 s`,
    ~25–30% of run). Fail if `(tail_end_c >= 88.0 or tail_max_c >= 90.0)` with
    `tail_slope_c_per_min > 1.5` and `tail_delta_c >= 2.5 °C`, or if
    `tail_mean_c >= 92.0 °C`.
- **FM-09: Unpatched or broken UEFI workload guard**: Firmware fails to apply
  the graduated v1 cooling curve (`78/83/88/92 °C`, `-4.0 °C` with any valid
  `0 RPM` fan), drops delay inside the `4.0 °C` hysteresis band, lowers delay
  on invalid telemetry, or omits the `40000` (4 ms) fail-safe floor after two
  consecutive invalid polls.
  - *Detection*: Replay the cooling-guard contract across every sample (exact
    even past `seq=180` because `PollLegacyPower` logs every `guard` change and
    every `!HotValid` poll). Fail on any under-throttling, premature step-down,
    or missing telemetry-loss fail-safe.
- **FM-10: Blind thermals, malformed `[CSM-POWER]`, or range errors**: Corrupt
  `[CSM-POWER]` lines, reserved mask bits (`mask & ~0x3FF`), out-of-range
  values, or sustained invalid thermal streaks (`>= 3` consecutive or `> 5%` of
  run duration).
  - *Detection*: Fail closed on any malformed `[CSM-POWER]` line, invalid mask
    or field range, missing temperature/tachometer data, or excessive invalid
    thermal telemetry.
- **FM-11: Unverified boost claim, stalled hot fans, or fan asymmetry**:
  `fan=2` reported without both tachometers and max-RPM limits valid and
  `>= 80%` of each fan's max RPM; fans stuck at `0 RPM` at `>= 90 °C` for
  `> 60 s` or remaining stopped at `>= 90 °C` at session end; single-fan stall
  asymmetry; or fan policy stuck unknown (`mask & 8 == 0`) for `>= 3`
  consecutive unexplained polls. A proven SMC wake before manual mode
  is accounted for separately in FM-13. All its samples still count as
  unknown in the policy totals and must satisfy the thermal guard.
  - *Detection*: Enforce strict tachometer bounds on every `fan=2` sample,
    monitor stalled-hot duration, single-rotor stall streaks, and policy
    transition duration.
- **FM-12: Critical battery depletion or guest power-monitor faults**: Battery
  falls to critical (`<= 5%` while not charging/online) or `[G9SMC]` reports
  `state=stale`, `state=range_err`, `state=unavail`, or `batt=critical`, or
  `[G9APM]` reports `result=FAIL`.
  - *Detection*: Fail closed on critical battery or guest power-monitor fault
    markers; optionally require passing `[G9APM]` on every boot via
    `--require-apm`.

### 3. Cold Fan Spin-Up Safety

- **FM-13: Premature boost acquisition during cold spin-up**: Aura attempts to
  set manual mode while either rotor is below `1,000 RPM`, or immediately on
  the first poll above `1,000 RPM` without the 1-poll deferral required by
  [Aura’s supervised fan policy](https://github.com/aurora-silicon/aura/blob/04149b730ff4ec393541b5bcbbbebb3ef9db1e79/docs/windows-csm-smc.md).
  - *Detection*: Track cold-start slow-fan state (`hot >= 75.0 °C` with
    `rpm0 < 1000` or `rpm1 < 1000`, or invalid tach/max bits before ownership).
    Fail closed if `fan=2` or unexplained `mask=3F7/fan=0` occurs while `< 1000 RPM`, or
    without at least one deferred poll after first clearing `1,000 RPM`, or
    without `HV: CSM fans spinning, deferring acquisition` in `console.log`.
  - *SMC wake*: At 74 °C with two stopped rotors the SMC can start both
    fans before Aura requests manual mode. The host still reports policy
    unknown. Require ordered, timestamped `HV: CSM wake` markers for
    `system`, `automatic` and `manual`. Match the poll numbers to
    `seq = 2 × poll`, temperatures and RPM in the serial capture. Require
    two idle samples, complete intervening data, stable plausible limits,
    bounded mode and spin-up times and two live polls before manual mode.
    Each manual acquisition needs its own deferral between the automatic
    and manual markers. An SMC takeover must be the last fan event even
    when a low temperature could also explain a return to automatic mode.
    Only polls from the request up to but excluding manual acquisition are
    explained by this exchange. A drop below 70 °C before acquisition
    instead requires a matching `cancel` marker and verified release
    within six seconds. A canceled wake cannot qualify as verified boost.
    Missing evidence cannot establish a wake.
    Legacy captures continue to use the ordinary unknown-policy limit.
- **FM-14: Warm-start run mistaken for cold spin-up verification**: Chassis was
  already warm (`rpm >= 1000` from `seq=2`), so the cold-start deferral code
  path never ran.
  - *Detection*: Always report `cold_start.cold_spinup_exercised` (`true` vs
    `false`) and `cold_start.state`. Fail closed if `--require-cold-start` is
    passed on a warm-start capture.

### 4. SMC Release and Session Lifecycle

- **FM-15: Unconfirmed fan release or boost disarm in Aura EL2**: Aura logs
  `HV: CSM fan release unconfirmed`, `HV: CSM fan boost disarmed`, or an
  unexpected `HV: CSM` fault.
  - *Detection*: Fail closed on any disarm, unconfirmed release, or unexpected
    `HV: CSM` error line.
- **FM-16: Missing host close acknowledgement or post-release reopen**: Host
  never logs `[CSM-POWER] close ack=1`, ends on unretried `close ack=0`,
  re-opens SMC polling after manual `|` release (`[TEMP] Power session closed
  ack=1`) or final close, or fails `TempSave` (`[TEMP] Snapshot failure`).
  - *Detection*: Require final `[CSM-POWER] close ack=1`, zero `[CSM-POWER]`
    samples after close or manual `|` release, and zero `[TEMP] Snapshot
    failure` markers.
- **FM-17: Boost active without corresponding Aura release or takeover**: Serial
  shows `fan=2` (or `mask=3F7` acquisition), but `console.log` is empty,
  truncated, or lacks the matching `HV: CSM fan release verified` (for end-of-
  session or `<= 65 °C` cooldown release) or `HV: CSM fan boost ended by SMC`
  (for mid-run hot exit from `fan=2` to `fan=1`).
  - *Detection*: Match every boost episode's exit path between serial telemetry
    and Aura `console.log` event counts.
  - **Cooldown between samples**. Aura reads the fan modes before
    `boost_step()` releases the fans. The release poll can report
    `mask=3F7 fan=0` with both fans still at speed, followed two seconds
    later by a warmer automatic sample. Using only the latter temperature
    mislabels an explicit release as a controller takeover. Require a
    preceding cool boost, valid cool telemetry and tachometers at release,
    the next automatic poll and a timestamped verified release for that
    episode. A missing, reordered or unconfirmed release, an intervening
    restart, a hot transition or a later boost after a real takeover must
    still fail. Replay altered copies separately from the original captures.
- **FM-18: Reacquisition after SMC takeover (including across warm restart)**:
  After `HV: CSM fan boost ended by SMC`, `fan=2` reappears later in the same
  boot or in Boot 2 after a guest-only restart.
  - *Detection*: Latch takeover state across the entire session (including
    retained-EL2 guest restarts) and fail closed if `fan=2` appears afterward.

### 5. Matched Host, Console, and GPU Evidence

- **FM-19: Cross-paired or duplicated serial and console logs**: Passing the
  same file twice, pairing WinMe's serial log with Win95's shorter console log,
  or pairing a takeover run's serial log with an explicit-release console log.
  - *Detection*: Reject `serial_sha256 == console_sha256`, empty `console.log`,
    inconsistent spinup-deferral / release / takeover event counts, and Aura
    `TTY> [t]` timestamps that contradict CSM sequence elapsed bounds (for
    example, final `release verified` timestamp smaller than `seq_min_elapsed_s`,
    or `t_release - t_defer` smaller than `seq_last - seq_defer`).
- **FM-20: Missing, non-J516c, or faulted AGX GPU evidence**: macOS host OpenCL
  (`[G9GPU]`) capture used instead of J516c hardware, wrong MMIO/GPU ID/cores,
  duplicate GPU admission, broken draw lifecycle, compare/gpu-only mode mixing,
  or any AGX fault (`submit-failed`, `mismatch`, `z-mismatch`, `encode-failed`,
  `poll-error`, `boot-failed`, `ram-overlap`, etc.).
  - *Detection*: Enforce strict J516c G15C startup identity (`0x408000000`,
    `0x40A400000`, `0x6C000`, `0x07041100`, `1..40` cores, valid `counter_hz`),
    reject all `[G9GPU]` and `[G9AGX]` fault/malformed records, verify draw
    sequence/dimensions/retirement ticks/readback matches, and verify planar
    `desktop`/`desktop-checked` cadence whenever present.
- **FM-21: Premature or failed GPU power-off**: `[G9AGX] power-off` returns
  non-zero `rc`, appears mid-run before final telemetry/draws, or is missing
  after a normal `[CSM] Guest exited:` shutdown.
  - *Detection*: Require `power-off` `rc == 0`, zero subsequent telemetry or GPU
    events after `power-off`, and mandatory `power-off 0` whenever `[CSM] Guest
    exited:` occurs (or unconditionally when `--require-gpu-power-off` is set).
- **FM-22: Guest fatal crash or panel/storage failure during soak**: Guest hits
  `Triple fault`, `[G9PANEL]` hardware fault, `[VERIFY] I/O failure`, or
  `[GLGAME]`/`[DXGAME]` explicit `FAIL`.
  - *Detection*: Scan strictly for fixed known fault markers and fail closed.
- **FM-23: Privacy or path leakage in verification artifacts**: Raw serial/
  console lines, local paths, or machine identifiers leak into shareable JSON.
  - *Detection*: Never decode or echo raw lines from input logs. Emit only
    SHA-256 digests, byte sizes, numeric metrics, and fixed allowlisted
    strings/enums. Refuse symlink targets for `--artifact` and write atomically.

## Usage

Run from the `Glass9x` root against private local `guest-serial.bin` and Aura
`console.log` captures.

### Sustained J516c Endurance Run (Default, Fail-Closed `>= 600 s`)

Real J516c game or sustained workload (GPU-only or compare build):

~~~sh
python3 -B tools/win9x/lab/endurance.py \
  "$PRIVATE/guest-serial.bin" "$PRIVATE/console.log" \
  --artifact "$PRIVATE/endurance-artifact.json"
~~~

Longer 30-minute real game soak on a GPU-only build requiring cold fan spin-up,
at least 512 GPU draws, and clean guest shutdown with GPU power-off:

~~~sh
python3 -B tools/win9x/lab/endurance.py \
  --min-duration-s 1800 \
  --min-gpu-duration-s 1200 \
  --min-gpu-draws 512 \
  --gpu agx-gpu-only \
  --require-cold-start \
  --require-gpu-power-off \
  --artifact "$PRIVATE/game-30m-endurance.json" \
  "$PRIVATE/guest-serial.bin" "$PRIVATE/console.log"
~~~

Two-boot guest-only restart endurance check (Win98 SE or WinMe, compare build,
requiring APM checks on both boots):

~~~sh
python3 -B tools/win9x/lab/endurance.py \
  --gpu agx-compare \
  --expect-boots 2 \
  --require-apm \
  --artifact "$PRIVATE/restart-endurance.json" \
  "$PRIVATE/guest-serial.bin" "$PRIVATE/console.log"
~~~

### Short Supervised Session / Lab Probe Verification (Non-Endurance)

Verify thermal safety, cooling guard, cold fan spin-up, SMC release, and
matched host/GPU evidence on a short `< 600 s` run without promoting it to
endurance qualification (`endurance_qualified` is forced `false`):

~~~sh
python3 -B tools/win9x/lab/endurance.py \
  --mode session \
  --artifact "$PRIVATE/session-receipt.json" \
  "$PRIVATE/guest-serial.bin" "$PRIVATE/console.log"
~~~

For a supervised J516c cold boot add `--require-cold-start`,
`--require-release-verified` and `--require-gpu-power-off`. Select
`--gpu agx-compare` for matched desktop tests or `--gpu agx-gpu-only`
for game timing. Inspect `cold_start.smc_wake_polls` for the number of
pre-manual polls supported by paired evidence. `cold_start.canceled_wakes`
counts requests that cooled off and verified release before a manual
target was written. Capture the entire transition including the first
verified boost and terminal release. Closing in the middle can leave
insufficient proof even if shutdown succeeded.

### CPU-Only / Non-AGX Thermal Endurance Run

Explicitly opt out of AGX checks (`gpu_verified` is forced `false`):

~~~sh
python3 -B tools/win9x/lab/endurance.py \
  --gpu none \
  --artifact "$PRIVATE/cpu-endurance.json" \
  "$PRIVATE/guest-serial.bin" "$PRIVATE/console.log"
~~~

### Exit Codes

| Exit code | Meaning |
| --- | --- |
| `0` | All applicable checks passed (`verdict == "PASS"`) |
| `1` | One or more checks failed (`verdict == "FAIL"`; sanitized failure artifact is still written if `--artifact` was given) |
| `2` | Invalid CLI arguments or unreadable input / unsafe artifact path |

## Real J516c Game and Workload Considerations

- **Beyond 512 draws (`platform.c` logging cap)**: Real games (such as GLQuake,
  Tirtanium, or Cinebench) exceed 512 submissions quickly. `endurance.py`
  recognizes `logged_draws == 512` as the firmware logging cap, validates all
  512 logged draws, tracks cumulative `generation` tags via `desktop`/
  `desktop-checked` events when running on the 640×480 planar VGA desktop, and
  enforces zero faults (`submit-failed`, `mismatch`, `z-mismatch`,
  `encode-failed`, `poll-error`) and no premature `power-off` through the
  entire session on non-planar VBE, fullscreen DirectDraw, and native DCP
  sessions.
- **No hardcoded lab probe list**: Unlike `graphics.py`, `endurance.py` does
  not require `G9GFX`/`G9GL`/`G9D3D`/`GLGAME`/`DXGAME` markers, so arbitrary
  Win9x games and benchmarks can be verified directly.
- **Multiple boost cycles**: Interactive sessions that cool `<= 65 °C` for
  `>= 20 s` between workloads (triggering Aura's automatic cooldown release)
  and later re-enter boost are supported, while reacquisition after an SMC
  takeover remains a hard failure.
- **Optional serial timestamps**: Standard J516c `guest-serial.bin` captures
  contain no per-line timestamps; `endurance.py` uses actual CSM `seq`
  progression plus Aura `console.log` `TTY> [t]` timestamps. If a host capture
  wrapper prefixes lines with `[sec.usec]`, ISO-8601, or epoch timestamps,
  `endurance.py` automatically parses, cross-checks, and stall-checks them.

## Verification Scope and Honest Limitations

- **Offline log verifier only**: `endurance.py` inspects recorded serial and
  Aura console captures offline. It does not access J516c hardware, execute
  Win9x guests, write SMC keys, or replace Apple SMC hardware thermal
  protection.
- **Post-512 GPU draw visibility in non-planar modes**: Because
  `drivers/graphics/agx/firmware/platform.c` suppresses `submit`/`retired` logs
  after draw 512 and only emits `desktop`/`desktop-checked` on planar Mode 12h
  VGA, a fullscreen DirectDraw, VBE, or native DCP game running past 512 draws
  proves active admission and zero GPU faults/timeouts through session end, but
  cannot prove exact draw count or frame rate past draw 512 from firmware logs
  alone.
- **Post-180 transient spikes**: After `seq=180`, `PollLegacyPower` logs every
  30 `seq` units (~30 s) plus every `guard` tier change, `fan` policy change,
  and `!HotValid` sample. A brief temperature spike that stays entirely within
  the same `guard` tier and returns before the next `seq % 30 == 0` heartbeat
  is not visible between heartbeats (though crossing any new tier logs
  immediately).
- **Manual `|` release vs full guest shutdown**: Captures ended by serial `|`
  close SMC cleanly (`[CSM-POWER] close ack=1`) before `CsmMachineRun` exits
  and before `g9_hw_stop()` logs `[G9AGX] power-off`. Use a normal guest
  shutdown with `--require-gpu-power-off` when qualifying full GPU teardown.
- **No rendering correctness or FPS certification**: `endurance.py` verifies
  firmware GPU retirement, comparison matches (when built with `--compare`),
  and thermal/power endurance. Visual game scene accuracy, frame rate, audio,
  and arbitrary game compatibility remain separate checks.
- **Session length**. A short API comparison uses `--mode session`.
  Endurance qualification requires 600 seconds or more. On December 28,
  the Windows 95 GLQuake run spanned 628 seconds, peaked at 87.9 °C and
  ended at 69.6 °C. This run verified cooling and SMC release. The manual
  exit did not capture GPU power-off. Use the explicit terminal exit and
  `--require-gpu-power-off` when checking both operations.
