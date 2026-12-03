#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" &> /dev/null && pwd)
# Output directory for the executable and its bundled libraries (default: the plugin's bin/).
OUT_DIR=${1:-"$SCRIPT_DIR/../bin"}
BUILD_DIR=${BUILD_DIR:-"$SCRIPT_DIR/build"}

cmake -S "$SCRIPT_DIR" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release
cmake --build "$BUILD_DIR" --parallel 2

mkdir -p "$OUT_DIR"
cp "$BUILD_DIR/SteamDeckMotionCues" "$OUT_DIR/"
python3 "$SCRIPT_DIR/bundle-libs.py" "$OUT_DIR/SteamDeckMotionCues"
