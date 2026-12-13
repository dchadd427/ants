# Load test of the game server

`ants_load` (`tools/ants_load.cpp`) runs many matches at once against a test copy of `ants_server`, the way real players would. It reports whether the server keeps up with the game's turns. Every match plays 20 ticks a second. The server runs every room on one thread ([`SERVER.md`](SERVER.md), the slow-pass log line), so one pass of that loop that runs over 50 ms holds back every match at once. This tool measures how many matches it takes to get there.

## What a client does

Each player is a real client over a real connection, built from the same parts the game uses. A `ClientLobby` makes or joins the room, and a `ClientSession` plays the lock-step match on the player's own copy of the game, sending the same state hashes the server's referee checks. The first player's Hello carries a create block, so every room is a demo room ([`SERVER.md`](SERVER.md), "Demo rooms"). Once every player has joined, the leader presses START, and bots of the `--fill` level take the empty seats of four. Each player then sends a move or a hatch order at a person's pace (`--orders-per-minute`, 40 by default). Rooms open evenly over `--ramp-seconds`, and a room whose match ends is replaced, so `--rooms` matches keep playing until `--minutes` is up.

## Running it

The target must be a test server, never the live site. Start it with demo rooms (at most 255), and with no limits per address, because every client comes from one machine:

```
cmake --build build --target ants_server ants_load
./build/src/ants_server/ants_server --maps Original-Ants/Maps --port 4101 --demo-rooms 255 --demo-map TREASURE.LVL \
    --demo-maps TINY.LVL,SMALL.LVL,MEDIUM.LVL,GAUNTLET.LVL,TREASURE.LVL,ISLANDS.LVL --demo-lobbies 0 --no-address-limits \
    --start-countdown-seconds 0 --log-mb 1 --results-dir /tmp/load-results --replay-demo
./build/ants_load --server tcp://127.0.0.1:4101 --rooms 100 --people 2 --fill medium --minutes 3
```

- `--server wss://HOST/ws` goes through a staging copy's nginx instead of the plain game port. The staging server still needs `--no-address-limits`.
- `--log-mb 1` keeps 255 rooms inside the 256 MiB that all the turn logs share.
- One `ants_load` process runs every client's copy of the game on one thread. Above about 70 matches per process, its own slowest pass (printed on every line) passes 50 ms, and its numbers then measure the tool, not the server. Split a large load over several processes: each one draws its own room codes, so they never meet in a room.
- `./build/ants_load --selftest --server-binary ./build/src/ants_server/ants_server` (suite 2.19.28) starts a server on a free port, plays two matches for 20 seconds, and fails unless both begin and keep the turn.

## Reading the report

Every `--report-every` seconds there is one line:

- **rooms**: matches playing, and rooms still joining.
- **ticks/s**: the average and the lowest across the playing rooms; 20 is on time.
- **worst wait for a tick**: the longest gap one room's first player saw between two ticks. About 50 ms is normal, and a few hundred milliseconds is a hiccup players feel.
- **stalls >250 ms**: how many such gaps so far.

The server's own log lists its slow passes and which part took the time ([`SERVER.md`](SERVER.md)). Watch the server's CPU and memory with `top`, or read them from `/proc/<pid>/stat` and `/proc/<pid>/status`.

The exit status is 0 when every room played and no tick waited a whole second, and 1 otherwise.

## First results

Measured on 2026-12-10 on a 4-vCPU cloud machine. The server was a Release build with replays and restart records on, as in production. Every match had 2 players and 2 bots on TREASURE.LVL, and the load ran in three `ants_load` processes on the same machine. The server's CPU is the share of one core over the whole run.

| Matches at once | Bots | Server CPU | Server memory | Slowest wait for a tick | Waits over 250 ms |
| --- | --- | --- | --- | --- | --- |
| 50 | Medium | 20% | 62 MB | 72 ms | 0 |
| 100 | Medium | 36% | 114 MB | not recorded | not recorded |
| 200 | Medium | 64% | 215 MB | 206 ms | 0 |
| 252 | Medium | 73% | 267 MB | 303 ms | 16 |
| 200 | Hard | 81% | 247 MB | 349 ms | 89 |

Two findings:

- **Most of the CPU goes to overhead, not the game.** The game and its bots alone (`bot_arena`, [`BOTS.md`](../BOTS.md)) take about 45 µs a turn for such a match, which is under 1% of a core per 10 matches. The server spends about four times that in total, on its connections, the restart records and the rest of the loop.
- **The disk can stall the loop.** Each room syncs its restart record to disk once a second, on the main thread, and single syncs took up to 37 ms here (the `flush` part of the slow-pass line).

On that machine, the limit for players who notice nothing is about 200 matches at once with Medium bots, and fewer with Hard bots. A slower VPS core lowers both.
