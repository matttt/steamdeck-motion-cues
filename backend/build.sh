#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" &> /dev/null && pwd)

cmake -S "$SCRIPT_DIR" -B "$SCRIPT_DIR/build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$SCRIPT_DIR/build" --parallel 2

mkdir -p "$SCRIPT_DIR/out"
mkdir -p "$SCRIPT_DIR/../bin"
cp "$SCRIPT_DIR/build/SteamDeckMotionCues" "$SCRIPT_DIR/out/"
cp "$SCRIPT_DIR/build/SteamDeckMotionCues" "$SCRIPT_DIR/../bin/"
python3 "$SCRIPT_DIR/bundle-libs.py" "$SCRIPT_DIR/../bin/SteamDeckMotionCues"
