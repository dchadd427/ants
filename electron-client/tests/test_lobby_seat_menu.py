"""Check #519 with Python Playwright and Chrome, without a running server."""
from pathlib import Path
from urllib.parse import urlsplit

from playwright.sync_api import sync_playwright

ROOT = Path(__file__).resolve().parents[2]
# Use real renderer and menu handlers, intercept only network actions.
ROOM = """
  window.calls = [];
  window.showSeats = host => {
    state.lobbyClient = {
      canAct: () => true, isLeader: () => host, guardNow: () => 42,
      move: (...args) => calls.push(['swap', ...args]),
      transferLeader: (...args) => calls.push(['host', ...args]),
      remove: (...args) => calls.push(['kick', ...args]),
    };
    Object.assign(state.lobby, {
      connected: true, isLeader: host, roomCode: 'room-1', youSeat: host ? 0 : 1,
      serverRoom: {leader: 0, slots: [{name:'Host'}, {name:'Guest 942091'}, {}, {}]},
      seats: [
        {role: host ? 'you' : 'human', name:'Host'},
        {role: host ? 'human' : 'you', name:'Guest 942091'},
        {role:'open'}, {role:'open'}
      ]
    });
    state.activeView = 'lobby';
    $('viewHub').classList.add('hidden');
    $('viewLobby').classList.remove('hidden');
    $('splashOverlay')?.remove();
    renderLobbyView();
  };
  window.kicked = async () => {
    state.settings.serverUrl = 'https://layout.test';
    AntsLobbyNet.LobbyClient.prototype.connect = function () { this.status = 'online'; };
    await connectLobbyClient({code: 'room-1', isJoining: true});
    state.lobbyClient.onReject(AntsLobbyNet.REJECT.Kicked);
    showToast('Hub updated');
  };
"""


def serve(route):
    url = urlsplit(route.request.url)
    path = ROOT / url.path.lstrip("/")
    if url.hostname != "layout.test" or not path.is_file():
        route.abort()
    elif path.name == "app.js":
        source = path.read_text(encoding="utf8").replace("  init();\n})();", ROOM + "})();")
        route.fulfill(body=source, content_type="application/javascript")
    else:
        route.fulfill(path=path)


def test_lobby_seat_menu():
    with sync_playwright() as pw:
        browser = pw.chromium.launch(channel="chrome")
        page = browser.new_page()
        page.set_default_timeout(3000)
        page.route("**/*", serve)
        page.goto("https://layout.test/electron-client/renderer/index.html")
        page.evaluate("showSeats(true)")
        card = page.locator('.seat-card[data-mode="human"]')
        menu = card.locator(".seat-occupant-bar button")
        assert menu.count() == 1 and menu.inner_text() == "⋯"
        for width in (950, 1024, 1280, 1920):
            page.set_viewport_size({"width": width, "height": 800})
            assert card.locator(".seat-occupant-name").evaluate("""e => {
              const name = e.getBoundingClientRect();
              const menu = e.nextElementSibling.getBoundingClientRect();
              return e.textContent.trim() === 'Guest 942091' && e.scrollWidth <= e.clientWidth &&
                name.right <= menu.left && menu.left - name.right < 10 && name.width > 90;
            }"""), width
        for label in ("Swap Seat", "Make Host", "Kick from Lobby"):
            menu.click()
            page.locator(".player-ctx-menu").get_by_text(label, exact=True).click()
        assert page.evaluate("calls") == [["swap", 0, 1, 42], ["host", 1, 42], ["kick", 1, 42]]
        page.evaluate("showSeats(false)")
        menu.click()
        assert page.locator('.player-ctx-menu').is_visible()
        assert not page.locator('[data-action-id^="lobby-"]').count()
        page.keyboard.press("Escape")
        page.evaluate("kicked()")
        alert = page.locator('#lobbyKickNotice[role="alert"]')
        assert page.locator("#viewHub").is_visible() and alert.is_visible()
        assert alert.inner_text() == "You were kicked from the lobby by the host."
        page.set_viewport_size({"width": 375, "height": 700})
        assert alert.evaluate("e => e.scrollWidth <= e.clientWidth && e.getBoundingClientRect().right <= innerWidth")
        alert.click()
        assert not alert.count()
        browser.close()


if __name__ == "__main__":
    test_lobby_seat_menu()
