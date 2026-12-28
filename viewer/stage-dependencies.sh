#!/usr/bin/env bash
# Stage the pinned, checksum-verified Viewer dependencies into ignored third-party/viewer/.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DEST="$ROOT/third-party/viewer"
WEBVIEW_VERSION=0.12.0
WEBVIEW_SHA256=e2c8d0bed3fcd13e624074448b7d3b1d0b0d03546a15839f17ee0013f2cba1db
HTTPLIB_VERSION=0.72.0
HTTPLIB_SHA256=9de44ef21c61ed0ab09d2f3d3ee31fb3d51b7c2926c6da4623f409df8ba2f510
WEBVIEW2_VERSION=1.0.1150.38
WEBVIEW2_SHA256=921c004bd1764b585496b2eb3eec0a59a9a98e698246f1d9a3f1c08d1d84ebd5

stamp="webview=$WEBVIEW_VERSION httplib=$HTTPLIB_VERSION webview2=$WEBVIEW2_VERSION"
if [[ -f "$DEST/revisions.txt" && "$(cat "$DEST/revisions.txt")" == "$stamp" ]]; then
  echo "Viewer dependencies already staged in third-party/viewer"; exit 0
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
fetch() {
  curl --fail --silent --show-error --location --retry 3 "$1" -o "$work/$2"
  local actual
  if command -v sha256sum >/dev/null; then actual=$(sha256sum "$work/$2" | cut -d' ' -f1)
  else actual=$(shasum -a 256 "$work/$2" | cut -d' ' -f1); fi
  [[ "$actual" == "$3" ]] || { echo "Checksum mismatch for $2: $actual" >&2; exit 1; }
}
fetch "https://codeload.github.com/webview/webview/tar.gz/refs/tags/$WEBVIEW_VERSION" webview.tar.gz "$WEBVIEW_SHA256"
fetch "https://codeload.github.com/yhirose/cpp-httplib/tar.gz/refs/tags/v$HTTPLIB_VERSION" httplib.tar.gz "$HTTPLIB_SHA256"
fetch "https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/$WEBVIEW2_VERSION" webview2.zip "$WEBVIEW2_SHA256"
tar -xzf "$work/webview.tar.gz" -C "$work" "webview-$WEBVIEW_VERSION/core/include" "webview-$WEBVIEW_VERSION/LICENSE"
tar -xzf "$work/httplib.tar.gz" -C "$work" "cpp-httplib-$HTTPLIB_VERSION/httplib.h" "cpp-httplib-$HTTPLIB_VERSION/LICENSE"
mkdir -p "$work/webview2"
# Python's zipfile instead of unzip, which Git Bash on Windows lacks.
python3 - "$work/webview2.zip" "$work/webview2" <<'PY'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as archive:
    names = [n for n in archive.namelist() if n == 'LICENSE.txt' or (n.startswith('build/native/include/') and n.endswith('.h'))]
    archive.extractall(sys.argv[2], names)
PY
rm -rf "$DEST"
mkdir -p "$DEST/include" "$DEST/licenses"
cp -R "$work/webview-$WEBVIEW_VERSION/core/include/." "$DEST/include/"
cp "$work/cpp-httplib-$HTTPLIB_VERSION/httplib.h" "$DEST/include/"
cp "$work/webview2/build/native/include/"*.h "$DEST/include/"
cp "$work/webview-$WEBVIEW_VERSION/LICENSE" "$DEST/licenses/webview.txt"
cp "$work/cpp-httplib-$HTTPLIB_VERSION/LICENSE" "$DEST/licenses/cpp-httplib.txt"
cp "$work/webview2/LICENSE.txt" "$DEST/licenses/WebView2.txt"
printf '%s' "$stamp" > "$DEST/revisions.txt"
echo "Staged Viewer dependencies in third-party/viewer"
