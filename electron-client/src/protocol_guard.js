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
  };
});
