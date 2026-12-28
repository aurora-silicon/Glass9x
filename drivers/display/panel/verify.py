"""Reduce a single disposable boot to a shareable J516c panel receipt."""

import argparse
import hashlib
import json
from pathlib import Path
import re


def require(ok, what):
    if not ok:
        raise ValueError(what)


def one(data, regex):
    values = re.findall(regex + rb"\r?\n", data)
    require(len(values) == 1, "missing or ambiguous " + regex.decode())
    return values[0]


def desktop(data, probe):
    require(b"[G9HD] failed" not in data and b"Triple fault" not in data, "guest failure")
    for marker in (
        b"[LCD] ready",
        b"[G9HD] explorer",
        b"[G9HD] done",
        b"[G9HD] width=3456 height=2234 bpp=32 dpi=192 ydpi=192",
    ):
        one(data, re.escape(marker))
    sizes = tuple(
        map(int, one(data, rb"\[G9HD\] menu=(\d+) caption=(\d+) icon=(\d+) spacing=(\d+)"))
    )
    require(all(x >= floor for x, floor in zip(sizes, (22, 36, 22, 150))), "unscaled shell")
    if probe:
        one(data, rb"\[G9HD\] corners=1 cursor=1")
    return {
        "resolution": [3456, 2234],
        "bpp": 32,
        "dpi": [192, 192],
        "explorer": True,
        "menu_caption_icon_spacing_px": sizes,
        "edge_and_pointer_probe": probe,
    }


def panel(data, exercise=True):
    p = rb"\[G9PANEL\] "
    for error in (b"fault", b"service-error", b"swap-failed", b"duplicate", b"flush-fail"):
        require(b"[G9PANEL] " + error not in data, "panel failed " + error.decode())
    for marker in (
        b"profile 3456 2234 [0-9]+",
        b"session 0 [0-9]+ 0",
        b"mode 3456 2234 120",
        b"bgra 0 1 1",
        b"active 1 120 0",
        b"desktop 1 120 0",
    ):
        one(data, p + marker)
    us, longest = map(int, one(data, p + rb"cadence-us 120 (\d+) (\d+)"))
    require(960000 <= us <= 1040000 and 8000 <= longest <= 12500, "irregular cadence")
    initial = int(one(data, p + rb"restore-level (\d+) [0-9]+ 0"))
    result = {
        "intervals": 120,
        "elapsed_us": us,
        "longest_us": longest,
        "bgra": True,
        "post_boot_swap": True,
        "handoff_nits": initial,
    }
    if not exercise:
        require(b"[G9PANEL] keys " not in data, "unexpected keyboard replay")
        return result
    one(data, p + b"keys 12 2 5")
    pairs = re.findall(p + rb"brightness (\d+) (\d+) (\d+)\r?\n", data)
    require(len(pairs) >= 2, "missing brightness check")
    levels = []
    for target, nits, mnits in pairs[:2]:
        require(
            int(target) == int(nits) or int(target) * 1000 == int(mnits), "panel feedback mismatch"
        )
        levels.append(int(target))
    require(abs(initial - levels[0]) == 25 and initial == levels[1], "brightness restoration")
    result["nits"] = [initial, *levels]
    result["replayed_keys"] = {"function": 12, "brightness": 2, "navigation": 5}
    return result


def receipt(path, physical, probe, exercise=True):
    data = path.read_bytes()
    result = {"serial_sha256": hashlib.sha256(data).hexdigest(), "desktop": desktop(data, probe)}
    if physical:
        result["dcp"] = panel(data, exercise)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serial", type=Path)
    parser.add_argument("--physical", action="store_true", help="require DCP telemetry")
    parser.add_argument(
        "--probe", action="store_true", help="require pointer and corner pixel checks"
    )
    parser.add_argument(
        "--exercise", action="store_true", help="require firmware brightness and key checks"
    )
    args = parser.parse_args()
    if args.exercise and not args.physical:
        parser.error("--exercise needs --physical")
    print(
        json.dumps(
            receipt(args.serial, args.physical, args.probe, args.exercise), indent=2, sort_keys=True
        )
    )
