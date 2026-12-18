# VPX ScoreTracker

A standalone VPX plugin that writes completed games to readable `scores.json`,
plus a small desktop Viewer for those files. The plugin runs independently of
the Viewer. No PinMAME patch, separate PinMAME build, ROM path, signing key or
upload service is required.

## Install from the command line

Close VPX and ScoreTracker Viewer before running the installer. Open VPX once
first so it creates its preferences file. The installer uses the latest
published GitHub release, validates the SHA-256 of both ZIPs, enables
ScoreTracker in the VPX INI, and prints the command to open the Viewer.
It installs for your user, keeps backups of the files it replaces, and preserves
existing score histories.

**macOS (Apple silicon) and Linux (x86-64)**

```sh
curl -fsSL https://raw.githubusercontent.com/herrmirto/vpx-scoretracker-plugin/main/install.sh | bash
```

On Linux, the installer requires `curl`, `unzip` and `sha256sum`.

**Windows (x64, PowerShell)**

```powershell
& ([scriptblock]::Create((Invoke-RestMethod -UseBasicParsing -Uri 'https://raw.githubusercontent.com/herrmirto/vpx-scoretracker-plugin/main/install.ps1')))
```

You can also download and run [install.sh](install.sh) or [install.ps1](install.ps1)
locally. Use `--version` or `-Version` to select a published tag such as `v0.1.25`.
For a custom VPX installation, pass `--vpx-prefs` or `-VpxPrefs` with the directory
that should contain the `plugins` folder. If VPX uses a separate INI file, pass
`--vpx-ini` or `-VpxIni` too.

VPX checks its application plugins directory before its user plugins directory.
If you previously installed ScoreTracker directly next to VPX or in the macOS
VPX app bundle, remove that copy so VPX loads the new user installation.

## Plugin

Extract the plugin ZIP into the existing VPX plugins directory and enable it:

```ini
[Plugin.ScoreTracker]
Enable = 1
Notifications = 1
```

The [example history](examples/completed-game.json) shows the `games` list.
Each new game has a stable `id`, table filename, ROM identifier (null for an
original table), timestamps, duration in milliseconds and ordered player scores.
SHA-256 fields identify the VPX file and, when found, the ROM ZIP.
Zero points are valid. Scores use signed 64-bit integers. Readers in JavaScript
need integer-preserving handling above Number.MAX_SAFE_INTEGER.

## Viewer

See [Viewer build and use](viewer/README.md). The Viewer reads the same format,
displays local history and reads optional machine high scores from host-owned
NVRAM/maps. It does not install the plugin or upload scores.

## Repository

- `src/`: plugin capture, script integration and durable JSON writer.
- `examples/`, `docs/`: current format and capture contract.
- `viewer/`: native C++ desktop Viewer (webview window, loopback API, NVRAM decoders).
- `companion/`: the Viewer's TypeScript interface, embedded in the executable.
- `platforms/`: public VPX SDK staging for supported build targets.
- `scripts/`, `tests/`, `.github/`: validation, packaging, tests and CI.
- `pages/`: GitHub Pages downloads, installation instructions and Viewer screenshots.
- `third-party/`: SDK staging instructions; generated headers are ignored.

Generated output belongs in `build/`, `dist/` and `companion/dist/`. No profiling tools,
ROMs, PinMAME patches, collector sites or signing experiments are part of this tree.

## Build and verify

```sh
bash build-standalone.sh --no-install /path/to/vpinball
ctest --test-dir build --output-on-failure
python3 tests/run-capture.py --sanitize
python3 scripts/validate-project.py
bash viewer/build.sh
npm --prefix companion test
npm --prefix companion run test:desktop
```

The plugin build uses the supplied VPX checkout's SDK and never installs anything.
`third-party/include/revisions.txt` records that checkout's commit. Build the Viewer
separately; neither build changes the VPX installation. Packaging uses
`scripts/package-plugin.py` and `scripts/package-viewer.py`.

`validate-project.py` is an optional source consistency check, not a build tool.
CI runs it once on Linux, alongside a separate Bash syntax check. Each platform
then compiles the plugin, runs capture/storage and Viewer unit/API tests, and
packages its own binaries. Window tests run locally, not in CI. Windows uses
MSVC x64 and produces unsigned portable ZIPs.
