# Native multiplayer lobby (#437)

**TL;DR** Open **Online Lobbies** in the SDL3 game to browse, host or join a match. **Preview rooms** opens a sample directory and staging room without making a match request.

## Joining and hosting

The server field starts with the address selected by the game. Edit it and press **Refresh** to switch directories. The existing build restrictions on server addresses still apply. A direct TCP host can be joined without a code. For a dedicated room, enter its code or click an open row. Private listings hide the title and code. **All rooms** toggles the joinable filter.

Enter a room name, choose public or private, then select **Create room**. The host can copy the code, click a player to move them, or click a vacant colony to cycle through Easy, Medium, Hard, closed and open. Open seats accept human players. Fog rules exclude bots. The host chooses Highest score or 187 kills.

Search maps by filename or use the arrows and mouse wheel. The picker merges the game, cache and community map directories with the game catalog. Each level appears once. Its matching elevation sidecar adds a badge and never appears as a separate playable map. Volcano, Grand Canyon and Islands have named biome badges. The server decides which maps it accepts. Both peers need compatible map data.

Click the chat field and press Enter to send. Scroll over chat to review older messages. Guests can mark themselves ready or cancel. The leader starts once the roster is playable and all required ready marks have arrived. Escape leaves the room or backs out of preview.

## Implementation and verification

The desktop uses one game process with SDL3, SDL3_ttf and the game assets. The browser client remains in web-lobby. The manual archive workflow builds native bundles without a desktop JavaScript runtime or production promotion.

NativeLobby uses the menu backdrop, cedar surface and slate stamp. A shared layout drives pointer input and drawing. The background directory polls room and match lists. The existing asynchronous lookup and NetGame pump handle connections. A lobby guest uses the protocol page role for Ready and transfers the same seat to the game role on Start. A leader creates through the existing bootstrap connection. Chat and plan changes come back through the authoritative room.

Use `--preview-browser` and `--preview-room` for visual checks. The sample rooms and messages are local fixtures. The Release test `test_native_lobby_437` covers input, privacy, map discovery, screen geometry and a loopback Ready exchange with seat takeover. The first visual review exposed long community lists, so the picker now prioritizes the official maps and supports search.

## Review notes

The two 1920 by 1080 preview runs used the 3D model and photo packs with uncapped presentation. The renderer reported 154.7 FPS in the browser and 167.0 FPS in staging during short samples. These are local observations. Performance depends on hardware, drivers and scene content.

The lobby suite passed 768 checks, including offline recovery, private listing redaction, search, the four seat plans, chat and Ready. The browser migration retained 179 passing browser tests. The workflow tests check the native archive definitions. No release was published.
