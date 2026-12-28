#!/bin/sh
# Build a separate app-local overlay. Never change the system OLEAUT32.DLL.
set -eu
umask 077
if [ "$#" -ne 3 ]; then
    echo "usage: $0 EXTRACTED_RETROZILLA NPM_CACHE NEW_OUTPUT_DIR" >&2
    exit 2
fi
here=$(cd "$(dirname "$0")" && pwd)
src=$1 cache=$2 out=$3
mkdir "$out"
mkdir -p "$out/RETRO/components" "$out/RETRO/chrome" "$out/RETRO/defaults/pref" "$out/G9X"
python3 -B "$here/build.py" "$src/chrome/comm.jar" "$cache" "$out/RETRO/chrome/comm.jar"
python3 - "$src/components/xpc3250.dll" "$out/RETRO/components/xpc3250.dll" <<'PY'
import hashlib
from pathlib import Path
import sys
data = Path(sys.argv[1]).read_bytes()
if hashlib.sha256(data).hexdigest() != "a84cd1aa275e51f6b8f0f1c50a87e1631792b32a4d1960f3e75419fcd966903f":
    raise SystemExit("unexpected RetroZilla component")
old = b"OLEAUT32.dll\x00"
if data.count(old) != 1 or data.find(old) != 0x2c712:
    raise SystemExit("unexpected OLE import")
with open(sys.argv[2], "xb") as f:
    f.write(data.replace(old, b"RZOLEAUT.dll\x00"))
PY
ole="$here/ole"
# dlltool embeds the archive path in its symbols. Use a stable relative name.
mkdir "$out/rzfix"
(cd "$out" && i686-w64-mingw32-dlltool -d "$ole/oleaut95.def" -l rzfix/liboleaut95.a)
i686-w64-mingw32-gcc -shared -Os -march=i486 -nostdlib -fno-ident -fno-stack-protector \
  -Wl,--subsystem,windows:4.0,--no-insert-timestamp,-e,_DllMainCRTStartup@12,--image-base,0x67a00000 \
  -o "$out/RETRO/RZOLEAUT.DLL" "$ole/rzoleaut.c" "$ole/rzoleaut_fwd.S" "$ole/rzoleaut.def" "$out/rzfix/liboleaut95.a"
i686-w64-mingw32-gcc -mwindows -Os -march=i486 -s -nostdlib -fno-ident -fno-stack-protector \
  -Wl,--subsystem,windows:4.0,--no-insert-timestamp,-e,_WinMainCRTStartup@0 \
  -o "$out/G9X/WEB.EXE" "$here/launch.c" -lkernel32 -luser32
cp "$here/START.HTM" "$out/RETRO/"
cp "$here/g9home.js" "$out/RETRO/defaults/pref/"
