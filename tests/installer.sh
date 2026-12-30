#!/usr/bin/env bash
# Installs the packages in DIST twice, from a local server into a temporary home, and then
# updates them with the Viewer, as if a newer release had been published.
# Usage: bash tests/installer.sh DIST
set -euo pipefail
export CI=1 # No window at the end.

root=$(cd "$(dirname "$0")/.." && pwd)
dist=$(cd "$1" && pwd)
version=$(tr -d '[:space:]' < "$root/VERSION")
port=8765
work=$(mktemp -d)
server=
fake_vpx=
cleanup() {
    [[ -z "$fake_vpx" ]] || kill "$fake_vpx" 2>/dev/null || true
    if [[ -n "$server" ]]; then
        kill "$server" 2>/dev/null || true
        wait "$server" 2>/dev/null || true
    fi
    # Windows can keep files busy for a moment; leftovers in the temporary folder are harmless.
    rm -rf "$work" || true
}
trap cleanup EXIT

mkdir -p "$work/www/releases/download/v$version" "$work/home"
cp "$dist"/* "$work/www/releases/download/v$version/"
python=python3
command -v python3 >/dev/null || python=python
"$python" -m http.server "$port" --bind 127.0.0.1 --directory "$work/www" >/dev/null 2>&1 &
server=$!
url="http://127.0.0.1:$port"
curl -fsS --retry 20 --retry-delay 1 --retry-connrefused "$url/" >/dev/null

case "$(uname -s)" in
    Darwin)
        prefs="$work/home/Library/Application Support/VPinballX"
        viewer="$work/home/Applications/ScoreTracker.app/Contents/MacOS/ScoreTracker"
        library=plugin-scoretracker.dylib
        ;;
    Linux)
        prefs="$work/home/.local/share/VPinballX"
        viewer="$work/home/.local/opt/scoretracker-viewer/scoretracker-viewer"
        library=plugin-scoretracker.so
        ;;
    *)
        prefs="$work/home/roaming/VPinballX"
        viewer="$work/home/local/Programs/ScoreTracker/ScoreTracker.exe"
        library=plugin-scoretracker64.dll
        ;;
esac
for script in install.sh install.ps1; do
    sed "s#https://github.com/herrmirto/vpx-scoretracker-plugin#$url#" "$root/$script" > "$work/$script"
done
install() {
    if [[ "$library" == *.dll ]]; then
        APPDATA=$(cygpath -w "$work/home/roaming") LOCALAPPDATA=$(cygpath -w "$work/home/local") \
            powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(cygpath -w "$work/install.ps1")" -Version "$version"
    else
        env -u XDG_DATA_HOME HOME="$work/home" bash "$work/install.sh" --version "$version"
    fi
}

# With several VPX versions, the newest one is used.
mkdir -p "$prefs/10.8" "$prefs/10.9" "$work/home/local"
printf '[Player]\r\nSoundVolume = 7\r\n' | tee "$prefs/10.8/VPinballX.ini" > "$prefs/10.9/VPinballX.ini"
for run in install update; do
    install
    [[ -f "$prefs/10.9/plugins/scoretracker/$library" ]]
    [[ -f "$prefs/10.9/plugins/scoretracker/plugin.cfg" ]]
    [[ -x "$viewer" ]]
    [[ ! -e "$prefs/10.8/plugins" ]]
    [[ "$(tr -d '\r' < "$prefs/10.9/VPinballX.ini")" == $'[Player]\nSoundVolume = 7\n\n[Plugin.ScoreTracker]\nEnable = 1' ]]
    echo "PASS: $run"
done

# The same packages, published as version 99.0.0.
new=99.0.0
mkdir -p "$work/www/releases/download/v$new" "$work/www/v$new" "$work/data"
cp "$work/install.sh" "$work/install.ps1" "$work/www/v$new/"
printf '{"tag_name": "v%s"}' "$new" > "$work/www/releases/latest"
for file in "$dist"/*; do
    name=${file##*/}
    cp "$file" "$work/www/releases/download/v$new/${name/$version/$new}"
done
plugin="$prefs/10.9/plugins/scoretracker"
export SCORETRACKER_UPDATES=$url
if [[ "$library" == *.dll ]]; then
    export APPDATA LOCALAPPDATA
    APPDATA=$(cygpath -w "$work/home/roaming") LOCALAPPDATA=$(cygpath -w "$work/home/local")
    data=$(cygpath -w "$work/data")
else
    unset XDG_DATA_HOME
    export HOME="$work/home"
    data="$work/data"
fi
wait_for() {
    for _ in $(seq 1 300); do
        if eval "$1"; then return; fi
        sleep 0.1
    done
    echo "FAIL: timed out waiting for: $1" >&2
    cat "$work/data/update/update.log" >&2 || true
    exit 1
}
open_viewer() {
    rm -f "$work/data/session.url"
    "$viewer" --no-open --data-dir "$data" >/dev/null &
    viewer_pid=$!
    wait_for '[[ -s "$work/data/session.url" ]]'
    session=$(cat "$work/data/session.url")
}
api() { curl -fsS "$@" -H "X-ScoreTracker-Token: ${session#*token=}" "${session%%#*}api/update"; }
expect() { [[ "$1" == "$2" ]] || { echo "FAIL: expected $2, got $1" >&2; exit 1; }; }

touch "$plugin/old" "$(dirname "$viewer")/old"
open_viewer
expect "$(api)" '{"version":"99.0.0","failed":false}'
cp "$viewer" "$work/VPinballX_test.exe"
"$work/VPinballX_test.exe" --service --listen 127.0.0.1:8766 >/dev/null &
fake_vpx=$!
wait_for 'curl -fs http://127.0.0.1:8766/api/health >/dev/null'
expect "$(api -X POST)" '{"started":false,"error":"Close Visual Pinball X and try again."}'
kill "$fake_vpx"
wait "$fake_vpx" 2>/dev/null || true
fake_vpx=
echo "PASS: VPX open"
expect "$(api -X POST)" '{"started":true,"error":""}'
wait "$viewer_pid"
wait_for '[[ ! -e "$plugin/old" && ! -e "$(dirname "$viewer")/old" && -f "$plugin/plugin.cfg" && -x "$viewer" ]]'
wait_for 'tr -d "\\000" < "$work/data/update/update.log" | grep -q "Open the Viewer"' # UTF-16 on Windows.
[[ ! -e "$work/data/update/failed" ]]
echo "PASS: update from the Viewer"

for file in "$work/www/releases/download/v$new"/scoretracker-viewer-*.sha256; do
    printf '%064d  damaged\n' 0 > "$file"
done
touch "$plugin/old"
open_viewer
api >/dev/null
expect "$(api -X POST)" '{"started":true,"error":""}'
wait "$viewer_pid"
wait_for '[[ -e "$work/data/update/failed" ]]'
[[ -e "$plugin/old" && -x "$viewer" ]]
open_viewer
expect "$(api)" '{"version":"99.0.0","failed":true}'
expect "$(api)" '{"version":"99.0.0","failed":false}'
kill "$viewer_pid"
echo "PASS: failed update keeps the old version"
