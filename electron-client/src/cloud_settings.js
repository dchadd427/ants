'use strict';

function createCloudSettings({ getActiveServerUrl, fetchHubSessionCookieHeader }) {
  async function fetchCloudSettings() {
    const baseUrl = getActiveServerUrl();
    let targetOrigin = '';
    try {
      targetOrigin = new URL(baseUrl).origin;
    } catch (_err) {
      return { ok: false, status: 0, settings: null, updated: 0 };
    }
    const cookieHeader = await fetchHubSessionCookieHeader(baseUrl);
    if (!cookieHeader) {
      return { ok: false, status: 401, settings: null, updated: 0 };
    }
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), 4000);
    try {
      const response = await fetch(`${baseUrl}/hub/settings`, {
        method: 'GET',
        cache: 'no-store',
        redirect: 'error',
        headers: {
          Accept: 'application/json',
          Origin: targetOrigin,
          'Sec-Fetch-Site': 'same-origin',
          Cookie: cookieHeader,
        },
        signal: controller.signal,
      });
      if (!response.ok) {
        return { ok: false, status: response.status, settings: null, updated: 0 };
      }
      const data = await response.json();
      if (!data || typeof data !== 'object' || !data.settings || typeof data.settings !== 'object') {
        return { ok: true, status: response.status, settings: {}, updated: 0 };
      }
      return {
        ok: true,
        status: response.status,
        settings: data.settings,
        updated: typeof data.updated === 'number' ? data.updated : 0,
      };
    } catch (_err) {
      return { ok: false, status: 0, settings: null, updated: 0 };
    } finally {
      clearTimeout(timer);
    }
  }

  async function saveCloudSettings(patch) {
    if (!patch || typeof patch !== 'object' || Array.isArray(patch)) {
      return { ok: false, status: 400, settings: null, updated: 0 };
    }
    const baseUrl = getActiveServerUrl();
    let targetOrigin = '';
    try {
      targetOrigin = new URL(baseUrl).origin;
    } catch (_err) {
      return { ok: false, status: 0, settings: null, updated: 0 };
    }
    const cookieHeader = await fetchHubSessionCookieHeader(baseUrl);
    if (!cookieHeader) {
      return { ok: false, status: 401, settings: null, updated: 0 };
    }
    let body = '';
    try {
      body = JSON.stringify(patch);
    } catch (_err) {
      return { ok: false, status: 400, settings: null, updated: 0 };
    }
    if (Buffer.byteLength(body, 'utf8') > 4096) {
      return { ok: false, status: 413, settings: null, updated: 0 };
    }
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), 4000);
    try {
      const response = await fetch(`${baseUrl}/hub/settings`, {
        method: 'PUT',
        cache: 'no-store',
        redirect: 'error',
        headers: {
          Accept: 'application/json',
          'Content-Type': 'application/json',
          Origin: targetOrigin,
          'Sec-Fetch-Site': 'same-origin',
          Cookie: cookieHeader,
        },
        body,
        signal: controller.signal,
      });
      if (!response.ok) {
        return { ok: false, status: response.status, settings: null, updated: 0 };
      }
      const data = await response.json();
      return {
        ok: true,
        status: response.status,
        settings: data && data.settings && typeof data.settings === 'object' ? data.settings : {},
        updated: data && typeof data.updated === 'number' ? data.updated : 0,
      };
    } catch (_err) {
      return { ok: false, status: 0, settings: null, updated: 0 };
    } finally {
      clearTimeout(timer);
    }
  }

  return { fetchCloudSettings, saveCloudSettings };
}

module.exports = { createCloudSettings };
