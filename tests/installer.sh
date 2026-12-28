#!/usr/bin/env bash
# Installs the packages in DIST twice, from a local server into a temporary home.
# Usage: bash tests/installer.sh DIST
set -euo pipefail
export CI=1 # No window at the end.

root=$(cd "$(dirname "$0")/.." && pwd)
dist=$(cd "$1" && pwd)
version=$(tr -d '[:space:]' < "$root/VERSION")
port=8765
work=$(mktemp -d)
server=
cleanup() {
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
install() {
    if [[ "$library" == *.dll ]]; then
        sed "s#https://github.com/herrmirto/vpx-scoretracker-plugin#$url#" "$root/install.ps1" > "$work/install.ps1"
        APPDATA=$(cygpath -w "$work/home/roaming") LOCALAPPDATA=$(cygpath -w "$work/home/local") \
            powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(cygpath -w "$work/install.ps1")" -Version "$version"
    else
        sed "s#https://github.com/herrmirto/vpx-scoretracker-plugin#$url#" "$root/install.sh" > "$work/install.sh"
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
