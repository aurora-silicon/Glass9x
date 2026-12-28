#!/bin/sh
# E2E only. Needs an AuroraCsm host with --wire/--pcnet and a licensed Glass9x seed.
set -eu
umask 077
if [ "$#" -ne 5 ]; then
    echo "usage: $0 HOST SEED.HDD WIN95.ISO NPM_CACHE NEW_OUTPUT_DIR" >&2
    exit 2
fi
host=$1 seed=$2 iso=$3 cache=$4 out=$5
root=$(cd "$(dirname "$0")/../.." && pwd)
stage="$root/patches/win95/stage.py"
mkdir "$out"
sh "$root/tools/win95/build.sh"
python3 -B "$stage" "$seed" "$out/ram.hdd" --memory-test --probe "$root/build/G9RAM.EXE"
python3 -B "$stage" "$seed" "$out/web.hdd" --cache "$cache" --probe "$root/build/G9WEB.EXE"

boot() {
    disk=$1
    seconds=$2
    "$host" --wire --pcnet --serial "$out/$disk.txt" --hdd-cow "$out/$disk.hdd" \
        --iso "$iso" --mode bios --boot-order hdd --ram 768 --cpus 1 --no-jit \
        --fb "$out/$disk.ppm" --fb-interval-ms 750 --max-secs "$seconds" \
        >"$out/$disk.log" 2>&1
}
boot ram 55 &
ram_pid=$!
boot web 145 &
web_pid=$!
ram_rc=0
wait "$ram_pid" || ram_rc=$?
wait "$web_pid"
test "$ram_rc" = 0
grep -F '[G9RAM] touched blocks=52 total_kib=781816' "$out/ram.txt"
grep -F '[G9RAM] PASS blocks=0 total_kib=781816' "$out/ram.txt"
grep -F '[G9WEB] local-page-PASS total_kib=781816' "$out/web.txt"
grep -F 'DHCP_ACK=1' "$out/web.log"
shasum -a 256 "$host" "$seed" "$iso" "$root"/build/G9RAM.EXE "$root"/build/G9WEB.EXE \
    "$root"/tools/win95/* "$stage" "$root"/patches/win95/retrozilla/*.py \
    "$root"/patches/win95/retrozilla/*.js "$root"/patches/win95/retrozilla/START.HTM \
    "$out"/*.hdd "$out"/*.log "$out"/*.txt "$out"/*.ppm >"$out/evidence.sha256"
echo "Private verification manifest: $out/evidence.sha256"
