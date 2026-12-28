"""Check the Glass9x graphics sequence without exporting serial data."""

import argparse
import hashlib
import json
from pathlib import Path
import re

# Reject a missing start, partial run, repeated step, error or mixed boot.
# Diagnostics may share COM1. Export only known static markers.
PROBES = {
    "G9GFX": (
        "start",
        "coverage pass",
        "GDI pass",
        "native surface 1280x800x32",
        "pass",
    ),
    "G9GL": (
        "start",
        "ctx ok",
        "err ok",
        "draw ok",
        "readback ok",
        "glread ok",
        "present ok",
        "cleanup ok",
        "pass",
    ),
    "G9D3D": (
        "start",
        "com pass",
        "validation pass",
        "draw pass",
        "pixels pass",
        "present pass",
        "lifecycle pass",
        "PASS",
        "done",
    ),
}
EXPECTED = [
    f"[{name}] {step}".encode("ascii")
    for name, steps in PROBES.items()
    for step in steps
]
MARKER = re.compile(rb"\[(?:G9GFX|G9GL|G9D3D)\][^\r\n]*")


EVENT = re.compile(
    rb"\[G9AGX\] ([a-z0-9-]+) ([a-fA-F0-9]+) ([a-fA-F0-9]+) ([a-fA-F0-9]+)\r?$",
    re.MULTILINE,
)


CLIENTS = {
    "GLTEST": (b"[GLTEST] start", b"[GLTEST] pass"),
    "DDTEST": (b"[G9DD] start", b"[G9DD] done"),
    "DXTEST": (b"[DXTEST] readback pass", b"[DXTEST] readback pass"),
}


GAME_CLIENTS = {
    "GLGAME": (b"[GLGAME] start", b"[GLGAME] PASS"),
    "DXGAME": (b"[DXGAME] start", b"[DXGAME] PASS"),
}


# Optional post-QUALITY probes. Every draw must belong to exactly one
# application and the complete trace must fit the firmware logging budget.
EXTENDED = {
    "DXCOMPAT": (b"[DXGAME] compat start", b"[DXGAME] compat PASS"),
    "DDFSTEST": (b"[G9DDFS] start", b"[G9DDFS] done"),
}
EXTENDED_TARGETS = {
    "DXCOMPAT": [(96, 64)] * 56,
    "DDFSTEST": [(320, 240)] * 11 + [(640, 480)] * 6 + [(320, 240)] * 4,
}


def extended_suite(data):
    return any(token in data for token in
               (b"[G9LAB] DXCOMPAT ", b"[G9LAB] DDFSTEST ", b"[DXGAME] compat", b"[G9DDFS]"))


# Match each application's render targets in submission order. DXGAME
# recreates its device on a square surface after the main sequence.
GAME_TARGETS = {
    "GLGAME": [(320, 240)] * 32,
    "DXGAME": [(96, 64)] * 64 + [(64, 64)] * 2,
}


def game_targets(name, data):
    targets = GAME_TARGETS[name]
    if name == "DXGAME" and b"[DXGAME] handoff pass" in data:
        # One 1x1 write to the windowed primary before switching to fullscreen.
        extra = 3 if b"[DXGAME] material pass" in data else 1
        if b"[DXGAME] point pass" in data:
            extra += 1
        if b"[DXGAME] spot pass" in data:
            extra += 2
        return [(96, 64)] * extra + targets
    return targets


def gl_compat(data):
    return b"[G9LAB] GLCOMPAT " in data


def verify_gl_compat(data, rounds):
    # GLGAME /compat uses the same executable and logger as the base client.
    # Validate each complete second invocation before excluding it from the
    # ordinary client's unique-marker checks. Keep original AGX offsets intact.
    expected = [
        b"start", b"window ok", b"pf ok", b"ctx ok", b"vendor glass9x",
        b"compat_overloads ok", b"compat_tex_fog ok", b"compat_clip_mat_mask ok",
        b"compat_pixels ok", b"compat_dlist_eval_sf ok", b"cleanup ok",
        b"compat summary pass=80 fail=0", b"PASS",
    ]
    blocks = re.compile(rb"\[G9LAB\] GLCOMPAT start\r?\n(.*?)\[G9LAB\] GLCOMPAT pass\r?\n", re.S)
    matches = list(blocks.finditer(data))
    if len(matches) != rounds or data.count(b"[G9LAB] GLCOMPAT ") != 2 * rounds:
        raise ValueError("incomplete OpenGL compatibility run")
    for m in matches:
        if (b"[G9LAB]" in m[1] or re.findall(rb"\[GLGAME\] ([^\r\n]+)", m[1]) != expected):
            raise ValueError("failed OpenGL compatibility results")
    return blocks.sub(b"[G9LAB] GLCOMPAT verified\\n", data)


def verify_clients(data, rounds, games=False, lightmaps=False, legacy=False):
    """Check the public API clients independently of optional shell markers."""
    has_gl_compat = gl_compat(data)
    if has_gl_compat:
        data = verify_gl_compat(data, rounds)
    ordered = [
        b"[G9PIPE] start",
        b"[G9PIPE] texture pass",
        b"[G9PIPE] depth pass",
        b"[G9PIPE] blend pass",
        b"[G9PIPE] blit pass",
        b"[G9PIPE] pass",
        b"[GLTEST] start",
        b"[GLTEST] vendor glass9x",
        b"[GLTEST] tex ok",
        b"[GLTEST] depth ok",
        b"[GLTEST] blend ok",
        b"[GLTEST] swap ok",
        b"[GLTEST] bench 20 tris ",
        b"[GLTEST] pass",
        b"[G9DD] start",
        b"[G9DD] fill pass",
        b"[G9DD] blit pass",
        b"[G9DD] bltfast pass",
        b"[G9DD] lockwrite pass",
        b"[G9DD] d3d7 pass",
        b"[G9DD] PASS",
        b"[G9DD] done",
        b"[DXTEST] readback pass",
    ]
    if games:
        before = ordered.index(b"[GLTEST] tex ok")
        ordered[before:before] = [
            b"[GLTEST] client stack ok",
            b"[GLTEST] light ok",
            b"[GLTEST] fog ok",
            b"[GLTEST] cutout ok",
            b"[GLTEST] raster ok",
        ]
        ordered.insert(-1, b"[DXTEST] cutout pass")
        if lightmaps:
            ordered.insert(ordered.index(b"[GLTEST] tex ok"), b"[GLTEST] lightmap ok")
            ordered.insert(-1, b"[DXTEST] lightmap pass")
        ordered.extend(
            [
                b"[GLGAME] start",
                b"[GLGAME] vendor glass9x",
                b"[GLGAME] defaults ok",
                b"[GLGAME] scene ok",
                b"[GLGAME] arrays_ext ok",
                b"[GLGAME] rasterpos ok",
                b"[GLGAME] stipple ok",
                b"[GLGAME] attrib ok",
                b"[GLGAME] errors ok",
                b"[GLGAME] cleanup ok",
                b"[GLGAME] summary pass=270 fail=0",
                b"[GLGAME] PASS",
                b"[DXGAME] start",
                b"[DXGAME] bootstrap pass",
                b"[DXGAME] enum_dev pass",
                b"[DXGAME] xyzrhw pass",
                b"[DXGAME] xform_state pass",
                b"[DXGAME] wvp_persp pass",
                b"[DXGAME] viewport pass",
                b"[DXGAME] clipping pass",
                b"[DXGAME] indexed_prim pass",
                b"[DXGAME] game_loop pass",
                b"[DXGAME] error_paths pass",
                b"[DXGAME] lifecycle pass",
                b"[DXGAME] summary pass=11 fail=0",
                b"[DXGAME] PASS",
            ]
        )
        if legacy or b"[DXGAME] legacy " in data or b"[DXGAME] handoff " in data:
            ordered.insert(
                ordered.index(b"[DXGAME] bootstrap pass"), b"[DXGAME] legacy pass"
            )
        if legacy or b"[DXGAME] handoff " in data:
            ordered.insert(
                ordered.index(b"[DXGAME] legacy pass"), b"[DXGAME] handoff pass"
            )
        if legacy or b"[DXGAME] d16 " in data:
            ordered.insert(
                ordered.index(b"[DXGAME] enum_dev pass"), b"[DXGAME] d16 pass"
            )
        if b"[DXGAME] material " in data:
            ordered.insert(
                ordered.index(b"[DXGAME] xyzrhw pass"), b"[DXGAME] material pass"
            )
        if b"[DXGAME] point " in data:
            if b"[DXGAME] material pass" not in ordered:
                raise ValueError("point light without material check")
            ordered.insert(
                ordered.index(b"[DXGAME] material pass"), b"[DXGAME] point pass"
            )
        if b"[DXGAME] spot " in data:
            if b"[DXGAME] point pass" not in ordered:
                raise ValueError("spotlight without point light check")
            ordered.insert(
                ordered.index(b"[DXGAME] material pass"), b"[DXGAME] spot pass"
            )
        if re.search(rb"\[(?:GLGAME|DXGAME)\] (?:FAIL|[^\r\n]* fail )", data):
            raise ValueError("game client reported a failure")
    if b"[QUALITY]" in data:
        ordered.extend([b"[QUALITY] start", b"[QUALITY] pass"])
    if has_gl_compat:
        ordered.append(b"[G9LAB] GLCOMPAT verified")
    if extended_suite(data):
        # Do not accept a single-level fallback as proof of a mip chain.
        dx = [b"start", b"fog pass", b"stage pass", b"texgen pass", b"blend_zbias pass",
              b"clip_sphere pass", b"stateblock pass", b"mipmap pass",
              b"summary pass=7 fail=0", b"PASS"]
        fs = [b"start", b"coop_modes pass", b"flip_gdi pass", b"focus_recovery pass",
              b"d3d7_recovery pass", b"PASS", b"done"]
        dx_marks = [b"[DXGAME] compat" + (b" " if v in (b"start", b"PASS") else b"_") + v for v in dx]
        fs_marks = [b"[G9DDFS] " + v for v in fs]
        if (re.findall(rb"\[DXGAME\] compat[^\r\n]+", data) != dx_marks * rounds or
                re.findall(rb"\[G9DDFS\] [^\r\n]+", data) != fs_marks * rounds):
            raise ValueError("incomplete or failed compatibility and fullscreen tests")
        ordered.extend(dx_marks + fs_marks)
    if any(data.count(marker) != rounds for marker in ordered):
        raise ValueError("missing or repeated graphics client evidence")
    offset = 0
    for marker in ordered * rounds:
        where = data.find(marker, offset)
        if where < 0:
            raise ValueError("graphics clients out of order")
        offset = where + len(marker)
    for name in (*CLIENTS, *GAME_CLIENTS, "QUALITY", *EXTENDED):
        prefix = f"[G9LAB] {name} ".encode()
        if (
            prefix in data
            and re.findall(re.escape(prefix) + rb"([^\r\n]+)", data)
            != [b"start", b"pass"] * rounds
        ):
            raise ValueError(f"{name} did not exit successfully")


def verify_extended(data, records, rounds, compare, check):
    """Reconcile each application with its own ordered hardware events."""
    desktop = [r for r in records if r[1] in ("desktop", "desktop-checked")]
    events = [r for r in records if r not in desktop]
    check(len(desktop) >= 1, "no planar desktop completion")
    for i, (_, kind, frame, tag, ticks) in enumerate(desktop):
        check(
            kind == ("desktop-checked" if compare else "desktop")
            and ticks > 0
            and tag >= frame
            and frame == (i + 1 if i < 4 else (i - 3) * 128),
            "bad desktop trace",
        )
    start = [
        "windows",
        "boot-config",
        "rtkit-running",
        "admitted",
        "open-begin",
        "open-end",
    ]
    check([e[1] for e in events[:6]] == start, "incomplete GPU startup")
    check(events[0][2:] == (0x408000000, 0x40A400000, 0x6C000), "wrong MMIO")
    hz = events[1][3]
    check(
        events[1][2] == 0
        and hz > 0
        and events[2][2:4] == (0x07041100, 40)
        and events[3][2] == 1
        and events[5][2] == 0,
        "GPU initialization failed",
    )
    clients = ["G9GFX", "G9GL", "G9D3D", "G9PIPE"]
    client_marks = CLIENTS | GAME_CLIENTS
    for name, marker in client_marks.items():
        if marker[0] in data or b"[G9LAB] " + name.encode() + b" start" in data:
            clients.append(name)
    if b"[QUALITY]" in data:
        client_marks["QUALITY"] = (b"[QUALITY] start", b"[QUALITY] pass")
        clients.append("QUALITY")
    if gl_compat(data):
        client_marks["GLCOMPAT"] = (b"[G9LAB] GLCOMPAT start", b"[G9LAB] GLCOMPAT pass")
        clients.append("GLCOMPAT")
    if extended_suite(data):
        client_marks.update(EXTENDED)
        clients.extend(EXTENDED)
    windows = []
    offset = 0
    for run in range(rounds):
        for name in clients:
            if name in client_marks:
                first, last = client_marks[name]
                # DXTEST emits a single final readback marker. For a manual
                # run use the end of the preceding DirectDraw test as its
                # lower bound. A harness must also verify each exit code.
                if b"[G9LAB] " + name.encode() + b" start" in data:
                    first = f"[G9LAB] {name} start".encode()
                    last = f"[G9LAB] {name} pass".encode()
                begin = offset if first == last else data.find(first, offset)
            else:
                prefix = f"[{name}] ".encode()
                begin = data.find(prefix + b"start", offset)
                last = prefix + (b"PASS" if name == "G9D3D" else b"pass")
            end = data.find(last, begin)
            check(offset <= begin < end, f"{name} missing or failed in round {run+1}")
            windows.append((begin, end, name, run + 1))
            offset = end + len(last)
    fills = re.findall(rb"\[G9PIPE\] fills=24 size=320x240 ms=(\d+)\r?\n", data)
    check(len(fills) == rounds, "missing guest fill benchmark")
    for step in (b"texture pass", b"depth pass", b"blend pass", b"blit pass", b"pass"):
        check(data.count(b"[G9PIPE] " + step) == rounds, "missing feature proof")
    result = []
    stride = 4 if compare else 3
    for pos in range(6, len(events), stride):
        block = events[pos : pos + stride]
        check(
            [e[1] for e in block]
            == ["submit", "state", "retired"] + (["matched"] if compare else []),
            "bad draw lifecycle or GPU fault",
        )
        sub, state, done = block[:3]
        tag, w, h = sub[2:]
        check(
            tag == len(result) + 1
            and all(e[2] == tag for e in block)
            and 0 < w <= 1280
            and 0 < h <= 800
            and done[3] > 0
            and done[4] == hz,
            "bad retirement",
        )
        owners = [
            (name, run)
            for begin, end, name, run in windows
            if begin < sub[0] < block[-1][0] < end
        ]
        check(len(owners) == 1, "hardware draw outside a verified application")
        name, run = owners[0]
        count = block[-1][4] if compare else None
        if compare:
            check(
                block[-1][3] == w * h and 0 <= count <= w * h, "missing full readback"
            )
        result.append(
            dict(
                application=name,
                round=run,
                tag=tag,
                width=w,
                height=h,
                state=state[3],
                texels=state[4],
                changed=count,
                elapsed_ticks=done[3],
            )
        )
    # Cumulative CPU-to-GPU bytes avoided. Old firmware has no counters.
    # Check cadence, ordering and physical upper bounds against the draws.
    uploads = []
    pattern = rb"^\[G9UPLOAD\] (\d+) (\d+) (\d+)\r?$"
    samples = list(re.finditer(pattern, data, re.M))
    if b"[G9UPLOAD]" in data:
        check(len(samples) == data.count(b"[G9UPLOAD]") == len(result) // 64,
              "upload counter count mismatch")
        prev_target = prev_texture = 0
        for index, sample in enumerate(samples, 1):
            tag, target, texture = map(int, sample.groups())
            check(tag == 64 * index, "out-of-order upload counter")
            pos = 6 + tag * stride
            check(events[pos - 1][0] < sample.start() < (events[pos][0] if pos < len(events) else len(data)),
                  "misplaced upload counter")
            group = result[tag-64:tag]
            max_target = sum(d["width"] * d["height"] * (8 if d["state"] & 6 else 4)
                             for d in group)
            max_texture = sum(d["texels"] * 4 for d in group if d["state"] & 1)
            check(0 <= target - prev_target <= max_target and
                  0 <= texture - prev_texture <= max_texture and not ((target | texture) & 3),
                  "impossible upload savings")
            uploads.append(dict(draws=tag, target_bytes_saved=target, texture_bytes_saved=texture))
            prev_target, prev_texture = target, texture
    for _, _, name, run in windows:
        draws = [d for d in result if (d["application"], d["round"]) == (name, run)]
        states = [d["state"] for d in draws]
        check(bool(draws), f"{name} produced no GPU work")
        if name in ("G9GFX", "G9GL", "G9D3D"):
            expected = {
                "G9GFX": [(64, 64)] * 2 + [(1280, 800)],
                "G9GL": [(320, 240)],
                "G9D3D": [(320, 240)] * 6,
            }
            check(
                [(d["width"], d["height"]) for d in draws] == expected[name],
                "legacy draw count",
            )
            check(not compare or all(d["changed"] for d in draws), "empty legacy draw")
        elif name == "G9PIPE":
            check(
                states == [39, 6, 6, 22, 10, 199, 256, 512] + [256] * 24,
                "feature state mismatch",
            )
            check(
                [d["texels"] for d in draws[:8]] == [4, 0, 0, 0, 0, 4, 0, 4],
                "texture length",
            )
            if compare:
                check(
                    [d["changed"] for d in draws[1:3]] == [0, 0]
                    and all(d["changed"] == 76800 for d in draws[8:]),
                    "Z rejection or fill failure",
                )
        elif name == "GLTEST":
            if b"[GLTEST] lightmap ok" in data:
                # Four quads after the raster proof. Each emits two triangles.
                check(
                    states[13:21]
                    == [0x700000E] * 2
                    + [0x700001E] * 2
                    + [0x500000E] * 2
                    + [0xA00001E] * 2,
                    "wrong GL reverse depth or lightmap mode",
                )
                if compare:
                    check(
                        [bool(d["changed"]) for d in draws[13:21]]
                        == [False, False, True, True, False, False, True, True],
                        "incorrect reverse depth, additive light or lightmap write",
                    )
                states = states[:13] + states[21:]
            check(
                len(states) == (51 if b"[GLTEST] cutout ok" in data else 38)
                and any(f & 1 for f in states)
                and any(f & 2 for f in states)
                and any(f & 8 for f in states),
                "OpenGL did not exercise texture, Z and blending",
            )
            if b"[GLTEST] cutout ok" in data:
                check(states[6:10] == [0x804806] * 4, "wrong GL alpha or depth state")
                check(states[10:13] == [256, 256, 512], "missing bitmap or pixel copy")
                if compare:
                    check(
                        [d["changed"] for d in draws[6:8]] == [0, 0]
                        and all(d["changed"] for d in draws[8:10]),
                        "wrong GL alpha rejection",
                    )
        elif name == "DDTEST":
            check(
                len(states) == 13 and 256 in states and 512 in states,
                "DirectDraw missing fill or copy",
            )
        elif name == "DXTEST":
            if b"[DXTEST] lightmap pass" in data:
                check(
                    states[-3:] == [0x700000E, 0x700001E, 0xA00001E],
                    "wrong D3D7 reverse depth or lightmap mode",
                )
                if compare:
                    check(
                        [bool(d["changed"]) for d in draws[-3:]] == [False, True, True],
                        "incorrect D3D7 reverse depth or lightmap write",
                    )
                draws, states = draws[:-3], states[:-3]
            if b"[DXTEST] cutout pass" in data:
                check(
                    len(draws) == 4 and states[0] == 0x804806 and states[1] & 0x800,
                    "missing D3D7 alpha comparison",
                )
                check(
                    not compare
                    or (draws[0]["changed"] == 0 and draws[1]["changed"] > 0),
                    "wrong Direct3D alpha rejection",
                )
                draws, states = draws[1:], states[1:]
            check(
                len(draws) == 3
                and states[0] & 1
                and all(f & 2 for f in states)
                and states[-1] & 8
                and draws[0]["texels"] == 4,
                "Direct3D missed texture, depth or blend",
            )
            check(
                not compare or draws[1]["changed"] == 0,
                "occluded Direct3D draw changed color",
            )
        elif name == "QUALITY":
            effects = [0x1,0x1,0x2,0,0x1,0x2,0,0x4,0]
            texels = [4]*9
            if b"[QUALITY] mip replace pass" in data:
                effects[4:4] = [0,1]
                texels[4:4] = [1,1]
            if b"[QUALITY] atlas edge pass" in data:
                effects.insert(6, 0)
                texels.insert(6, 512 * 256)
            if b"[QUALITY] late D16 and multiply pass" in data:
                effects.append(1)
                texels.append(4)
                passes = 1
                if b"[QUALITY] lightmap hint pass" in data:
                    effects.append(1)
                    texels.append(4)
                    passes += 1
                check(all((f & 0x0c000008) == 0x0c000008 for f in states[-passes:]),
                      "missing multiply dispatch")
            check([state >> 28 for state in states] == effects, "filter, W or fog dispatch")
            check([d["texels"] for d in draws] == texels, "wrong mip or texture size")
            check(all(d["width"] == d["height"] == 64 for d in draws),
                  "quality sampler dimensions")
        elif name == "GLCOMPAT":
            check(len(draws) == 1923 and all(d["width"] == 320 and d["height"] == 240 for d in draws),
                  "incomplete GL compatibility trace")
            check(not compare or any(d["changed"] for d in draws), "GL compatibility drew no pixels")
        elif name in GAME_CLIENTS or name in EXTENDED:
            expected = EXTENDED_TARGETS[name] if name in EXTENDED else game_targets(name, data)
            check(
                [(d["width"], d["height"]) for d in draws] == expected,
                f"{name} unexpected render targets or draw count",
            )
            check(
                not compare or any(d["changed"] for d in draws),
                f"{name} drew no visible pixels",
            )
    if "GLTEST" in clients:
        check(
            data.count(b"[GLTEST] vendor glass9x") == rounds
            and data.count(b"[GLTEST] bench 20 tris ") == rounds,
            "wrong GL implementation or benchmark",
        )
    if "DXTEST" in clients:
        check(
            data.count(b"[DXTEST] readback pass") == rounds,
            "missing Direct3D Lock readback",
        )
    return dict(
        renderer="J516c G15C compute",
        cores=events[2][3],
        counter_hz=hz,
        reference_comparison=compare,
        desktop_frames_at_least=desktop[-1][2],
        upload_savings=uploads,
        fill_24_guest_ms=list(map(int, fills)),
        draws=result,
        pixel_comparisons=sum(d["width"] * d["height"] for d in result)
        if compare
        else 0,
        depth_comparisons=sum(
            d["width"] * d["height"] for d in result if d["state"] & 6
        )
        if compare
        else 0,
    )


def verify_agx(data, rounds, compare):
    def check(ok, reason):
        if not ok:
            raise ValueError(reason)

    windows = {}
    for m in MARKER.finditer(data):
        if m[0].endswith(b"] start"):
            owner = m[0].split(b"]")[0][1:].decode()
            bounds = [m.start(), None]
            windows.setdefault(owner, []).append(bounds)
        bounds[1] = m.start()
    records = [
        (m.start(), m[1].decode(), *(int(x, 16) for x in m.groups()[1:]))
        for m in EVENT.finditer(data)
    ]
    check(len(records) == data.count(b"[G9AGX]"), "malformed GPU record")
    if b"[G9PIPE]" in data or any(r[1] == "state" for r in records):
        # An explicit CSM exit can append one terminal power record.
        # Keep all other events in the stream for strict sequence checks.
        closed = bool(records and records[-1][1] == "power-off")
        if closed:
            check(records.pop()[2] == 0, "GPU power-off failed")
        result = verify_extended(data, records, rounds, compare, check)
        if closed:
            result["gpu_power_off"] = True
        return result
    names = [r[1] for r in records]
    per_draw = ["submit", "retired", "matched"] if compare else ["submit", "retired"]
    check(
        names
        == [
            "windows",
            "boot-config",
            "rtkit-running",
            "admitted",
            "open-begin",
            "open-end",
        ]
        + per_draw * (10 * rounds),
        "incomplete hardware trace, unexpected failure or CPU path",
    )
    check(records[0][2:] == (0x408000000, 0x40A400000, 0x6C000), "MMIO window mismatch")
    check(records[1][2] == 0 and records[1][3] > 0, "boot config failed")
    check(records[2][2] == 0x07041100 and 0 < records[2][3] <= 40, "wrong GPU")
    check(records[3][2] == 1 and records[5][2] == 0, "GPU session unavailable")
    sizes = [(64, 64)] * 2 + [(1280, 800)] + [(320, 240)] * 7
    owners = ["G9GFX"] * 3 + ["G9GL"] + ["G9D3D"] * 6
    sizes *= rounds
    owners *= rounds
    result = []
    for i, (w, h) in enumerate(sizes):
        pos = 6 + i * len(per_draw)
        sub, done = records[pos : pos + 2]
        last = records[pos + len(per_draw) - 1]
        start, end = windows[owners[i]][i // 10]
        check(start < sub[0] < last[0] < end, "dispatch outside its guest application")
        tag = i + 1
        check(sub[2:] == (tag, w, h), "wrong sequence or dispatch size")
        check(
            done[2] == tag and done[3] > 0 and done[4] == records[1][3],
            "retirement failure",
        )
        if compare:
            check(
                last[2:4] == (tag, w * h) and 0 < last[4] <= w * h,
                "missing pixel changes",
            )
        result.append(
            dict(
                application=owners[i],
                tag=tag,
                width=w,
                height=h,
                changed=last[4] if compare else None,
                elapsed_ticks=done[3],
            )
        )
    return dict(
        renderer="J516c G15C compute",
        cores=records[2][3],
        counter_hz=records[1][3],
        pixel_comparisons=sum(w * h for w, h in sizes) if compare else 0,
        draws=result,
        reference_comparison=compare,
    )


# Guest COM1 output is byte-streamed. The input poll may print its own
# complete firmware record mid-line. Never strip free-form text, faults,
# standalone records or incomplete diagnostics. Hash the original capture.
INPUT_POLL = re.compile(
    rb"(?<=[^\r\n])\[INPUT\] kb=\d+ transitions=\d+ tp=\d+ moves=\d+ "
    rb"ps2=\d+/\d+ mouse=\d+/\d+ cfg=[0-9a-fA-F]{2}\r?\n"
    rb"(?:\[G9QUE\] fifo=\d+ head=\d+ tail=\d+ irq=\d+ M=\d+/\d+/\d+ "
    rb"S=\d+/\d+/\d+ halted=\d+ flags=[0-9A-F]+ status=\d+ scan=\d+\r?\n"
    rb"\[CSM-LIVE \d+s\] Insns=\d+ \(\d+ MIPS, CPUs=\d+/\d+\) Mode=0x[0-9A-F]+ "
    rb"CS=[0-9A-F]+ RIP=0x[0-9A-F]+ CR3=0x[0-9A-F]+ VBE=0x[0-9A-F]+ Pres=\d+ "
    rb"HWMMU\(4K=\d+ 2M=\d+ bail=\d+ cr3=\d+ fAll=\d+\)\r?\n)?(?=[^\r\n])"
)


# COM1 can also be interrupted by a complete power sample or a checked
# desktop frame. Rejoin only known client lines and retain the whole
# diagnostic in order for the GPU verifier. Never change the raw log hash.
INTERRUPTED_CLIENT = re.compile(
    rb"^(?P<prefix>\[(?:GLGAME|DXGAME|G9PIPE|G9GFX|G9GL|G9D3D|G9DD|GLTEST|DXTEST|G9DDFS)\] [^\[\r\n]{0,160})"
    rb"(?P<diagnostic>\[CSM-POWER\] seq=\d+ mask=[0-9A-Fa-f]+ pct=\d+ ac=\d+ chg=\d+ "
    rb"fan=\d+ hot=\d+ pack=\d+ rpm=\d+,\d+ max=\d+,\d+ guard=\d+"
    rb"|\[G9AGX\] desktop-checked [0-9A-Fa-f]+ [0-9A-Fa-f]+ [0-9A-Fa-f]+)"
    rb"\r?\n(?=[^\[\r\n])", re.MULTILINE
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "serial", nargs="+", type=Path, help="COM1 captures in boot order"
    )
    parser.add_argument("--require-gl-compat", action="store_true",
                        help="require GLGAME /compat after QUALITY and before DXGAME /compat")
    parser.add_argument("--require-extended", action="store_true",
                        help="require DXGAME /compat and DDFSTEST after QUALITY")
    parser.add_argument("--rounds", type=int, choices=(1, 2), default=1)
    parser.add_argument(
        "--apple-gpu-log", type=Path, help="macOS GPU comparison host stderr"
    )
    parser.add_argument(
        "--j516c-agx",
        choices=("compare", "gpu-only"),
        help="require firmware GPU retirement with or without full pixel checks",
    )
    parser.add_argument(
        "--require-clients",
        action="store_true",
        help="also require G9PIPE and all three standard-import clients",
    )
    parser.add_argument(
        "--require-games",
        action="store_true",
        help="require the full suite including GLGAME and DXGAME",
    )
    parser.add_argument(
        "--require-legacy",
        action="store_true",
        help="require the game suite and legacy DirectDraw surface negotiation",
    )
    parser.add_argument(
        "--require-materials",
        action="store_true",
        help="require the legacy suite plus the D3D7 directional and point lighting checks",
    )
    parser.add_argument(
        "--require-spot",
        action="store_true",
        help="require the complete game suite including spotlight cone checks",
    )
    parser.add_argument("--require-quality", action="store_true",
                        help="require the GL/D3D sampler, retrace and adapter checks")
    parser.add_argument("--require-multipass", action="store_true",
                        help="also require late D16 attachment and strided lightmap multiplication")
    parser.add_argument("--require-atlas", action="store_true",
                        help="also require sampling the last texel in a 512 x 256 image")
    parser.add_argument("--require-lightmap", action="store_true",
                        help="also require a second map allocated with a stage-one hint")
    args = parser.parse_args()
    if args.require_gl_compat:
        args.require_extended = True
    if args.require_extended:
        args.require_lightmap = True
        args.require_games = True
    if args.require_lightmap:
        args.require_atlas = True
    if args.require_atlas:
        args.require_multipass = True
    if args.require_multipass:
        args.require_quality = True
    if args.require_quality:
        args.require_spot = True
    if args.require_spot:
        args.require_materials = True
    if args.require_materials:
        args.require_legacy = True
    if args.require_legacy:
        args.require_games = True
    inputs, events, hardware = [], [], []
    captures = []
    for path in args.serial:
        data = path.read_bytes()
        inputs.append(hashlib.sha256(data).hexdigest())
        data = INPUT_POLL.sub(b"", data)
        data = INTERRUPTED_CLIENT.sub(rb"\g<diagnostic>\n\g<prefix>", data)
        captures.append(data)
        events.extend(MARKER.findall(data))
        if b"[G9AGX]" in data:
            hardware.append(data)
    data = b"\n".join(captures)
    sequence = EXPECTED * args.rounds
    for index, expected in enumerate(sequence):
        if index >= len(events) or events[index] != expected:
            parser.error(
                f"step {index+1} missing or out of order, expected {expected.decode()}"
            )
    if len(events) != len(sequence):
        parser.error("unexpected graphics events after final probe")
    report = {
        "protocol": "G9R1",
        "renderer": "CPU",
        "rounds": args.rounds,
        "serial_sha256": inputs,
        "verified_steps_per_round": PROBES,
    }
    if args.require_gl_compat and not gl_compat(data):
        parser.error("missing GLGAME /compat")
    if gl_compat(data):
        report["gl_compat_checks"] = 80
        args.require_games = True
        args.require_quality = True
    if args.require_extended and not extended_suite(data):
        parser.error("missing extended tests")
    if extended_suite(data):
        report["extended_clients"] = list(EXTENDED)
        args.require_games = True
        args.require_quality = True
    if args.require_spot and data.count(b"[DXGAME] spot pass") != args.rounds:
        parser.error("missing or repeated spotlight results")
    if args.require_materials and any(
        data.count(marker) != args.rounds
        for marker in (b"[DXGAME] material pass", b"[DXGAME] point pass")
    ):
        parser.error("missing or repeated material results")
    games = args.require_games or any(
        (b"[" + name.encode() + b"]") in data or b"[G9LAB] " + name.encode() in data
        for name in GAME_CLIENTS
    )
    if (
        args.require_clients
        or games
        or any(first in data for first, _ in CLIENTS.values())
    ):
        try:
            verify_clients(
                data,
                args.rounds,
                games,
                args.require_games or b"lightmap " in data,
                args.require_legacy,
            )
        except ValueError as e:
            parser.error(str(e))
        report["standard_clients"] = list(CLIENTS) + (
            list(GAME_CLIENTS) if games else []
        )
    if args.require_quality or b"[QUALITY]" in data or b"[G9LAB] QUALITY " in data:
        adapter = "Apple M3 Max" if hardware else "Glass9x reference"
        expected = [b"start", b"GL filter seam perspective point pass",
                    b"adapter " + adapter.encode(), b"retrace pass",
                    b"D3D filter perspective affine fog disable pass", b"pass"]
        if b"[QUALITY] mip replace pass" in data or args.require_quality:
            expected.insert(1, b"mip replace pass")
        if b"[QUALITY] atlas edge pass" in data or args.require_atlas:
            expected.insert(2, b"atlas edge pass")
        if b"[QUALITY] late D16 and multiply pass" in data or args.require_multipass:
            expected.insert(-2, b"late D16 and multiply pass")
        if b"[QUALITY] lightmap hint pass" in data or args.require_lightmap:
            expected.insert(-2, b"lightmap hint pass")
        if re.findall(rb"\[QUALITY\] ([^\r\n]+)", data) != expected * args.rounds:
            parser.error("missing or failed sampler, retrace or adapter checks")
        report["quality"] = [step.decode() for step in expected]
    if hardware or args.j516c_agx:
        if len(hardware) != 1 or args.apple_gpu_log or len(inputs) != 1:
            parser.error("expected one J516c hardware log, without a host renderer")
        compare = (
            args.j516c_agx == "compare"
            if args.j516c_agx
            else b"[G9AGX] matched " in hardware[0]
        )
        try:
            report.update(verify_agx(hardware[0], args.rounds, compare))
        except ValueError as e:
            parser.error(str(e))
    if args.apple_gpu_log:
        log = args.apple_gpu_log.read_bytes()
        gpu = re.findall(rb"^\[G9GPU\] device=(Apple [A-Za-z0-9 ]+)$", log, re.M)
        draws = re.findall(
            rb"^\[G9GPU\] match pixels=(\d+) ns=([1-9][0-9]*)$", log, re.M
        )
        sizes = [int(pixels) for pixels, _ in draws]
        expected_sizes = [4096, 4096, 1024000] + [76800] * 7
        if b"[G9PIPE]" in data:
            expected_sizes += [4096] * 8 + [76800] * 24
        if "standard_clients" in report:
            extra = 13 if b"[GLTEST] cutout ok" in data else 0
            if b"[GLTEST] lightmap ok" in data:
                extra += 8
            dx = 4 if b"[DXTEST] cutout pass" in data else 3
            if b"[DXTEST] lightmap pass" in data:
                dx += 3
            expected_sizes += [76800] * (51 + extra) + [4096] * dx
        if games:
            for name in GAME_TARGETS:
                expected_sizes.extend(w * h for w, h in game_targets(name, data))
        if "quality" in report:
            expected_sizes += [4096] * (11 if b"[QUALITY] mip replace pass" in data else 9)
            if b"[QUALITY] atlas edge pass" in data:
                expected_sizes.append(4096)
            if b"[QUALITY] late D16 and multiply pass" in data:
                expected_sizes.append(4096)
            if b"[QUALITY] lightmap hint pass" in data:
                expected_sizes.append(4096)
        if gl_compat(data):
            expected_sizes += [320 * 240] * 1923
        if extended_suite(data):
            for targets in EXTENDED_TARGETS.values():
                expected_sizes.extend(w * h for w, h in targets)
        if (
            len(gpu) != 1
            or log.count(b"[G9GPU]") != 1 + len(draws)
            or sizes != expected_sizes * args.rounds
        ):
            parser.error("missing GPU dispatch or incomplete pixel comparison")
        report.update(
            renderer="macOS host OpenCL",
            device=gpu[0].decode(),
            host_log_sha256=hashlib.sha256(log).hexdigest(),
            draws=len(draws),
            pixels_compared=sum(sizes),
        )
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
