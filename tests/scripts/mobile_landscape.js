// Run with node --test and Playwright on NODE_PATH. Use the shared lobby markup
// without network or account state, exercising the same styles as lobby.html.
const { test } = require('node:test');
const assert = require('node:assert/strict');
const { pathToFileURL } = require('node:url');
const { resolve } = require('node:path');
const { chromium } = require('playwright');

for (const [width, height] of [[844, 390], [932, 430]]) {
  test('Landscape lobby ' + width + 'x' + height, async t => {
    const browser = await chromium.launch({ executablePath: process.env.CHROME_PATH });
    t.after(() => browser.close());
    const page = await browser.newPage({ viewport: { width, height }, isMobile: true, hasTouch: true });
    await page.route('**/*.js', route => route.abort());
    await page.goto(pathToFileURL(resolve(__dirname, '../../electron-client/renderer/index.html')).href);
    await page.locator('#splashOverlay').evaluate(el => el.remove());
    for (const [id, buttons] of [
      ['viewHub', ['btnQuickJoin', 'btnQuickHost']],
      ['viewLobby', ['btnLeaveLobby', 'btnStartGame', 'btnOpenMapPicker', 'btnQuickRandomMap']],
      ['hostPromptOverlay', ['btnCloseHostPrompt', 'btnHostPublic', 'btnHostPrivate', 'btnHostTutorial']],
      ['guestWelcomeOverlay', ['btnGuestWelcomeContinue']],
      ['nameSheetOverlay', ['btnCancelNameSheet', 'btnSaveNameSheet']],
      ['settingsOverlay', ['btnResetSettings', 'btnCancelSettings', 'btnSaveSettings']],
    ]) {
      await page.evaluate(id => {
        for (const el of document.querySelectorAll('#viewHub,#viewLobby,.modal-backdrop')) {
          el.classList.toggle('hidden', el.id !== id);
        }
      }, id);
      if (id === 'viewLobby') {
        // Reserve space for the four seats normally populated by server events.
        await page.locator('#seatGrid').evaluate(el => { el.style.minHeight = '640px'; });
      }
      const overflow = await page.locator('#' + id).evaluate(root =>
        [document.documentElement, root, ...root.querySelectorAll('*')]
          .filter(el => el.clientWidth && el.scrollWidth > el.clientWidth + 1)
          .map(el => el.id || el.className));
      assert.deepEqual(overflow, [], id + ' horizontal overflow');
      for (const name of buttons) {
        const btn = page.locator('#' + name);
        if (name === 'btnOpenMapPicker') {
          await btn.evaluate(el => el.scrollIntoView({ block: 'center' }));
        }
        const box = await btn.boundingBox();
        assert.equal(await btn.evaluate(el => {
          const r = el.getBoundingClientRect();
          const hit = document.elementFromPoint(r.x + r.width / 2, r.y + r.height / 2);
          return el.contains(hit) ? true : hit?.outerHTML.slice(0, 120);
        }), true, name + ' covered');
        assert.ok(box && box.x >= 0 && box.y >= 0 && box.x + box.width <= width &&
          box.y + box.height <= height, name + ' clipped');
      }
      if (id === 'settingsOverlay' || id === 'hostPromptOverlay') {
        const settings = id === 'settingsOverlay';
        const body = page.locator(settings ? '.settings-content' : '#hostPromptOverlay .prompt-body');
        const fixed = page.locator(settings ? '#btnSaveSettings' : '#btnCloseHostPrompt');
        await body.evaluate(el => {
          // Force a long notice to model additional content or larger text.
          const notice = document.createElement('div');
          notice.style.minHeight = '600px';
          el.prepend(notice);
        });
        const before = await fixed.boundingBox();
        assert.ok(await body.evaluate(el => {
          el.scrollTop = el.scrollHeight;
          return el.scrollTop > 0;
        }), id + ' body must scroll');
        assert.deepEqual(await fixed.boundingBox(), before);
      }
    }
  });
}
