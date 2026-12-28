"""Write a Win95-only AuroraCsmUefiHost.c for a disposable Mu build."""
import argparse
from pathlib import Path

SETTINGS = """  LoadCsmSettings (&BootMode, &WantTso, &WantHwMmu, &ReqVcpus, &ReqRamMiB, IsoName,
                   &H->CsmBootDeviceOrder, &H->CsmNicEnable, &H->CsmPxeEnable,
                   &H->CsmAudioEnable, &H->CsmUsbEnable, &H->ExternalUsbBoot,
                   &H->FullHeightScale);
"""
VOLATILE = """  BootMode = CSM_BOOT_LEGACY_BIOS;
  ReqRamMiB = 128u;
  ReqVcpus = 1u;
"""
ORIGINAL = """  TryMiB[0] = ReqRamMiB;
  TryMiB[1] = 2048u;
  TryMiB[2] = 1024u;
  TryMiB[3] = 512u;
  TryMiB[4] = 256u;
  for (I = 0; I < 5u; I++) {"""
PROFILE = """  // Glass9x Win95. Never retry with more memory than requested.
  TryMiB[0] = ReqRamMiB;
  TryMiB[1] = 512u;
  TryMiB[2] = 448u;
  TryMiB[3] = 256u;
  TryMiB[4] = 128u;
  for (I = 0; I < 5u; I++) {"""


def patch(source):
    if source.count(SETTINGS) != 1 or source.count(ORIGINAL) != 1:
        raise ValueError("unexpected or already patched Mu settings/fallback table")
    if SETTINGS + VOLATILE in source and source.count("ReqRamMiB =") == 1:
        source = source.replace(VOLATILE, VOLATILE.replace("128u", "768u"))
    elif SETTINGS + "  if (H->CsmNicEnable) {" in source and "ReqRamMiB =" not in source:
        source = source.replace(SETTINGS, SETTINGS + "  ReqRamMiB = 768u;\n")
    else:
        raise ValueError("unknown CSM RAM override, inspect the source first")
    return source.replace(ORIGINAL, PROFILE)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("source", type=Path)
    ap.add_argument("output", type=Path, help="new file, never overwrites an input")
    args = ap.parse_args()
    result = patch(args.source.read_text(encoding="utf-8"))
    with args.output.open("x", encoding="utf-8", newline="\n") as out:
        out.write(result)
