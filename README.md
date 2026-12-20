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
  game to ScoreTracker (see [Original tables](#original-tables)).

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

Options: `--version 0.1.26` installs a given release, `--vpx-prefs DIR` and
`--vpx-ini FILE` point to a VPX preferences folder or INI that isn't the default
(`-Version`, `-VpxPrefs`, `-VpxIni` on Windows).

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
**Folders** changes it. For the table pictures it looks up each table's ROM and
name on VPinPlay and loads the wheel image from
[vpinmediadb](https://github.com/superhac/vpinmediadb); your scores stay on your
computer.

In VPX's Plugin Settings you can turn off the save message or choose one folder for
all `scores.json` files.

## If a game isn't saved

Look for `ScoreTracker` in VPX's log (`vpinball.log`):

- `Native game started` but no `Completed score saved`: the game didn't reach game
  over, or the table was closed first.
- No `Native game started`: the ROM has no map, or the plugin isn't turned on.

## The scores.json file

```json
{
  "games": [
    {
      "id": "6615beb25dc34fea8c67e786b03ac740",
      "table": "Attack From Mars.vpx",
      "rom": "afm_113b",
      "vpx_hash": "<SHA-256 of the .vpx>",
      "rom_hash": "<SHA-256 of the ROM ZIP>",
      "started_at": "2026-11-17T19:37:00.000Z",
      "ended_at": "2026-11-17T19:42:10.125Z",
      "duration_ms": 310125,
      "scores": [
        { "player": 1, "score": 12345678 },
        { "player": 2, "score": 0 }
      ]
    }
  ]
}
```

`rom` is `null` for an original table, and a hash is `null` when the file wasn't
found. Scores can be larger than JavaScript's safe integer range.

## Original tables

A table without a ROM can report its games from its script:

```vbscript
Dim ScoreRecorder : Set ScoreRecorder = CreateObject("ScoreTracker.Recorder")

' When a game starts:
ScoreRecorder.BeginGame 1
' When a player is added during ball 1:
ScoreRecorder.SetPlayerCount 2
' At game over, after the last bonus, one call per player:
ScoreRecorder.SetPlayerScore 1, CStr(Score(1))
ScoreRecorder.SetPlayerScore 2, CStr(Score(2))
ScoreRecorder.CompleteGame
' If the game is restarted or cancelled instead:
ScoreRecorder.AbortGame
```

Pass scores as strings so large scores keep every digit.

## For developers

```sh
bash build-standalone.sh /path/to/vpinball   # plugin, in build/scoretracker
ctest --test-dir build --output-on-failure
bash viewer/build.sh                         # Viewer, in build/viewer
```

The path to a vpinball checkout is optional; without it the VPX SDK headers are
downloaded at the revision pinned in `scripts/stage-sdk.sh`.

| Folder | What's in it |
| --- | --- |
| `src/` | The plugin |
| `viewer/` | The Viewer app (C++) |
| `companion/` | The Viewer's interface (TypeScript), built into the app |
| `tests/` | Plugin tests |
| `scripts/` | SDK staging, version and packaging scripts |
| `pages/` | The download page |

## Credits

Memory maps by Tom Logic's [pinball-memory-maps](https://github.com/tomlogic/pinball-memory-maps).
VPX integration follows [jsm174/vpx-sample-plugin](https://github.com/jsm174/vpx-sample-plugin).
