'use strict';

const {
  buildValidatedReleaseUrl,
  isAllowedReleaseDownloadUrl,
} = require('./security_guards');

const GITHUB_LATEST_RELEASE_API_URL =
  'https://api.github.com/repos/dchadd427/ants/releases/latest';
const PERIODIC_UPDATE_CHECK_INTERVAL_MS = 30 * 60 * 1000;
const AUTO_UPDATE_CHECK_TIMEOUT_MS = 15 * 1000;
const SEMVER_RE = /^v?(\d+)\.(\d+)\.(\d+)(?:-([0-9A-Za-z.-]+))?(?:\+[0-9A-Za-z.-]+)?$/;

function parseSemver(raw) {
  if (typeof raw !== 'string') return null;
  const match = SEMVER_RE.exec(raw.trim());
  if (!match) return null;
  return {
    major: Number(match[1]),
    minor: Number(match[2]),
    patch: Number(match[3]),
    prerelease: match[4] || '',
  };
}

function compareSemver(a, b) {
  const pa = parseSemver(a);
  const pb = parseSemver(b);
  if (!pa || !pb) return null;
  if (pa.major !== pb.major) return pa.major > pb.major ? 1 : -1;
  if (pa.minor !== pb.minor) return pa.minor > pb.minor ? 1 : -1;
  if (pa.patch !== pb.patch) return pa.patch > pb.patch ? 1 : -1;
  if (!pa.prerelease && !pb.prerelease) return 0;
  if (!pa.prerelease && pb.prerelease) return 1;
  if (pa.prerelease && !pb.prerelease) return -1;
  if (pa.prerelease === pb.prerelease) return 0;
  return pa.prerelease > pb.prerelease ? 1 : -1;
}

async function checkGithubLatestReleaseFallback(options = {}) {
  const currentVersion = typeof options.currentVersion === 'string'
    ? options.currentVersion.trim().replace(/^v/i, '')
    : '0.0.0';
  const fetchImpl = typeof options.fetchImpl === 'function' ? options.fetchImpl : global.fetch;
  const timeoutMs = Number.isFinite(options.timeoutMs) && options.timeoutMs > 0
    ? options.timeoutMs
    : 5000;

  if (typeof fetchImpl !== 'function') {
    return { ok: false, status: 'error', error: 'Fetch API unavailable for update check.' };
  }

  const controller = typeof AbortController === 'function' ? new AbortController() : null;
  const timer = controller ? setTimeout(() => controller.abort(), timeoutMs) : null;
  if (timer && typeof timer.unref === 'function') timer.unref();

  try {
    const res = await fetchImpl(GITHUB_LATEST_RELEASE_API_URL, {
      method: 'GET',
      headers: {
        Accept: 'application/vnd.github+json',
        'User-Agent': `Ants-and-Uncles-Client/${currentVersion || '0.0.0'}`,
      },
      ...(controller ? { signal: controller.signal } : {}),
    });
    if (!res || !res.ok) {
      const code = res && typeof res.status === 'number' ? res.status : 'unknown';
      return { ok: false, status: 'error', error: `GitHub release check failed (HTTP ${code}).` };
    }
    const data = await res.json();
    const rawTag = data && typeof data.tag_name === 'string' ? data.tag_name.trim() : '';
    const latestVersion = rawTag.replace(/^v/i, '');
    const cmp = compareSemver(latestVersion, currentVersion);
    if (cmp === null) {
      return { ok: false, status: 'error', error: 'GitHub release returned an invalid version.' };
    }
    if (cmp > 0) {
      const candidateUrl = data && typeof data.html_url === 'string' ? data.html_url.trim() : '';
      const releaseUrl = isAllowedReleaseDownloadUrl(candidateUrl)
        ? candidateUrl
        : buildValidatedReleaseUrl(latestVersion);
      return {
        ok: true,
        status: 'available',
        manualDownload: true,
        version: latestVersion,
        releaseUrl,
      };
    }
    return {
      ok: true,
      status: 'not-available',
      version: currentVersion,
    };
  } catch (err) {
    const isAbort = err && (err.name === 'AbortError' || /abort/i.test(String(err.message || '')));
    const message = isAbort
      ? 'Update check timed out.'
      : (err && err.message ? err.message : String(err));
    return { ok: false, status: 'error', error: message };
  } finally {
    if (timer) clearTimeout(timer);
  }
}

function createPeriodicUpdateChecker(options = {}) {
  const intervalMs = Number.isFinite(options.intervalMs) && options.intervalMs > 0
    ? options.intervalMs
    : PERIODIC_UPDATE_CHECK_INTERVAL_MS;
  const isMatchRunning = typeof options.isMatchRunning === 'function'
    ? options.isMatchRunning
    : () => false;
  const checkUpdate = typeof options.checkUpdate === 'function'
    ? options.checkUpdate
    : () => {};
  const setIntervalFn = typeof options.setIntervalFn === 'function'
    ? options.setIntervalFn
    : setInterval;
  const clearIntervalFn = typeof options.clearIntervalFn === 'function'
    ? options.clearIntervalFn
    : clearInterval;

  let stopped = false;
  const handle = setIntervalFn(() => {
    if (stopped) return;
    if (isMatchRunning()) return;
    try {
      Promise.resolve(checkUpdate()).catch(() => {});
    } catch (_err) {
      // Ignore synchronous check errors in background timer.
    }
  }, intervalMs);

  if (handle && typeof handle.unref === 'function') {
    handle.unref();
  }

  return {
    stop() {
      if (stopped) return;
      stopped = true;
      clearIntervalFn(handle);
    },
  };
}

async function runAutoUpdaterCheck(options = {}) {
  const updater = options.updater;
  const currentVersion = typeof options.currentVersion === 'string' && options.currentVersion.trim()
    ? options.currentVersion.trim()
    : '0.0.0';
  const manualMacUpdate = Boolean(options.manualMacUpdate);
  const timeoutMs = Number.isFinite(options.timeoutMs) && options.timeoutMs > 0
    ? options.timeoutMs
    : AUTO_UPDATE_CHECK_TIMEOUT_MS;
  const onStatus = typeof options.onStatus === 'function' ? options.onStatus : null;

  if (!updater || typeof updater.checkForUpdates !== 'function') {
    const errPayload = { ok: false, status: 'error', error: 'Auto-updater unavailable.' };
    if (onStatus) onStatus(errPayload);
    return errPayload;
  }

  let settledStatus = null;
  let emittedErrorEvent = false;
  let timedOut = false;

  const canListen = typeof updater.on === 'function' &&
    (typeof updater.removeListener === 'function' || typeof updater.off === 'function');
  const removeListener = (event, handler) => {
    if (typeof updater.removeListener === 'function') {
      updater.removeListener(event, handler);
    } else if (typeof updater.off === 'function') {
      updater.off(event, handler);
    }
  };

  const onAvailable = (info) => {
    const version = (info && info.version) || '';
    if (manualMacUpdate) {
      settledStatus = {
        ok: true,
        status: 'available',
        version,
        manualDownload: true,
        releaseUrl: buildValidatedReleaseUrl(version),
      };
      return;
    }
    settledStatus = { ok: true, status: 'available', version };
  };

  const onNotAvailable = (info) => {
    settledStatus = {
      ok: true,
      status: 'not-available',
      version: (info && info.version) || currentVersion,
    };
  };

  const onDownloadProgress = (progress) => {
    if (settledStatus && settledStatus.status === 'downloaded') return;
    settledStatus = {
      ok: true,
      status: 'downloading',
      percent: progress && typeof progress.percent === 'number' ? Math.round(progress.percent) : 0,
    };
  };

  const onDownloaded = (info) => {
    settledStatus = {
      ok: true,
      status: 'downloaded',
      version: (info && info.version) || '',
    };
  };

  const onError = (err) => {
    emittedErrorEvent = true;
    const message = err && err.message ? err.message : String(err || 'Could not check for updates.');
    settledStatus = { ok: false, status: 'error', error: message };
  };

  if (canListen) {
    updater.on('update-available', onAvailable);
    updater.on('update-not-available', onNotAvailable);
    updater.on('download-progress', onDownloadProgress);
    updater.on('update-downloaded', onDownloaded);
    updater.on('error', onError);
  }

  const cleanup = () => {
    if (canListen) {
      removeListener('update-available', onAvailable);
      removeListener('update-not-available', onNotAvailable);
      removeListener('download-progress', onDownloadProgress);
      removeListener('update-downloaded', onDownloaded);
      removeListener('error', onError);
    }
  };

  let timer = null;
  const checkPromise = Promise.resolve().then(() => updater.checkForUpdates());
  // Prevent unhandled rejection if timeout settles first and checkPromise later rejects.
  checkPromise.catch(() => {});

  const timeoutPromise = new Promise((_, reject) => {
    timer = setTimeout(() => {
      timedOut = true;
      reject(new Error('Update check timed out. Please try again.'));
    }, timeoutMs);
    if (timer && typeof timer.unref === 'function') timer.unref();
  });

  try {
    const result = await Promise.race([checkPromise, timeoutPromise]);
    if (timer) {
      clearTimeout(timer);
      timer = null;
    }
    cleanup();

    if (settledStatus) {
      return settledStatus;
    }

    const infoVersion = result && result.updateInfo && typeof result.updateInfo.version === 'string'
      ? result.updateInfo.version.trim()
      : '';
    if (infoVersion) {
      const cmp = compareSemver(infoVersion, currentVersion);
      if (cmp !== null && cmp > 0) {
        const availablePayload = manualMacUpdate
          ? {
              ok: true,
              status: 'available',
              version: infoVersion,
              manualDownload: true,
              releaseUrl: buildValidatedReleaseUrl(infoVersion),
            }
          : { ok: true, status: 'available', version: infoVersion };
        if (onStatus) onStatus(availablePayload);
        return availablePayload;
      }
    }

    const upToDatePayload = { ok: true, status: 'not-available', version: currentVersion };
    if (onStatus) onStatus(upToDatePayload);
    return upToDatePayload;
  } catch (err) {
    if (timer) {
      clearTimeout(timer);
      timer = null;
    }
    cleanup();

    if (!timedOut && settledStatus && settledStatus.status === 'error') {
      if (!emittedErrorEvent && onStatus) onStatus(settledStatus);
      return settledStatus;
    }
    const message = err && err.message ? err.message : String(err || 'Could not check for updates.');
    const errPayload = { ok: false, status: 'error', error: message };
    if ((timedOut || !emittedErrorEvent) && onStatus) {
      onStatus(errPayload);
    }
    return errPayload;
  }
}

module.exports = {
  GITHUB_LATEST_RELEASE_API_URL,
  PERIODIC_UPDATE_CHECK_INTERVAL_MS,
  AUTO_UPDATE_CHECK_TIMEOUT_MS,
  parseSemver,
  compareSemver,
  checkGithubLatestReleaseFallback,
  createPeriodicUpdateChecker,
  runAutoUpdaterCheck,
};
