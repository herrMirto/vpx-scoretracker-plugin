# ScoreTracker Viewer

The desktop app that shows every `scores.json` under your tables folder. It only
changes a file when you delete a game, or to mark the games sent by Online Sync.

## Build

Needs CMake 3.24+, a C++20 compiler and Node.js 24+ (for the interface). On Linux,
also `libgtk-3-dev` and `libwebkit2gtk-4.1-dev`.

```sh
bash viewer/build.sh
open build/viewer/scoretracker-viewer/ScoreTracker.app   # macOS
```

The code is in `src/` (C++), the interface in `../companion/`. It uses
[webview](https://github.com/webview/webview) for the window and
[cpp-httplib](https://github.com/yhirose/cpp-httplib) for its local API;
`stage-dependencies.sh` downloads both at pinned versions.

## Package

The Viewer is released inside the plugin's folder, in one ZIP:

```sh
python3 scripts/package.py --platform macos-arm64 --build-dir build/viewer
```

Linux needs WebKitGTK 4.1; Windows needs the WebView2 Runtime (part of Windows 10
and 11).

## Test

```sh
ctest --test-dir build/viewer --output-on-failure
SCORETRACKER_VIEWER=build/viewer/scoretracker-viewer/ScoreTracker.app/Contents/MacOS/ScoreTracker npm --prefix companion test
```

Set `SCORETRACKER_MAPS_ROOT` to a
[pinball-memory-maps](https://github.com/tomlogic/pinball-memory-maps) checkout to
also test real maps.

Set `SCORETRACKER_SITE` (for example `http://localhost:8787`) to make the plugin and the
Viewer send scores to a local copy of the website.

Set `SCORETRACKER_UPDATES` to a server with the paths `/releases/latest` and `/v1.0.1/install.sh`
(or `install.ps1`) to test an update without publishing it. The log is in
`update/update.log`, in the Viewer's data folder.

## Service mode

To show the scores in a browser, for example on a cabinet (read-only):

```sh
build/viewer/scoretracker-viewer/scoretracker-viewer --service --listen 0.0.0.0:8080 --tables-root /path/to/Tables
```
