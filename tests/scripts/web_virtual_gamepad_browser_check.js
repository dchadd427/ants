// Run with Playwright installed and the desired browser available, e.g.
// node tests/scripts/web_virtual_gamepad_browser_check.js webkit
'use strict';
const assert = require('node:assert/strict');
const path = require('node:path');
const engine = process.argv[2] || 'chromium';
const browserType = require(process.env.PLAYWRIGHT_MODULE || 'playwright')[engine];
const web = path.resolve(__dirname, '../../web');

async function check(page) {
    page.setDefaultTimeout(5000);
    await page.route('http://pad.test/', route => route.fulfill({ contentType: 'text/html', body: '<!doctype html>' }));
    await page.goto('http://pad.test/');
    await page.route('**/game_menu.css', route => route.fulfill({ path: path.join(web, 'game_menu.css') }));
    await page.setContent('<meta name="viewport" content="width=device-width">' +
        '<div id="game-stage" style="width:100vw;height:100vh"><canvas tabindex="-1"></canvas></div>');
    await page.addStyleTag({ path: path.join(web, 'player.css') });
    await page.addScriptTag({ path: path.join(web, 'gamepad_bridge.js') });
    assert.equal(await page.locator('.pad-toggle').count(), 0);
    await page.addScriptTag({ path: path.join(web, 'game_menu.js') });
    await page.evaluate(() => {
        const mod = {
            _ants_menu_get: () => 0,
            _ants_menu_describe: () => JSON.stringify({
                rows: [], sections: [{ id: 'controls', label: 'Controls' }],
                words: { title: 'Settings', resume: 'Resume' }
            }),
            UTF8ToString: text => text
        };
        window.menu = window.AntsGameMenu.forPage({
            win: window, doc: document, stage: document.querySelector('#game-stage'),
            canvas: document.querySelector('canvas'), module: () => mod
        });
    });
    await page.waitForFunction(() => window.menu.open());
    await page.getByRole('radio', { name: 'Virtual Gamepad' }).tap();
    await page.tap('.gm-resume');
    for (const close of ['.pad-center button:last-child', '.gm-resume', '.gm-x']) {
        await page.tap('.pad-center button:last-child');
        await page.waitForSelector('#game-menu');
        await page.tap(close);
        await page.waitForSelector('#game-menu', { state: 'detached' });
        assert.equal(await page.evaluate(() => document.activeElement.tagName), 'CANVAS');
        await page.tap('.pad-right.pad-diamond button:last-child');
        assert.equal(await page.evaluate(() => window.antsVirtualPad.sample(new Float32Array(4), 0)), 1);
    }
    for (const [width, height] of [[390, 844], [844, 390], [320, 480], [568, 320], [768, 1024]]) {
        await page.setViewportSize({ width, height });
        const points = await page.locator('.virtual-pad button:not([hidden])').evaluateAll(buttons => buttons.map(b => {
            const r = b.getBoundingClientRect();
            const x = r.x + r.width / 2, y = r.y + r.height / 2;
            return { x, y, label: b.textContent || b.getAttribute('aria-label'), ok: document.elementFromPoint(x, y) === b };
        }));
        assert.equal(points.length, 18);
        assert.deepEqual(points.filter(p => !p.ok), [], 'unreachable controls at width ' + width);
        if (engine === 'chromium' && width === 390) {
            const session = await page.context().newCDPSession(page);
            const touchPoints = ['Move cursor', 'LT', 'Y'].map((label, id) => {
                const { x, y } = points.find(p => p.label === label);
                return { x: id ? x : x + 28, y, id };
            });
            await session.send('Input.dispatchTouchEvent', { type: 'touchStart', touchPoints });
            const [mask, x] = await page.evaluate(() => {
                const axes = new Float32Array(4);
                return [window.antsVirtualPad.sample(axes, 0), axes[0]];
            });
            assert.equal(mask, (1 << 6) | (1 << 3));
            assert(x > 0.4);
            await session.send('Input.dispatchTouchEvent', { type: 'touchCancel', touchPoints: [] });
            assert.equal(await page.evaluate(() => window.antsVirtualPad.sample(new Float32Array(4), 0)), 0);
            await session.detach();
        }
    }

    // A compatibility mouse click on the D-pad can steal menu focus in WebKit.
    await page.evaluate(() => {
        const menu = document.createElement('div');
        menu.id = 'game-menu';
        menu.innerHTML = '<button>First</button><button id="second">Second</button>';
        document.body.appendChild(menu);
        menu.firstChild.focus();
        menu.lastChild.onclick = () => menu.remove();
    });
    await page.waitForSelector('.virtual-pad[data-menu=on]');
    await page.locator('.pad-left.pad-diamond button').last().tap();
    await page.waitForFunction(() => document.activeElement.id === 'second');
    await page.locator('.pad-right.pad-diamond button').last().tap();
    await page.waitForSelector('.virtual-pad[data-menu=off]');
    await page.tap('.pad-center button:last-child');
    await page.getByRole('radio', { name: 'Classic Touch' }).tap();
    assert(await page.locator('.virtual-pad').isHidden());
}

(async () => {
    const browser = await browserType.launch();
    try {
        await check(await browser.newPage({ hasTouch: true, isMobile: true }));
        console.log(engine + ' virtual gamepad checks passed');
    } finally {
        await browser.close();
    }
})().catch(error => { console.error(error); process.exitCode = 1; });
