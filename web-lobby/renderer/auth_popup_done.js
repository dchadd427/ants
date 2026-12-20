(function (root) {
  'use strict';

  function notifyAndClose() {
    try {
      if (typeof root.BroadcastChannel === 'function') {
        const bc = new root.BroadcastChannel('ants_hub_auth');
        bc.postMessage({ t: 'auth-done' });
        bc.close();
      }
    } catch (_err) {}
    try {
      if (root.localStorage) {
        root.localStorage.setItem('ants_hub_auth_ts', String(Date.now()));
      }
    } catch (_err) {}
    try {
      if (typeof root.close === 'function') {
        root.close();
      }
    } catch (_err) {}
  }

  function wireCloseButton() {
    if (!root.document) return;
    const btn = root.document.getElementById('close-btn');
    if (btn && typeof btn.addEventListener === 'function') {
      btn.addEventListener('click', () => {
        try {
          if (typeof root.close === 'function') root.close();
        } catch (_err) {}
      });
    }
  }

  if (root.document && root.document.readyState === 'loading') {
    root.document.addEventListener(
      'DOMContentLoaded',
      () => {
        wireCloseButton();
        notifyAndClose();
      },
      { once: true }
    );
  } else {
    wireCloseButton();
    notifyAndClose();
  }
})(window);
