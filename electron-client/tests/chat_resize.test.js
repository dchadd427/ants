'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const app = fs.readFileSync(path.join(__dirname, '../renderer/app.js'), 'utf8');
const source = app.slice(app.indexOf('function wireChatResize('), app.indexOf('function wireEvents('));

function setup(saved) {
  const listeners = {};
  const handle = {
    classList: new Set(),
    addEventListener(type, callback) { listeners[type] = callback; },
    setPointerCapture(id) { this.captured = id; },
  };
  handle.classList.remove = handle.classList.delete;
  const dock = {
    style: { height: '' },
    get offsetHeight() { return parseFloat(this.style.height) || 176; },
  };
  const storage = new Map([['ants_chat_height', saved]]);
  const wire = vm.runInNewContext(`(${source})`, {
    localStorage: { getItem: k => storage.get(k), setItem: (k, v) => storage.set(k, v) },
    getComputedStyle: () => ({ minHeight: '110px', maxHeight: '648px' }),
    ResizeObserver: class { observe() {} },
    window: { addEventListener() {} },
    $: () => ({}),
  });
  wire(handle, dock);
  function pointer(type, clientY, pointerId = 1) {
    listeners[type]({ type, clientY, pointerId, isPrimary: true, button: 0 });
  }
  return { handle, dock, pointer, savedHeight: () => storage.get('ants_chat_height') };
}

test('chat drag clamps both limits and only saves on release', () => {
  const { dock, handle, pointer, savedHeight } = setup('300');
  assert.equal(dock.style.height, '300px');
  pointer('pointerdown', 500);
  assert.equal(handle.captured, 1);
  pointer('pointermove', 100);
  assert.equal(dock.style.height, '648px');
  pointer('pointermove', 850);
  assert.equal(dock.style.height, '110px');
  assert.equal(savedHeight(), '300');
  pointer('pointerup', 850);
  assert.equal(savedHeight(), '110');
  assert.equal(handle.classList.has('dragging'), false);
});

test('invalid heights, unrelated pointers and cancelled drags preserve the default', () => {
  for (const saved of ['Infinity', '-2', 'oops']) {
    const { dock, pointer, savedHeight } = setup(saved);
    pointer('pointerdown', 500);
    pointer('pointermove', 400, 2);
    assert.equal(dock.style.height, '');
    pointer('pointermove', 400);
    assert.equal(dock.style.height, '276px');
    pointer('pointercancel', 400);
    pointer('pointerup', 400);
    assert.equal(dock.style.height, '');
    assert.equal(savedHeight(), saved);
  }
});
