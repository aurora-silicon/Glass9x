"""Launch a pinned J516c boot with a single RAM-only profile transfer."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import resource
import runpy
import subprocess
import sys

from aura.hv import xfer

PROFILE = "g9join.buf"
RADIO = "j516wifi.bin"
SIZE = 80


def supply(helper, target):
    """Use an anonymous pipe. Refuse partial results and never format the data."""
    with subprocess.Popen([helper, "boot-pipe"], stdin=subprocess.DEVNULL,
                          stdout=subprocess.PIPE, stderr=subprocess.DEVNULL) as proc:
        try:
            if proc.wait(timeout=7) or proc.stdout.readinto(target) != SIZE or proc.stdout.read(1):
                return False
            return target[:4] == b"G9W1" and target[-8:] == b"G9W1-END" and 1 <= target[4] <= 32
        finally:
            if proc.poll() is None:
                proc.kill()


def pinned_transfer(serve, helper):
    """Only one pre-OS read immediately after the verified radio transfer."""
    class BootTransfer(xfer.XferHostDevice):
        state = "radio"
        window = None

        def _dispatch(self, transport, cmd, tag, off, length, win_phys, win_size,
                      name_phys, foff=0):
            window = (win_phys, win_size)
            if self.state == "read":
                self.state = "closed"
                stream = self.streams.get(5)
                if (cmd == xfer.CMD_PREAD and tag == 5 and stream is not None and
                        stream.name == PROFILE and stream.size == SIZE and
                        window == self.window and not off and not foff and
                        length == SIZE and win_size >= SIZE and
                        isinstance(transport, xfer.ProxyTransport) and
                        not getattr(transport.iface, "debug", True)):
                    payload = bytearray(SIZE)
                    try:
                        if supply(helper, payload):
                            transport.writemem(win_phys, payload)
                            stream.bytes_served = SIZE
                            stream.record["served"] = SIZE
                            self.bytes_out += SIZE
                            return xfer.ST_OK, SIZE, None, PROFILE, SIZE
                    except Exception:
                        # Keep all data and transport exception details out of logs.
                        pass
                    finally:
                        payload[:] = bytes(SIZE)
            result = super()._dispatch(transport, cmd, tag, off, length, win_phys,
                                       win_size, name_phys, foff)
            status, count, _, name, _ = result
            if self.state == "open":
                self.state = "closed"
                if (cmd == xfer.CMD_OPEN_BLK and tag == 5 and status == xfer.ST_OK and
                        name == PROFILE and count == SIZE and window == self.window):
                    self.state = "read"
            elif self.state == "radio" and cmd == xfer.CMD_CLOSE and tag == 4:
                self.state = "closed"
                if (status == xfer.ST_OK and name == RADIO and self.serve_dir == serve and
                        count == (serve / RADIO).stat().st_size and
                        all(record["direction"] == "blk-read" for record in self.records)):
                    self.window = window
                    self.state = "open"
            return result
    return BootTransfer


def main():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("helper", type=Path)
    ap.add_argument("sha256")
    ap.add_argument("launcher", type=Path)
    ap.add_argument("--profile", required=True, type=Path)
    ap.add_argument("--device", required=True)
    ap.add_argument("--guest-serial-device", required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("action", choices=["boot"])
    args = ap.parse_args()
    cfg = json.loads(args.profile.read_text())
    serve = Path(cfg["xfer"]["serve_dir"])
    marker = serve / PROFILE
    fd = Path(cfg["mu"]["path"])
    identity = args.profile.parent / "identity-after.log"
    if (cfg["target"] != {"model": "Mac15,9", "chip_id": "0x6031"} or
            cfg["name"] not in ("j516c-win95-volatile", "j516c-win98-volatile",
                                "j516c-winme-volatile") or
            "Live target: Mac15,9 0x6031 0x46" not in identity.read_text().splitlines() or
            cfg["xfer"].get("inbox") or
            args.device != os.environ["AURADEVICE"] or
            args.guest_serial_device != args.device[:-1] + "3" or
            cfg["mu"]["sha256"] != args.sha256 or
            sha256(fd.read_bytes()).hexdigest() != args.sha256 or
            marker.is_symlink() or marker.read_bytes() != bytes(SIZE) or
            args.helper.is_symlink() or not args.helper.is_absolute() or
            args.helper.stat().st_uid != os.getuid() or args.helper.stat().st_mode & 0o077):
        raise SystemExit("J516c auto-join preflight refused")
    xfer.XferHostDevice = pinned_transfer(serve, args.helper)
    sys.argv = [str(args.launcher), *sys.argv[4:]]
    runpy.run_path(str(args.launcher), run_name="__main__")


if __name__ == "__main__":
    main()
