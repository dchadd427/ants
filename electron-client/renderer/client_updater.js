'use strict';

window.createClientUpdater = function createClientUpdater({
    state, platform, $, getCurrentAppVersion, showToast, renderProtocolMismatchBanner,
    renderOutdatedVersionBanner, modalsCtrl,
}) {
  function getCurrentBuildInfo() {
    const info = state.platformInfo && state.platformInfo.buildInfo;
    const api = window.AntsBuildInfo;
    if (info && typeof info === 'object') {
      return api && typeof api.normalizeBuildInfo === 'function' ? api.normalizeBuildInfo(info) : info;
    }
    if (api && typeof api.readDomBuildInfo === 'function') {
      return api.readDomBuildInfo(document);
    }
    return { buildNumber: '', buildId: '', buildDate: '' };
  }

  function formatFooterVersionTooltip(opts) {
    const api = window.AntsBuildInfo;
    if (api && typeof api.formatVersionTooltip === 'function') {
      return api.formatVersionTooltip({
        ...(opts || {}),
        buildInfo: getCurrentBuildInfo(),
        isElectron: Boolean(platform.isElectron),
      });
    }
    const ver = (opts && opts.version) || getCurrentAppVersion();
    return platform.isElectron
      ? `Ants & Uncles v${ver} — Click to check for updates`
      : `Web client (v${ver}) — click to view Profile & Version`;
  }

  function updateSettingsBuildMetaDisplay() {
    const buildMetaEl = $('settingsBuildMeta');
    if (!buildMetaEl) return;
    const api = window.AntsBuildInfo;
    const metaText = api && typeof api.formatBuildMetaLine === 'function'
      ? api.formatBuildMetaLine(getCurrentBuildInfo())
      : '';
    buildMetaEl.textContent = metaText;
    buildMetaEl.classList.toggle('hidden', !metaText);
  }

  function updateFooterVersionDisplay() {
    updateSettingsBuildMetaDisplay();
    const btn = $('btnFooterVersion');
    if (!btn) return;
    const ver = getCurrentAppVersion();
    btn.textContent = `v${ver}`;
    const payload = state.updaterStatus || {};
    const st = payload.status || 'idle';
    if (!platform.isElectron) {
      const tip = formatFooterVersionTooltip({ status: 'web', version: ver });
      btn.title = tip;
      btn.setAttribute('aria-label', tip);
      return;
    }
    if (st === 'idle') {
      const tip = formatFooterVersionTooltip({ status: 'idle', version: ver });
      btn.title = tip;
      btn.setAttribute('aria-label', tip);
    } else {
      const tip = formatFooterVersionTooltip({
        status: st,
        version: payload.version || ver,
        targetVersion: payload.version || '',
        manualDownload: Boolean(payload.manualDownload),
        percent: payload.percent,
        error: payload.error,
      });
      btn.title = tip;
      btn.setAttribute('aria-label', tip);
    }
  }

  function applyUpdaterStatus(payload) {
    if (!payload || typeof payload !== 'object') return;
    const prevStatus = state.updaterStatus && state.updaterStatus.status;
    const prevVersion = (state.updaterStatus && state.updaterStatus.version) || '';
    state.updaterStatus = payload;
    const statusLabel = $('updaterStatusLabel');
    const pill = $('btnUpdateReady');
    const checkBtn = $('btnCheckUpdates');
    const installBtn = $('btnSettingsInstallUpdate');
    const actionsRow = $('settingsUpdateActions');
    const footerVerBtn = $('btnFooterVersion');
    const st = payload.status || 'idle';
    const currentVer = getCurrentAppVersion();
    if (!platform.isElectron) {
      const ver = payload.version || currentVer;
      if (statusLabel) statusLabel.textContent = `Web client (v${ver}) — always up to date.`;
      if (actionsRow) actionsRow.classList.add('hidden');
      if (checkBtn) checkBtn.classList.add('hidden');
      if (installBtn) installBtn.classList.add('hidden');
      if (pill) pill.classList.add('hidden');
      if (footerVerBtn) {
        footerVerBtn.classList.remove('is-checking', 'is-update-ready');
        const tip = formatFooterVersionTooltip({ status: 'web', version: ver });
        footerVerBtn.title = tip;
        footerVerBtn.setAttribute('aria-label', tip);
      }
      return;
    }
    const isDuplicateTerminal = prevStatus === st && prevVersion === (payload.version || '');
    const setSettingsButtons = (mode) => {
      if (actionsRow) actionsRow.classList.remove('hidden');
      if (checkBtn) {
        checkBtn.classList.toggle('hidden', mode === 'install' || mode === 'manual');
        checkBtn.disabled = mode === 'busy';
      }
      if (installBtn) {
        if (mode === 'install') {
          installBtn.textContent = '\u21bb Restart & Update';
          installBtn.title = 'Restart to install update';
          installBtn.classList.remove('hidden');
        } else if (mode === 'manual') {
          installBtn.textContent = 'Download Update';
          installBtn.title = 'Download update from GitHub Releases';
          installBtn.classList.remove('hidden');
        } else {
          installBtn.classList.add('hidden');
        }
      }
    };
    const setFooterVerState = (mode, titleText) => {
      if (!footerVerBtn) return;
      footerVerBtn.classList.toggle('is-checking', mode === 'checking');
      footerVerBtn.classList.toggle('is-update-ready', mode === 'ready');
      if (titleText) {
        footerVerBtn.title = titleText;
        footerVerBtn.setAttribute('aria-label', titleText);
      }
    };
    if (st === 'checking') {
      if (statusLabel) statusLabel.textContent = 'Checking for updates...';
      setSettingsButtons('busy');
      setFooterVerState('checking', formatFooterVersionTooltip({ status: 'checking', version: currentVer }));
    } else if (st === 'available') {
      if (payload.manualDownload) {
        if (statusLabel) statusLabel.textContent = `Update v${payload.version || ''} available — download from GitHub Releases.`;
        if (pill) {
          pill.textContent = 'Download Update';
          pill.title = 'Download update from GitHub Releases';
          pill.classList.remove('hidden');
        }
        setSettingsButtons('manual');
        setFooterVerState(
          'ready',
          formatFooterVersionTooltip({ status: 'available', version: currentVer, targetVersion: payload.version || '', manualDownload: true })
        );
        if (!isDuplicateTerminal) {
          showToast(`Update v${payload.version || ''} available — click Download Update to open GitHub Releases.`);
        }
      } else {
        if (statusLabel) statusLabel.textContent = `Update v${payload.version || ''} found. Downloading...`;
        setSettingsButtons('busy');
        setFooterVerState(
          'ready',
          formatFooterVersionTooltip({ status: 'available', version: currentVer, targetVersion: payload.version || '', manualDownload: false })
        );
      }
    } else if (st === 'downloading') {
      const pct = payload.percent || 0;
      if (statusLabel) statusLabel.textContent = `Downloading update (${pct}%)...`;
      setSettingsButtons('busy');
      setFooterVerState('ready', formatFooterVersionTooltip({ status: 'downloading', version: currentVer, percent: pct }));
    } else if (st === 'downloaded') {
      if (statusLabel) statusLabel.textContent = `Update v${payload.version || ''} ready to install.`;
      if (pill) {
        pill.textContent = '\u21bb Update Ready \u2014 Restart';
        pill.title = 'Restart to install update';
        pill.classList.remove('hidden');
      }
      setSettingsButtons('install');
      setFooterVerState(
        'ready',
        formatFooterVersionTooltip({ status: 'downloaded', version: currentVer, targetVersion: payload.version || '' })
      );
      if (!isDuplicateTerminal) {
        showToast(`Update v${payload.version || ''} ready — click Restart & Update.`);
      }
    } else if (st === 'not-available') {
      const ver = payload.version || currentVer;
      if (statusLabel) statusLabel.textContent = `Up to date (v${ver}).`;
      setSettingsButtons('idle');
      setFooterVerState('idle', formatFooterVersionTooltip({ status: 'not-available', version: ver }));
    } else if (st === 'web') {
      const ver = payload.version || currentVer;
      if (statusLabel) statusLabel.textContent = `Web client (v${ver}) — always up to date.`;
      setSettingsButtons('idle');
      setFooterVerState('idle', formatFooterVersionTooltip({ status: 'web', version: ver }));
    } else if (st === 'dev') {
      const ver = payload.version || currentVer;
      if (statusLabel) {
        statusLabel.textContent = `Development build (v${ver}).`;
      }
      setSettingsButtons('idle');
      setFooterVerState('idle', formatFooterVersionTooltip({ status: 'dev', version: ver }));
    } else if (st === 'error') {
      const errText = payload.error || 'Could not check for updates.';
      if (statusLabel) statusLabel.textContent = errText;
      setSettingsButtons('idle');
      setFooterVerState('idle', formatFooterVersionTooltip({ status: 'error', version: currentVer, error: errText }));
    } else {
      setSettingsButtons('idle');
      setFooterVerState('idle', formatFooterVersionTooltip({ status: 'idle', version: currentVer }));
    }
    renderProtocolMismatchBanner();
    renderOutdatedVersionBanner();
  }

  async function triggerUpdateCheck({ openSettings = false } = {}) {
    if (openSettings && modalsCtrl && typeof modalsCtrl.openSettingsModal === 'function') {
      modalsCtrl.openSettingsModal('account');
    }
    if (!platform.isElectron) {
      const webStatus = { ok: true, status: 'web', version: getCurrentAppVersion() };
      applyUpdaterStatus(webStatus);
      return webStatus;
    }
    const cur = state.updaterStatus && state.updaterStatus.status;
    if (cur === 'checking' || cur === 'downloading' || cur === 'downloaded') {
      return state.updaterStatus;
    }
    if (cur === 'available' && state.updaterStatus && state.updaterStatus.manualDownload) {
      return state.updaterStatus;
    }
    applyUpdaterStatus({ status: 'checking', version: getCurrentAppVersion() });
    try {
      const res = await platform.checkForUpdates();
      if (res && typeof res === 'object') {
        if (res.status === 'checking') {
          const fallback = { ok: false, status: 'error', error: 'Update check did not complete. Please try again.' };
          applyUpdaterStatus(fallback);
          return fallback;
        }
        applyUpdaterStatus(res);
        return res;
      }
      return res;
    } catch (err) {
      const errPayload = {
        ok: false,
        status: 'error',
        error: (err && err.message) || 'Could not check for updates.',
      };
      applyUpdaterStatus(errPayload);
      return errPayload;
    }
  }

  return {
    updateFooterVersionDisplay, applyUpdaterStatus, triggerUpdateCheck,
  };
};
