#!/bin/sh
set -eu
umask 077

DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
BUILD="${BUILD_DIR:-$DIR/../../build}"
mkdir -p "$BUILD"
OUT="$BUILD/G9XWIFI.EXE"
TMP="$BUILD/.g9xwifi.exe.tmp"
OBJ_UI="$BUILD/.g9xwifi.o"
OBJ_LOGIC="$BUILD/.wifi_logic.o"
OBJ_BR="$BUILD/.bridge.o"
OBJ_TRAY="$BUILD/.tray.o"

cleanup() {
    rm -f "$TMP" "$OBJ_UI" "$OBJ_LOGIC" "$OBJ_BR" "$OBJ_TRAY"
}
trap cleanup EXIT INT TERM

CC="${CC:-i686-w64-mingw32-gcc}"
COMMON_FLAGS="-std=c99 -Os -march=i486 -mtune=i586 -mno-sse -mno-mmx \
    -Wall -Wextra -Werror \
    -fno-ident -fno-stack-protector -fno-builtin \
    -fno-tree-loop-distribute-patterns \
    -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -DWINVER=0x0400 -D_WIN32_WINDOWS=0x0400 -D_WIN32_WINNT=0x0400"

"$CC" $COMMON_FLAGS -I"$DIR" -c -o "$OBJ_UI" "$DIR/g9xwifi.c"
"$CC" $COMMON_FLAGS -I"$DIR" -c -o "$OBJ_LOGIC" "$DIR/wifi_logic.c"
"$CC" $COMMON_FLAGS -I"$DIR" -c -o "$OBJ_BR" "$DIR/bridge.c"
"$CC" $COMMON_FLAGS -I"$DIR" -c -o "$OBJ_TRAY" "$DIR/tray.c"

"$CC" -mwindows -s -march=i486 -nostdlib \
    -Wl,--subsystem,windows:4.0,--major-os-version,4,--minor-os-version,0,--major-subsystem-version,4,--minor-subsystem-version,0,--no-insert-timestamp,-e,_WinMainCRTStartup@0 \
    -o "$TMP" "$OBJ_UI" "$OBJ_LOGIC" "$OBJ_BR" "$OBJ_TRAY" \
    -lkernel32 -luser32 -lgdi32 -lshell32

mv -f "$TMP" "$OUT"
chmod 700 "$OUT"
