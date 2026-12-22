(() => {
  'use strict';

  if (!/^https?:$/.test(location.protocol) || window.antsElectron || window.antsBridge ||
      window.AntsPlatform?.isElectron || /Electron\//i.test(navigator.userAgent)) return;

  if (navigator.serviceWorker) {
    navigator.serviceWorker.register('/sw.js').catch(error => {
      console.warn('Service worker registration failed', error);
    });
  }

  // The game shell also registers the worker. Only the lobby owns install UI.
  const group = document.getElementById('webInstall');
  if (!group) return;
  const button = document.getElementById('btnInstallWebApp');
  const tip = document.getElementById('iosInstallTip');
  const standalone = window.matchMedia('(display-mode: standalone)');
  const ios = /iPhone|iPad|iPod/.test(navigator.userAgent) ||
    (navigator.platform === 'MacIntel' && navigator.maxTouchPoints > 1);
  const safari = ios && /Version\/.+Safari\//.test(navigator.userAgent) &&
    !/CriOS|FxiOS|EdgiOS|OPiOS/.test(navigator.userAgent);
  let pending = null;
  let installed = false;

  // The top bar hides the download group between desktop and drawer layouts.
  const compact = window.matchMedia('(max-width: 1480px) and (min-width: 769px), (max-height: 500px)');
  function render() {
    const visible = !installed && !standalone.matches && !navigator.standalone;
    button.classList.toggle('hidden', !visible || !pending);
    tip.classList.toggle('hidden', !visible || !safari || !!pending);
    group.classList.toggle('hidden', !visible || (!pending && !safari));
    const host = compact.matches ? document.querySelector('.legal-links-bar') :
      document.getElementById('webDesktopAppCta');
    if (host && group.parentNode !== host) host.appendChild(group);
  }

  window.addEventListener('beforeinstallprompt', event => {
    if (installed || standalone.matches || navigator.standalone) return;
    event.preventDefault();
    pending = event;
    render();
  });
  button.addEventListener('click', async () => {
    if (!pending) return;
    const invitation = pending;
    pending = null;
    render();
    try {
      await invitation.prompt();
    } catch (error) {
      console.warn('Install prompt failed', error);
    }
  });
  window.addEventListener('appinstalled', () => {
    installed = true;
    pending = null;
    render();
  });
  standalone.addEventListener('change', render);
  compact.addEventListener('change', render);
  render();
})();
