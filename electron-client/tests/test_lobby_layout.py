"""Run with Python Playwright and installed Chrome or bundled Chromium."""

import unittest
from pathlib import Path
from urllib.parse import urlsplit

from playwright.sync_api import Error, sync_playwright

ROOT = Path(__file__).resolve().parents[2]
SIZES = [
    (950, 746), (900, 700), (880, 680), (960, 1080), (960, 780), (961, 680),
    (1020, 700), (1024, 768), (1100, 780),
    (1280, 800), (1440, 900), (1920, 1080),
]

# Replace network startup only. Use the production room, seat and chat renderers.
ROOM = """
  window.showHub = () => {
    $('splashOverlay')?.remove();
    wireEvents();
    renderHubView();
  };
  window.notifyReady = () => showToast('@Guest 942091, click Ready Up, please.');
  window.markReady = () => {
    state.lobby.ready = state.lobby.seats[1].ready = true;
    updateLaunchSummary();
  };
  window.showRoom = host => {
    state.lobbyClient = {canAct: () => true, guardNow: () => 1};
    Object.assign(state.lobby, {
      connected: true, ready: false, isLeader: host, roomCode: 'room-1', roomTitle: 'Room #1', youSeat: host ? 0 : 1,
      serverRoom: {leader: 0, slots: [{name:'Host'}, {name:'DevAlice'}, {}, {}]},
      seats: [
        {role: host ? 'you' : 'human', name:'Host'},
        {role: host ? 'human' : 'you', name:'DevAlice', mustReady:true},
        {role:'open'}, {role:'open'}
      ]
    });
    state.settings.devMode = true;
    updateDevBadge();
    state.activeView = 'lobby';
    $('viewHub').classList.add('hidden');
    $('viewLobby').classList.remove('hidden');
    $('splashOverlay')?.remove();
    renderLobbyView();
    setActiveChatTab('room');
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


CHECK = """
host => {
  const all = selector => [...document.querySelectorAll(selector)].filter(e => e.offsetWidth);
  const name = e => e.id || e.className;
  const rect = e => e.getBoundingClientRect();
  function separate(selector, count) {
    const nodes = all(selector);
    if (nodes.length !== count) throw Error('Missing elements: ' + selector);
    nodes.forEach((a, i) => {
      const x = rect(a);
      for (const b of nodes.slice(i + 1)) {
        const y = rect(b);
        if (x.left < y.right && y.left < x.right && x.top < y.bottom && y.top < x.bottom)
          throw Error(name(a) + ' overlaps ' + name(b));
      }
    });
  }
  separate('#viewLobby, #chatFull', 2);
  separate('.room-header, .lobby-config-panel, .lobby-map-panel', 3);
  separate('#seatGrid .seat-card, .rules-bar .rule-box, .launch-footer', 10);
  const rules = rect(document.querySelector('.rules-bar'));
  const footer = rect(document.querySelector('.launch-footer'));
  if (all('.rules-bar .rule-box').length !== 5 || document.querySelector('#lobbyMapChip') ||
      rect(seatGrid).bottom > rules.top || rules.top - rect(seatGrid).bottom > 16 ||
      footer.top < rules.bottom || footer.top - rules.bottom > 16)
    throw Error('Expected seats, five compact rules and launch controls in sequence');
  const titleNode = host ? lobbyTitleInput : lobbyTitle;
  for (const node of [titleNode, roomCodeText, lobbyVisBadge, btnLeaveLobby]) {
    if (node.scrollWidth > node.clientWidth || node.scrollHeight > node.clientHeight)
      throw Error(name(node) + ' clipped');
  }
  if (host ? lobbyStartLabel.textContent !== 'NUDGE PLAYERS' : lobbyReadyLabel.textContent !== 'READY UP')
    throw Error('Incorrect waiting action');
  separate('#lobbySelectedMapCard, .selected-map-actions', 2);
  separate('#roomChatInput, #roomChatSendBtn', 2);
  if (host) {
    const guest = '#seatGrid .seat-card[data-seat="1"]';
    const label = document.querySelector(guest + ' .seat-occupant-name');
    if (label.textContent.trim() !== 'DevAlice' || rect(label).width < 48 || !rect(label).height ||
        label.scrollWidth > label.clientWidth || !label.checkVisibility())
      throw Error('Guest name missing or clipped at ' + rect(label).width + 'px');
    // Name, player menu (including host actions), four presets and custom color.
    separate(guest + ' :is(.seat-occupant-name, .seat-occupant-bar .seat-mini-btn, .seat-color-bar button)', 7);
  }
  const box = selector => rect(document.querySelector(selector));
  if (devServerBadge.textContent.trim() !== 'DEV' || !devServerBadge.offsetWidth ||
      devServerBadge.scrollWidth > devServerBadge.clientWidth || rect(devServerBadge).right > innerWidth)
    throw Error('DEV label missing or clipped');
  separate('.room-title-text, #lobbyHostCard, #roomCodePill, .room-header-actions', 4);
  const title = box('.room-title-text'), hostCard = rect(lobbyHostCard);
  const code = rect(roomCodePill), actions = box('.room-header-actions');
  const center = r => r.top + r.height / 2;
  if (Math.abs(center(title) - center(hostCard)) > 1 ||
      Math.abs(center(code) - center(actions)) > 1 ||
      Math.abs(hostCard.right - actions.right) > 1 || box('.room-header').height > 108)
    throw Error('Expected two aligned header rows');
  if (innerWidth === 960 || innerWidth === 1920) {
    const key = host ? 'value' : 'textContent';
    const original = titleNode[key];
    titleNode[key] = 'W'.repeat(40);
    separate('#lobbyTitle, #lobbyTitleInput, #lobbyVisBadge, #lobbyModeBadge, #lobbyHostCard, #roomCodePill, .room-header-actions', 6);
    if (titleNode.scrollWidth > titleNode.clientWidth || rect(titleNode).left < 0 ||
        rect(btnLeaveLobby).right > innerWidth)
      throw Error('Long title or room actions clipped');
    titleNode[key] = original;
    if (rect(lobbySelectedMapCard).left < rect(seatGrid).right ||
        box('.selected-map-actions').top - rect(lobbySelectedMapCard).bottom > 16)
      throw Error('Expected map and actions together to the right of seats');
  }
  notifyReady();
  const toast = box('.toast');
  if (Math.abs(toast.right - innerWidth + 12) > 1 || toast.top < rect(chatFull).top ||
      Math.abs(toast.bottom - rect(roomChatForm).top + 8) > 1 ||
      !toastContainer.contains(document.elementFromPoint(toast.right - 20, toast.top + 15)))
    throw Error('Toast outside chat log or covered: ' + JSON.stringify(toast));
  document.querySelector('.toast').click();
  const cta = host ? '#btnStartGame' : '#btnLobbyReady';
  if (!all(cta).length || (host && !all('#btnOpenMapPicker').length))
    throw Error('Missing room action');

  // Offscreen content may share coordinates with chat until scrolled into view.
  // Check the entire control against each clipping ancestor after scrolling.
  for (const e of all('#viewLobby button, #viewLobby select, #roomChatInput, #roomChatSendBtn')) {
    e.scrollIntoView({block: 'center', inline: 'nearest', behavior: 'instant'});
    const r = rect(e);
    for (let p = e.parentElement; p; p = p.parentElement) {
      if (getComputedStyle(p).overflow === 'visible') continue;
      const b = rect(p);
      if (r.top < b.top - 1 || r.bottom > b.bottom + 1 ||
          r.left < b.left - 1 || r.right > b.right + 1)
        throw Error(name(e) + ' clipped by ' + name(p));
    }
    if (!e.disabled && !e.contains(document.elementFromPoint(r.x + r.width/2, r.y + r.height/2)))
      throw Error(name(e) + ' covered');
  }
}
"""


class LobbyLayout(unittest.TestCase):
    def test_split_screen_chat(self):
        with sync_playwright() as pw:
            try:
                browser = pw.chromium.launch(channel="chrome")
            except Error:
                browser = pw.chromium.launch()
            page = browser.new_page()
            page.route("**/*", serve)
            page.goto("https://layout.test/electron-client/renderer/index.html")
            page.evaluate("showHub()")
            page.set_default_timeout(3000)
            handle = page.locator('#chatResizeHandle')
            chat = page.locator('#chatFull')
            for width in (850, 961, 1100, 1150, 960):
                page.set_viewport_size(dict(width=width, height=1080))
                self.assertLessEqual(page.locator('.topnav').bounding_box()['height'], 100)
                for selector in ('.brand-emblem', '#btnPlay', '.nav-tabs', '#navStatsChip',
                                 '#btnDiscordLogin', '#profilePill', '#btnOpenSettings'):
                    self.assertTrue(page.locator(selector).is_visible(), selector)
                for selector in ('.nav-right', '.nav-tabs', '.filter-pills'):
                    self.assertTrue(page.locator(selector).evaluate('e => e.scrollWidth <= e.clientWidth'), selector)
                for tile in page.locator('#allRoomsGrid > :nth-child(-n+4)').all():
                    box = tile.bounding_box()
                    self.assertLessEqual(box['y'] + box['height'], handle.bounding_box()['y'])
                self.assertGreaterEqual(page.locator('#allRoomsGrid > *').count(), 4)

            def drag(delta):
                y = handle.bounding_box()['y'] + 6
                page.mouse.move(400, y)
                page.mouse.down()
                page.mouse.move(400, y - delta, steps=4)
                page.mouse.up()

            drag(-150)
            self.assertEqual(chat.bounding_box()['height'], 110)
            drag(800)
            self.assertEqual(chat.bounding_box()['height'], 648)
            drag(-348)
            self.assertEqual(page.evaluate("localStorage.getItem('ants_chat_height')"), '300')
            page.reload()
            page.evaluate("showHub()")
            self.assertEqual(chat.bounding_box()['height'], 300)
            page.click('#btnCollapseChat')
            self.assertFalse(handle.is_visible())
            self.assertFalse(chat.is_visible())
            page.click('#btnExpandChat')
            self.assertEqual(chat.bounding_box()['height'], 300)
            for key, height in [('ArrowUp', 316), ('ArrowDown', 300), ('Home', 110), ('End', 648)]:
                handle.press(key)
                self.assertEqual(chat.bounding_box()['height'], height)
                page.wait_for_function("n => chatResizeHandle.getAttribute('aria-valuenow') === String(n)", arg=height)
            page.set_viewport_size(dict(width=960, height=700))
            self.assertEqual(chat.bounding_box()['height'], 420)
            page.set_viewport_size(dict(width=1280, height=1080))
            self.assertEqual(chat.bounding_box()['height'], 648)
            page.set_viewport_size(dict(width=390, height=844))
            self.assertFalse(handle.is_visible())
            browser.close()

    def test_resize_room(self):
        with sync_playwright() as pw:
            try:
                browser = pw.chromium.launch(channel="chrome")
            except Error:
                browser = pw.chromium.launch()
            page = browser.new_page()
            page.route("**/*", serve)
            page.goto("https://layout.test/electron-client/renderer/index.html")
            page.add_style_tag(content="* { transition: none !important; animation: none !important }")
            for host in (True, False):
                page.evaluate("showRoom", host)
                for width, height in SIZES:
                    with self.subTest(host=host, width=width, height=height):
                        page.set_viewport_size(dict(width=width, height=height))
                        page.evaluate(CHECK, host)
                for width in (360, 390, 480):
                    page.set_viewport_size(dict(width=width, height=800))
                    page.evaluate("""() => {
                      for (const chip of document.querySelectorAll('.rules-bar .rule-box')) {
                        const r = chip.getBoundingClientRect();
                        if (r.left < 0 || r.right > innerWidth || !r.width || chip.scrollWidth > chip.clientWidth)
                          throw Error('Rule chip overflow at ' + innerWidth + ': ' + chip.innerText);
                      }
                    }""")
                # Resizing after dragging both splitters to their saved maxima.
                page.set_viewport_size(dict(width=961, height=680))
                page.evaluate("""() => {
                  rightSidebar.style.width = '460px';
                  chatFull.style.height = '440px';
                }""")
                page.evaluate(CHECK, host)
                page.evaluate("() => { rightSidebar.style.width = chatFull.style.height = ''; }")
                page.evaluate("markReady()")
                if host:
                    self.assertEqual(page.inner_text("#btnStartGame"), "START GAME")
                else:
                    self.assertIn("UNREADY", page.inner_text("#btnLobbyReady").upper())
            page.set_viewport_size(dict(width=950, height=746))
            page.evaluate("""() => {
              chatFull.classList.add('hidden');
              chatCompact.classList.remove('hidden');
              notifyReady();
            }""")
            toast = page.locator('.toast').bounding_box()
            self.assertGreaterEqual(toast['y'], page.locator('#viewLobby').bounding_box()['y']
                                    + page.locator('#viewLobby').bounding_box()['height'])
            self.assertLess(toast['y'] + toast['height'], page.locator('#chatCompact').bounding_box()['y'])
            browser.close()


if __name__ == "__main__":
    unittest.main()
