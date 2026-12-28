#!/bin/sh
set -eu
umask 077

DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
BUILD="$DIR/../../build"
mkdir -p "$BUILD"
OUT="$BUILD/G9XWIFI.EXE"
TMP="$BUILD/.g9xwifi.exe.tmp"
OBJ_UI="$BUILD/.g9xwifi.o"
OBJ_BR="$BUILD/.bridge.o"
OBJ_TRAY="$BUILD/.tray.o"

cleanup() {
    rm -f "$TMP" "$OBJ_UI" "$OBJ_BR" "$OBJ_TRAY"
}
trap cleanup EXIT INT TERM


CC="${CC:-i686-w64-mingw32-gcc}"
COMMON_FLAGS="-Os -march=i486 -fno-ident -fno-stack-protector -fno-builtin -fno-tree-loop-distribute-patterns"

"$CC" $COMMON_FLAGS -Wall -Wextra -Werror -I"$DIR" -c -o "$OBJ_UI" "$DIR/g9xwifi.c"
"$CC" $COMMON_FLAGS -I"$DIR" -c -o "$OBJ_BR" "$DIR/bridge.c"

"$CC" $COMMON_FLAGS -Wall -Wextra -Werror -I"$DIR" -c -o "$OBJ_TRAY" "$DIR/tray.c"
"$CC" -mwindows -s -march=i486 -nostdlib \
    -Wl,--subsystem,windows:4.0,--no-insert-timestamp,-e,_WinMainCRTStartup@0 \
    -o "$TMP" "$OBJ_UI" "$OBJ_BR" "$OBJ_TRAY" \
    -lkernel32 -luser32 -lgdi32 -lshell32

mv -f "$TMP" "$OUT"
chmod 700 "$OUT"
