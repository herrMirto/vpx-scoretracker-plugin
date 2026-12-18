#!/usr/bin/env bash
# Build the interface and the native Viewer (plus the plugin) into build/viewer without installing.
# Requires Node.js 24+, CMake 3.24+ and a C++20 compiler; on Linux also libgtk-3-dev and libwebkit2gtk-4.1-dev.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
[[ -f "$ROOT/third-party/include/plugins/VPXPlugin.h" ]] || bash "$ROOT/platforms/stage-dependencies.sh"
bash "$ROOT/viewer/stage-dependencies.sh"
npm --prefix "$ROOT/companion" ci
npm --prefix "$ROOT/companion" run build
cmake -S "$ROOT" -B "$ROOT/build/viewer" -DCMAKE_BUILD_TYPE=Release -DSCORETRACKER_BUILD_VIEWER=ON "$@"
cmake --build "$ROOT/build/viewer" --config Release --parallel
echo "Viewer staged in build/viewer/scoretracker-viewer"
