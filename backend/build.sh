#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" &> /dev/null && pwd)
OUT_DIR=${1:-"$SCRIPT_DIR/../bin"}
BUILD_DIR=${BUILD_DIR:-"$SCRIPT_DIR/build"}

cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" --parallel 2

export LC_ALL=C
binary="$BUILD_DIR/SteamDeckMotionCues"
needed=$(objdump -p "$binary" | awk '$1 == "NEEDED" {print $2}')
printf 'DT_NEEDED\n%s\n' "$needed"
while IFS= read -r library; do
    case "$library" in
        libc.so.6|libm.so.6|libdl.so.2|libpthread.so.0|librt.so.1|\
        libstdc++.so.6|libgcc_s.so.1|libGL.so.1|libOpenGL.so.0|libGLX.so.0|\
        libGLdispatch.so.0|libX11.so.6|libwayland-client.so.0) ;;
        *) echo "Unexpected DT_NEEDED entry: $library" >&2; exit 1 ;;
    esac
done <<< "$needed"

versions=$(objdump -T "$binary" | grep -oE 'GLIBC(XX)?_[0-9]+(\.[0-9]+)+' | sort -Vu)
check_version() {
    local family=$1 limit=$2 highest
    highest=$(awk -F_ -v family="$family" '$1 == family {max = $2} END {print max}' <<< "$versions")
    printf 'Max %s: %s\n' "$family" "${highest:-none}"
    if [[ -n "$highest" ]] && ! printf '%s\n' "$highest" "$limit" | sort -VC; then
        echo "$family $highest exceeds the supported maximum $limit" >&2
        exit 1
    fi
}
check_version GLIBC 2.35
check_version GLIBCXX 3.4.30

mkdir -p "$OUT_DIR"
install -m 0755 "$binary" "$OUT_DIR/SteamDeckMotionCues"
