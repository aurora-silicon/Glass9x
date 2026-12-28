"""Validate the physical J516c SMC session across a 98 SE or Me warm reboot."""

import argparse
import hashlib
import json
from pathlib import Path
import re

SAMPLE = re.compile(
    rb"\[CSM-POWER\] seq=(\d+) mask=3FF pct=(\d+) ac=[01] chg=[01] fan=[012] "
    rb"hot=(\d+) pack=\d+ rpm=\d+,\d+"
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serial", type=Path)
    args = parser.parse_args()
    data = args.serial.read_bytes()
    boots = data.split(b"[TEMP] Guest-only restart ")
    if len(boots) != 2 or not boots[1].startswith(b"1, retaining RAM disk"):
        parser.error("expected a single guest-only restart retaining the RAM disk")
    counts = []
    explicit = b"[DISKTEST] probing battery" in data
    for index, boot in enumerate(boots, 1):

        def require(marker):
            if marker not in boot:
                parser.error(f"boot {index} missing {marker.decode()}")

        require(b"[G9SMC] state=live")
        power = boot
        if explicit:
            # A passing startup sample must not mask a later failed probe.
            if boot.count(b"[DISKTEST] probing battery") != 1:
                parser.error(f"boot {index} needs exactly one verifier probe")
            _, power = boot.split(b"[DISKTEST] probing battery")
            power, passed, _ = power.partition(b"[DISKTEST] battery yes")
            if not passed or b"[DISKTEST] battery no" in boot:
                parser.error(f"boot {index} lacks a fresh successful APM report")
        if b"[G9APM] g9sm=advancing" not in power:
            parser.error(f"boot {index} lacks advancing SMC data")
        if not re.search(rb"\[G9APM\] xcheck=(?:match|near)\r?\n", power):
            parser.error(f"boot {index} missing a comparable Windows and firmware battery reading")
        if b"[G9APM] result=PASS" not in power:
            parser.error(f"boot {index} failed APM verification")
        require(b"[DISKTEST] battery yes")
        require(f"[DISKTEST] persist boot{index} pass".encode())
        require(b"[DISKTEST] storage yes")
        require(b"[DISKTEST] DMA=0 yes")
        require(b"[DISKTEST] done")
        samples = [(int(seq), int(pct), int(hot)) for seq, pct, hot in SAMPLE.findall(boot)]
        if (
            len(samples) < 2
            or len({seq for seq, _, _ in samples}) < 2
            or any(pct > 100 or not 150 <= hot <= 1450 for _, pct, hot in samples)
        ):
            parser.error(f"boot {index} lacks advancing full telemetry samples")
        counts.append(len(samples))
    print(
        json.dumps(
            {
                "serial_sha256": hashlib.sha256(data).hexdigest(),
                "full_samples_by_boot": counts,
                "power_comparison": "pass",
                "dedicated_probe": explicit,
                "retained_disk": "pass",
            },
            indent=2,
        )
    )


if __name__ == "__main__":
    main()
