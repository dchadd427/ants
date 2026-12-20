"""Playwright smoke test for #516. Use installed Chrome, intercept all network traffic."""
from pathlib import Path
from urllib.parse import urlsplit
from playwright.sync_api import sync_playwright, expect

ROOT = Path(__file__).resolve().parents[2]
RENDERER = ROOT / "electron-client/renderer"
SITE = "https://hub.test"
MATCH = "TINY-20261215-010203Z"
FILE = "ants-" + MATCH + ".antsrep"
ISOLATION = {"Cross-Origin-Opener-Policy": "same-origin", "Cross-Origin-Embedder-Policy": "require-corp"}


def serve(route):
    path = urlsplit(route.request.url).path
    if path == "/":
        return route.fulfill(path=RENDERER / "index.html", headers=ISOLATION)
    if path == "/play":
        return route.fulfill(path=ROOT / "web/shell.html", headers=ISOLATION)
    if path in ("/live", "/hub/shards/live"):
        return route.fulfill(json={"live": [{"id": "s2/" + MATCH, "map": "TINY.LVL", "slot": 1}]})
    if path.startswith("/replays/"):
        return route.fulfill(status=404, body="")
    if path == "/history":
        return route.fulfill(json={"history": [{"id": FILE[:-8], "map": "TINY.LVL", "file": FILE}]})
    if path.endswith((".css", ".js")):
        base = ROOT if path.startswith("/web/") else ROOT / "electron-client" if path.startswith("/src/") else RENDERER
        source = base / path[1:]
        if not source.is_file():
            source = ROOT / "web" / path[1:]
        if source.is_file() and source.resolve().is_relative_to(ROOT):
            body = source.read_text(encoding="utf-8")
            if path == "/app.js":
                body = body.replace("  init();", """  window.fixture = {state, setActiveChatTab};
  init();""")
            return route.fulfill(content_type="text/css" if path.endswith(".css") else "text/javascript", body=body)
    return route.fulfill(json={})


def check(browser):
    context = browser.new_context(viewport={"width": 1440, "height": 900})
    context.route("**/*", serve)
    context.route_web_socket("**/*", lambda ws: None)
    page = context.new_page()
    page.set_default_timeout(6000)
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.goto(SITE + "/?view=history")
    expect(page.locator("#viewHistory")).to_be_visible()
    page.evaluate("""() => {
        const { state, setActiveChatTab } = fixture;
        state.lobby.roomCode = "ABC123";
        localStorage.setItem('ants.settings', 'shadows=off\\nzoom_enabled=off\\nfps_limit=60');
        window.sent = [];
        window.client = state.lobbyClient = {canAct: () => true, say: msg => !!sent.push(msg)};
        window.hubSocket = state.ws;
        setActiveChatTab("room");
    }""")
    page.get_by_role("button", name="Watch Replay", exact=True).click()
    frame = page.locator(".center-col > #viewWatch #watchFrame")
    expect(frame).to_have_attribute("src", SITE + "/play?replay=" + FILE + "&embed=1")
    expect(frame.content_frame.locator("body")).to_contain_class("replay embed")
    assert page.evaluate("watchFrame.contentWindow.crossOriginIsolated")
    page.wait_for_function("watchFrame.contentWindow.ANTS_REPLAY_FILE")
    args = page.evaluate("watchFrame.contentWindow.ANTS_ARGS")
    assert "--no-shadows" in args and "--no-zoom" in args and "--fps-limit" in args
    expect(page.locator("#rightSidebar")).to_be_visible()
    page.locator("#roomChatInput").fill("still here")
    page.locator("#roomChatInput").press("Enter")
    page.wait_for_function("sent.includes('still here')")
    assert page.evaluate("!!hubSocket && fixture.state.ws === hubSocket && fixture.state.lobbyClient === client")
    with page.expect_popup() as popup:
        page.locator("#watchPopOut").click()
    assert popup.value.url == SITE + "/play?replay=" + FILE
    popup.value.close()
    page.locator("#watchBack").click()
    expect(frame).to_have_count(0)
    expect(page.locator("#viewHistory")).to_be_visible()
    page.get_by_role("button", name="Watch Replay", exact=True).click()
    frame.content_frame.locator(".rm-btns a[href='/?view=history']").click()
    expect(page.locator("#viewHistory")).to_be_visible()
    expect(frame).to_have_count(0)
    page.locator("#tabLobbies").click()
    page.locator('[data-filter="live"]').click()
    page.locator("#liveGamesGrid .btn-spectate").first.click()
    expect(frame).to_have_attribute("src", SITE + "/play?spectate=s2%2F" + MATCH + "&embed=1")
    expect(frame.content_frame.locator("body")).to_contain_class("replay embed")
    page.wait_for_function("typeof watchFrame.contentWindow.antsReplayLeave === 'function'")
    assert page.evaluate("watchFrame.contentWindow.ANTS_LIVE_ID") == "s2/" + MATCH
    expect(page.locator("#watchPopOut")).to_have_attribute("href", SITE + "/play?spectate=s2%2F" + MATCH)
    page.evaluate("watchFrame.contentWindow.antsReplayLeave()")
    expect(page.locator("#viewHistory")).to_be_visible()
    assert page.url == SITE + "/" and page.evaluate("fixture.state.lobbyClient === client")
    assert not errors, errors
    context.close()


if __name__ == "__main__":
    with sync_playwright() as pw:
        check(pw.chromium.launch(channel="chrome"))
