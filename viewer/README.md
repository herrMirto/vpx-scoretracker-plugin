# ScoreTracker Desktop Viewer

The Viewer is a small native C++ application (a few MB) built from the same code
base as the plugin. It opens maximized, finds the VPX tables folder on its own and
shows every `scores.json` below it: local games, player scores and read-only
machine high scores from NVRAM. It does not install plugins, move VPX, sign games
or upload scores. Updates are manual ZIP replacements.

On first start it reads `[Frontend] TableFolders` from the current user's
`VPinballX.ini` and looks for the VPX installation in its usual places, so it
normally opens straight into the statistics. **Folders** in the Viewer changes
either location.

## How it is built

- `src/`: C++ backend. `Scores` discovers and validates histories and removes a
  game by its stable id, `Nvram` decodes PinMAME high scores through
  pinmame-nvram-maps, `Host` finds VPX, its INI and the maps, and `Server` is the
  loopback HTTP API used by the interface. `Platform_*` holds the native folder
  picker, "show in Finder/Explorer", window activation and maximizing.
- `../src/HistoryFile.*`: the OS history lock and atomic writes, shared with the
  plugin, so the Viewer and VPX never overwrite each other's changes.
- `../companion/`: the TypeScript/Vite interface, built into one HTML file and
  embedded in the executable.
- [webview](https://github.com/webview/webview) shows the interface with the
  system's web engine (WebKit on macOS, WebView2 on Windows, WebKitGTK on Linux);
  [cpp-httplib](https://github.com/yhirose/cpp-httplib) serves the API.
  `stage-dependencies.sh` downloads both, and the WebView2 SDK headers, at pinned,
  checksum-verified versions into the ignored `third-party/viewer/`.

## Development

Requires Node.js 24 or later (for the interface only), CMake 3.24+ and a C++20
compiler. On Linux, install `libgtk-3-dev` and `libwebkit2gtk-4.1-dev`.

```sh
bash viewer/build.sh
bash viewer/start.sh
```

The build stays in `build/viewer/`. `npm --prefix companion run dev` runs the
native API without a window next to Vite hot reload at http://127.0.0.1:1420,
with temporary settings.

## Packaging

```sh
bash viewer/build.sh
python3 scripts/package-viewer.py --platform macos-arm64 --build-dir build/viewer
```

CMake stages `scoretracker-viewer/ScoreTracker.app` on macOS and
`scoretracker-viewer/ScoreTracker/` (with `ScoreTracker.exe` on Windows or
`scoretracker-viewer` on Linux) elsewhere, the layout the installers expect.
macOS bundles are ad-hoc signed in CI. CI produces packages for macOS arm64,
Linux x64 and Windows x64. Windows packages are currently unsigned. Users need
WebKitGTK 4.1 on Linux and the WebView2 Runtime (part of Windows 10 and 11).

## Data and safety

History reads preserve player order and zero scores. Integers remain exact when
rewriting histories; JavaScript charts use numbers and can round values above
Number.MAX_SAFE_INTEGER. Deleting a game requires confirmation and its stable id,
and takes the same OS lock as the plugin. The scanner reports bad histories
separately, skips table resources and symlinks, and supports cancellation.

NVRAM and maps are read-only. Maps are resolved from per-table PinMAME data, the
configured PinMAME data folder or the VPX PinMAME plugin. Settings and logs stay
in the platform's local-data `ScoreTracker` directory, including settings saved
by earlier versions. The API binds to loopback with a random session token,
Host/Origin checks and a strict Content-Security-Policy. A second start brings
the open window to the front.

## Checks

```sh
ctest --test-dir build/viewer --output-on-failure
SCORETRACKER_VIEWER=build/viewer/scoretracker-viewer/ScoreTracker.app/Contents/MacOS/ScoreTracker npm --prefix companion test
python3 scripts/validate-project.py
```

`viewer-tests` covers scanning, validation, locked removal and NVRAM decoding;
set `SCORETRACKER_MAPS_ROOT` to an upstream pinball-memory-maps checkout to also
load representative maps. The npm tests drive the real executable's API.

## Service mode

For a read-only service on a cabinet, reachable from a browser:

```sh
build/viewer/scoretracker-viewer/ScoreTracker/scoretracker-viewer --service --listen 0.0.0.0:8080 --tables-root /path/to/Tables
```

`--maps-root PATH` and `--vpx-root PATH` set host-owned map locations. All
mutation endpoints are disabled in service mode. `--no-open --data-dir PATH`
starts the desktop API without a window and writes its session URL to
`PATH/session.url` (used by tests and `npm run dev`).
