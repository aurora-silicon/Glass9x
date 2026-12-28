"""Build a graphics-enabled copy of a staged, one-vCPU J516c CSM source tree."""
import argparse
from pathlib import Path
import shutil
import tempfile

HERE = Path(__file__).resolve().parent


def inject(text, anchor, code):
    if text.count(anchor) != 1:
        raise ValueError(f"unexpected AuroraCsm source at {anchor!r}")
    return text.replace(anchor, code + anchor)


def stream_cpu(cpu):
    """Accelerate G9_DATA only on the matching CSM interpreter."""
    bulk = "    // Fast bulk path for DF==0 REP STOS & REP MOVS when TLB is warm"
    cpu = inject(cpu, bulk, (HERE/"stream.inc").read_text())
    read = "        CSM_U32 Val = CsmIoRead(M, Port, ElemSize);"
    write = "        if (!MemWriteVal(M, X86_SEG_ES, Di, ElemSize, (CSM_U64)Val)) goto FaultCommit;"
    if cpu.count(read + "\n" + write) != 1:
        raise ValueError("unexpected CSM string input")
    return cpu.replace(read + "\n" + write, """        // An INS page fault restarts at the same EDI and ECX. Undo only
        // the G9R1 data cursor, never an unrelated device's read.
        CSM_BOOL Replay = Port == G9_DATA && ElemSize == 4u && M->NumVcpus == 1u;
        CSM_U32 SavedCursor = Replay ? M->G9.cursor : 0u;
        CSM_U32 Val = CsmIoRead(M, Port, ElemSize);
        if (!MemWriteVal(M, X86_SEG_ES, Di, ElemSize, (CSM_U64)Val)) {
          if (Replay) M->G9.cursor = SavedCursor;
          goto FaultCommit;
        }""")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--apple-gpu-lab", action="store_true",
                        help="cross-check every draw on the macOS host GPU, never use for firmware")
    parser.add_argument("--panel", action="store_true",
                        help="reserve a 32 MiB LFB for the optional 3456x2234 desktop")
    parser.add_argument("--stream-cpu", type=Path,
                        help="include restartable REP transfers using this matching AuroraCsmCpu.c")
    args = parser.parse_args()
    src, out = args.source.resolve(), args.output.resolve()
    if out.exists() or out.is_relative_to(src) or out.is_relative_to(HERE.parents[1]):
        parser.error("choose a new temporary directory outside the source and Glass9x")
    hdr = (src/"AuroraCsmMachine.h").read_text()
    dev = (src/"AuroraCsmDevices.c").read_text()
    if "G9Surface" in hdr or "G9Present(" in dev:
        parser.error("graphics overlay already present")
    files = {}
    if args.stream_cpu:
        name = "AuroraCsmCpu.c"
        staged = src / name
        if args.stream_cpu.name != name or args.stream_cpu.is_symlink() or staged.is_symlink():
            parser.error("expected a regular AuroraCsmCpu.c")
        if staged.exists() and staged.read_bytes() != args.stream_cpu.read_bytes():
            parser.error("mismatched CSM interpreters")
        files[name] = stream_cpu(args.stream_cpu.read_text())
        hdr = inject(hdr, "typedef struct CSM_MACHINE {", "#define G9_REP_STREAM 1\n")
    if args.panel:
        old = "CSM_GPA_LFB_SIZE       0x01000000ULL"
        if hdr.count(old) != 1:
            parser.error("unexpected framebuffer aperture")
        hdr = hdr.replace(old, "CSM_GPA_LFB_SIZE       0x02000000ULL")
    hdr = inject(hdr, "typedef struct CSM_MACHINE {", (HERE/"protocol.h").read_text() +
                 (HERE/"state.h").read_text())
    hdr = inject(hdr, "} CSM_MACHINE;", "  G9Surface G9;\n")
    hook = "void\nCsmVgaPresentIfDirty (\n  CSM_MACHINE  *M\n  )\n{\n"
    raster = (HERE/"raster.h").read_text() + "\n"
    if args.apple_gpu_lab:
        raster = ("#define G9Raster G9Reference\n" + raster +
                  "#undef G9Raster\n" + (HERE/"host/compare.h").read_text() + "\n")
    dev = inject(dev, hook, raster + (HERE/"render.h").read_text() + "\n")
    dev = dev.replace(hook, hook + "  if (M && G9Present(M)) return;\n")
    for fn, call in (("Read", "return G9Get(M, Port);"),
                     ("Write", "{ G9Put(M, Port, Val); return; }")):
        start = dev.index("\nCsmIo" + fn + "Unlocked (")
        pos = dev.index("\n  }\n", dev.index("  if (!M) {", start)) + 5
        dev = dev[:pos] + "  if (Port >= G9_BASE && Port <= G9_TIMING && Size == 4) " + call + "\n" + dev[pos:]
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        work = Path(tmp)/"csm"
        shutil.copytree(src, work, symlinks=True)
        files.update({"AuroraCsmMachine.h": hdr, "AuroraCsmDevices.c": dev})
        for name, text in files.items():
            dest = work/name
            if dest.is_symlink():
                raise ValueError("refusing symlink in input overlay")
            dest.unlink(missing_ok=True)
            dest.write_text(text)
        work.rename(out)


if __name__ == "__main__":
    main()
