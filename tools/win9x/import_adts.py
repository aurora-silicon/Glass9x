# SPDX-License-Identifier: MIT
"""Regenerate or verify the hardware index from Aurora's public adt-collection."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import re
import subprocess
import tarfile

from devices import CATALOG, load_catalog

# Only these direct /arm-io child names and the identity fields below can
# leave the collection. Keep addresses, peripheral data and raw trees out.
NODES = {"aic", "dcp", "dart-dcp", "dart-disp0", "gfx-asc", "mtp", "sgx", "smc",
         "usb-drd0", "usb-drd1", "usb-drd2", "usb-drd3"}


def subtree(text, name):
    start = "\n    " + name + " {\n"
    if text.count(start) != 1:
        raise ValueError(f"missing or duplicate /{name}")
    return text.split(start, 1)[1].split("\n    }", 1)[0]


def field(text, indent, name):
    values = re.findall("^" + " " * indent + name + " = (.+)$", text, re.M)
    if len(values) != 1:
        raise ValueError(f"missing or duplicate {name}")
    return values[0]


def ingest(boards, path, data):
    match = re.fullmatch(r"(live|extracted)/(\d+(?:\.\d+)+)/(t[0-9a-f]{4})-([jkt]\d+[a-z]*)\.txt", path)
    if not match:
        raise ValueError(f"unexpected tree path {path}")
    kind, release, soc, name = match.groups()
    text = data.decode("utf-8")
    if not text.startswith("device-tree {\n"):
        raise ValueError(f"{path}: expected a public text tree")
    target = field(text, 4, "target-type")
    model = field(text, 4, "model")
    redacted = r"zeroes\(0x[0-9a-f]+\)"
    if target.lower() != name and not re.fullmatch(redacted, target):
        raise ValueError(f"{path}: conflicting target")
    if re.fullmatch(redacted, model):
        model = None
    elif not re.fullmatch(r"(?:Mac(?:Book(?:Pro|Air)?|mini|Pro)?|iMac(?:Pro)?)\d+,\d+", model):
        raise ValueError(f"{path}: unrecognized model format")
    row = boards.setdefault(name, dict(soc=soc, model=model, board_id=None, live={}, extracted={}))
    if (row["soc"], row["model"]) != (soc, model) or release in row[kind]:
        raise ValueError(f"{path}: inconsistent or repeated identity")
    row[kind][release] = sha256(data).hexdigest()
    # Extracted restore images carry placeholder /chosen values. In a live
    # tree a zero board ID can be real, provided the chip ID also matches.
    if kind == "live":
        chosen = subtree(text, "chosen")
        chip = int(field(chosen, 8, "chip-id"))
        board = int(field(chosen, 8, "board-id"))
        if (chip != int(soc[1:], 16) or not 0 <= board <= 0xffffffff
                or row["board_id"] not in (None, board) or target.lower() != name or not model):
            raise ValueError(f"{path}: conflicting live identity")
        row["board_id"] = board
        nodes = set(re.findall(r"^        ([a-z0-9-]+) \{$", subtree(text, "arm-io"), re.M)) & NODES
        row["live_nodes"] = sorted(nodes.intersection(row.get("live_nodes", nodes)))


def generate(repo, revision):
    if not re.fullmatch("[0-9a-f]{40}", revision):
        raise ValueError("expected a full commit ID")
    boards = {}
    cmd = ["git", "-C", repo, "archive", "--format=tar", revision, "live", "extracted"]
    with subprocess.Popen(cmd, stdout=subprocess.PIPE) as proc:
        with tarfile.open(fileobj=proc.stdout, mode="r|") as archive:
            for entry in archive:
                if entry.isdir():
                    continue
                if not entry.isfile() or entry.size > 16 << 20:
                    raise ValueError(f"unexpected archive entry {entry.name}")
                ingest(boards, entry.name, archive.extractfile(entry).read())
        if proc.wait():
            raise ValueError("cannot read the pinned adt-collection revision")
    return dict(revision=revision, targets=boards)


def add_glass_profiles(result, glass, revision):
    """Import routing hints only. NT driver lists and support status do not transfer."""
    if not re.fullmatch("[0-9a-f]{40}", revision):
        raise ValueError("expected a full Glass commit ID")
    raw = subprocess.check_output(["git", "-C", glass, "show", revision + ":tools/profiles/skus.json"])
    profiles = json.loads(raw)
    if profiles["schema_version"] != 1:
        raise ValueError("unsupported Glass profile schema")
    result["glass_revision"] = revision
    rows = result["targets"]
    for sku in profiles["skus"]:
        name = sku["sku"]
        if name not in rows:
            raise ValueError(f"{name}: missing public ADT, review the Glass update")
        row = rows[name]
        if "glass_family" in row:
            raise ValueError(f"{name}: repeated Glass profile")
        row.update(glass_family=sku["family"], form_factor=sku["form_factor"])
        # Retain both sources when they disagree, without creating an alias
        # that suggests an unverified association between silicon families.
        if row["soc"] == sku["family"]:
            row["aliases"] = sorted(sku.get("aliases", []))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("collection", type=Path)
    parser.add_argument("glass", type=Path)
    parser.add_argument("--glass-revision", metavar="FULL_SHA", help="use with --update")
    parser.add_argument("--update", metavar="FULL_SHA", help="replace the checked-in index")
    args = parser.parse_args()
    if bool(args.update) != bool(args.glass_revision):
        parser.error("pin both --update and --glass-revision together")
    pins = {} if args.update else json.loads(CATALOG.read_bytes())
    rev = args.update or pins["revision"]
    result = generate(args.collection, rev)
    add_glass_profiles(result, args.glass, args.glass_revision or pins["glass_revision"])
    load_catalog(result)
    encoded = (json.dumps(result, indent=2, sort_keys=True) + "\n").encode("ascii")
    if args.update:
        CATALOG.write_bytes(encoded)
    elif CATALOG.read_bytes() != encoded:
        parser.error("ADT catalog differs from the pinned collection")
    rows = result["targets"]
    print(json.dumps(dict(revision=rev, targets=len(rows), sha256=sha256(encoded).hexdigest(),
                          **{k: sum(len(t[k]) for t in rows.values()) for k in ("live", "extracted")})))


if __name__ == "__main__":
    main()
