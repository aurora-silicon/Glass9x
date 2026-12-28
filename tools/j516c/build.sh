#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build
cc=$(command -v i686-w64-mingw32-gcc)
"$cc" -mwindows -Os -march=i486 -s -nostdlib -fno-ident -fno-stack-protector \
    -Wall -Wextra -Werror -DG9_J516C -Wl,--subsystem,windows:4.0,--no-insert-timestamp,-e,_WinMainCRTStartup@0 \
    -o build/G9J516C.EXE tools/win95/desktop.c tools/j516c/identity.c \
    -lkernel32 -luser32 -ladvapi32
