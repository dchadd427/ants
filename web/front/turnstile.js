// The isolated widget page owns the token. The lobby receives only completion.
(function (win) {
  'use strict';
  const script = win.document.currentScript;
  const action = script && script.dataset.widget;
  if (action) {
    win.failed = () => {
      win.document.getElementById('status').textContent = 'Verification failed. Reload to retry.';
      if (win !== win.parent) win.parent.postMessage('ants-failed', win.location.origin);
    };
    win.verified = async token => {
      try {
        const response = await win.fetch('/hub/config', {
          method: 'POST', headers: { 'X-Turnstile-Token': token, 'X-Ants-Action': action }
        });
        if (response.status !== 204) return win.failed();
        if (action === 'login') win.location.reload();
        else win.parent.postMessage('ants-verified', win.location.origin);
      } catch (_) { win.failed(); }
    };
    return;
  }

  let pending;

  function widget() {
    return new Promise(resolve => {
      const frame = win.document.createElement('iframe');
      frame.title = 'Verify to continue';
      frame.src = '/hub/config?widget';
      frame.style.cssText = 'position:fixed;z-index:2147483647;top:15%;left:50%;transform:translateX(-50%);width:320px;height:150px;border:0;visibility:hidden';
      const reveal = win.setTimeout(() => { frame.style.visibility = 'visible'; }, 1500);
      const timeout = win.setTimeout(() => finish(false), 90000);
      function finish(ok) {
        win.clearTimeout(reveal);
        win.clearTimeout(timeout);
        win.removeEventListener('message', receive);
        frame.remove();
        resolve(ok);
      }
      function receive(event) {
        if (event.origin !== win.location.origin || event.source !== frame.contentWindow) return;
        if (event.data === 'ants-verified') finish(true);
        if (event.data === 'ants-failed') finish(false);
      }
      win.addEventListener('message', receive);
      win.document.body.appendChild(frame);
    });
  }

  async function check() {
    try {
      const response = await win.fetch('/hub/config', { credentials: 'same-origin', cache: 'no-store' });
      if (!response.ok) return true; // Older or offline hub. Admission is enforced on the socket.
      const config = await response.json();
      return config.turnstileSiteKey ? widget() : true;
    } catch (_) {
      return true;
    }
  }

  win.AntsTurnstile = {
    ensure(desktop) {
      if (desktop) return Promise.resolve(true);
      if (!pending) pending = check().finally(() => { pending = null; });
      return pending;
    }
  };
})(window);
