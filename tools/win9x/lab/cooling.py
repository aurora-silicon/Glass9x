"""Summarize J516c CSM telemetry without sharing the serial or Aura console."""

import argparse
import hashlib
import json
from pathlib import Path
import re

SAMPLE = re.compile(
    rb"\[CSM-POWER\] seq=(\d+) mask=([\da-fA-F]+) pct=\d+ ac=\d chg=\d "
    rb"fan=(\d+) hot=(\d+) pack=\d+ rpm=(\d+),(\d+) max=(\d+),(\d+) guard=(\d+)"
)


def summarize(serial, console):
    temperatures, tachometers, delays = [], [[], []], []
    policy = {"automatic": 0, "boost": 0, "unknown": 0}
    stopped = 0
    for sample in SAMPLE.finditer(serial):
        _, mask, fan, hot, left, right, max_left, max_right, delay = (
            int(field, 16 if i == 1 else 10) for i, field in enumerate(sample.groups())
        )
        # In particular, 3F7 has valid temperatures and both tachometers.
        # Only the cooling policy is unconfirmed during a mode transition.
        if mask & 0x10 and 150 <= hot <= 1450:
            temperatures.append(hot)
        for i, rpm in enumerate((left, right)):
            if mask & (0x40 << i):
                tachometers[i].append(rpm)
        if mask & 0xC0 == 0xC0 and not (left or right):
            stopped += 1
        if mask & 8 and fan == 2:
            if (
                mask & 0x3C0 != 0x3C0
                or not max_left
                or not max_right
                or left * 10 < 8 * max_left
                or right * 10 < 8 * max_right
            ):
                raise ValueError("boost claim without two verified tachometers")
            policy["boost"] += 1
        elif mask & 8 and fan == 1:
            policy["automatic"] += 1
        else:
            policy["unknown"] += 1
        delays.append(delay)
    if not temperatures or not all(tachometers):
        raise ValueError("missing temperature or tachometer data")
    return dict(
        serial_sha256=hashlib.sha256(serial).hexdigest(),
        console_sha256=hashlib.sha256(console).hexdigest(),
        samples=len(delays),
        temperature_samples=len(temperatures),
        peak_c=max(temperatures) / 10,
        last_c=temperatures[-1] / 10,
        max_fan_rpm=[max(values) for values in tachometers],
        stationary_samples=stopped,
        fan_policy_samples=policy,
        max_guard_ms=max(delays) / 10000,
        spinup_deferred=console.count(b"HV: CSM fans spinning, deferring acquisition"),
        boost_disarmed=console.count(b"HV: CSM fan boost disarmed"),
        controller_takeovers=console.count(b"HV: CSM fan boost ended by SMC"),
        release_verified=console.count(b"HV: CSM fan release verified"),
        release_unconfirmed=console.count(b"HV: CSM fan release unconfirmed"),
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serial", type=Path)
    parser.add_argument("console", type=Path)
    args = parser.parse_args()
    try:
        result = summarize(args.serial.read_bytes(), args.console.read_bytes())
    except ValueError as error:
        parser.error(str(error))
    print(json.dumps(result, indent=2))
    if result["release_unconfirmed"] or result["boost_disarmed"]:
        raise SystemExit("fan fault in Aura console")


if __name__ == "__main__":
    main()
