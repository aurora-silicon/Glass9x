"""Write a small J516c receipt from a local boot. Never copy log lines."""
from argparse import ArgumentParser
from hashlib import sha256
import json
from pathlib import Path
import re
import os


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def receipt(run, manifest):
    boot = run / "boot"
    launch = json.loads((boot / "launch.json").read_text())
    cfg = json.loads((boot / "profile.json").read_text())
    require(cfg.get("name") == "j516c-win95-volatile",
            "this OSR2 receipt requires the Windows 95 boot profile")
    mf = json.loads(manifest.read_text())
    serial = (boot / "guest-serial.log").read_text(errors="replace")
    device = launch["identity"]
    require(device["model"] == "Mac15,9" and device["chip_id"] == 0x6031,
            "unexpected boot target")
    fw = sha256(Path(cfg["mu"]["path"]).read_bytes()).hexdigest()
    require(fw == mf["firmware"]["sha256"] == cfg["mu"]["sha256"] == launch["combined_sha256"],
            "firmware mismatch")
    storage = [v for k, v in mf["defines"].items() if "_ANS_" in k or k.endswith("_ANS")]
    require(len(storage) == 5 and all(v == "FALSE" for v in storage), "check storage settings")
    require(not cfg["xfer"].get("inbox"), "guest uploads must be disabled")
    commands = [json.loads(line) for line in (boot / "xfer-commands.jsonl").read_text().splitlines()]
    require(all(c["status"] == 0 and c["cmd"] != "PUT" for c in commands), "check transfer log")
    reads = [c["result"] for c in commands if c["cmd"] == "PREAD" and c["stream"] == "g9join.buf"]
    require(reads == [80], "expected one profile transfer")
    markers = [
        "[G9WIFI] associated 00000000", "[G9BOOT] link=1 before guest",
        "Starting x86/x86_64 guest: Mode=1 vCPUs=1 RAM=768MiB",
        "[G9BOOT] DHCPACK for onboard adapter", "[G9NAME] complete",
        "[G9WIFI] scan complete. Results present=1",
    ]
    pos = 0
    for marker in markers:
        loc = serial.find(marker, pos)
        require(loc >= 0, "missing or out of order " + marker)
        pos = loc + len(marker)
    require("Guest exited" not in serial and "Triple fault" not in serial, "guest exited")
    require("[G9WIFI] disconnected" not in serial[pos:], "link dropped after startup")
    names = serial.count("[G9NAME] ") - 1
    require(names == 8, "unexpected registry readback count")
    samples = re.findall(r"\[G9QUE\] fifo=(\d+).*?status=(\d+) scan=(\d+)", serial[pos:])
    require(len(samples) > 2 and int(samples[-1][1]) > int(samples[0][1]),
            "picker has not continued polling yet")
    return dict(target="J516c", system="Windows 95 OSR2", guest_mib=768, firmware=fw,
                mu_source=mf["source"]["commit"], internal_storage=False,
                profile_reads=1, guest_uploads=0, preboot_link=True, dhcp_ack=True,
                device_name_readbacks=names, scan_results=True,
                status_requests=int(samples[-1][1]), last_queue_bytes=int(samples[-1][0]),
                guest_seconds=int(re.findall(r"\[CSM-LIVE (\d+)s\]", serial)[-1]))


if __name__ == "__main__":
    os.umask(0o077)
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("session", type=Path)
    parser.add_argument("firmware_manifest", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    result = receipt(args.session, args.firmware_manifest)
    with args.output.open("x") as out:
        json.dump(result, out, indent=2)
        out.write("\n")
    print(sha256(args.output.read_bytes()).hexdigest(), args.output)
