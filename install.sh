#!/usr/bin/env bash
set -euo pipefail

repo_url=https://github.com/herrmirto/vpx-scoretracker-plugin

fail() {
    printf 'ScoreTracker: %s\n' "$*" >&2
    exit 1
}

usage() {
    cat <<'HELP'
Usage: bash install.sh [--version VERSION] [--vpx-prefs DIR] [--vpx-ini FILE]

Install the ScoreTracker plugin and Viewer for the current user.
The default version is the latest published GitHub release.
Use --vpx-prefs for a custom VPX preferences folder and --vpx-ini for a custom INI.
Close VPX and ScoreTracker Viewer before installing.
HELP
}

version=
prefs=
ini=
while (( $# )); do
    case "$1" in
        -h|--help) usage; exit 0 ;;
        --version|--vpx-prefs|--vpx-ini)
            (( $# >= 2 )) && [[ -n "$2" ]] || fail "Missing value for $1."
            case "$1" in
                --version) version=$2 ;;
                --vpx-prefs) prefs=$2 ;;
                --vpx-ini) ini=$2 ;;
            esac
            shift 2
            ;;
        *) fail "Unknown option $1. See --help." ;;
    esac
done

case "$(uname -s):$(uname -m)" in
    Darwin:arm64)
        platform=macos-arm64
        prefs_root="$HOME/Library/Application Support/VPinballX"
        viewer_entry=ScoreTracker.app/Contents/MacOS/ScoreTracker
        library=plugin-scoretracker.dylib
        ;;
    Linux:x86_64)
        platform=linux-x64
        prefs_root="${XDG_DATA_HOME:-$HOME/.local/share}/VPinballX"
        viewer_entry=scoretracker-viewer
        library=plugin-scoretracker.so
        ;;
    *) fail 'Release archives are available for Apple silicon and Linux x86-64.' ;;
esac

command -v curl >/dev/null || fail 'Install curl and try again.'
if [[ "$platform" == macos-arm64 ]]; then
    command -v ditto >/dev/null && command -v shasum >/dev/null \
        || fail 'Install ditto and shasum and try again.'
else
    command -v unzip >/dev/null && command -v sha256sum >/dev/null \
        || fail 'Install unzip and sha256sum and try again.'
fi

if [[ -z "$prefs" ]]; then
    # Each VPX version has its own folder (10.8, 10.9...). Use the newest one.
    newest=-1
    for folder in "$prefs_root"/*; do
        [[ "${folder##*/}" =~ ^([0-9]+)\.([0-9]+)$ ]] || continue
        number=$((10#${BASH_REMATCH[1]} * 1000 + 10#${BASH_REMATCH[2]}))
        if [[ -d "$folder" && ( -f "$folder/VPinballX.ini" || -n "$ini" ) ]] && (( number > newest )); then
            prefs=$folder
            newest=$number
        fi
    done
    if [[ -z "$prefs" && ( -f "$prefs_root/VPinballX.ini" || ( -d "$prefs_root" && -n "$ini" ) ) ]]; then
        prefs=$prefs_root
    fi
fi
[[ -n "$prefs" && -d "$prefs" ]] || fail 'VPX preferences folder not found. Open VPX once or use --vpx-prefs.'
prefs=$(cd -- "$prefs" && pwd -P)
ini=${ini:-"$prefs/VPinballX.ini"}
[[ "$ini" == /* ]] || ini="$PWD/$ini"
[[ -f "$ini" && ! -L "$ini" ]] || fail "Use --vpx-ini to point to an existing VPX INI file: $ini"

if [[ -z "$version" ]]; then
    release=$(curl -fsSL -o /dev/null -w '%{url_effective}' "$repo_url/releases/latest") \
        || fail 'Could not resolve the latest GitHub release.'
    [[ "$release" == "$repo_url/releases/tag/"* ]] || fail 'Unexpected latest release URL.'
    version=${release##*/}
fi
tag="v${version#v}"
[[ "$tag" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || fail "Invalid release version: $version"
version=${tag#v}

temp=$(mktemp -d "${TMPDIR:-/tmp}/scoretracker-install.XXXXXX")
lock=
committed=0
count=0
stages=()
targets=()
installing=()
exists() { [[ -e "$1" || -L "$1" ]]; }

cleanup() {
    local status=$? index stage target
    trap - EXIT
    set +e
    for (( index=count - 1; index >= 0; index-- )); do
        stage=${stages[index]}
        target=${targets[index]}
        if (( ! committed )) && [[ "${installing[index]}" == yes ]] && ! exists "$stage/new"; then
            if ! mv "$target" "$stage/new"; then
                printf 'Could not roll back %s. Check %s.\n' "$target" "$stage" >&2
                continue
            fi
        fi
        if (( ! committed )) && exists "$stage/previous"; then
            if ! mv "$stage/previous" "$target"; then
                printf 'Could not restore %s. Backup: %s/previous\n' "$target" "$stage" >&2
                continue
            fi
        fi
        if exists "$stage/previous"; then
            printf 'Backup: %s/previous\n' "$stage"
        else
            rm -rf "$stage"
        fi
    done
    [[ -z "$lock" ]] || rmdir "$lock"
    rm -rf "$temp"
    exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

download() {
    local asset=$1 expected actual url
    url="$repo_url/releases/download/$tag/$asset"
    curl -fsSL "$url" -o "$temp/$asset" || fail "Could not download $asset for $tag."
    curl -fsSL "$url.sha256" -o "$temp/$asset.sha256" || fail "Missing checksum for $asset."
    expected=$(awk 'NR == 1 { print tolower($1) }' "$temp/$asset.sha256")
    [[ "$expected" =~ ^[0-9a-f]{64}$ ]] || fail "Invalid checksum for $asset."
    if [[ "$platform" == macos-arm64 ]]; then
        actual=$(shasum -a 256 < "$temp/$asset")
    else
        actual=$(sha256sum < "$temp/$asset")
    fi
    [[ "${actual%% *}" == "$expected" ]] || fail "SHA-256 mismatch for $asset."
}

asset="scoretracker-$version-$platform.zip"
printf 'Downloading ScoreTracker %s for %s...\n' "$version" "$platform"
download "$asset"

mkdir "$temp/files"
if [[ "$platform" == macos-arm64 ]]; then
    ditto -x -k "$temp/$asset" "$temp/files"
else
    unzip -q "$temp/$asset" -d "$temp/files"
fi
source="$temp/files/scoretracker"
[[ -f "$source/plugin.cfg" && -f "$source/$library" ]] || fail 'Invalid archive layout.'
[[ -x "$source/viewer/$viewer_entry" ]] || fail 'Invalid Viewer layout or executable permissions.'

plugin="$prefs/plugins/scoretracker"
mkdir -p "$prefs/plugins"
lock_path="$prefs/plugins/.scoretracker-install.lock"
mkdir "$lock_path" || fail "An installation may already be in progress. Check $lock_path."
lock=$lock_path

# Keep staged items and backups on the destination filesystem for atomic renames.
stage_item() {
    local target=$1
    mkdir -p "$2"
    stage=$(mktemp -d "$2/.scoretracker-install.XXXXXX")
    stages[count]=$stage
    targets[count]=$target
    installing[count]=no
    count=$((count + 1))
}

stage_item "$plugin" "$prefs/plugins"
if [[ "$platform" == macos-arm64 ]]; then
    ditto "$source" "$stage/new"
else
    cp -R "$source" "$stage/new"
fi

# The plugins folder is hard to reach, so the Viewer gets a shortcut.
if [[ "$platform" == macos-arm64 ]]; then
    shortcut="$HOME/Applications/ScoreTracker.app"
    stage_item "$shortcut" "$HOME/Applications"
    ln -s "$plugin/viewer/ScoreTracker.app" "$stage/new"
else
    shortcut="${XDG_DATA_HOME:-$HOME/.local/share}/applications/scoretracker.desktop"
    stage_item "$shortcut" "$(dirname "$shortcut")"
    command=$(printf '%s' "$plugin/viewer/$viewer_entry" | sed 's/[\\"`$]/\\&/g; s/\\/\\\\/g; s/%/%%/g')
    printf '%s\n' '[Desktop Entry]' 'Type=Application' 'Name=ScoreTracker' 'Comment=Your Visual Pinball X scores' \
        "Exec=\"$command\"" "Icon=$plugin/viewer/icon.png" 'Categories=Game;' > "$stage/new"
    # Up to version 1.1.0 the Viewer was here, and that version opens it here after updating.
    old_viewer="$HOME/.local/opt/scoretracker-viewer"
    if exists "$old_viewer"; then
        stage_item "$old_viewer" "$HOME/.local/opt"
        ln -s "$plugin/viewer" "$stage/new"
    fi
fi

stage_item "$ini" "$(dirname "$ini")"
cp -p "$ini" "$stage/new"
LC_ALL=C awk '
    function enable() { if (in_plugin && !has_enable) print "Enable = 1" ending }
    {
        line = $0
        sub(/\r$/, "", line)
        if (NR == 1) {
            ending = ($0 ~ /\r$/ ? "\r" : "")
            sub(/^\357\273\277/, "", line)
        }
        key = tolower(line)
        if (key ~ /^[ \t]*\[/) {
            enable()
            in_plugin = key ~ /^[ \t]*\[[ \t]*plugin\.scoretracker[ \t]*\][^];]*(;.*)?$/
            if (in_plugin) found = 1
            has_enable = 0
        }
        if (in_plugin && match(key, /^[ \t]*enable[ \t]*=[ \t]*/)) {
            prefix = substr($0, 1, RLENGTH)
            value = substr(line, RLENGTH + 1)
            eol = ($0 ~ /\r$/ ? "\r" : "")
            if (match(value, /;.*/)) print substr(value, RSTART) eol
            print prefix "1" eol
            has_enable = 1
        } else {
            print $0
        }
    }
    END {
        enable()
        if (!found) {
            if (NR) print ending
            print "[Plugin.ScoreTracker]" ending
            print "Enable = 1" ending
        }
    }
' "$ini" > "$stage/new"

for (( index=0; index<count; index++ )); do
    stage=${stages[index]}
    target=${targets[index]}
    if [[ -L "$stage/new" ]]; then
        if [[ -L "$target" && "$(readlink "$target")" == "$(readlink "$stage/new")" ]]; then
            continue
        fi
    elif [[ -f "$stage/new" && ! -L "$target" ]] && cmp -s "$target" "$stage/new"; then
        continue
    fi
    if exists "$target"; then
        mv "$target" "$stage/previous"
    fi
    installing[index]=yes
    mv "$stage/new" "$target"
done
committed=1

printf 'Plugin: %s\nVPX INI: %s\nViewer: %s\n' "$plugin" "$ini" "$shortcut"
if [[ "$platform" == macos-arm64 ]]; then
    printf 'Open the Viewer with: open %q\n' "$shortcut"
    place="in the Applications folder of your home folder:
$shortcut"
else
    printf 'Open the Viewer with: %q\n' "$plugin/viewer/$viewer_entry"
    place='in your applications menu: ScoreTracker'
fi

# Show where the Viewer is.
show_viewer() {
    local message
    message="ScoreTracker $version is installed.

The Viewer, which shows your scores, is $place"
    if [[ "$platform" == macos-arm64 ]]; then
        osascript -e 'on run argv
            display dialog (item 1 of argv) with title "ScoreTracker" buttons {"OK"} default button 1 with icon note
        end run' "$message"
    elif command -v zenity >/dev/null; then
        zenity --info --no-markup --title ScoreTracker --text "$message"
    elif command -v kdialog >/dev/null; then
        kdialog --title ScoreTracker --msgbox "$message"
    fi
}
if [[ -z "${CI:-}${SSH_CONNECTION:-}" ]] \
    && [[ "$platform" == macos-arm64 || -n "${DISPLAY:-}${WAYLAND_DISPLAY:-}" ]]; then
    show_viewer </dev/null >/dev/null 2>&1 &
fi
