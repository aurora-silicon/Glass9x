#!/usr/bin/env python3
"""Fail-closed offline P0 thermal, power, and GPU endurance verifier for J516c Glass9x.

Verifies recorded J516c serial (guest-serial.bin) and Aura EL2 console
(console.log) captures offline without exporting raw logs, host paths, or
machine/profile identifiers.

Design highlights:
- Default --mode endurance enforces >= 600 s continuous CSM sequence/timestamp
  duration and active GPU coverage so short probe runs cannot be promoted.
- Explicit --mode session checks thermal safety, cooling guard compliance,
  cold fan spin-up, release confirmation, and matched host/GPU evidence on
  shorter captures while stamping endurance_qualified=false.
- Supports both the Glass9x graphics lab and real J516c games/workloads
  (including > 512 draws past platform.c's per-draw logging cap, GPU-only and
  compare builds, windowed VGA, VBE/fullscreen DirectDraw, native DCP panel,
  and multi-boot guest-only restarts).
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
from datetime import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import sys
import tempfile

SCHEMA_VERSION = 1
TOOL_NAME = "tools/win9x/lab/endurance.py"

ENDURANCE_MIN_FLOOR_S = 600.0
ENDURANCE_GPU_MIN_FLOOR_S = 300.0
SESSION_MIN_FLOOR_S = 10.0

J516C_MMIO = (0x408000000, 0x40A400000, 0x6C000)
J516C_GPU_ID = 0x07041100
J516C_MAX_CORES = 40
AGX_DRAW_LOG_CAP = 512
AGX_COMPARE_LOG_CAP = 4096

CSM_POWER_SAMPLE_RE = re.compile(
    rb"\[CSM-POWER\] seq=(\d+) mask=([\da-fA-F]+) pct=(\d+) ac=(\d+) chg=(\d+) "
    rb"fan=(\d+) hot=(\d+) pack=(\d+) rpm=(\d+),(\d+) max=(\d+),(\d+) guard=(\d+)"
)
CSM_POWER_CLOSE_RE = re.compile(rb"\[CSM-POWER\] close ack=([01])")
TEMP_POWER_CLOSE_RE = re.compile(rb"\[TEMP\] Power session closed ack=([01])")
TEMP_RESTART_RE = re.compile(rb"\[TEMP\] Guest-only restart (\d+), retaining RAM disk")
TEMP_SNAPSHOT_FAIL_RE = re.compile(rb"\[TEMP\] Snapshot failure")
CSM_EXIT_RE = re.compile(rb"\[CSM\] Guest exited: Reason=(\d+)")
AGX_EVENT_RE = re.compile(
    rb"\[G9AGX\] ([a-z0-9-]+) ([a-fA-F0-9]+) ([a-fA-F0-9]+) ([a-fA-F0-9]+)(?=\r?$|\s)"
)
HOST_OPENCL_RE = re.compile(rb"\[G9GPU\]")

TS_BRACKET_RE = re.compile(rb"^\[\s*(\d+(?:\.\d+)?)\s*\]$")
TS_ISO_RE = re.compile(
    rb"^(\d{4}-\d{2}-\d{2}[T ]\d{2}:\d{2}:\d{2}(?:\.\d+)?(?:Z|[+-]\d{2}:?\d{2})?)$"
)
TS_FLOAT_RE = re.compile(rb"^(\d+\.\d+|\d{9,})$")

CONSOLE_HV_CSM_RE = re.compile(rb"(?:TTY>\s*\[\s*(\d+\.\d+)\]\s*)?(HV:\s*CSM[^\r\n]*)")
CONSOLE_FAULT_WORD_RE = re.compile(
    rb"(?:fail|fault|error|timeout|abort|disarm|unconfirmed|reject|panic|warn)",
    re.IGNORECASE,
)

AGX_INIT_ORDER = (
    "windows",
    "boot-config",
    "rtkit-running",
    "admitted",
    "open-begin",
    "open-end",
)
AGX_DRAW_KINDS = {"submit", "state", "retired", "matched"}
AGX_DESKTOP_KINDS = {"desktop", "desktop-checked"}
AGX_FAULT_KINDS = {
    "profile-refused",
    "identity-refused",
    "unsupported-image",
    "adt-refused",
    "segments-refused",
    "mapping-failed",
    "ram-overlap",
    "wc-failed",
    "resources",
    "unsupported-rtkit",
    "reserve-failed",
    "boot-state",
    "boot-failed",
    "encode-failed",
    "submit-failed",
    "mismatch",
    "z-mismatch",
    "poll-error",
}
AGX_KNOWN_KINDS = set(AGX_INIT_ORDER) | AGX_DRAW_KINDS | AGX_DESKTOP_KINDS | AGX_FAULT_KINDS | {
    "power-off"
}

GUEST_FATAL_MARKERS: tuple[tuple[str, bytes], ...] = (
    ("triple_fault", b"Triple fault"),
    ("g9hd_failed", b"[G9HD] failed"),
    ("panel_fault", b"[G9PANEL] fault"),
    ("panel_service_error", b"[G9PANEL] service-error"),
    ("panel_swap_failed", b"[G9PANEL] swap-failed"),
    ("panel_duplicate", b"[G9PANEL] duplicate"),
    ("panel_flush_fail", b"[G9PANEL] flush-fail"),
    ("g9smc_stale", b"[G9SMC] state=stale"),
    ("g9smc_range_err", b"[G9SMC] state=range_err"),
    ("g9smc_unavail", b"[G9SMC] state=unavail"),
    ("g9smc_batt_critical", b"[G9SMC] batt=critical"),
    ("g9apm_fail", b"[G9APM] result=FAIL"),
    ("verify_io_failure", b"[VERIFY] I/O failure"),
    ("verify_32mib_io_failure", b"[VERIFY] 32 MiB I/O failure"),
    ("glgame_fail", b"[GLGAME] FAIL"),
    ("dxgame_fail", b"[DXGAME] FAIL"),
)

LAB_CLIENT_PREFIXES: tuple[tuple[str, bytes], ...] = (
    ("G9GFX", b"[G9GFX] start"),
    ("G9GL", b"[G9GL] start"),
    ("G9D3D", b"[G9D3D] start"),
    ("G9PIPE", b"[G9PIPE] start"),
    ("GLTEST", b"[GLTEST] start"),
    ("DDTEST", b"[G9DD] start"),
    ("DXTEST", b"[DXTEST] readback pass"),
    ("GLGAME", b"[GLGAME] start"),
    ("DXGAME", b"[DXGAME] start"),
    ("QUALITY", b"[QUALITY] start"),
)


@dataclass(frozen=True)
class PowerSample:
    offset: int
    seq: int
    mask: int
    pct: int
    ac: int
    chg: int
    fan: int
    hot: int
    pack: int
    rpm0: int
    rpm1: int
    max0: int
    max1: int
    guard: int
    serial_ts: float | None

    @property
    def hot_valid(self) -> bool:
        return bool(self.mask & 0x10) and 150 <= self.hot <= 1450

    @property
    def any_fan_stopped(self) -> bool:
        return bool((self.mask & 0x40 and self.rpm0 == 0) or (self.mask & 0x80 and self.rpm1 == 0))

    @property
    def both_fans_stopped(self) -> bool:
        return (self.mask & 0xC0) == 0xC0 and self.rpm0 == 0 and self.rpm1 == 0


@dataclass(frozen=True)
class AgxEvent:
    offset: int
    kind: str
    a: int
    b: int
    c: int


@dataclass(frozen=True)
class ConsoleEvent:
    kind: str
    ts: float | None


def parse_leading_timestamp(prefix: bytes) -> float | None:
    stripped = prefix.strip()
    if not stripped:
        return None
    m = TS_BRACKET_RE.match(stripped)
    if m:
        return float(m.group(1))
    m = TS_ISO_RE.match(stripped)
    if m:
        text = m.group(1).decode("ascii")
        if text.endswith("Z"):
            text = text[:-1] + "+00:00"
        return datetime.fromisoformat(text).timestamp()
    m = TS_FLOAT_RE.match(stripped)
    if m:
        return float(m.group(1))
    return None


def compute_guard_v1_bounds(eff_hot: int) -> tuple[int, int]:
    """Return (min_delay, hold_ceiling) in 100 ns units from patch_cooling.py."""
    if eff_hot >= 920:
        min_delay = 160000
    elif eff_hot >= 880:
        min_delay = 100000
    elif eff_hot >= 830:
        min_delay = 40000
    elif eff_hot >= 780:
        min_delay = 20000
    else:
        min_delay = 0

    if eff_hot > 880:
        hold_ceiling = 160000
    elif eff_hot > 840:
        hold_ceiling = 100000
    elif eff_hot > 790:
        hold_ceiling = 40000
    elif eff_hot > 740:
        hold_ceiling = 20000
    else:
        hold_ceiling = 0

    return min_delay, hold_ceiling


def compute_guard_v1_exact(current_delay: int, hot: int, any_fan_stopped: bool) -> int:
    eff_hot = hot + (40 if any_fan_stopped else 0)
    min_delay, hold_ceiling = compute_guard_v1_bounds(eff_hot)
    if min_delay > current_delay:
        return min_delay
    if hold_ceiling < current_delay:
        return hold_ceiling if hold_ceiling > min_delay else min_delay
    return current_delay


def interval_time_ge_threshold(a: int, b: int, threshold: int, dt: float) -> float:
    """Linearly interpolate duration within dt where value >= threshold."""
    if dt <= 0.0:
        return 0.0
    if a >= threshold and b >= threshold:
        return dt
    if a < threshold and b < threshold:
        return 0.0
    hi = max(a, b)
    lo = min(a, b)
    return dt * (hi - threshold) / (hi - lo)


def percentile(values: list[float], pct: float) -> float:
    ordered = sorted(values)
    if len(ordered) == 1:
        return ordered[0]
    pos = (len(ordered) - 1) * pct
    lo = int(pos)
    hi = min(len(ordered) - 1, lo + 1)
    frac = pos - lo
    return ordered[lo] + (ordered[hi] - ordered[lo]) * frac


def round_num(value: float | None, digits: int = 2) -> float | None:
    if value is None:
        return None
    return round(float(value), digits)


def parse_serial(data: bytes) -> dict:
    samples: list[PowerSample] = []
    close_acks: list[tuple[int, int]] = []
    manual_closes: list[tuple[int, int]] = []
    restarts: list[tuple[int, int]] = []
    guest_exits: list[tuple[int, int]] = []
    snapshot_failures: list[int] = []
    malformed_power_lines = 0

    offset = 0
    for line in data.splitlines(keepends=True):
        if b"[CSM-POWER]" in line:
            sample_matches = list(CSM_POWER_SAMPLE_RE.finditer(line))
            close_matches = list(CSM_POWER_CLOSE_RE.finditer(line))
            if len(sample_matches) + len(close_matches) != line.count(b"[CSM-POWER]"):
                malformed_power_lines += 1
            for m in sample_matches:
                ts = parse_leading_timestamp(line[: m.start()]) if len(sample_matches) == 1 else None
                vals = m.groups()
                samples.append(
                    PowerSample(
                        offset=offset + m.start(),
                        seq=int(vals[0]),
                        mask=int(vals[1], 16),
                        pct=int(vals[2]),
                        ac=int(vals[3]),
                        chg=int(vals[4]),
                        fan=int(vals[5]),
                        hot=int(vals[6]),
                        pack=int(vals[7]),
                        rpm0=int(vals[8]),
                        rpm1=int(vals[9]),
                        max0=int(vals[10]),
                        max1=int(vals[11]),
                        guard=int(vals[12]),
                        serial_ts=ts,
                    )
                )
            for m in close_matches:
                close_acks.append((offset + m.start(), int(m.group(1))))

        if b"[TEMP]" in line:
            for m in TEMP_POWER_CLOSE_RE.finditer(line):
                manual_closes.append((offset + m.start(), int(m.group(1))))
            for m in TEMP_RESTART_RE.finditer(line):
                restarts.append((offset + m.start(), int(m.group(1))))
            for m in TEMP_SNAPSHOT_FAIL_RE.finditer(line):
                snapshot_failures.append(offset + m.start())

        if b"[CSM]" in line:
            for m in CSM_EXIT_RE.finditer(line):
                guest_exits.append((offset + m.start(), int(m.group(1))))

        offset += len(line)

    agx_events: list[AgxEvent] = [
        AgxEvent(
            offset=m.start(),
            kind=m.group(1).decode("ascii"),
            a=int(m.group(2), 16),
            b=int(m.group(3), 16),
            c=int(m.group(4), 16),
        )
        for m in AGX_EVENT_RE.finditer(data)
    ]
    agx_raw_count = data.count(b"[G9AGX]")
    malformed_agx = max(0, agx_raw_count - len(agx_events))
    host_opencl_markers = len(HOST_OPENCL_RE.findall(data))

    return {
        "samples": samples,
        "close_acks": close_acks,
        "manual_closes": manual_closes,
        "restarts": restarts,
        "guest_exits": guest_exits,
        "snapshot_failures": snapshot_failures,
        "malformed_power_lines": malformed_power_lines,
        "agx_events": agx_events,
        "malformed_agx": malformed_agx,
        "host_opencl_markers": host_opencl_markers,
    }


def parse_console(data: bytes) -> dict:
    events: list[ConsoleEvent] = []
    unexpected_faults = 0
    for line in data.splitlines():
        if b"HV:" not in line or b"CSM" not in line:
            continue
        m = CONSOLE_HV_CSM_RE.search(line)
        if not m:
            continue
        ts = float(m.group(1)) if m.group(1) is not None else None
        msg = m.group(2)
        if b"HV: CSM fans spinning, deferring acquisition" in msg:
            events.append(ConsoleEvent("spinup_deferred", ts))
        elif b"HV: CSM fan boost disarmed" in msg:
            events.append(ConsoleEvent("boost_disarmed", ts))
        elif b"HV: CSM fan boost ended by SMC" in msg:
            events.append(ConsoleEvent("controller_takeover", ts))
        elif b"HV: CSM fan release verified" in msg:
            events.append(ConsoleEvent("release_verified", ts))
        elif b"HV: CSM fan release unconfirmed" in msg:
            events.append(ConsoleEvent("release_unconfirmed", ts))
        elif CONSOLE_FAULT_WORD_RE.search(msg):
            unexpected_faults += 1
    return {
        "events": events,
        "unexpected_faults": unexpected_faults,
    }


def verified_fan_wakes(
    samples: list[PowerSample], console: bytes, events: list[ConsoleEvent]
) -> tuple[set[int], dict[int, float]]:
    """Return pre-manual wake sequences and the release time of each cancellation.

    Aura counts accepted polls. The host advances the G9SM sequence by two
    on each publication. The two streams must independently agree, including
    through the unconfirmed phase. Never infer a wake from zero RPM alone.
    """
    phases = re.findall(
        rb"\[\s*(\d+\.\d+)\]\s+HV: CSM wake (system|automatic|manual|cancel) "
        rb"poll=(\d+) hot=(\d+) rpm=(\d+)/(\d+)\r?$", console, re.MULTILINE
    )
    if len(phases) != console.count(b"HV: CSM wake "):
        raise ValueError("incomplete wake trace")
    by_seq = {s.seq: s for s in samples}
    waking: set[int] = set()
    canceled: dict[int, float] = {}
    releases = [e.ts for e in events if e.kind == "release_verified" and e.ts is not None]
    deferrals = [e.ts for e in events if e.kind == "spinup_deferred" and e.ts is not None]
    last = pos = 0
    last_time = -1.0
    while pos < len(phases):
        count = 2 if pos + 1 < len(phases) and phases[pos + 1][1] == b"cancel" else 3
        group = phases[pos:pos + count]
        pos += count
        names = [r[1] for r in group]
        if names not in ([b"system", b"automatic", b"manual"],
                         [b"system", b"automatic", b"cancel"], [b"system", b"cancel"]):
            raise ValueError("out-of-order wake phases")
        start, end = int(group[0][2]) * 2, int(group[-1][2]) * 2
        if start <= last or float(group[0][0]) <= last_time:
            raise ValueError("out-of-order wake polls")
        last_time = float(group[-1][0])
        for a, b in zip(group, group[1:]):
            # Aura polls at most once per second. Allow console timestamp
            # jitter around each firmware deadline, never an unbounded wait.
            polls = int(b[2]) - int(a[2])
            if not 1 <= polls <= 10 or not polls - 0.05 <= float(b[0]) - float(a[0]) <= 10.05:
                raise ValueError("wake deadline exceeded")
        for _, _, poll, hot, left, right in group:
            s = by_seq.get(int(poll) * 2)
            if not s or (s.hot, s.rpm0, s.rpm1) != (int(hot), int(left), int(right)):
                raise ValueError("wake telemetry mismatch")
        prev = by_seq.get(start - 2)
        if (not prev or not prev.both_fans_stopped or not prev.hot_valid
                or prev.mask & 0x308 != 0x308 or prev.fan != 1
                or not by_seq[start].both_fans_stopped or by_seq[start].hot < 740):
            raise ValueError("wake requires two system idle samples")
        cancel = names[-1] == b"cancel"
        for seq in range(start, end if cancel else end + 2, 2):
            s = by_seq.get(seq)
            if (not s or not s.hot_valid or s.hot < 700 or s.mask & 0x3C8 != 0x3C0
                    or s.fan or max(s.rpm0, s.rpm1) > 8000
                    or not (4000 <= s.max0 <= 8000 and 4000 <= s.max1 <= 8000)
                    or (s.max0, s.max1) != (prev.max0, prev.max1)):
                raise ValueError("missing or invalid wake sample")
        last = end
        if cancel:
            # A cool workload can finish before the SMC starts the rotors.
            # A cancellation is never evidence of a successful boost.
            ts = float(group[-1][0])
            confirmed = [t for t in releases if 0 <= t - ts <= 6.05]
            if (not by_seq[end].hot_valid or by_seq[end].hot >= 700 or by_seq[end].fan == 2
                    or len(confirmed) != 1 or confirmed[0] in canceled.values()):
                raise ValueError("unconfirmed wake cancellation")
            canceled[end] = confirmed[0]
            waking.update(range(start, end, 2))
            continue
        # A previous episode's deferral cannot prove a later manual write
        # waited one poll after the SMC started both rotors.
        automatic = float(group[1][0])
        if not any(automatic <= ts <= last_time - 0.95 for ts in deferrals):
            raise ValueError("missing spin-up deferral before manual acquisition")
        if any(min(by_seq[i].rpm0, by_seq[i].rpm1) < 1000 for i in (end - 2, end)):
            raise ValueError("manual acquisition before two live tachometer polls")
        if not any(
            (s := by_seq.get(seq)) and s.mask & 8 and s.fan == 2
            for seq in (end + 2, end + 4)
        ):
            raise ValueError("wake did not reach verified boost")
        # Only the SMC-controlled interval is explained by the handshake.
        # Manual acquisition and ramp still face the normal unknown-policy cap.
        waking.update(range(start, end, 2))
    # Aura may take the shared test key at 74 C with both rotors stopped.
    # A console truncated before that wake must not reuse an earlier release.
    for s in samples:
        if (s.both_fans_stopped and s.hot_valid and s.hot >= 740
                and not s.mask & 8 and s.seq not in waking):
            raise ValueError("stationary fan transition without wake evidence")
    return waking, canceled


def cooldown_transition(boost: PowerSample, transition: PowerSample) -> bool:
    """Exclude a ramp dip. Cooldown needs sustained cold and both rotors at speed."""
    return (
        boost.mask & 8 and boost.fan == 2 and boost.hot_valid
        # A sparse heartbeat may predate the entire cooldown.
        and (boost.hot <= 650 or (transition.seq >= 180 and transition.seq > boost.seq + 2))
        and transition.mask == 0x3F7 and transition.fan == 0
        and transition.hot_valid and transition.hot <= 650
        and 0 < transition.max0 <= 8000 and 0 < transition.max1 <= 8000
        and transition.rpm0 * 10 >= transition.max0 * 8
        and transition.rpm1 * 10 >= transition.max1 * 8
    )


def verified_cooldown_poll(
    samples: list[PowerSample], idx: int, episode: int,
    exits: list[ConsoleEvent], restart_offsets: list[int], min_times: list[float],
) -> bool:
    """Recognize the release poll before automatic mode or immediate reacquisition."""
    if idx < 2 or not 1 <= episode <= len(exits):
        return False
    following = samples[idx]
    # Relock can consume a second unknown-policy poll. Its temperature
    # may rise before the controller reports automatic mode.
    start = idx - 1
    if (idx >= 3 and samples[start].fan == 0 and samples[start - 1].fan == 0
            and samples[start].seq == samples[start - 1].seq + 2):
        start -= 1
    boost, transition = samples[start - 1:start + 1]
    # Aura reads modes before boost_step(). On an explicit cooldown release
    # that read is still manual, but the boost flag has already cleared.
    # The next poll can already be warm again. A missing policy alone says
    # nothing about ownership, so require both tachometers and Aura's ack.
    if not (
        cooldown_transition(boost, transition)
        and following.seq == samples[idx - 1].seq + 2
        and not any(boost.offset < off <= following.offset for off in restart_offsets)
    ):
        return False
    event = exits[episode - 1]
    return (
        event.kind == "release_verified" and event.ts is not None
        and event.ts >= min_times[start]
        and all(e.kind == "release_verified" for e in exits[:episode - 1])
    )


def verify_capture(
    serial_bytes: bytes,
    console_bytes: bytes,
    *,
    mode: str = "endurance",
    gpu_mode: str = "agx",
    min_duration_s: float = 600.0,
    min_gpu_duration_s: float = 300.0,
    min_gpu_draws: int = 1,
    max_peak_c: float = 94.5,
    max_hot_soak_s: float = 120.0,
    max_pack_c: float = 50.0,
    expect_boots: int | None = None,
    require_cold_start: bool = False,
    require_release_verified: bool = False,
    require_gpu_power_off: bool = False,
    require_apm: bool = False,
) -> dict:
    checks: list[dict] = []
    failures: list[dict] = []

    def record(check_id: str, ok: bool, category: str, detail: str) -> None:
        checks.append({"id": check_id, "status": "pass" if ok else "fail", "detail": detail})
        if not ok:
            failures.append({"id": check_id, "category": category, "detail": detail})

    serial_sha = hashlib.sha256(serial_bytes).hexdigest()
    console_sha = hashlib.sha256(console_bytes).hexdigest()

    record(
        "inputs.distinct_nonempty",
        bool(serial_bytes) and bool(console_bytes) and serial_sha != console_sha,
        "host_gpu_match",
        "serial and console logs must be non-empty distinct files",
    )

    parsed_serial = parse_serial(serial_bytes)
    parsed_console = parse_console(console_bytes)

    samples: list[PowerSample] = parsed_serial["samples"]
    try:
        wake_seqs, canceled_wakes = verified_fan_wakes(samples, console_bytes, parsed_console["events"])
    except ValueError as exc:
        wake_seqs, canceled_wakes = set(), {}
        record("cold_start.wake_evidence", False, "cold_spinup", str(exc))
    else:
        if wake_seqs:
            record("cold_start.wake_evidence", True, "cold_spinup",
                   f"verified SMC-controlled wake polls={len(wake_seqs)}")
    close_acks: list[tuple[int, int]] = parsed_serial["close_acks"]
    manual_closes: list[tuple[int, int]] = parsed_serial["manual_closes"]
    restarts: list[tuple[int, int]] = parsed_serial["restarts"]
    guest_exits: list[tuple[int, int]] = parsed_serial["guest_exits"]
    snapshot_failures: list[int] = parsed_serial["snapshot_failures"]
    agx_events: list[AgxEvent] = parsed_serial["agx_events"]
    console_events: list[ConsoleEvent] = parsed_console["events"]

    record(
        "power.no_malformed_lines",
        parsed_serial["malformed_power_lines"] == 0,
        "thermal",
        f"malformed [CSM-POWER] lines={parsed_serial['malformed_power_lines']}",
    )
    record(
        "power.samples_present",
        len(samples) >= 2,
        "short_sample",
        f"logged [CSM-POWER] samples={len(samples)} (minimum 2)",
    )

    # Boot segmentation via [TEMP] Guest-only restart markers.
    restart_offsets = [off for off, _ in restarts]
    restart_nums = [num for _, num in restarts]
    expected_restart_nums = list(range(1, len(restarts) + 1))
    record(
        "guest.restart_sequence",
        restart_nums == expected_restart_nums and len(restarts) <= 6,
        "host_gpu_match",
        f"restarts={len(restarts)} numbers={restart_nums}",
    )

    boot_bounds: list[tuple[int, int]] = []
    prev_off = 0
    for off in restart_offsets:
        boot_bounds.append((prev_off, off))
        prev_off = off
    boot_bounds.append((prev_off, len(serial_bytes)))
    boot_count = len(boot_bounds)

    if expect_boots is not None:
        record(
            "guest.expected_boots",
            boot_count == expect_boots,
            "host_gpu_match",
            f"observed boots={boot_count}, expected={expect_boots}",
        )

    # Sequence continuity and timestamps.
    first_seq = samples[0].seq if samples else None
    last_seq = samples[-1].seq if samples else None
    bad_parity_or_order = 0
    seq_gaps_lt180 = 0
    skipped_30_heartbeats = 0
    restart_rate_limit_races = 0

    for idx, s in enumerate(samples):
        if s.seq < 2 or s.seq % 2 != 0:
            bad_parity_or_order += 1
        if idx > 0:
            prev_s = samples[idx - 1]
            if s.seq <= prev_s.seq:
                bad_parity_or_order += 1
            else:
                if s.seq < 180 and (s.seq - prev_s.seq) != 2:
                    seq_gaps_lt180 += 1
                if s.seq >= 180:
                    if s.seq - prev_s.seq > 30:
                        skipped_30_heartbeats += 1
                    else:
                        for k in range(max(180, prev_s.seq + 2), s.seq, 2):
                            if k % 30 == 0:
                                skipped_30_heartbeats += 1
                                break

    # Check if the first sample immediately after a guest restart had mask=0 (FM-13).
    for off in restart_offsets:
        after = [s for s in samples if s.offset >= off]
        if after and after[0].mask == 0:
            restart_rate_limit_races += 1

    record(
        "duration.sequence_start",
        first_seq == 2,
        "short_sample",
        f"first_seq={first_seq} (expected 2 for full-session capture)",
    )
    record(
        "duration.sequence_monotonic_even",
        bad_parity_or_order == 0,
        "short_sample",
        f"invalid/non-monotonic sequence count={bad_parity_or_order}",
    )
    record(
        "duration.sequence_continuous",
        seq_gaps_lt180 == 0 and skipped_30_heartbeats == 0,
        "short_sample",
        f"gaps_lt180={seq_gaps_lt180} skipped_30_heartbeats={skipped_30_heartbeats}",
    )
    record(
        "power.restart_no_rate_limit_race",
        restart_rate_limit_races == 0,
        "thermal",
        f"post-restart mask=0 races={restart_rate_limit_races}",
    )

    # Per-sample minimum elapsed time from CSM sequence (2.0 s/poll, >= 1.0 s across restart).
    seq_min_times: list[float] = []
    if samples:
        first_off = samples[0].offset
        for s in samples:
            r_before = sum(1 for off in restart_offsets if first_off < off <= s.offset)
            seq_min_times.append(max(0.0, float(s.seq - samples[0].seq) - float(r_before)))
    seq_min_elapsed_s = seq_min_times[-1] if seq_min_times else 0.0

    # Optional serial line timestamps.
    ts_present_count = sum(1 for s in samples if s.serial_ts is not None)
    has_serial_ts = bool(samples) and ts_present_count == len(samples)
    partial_serial_ts = 0 < ts_present_count < len(samples)
    serial_ts_elapsed_s: float | None = None
    serial_ts_non_monotonic = 0
    polling_stalls = 0
    ts_seq_contradiction = False

    if partial_serial_ts:
        record(
            "duration.serial_timestamps_complete",
            False,
            "short_sample",
            f"partial serial timestamps ({ts_present_count}/{len(samples)} samples)",
        )
    elif has_serial_ts:
        ts_vals = [s.serial_ts for s in samples if s.serial_ts is not None]
        serial_ts_elapsed_s = ts_vals[-1] - ts_vals[0]
        for idx in range(1, len(samples)):
            dt_ts = ts_vals[idx] - ts_vals[idx - 1]
            dt_seq = max(2, samples[idx].seq - samples[idx - 1].seq)
            if dt_ts < 0.0:
                serial_ts_non_monotonic += 1
            elif dt_ts > max(60.0, float(dt_seq) * 4.0):
                polling_stalls += 1
        if serial_ts_elapsed_s < seq_min_elapsed_s * 0.95 - 2.0:
            ts_seq_contradiction = True
        record(
            "duration.serial_timestamps_monotonic",
            serial_ts_non_monotonic == 0,
            "short_sample",
            f"backwards serial timestamps={serial_ts_non_monotonic}",
        )
        record(
            "duration.serial_timestamps_match_sequence",
            not ts_seq_contradiction,
            "short_sample",
            f"serial_ts_elapsed_s={serial_ts_elapsed_s:.2f} seq_min_elapsed_s={seq_min_elapsed_s:.2f}",
        )
        record(
            "duration.no_polling_stalls",
            polling_stalls == 0,
            "thermal",
            f"polling stalls detected={polling_stalls}",
        )

    eff_times: list[float]
    if has_serial_ts and serial_ts_elapsed_s is not None and serial_ts_non_monotonic == 0:
        ts0 = samples[0].serial_ts
        assert ts0 is not None
        eff_times = [(s.serial_ts - ts0) for s in samples if s.serial_ts is not None]
        effective_elapsed_s = min(seq_min_elapsed_s, serial_ts_elapsed_s)
    else:
        eff_times = seq_min_times
        effective_elapsed_s = seq_min_elapsed_s

    console_ts_list = [e.ts for e in console_events if e.ts is not None]
    if has_serial_ts:
        duration_basis = "csm_sequence_and_serial_timestamps"
    elif console_ts_list:
        duration_basis = "csm_sequence_and_console_timestamps"
    else:
        duration_basis = "csm_sequence"

    record(
        "duration.minimum_elapsed",
        effective_elapsed_s >= min_duration_s,
        "short_sample",
        f"effective_elapsed_s={effective_elapsed_s:.1f}s (minimum {min_duration_s:.1f}s for mode={mode})",
    )

    # Field range, thermal, guard, battery, fan, and cold spin-up checks.
    mask_range_errors = 0
    field_range_errors = 0
    valid_temps: list[int] = []
    pack_temps: list[int] = []
    rpm0_vals: list[int] = []
    rpm1_vals: list[int] = []
    max0_vals: list[int] = []
    max1_vals: list[int] = []
    pct_vals: list[int] = []
    ac_online_samples = 0
    ac_offline_samples = 0
    charging_samples = 0
    stationary_samples = 0
    policy_counts = {"automatic": 0, "boost": 0, "unknown": 0}

    boost_tach_violations = 0
    asymmetric_fan_samples = 0
    asymmetric_streak = 0
    max_asymmetric_streak = 0
    unknown_policy_streak = 0
    max_unknown_policy_streak = 0

    invalid_temp_samples = 0
    invalid_streak = 0
    max_invalid_streak = 0
    under_throttle_violations = 0
    hysteresis_violations = 0
    invalid_failsafe_violations = 0
    exact_v1_mismatches = 0
    guard_tiers_seen: set[int] = set()

    # Cold fan spin-up state.
    boost_or_acquire_seen = False
    startup_slow_seen = False
    cold_slow_while_hot_seen = False
    cold_slow_while_hot_samples = 0
    last_slow_seq: int | None = None
    first_ge_1000_seq: int | None = None
    first_boost_or_acquire_seq: int | None = None
    premature_boost_violations = 0

    # Boost episode / takeover / cooldown state.
    in_boost = False
    cool_streak_start_t: float | None = None
    takeover_occurred = False
    boost_reacquired_after_takeover = False
    boost_episodes = 0
    midrun_hot_takeovers = 0
    cooldown_candidates = 0
    takeover_seqs: list[int] = []
    fan_exits = [e for e in console_events if e.kind == "release_verified"
                 and e.ts not in canceled_wakes.values()]
    # Aura disables acquisition for the rest of the session on takeover.
    # A terminal SMC event cannot describe an earlier delayed relock.
    c_takeover = [e for e in console_events if e.kind == "controller_takeover"]
    last_control = max((i for i, s in enumerate(samples) if s.fan != 1), default=-1)
    last_boost = max((i for i, s in enumerate(samples) if s.mask & 8 and s.fan == 2), default=-1)
    ambiguous_relock = False

    prev_guard = 0
    prev_seq: int | None = None
    critical_battery_samples = 0

    for idx, s in enumerate(samples):
        t_cur = eff_times[idx] if idx < len(eff_times) else 0.0
        guard_tiers_seen.add(s.guard)

        if s.mask & ~0x3FF:
            mask_range_errors += 1
        if (s.mask & 0x01) and s.pct > 100:
            field_range_errors += 1
        if (s.mask & 0x02) and s.ac not in (0, 1):
            field_range_errors += 1
        if (s.mask & 0x04) and s.chg not in (0, 1):
            field_range_errors += 1
        if (s.mask & 0x08) and s.fan not in (1, 2):
            field_range_errors += 1
        if (s.mask & 0x10) and not (150 <= s.hot <= 1450):
            field_range_errors += 1
        if (s.mask & 0x20) and s.pack > 1000:
            field_range_errors += 1
        if (s.mask & 0x40) and s.rpm0 > 20000:
            field_range_errors += 1
        if (s.mask & 0x80) and s.rpm1 > 20000:
            field_range_errors += 1
        if (s.mask & 0x100) and not (1 <= s.max0 <= 20000):
            field_range_errors += 1
        if (s.mask & 0x200) and not (1 <= s.max1 <= 20000):
            field_range_errors += 1

        if s.mask & 0x01 and s.pct <= 100:
            pct_vals.append(s.pct)
            if s.pct <= 5 and not ((s.mask & 0x02) and s.ac == 1 and (s.mask & 0x04) and s.chg == 1):
                critical_battery_samples += 1
        if s.mask & 0x02:
            if s.ac == 1:
                ac_online_samples += 1
            elif s.ac == 0:
                ac_offline_samples += 1
        if s.mask & 0x04 and s.chg == 1:
            charging_samples += 1
        if s.mask & 0x20 and s.pack <= 1000:
            pack_temps.append(s.pack)
        if s.mask & 0x40 and s.rpm0 <= 20000:
            rpm0_vals.append(s.rpm0)
        if s.mask & 0x80 and s.rpm1 <= 20000:
            rpm1_vals.append(s.rpm1)
        if s.mask & 0x100 and 1 <= s.max0 <= 20000:
            max0_vals.append(s.max0)
        if s.mask & 0x200 and 1 <= s.max1 <= 20000:
            max1_vals.append(s.max1)

        if s.both_fans_stopped:
            stationary_samples += 1

        if (s.mask & 0xC0) == 0xC0 and (
            (s.rpm0 == 0 and s.rpm1 >= 2000) or (s.rpm1 == 0 and s.rpm0 >= 2000)
        ):
            asymmetric_fan_samples += 1
            asymmetric_streak += 1
            max_asymmetric_streak = max(max_asymmetric_streak, asymmetric_streak)
        else:
            asymmetric_streak = 0

        if s.mask & 0x08 and s.fan == 2:
            policy_counts["boost"] += 1
            unknown_policy_streak = 0
            if (
                (s.mask & 0x3C0) != 0x3C0
                or not (1 <= s.max0 <= 8000)
                or not (1 <= s.max1 <= 8000)
                or s.rpm0 * 10 < 8 * s.max0
                or s.rpm1 * 10 < 8 * s.max1
            ):
                boost_tach_violations += 1
        elif s.mask & 0x08 and s.fan == 1:
            policy_counts["automatic"] += 1
            unknown_policy_streak = 0
        else:
            policy_counts["unknown"] += 1
            unknown_policy_streak = 0 if s.seq in wake_seqs else unknown_policy_streak + 1
            max_unknown_policy_streak = max(max_unknown_policy_streak, unknown_policy_streak)

        # Cooling guard state machine.
        if prev_seq is not None and s.seq - prev_seq > 2:
            # Every !HotValid sample is logged; unlogged intermediate polls were valid.
            invalid_streak = 0

        if s.hot_valid:
            valid_temps.append(s.hot)
            invalid_streak = 0
            eff_hot = s.hot + (40 if s.any_fan_stopped else 0)
            min_d, hold_c = compute_guard_v1_bounds(eff_hot)
            exact_d = compute_guard_v1_exact(prev_guard, s.hot, s.any_fan_stopped)
            if s.guard < min_d:
                under_throttle_violations += 1
            elif s.guard < min(prev_guard, hold_c):
                hysteresis_violations += 1
            if s.guard != exact_d:
                exact_v1_mismatches += 1
        else:
            invalid_temp_samples += 1
            invalid_streak += 1
            max_invalid_streak = max(max_invalid_streak, invalid_streak)
            if s.guard < prev_guard:
                invalid_failsafe_violations += 1
            if invalid_streak >= 2 and s.guard < 40000:
                invalid_failsafe_violations += 1

        prev_guard = s.guard
        prev_seq = s.seq

        # Cold fan spin-up tracking before first boost acquisition.
        is_boost = bool(s.mask & 0x08) and s.fan == 2
        is_auto = bool(s.mask & 0x08) and s.fan == 1
        waking = s.seq in wake_seqs
        after_wake = s.seq - 2 in wake_seqs and not waking and s.seq not in canceled_wakes
        is_acquire = not waking and (s.mask & 0x08) == 0 and s.hot_valid and (s.hot >= 750 or after_wake)
        is_boost_or_acquire = is_boost or is_acquire

        if not boost_or_acquire_seen:
            if is_boost_or_acquire:
                boost_or_acquire_seen = True
                first_boost_or_acquire_seq = s.seq
                if (s.mask & 0xC0) != 0xC0 or s.rpm0 < 1000 or s.rpm1 < 1000:
                    premature_boost_violations += 1
                elif cold_slow_while_hot_seen:
                    if first_ge_1000_seq is None:
                        if last_slow_seq is None or s.seq < 182 or (s.seq - last_slow_seq) < 4:
                            premature_boost_violations += 1
            else:
                if (s.mask & 0xC0) == 0xC0 and (s.rpm0 < 1000 or s.rpm1 < 1000):
                    startup_slow_seen = True
                if not s.hot_valid or (s.mask & 0x3C0) != 0x3C0:
                    cold_slow_while_hot_seen = True
                    last_slow_seq = s.seq
                elif s.hot >= 750 or waking:
                    if s.rpm0 < 1000 or s.rpm1 < 1000:
                        cold_slow_while_hot_seen = True
                        cold_slow_while_hot_samples += 1
                        last_slow_seq = s.seq
                    elif cold_slow_while_hot_seen and first_ge_1000_seq is None:
                        first_ge_1000_seq = s.seq

        # Boost episode and takeover tracking.
        if waking and takeover_occurred:
            boost_reacquired_after_takeover = True
        # Immediate readback can release on a cool poll and allow a fresh
        # acquisition on the very next poll. Both publish an unknown policy.
        # The next automatic sample can mean either a delayed relock or
        # an immediate SMC takeover of the newly acquired fans.
        if (in_boost and is_acquire and idx >= 2
                and cooldown_transition(samples[idx - 2], samples[idx - 1])):
            auto_next = idx + 1 < len(samples) and samples[idx + 1].fan == 1
            if auto_next and not (c_takeover and idx == last_control):
                # A truncated takeover can have the very same timestamps
                # and samples as a delayed relock. Only a later verified
                # boost rules out takeover, which permanently disables it.
                if last_boost <= idx:
                    ambiguous_relock = True
            else:
                record(f"release.cooldown_before_acquire_{s.seq}",
                       verified_cooldown_poll(samples, idx, boost_episodes, fan_exits,
                                              restart_offsets, seq_min_times),
                       "release", "expected a confirmed cooldown before reacquisition")
                in_boost = False
                cooldown_candidates += 1
        if is_boost_or_acquire:
            if takeover_occurred:
                boost_reacquired_after_takeover = True
            if not in_boost:
                in_boost = True
                boost_episodes += 1
                cool_streak_start_t = None
            if s.hot_valid:
                if s.hot <= 650:
                    if cool_streak_start_t is None:
                        cool_streak_start_t = t_cur
                else:
                    cool_streak_start_t = None
        elif is_auto and in_boost:
            prev_t = eff_times[idx - 1] if idx > 0 else 0.0
            cool_span = (
                t_cur - cool_streak_start_t
                if cool_streak_start_t is not None
                else (t_cur - prev_t)
            )
            terminal_takeover = c_takeover and idx == last_control + 1
            if not terminal_takeover and s.hot_valid and (
                (s.hot <= 650 and (cool_span >= 16.0 or s.seq >= 180))
                or verified_cooldown_poll(samples, idx, boost_episodes, fan_exits,
                                           restart_offsets, seq_min_times)
            ):
                cooldown_candidates += 1
            else:
                midrun_hot_takeovers += 1
                takeover_occurred = True
                takeover_seqs.append(s.seq)
            in_boost = False
            cool_streak_start_t = None

    in_boost_at_end = in_boost

    # Sequence/timestamp-weighted thermal and guard durations.
    time_ge_85c_s = 0.0
    time_ge_90c_s = 0.0
    time_ge_92c_s = 0.0
    zero_rpm_ge_90c_s = 0.0
    invalid_temp_duration_s = 0.0
    weighted_temp_sum = 0.0
    weighted_temp_dt = 0.0
    time_by_guard_ms: dict[str, float] = {}

    for idx in range(len(samples) - 1):
        a = samples[idx]
        b = samples[idx + 1]
        dt = max(0.0, eff_times[idx + 1] - eff_times[idx])
        guard_key = f"{a.guard / 10000:.1f}"
        time_by_guard_ms[guard_key] = time_by_guard_ms.get(guard_key, 0.0) + dt
        if a.hot_valid and b.hot_valid:
            weighted_temp_sum += 0.5 * ((a.hot + b.hot) / 10.0) * dt
            weighted_temp_dt += dt
            time_ge_85c_s += interval_time_ge_threshold(a.hot, b.hot, 850, dt)
            t90 = interval_time_ge_threshold(a.hot, b.hot, 900, dt)
            time_ge_90c_s += t90
            time_ge_92c_s += interval_time_ge_threshold(a.hot, b.hot, 920, dt)
            if a.both_fans_stopped and b.both_fans_stopped:
                zero_rpm_ge_90c_s += t90
        else:
            invalid_temp_duration_s += dt

    weighted_mean_c = (
        weighted_temp_sum / weighted_temp_dt
        if weighted_temp_dt > 0.0
        else (sum(valid_temps) / (10.0 * len(valid_temps)) if valid_temps else None)
    )
    peak_c = max(valid_temps) / 10.0 if valid_temps else None
    min_c = min(valid_temps) / 10.0 if valid_temps else None
    last_c = valid_temps[-1] / 10.0 if valid_temps else None
    pack_min_c = min(pack_temps) / 10.0 if pack_temps else None
    pack_max_c = max(pack_temps) / 10.0 if pack_temps else None

    # Tail thermal equilibrium check (enforced in endurance mode).
    tail_window_target = min(300.0, max(180.0, 0.25 * effective_elapsed_s)) if effective_elapsed_s > 0 else 0.0
    tail_points: list[tuple[float, float]] = []
    if samples:
        t_end = eff_times[-1]
        cutoff = t_end - tail_window_target
        for idx, s in enumerate(samples):
            if s.hot_valid and eff_times[idx] >= cutoff:
                tail_points.append((eff_times[idx], s.hot / 10.0))
        if len(tail_points) < 3:
            tail_points = [
                (eff_times[idx], s.hot / 10.0)
                for idx, s in enumerate(samples)
                if s.hot_valid
            ][-3:]

    tail_window_s = (tail_points[-1][0] - tail_points[0][0]) if len(tail_points) >= 2 else 0.0
    tail_mean_c = (sum(y for _, y in tail_points) / len(tail_points)) if tail_points else None
    tail_max_c = max(y for _, y in tail_points) if tail_points else None
    tail_delta_c = (tail_points[-1][1] - tail_points[0][1]) if len(tail_points) >= 2 else 0.0
    tail_slope_c_per_min: float | None = None
    if len(tail_points) >= 2 and tail_window_s > 0.0:
        x_mean = sum(x for x, _ in tail_points) / len(tail_points)
        y_mean = sum(y for _, y in tail_points) / len(tail_points)
        denom = sum((x - x_mean) ** 2 for x, _ in tail_points)
        if denom > 0.0:
            slope_per_s = sum((x - x_mean) * (y - y_mean) for x, y in tail_points) / denom
            tail_slope_c_per_min = slope_per_s * 60.0
        else:
            tail_slope_c_per_min = 0.0

    tail_runaway = False
    if tail_points and tail_mean_c is not None and tail_max_c is not None and tail_slope_c_per_min is not None:
        tail_end_c = tail_points[-1][1]
        if tail_mean_c >= 92.0:
            tail_runaway = True
        elif (tail_end_c >= 88.0 or tail_max_c >= 90.0) and (
            tail_slope_c_per_min > 1.5 and tail_delta_c >= 2.5
        ):
            tail_runaway = True

    record(
        "thermal.valid_data_present",
        bool(valid_temps) and bool(rpm0_vals) and bool(rpm1_vals),
        "thermal",
        f"valid_temp_samples={len(valid_temps)} rpm_samples=({len(rpm0_vals)},{len(rpm1_vals)})",
    )
    record(
        "thermal.field_ranges_valid",
        mask_range_errors == 0 and field_range_errors == 0,
        "thermal",
        f"mask_errors={mask_range_errors} field_range_errors={field_range_errors}",
    )
    record(
        "thermal.invalid_telemetry_bounded",
        max_invalid_streak < 3
        and (
            invalid_temp_samples == 0
            or (
                invalid_temp_duration_s <= max(0.05 * effective_elapsed_s, 4.0)
                and invalid_temp_samples <= max(1, int(0.05 * len(samples)))
            )
        ),
        "thermal",
        f"invalid_temp_samples={invalid_temp_samples} max_streak={max_invalid_streak} invalid_s={invalid_temp_duration_s:.1f}",
    )
    record(
        "thermal.peak_ceiling",
        peak_c is not None and peak_c <= max_peak_c,
        "thermal",
        f"peak_c={peak_c} C (limit <= {max_peak_c} C)",
    )
    record(
        "thermal.hot_soak_bounded",
        time_ge_90c_s <= max_hot_soak_s,
        "thermal",
        f"time_ge_90c_s={time_ge_90c_s:.1f}s (limit <= {max_hot_soak_s:.1f}s)",
    )
    record(
        "thermal.pack_ceiling",
        pack_max_c is None or pack_max_c <= max_pack_c,
        "thermal",
        f"pack_max_c={pack_max_c} C (limit <= {max_pack_c} C)",
    )
    if mode == "endurance":
        record(
            "thermal.tail_equilibrium",
            not tail_runaway,
            "thermal",
            f"tail_mean_c={round_num(tail_mean_c)} tail_delta_c={round_num(tail_delta_c)} slope_c_per_min={round_num(tail_slope_c_per_min)}",
        )
    stalled_hot_end = bool(samples and samples[-1].hot_valid and samples[-1].hot >= 900 and samples[-1].both_fans_stopped)
    record(
        "thermal.fans_not_stalled_hot",
        zero_rpm_ge_90c_s <= 60.0 and not stalled_hot_end,
        "thermal",
        f"zero_rpm_ge_90c_s={zero_rpm_ge_90c_s:.1f}s stalled_hot_end={stalled_hot_end}",
    )
    record(
        "power_guard.v1_curve_and_hysteresis",
        under_throttle_violations == 0 and hysteresis_violations == 0,
        "thermal",
        f"under_throttle={under_throttle_violations} hysteresis={hysteresis_violations} exact_v1_mismatches={exact_v1_mismatches}",
    )
    record(
        "power_guard.invalid_telemetry_failsafe",
        invalid_failsafe_violations == 0,
        "thermal",
        f"invalid_failsafe_violations={invalid_failsafe_violations}",
    )
    record(
        "fans.boost_tachometers_verified",
        boost_tach_violations == 0,
        "thermal",
        f"boost_tach_violations={boost_tach_violations}",
    )
    record(
        "fans.no_single_rotor_stall",
        max_asymmetric_streak < 2,
        "thermal",
        f"asymmetric_samples={asymmetric_fan_samples} max_streak={max_asymmetric_streak}",
    )
    record(
        "fans.policy_not_stuck_unknown",
        max_unknown_policy_streak < 3,
        "thermal",
        f"max_unknown_policy_streak={max_unknown_policy_streak}",
    )
    record(
        "power.battery_not_critical",
        critical_battery_samples == 0,
        "thermal",
        f"critical_battery_samples={critical_battery_samples}",
    )

    # Console events and release / cold-spinup cross-checks.
    c_spinup = [e for e in console_events if e.kind == "spinup_deferred"]
    c_disarm = [e for e in console_events if e.kind == "boost_disarmed"]
    c_rel_ok = [e for e in console_events if e.kind == "release_verified"]
    c_rel_bad = [e for e in console_events if e.kind == "release_unconfirmed"]

    record(
        "release.no_aura_disarm_or_unconfirmed",
        len(c_disarm) == 0 and len(c_rel_bad) == 0 and parsed_console["unexpected_faults"] == 0,
        "release",
        f"boost_disarmed={len(c_disarm)} release_unconfirmed={len(c_rel_bad)} unexpected_faults={parsed_console['unexpected_faults']}",
    )

    close_ack_1 = [off for off, ack in close_acks if ack == 1]
    close_ack_0 = [off for off, ack in close_acks if ack == 0]
    manual_close_1 = [off for off, ack in manual_closes if ack == 1]
    manual_close_0 = [off for off, ack in manual_closes if ack == 0]

    final_close_ok = bool(close_acks) and close_acks[-1][1] == 1 and len(manual_close_0) == 0
    record(
        "release.host_close_acknowledged",
        final_close_ok,
        "release",
        f"close_ack_1={len(close_ack_1)} close_ack_0={len(close_ack_0)} manual_pipe_ack_1={len(manual_close_1)}",
    )

    samples_after_close = 0
    if close_ack_1:
        last_close_off = close_ack_1[-1]
        samples_after_close += sum(1 for s in samples if s.offset > last_close_off)
    if manual_close_1:
        first_manual_off = manual_close_1[0]
        samples_after_close = max(
            samples_after_close, sum(1 for s in samples if s.offset > first_manual_off)
        )
    record(
        "release.no_samples_after_close",
        samples_after_close == 0,
        "release",
        f"samples_after_close={samples_after_close}",
    )
    record(
        "release.no_tempsave_snapshot_failure",
        len(snapshot_failures) == 0,
        "release",
        f"tempsave_snapshot_failures={len(snapshot_failures)}",
    )

    # Cold spin-up verification and console correlation.
    cold_spinup_exercised = False
    if cold_slow_while_hot_seen and boost_episodes >= 1 and premature_boost_violations == 0 and len(c_spinup) >= 1:
        cold_start_state = "verified_cold_spinup_deferred_to_boost"
        cold_spinup_exercised = True
    elif canceled_wakes and boost_episodes == 0:
        cold_start_state = "wake_canceled_before_manual"
    elif cold_slow_while_hot_seen and boost_episodes == 0:
        cold_start_state = "cold_start_remained_automatic"
    elif cold_slow_while_hot_seen:
        cold_start_state = "cold_spinup_violation"
    elif startup_slow_seen:
        cold_start_state = (
            "cold_start_never_hot_for_boost"
            if boost_episodes == 0
            else "cold_start_spun_up_below_threshold"
        )
    else:
        cold_start_state = "warm_start_fans_already_spinning"

    cold_spinup_console_ok = True
    if cold_slow_while_hot_seen and boost_episodes >= 1 and len(c_spinup) == 0:
        cold_spinup_console_ok = False
    if not cold_slow_while_hot_seen and len(c_spinup) > 0:
        cold_spinup_console_ok = False

    record(
        "cold_start.no_premature_acquisition",
        premature_boost_violations == 0,
        "cold_spinup",
        f"premature_boost_violations={premature_boost_violations} state={cold_start_state}",
    )
    record(
        "cold_start.console_serial_consistent",
        cold_spinup_console_ok,
        "cold_spinup",
        f"cold_slow_while_hot={cold_slow_while_hot_seen} boost_episodes={boost_episodes} console_spinup_deferred={len(c_spinup)}",
    )
    if require_cold_start:
        record(
            "cold_start.required",
            cold_spinup_exercised,
            "cold_spinup",
            f"cold_spinup_exercised={cold_spinup_exercised} state={cold_start_state}",
        )

    # Boost ownership <-> Aura console release / takeover reconciliation.
    # A takeover stops further acquisitions. Only the subsequent readback
    # proves release of both fans and any shared test key.
    release_reconciled = (
        not ambiguous_relock
        and len(c_rel_ok) == boost_episodes + len(canceled_wakes)
        and len(c_takeover) >= midrun_hot_takeovers
        and len(c_takeover) <= 1
    )
    record(
        "release.console_serial_reconciled",
        release_reconciled,
        "release",
        (
            f"boost_episodes={boost_episodes} in_boost_at_end={in_boost_at_end} "
            f"midrun_hot_takeovers={midrun_hot_takeovers} cooldown_candidates={cooldown_candidates} "
            f"console_release_verified={len(c_rel_ok)} console_takeovers={len(c_takeover)} "
            f"ambiguous_relock={ambiguous_relock}"
        ),
    )
    # A takeover disables further writes for the session. At low temperatures
    # the serial policy alone cannot distinguish it from an ordinary cooldown.
    if c_takeover and [e.kind for e in console_events[-2:]] != [
        "controller_takeover", "release_verified"
    ]:
        boost_reacquired_after_takeover = True
    record(
        "release.no_reacquire_after_takeover",
        not boost_reacquired_after_takeover,
        "release",
        f"boost_reacquired_after_takeover={boost_reacquired_after_takeover}",
    )

    if not release_reconciled:
        release_outcome = "unconfirmed"
    elif len(c_rel_ok) >= 1 and in_boost_at_end:
        release_outcome = "verified_explicit_release"
    elif len(c_takeover) >= 1 and final_close_ok:
        release_outcome = "smc_reclaimed_system_mode"
    elif len(c_rel_ok) >= 1 and final_close_ok:
        release_outcome = "verified_cooldown_release"
    elif boost_episodes == 0 and final_close_ok:
        release_outcome = "automatic_only_no_boost"
    else:
        release_outcome = "unconfirmed"

    if require_release_verified:
        record(
            "release.explicit_verified_required",
            release_reconciled and len(c_rel_ok) >= 1,
            "release",
            f"console_release_verified={len(c_rel_ok)} outcome={release_outcome}",
        )

    # Aura console timestamp monotonicity and sequence-bound cross-checks.
    console_ts_ok = True
    console_ts_detail = "no_console_timestamps"
    if console_ts_list:
        mono_ok = all(a <= b for a, b in zip(console_ts_list, console_ts_list[1:]))
        order_ok = True
        if c_spinup and c_spinup[0].ts is not None:
            t_first_spin = c_spinup[0].ts
            # A proven cancellation releases Ftst before a later demand for
            # cooling. Only exits from real boost episodes follow spin-up.
            if any(e.ts is not None and e.ts < t_first_spin for e in fan_exits):
                order_ok = False
        seq_time_by_seq = {s.seq: seq_min_times[i] for i, s in enumerate(samples)}
        bound_ok = True
        if in_boost_at_end and c_rel_ok and c_rel_ok[-1].ts is not None:
            if c_rel_ok[-1].ts < seq_min_elapsed_s - 2.0:
                bound_ok = False
        defer_seq = first_ge_1000_seq or first_boost_or_acquire_seq
        if c_spinup and c_spinup[0].ts is not None and defer_seq in seq_time_by_seq:
            t_defer = c_spinup[0].ts
            min_before_defer = seq_time_by_seq[defer_seq]
            if t_defer < min_before_defer - 2.0:
                bound_ok = False
            if in_boost_at_end and c_rel_ok and c_rel_ok[-1].ts is not None:
                min_after_defer = seq_min_elapsed_s - min_before_defer
                if (c_rel_ok[-1].ts - t_defer) < min_after_defer - 2.0:
                    bound_ok = False
        if c_takeover and c_takeover[0].ts is not None and takeover_seqs:
            t_take = c_takeover[0].ts
            tseq = takeover_seqs[0]
            if tseq in seq_time_by_seq and t_take < seq_time_by_seq[tseq] - 2.0:
                bound_ok = False
            if c_spinup and c_spinup[0].ts is not None and defer_seq in seq_time_by_seq and tseq in seq_time_by_seq:
                if (t_take - c_spinup[0].ts) < (seq_time_by_seq[tseq] - seq_time_by_seq[defer_seq]) - 2.0:
                    bound_ok = False
        console_ts_ok = mono_ok and order_ok and bound_ok
        console_ts_detail = f"mono_ok={mono_ok} order_ok={order_ok} bound_ok={bound_ok}"
    record("host_gpu.console_timestamps_consistent", console_ts_ok, "host_gpu_match", console_ts_detail)

    # GPU ([G9AGX]) verification and host correlation.
    agx_faults = [e for e in agx_events if e.kind in AGX_FAULT_KINDS]
    agx_unknown = [e for e in agx_events if e.kind not in AGX_KNOWN_KINDS]
    gpu_summary: dict = {
        "mode_observed": "none",
        "admitted": False,
        "gpu_id": None,
        "cores": None,
        "counter_hz": None,
        "logged_draws": 0,
        "draw_log_capped": False,
        "desktop_events": 0,
        "desktop_frames_min": 0,
        "min_total_gpu_submissions": 0,
        "min_total_app_draws": 0,
        "activity_evidence": "none",
        "logged_gpu_work_span_s": 0.0,
        "post_gpu_start_duration_s": 0.0,
        "power_samples_overlapping_or_after_gpu": 0,
        "draw_latency_us": None,
        "power_off_status": "not_applicable",
        "fault_events": len(agx_faults) + len(agx_unknown),
        "host_opencl_markers": parsed_serial["host_opencl_markers"],
    }

    gpu_verified = False
    if gpu_mode == "none":
        record(
            "gpu.no_unexpected_agx_faults",
            len(agx_faults) == 0 and parsed_serial["malformed_agx"] == 0,
            "host_gpu_match",
            f"agx_faults={len(agx_faults)} malformed_agx={parsed_serial['malformed_agx']}",
        )
    else:
        record(
            "gpu.no_host_opencl_markers",
            parsed_serial["host_opencl_markers"] == 0,
            "host_gpu_match",
            f"host_opencl_markers={parsed_serial['host_opencl_markers']}",
        )
        record(
            "gpu.no_malformed_or_fault_events",
            parsed_serial["malformed_agx"] == 0 and len(agx_faults) == 0 and len(agx_unknown) == 0,
            "host_gpu_match",
            f"malformed={parsed_serial['malformed_agx']} faults={len(agx_faults)} unknown={len(agx_unknown)}",
        )

        # Init verification: exact single-owner startup sequence.
        init_events = [e for e in agx_events if e.kind in AGX_INIT_ORDER]
        init_ok = False
        counter_hz = 0
        gpu_id = 0
        cores = 0
        if [e.kind for e in init_events] == list(AGX_INIT_ORDER):
            w_ev, cfg_ev, rtk_ev, adm_ev, _, oe_ev = init_events
            counter_hz = cfg_ev.b
            gpu_id = rtk_ev.a
            cores = rtk_ev.b
            init_ok = (
                (w_ev.a, w_ev.b, w_ev.c) == J516C_MMIO
                and cfg_ev.a == 0
                and counter_hz > 0
                and (counter_hz % 1_000_000) == 0
                and 1 <= (counter_hz // 1_000_000) <= 1000
                and gpu_id == J516C_GPU_ID
                and 1 <= cores <= J516C_MAX_CORES
                and adm_ev.a == 1
                and oe_ev.a == 0
            )
            gpu_summary["admitted"] = init_ok
            gpu_summary["gpu_id"] = f"0x{gpu_id:08x}"
            gpu_summary["cores"] = cores
            gpu_summary["counter_hz"] = counter_hz

        record(
            "gpu.j516c_init_admitted",
            init_ok,
            "host_gpu_match",
            f"init_ok={init_ok} gpu_id={gpu_summary['gpu_id']} cores={gpu_summary['cores']} hz={gpu_summary['counter_hz']}",
        )

        # Parse draws, desktop events, and power-off strictly after open-end.
        post_init = [e for e in agx_events if e.kind not in AGX_INIT_ORDER]
        power_offs = [e for e in post_init if e.kind == "power-off"]
        desktop_events: list[AgxEvent] = []
        draw_latencies_us: list[float] = []
        draw_offsets: list[tuple[int, int]] = []
        draw_lifecycle_ok = (
            all(e.offset > init_events[-1].offset for e in post_init) if init_ok else False
        )
        has_state: bool | None = None
        has_matched: bool | None = None
        draw_count = 0

        idx = 0
        while idx < len(post_init):
            ev = post_init[idx]
            if ev.kind == "power-off":
                idx += 1
                continue
            if ev.kind in AGX_DESKTOP_KINDS:
                desktop_events.append(ev)
                idx += 1
                continue
            if ev.kind != "submit":
                draw_lifecycle_ok = False
                idx += 1
                continue

            sub = ev
            idx += 1
            if idx >= len(post_init):
                draw_lifecycle_ok = False
                break

            st_ev: AgxEvent | None = None
            if post_init[idx].kind == "state":
                if has_state is False:
                    draw_lifecycle_ok = False
                has_state = True
                st_ev = post_init[idx]
                idx += 1
            else:
                if has_state is True:
                    draw_lifecycle_ok = False
                has_state = False

            if idx >= len(post_init) or post_init[idx].kind != "retired":
                draw_lifecycle_ok = False
                break
            ret = post_init[idx]
            idx += 1

            mat: AgxEvent | None = None
            if idx < len(post_init) and post_init[idx].kind == "matched":
                if has_matched is False:
                    draw_lifecycle_ok = False
                has_matched = True
                mat = post_init[idx]
                idx += 1
            else:
                if has_matched is True:
                    draw_lifecycle_ok = False
                has_matched = False

            draw_count += 1
            tag, w, h = sub.a, sub.b, sub.c
            if (
                tag != draw_count
                or draw_count > (AGX_COMPARE_LOG_CAP if mat is not None else AGX_DRAW_LOG_CAP)
                or not (1 <= w <= 1280 and 1 <= h <= 800)
                or (st_ev is not None and st_ev.a != tag)
                or ret.a != tag
                or ret.b <= 0
                or (counter_hz > 0 and (ret.c != counter_hz or ret.b >= 11 * counter_hz))
            ):
                draw_lifecycle_ok = False
            if mat is not None:
                if mat.a != tag or mat.b != w * h or not (0 <= mat.c <= w * h):
                    draw_lifecycle_ok = False
            if counter_hz > 0 and ret.b > 0:
                draw_latencies_us.append(ret.b * 1_000_000.0 / counter_hz)
            last_ev = mat if mat is not None else ret
            draw_offsets.append((sub.offset, last_ev.offset))

        # Validate desktop cadence if present.
        desktop_ok = True
        desktop_kinds = {e.kind for e in desktop_events}
        if len(desktop_kinds) > 1:
            desktop_ok = False
        prev_tag = 0
        for d_idx, d_ev in enumerate(desktop_events):
            expected_frame = d_idx + 1 if d_idx < 4 else (d_idx - 3) * 128
            if (
                d_ev.a != expected_frame
                or d_ev.b < d_ev.a
                or d_ev.b <= prev_tag
                or d_ev.c <= 0
                or (counter_hz > 0 and d_ev.c >= 11 * counter_hz)
            ):
                desktop_ok = False
            prev_tag = d_ev.b

        desktop_is_checked = desktop_kinds == {"desktop-checked"}
        desktop_is_unchecked = desktop_kinds == {"desktop"}
        if has_matched is True:
            observed_gpu_mode = "compare"
            if desktop_is_unchecked:
                desktop_ok = False
        elif has_matched is False:
            observed_gpu_mode = "gpu-only"
            if desktop_is_checked:
                desktop_ok = False
        elif desktop_is_checked:
            observed_gpu_mode = "compare"
        elif desktop_is_unchecked:
            observed_gpu_mode = "gpu-only"
        else:
            observed_gpu_mode = "unknown"

        gpu_mode_ok = (
            (gpu_mode == "agx" and observed_gpu_mode in ("compare", "gpu-only"))
            or (gpu_mode == "agx-compare" and observed_gpu_mode == "compare")
            or (gpu_mode == "agx-gpu-only" and observed_gpu_mode == "gpu-only")
        )

        record(
            "gpu.draw_lifecycle_and_mode",
            draw_lifecycle_ok and desktop_ok and gpu_mode_ok and draw_count >= min_gpu_draws,
            "host_gpu_match",
            (
                f"logged_draws={draw_count} (min {min_gpu_draws}) mode={observed_gpu_mode} "
                f"lifecycle_ok={draw_lifecycle_ok} desktop_ok={desktop_ok}"
            ),
        )

        # GPU power-off verification.
        last_gpu_work_off = max(
            [end for _, end in draw_offsets] + [e.offset for e in desktop_events],
            default=init_events[-1].offset if init_events else 0,
        )
        last_sample_off = samples[-1].offset if samples else 0
        power_off_ok = True
        if len(power_offs) > 1:
            power_off_ok = False
            power_off_status = "duplicate"
        elif len(power_offs) == 1:
            po = power_offs[0]
            if po.a != 0:
                power_off_ok = False
                power_off_status = "failed_rc"
            elif po.offset < last_gpu_work_off or po.offset < last_sample_off:
                power_off_ok = False
                power_off_status = "premature_midrun"
            else:
                power_off_status = "clean_rc_0"
        else:
            if guest_exits or require_gpu_power_off:
                power_off_ok = False
                power_off_status = "missing_after_exit" if guest_exits else "missing_required"
            elif manual_close_1:
                power_off_status = "not_captured_manual_release"
            else:
                power_off_ok = False
                power_off_status = "missing_unexplained"

        record(
            "gpu.power_off_clean",
            power_off_ok,
            "host_gpu_match",
            f"power_off_status={power_off_status}",
        )

        # Correlate GPU timeline with [CSM-POWER] samples.
        first_work_off = draw_offsets[0][0] if draw_offsets else (
            desktop_events[0].offset if desktop_events else 0
        )
        power_after_gpu_start = sum(1 for s in samples if s.offset >= first_work_off) if first_work_off else 0

        def time_at_or_before(byte_off: int) -> float:
            if not samples:
                return 0.0
            t_val = 0.0
            for i, s in enumerate(samples):
                if s.offset <= byte_off:
                    t_val = eff_times[i]
                else:
                    break
            return t_val

        def time_at_or_after(byte_off: int) -> float:
            if not samples:
                return 0.0
            for i, s in enumerate(samples):
                if s.offset >= byte_off:
                    return eff_times[i]
            return eff_times[-1]

        t_gpu_start = time_at_or_before(first_work_off) if first_work_off else effective_elapsed_s
        t_gpu_last_logged = time_at_or_after(last_gpu_work_off) if last_gpu_work_off else 0.0
        post_gpu_start_duration_s = max(0.0, effective_elapsed_s - t_gpu_start) if first_work_off else 0.0
        logged_gpu_work_span_s = max(0.0, t_gpu_last_logged - t_gpu_start) if first_work_off else 0.0

        log_limit = AGX_COMPARE_LOG_CAP if observed_gpu_mode == "compare" else AGX_DRAW_LOG_CAP
        draw_log_capped = draw_count == log_limit
        max_desktop_frame = desktop_events[-1].a if desktop_events else 0
        max_desktop_tag = desktop_events[-1].b if desktop_events else 0
        min_total_submissions = max(draw_count, max_desktop_tag)
        min_total_app_draws = max(draw_count, max(0, max_desktop_tag - max_desktop_frame))

        if draw_log_capped and max_desktop_tag > log_limit + max_desktop_frame:
            activity_evidence = f"draw_log_capped_{log_limit}_desktop_tag_advancing"
        elif draw_log_capped and desktop_events:
            activity_evidence = f"draw_log_capped_{log_limit}_desktop_active"
        elif draw_log_capped:
            activity_evidence = f"draw_log_capped_{log_limit}_no_faults_to_exit"
        elif draw_count > 0:
            activity_evidence = "all_draws_logged"
        else:
            activity_evidence = "none"

        record(
            "host_gpu.power_overlaps_gpu",
            power_after_gpu_start >= 1,
            "host_gpu_match",
            f"power_samples_at_or_after_first_draw={power_after_gpu_start}",
        )

        if mode == "endurance":
            gpu_span_ok = post_gpu_start_duration_s >= min_gpu_duration_s and (
                draw_log_capped or logged_gpu_work_span_s >= min_gpu_duration_s
            )
            record(
                "host_gpu.sustained_gpu_coverage",
                gpu_span_ok,
                "short_sample",
                (
                    f"post_gpu_start_s={post_gpu_start_duration_s:.1f}s "
                    f"logged_work_span_s={logged_gpu_work_span_s:.1f}s "
                    f"capped={draw_log_capped} (min {min_gpu_duration_s:.1f}s)"
                ),
            )

        gpu_summary.update(
            {
                "mode_observed": observed_gpu_mode,
                "logged_draws": draw_count,
                "draw_log_capped": draw_log_capped,
                "desktop_events": len(desktop_events),
                "desktop_frames_min": max_desktop_frame,
                "min_total_gpu_submissions": min_total_submissions,
                "min_total_app_draws": min_total_app_draws,
                "activity_evidence": activity_evidence,
                "logged_gpu_work_span_s": round_num(logged_gpu_work_span_s),
                "post_gpu_start_duration_s": round_num(post_gpu_start_duration_s),
                "power_samples_overlapping_or_after_gpu": power_after_gpu_start,
                "draw_latency_us": (
                    {
                        "min": round_num(min(draw_latencies_us), 1),
                        "median": round_num(percentile(draw_latencies_us, 0.50), 1),
                        "p95": round_num(percentile(draw_latencies_us, 0.95), 1),
                        "max": round_num(max(draw_latencies_us), 1),
                    }
                    if draw_latencies_us
                    else None
                ),
                "power_off_status": power_off_status,
            }
        )
        gpu_verified = all(
            c["status"] == "pass"
            for c in checks
            if c["id"].startswith("gpu.") or c["id"].startswith("host_gpu.")
        )

    # Guest health markers and per-boot summaries.
    guest_fault_ids = [name for name, marker in GUEST_FATAL_MARKERS if marker in serial_bytes]
    record(
        "guest.no_fatal_markers",
        len(guest_fault_ids) == 0,
        "host_gpu_match",
        f"guest_fault_markers={guest_fault_ids}",
    )

    boots_summary: list[dict] = []
    apm_all_boots_ok = True
    for boot_idx, (start_off, end_off) in enumerate(boot_bounds, 1):
        chunk = serial_bytes[start_off:end_off]
        b_samples = [s for s in samples if start_off <= s.offset < end_off]
        b_temps = [s.hot for s in b_samples if s.hot_valid]
        b_apm_pass = chunk.count(b"[G9APM] result=PASS")
        b_apm_adv = chunk.count(b"[G9APM] g9sm=advancing")
        b_apm_xcheck = len(re.findall(rb"\[G9APM\] xcheck=(?:match|near)\r?\n", chunk))
        b_smc_live = b"[G9SMC] state=live" in chunk
        if not (b_apm_pass >= 1 and b_apm_adv >= 1 and b_apm_xcheck >= 1):
            apm_all_boots_ok = False
        boots_summary.append(
            {
                "boot": boot_idx,
                "first_seq": b_samples[0].seq if b_samples else None,
                "last_seq": b_samples[-1].seq if b_samples else None,
                "samples": len(b_samples),
                "peak_c": round_num(max(b_temps) / 10.0) if b_temps else None,
                "smc_live": b_smc_live,
                "apm_pass": b_apm_pass,
            }
        )

    if require_apm:
        record(
            "guest.apm_verified_all_boots",
            apm_all_boots_ok,
            "host_gpu_match",
            f"apm_all_boots_ok={apm_all_boots_ok} boots={boot_count}",
        )

    detected_lab_clients = [
        name for name, marker in LAB_CLIENT_PREFIXES if marker in serial_bytes
    ]
    dcp_panel_active = b"[G9PANEL] active " in serial_bytes

    # Final verdict and anti-promotion classification.
    passed = len(failures) == 0
    failure_categories = sorted({f["category"] for f in failures})
    if passed:
        if mode == "endurance":
            classification = (
                "j516c_sustained_endurance_verified"
                if gpu_mode != "none"
                else "j516c_cpu_only_endurance_verified"
            )
            endurance_qualified = True
            promotable = True
        else:
            classification = "short_session_only"
            endurance_qualified = False
            promotable = False
    else:
        endurance_qualified = False
        promotable = False
        if mode == "endurance" and failure_categories == ["short_sample"]:
            classification = "short_sample_rejected"
        else:
            classification = "failed_verification"

    ac_drain_detected = (
        len(pct_vals) >= 2
        and ac_offline_samples == 0
        and ac_online_samples > 0
        and (pct_vals[0] - min(pct_vals)) >= 5
    )

    return {
        "schema_version": SCHEMA_VERSION,
        "tool": TOOL_NAME,
        "verdict": "PASS" if passed else "FAIL",
        "qualification": {
            "mode": mode,
            "classification": classification,
            "endurance_qualified": endurance_qualified,
            "promotable_to_endurance": promotable,
            "gpu_verified": gpu_verified if passed else False,
            "cold_spinup_exercised": cold_spinup_exercised,
        },
        "inputs": {
            "serial_sha256": serial_sha,
            "serial_bytes": len(serial_bytes),
            "console_sha256": console_sha,
            "console_bytes": len(console_bytes),
        },
        "policy": {
            "mode": mode,
            "gpu_mode": gpu_mode,
            "min_duration_s": round_num(min_duration_s, 1),
            "min_gpu_duration_s": round_num(min_gpu_duration_s, 1),
            "min_gpu_draws": min_gpu_draws,
            "max_peak_c": round_num(max_peak_c, 1),
            "max_hot_soak_s": round_num(max_hot_soak_s, 1),
            "max_pack_c": round_num(max_pack_c, 1),
            "expect_boots": expect_boots,
            "require_cold_start": require_cold_start,
            "require_release_verified": require_release_verified,
            "require_gpu_power_off": require_gpu_power_off,
            "require_apm": require_apm,
        },
        "duration": {
            "basis": duration_basis,
            "first_seq": first_seq,
            "last_seq": last_seq,
            "logged_samples": len(samples),
            "total_polls_implied": (last_seq // 2) if last_seq else 0,
            "seq_min_elapsed_s": round_num(seq_min_elapsed_s),
            "serial_timestamp_elapsed_s": round_num(serial_ts_elapsed_s),
            "effective_elapsed_s": round_num(effective_elapsed_s),
            "console_hv_timestamps_s": [round(t, 6) for t in console_ts_list],
            "sequence_gaps_lt180": seq_gaps_lt180,
            "skipped_30_heartbeats": skipped_30_heartbeats,
            "polling_stalls": polling_stalls,
        },
        "thermal": {
            "valid_temp_samples": len(valid_temps),
            "invalid_temp_samples": invalid_temp_samples,
            "max_invalid_streak": max_invalid_streak,
            "min_c": round_num(min_c, 1),
            "peak_c": round_num(peak_c, 1),
            "last_c": round_num(last_c, 1),
            "weighted_mean_c": round_num(weighted_mean_c, 2),
            "time_ge_85c_s": round_num(time_ge_85c_s, 1),
            "time_ge_90c_s": round_num(time_ge_90c_s, 1),
            "time_ge_92c_s": round_num(time_ge_92c_s, 1),
            "zero_rpm_ge_90c_s": round_num(zero_rpm_ge_90c_s, 1),
            "pack_min_c": round_num(pack_min_c, 1),
            "pack_max_c": round_num(pack_max_c, 1),
            "tail_window_s": round_num(tail_window_s, 1),
            "tail_mean_c": round_num(tail_mean_c, 2),
            "tail_max_c": round_num(tail_max_c, 1),
            "tail_delta_c": round_num(tail_delta_c, 2),
            "tail_slope_c_per_min": round_num(tail_slope_c_per_min, 2),
            "tail_equilibrium_ok": not tail_runaway,
        },
        "power_guard": {
            "max_guard_ms": round_num(max(guard_tiers_seen) / 10000.0, 1) if guard_tiers_seen else None,
            "guard_tiers_seen_ms": sorted(round(g / 10000.0, 1) for g in guard_tiers_seen),
            "time_by_guard_ms_s": {
                k: round(v, 1) for k, v in sorted(time_by_guard_ms.items(), key=lambda kv: float(kv[0]))
            },
            "under_throttle_violations": under_throttle_violations,
            "hysteresis_violations": hysteresis_violations,
            "invalid_failsafe_violations": invalid_failsafe_violations,
            "exact_v1_mismatches": exact_v1_mismatches,
        },
        "fans": {
            "min_rpm": [min(rpm0_vals), min(rpm1_vals)] if rpm0_vals and rpm1_vals else None,
            "max_rpm": [max(rpm0_vals), max(rpm1_vals)] if rpm0_vals and rpm1_vals else None,
            "observed_max_limit_rpm": (
                [max(max0_vals), max(max1_vals)] if max0_vals and max1_vals else None
            ),
            "stationary_samples": stationary_samples,
            "policy_samples": policy_counts,
            "boost_episodes": boost_episodes,
            "cooldown_candidates": cooldown_candidates,
            "midrun_hot_takeovers": midrun_hot_takeovers,
            "boost_reacquired_after_takeover": boost_reacquired_after_takeover,
            "asymmetric_fan_fault_samples": asymmetric_fan_samples,
            "stuck_unknown_policy_streak": max_unknown_policy_streak,
            "boost_tach_violations": boost_tach_violations,
        },
        "cold_start": {
            "state": cold_start_state,
            "smc_wake_polls": len(wake_seqs),
            "canceled_wakes": len(canceled_wakes),
            "cold_spinup_exercised": cold_spinup_exercised,
            "slow_while_hot_samples": cold_slow_while_hot_samples,
            "first_ge_1000_rpm_seq": first_ge_1000_seq,
            "first_boost_or_acquire_seq": first_boost_or_acquire_seq,
            "console_spinup_deferred": len(c_spinup),
            "premature_boost_violations": premature_boost_violations,
        },
        "release": {
            "outcome": release_outcome,
            "host_close_ack_1": len(close_ack_1),
            "host_close_ack_0": len(close_ack_0),
            "manual_pipe_close_ack_1": len(manual_close_1),
            "guest_exit_reasons": [reason for _, reason in guest_exits],
            "samples_after_close": samples_after_close,
            "console_release_verified": len(c_rel_ok),
            "console_release_unconfirmed": len(c_rel_bad),
            "console_boost_disarmed": len(c_disarm),
            "console_controller_takeovers": len(c_takeover),
            "unexpected_console_faults": parsed_console["unexpected_faults"],
        },
        "power_battery": {
            "pct_start": pct_vals[0] if pct_vals else None,
            "pct_min": min(pct_vals) if pct_vals else None,
            "pct_end": pct_vals[-1] if pct_vals else None,
            "ac_online_samples": ac_online_samples,
            "ac_offline_samples": ac_offline_samples,
            "charging_samples": charging_samples,
            "ac_drain_detected": ac_drain_detected,
        },
        "gpu": gpu_summary,
        "guest": {
            "boot_count": boot_count,
            "restarts": len(restarts),
            "boots": boots_summary,
            "dcp_panel_active": dcp_panel_active,
            "detected_lab_clients": detected_lab_clients,
            "guest_fault_markers": guest_fault_ids,
        },
        "checks": checks,
        "failures": failures,
    }


def write_artifact_atomic(path: Path, payload: bytes) -> None:
    if path.is_symlink():
        raise OSError("refusing symlink artifact output path")
    if path.exists():
        st = os.lstat(path)
        if not stat.S_ISREG(st.st_mode):
            raise OSError("artifact output path must be a regular file")
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp_path: Path | None = None
    try:
        with tempfile.NamedTemporaryFile(
            mode="wb",
            dir=path.parent,
            prefix=f".{path.name}.endurance.",
            suffix=".tmp",
            delete=False,
        ) as tmp:
            tmp_path = Path(tmp.name)
            tmp.write(payload)
            tmp.flush()
            os.fsync(tmp.fileno())
        os.replace(tmp_path, path)
        tmp_path = None
    finally:
        if tmp_path is not None:
            try:
                tmp_path.unlink()
            except OSError:
                pass


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Offline fail-closed P0 thermal, power, release, and GPU endurance verifier "
            "for physical J516c Glass9x serial and Aura console captures."
        )
    )
    parser.add_argument("serial", type=Path, help="recorded COM1 serial log (guest-serial.bin)")
    parser.add_argument("console", type=Path, help="recorded Aura EL2 console log (console.log)")
    parser.add_argument(
        "--mode",
        choices=("endurance", "session"),
        default="endurance",
        help="verification mode: strict >= 600 s endurance (default) or short non-promotable session",
    )
    parser.add_argument(
        "--min-duration-s",
        type=float,
        default=None,
        help="minimum elapsed seconds (>= 600 in endurance mode, >= 10 in session mode)",
    )
    parser.add_argument(
        "--min-gpu-duration-s",
        type=float,
        default=None,
        help="minimum GPU-active coverage seconds in endurance mode (default max(300, 0.5*min-duration-s))",
    )
    parser.add_argument(
        "--min-gpu-draws",
        type=int,
        default=1,
        help="minimum logged AGX draw retirements when GPU verification is enabled (default 1)",
    )
    parser.add_argument(
        "--gpu",
        choices=("agx", "agx-compare", "agx-gpu-only", "none"),
        default="agx",
        help="GPU evidence policy (default: agx, accepting consistent compare or gpu-only J516c runs)",
    )
    parser.add_argument(
        "--max-peak-c",
        type=float,
        default=94.5,
        help="maximum allowed peak SoC temperature in Celsius (default 94.5)",
    )
    parser.add_argument(
        "--max-hot-soak-s",
        type=float,
        default=120.0,
        help="maximum allowed weighted seconds at >= 90.0 C (default 120.0)",
    )
    parser.add_argument(
        "--max-pack-c",
        type=float,
        default=50.0,
        help="maximum allowed battery pack temperature in Celsius (default 50.0)",
    )
    parser.add_argument(
        "--expect-boots",
        type=int,
        default=None,
        help="require an exact number of boots across guest-only restarts (e.g. 2)",
    )
    parser.add_argument(
        "--require-cold-start",
        action="store_true",
        help="fail closed unless cold fan spin-up deferral to verified boost was exercised",
    )
    parser.add_argument(
        "--require-release-verified",
        action="store_true",
        help="fail closed unless Aura explicitly logged HV: CSM fan release verified",
    )
    parser.add_argument(
        "--require-gpu-power-off",
        action="store_true",
        help="fail closed unless [G9AGX] power-off 0 was logged at exit",
    )
    parser.add_argument(
        "--require-apm",
        action="store_true",
        help="require passing [G9APM] advancing + xcheck + result=PASS on every boot",
    )
    parser.add_argument(
        "--artifact",
        type=Path,
        default=None,
        help="write deterministic sanitized JSON artifact atomically to this path",
    )
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)

    if args.mode == "endurance":
        min_duration_s = ENDURANCE_MIN_FLOOR_S if args.min_duration_s is None else args.min_duration_s
        if min_duration_s < ENDURANCE_MIN_FLOOR_S:
            parser.error(
                f"--min-duration-s must be >= {ENDURANCE_MIN_FLOOR_S:.0f} in endurance mode "
                "(use --mode session for short non-promotable runs)"
            )
        if args.gpu == "none":
            min_gpu_duration_s = 0.0
        else:
            min_gpu_duration_s = (
                max(ENDURANCE_GPU_MIN_FLOOR_S, 0.5 * min_duration_s)
                if args.min_gpu_duration_s is None
                else args.min_gpu_duration_s
            )
            if min_gpu_duration_s < ENDURANCE_GPU_MIN_FLOOR_S:
                parser.error(
                    f"--min-gpu-duration-s must be >= {ENDURANCE_GPU_MIN_FLOOR_S:.0f} in endurance mode"
                )
            if min_gpu_duration_s > min_duration_s:
                parser.error("--min-gpu-duration-s cannot exceed --min-duration-s")
    else:
        min_duration_s = 30.0 if args.min_duration_s is None else args.min_duration_s
        if min_duration_s < SESSION_MIN_FLOOR_S:
            parser.error(f"--min-duration-s must be >= {SESSION_MIN_FLOOR_S:.0f} in session mode")
        min_gpu_duration_s = 0.0 if args.min_gpu_duration_s is None else args.min_gpu_duration_s
        if min_gpu_duration_s < 0.0:
            parser.error("--min-gpu-duration-s must be >= 0")

    if args.min_gpu_draws < 1:
        parser.error("--min-gpu-draws must be >= 1")
    if args.expect_boots is not None and not (1 <= args.expect_boots <= 7):
        parser.error("--expect-boots must be between 1 and 7")
    if not (50.0 <= args.max_peak_c <= 105.0):
        parser.error("--max-peak-c must be between 50.0 and 105.0")
    if args.max_hot_soak_s < 0.0:
        parser.error("--max-hot-soak-s must be >= 0")
    if not (30.0 <= args.max_pack_c <= 80.0):
        parser.error("--max-pack-c must be between 30.0 and 80.0")

    for label, path in (("serial", args.serial), ("console", args.console)):
        if not path.is_file():
            parser.error(f"{label} input is not a readable regular file")

    try:
        serial_bytes = args.serial.read_bytes()
        console_bytes = args.console.read_bytes()
    except OSError as exc:
        parser.error(f"failed to read input log: {exc.__class__.__name__}")

    report = verify_capture(
        serial_bytes,
        console_bytes,
        mode=args.mode,
        gpu_mode=args.gpu,
        min_duration_s=min_duration_s,
        min_gpu_duration_s=min_gpu_duration_s,
        min_gpu_draws=args.min_gpu_draws,
        max_peak_c=args.max_peak_c,
        max_hot_soak_s=args.max_hot_soak_s,
        max_pack_c=args.max_pack_c,
        expect_boots=args.expect_boots,
        require_cold_start=args.require_cold_start,
        require_release_verified=args.require_release_verified,
        require_gpu_power_off=args.require_gpu_power_off,
        require_apm=args.require_apm,
    )

    rendered = json.dumps(report, indent=2, sort_keys=True) + "\n"
    if args.artifact is not None:
        try:
            write_artifact_atomic(args.artifact, rendered.encode("utf-8"))
        except OSError as exc:
            parser.error(f"failed to write artifact: {exc}")

    sys.stdout.write(rendered)
    return 0 if report["verdict"] == "PASS" else 1


if __name__ == "__main__":
    raise SystemExit(main())
