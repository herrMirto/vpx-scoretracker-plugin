#!/usr/bin/env bash
# Open the Viewer built by viewer/build.sh.
set -euo pipefail
STAGE="$(cd "$(dirname "$0")/.." && pwd)/build/viewer/scoretracker-viewer"
case "$(uname -s)" in
  Darwin) exec "$STAGE/ScoreTracker.app/Contents/MacOS/ScoreTracker" "$@" ;;
  MINGW*|MSYS*|CYGWIN*) exec "$STAGE/ScoreTracker/ScoreTracker.exe" "$@" ;;
  *) exec "$STAGE/ScoreTracker/scoretracker-viewer" "$@" ;;
esac
