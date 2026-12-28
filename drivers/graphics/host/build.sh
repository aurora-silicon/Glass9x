#!/bin/bash
# Build from an external, staged lab tree with e2e_host_main.c.
set -euo pipefail
overlay=(--apple-gpu-lab)
if [[ ${1-} == --panel ]]; then
    overlay+=(--panel)
    shift
fi
if [[ $# != 2 || ! -f "$1/e2e_host_main.c" || -e "$2" || -L "$2" ]]; then
    echo "usage: bash build.sh [--panel] STAGED_CSM NEW_EXECUTABLE" >&2
    exit 2
fi
here=$(cd "$(dirname "$0")" && pwd)
target=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
python3 -B "$here/../overlay.py" "${overlay[@]}" --stream-cpu "$1/AuroraCsmCpu.c" "$1" "$scratch/src"
(cd "$here" && xxd -i triangle.cl > "$scratch/g9_kernel.h")
cd "$scratch/src"
clang -DAURORA_CSM_ENABLE_PCNET -O2 -DAURORA_CSM_HOST=1 -pthread -I. -I"$scratch" \
    e2e_host_main.c AuroraCsm{Acpi,AudioUsb,Bios,Core,Cpu,Devices,HwMmu,JitA64,Mmu,NetPxe,SseFpu,Storage,Uefi}.c \
    "$here/apple.c" -lm -framework OpenCL -o "$target"
