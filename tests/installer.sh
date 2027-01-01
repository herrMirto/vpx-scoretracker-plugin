#!/usr/bin/env bash
# Installs the packages in DIST twice, from a local server into a temporary home, and then
# updates them with the Viewer, as if a newer release had been published. Also updates version
# 1.1.0, downloaded from GitHub, which had the Viewer outside the plugin.
# Usage: bash tests/installer.sh DIST
set -euo pipefail
export CI=1 # No window at the end.

root=$(cd "$(dirname "$0")/.." && pwd)
dist=$(cd "$1" && pwd)
version=$(tr -d '[:space:]' < "$root/VERSION")
port=8765
work=$(cd "$(mktemp -d)" && pwd -P)
server=
fake_vpx=
viewer_pid=
cleanup() {
    for pid in $fake_vpx $viewer_pid; do kill "$pid" 2>/dev/null || true; done
    if [[ -n "$server" ]]; then
        kill "$server" 2>/dev/null || true
        wait "$server" 2>/dev/null || true
    fi
    # Windows can keep files busy for a moment; leftovers in the temporary folder are harmless.
    rm -rf "$work" || true
}
trap cleanup EXIT

mkdir -p "$work/www/releases/download/v$version"
cp "$dist"/* "$work/www/releases/download/v$version/"
python=python3
command -v python3 >/dev/null || python=python
"$python" -m http.server "$port" --bind 127.0.0.1 --directory "$work/www" >/dev/null 2>&1 &
server=$!
url="http://127.0.0.1:$port"
curl -fsS --retry 20 --retry-delay 1 --retry-connrefused "$url/" >/dev/null

# The places inside a temporary home.
use_home() {
    home="$work/$1"
    case "$(uname -s)" in
        Darwin)
            prefs="$home/Library/Application Support/VPinballX"
            library=plugin-scoretracker.dylib
            entry=ScoreTracker.app/Contents/MacOS/ScoreTracker
            shortcut="$home/Applications/ScoreTracker.app"
            old_viewer="$shortcut/Contents/MacOS/ScoreTracker"
            ;;
        Linux)
            prefs="$home/.local/share/VPinballX"
            library=plugin-scoretracker.so
            entry=scoretracker-viewer
            shortcut="$home/.local/share/applications/scoretracker.desktop"
            old_viewer="$home/.local/opt/scoretracker-viewer/scoretracker-viewer"
            ;;
        *)
            prefs="$home/roaming/VPinballX"
            library=plugin-scoretracker64.dll
            entry=ScoreTracker.exe
            shortcut="$home/roaming/Microsoft/Windows/Start Menu/Programs/ScoreTracker.lnk"
            old_viewer="$home/local/Programs/ScoreTracker/ScoreTracker.exe"
            ;;
    esac
    plugin="$prefs/10.9/plugins/scoretracker"
    viewer="$plugin/viewer/$entry"
    data="$home/data"
    mkdir -p "$prefs/10.8" "$prefs/10.9" "$home/local" "$data"
    printf '[Player]\r\nSoundVolume = 7\r\n' | tee "$prefs/10.8/VPinballX.ini" > "$prefs/10.9/VPinballX.ini"
    if [[ "$library" == *.dll ]]; then
        export APPDATA LOCALAPPDATA
        APPDATA=$(cygpath -w "$home/roaming") LOCALAPPDATA=$(cygpath -w "$home/local")
    else
        unset XDG_DATA_HOME
        export HOME="$home"
    fi
}
for script in install.sh install.ps1; do
    sed "s#https://github.com/herrmirto/vpx-scoretracker-plugin#$url#" "$root/$script" > "$work/$script"
done
install() { # installer, version
    if [[ "$library" == *.dll ]]; then
        powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(cygpath -w "$1.ps1")" -Version "$2"
    else
        bash "$1.sh" --version "$2"
    fi
}
check_installed() {
    [[ -f "$plugin/$library" && -f "$plugin/plugin.cfg" && -x "$viewer" ]]
    [[ ! -e "$prefs/10.8/plugins" ]]
    [[ "$(tr -d '\r' < "$prefs/10.9/VPinballX.ini")" == $'[Player]\nSoundVolume = 7\n\n[Plugin.ScoreTracker]\nEnable = 1' ]]
    case "$library" in
        *.dylib) [[ "$(readlink "$shortcut")" == "$plugin/viewer/ScoreTracker.app" ]] ;;
        *.so) grep -qxF "Exec=\"$viewer\"" "$shortcut" && [[ -f "$plugin/viewer/icon.png" ]] ;;
        *) [[ "$(SHORTCUT=$(cygpath -w "$shortcut") powershell.exe -NoProfile -Command \
            '[IO.File]::Exists((New-Object -ComObject WScript.Shell).CreateShortcut($env:SHORTCUT).TargetPath)' | tr -d '\r')" == True ]] ;;
    esac
}

# With several VPX versions, the newest one is used.
use_home home
for run in install update; do
    install "$work/install" "$version"
    check_installed
    echo "PASS: $run"
done

# The same packages, published as version 99.0.0.
new=99.0.0
mkdir -p "$work/www/releases/download/v$new" "$work/www/v$new"
cp "$work/install.sh" "$work/install.ps1" "$work/www/v$new/"
printf '{"tag_name": "v%s"}' "$new" > "$work/www/releases/latest"
for file in "$dist"/*; do
    name=${file##*/}
    cp "$file" "$work/www/releases/download/v$new/${name/$version/$new}"
done
export SCORETRACKER_UPDATES=$url
wait_for() {
    for _ in $(seq 1 300); do
        if eval "$1"; then return; fi
        sleep 0.1
    done
    echo "FAIL: timed out waiting for: $1" >&2
    cat "$data/update/update.log" >&2 || true
    exit 1
}
native() { if [[ "$library" == *.dll ]]; then cygpath -w "$1"; else printf '%s' "$1"; fi; }
open_viewer() {
    rm -f "$data/session.url"
    "$1" --no-open --data-dir "$(native "$data")" >/dev/null &
    viewer_pid=$!
    wait_for '[[ -s "$data/session.url" ]]'
    session=$(cat "$data/session.url")
}
api() { curl -fsS "$@" -H "X-ScoreTracker-Token: ${session#*token=}" "${session%%#*}api/update"; }
expect() { [[ "$1" == "$2" ]] || { echo "FAIL: expected $2, got $1" >&2; exit 1; }; }

touch "$plugin/old"
wait_for_installer() {
    wait_for 'tr -d "\\000" < "$data/update/update.log" | grep -q "Open the Viewer"' # UTF-16 on Windows.
    [[ ! -e "$data/update/failed" ]]
}

open_viewer "$viewer"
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
wait_for '[[ ! -e "$plugin/old" && -x "$viewer" ]]'
wait_for_installer
check_installed
echo "PASS: update from the Viewer"

use_home old
curl -fsSL --retry 5 https://github.com/herrMirto/vpx-scoretracker-plugin/archive/refs/tags/v1.1.0.tar.gz | tar -xz -C "$work"
install "$work/vpx-scoretracker-plugin-1.1.0/install" 1.1.0
[[ -x "$old_viewer" && ! -e "$viewer" ]]
open_viewer "$old_viewer"
expect "$(api)" '{"version":"99.0.0","failed":false}'
expect "$(api -X POST)" '{"started":true,"error":""}'
wait "$viewer_pid"
wait_for '[[ -x "$viewer" ]]'
wait_for_installer
check_installed
if [[ "$library" == *.dll ]]; then
    [[ ! -e "$old_viewer" ]]
else
    [[ "$old_viewer" -ef "$viewer" ]] # Version 1.1.0 opens it here after updating.
fi
echo "PASS: update from version 1.1.0"

for file in "$work/www/releases/download/v$new"/*.sha256; do
    printf '%064d  damaged\n' 0 > "$file"
done
touch "$plugin/old"
open_viewer "$viewer"
api >/dev/null
expect "$(api -X POST)" '{"started":true,"error":""}'
wait "$viewer_pid"
wait_for '[[ -e "$data/update/failed" ]]'
[[ -e "$plugin/old" && -x "$viewer" ]]
open_viewer "$viewer"
expect "$(api)" '{"version":"99.0.0","failed":true}'
expect "$(api)" '{"version":"99.0.0","failed":false}'
kill "$viewer_pid"
echo "PASS: failed update keeps the old version"
