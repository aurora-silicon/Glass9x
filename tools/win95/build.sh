#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build
cc=${CC95:-i686-w64-mingw32-gcc}
compile() {
    "$cc" -mwindows -Os -march=i486 -s -nostdlib -fno-ident -fno-stack-protector \
        -Wall -Wextra -Werror -Wl,--subsystem,windows:4.0,--no-insert-timestamp,-e,_WinMainCRTStartup@0 \
        "$@" -lkernel32 -luser32
}
compile -o build/G9RAM.EXE tools/win95/memcheck.c
compile -o build/G9WEB.EXE tools/win95/webcheck.c
compile -DG9_OPEN_WIFI -o build/G9FIRST.EXE tools/win95/webcheck.c
compile -o build/G9DESK.EXE tools/win95/desktop.c
