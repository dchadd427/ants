"""Exercise a running Hub with real game assets and a recorded match (#516)."""
import argparse
from urllib.parse import urlsplit

from playwright.sync_api import expect, sync_playwright


def check(page, live=False):
    assets = {"index.js": [], "index.wasm": []}
    failures = []

    def response(reply):
        name = urlsplit(reply.url).path.split("/")[-1]
        if name in assets and reply.frame != page.main_frame:
            assets[name].append(reply.status)
            print(reply.status, reply.url, reply.headers.get("content-type"))

    def failed(request):
        if urlsplit(request.url).path.split("/")[-1] in assets:
            failures.append((request.url, request.failure))

    page.on("response", response)
    page.on("requestfailed", failed)
    welcome = page.locator("#guestWelcomeContinueName")
    page.add_locator_handler(welcome, lambda: welcome.click())
    if live:
        page.locator("#tabLobbies").click()
        page.locator('[data-filter="live"]').click()
        page.locator("#liveGamesGrid .btn-spectate").first.click()
    else:
        page.locator("#tabHistory").click()
        watch = page.get_by_role("button", name="Watch Replay", exact=True).first
        clear = page.get_by_role("button", name="Show All Matches", exact=True)
        expect(watch.or_(clear).first).to_be_visible(timeout=15000)
        if clear.is_visible():
            clear.click()
        watch.click()
    frame = page.locator("#watchFrame").element_handle().content_frame()
    frame.wait_for_url("**/play?" + ("spectate" if live else "replay") + "=*&embed=1")
    frame.wait_for_function("""() => window.isReadyToPlay ||
        document.body.innerText.includes('index.js could not be loaded')""", timeout=90000)
    assert not failures, failures
    assert all(codes and set(codes) == {200} for codes in assets.values()), assets
    expect(frame.locator("body")).not_to_contain_text("index.js could not be loaded")
    canvas = frame.locator("#canvas")
    expect(canvas).to_be_visible()
    assert canvas.evaluate("""c => {
        const gl = c.getContext('webgl2') || c.getContext('webgl');
        return gl && !gl.isContextLost() && gl.drawingBufferWidth && gl.drawingBufferHeight;
    }""")
    expect(frame.locator("#t-now")).not_to_have_text("0:00", timeout=30000)
    print(frame.url, frame.locator("#clock").inner_text())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("origin", help="Running Hub URL with a built web player")
    parser.add_argument("--live", action="store_true", help="Require a running match and spectate it")
    args = parser.parse_args()
    with sync_playwright() as pw:
        browser = pw.chromium.launch(channel="chrome")
        page = browser.new_page(viewport={"width": 1440, "height": 900})
        page.goto(args.origin)
        check(page, args.live)
        browser.close()
