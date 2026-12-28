"""Time the first windowed presentations of one offline Glass9x game launch."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import statistics
import time


SWAP = re.compile(rb"\[G9SWAP\] ([0-9A-F]{8}) ([0-9A-F]{8})\r?")
LAUNCH = re.compile(rb"^\[TD\] launch game=(glquake|q2test|utentry) ", re.MULTILINE)


def event(line):
    match = SWAP.fullmatch(line)
    if not match:
        raise ValueError("damaged or interleaved presentation marker")
    return tuple(int(field, 16) for field in match.groups())


def record(serial, output, seconds):
    # Starting on an existing log would turn historical deliveries into a burst.
    if serial.exists() or output.exists():
        raise ValueError("use new paths and start before the guest")
    start = time.monotonic()
    pending, rows, offset = b"", [], 0
    while time.monotonic() - start < seconds:
        if serial.is_file():
            with serial.open("rb") as stream:
                stream.seek(offset)
                data = stream.read()
                offset = stream.tell()
            now = round(time.monotonic() - start, 3)
            *lines, pending = (pending + data).split(b"\n")
            if len(pending) > 65536:
                raise ValueError("unterminated serial line")
            for line in lines:
                if b"[G9SWAP]" in line:
                    count, tick = event(line)
                    rows.append(dict(swap=count, guest_msec=tick, host_sec=now))
                    if len(rows) == 16:
                        with output.open("x") as f:
                            json.dump(rows, f, indent=2)
                            f.write("\n")
                        return
        time.sleep(0.05)
    raise ValueError("fewer than 16 presentations before the deadline")


def verify(serial, observations):
    log = serial.read_bytes()
    launches = list(LAUNCH.finditer(log))
    if len(launches) != 1 or log.count(b"[TD] start ") != 1:
        raise ValueError("expected a single game launch")
    if b"[G9SWAP]" in log[:launches[0].end()] or b"[TD] status=fail" in log:
        raise ValueError("mixed session or failed title")
    swaps = [event(line) for line in log.split(b"\n") if b"[G9SWAP]" in line]
    sequence = list(range(1, 17)) + list(range(32, 4097, 16))
    if len(swaps) < 16 or [v[0] for v in swaps] != sequence[:len(swaps)]:
        raise ValueError("missing, repeated or unordered presentation markers")
    evidence = observations.read_bytes()
    rows = json.loads(evidence)
    if not 16 <= len(rows) <= len(swaps):
        raise ValueError("missing or excess observation records")
    times = []
    for row, pair in zip(rows, swaps):
        if (row["swap"], row["guest_msec"]) != pair:
            raise ValueError("observation does not match serial")
        t = row["host_sec"]
        if not math.isfinite(t) or t < 0 or (times and t <= times[-1]):
            raise ValueError("invalid or coalesced host timestamps")
        times.append(t)
    # Skip the two initialization swaps. Only contiguous, per-swap records.
    intervals = [round(times[i] - times[i-1], 3) for i in range(3, 16)]
    return dict(game=launches[0][1].decode(), last_logged_swap=swaps[-1][0],
                stream=b"[G9STREAM] enabled" in log, window=[3, 16],
                host_intervals_sec=intervals, median_sec=statistics.median(intervals),
                serial_sha256=hashlib.sha256(log).hexdigest(),
                observations_sha256=hashlib.sha256(evidence).hexdigest())


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("serial", type=Path)
    p.add_argument("observations", type=Path)
    p.add_argument("--record", type=int, metavar="SECONDS",
                   help="start before boot, stop after 16 presentations or the deadline")
    args = p.parse_args()
    try:
        if args.record is not None:
            if not 1 <= args.record <= 3600:
                p.error("use a deadline of 1 to 3600 seconds")
            record(args.serial, args.observations, args.record)
        else:
            print(json.dumps(verify(args.serial, args.observations), indent=2))
    except (ValueError, OSError, KeyError, TypeError, OverflowError) as error:
        p.error(str(error))
