(function (root, factory) {
  const api = factory();
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  }
  if (root && typeof root === 'object') {
    root.AntsProtocolGuard = api;
  }
})(typeof globalThis !== 'undefined' ? globalThis : (typeof window !== 'undefined' ? window : this), function () {
  'use strict';

  const MIN_PROTOCOL = 1;
  const MAX_PROTOCOL = 65535;
  const BINARY_PROTOCOL_RE = /\(\s*network protocol\s+(\d{1,5})\s*\)/i;
  const APP_SEMVER_RE = /^v?(0|[1-9]\d{0,5})\.(0|[1-9]\d{0,5})\.(0|[1-9]\d{0,5})(?:-([0-9A-Za-z.-]{1,40}))?(?:\+[0-9A-Za-z.-]{1,40})?$/i;

  function parseAppSemver(raw) {
    if (typeof raw !== 'string' || !raw) return null;
    const match = APP_SEMVER_RE.exec(raw.trim());
    if (!match) return null;
    const major = Number(match[1]);
    const minor = Number(match[2]);
    const patch = Number(match[3]);
    if (!Number.isSafeInteger(major) || !Number.isSafeInteger(minor) || !Number.isSafeInteger(patch)) {
      return null;
    }
    const prerelease = match[4] || '';
    const version = `${major}.${minor}.${patch}${prerelease ? `-${prerelease}` : ''}`;
    return {
      major,
      minor,
      patch,
      prerelease,
      version,
      tag: `v${version}`,
    };
  }

  function normalizeAppVersion(raw) {
    const parsed = parseAppSemver(raw);
    return parsed ? parsed.version : null;
  }

  function comparePrereleaseIdentifiers(aPre, bPre) {
    const aParts = String(aPre).split('.');
    const bParts = String(bPre).split('.');
    const len = Math.max(aParts.length, bParts.length);
    for (let i = 0; i < len; i++) {
      if (i >= aParts.length) return -1;
      if (i >= bParts.length) return 1;
      const ai = aParts[i];
      const bi = bParts[i];
      if (ai === bi) continue;
      const aNum = /^(0|[1-9]\d*)$/.test(ai);
      const bNum = /^(0|[1-9]\d*)$/.test(bi);
      if (aNum && bNum) {
        const an = Number(ai);
        const bn = Number(bi);
        if (an !== bn) return an < bn ? -1 : 1;
      } else if (aNum !== bNum) {
        return aNum ? -1 : 1;
      } else {
        return ai < bi ? -1 : 1;
      }
    }
    return 0;
  }

  function compareAppSemver(a, b) {
    const pa = parseAppSemver(a);
    const pb = parseAppSemver(b);
    if (!pa || !pb) return null;
    if (pa.major !== pb.major) return pa.major < pb.major ? -1 : 1;
    if (pa.minor !== pb.minor) return pa.minor < pb.minor ? -1 : 1;
    if (pa.patch !== pb.patch) return pa.patch < pb.patch ? -1 : 1;
    if (!pa.prerelease && !pb.prerelease) return 0;
    if (!pa.prerelease && pb.prerelease) return 1;
    if (pa.prerelease && !pb.prerelease) return -1;
    return comparePrereleaseIdentifiers(pa.prerelease, pb.prerelease);
  }

  function extractServerAppVersion(payload) {
    if (!payload || typeof payload !== 'object' || Array.isArray(payload)) return null;
    const directCandidates = [
      payload.serverAppVersion,
      payload.game_version,
      payload.gameVersion,
      payload.appVersion,
      payload.app_version,
      payload.liveVersion,
      payload.version,
    ];
    for (let i = 0; i < directCandidates.length; i++) {
      const parsed = normalizeAppVersion(directCandidates[i]);
      if (parsed !== null) return parsed;
    }
    const nestedSources = [
      payload.liveData,
      payload.live,
      payload.lobbiesData,
      payload.lobbies,
      payload.stats,
      payload.whatsNew,
    ];
    for (let i = 0; i < nestedSources.length; i++) {
      const src = nestedSources[i];
      if (src && typeof src === 'object' && !Array.isArray(src)) {
        const candidate = src.version !== undefined
          ? src.version
          : (src.game_version !== undefined ? src.game_version : src.appVersion);
        const parsed = normalizeAppVersion(candidate);
        if (parsed !== null) return parsed;
      }
    }
    return null;
  }

  function evaluateAppVersionFreshness(opts) {
    const o = opts && typeof opts === 'object' ? opts : {};
    const isElectron = Boolean(o.isElectron);
    const online = o.online !== false;
    const protocolMismatch = Boolean(o.protocolMismatch);
    const clientParsed = parseAppSemver(o.clientVersion);
    const serverParsed = parseAppSemver(o.serverVersion);
    const clientVersion = clientParsed ? clientParsed.version : null;
    const serverVersion = serverParsed ? serverParsed.version : null;

    if (!online || clientVersion === null || serverVersion === null) {
      return {
        status: 'unknown',
        outdated: false,
        visible: false,
        suppressedByProtocolMismatch: false,
        reason: 'unknown',
        clientVersion,
        serverVersion,
        headline: '',
        detail: '',
        shortBadge: '',
      };
    }

    const cmp = compareAppSemver(clientVersion, serverVersion);
    if (cmp !== null && cmp < 0) {
      const headline = isElectron ? 'Update available' : 'New version live';
      const detail = isElectron
        ? `Update available: you are running v${clientVersion} while live is v${serverVersion} \u2014 update now for the latest fixes.`
        : `New version v${serverVersion} is live \u2014 click Refresh to update.`;
      return {
        status: 'outdated',
        outdated: true,
        visible: !protocolMismatch,
        suppressedByProtocolMismatch: protocolMismatch,
        reason: 'client_behind_live',
        clientVersion,
        serverVersion,
        headline,
        detail,
        shortBadge: `v${clientVersion} \u2192 v${serverVersion}`,
      };
    }

    if (cmp !== null && cmp > 0) {
      return {
        status: 'ahead',
        outdated: false,
        visible: false,
        suppressedByProtocolMismatch: false,
        reason: 'client_ahead',
        clientVersion,
        serverVersion,
        headline: '',
        detail: '',
        shortBadge: '',
      };
    }

    return {
      status: 'up_to_date',
      outdated: false,
      visible: false,
      suppressedByProtocolMismatch: false,
      reason: 'ok',
      clientVersion,
      serverVersion,
      headline: '',
      detail: '',
      shortBadge: '',
    };
  }

  function resolveOutdatedBannerCta(opts) {
    const o = opts && typeof opts === 'object' ? opts : {};
    const isElectron = Boolean(o.isElectron);
    if (!isElectron) {
      return {
        primaryLabel: 'Refresh Now',
        primaryTitle: 'Refresh this browser tab to load the latest live release',
        primaryDisabled: false,
        primaryReady: true,
        primaryAction: 'reload',
        showReleasesLink: false,
      };
    }
    const up = o.updaterStatus && typeof o.updaterStatus === 'object' ? o.updaterStatus : { status: 'idle' };
    const st = up.status || 'idle';
    if (st === 'downloaded') {
      return {
        primaryLabel: '\u21bb Restart & Update',
        primaryTitle: 'Restart now to install the downloaded update',
        primaryDisabled: false,
        primaryReady: true,
        primaryAction: 'install',
        showReleasesLink: false,
      };
    }
    if (st === 'available' && up.manualDownload) {
      return {
        primaryLabel: 'Download Update',
        primaryTitle: 'Download the latest release from GitHub Releases',
        primaryDisabled: false,
        primaryReady: true,
        primaryAction: 'install',
        showReleasesLink: false,
      };
    }
    if (st === 'downloading') {
      const pct = Number.isFinite(Number(up.percent)) ? Math.max(0, Math.min(100, Math.round(Number(up.percent)))) : 0;
      return {
        primaryLabel: `Downloading Update (${pct}%)...`,
        primaryTitle: 'Downloading update in the background',
        primaryDisabled: true,
        primaryReady: false,
        primaryAction: 'none',
        showReleasesLink: false,
      };
    }
    if (st === 'checking' || st === 'available') {
      return {
        primaryLabel: 'Checking for Updates...',
        primaryTitle: 'Checking for desktop client updates',
        primaryDisabled: true,
        primaryReady: false,
        primaryAction: 'none',
        showReleasesLink: false,
      };
    }
    const showReleasesLink = st === 'dev' || st === 'error' || st === 'not-available';
    return {
      primaryLabel: 'Check & Update',
      primaryTitle: 'Check for desktop client updates now',
      primaryDisabled: false,
      primaryReady: false,
      primaryAction: 'check',
      showReleasesLink,
    };
  }

  function normalizeProtocolNumber(value) {
    if (typeof value === 'boolean' || value === null || value === undefined || value === '') {
      return null;
    }
    const n = typeof value === 'number' ? value : Number(String(value).trim());
    if (!Number.isInteger(n) || n < MIN_PROTOCOL || n > MAX_PROTOCOL) {
      return null;
    }
    return n;
  }

  function parseBinaryProtocolVersion(versionOutput) {
    if (typeof versionOutput !== 'string' || !versionOutput) return null;
    const match = BINARY_PROTOCOL_RE.exec(versionOutput);
    if (!match) return null;
    return normalizeProtocolNumber(match[1]);
  }

  function extractServerProtocol(payload) {
    if (!payload || typeof payload !== 'object') return null;
    const directCandidates = [
      payload.serverProtocol,
      payload.game_protocol,
      payload.protocol,
      payload.protocol_version,
      payload.liveProtocol,
      payload.lobbiesProtocol,
    ];
    for (let i = 0; i < directCandidates.length; i++) {
      const parsed = normalizeProtocolNumber(directCandidates[i]);
      if (parsed !== null) return parsed;
    }
    const nestedSources = [payload.liveData, payload.live, payload.lobbiesData, payload.lobbies, payload.stats];
    for (let i = 0; i < nestedSources.length; i++) {
      const src = nestedSources[i];
      if (src && typeof src === 'object' && !Array.isArray(src)) {
        const parsed = normalizeProtocolNumber(src.protocol !== undefined ? src.protocol : src.protocol_version);
        if (parsed !== null) return parsed;
      }
    }
    return null;
  }

  function resolveClientProtocol(opts) {
    const o = opts && typeof opts === 'object' ? opts : {};
    const isElectron = Boolean(o.isElectron);
    const binaryProtocol = normalizeProtocolNumber(o.binaryProtocol);
    const lobbyProtocol = normalizeProtocolNumber(o.lobbyProtocol);
    const protocol = isElectron
      ? (binaryProtocol !== null ? binaryProtocol : lobbyProtocol)
      : (lobbyProtocol !== null ? lobbyProtocol : binaryProtocol);
    const binaryLobbyMismatch = Boolean(
      isElectron &&
      binaryProtocol !== null &&
      lobbyProtocol !== null &&
      binaryProtocol !== lobbyProtocol
    );
    return {
      protocol,
      binaryProtocol,
      lobbyProtocol,
      binaryLobbyMismatch,
    };
  }

  function evaluateProtocolCompatibility(opts) {
    const o = opts && typeof opts === 'object' ? opts : {};
    const isElectron = Boolean(o.isElectron);
    const online = o.online !== false;
    const rejectedVersionMismatch = Boolean(o.rejectedVersionMismatch);
    const resolved = resolveClientProtocol({
      isElectron,
      binaryProtocol: o.binaryProtocol !== undefined ? o.binaryProtocol : (isElectron ? o.clientProtocol : null),
      lobbyProtocol: o.lobbyProtocol !== undefined ? o.lobbyProtocol : (!isElectron ? o.clientProtocol : null),
    });
    const clientProtocol = normalizeProtocolNumber(o.clientProtocol) !== null
      ? normalizeProtocolNumber(o.clientProtocol)
      : resolved.protocol;
    const serverProtocol = normalizeProtocolNumber(o.serverProtocol);

    if (resolved.binaryLobbyMismatch && (serverProtocol === null || resolved.binaryProtocol !== serverProtocol || resolved.lobbyProtocol !== serverProtocol)) {
      const detail = serverProtocol !== null
        ? `Update required — your bundled game binary (Protocol v${resolved.binaryProtocol}) does not match the live server (Protocol v${serverProtocol}), so online matches will disconnect.`
        : `Update required — your game binary (Protocol v${resolved.binaryProtocol}) does not match the desktop lobby (Protocol v${resolved.lobbyProtocol}), so online matches will disconnect.`;
      return {
        status: 'mismatch',
        mismatch: true,
        reason: 'binary_lobby_mismatch',
        clientProtocol: resolved.binaryProtocol,
        serverProtocol,
        binaryProtocol: resolved.binaryProtocol,
        lobbyProtocol: resolved.lobbyProtocol,
        headline: 'Update required',
        detail,
        shortBadge: `Protocol v${resolved.binaryProtocol} \u2260 v${serverProtocol !== null ? serverProtocol : resolved.lobbyProtocol}`,
        canHostOnline: false,
        canJoinOnline: false,
        canReadyOrStartOnline: false,
      };
    }

    if (online && clientProtocol !== null && serverProtocol !== null) {
      if (clientProtocol !== serverProtocol) {
        const clientOutdated = clientProtocol < serverProtocol;
        const reason = clientOutdated ? 'client_outdated' : 'server_outdated';
        const headline = isElectron
          ? (clientOutdated ? 'Update required' : 'Protocol mismatch')
          : 'Reload required';
        const detail = isElectron
          ? (clientOutdated
              ? `Update required — your client (Protocol v${clientProtocol}) does not match the live server (Protocol v${serverProtocol}), so online matches will disconnect.`
              : `Protocol mismatch — your client (Protocol v${clientProtocol}) is newer than the live server (Protocol v${serverProtocol}), so online matches will disconnect.`)
          : `Update required — this browser page (Protocol v${clientProtocol}) does not match the live server (Protocol v${serverProtocol}). Reload to update before joining online matches.`;
        return {
          status: 'mismatch',
          mismatch: true,
          reason,
          clientProtocol,
          serverProtocol,
          binaryProtocol: resolved.binaryProtocol,
          lobbyProtocol: resolved.lobbyProtocol,
          headline,
          detail,
          shortBadge: `Protocol v${clientProtocol} \u2260 v${serverProtocol}`,
          canHostOnline: false,
          canJoinOnline: false,
          canReadyOrStartOnline: false,
        };
      }
      return {
        status: 'compatible',
        mismatch: false,
        reason: 'ok',
        clientProtocol,
        serverProtocol,
        binaryProtocol: resolved.binaryProtocol,
        lobbyProtocol: resolved.lobbyProtocol,
        headline: '',
        detail: '',
        shortBadge: '',
        canHostOnline: true,
        canJoinOnline: true,
        canReadyOrStartOnline: true,
      };
    }

    if (rejectedVersionMismatch) {
      const clientPart = clientProtocol !== null ? ` (Protocol v${clientProtocol})` : '';
      const serverPart = serverProtocol !== null ? ` (Protocol v${serverProtocol})` : '';
      return {
        status: 'mismatch',
        mismatch: true,
        reason: 'rejected_version_mismatch',
        clientProtocol,
        serverProtocol,
        binaryProtocol: resolved.binaryProtocol,
        lobbyProtocol: resolved.lobbyProtocol,
        headline: isElectron ? 'Update required' : 'Reload required',
        detail: isElectron
          ? `Update required — your client${clientPart} does not match the live server${serverPart}, so online matches will disconnect.`
          : `Update required — this page${clientPart} does not match the live server${serverPart}. Reload to update before joining online matches.`,
        shortBadge: clientProtocol !== null && serverProtocol !== null
          ? `Protocol v${clientProtocol} \u2260 v${serverProtocol}`
          : 'Protocol mismatch',
        canHostOnline: false,
        canJoinOnline: false,
        canReadyOrStartOnline: false,
      };
    }

    return {
      status: 'unknown',
      mismatch: false,
      reason: 'unknown',
      clientProtocol,
      serverProtocol,
      binaryProtocol: resolved.binaryProtocol,
      lobbyProtocol: resolved.lobbyProtocol,
      headline: '',
      detail: '',
      shortBadge: '',
      canHostOnline: true,
      canJoinOnline: true,
      canReadyOrStartOnline: true,
    };
  }

  function evaluateSeatProtocol(peerProtocol, serverProtocol) {
    const peer = normalizeProtocolNumber(peerProtocol);
    const server = normalizeProtocolNumber(serverProtocol);
    if (peer === null || server === null || peer === server) {
      return {
        mismatch: false,
        peerProtocol: peer,
        serverProtocol: server,
        badgeText: '',
        tooltip: '',
      };
    }
    const outdated = peer < server;
    return {
      mismatch: true,
      peerProtocol: peer,
      serverProtocol: server,
      badgeText: outdated ? `Outdated v${peer}` : `Protocol v${peer}`,
      tooltip: outdated
        ? `Client is outdated (Protocol v${peer}; live server requires v${server}) and must update before playing online.`
        : `Client protocol mismatch (Protocol v${peer}; live server uses v${server}).`,
    };
  }

  function findMismatchedLobbySeats(seats, serverProtocol, lookupPeerProtocol) {
    const server = normalizeProtocolNumber(serverProtocol);
    if (!Array.isArray(seats) || server === null || typeof lookupPeerProtocol !== 'function') {
      return [];
    }
    const out = [];
    for (let i = 0; i < seats.length; i++) {
      const seat = seats[i];
      if (!seat || (seat.role !== 'you' && seat.role !== 'human')) continue;
      const peerProto = normalizeProtocolNumber(lookupPeerProtocol(seat, i));
      if (peerProto !== null && peerProto !== server) {
        out.push({
          seatIndex: i,
          name: typeof seat.name === 'string' && seat.name ? seat.name : `Seat ${i + 1}`,
          peerProtocol: peerProto,
          serverProtocol: server,
        });
      }
    }
    return out;
  }

  return {
    MIN_PROTOCOL,
    MAX_PROTOCOL,
    normalizeProtocolNumber,
    parseBinaryProtocolVersion,
    extractServerProtocol,
    resolveClientProtocol,
    evaluateProtocolCompatibility,
    evaluateSeatProtocol,
    findMismatchedLobbySeats,
    parseAppSemver,
    normalizeAppVersion,
    compareAppSemver,
    extractServerAppVersion,
    evaluateAppVersionFreshness,
    resolveOutdatedBannerCta,
  };
});
