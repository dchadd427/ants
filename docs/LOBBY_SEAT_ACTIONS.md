# Lobby seat actions (#519)

On another human's seat, open the ellipsis menu or right-click the card. The host can swap seats, transfer ownership or kick the occupant. The renderer checks the client, leadership and seating hash again before acting. A successful swap also exchanges custom colors.

The server already sends a Kicked rejection for a host removal. The shared lobby client clears the seat key and emits removed. After returning to the hub, the renderer shows a separate seven-second alert so a status update cannot replace the explanation. Click to dismiss it. Disconnects and window takeovers keep their own handling.

## Regression checks

- The chat menu and lobby seat sync Node tests cover guest and account menus, stale actions, color swapping and the rejection handler.
- Run `python electron-client/tests/test_lobby_seat_menu.py` with Python Playwright and Chrome for interactive menu clicks, name and swatch layout, and the return-to-hub alert. This uses simulated network actions.
- For a live check, join with a second client, kick that player and confirm only the removed client sees the alert.
