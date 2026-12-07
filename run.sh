#!/bin/sh
# Build (when needed) and start Thermal Viewer. Run from anywhere: sh run.sh
set -e
cd "$(dirname "$0")"
[ -f build/CMakeCache.txt ] || cmake -S . -B build -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build build -j8 | grep -E 'error|warning' || true
sudo "./build/Thermal Viewer.app/Contents/MacOS/Thermal Viewer" "$@"
