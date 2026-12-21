# Ready up: the people of a room say that they are ready, and the host starts

A room of the front page (Play in the browser) does not start until every person in it who is not the host has said that they are ready. It is the lobby's rule (network protocol 27, [`NETWORK_PORT.md`](NETWORK_PORT.md#protocol-27-ready_upmd)), kept by the server: the page only shows it, and a START that the page sent too early is refused by the server all the same.

## The rules

| Who | Ready |
|---|---|
| A person in the room who is not the host | Says it with the big button, which is their **READY** (a switch: pressed is ready), and takes it back with the same button. Their mark shows on every screen as **Ready** or **Not ready**. |
| The host | Does not ready. Pressing START is the host's Ready, and the host's card shows **Ready** by itself. |
| A computer player | Is always ready (the mark says so, and nobody waits for it). |
| A person already connected as a game | Needs none: the game is open. |

- **START** of the host is off until every person who has to say it has. Under it the room says whose Ready it waits for ("Waiting for Wren to ready up", "Waiting for 3 players to ready up") and, when all have said it, "Everyone is ready." A guest sees the big button as READY (pressed once they have said it) and, under it, who starts the match; a guest whom nothing asks (a game of the desktop) sees it off, "Waiting for <host>".
- **The marks stay when the host changes things.** A new map, another game type, Fog of War, a computer player in a color, the teams, a color moved or swapped (the mark goes with the person): nobody has to say it again.
- **The marks go** when a person's link ends (a person who drops is not ready, and says it again after coming back, also after reloading the page), when a person comes to lead the room (the next host starts with no mark: the host does not ready), and for a person who is removed or leaves. A START that waits for the games to open keeps them.
- A room with no person to wait for (the host alone, or with computer players) starts at once, as before.
- **3+ player Free-For-All reminder (`#ffaConfirmOverlay`):** When the host clicks **START GAME** in a room with 3 or more occupied seats (humans + bots) where no two occupied seats share a team (`AntsLobbyTeams.shouldPromptNoTeamsFfaStart`), a confirmation dialog asks *"No teams are set — this match will start as Free-For-All. Are you sure?"* with **Start Free-For-All** (proceeds immediately), **Set Teams First** (expands and highlights `#lobbyTeamsToggle` / `#customTeamsBar`), and a **Don't ask again** checkbox persisted under `ants_skip_ffa_start_confirm_v1` in `localStorage` (skipped automatically for 1v1 matches or whenever any team pairing is set).

Native 3D Match Setup keeps a guest connected as a lobby page until START. **Ready Up** and **Ready (Click to Unready)** send the same request as the web and Electron buttons. The button and badges follow the server’s room updates. When START arrives, the game takes over the same seat. A cancelled start returns the guest to setup to ready up again.

## The nudge (desktop and web page)

When the host presses START while someone who must say Ready has not, the page does three things (no new message type and no server change; it is the room's ordinary chat line):

- **The host** is told who is awaited (`Waiting for Wren, Sam to Ready up.`, with `They have been nudged.`), and the Not ready marks of those people pulse for a few seconds.
- **The room chat** displays one polite system notice (`kind: 'sys'`), `@<Name>, click Ready Up, please.` (`@Wren and @Oak, click Ready Up, please.` for two; `@Wren, @Oak, and @Pine, click Ready Up, please.` for three), intercepted from the leader's `[READY?] ` wire line (printable ASCII, at most 100 characters; long lists end in `+N more`) so no `[READY?]` tag or host player chat bubble is shown. Room chat highlights each mention and marks the local player's row when addressed. Names keep spaces and omit a trailing `(Guest)`. The host's page sends at most one every 8 seconds; the room chat's own flood limit stands behind that.
- **Each unready person's page** shows a banner (`@<Name>, click Ready Up, please.`), plays the invite chime, asks the desktop for attention and pulses its READY UP button for a few seconds (a steady outline for people who ask for less motion). The line counts only when it starts with the tag and comes from the room's current leader (`ev.sender === r.leader`); a line from anyone else is plain chat. A page shows at most one banner every 4 seconds.

READY UP is the one call to action until a person is ready (a labelled switch: `aria-pressed`, `READY UP` then `READY ✓`, with a title that says `Click to cancel`). The rules live in `electron-client/src/lobby_teams.js` (`formatReadyNudgeNotice`, `buildReadyNudgeText`, `parseReadyNudge`, `isReadyNudgeText`, `canSendReadyNudge`, `shouldShowReadyNudge`) and are tested by `electron-client/tests/lobby_ready_nudge.test.js`.

## The network

- **The message `Ready`** (type 41, client to server): the type and one byte, 0 or 1. It is heard from a person of an open lobby room, who is a lobby page, who does not lead, while the room's START does not wait. Anything else is ignored and counted (the first 16 per connection are free, each one after those is a violation); a message that is not exactly two bytes, or says more than 1, is a violation. It has a budget of its own (a burst of 3, then one a second, like the visibility's: `include/ants_net/flood.hpp`) and counts as use of the room.
- **The Room message** ends with one more byte, the ready mask (bit *s*: the person of seat *s* has said Ready). The decoders refuse a mark for a seat that is not a lobby room's person who is a page and does not lead (a bot's, an empty one, the leader's, a game's), and any mark in a room that is not a lobby room.
- **The START** (`StartRequest` of the leader) is not taken while a person who must say Ready has not: the room tells the leader, and only the leader, "Priya is not ready yet." or "These players are not ready yet: Priya and Sam."
- The turns, the state hashes and the records are as they were. The protocol is 27 (the history is the comment of `kProtocolVersion`); a build of 26 and a build of 27 refuse each other's Hello.

## Where it lives

`HostLobby::everyone_ready`, `must_ready`, `apply_ready` and `ClientLobby::request_ready` (`src/ants_net/lobby.cpp`); the message and the mask in `include/ants_net/protocol.hpp` and `src/ants_net/protocol.cpp`; the page's codec and `LobbyClient.setReady` (`web/front/lobby_net.js`); the cards, the chips, the guest `READY UP` primary green CTA / settled `READY ✓` confirmation state (`.launch-btn-ready` and `.seat-ready-toggle-btn` in `electron-client/renderer/styles.css` and `electron-client/renderer/app.js`), and the line under START.

## Tests

`tests/test_net/test_lobby_ready.cpp` (the rules in a lobby room: who is heard, the START that waits, the host, the marks that stay and the ones that go, bots and games, the budget), `test_lockstep` N2.114 and N2.111 (the message and the Room's last byte, the golden bytes of `tests/data/lobby_messages.txt`), `electron-client/tests/lobby_ready_button.test.js` (Ready button visual hierarchy, dark/light theme WCAG AA contrast, and `aria-pressed`/tooltip state contract), the front page's codec and pace checks, the front page's rules check (the cards and the line under START) and, in a real browser (opt-in), `tests/scripts/web_room_in_home_browser.js` (two pages and a real server: Ready up, START, the marks after a change). The rules are mutation-checked with `tests/data/ready_up_mutants.json`.
