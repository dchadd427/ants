'use strict';

const { setTimeout: delay } = require('node:timers/promises');
const { isPinnedOriginUrl } = require('./server_policy');

function validStart(data, origin) {
  const prefix = origin + '/hub/login?desktop=';
  return data?.session_kind === 'web' &&
    isPinnedOriginUrl(data.login_url, origin) &&
    data.login_url.startsWith(prefix) &&
    /^[0-9a-f]{32}$/.test(data.login_url.slice(prefix.length)) &&
    typeof data.poll_token === 'string' && /^[0-9a-f]{64}$/.test(data.poll_token) &&
    typeof data.user_code === 'string' && /^[2-9A-HJ-NP-Z]{4}-[2-9A-HJ-NP-Z]{4}$/.test(data.user_code) &&
    Number.isSafeInteger(data.expires_in) && data.expires_in > 0;
}

function createDesktopLogin({ openExternal, showCode, verify, cookies, request = fetch, sleep = delay }) {
  let active;
  let pendingWrite;
  function cancel() {
    active?.abort();
    return pendingWrite?.catch(() => {});
  }
  async function login(origin) {
    if (active) return { ok: false, error: 'Sign-in is already in progress.' };
    const controller = new AbortController();
    active = controller;
    const { signal } = controller;
    const expired = { ok: false, error: 'Sign-in expired. Please try again.' };
    const failed = { ok: false, error: 'Could not complete Discord sign-in. Please try again.' };
    let timer;
    let committing = false;
    async function post(path, body) {
      const response = await request(origin + '/hub/desktop/' + path, {
        method: 'POST', redirect: 'error', cache: 'no-store',
        headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body),
        signal: AbortSignal.any([signal, AbortSignal.timeout(10000)]),
      });
      if (path === 'poll' && response.status === 404) return { status: 'expired' };
      if (!response.ok) throw new Error('Request failed');
      return response.json();
    }
    try {
      if (!isPinnedOriginUrl(origin, origin) || new URL(origin).origin !== origin) return failed;
      const start = await post('start', { session_kind: 'web' });
      signal.throwIfAborted();
      if (!validStart(start, origin)) return failed;
      timer = setTimeout(() => controller.abort('expired'), Math.min(start.expires_in, 300) * 1000);
      const dismiss = () => { if (!committing) controller.abort(); };
      showCode(start.user_code, signal).then(dismiss, dismiss);
      const canceled = new Promise((_, reject) => {
        signal.addEventListener('abort', () => reject(signal.reason), { once: true });
      });
      await Promise.race([openExternal(start.login_url), canceled]);
      for (;;) {
        await sleep(1750, undefined, { signal });
        signal.throwIfAborted();
        const result = await post('poll', { poll_token: start.poll_token });
        signal.throwIfAborted();
        const status = result.status ?? (result.done === true ? 'ready' : result.done === false ? 'pending' : '');
        if (status === 'pending') continue;
        if (status === 'expired') return expired;
        if (status === 'canceled') return { ok: false, canceled: true };
        if (status !== 'ready' || result.session_kind !== 'web' ||
            typeof result.token !== 'string' || !/^[0-9a-f]{32}$/.test(result.token) ||
            !Number.isSafeInteger(result.expires_in) || result.expires_in <= 0) return failed;

        // Verify only the new credential, never an existing account in the cookie jar.
        const name = '__Host-ants_hub';
        const identity = await verify(origin, name + '=' + result.token);
        signal.throwIfAborted();
        if (!identity.authed) return failed;
        committing = true;
        clearTimeout(timer);
        pendingWrite = cookies().set({
          url: origin, name, value: result.token, path: '/', secure: true, httpOnly: true,
          sameSite: 'strict', expirationDate: Date.now() / 1000 + result.expires_in,
        });
        await pendingWrite;
        signal.throwIfAborted();
        return { ok: true };
      }
    } catch {
      if (signal.reason === 'expired') return expired;
      return signal.aborted ? { ok: false, canceled: true } : failed;
    } finally {
      clearTimeout(timer);
      controller.abort();
      pendingWrite = null;
      active = null;
    }
  }
  return { login, cancel };
}

module.exports = { createDesktopLogin };
