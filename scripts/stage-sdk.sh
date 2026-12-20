#!/usr/bin/env bash
# Copy the VPX plugin headers and nlohmann/json into third-party/include.
# Uses VPINBALL_SOURCE_DIR (a local vpinball checkout) if set, otherwise downloads VPINBALL_SHA.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VPINBALL_SHA=${VPINBALL_SHA:-6a54969e2caa7b9ed00dc98f13fbff16e02e8214}
if [[ -n "${VPINBALL_SOURCE_DIR:-}" ]]; then
  VPX_SRC="$VPINBALL_SOURCE_DIR"
  VPINBALL_SHA=$(git -C "$VPX_SRC" rev-parse HEAD)
else
  VPX_SRC="$ROOT/external/vpinball-$VPINBALL_SHA"
  if [[ ! -f "$VPX_SRC/plugins/plugins/VPXPlugin.h" ]]; then
    mkdir -p "$ROOT/external"
    curl --fail --location --retry 3 -o "$ROOT/external/vpinball.tar.gz" "https://codeload.github.com/vpinball/vpinball/tar.gz/$VPINBALL_SHA"
    tar -xzf "$ROOT/external/vpinball.tar.gz" -C "$ROOT/external" \
      "vpinball-$VPINBALL_SHA/plugins/plugins" "vpinball-$VPINBALL_SHA/third-party/include/nlohmann"
    rm "$ROOT/external/vpinball.tar.gz"
  fi
fi
rm -rf "$ROOT/third-party/include"
mkdir -p "$ROOT/third-party/include/plugins"
cp "$VPX_SRC"/plugins/plugins/*.h "$ROOT/third-party/include/plugins/"
cp -R "$VPX_SRC/third-party/include/nlohmann" "$ROOT/third-party/include/"
echo "VPINBALL_SHA=$VPINBALL_SHA" > "$ROOT/third-party/include/revisions.txt"
echo "VPX SDK $VPINBALL_SHA staged in third-party/include"
