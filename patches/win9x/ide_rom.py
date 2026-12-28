"""Rebuild the 98/Me BIOS in the private overlay, preserving existing ROM offsets."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def install(overlay):
    source = overlay / "roms/csm_bios.asm"
    header = overlay / "AuroraCsmBiosRom.h"
    text = header.read_text()
    start = text.index("{", text.index("gAuroraCsmBiosRom")) + 1
    end = text.index("};", start)
    array = text[start:end]
    byte = re.compile(r"0x[0-9A-Fa-f]{2}\b")
    original = bytes(int(value, 16) for value in byte.findall(array))

    with tempfile.TemporaryDirectory() as tmp:
        binary = Path(tmp) / "csm.bin"

        def assemble():
            subprocess.run(["nasm", "-f", "bin", "-o", binary, source], check=True)
            return binary.read_bytes()

        if len(original) != 8192 or sum(original) % 256 or assemble() != original:
            raise ValueError("CSM BIOS source and checked ROM must match before the IDE patch")
        patch = Path(__file__).resolve().with_name("ide-bios.patch")
        subprocess.run(["git", "apply", patch], cwd=overlay, check=True)
        image = assemble()
        # Only use padding between IRQ12 and the fixed configuration table.
        if (len(image) != len(original) or image[:0x200] != original[:0x200]
                or image[0x6f5:] != original[0x6f5:] or image[0x200] == 0x90):
            raise ValueError("unexpected layout for INT 13h at F000:E200")
        checksum = (image[-1] - sum(image)) & 0xff
        asm, count = re.subn(r"(?m)^    db 0x[0-9A-F]{2}(?= +; 0xFFFF: Checksum byte)",
                             f"    db 0x{checksum:02X}", source.read_text())
        if count != 1:
            raise ValueError("missing final ROM checksum")
        source.write_text(asm)
        image = assemble()
        if len(image) != 8192 or sum(image) % 256:
            raise ValueError("invalid rebuilt ROM")
        values = iter(image)
        header.write_text(text[:start] + byte.sub(lambda _: f"0x{next(values):02X}", array)
                          + text[end:])


if __name__ == "__main__":
    install(Path(sys.argv[1]).resolve())
