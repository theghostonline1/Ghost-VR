# The log of a mod

One text file, started afresh each time the mod starts. `src/gv_modlog.h` writes it.

```
gvmod-log 1
mod example-vr 1.2.0
game PPSA38500 01.002.001
firmware 13.60
[    0.004] info: headset: 2000x2040 per eye, 63.0 mm between the eyes
[    0.212] ready: drawing 2000x2040 per eye at 90 Hz
[   10.212] info: gvr: stats 10.0s 90Hz refreshes 900 handed 900 again 0 never 0 late 0 qfull 0 err 0 gpu 3.1ms
[  841.550] error: output: start failed (0x8a720019)
[  902.118] closed: 80991 frames shown
```

- **The first four lines** say which mod, game and firmware it is. `-` for what isn't known.
- **A line per event**: seconds since the start, then `info`, `error`, `ready` or `closed`, a colon and the text.
- **`error`** is for what a player notices or what stops the mod. Name the step that failed and give its code.
- **`ready`** comes once, when the mod works. **`closed`** comes once, when the game ends. A log without `closed` was cut
  off: the game or the mod crashed.
- **Every 10 seconds at most** for numbers that repeat. `gvr_stats.h` makes that line.
- Write each line out at once, so a crash keeps what came before it.
- Nothing about the player: no account names, no paths with names, no list of their games.

For a payload mod, these lines in `ghostvr.json` are then all Ghost VR needs:

```json
"log": "/data/example/vr.txt",
"ready": "] ready",
"closed": "] closed"
```

With a player's yes, the last 64 KB of it reach you with their report.
