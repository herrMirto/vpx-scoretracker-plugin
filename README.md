# VPX ScoreTracker

ScoreTracker is a Visual Pinball X plugin that saves the score of every game you
finish. Each table gets a `scores.json` file next to it, and the ScoreTracker
Viewer shows them all in one window.

## Which tables work

ScoreTracker reads the scores from the table's ROM using Tom Logic's
[pinball-memory-maps](https://github.com/tomlogic/pinball-memory-maps), which come
with VPX.

- **ROM tables (PinMAME):** saved when the ROM has a map. Most classic Williams,
  Bally, Stern and Data East games have one.
- **Stern Spike 2 (VPMU):** saved when you put a map for the ROM in the table's
  `pinmame/memmaps` folder.
- **Original tables without a ROM:** saved only if the table's script
  [reports the game](#original-tables).

Other tables play normally, but their games aren't saved.

## Install

You need VPX 10.9. Close it and run:

**macOS (Apple silicon) and Linux (x86-64)**

```sh
curl -fsSL https://raw.githubusercontent.com/herrmirto/vpx-scoretracker-plugin/main/install.sh | bash
```

**Windows (PowerShell)**

```powershell
& ([scriptblock]::Create((Invoke-RestMethod -UseBasicParsing -Uri 'https://raw.githubusercontent.com/herrmirto/vpx-scoretracker-plugin/main/install.ps1')))
```

This installs the plugin and the Viewer and turns the plugin on. When it finishes,
a message shows where the Viewer is. Run the command again to update; your scores are
kept.

If VPX's settings aren't in the default folder, end the command with
`| bash -s -- --vpx-prefs DIR` (on Windows, add `-VpxPrefs DIR`). You can also
[install from the ZIPs](https://vpinscoretracker.com/download#zips).

## Use

Play a game to the end and a short message confirms the score was saved. Closing the
table before game over saves nothing.

Open the Viewer to see your tables, best scores, recent games and each machine's own
high scores:

| System | Viewer |
| --- | --- |
| macOS | `~/Applications/ScoreTracker.app` (the Applications folder inside your home folder) |
| Linux | `~/.local/opt/scoretracker-viewer/scoretracker-viewer` |
| Windows | `%LOCALAPPDATA%\Programs\ScoreTracker\ScoreTracker.exe` |

It uses the tables folder set in VPX; to choose another, click **Folders**.

When there is a new version, the Viewer shows an **Update** button. It updates the Viewer and
the plugin together; close VPX first. If you installed from the ZIPs in other folders, the
button opens the download page instead.

### Online Sync

Turn on **Online Sync** in the Viewer to publish your scores on
[vpinscoretracker.com](https://vpinscoretracker.com). It is off by default, and there
is no sign-up: the website gives you a unique username, like `SilverFlipper42`, and you can add
your initials.

- When you turn it on, the Viewer sends the games not synced yet, after telling you how
  many there are. From then on, the plugin sends each game when it ends.
- Turn it off to play without sending anything. Those games are sent when you turn it on
  again; to leave one out, remove it first.
- Without internet nothing is lost: the games are sent the next time you open the table or
  the Viewer.
- What is sent: your initials, the table's file name, ROM, file hashes, and each game's scores,
  date and duration. Removing a game in the Viewer doesn't remove it from the website.

While it is off, your scores stay on your computer. To show table pictures, the Viewer looks up each
table's ROM and name on VPinPlay and loads the image from
[vpinmediadb](https://github.com/superhac/vpinmediadb).

In VPX's Plugin Settings you can turn off the message or keep all scores in one folder.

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
found. Scores can be larger than JavaScript's safe integer range. Online Sync adds
`"synced": true` to the games it sent, or `sync_error` with the reason when the website
refused one.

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

## License

ScoreTracker is free software under the [GPL, version 3 or later](LICENSE).
