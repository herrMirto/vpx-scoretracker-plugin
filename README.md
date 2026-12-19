# VPX ScoreTracker

ScoreTracker is a Visual Pinball X plugin that saves the score of every game you
finish. Each table gets a `scores.json` file next to it, and the ScoreTracker
Viewer shows all of them in one window.

## Which tables work

ScoreTracker reads the game while you play: when it starts, how many players there
are, which ball is in play and the final scores. It gets this from the table's ROM
through a memory map from Tom Logic's
[pinball-memory-maps](https://github.com/tomlogic/pinball-memory-maps), which comes
with VPX's PinMAME.

- **ROM tables (PinMAME):** saved automatically when the ROM has a map. Most
  classic Williams, Bally, Stern and Data East games have one.
- **Stern Spike 2 (VPMU):** also saved, as long as the ROM has a map. Put the map in
  the table's `pinmame/memmaps` folder.
- **Original tables without a ROM:** saved only if the table's script reports the
  game to ScoreTracker (see [examples/table-recorder.vbs](examples/table-recorder.vbs)).

A table without a map still plays normally. Its games just aren't saved.

## Install

Open VPX once, then close VPX and the Viewer, and run:

**macOS (Apple silicon) and Linux (x86-64)**

```sh
curl -fsSL https://raw.githubusercontent.com/herrmirto/vpx-scoretracker-plugin/main/install.sh | bash
```

**Windows (PowerShell)**

```powershell
& ([scriptblock]::Create((Invoke-RestMethod -UseBasicParsing -Uri 'https://raw.githubusercontent.com/herrmirto/vpx-scoretracker-plugin/main/install.ps1')))
```

The installer downloads the latest release, installs the plugin and the Viewer for
your user and turns the plugin on. Your existing scores are kept.

To install by hand, download the plugin ZIP from the
[releases](https://github.com/herrMirto/vpx-scoretracker-plugin/releases), put its
`scoretracker` folder in VPX's `plugins` folder and turn on ScoreTracker in VPX's
Plugin Settings.

## Use

Play a game to the end. A short message confirms the score was saved, and the
game appears in the table's `scores.json`. Closing a table in the middle of a game
saves nothing.

Open **ScoreTracker** (the Viewer) to see every table, your best scores, recent
games and the machine's own high scores. It finds your tables folder by itself;
**Folders** changes it.

In VPX's Plugin Settings you can turn off the save message or choose one folder for
all `scores.json` files.

## If a game isn't saved

Look for `ScoreTracker` in VPX's log (`vpinball.log`):

- `Native game started` but no `Completed score saved`: the game didn't reach game
  over, or the table was closed first.
- No `Native game started`: the ROM has no map, or the plugin isn't turned on.

## For developers

```sh
bash build-standalone.sh --no-install /path/to/vpinball
ctest --test-dir build --output-on-failure
bash viewer/build.sh
```

- [docs/CAPTURE-CONTRACT.md](docs/CAPTURE-CONTRACT.md): exactly when a game counts
  as finished.
- [examples/completed-game.json](examples/completed-game.json): the `scores.json`
  format.
- [viewer/README.md](viewer/README.md): building the Viewer.

## Credits

Memory maps by Tom Logic's [pinball-memory-maps](https://github.com/tomlogic/pinball-memory-maps).
VPX integration follows [jsm174/vpx-sample-plugin](https://github.com/jsm174/vpx-sample-plugin).
