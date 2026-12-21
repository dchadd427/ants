# Mid-match bot takeover

A dedicated server can let a computer player take over the seat of a person who leaves a running match for good, so the match goes on with the same number of sides instead of losing one. The standalone CLI defaults to **off**. The production stack, workers and Electron dev stack pass `--bot-takeover medium`. The GitHub issue is #12.

## Turning it on

| Where | What | Effect |
|---|---|---|
| `ants_server --bot-takeover off\|easy\|medium\|hard` | default `off` | The server's rooms (demo rooms, lobby rooms and the rooms of `POST /rooms` that do not say otherwise) take departing seats over with a standard bot of that level. Any other word stops the server with status 2. The startup log says which. |
| `"bot_takeover"` in `POST /rooms` ([`SERVER.md`](SERVER.md#the-room-specification)) | default: the server's setting | `false` turns it off for the room, `true` turns it on at the server's level (Medium when the server has none), and `"easy"`, `"medium"` or `"hard"` turns it on at that level. Anything else is a 400 that names the key. |

## When a bot takes a seat over

A seat is taken over only at the moment the room would otherwise seal its **Drop**, that is when its person is gone for good:

- the person leaves the match (the Leave of the game, or the quit dialog's Yes while more than one other side is left, which is a drop-out and not a forfeit);
- the room drops the seat for lag (60 s behind, or 30 s with no turn run) or for offences;
- the seat was held for a lost connection, and a successful replacement vote, the cap on the pauses or the countdown hold ([`MATCH_COUNTDOWN.md`](MATCH_COUNTDOWN.md#how-long-a-seat-can-hold-the-countdown)) gives it up.

A bot does **not** take over:

- a seat whose connection is only lost while the room holds it. The match pauses and the person may still come back with their key, as always ([`SERVER.md`](SERVER.md#reconnect)). Only when the hold ends with a drop does the bot sit down. From then on the person's key is refused (`Dropped`), like a dropped seat's.
- a **forfeit** (the `Quit` command), or a seat dropped because its state differed from the referee's. Both are sealed as a Quit and keep their meaning.
- the **last person** in the room. When nobody else is present or held, the seat is dropped as before and the room ends "everybody left", so a room of bots alone never runs on.
- a seat in a match with **Fog of War**: bots and fog never mix.
- a match that is over, a bots-only room, a bot's seat, or a seat already taken over.

Watchers are not seats. A Hello for a running room without a key is refused (`MatchRunning`), and the live board reads the recording, so nothing a watcher does can start a takeover.

Two seats that go in the same pass are both taken over, each with its own bot and notice. A seat that goes in the countdown before the first turn is taken over too, and its bot plays from the first turn.

## What the players see

Every player in the room gets one chat line from the room itself (a Chat whose sender is the room, 255, the same way the room already sends its notices): **"Bot (Medium) took over Bob (Red)"**. The desktop and browser game show it in the chat log as from "Server" and as a status line on the HUD. An older game ignores a chat line from a sender that is not a seat, so it misses the line but plays on correctly.

The resume countdown says **Bob replaced by Bot (Medium)**. The HUD, match messages and scorecard show **(Bot) Bob**. The seat keeps its person's name, its color, its ants, its team and its score. It is not "dropped out of the game": no "%s dropped out" line is written, its alliance holds and the match is not decided by the departure.

## Determinism and replays

In an eligible room, the [BotVote hint](NETWORK_PORT.md) enables separate **Continue Without Bot** and **Continue With Bot** choices on the disconnect card. Continue Without Bot drops the seat and can end a 1v1. Pick Easy, Medium (initially selected) or Hard before pressing Continue With Bot. Replacement votes count together. The most popular explicit difficulty wins, with Medium breaking ties. If nobody specifies a level, the room setting applies, as it does for automatic takeovers. Each choice needs its own majority. **Keep Waiting** withdraws either vote. **Quit** opens a confirmation dialog. Older clients still vote for the room default.

- The room's referee runs the match on its own engine, and every game runs exactly the turns the referee's session seals. The bot looks at the referee's engine, which *is* the match at that turn, so there is nothing to catch up.
- The bot's commands enter the same sequencer as every bot's and every person's (`Room::BotSink` → `HostSession::submit_bot`), carrying the seat's number. The session marks the seat as a bot seat and acknowledges its turns itself, so the room never waits for the person again.
- What the games, the recorder and a replay run is the turn stream and nothing else. The replay of a match with a takeover has no Drop for that seat and the bot's commands under the seat's number, and it plays to the same final state hash as the referee. Its outcome does not mark the seat as dropped (`dropped_mask`), so the match history does not count the person as "left".

When the room is off, `HostSession` has no takeover hook and seals the Drop exactly as before.

## The room's status

These keys are additions, present only in a room with takeover on (a lobby that ignores them works as before):

| Key | Meaning |
|---|---|
| `bot_takeover` | The default level of takeover bots: `"easy"`, `"medium"` or `"hard"`. |
| `taken_over_seats` | The seats a bot took over, e.g. `[1]`. These are counted apart from the seats that were dropped (`drops_by_vote`, `drops_by_cap` and the others count a takeover that followed a vote or the cap as before). |
| `bots[].takeover` | `true` on the row of a bot that took a seat over (absent on the room's own bots and the fill's). |

The server's log has one line per takeover: the room, the seat, the level and the turn. It never includes a name or a key.

## Rematch, restart records and history

- **Rematch** (lobby rooms): a person whose seat a bot took over gets no return affinity in the reopened lobby (their color reopens as `Open` without key or leadership-order restoration), while players who finished the match keep return affinity for their preferred color and leadership order.
- **Restart record**: a restart record holds the turns and the room's bots from the start and cannot say that a seat became a bot's, so the room stops keeping it when the first seat is taken over. The record's `note` says why, and a restart of the server ends that match instead of bringing it back with the seat held for the person.
- **History**: the seat keeps its person's name and is not "left".

## Where it lives

| File | Part |
|---|---|
| `include/ants_net/session.hpp`, `src/ants_net/session.cpp` | `HostSession::set_on_take_over`, `take_over` (called from `announce_drop`, the one place every permanent drop goes through), `taken_over_seats` and `notice` (a chat line from the room). Seatless sessions only, so a LAN host never takes seats over. |
| `include/ants_server/room.hpp`, `src/ants_server/room.cpp`, `src/ants_server/room_takeover.cpp` | `RoomSpec::bot_takeover` and `takeover_level`; `Room::want_take_over` (the rules above), `seat_takeovers` (seats the bot after the session's pass, sends the notice, writes the log line, stops the restart record) and `seat_match_bot`; the status and the rematch. |
| `src/ants_server/main.cpp`, `room_manager.*`, `control.cpp` | `--bot-takeover`, `ServerLimits`, `default_spec`, the `"bot_takeover"` key and the status JSON. |
| `src/ants_app/application_menu.cpp` | The game shows the room's chat line in the chat log and on the HUD. |

## Tests

`tests/test_server/test_server_takeover.cpp` (run by `test_server`):

| Test | What it checks |
|---|---|
| S3.380 | Off by default: a person who leaves is dropped, the match ends as before, no notice, no status keys. With fog, a room with takeover on still drops the seat. |
| S3.381 | On (Hard, replays kept): Bob leaves, his seat is taken over, one notice "Bot (Medium) took over Bob (Red)", the bot plays (decisions, no state drop), every game ends on the referee's hash, and the kept replay has no Drop, has the bot's commands under seat 1, plays to the same hash and does not mark the seat dropped. |
| S3.382 | Reconnect: a person who comes back before the vote gets their seat back and no bot sits down. Otherwise the vote drops the seat, a bot takes it over, the key is then refused (`Dropped`) and the match ends in sync. |
| S3.383 | Two seats leaving in the same pass get two bots and two notices. The last person to leave ends the room "everybody left"; it stops running and is forgotten after `keep_seconds`. |
| S3.384 | A watcher refused at the door triggers nothing; a seat that leaves in the countdown before the first turn is taken over and the match runs in sync. |
| S3.385 | Lobby rematch: the person whose seat was taken over gets no return affinity (key/order restoration) in the reopened lobby. |
| S3.386 | The `"bot_takeover"` key (`true`, `false`, a level, omitted, bad values) and the server default. |
