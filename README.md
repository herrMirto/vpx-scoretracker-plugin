# VPX ScoreTracker

ScoreTracker is a Visual Pinball X plugin that saves the score of every game you
finish. The ScoreTracker Viewer, an app inside the plugin's folder, shows them all in one window.

Everything for players is at **[vpinscoretracker.com](https://vpinscoretracker.com)**:

- [Download and install](https://vpinscoretracker.com/download)
- [How it works](https://vpinscoretracker.com/how-it-works): the Viewer, Online Sync and competitions
- [Which tables work](https://vpinscoretracker.com/about)

## The scores.json file

The scores of each table are saved in a `scores.json` file next to it.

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
| `pages/` | Sends the old GitHub page to the website |

## Credits

Memory maps by Tom Logic's [pinball-memory-maps](https://github.com/tomlogic/pinball-memory-maps).
VPX integration follows [jsm174/vpx-sample-plugin](https://github.com/jsm174/vpx-sample-plugin).

## License

ScoreTracker is free software under the [GPL, version 3 or later](LICENSE).
