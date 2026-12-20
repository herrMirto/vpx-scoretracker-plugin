#!/usr/bin/env bash
# Build the plugin into build/scoretracker. Optional argument: a local vpinball checkout for the SDK headers.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
if [[ $# -gt 0 ]]; then export VPINBALL_SOURCE_DIR="$1"; fi
bash "$ROOT/scripts/stage-sdk.sh"
cmake -S "$ROOT" -B "$ROOT/build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$ROOT/build" --parallel
if [[ "$(uname -s)" == Darwin ]]; then
  codesign --force --sign - "$ROOT/build/scoretracker/plugin-scoretracker.dylib"
fi
