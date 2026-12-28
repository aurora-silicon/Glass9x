# SPDX-License-Identifier: MIT
"""Resolve a Glass9x board by name, public ADT, or a live chip/board pair."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import re

TARGETS = Path(__file__).resolve().parents[2] / "targets"
CATALOG = TARGETS / "adt.json"


def load_catalog(data=None):
    if data is None:
        data = json.loads(CATALOG.read_bytes())
    rows = data["targets"]
    if not rows or not re.fullmatch("[0-9a-f]{40}", data["revision"]):
        raise ValueError("invalid ADT index")
    ids, hashes, names = set(), {}, set(rows)
    for name, row in rows.items():
        if not re.fullmatch("[jkt][0-9]+[a-z]*", name) or not re.fullmatch("t[0-9a-f]{4}", row["soc"]):
            raise ValueError("invalid ADT identity")
        for alias in row.get("aliases", ()):
            if alias in names or not re.fullmatch("[a-z0-9-]+", alias):
                raise ValueError(f"{name}: invalid or ambiguous Glass alias")
            names.add(alias)
        pair = row["soc"], row["board_id"]
        if row["live"]:
            if pair in ids or pair[1] is None:
                raise ValueError(f"{name}: ambiguous live identity")
            ids.add(pair)
        elif pair[1] is not None or not row["extracted"]:
            raise ValueError(f"{name}: invalid restore-only identity")
        for kind in ("live", "extracted"):
            for digest in row[kind].values():
                if (hashes.setdefault(digest, (name, kind)) != (name, kind) or
                        not re.fullmatch("[0-9a-f]{64}", digest)):
                    raise ValueError(f"{name}: invalid or ambiguous ADT digest")
    for path in sorted(TARGETS.glob("*/target.json")):
        profile = json.loads(path.read_bytes())
        name = path.parent.name
        row = rows.get(name)
        if (profile["target"] != name or not row or not row["live"] or
                row.get("glass_family", row["soc"]) != row["soc"] or
                any(profile[k] != row[k] for k in ("soc", "board_id", "model")) or
                not set(profile["required_nodes"]).issubset(row["live_nodes"])):
            raise ValueError(f"{name}: profile disagrees with live ADT evidence")
    return data


def selection(parser):
    parser.add_argument("--target", default=os.environ.get("GLASS9X_TARGET"),
                        help="board name, also settable with GLASS9X_TARGET")
    parser.add_argument("--adt", type=Path, help="an exact public text ADT from the pinned collection")


def resolve(args, *, legacy=False):
    data = load_catalog()
    rows = data["targets"]
    name = args.target.lower() if args.target is not None else None
    if name is not None and name not in rows:
        name = next((key for key, row in rows.items() if name in row.get("aliases", ())), name)
    if args.adt is not None:
        digest = sha256(args.adt.read_bytes()).hexdigest()
        match = next(((key, kind) for key, row in rows.items()
                      for kind in ("live", "extracted") if digest in row[kind].values()), None)
        if not match or name is not None and match[0] != name:
            raise ValueError("unknown ADT or target mismatch")
        name = match[0]
    if getattr(args, "chip_id", None) is not None or getattr(args, "board_id", None) is not None:
        if args.chip_id is None or args.board_id is None:
            raise ValueError("supply both live chip and board IDs")
        found = next((key for key, row in rows.items() if row["live"] and
                      (int(row["soc"][1:], 16), row["board_id"]) == (args.chip_id, args.board_id)), None)
        if found is None or name is not None and name != found:
            raise ValueError("unknown or conflicting live chip/board pair")
        name = found
    if name is None and legacy:
        name = "j516c"  # Preserve the original, explicitly J516c-only commands.
    if name not in rows:
        raise ValueError("choose a known target or a pinned ADT")
    row = rows[name]
    result = dict(target=name, soc=row["soc"], model=row["model"], board_id=row["board_id"],
                  revision=data["revision"], glass_revision=data["glass_revision"],
                  form_factor=row.get("form_factor"), glass_family=row.get("glass_family"))
    if args.adt is not None:
        result.update(adt_kind=match[1], adt_sha256=digest)
    return result


def require_backend(device, component):
    """Fail before staging or touching firmware for an inventory-only target."""
    name = device["target"]
    path = TARGETS / name / "target.json"
    profile = json.loads(path.read_bytes()) if path.is_file() else {}
    if device.get("adt_kind") == "extracted":
        raise ValueError("restore-image ADTs are for inventory only")
    # Backend bindings are deliberate. Copying a target manifest must never
    # select the current OEM strings or a sibling board's physical resources.
    bindings = {
        "desktop": {"j516c": "j516c"},
        "graphics": {"j516c": "g15c"},
        "panel": {"j516c": "dcp-j516c"},
        "radio": {"j516c": "bcm4388-j516c"},
    }
    if name not in bindings[component] or profile.get(component) != bindings[component][name]:
        raise ValueError(f"{name}: no qualified {component} backend, use --inventory")


def backend_args(parser, component):
    selection(parser)
    args = parser.parse_args()
    try:
        args.device = resolve(args, legacy=True)
        require_backend(args.device, component)
    except ValueError as exc:
        parser.error(str(exc))
    return args


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    selection(parser)
    parser.add_argument("--chip-id", type=lambda n: int(n, 0))
    parser.add_argument("--board-id", type=lambda n: int(n, 0))
    parser.add_argument("--require", choices=("desktop", "graphics", "panel", "radio"),
                        help="require an admitted backend for this device")
    parser.add_argument("--list", action="store_true", help="show the complete ADT index as JSON")
    args = parser.parse_args()
    try:
        if args.list:
            if args.require:
                parser.error("--list cannot admit a backend")
            result = load_catalog()
        else:
            result = resolve(args)
            if args.require:
                require_backend(result, args.require)
            row = load_catalog()["targets"][result["target"]]
            result.update(row)
        print(json.dumps(result, indent=2, sort_keys=True))
    except (OSError, ValueError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
