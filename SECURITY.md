# Security policy

Thank you for looking after Ants! and the people who play it.

## Reporting a vulnerability

Please report a vulnerability privately, so that it can be fixed before it is public:

1. Open the **Security** tab of this repository and choose **Report a vulnerability** (GitHub's private vulnerability reporting).
2. Say what you found, where it is (a file, a page or an address), the steps that show it, and the version or build id (the footer of the web page shows both).

Please do not open a public issue or pull request, or post in a chat, about a problem that is not fixed yet, and please leave other people's personal data out of a report.

## What is in scope

- The code in this repository: the game, the match server, the chat hub, the web pages, the Docker files and the CI configuration.
- The public site, beta.playants.org, as it runs this code.

Only the latest version is supported: the one on `main` and on the beta site.

Please try things on your own copy of the code where you can. On the public site keep to ordinary requests: no load or flood tests, no reading of other players' data, nothing that disturbs the people who play. Problems in services we do not run (GitHub, Discord, your own browser or network) are for their operators.

## What to expect

We aim to acknowledge your report within a few days, to tell you whether we can reproduce it, and to keep you posted until it is fixed. If you would like credit once the fix is out, say so in your report. There is no bounty. Please give us a reasonable time to fix a problem before you share it.

## Threat model and trust boundaries

Key assets protected by the architecture: player accounts and Discord sessions, admin/moderator actions, server availability and fair matchmaking, integrity of downloaded maps/replays, and desktop client update integrity.

- **Browser & Electron client:** Untrusted network peer; all player-supplied strings (names, map metadata, chat) are rendered as plain text (`textContent`), Electron runs with `contextIsolation` and `sandbox` enabled (`nodeIntegration` disabled), and native TLS validates certificates and hostnames.
- **Edge proxy & nginx (`ants-beta`):** Terminates TLS, enforces rate limits, CSP/HSTS/COOP/COEP headers, strips client-forged forwarding headers, and is the only container exposed on `proxy-network`.
- **Chat hub (`ants-hub`):** Isolated on `ants-internal`; enforces Origin/`Sec-Fetch-Site`, `__Host-` cookies, constant-time hashed session/AI keys, parameterized SQL, and per-IP rate limits from trusted proxies only.
- **Game server (`ants-server`):** Isolated on `ants-internal`; stamps every gameplay command with the connection's seat, validates map/replay/protocol payloads, and never logs generated control secrets.
- **Image converter (`ants-img`):** Walled inside `img-network` (`internal: true`, no secrets, no volumes, no egress); re-encodes uploaded images in bounded child processes with pixel, memory, and time caps.
- **CI & desktop distribution (`dchadd427/ants` releases):** Dependencies are pinned by digest/hash/commit; release installers and update manifests are published exclusively from maintainer-controlled releases.
