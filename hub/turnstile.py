"""Browser admission. Only opaque, address-bound passes survive verification."""
import asyncio
import collections
import html
import http.client as client
import json
import secrets
import threading
import urllib.parse

from . import http, limits


def siteverify(secret, token, remoteip=None):
    conn = client.HTTPSConnection("challenges.cloudflare.com", timeout=3)
    try:
        fields = {"secret": secret, "response": token}
        if remoteip:
            fields["remoteip"] = remoteip
        body = urllib.parse.urlencode(fields)
        conn.request("POST", "/turnstile/v0/siteverify", body,
                     {"Content-Type": "application/x-www-form-urlencoded"})
        response = conn.getresponse()
        if response.status != 200:
            raise OSError("verification unavailable")
        return json.loads(response.read(16384))
    finally:
        conn.close()


class Admission:
    def __init__(self, clock, cfg, policy):
        self.clock = clock
        self.hostname = urllib.parse.urlsplit(cfg.origin).hostname
        self.secret = cfg.turnstile_secret_key
        self.site = cfg.turnstile_site_key if self.secret else ""
        self.ttl = cfg.turnstile_guest_ttl
        self.passes = collections.OrderedDict()
        self.attempts = limits.SlidingWindow(10, 60)
        self.joins = limits.SlidingWindow(policy.guest_joins_per_minute, 60)
        self.registrations = limits.SlidingWindow(policy.registrations_per_hour, 3600)
        self.registration_lock = threading.Lock()

    def register(self, address):
        # Profile creation can run in a database worker.
        with self.registration_lock:
            return self.registrations.take(address, self.clock())

    def trusted(self, headers, address, action="guest"):
        token = headers.get("x-ants-" + action, "")
        item = self.passes.get(token)
        if item and item[:2] == (address, action) and item[2] > self.clock():
            if action == "login":
                del self.passes[token]
            return True
        return False

    def join(self, headers, address, who):
        if who is not None:
            return
        if not self.joins.take(address, self.clock()):
            raise http.HttpError(429, "guest_rate", {"Retry-After": "60"})
        if self.site and "origin" in headers and not self.trusted(headers, address):
            raise http.HttpError(403, "challenge")

    async def verify(self, headers, address, remoteip=None):
        if not self.site:
            return http.response(204)
        if not self.attempts.take(address, self.clock()):
            raise http.HttpError(429, "challenge_rate")
        action = headers.get("x-ants-action", "guest")
        token = headers.get("x-turnstile-token", "").strip()
        if action not in ("guest", "login") or not 1 <= len(token) <= 2048:
            raise http.HttpError(403, "challenge")
        try:
            result = await asyncio.wait_for(asyncio.to_thread(siteverify, self.secret, token, remoteip), 4)
        except (OSError, ValueError, client.HTTPException, asyncio.TimeoutError):
            raise http.HttpError(503, "challenge_unavailable") from None
        if (not isinstance(result, dict) or result.get("success") is not True
                or result.get("hostname") != self.hostname or result.get("action") != action):
            raise http.HttpError(403, "challenge")
        value = secrets.token_hex(16)
        ttl = self.ttl if action == "guest" else 120
        self.passes[value] = (address, action, self.clock() + ttl)
        if len(self.passes) > 20000:
            self.passes.popitem(last=False)
        cookie = f"__Host-ants_{action}={value}; Path=/; Max-Age={ttl}; HttpOnly; Secure; SameSite=Lax"
        return http.response(204, headers={"Set-Cookie": cookie})

    def widget(self, action):
        nonce = secrets.token_hex(16)
        policy = (f"default-src 'none'; script-src 'nonce-{nonce}' https://challenges.cloudflare.com; "
                  "frame-src https://challenges.cloudflare.com; connect-src 'self'; "
                  "style-src 'unsafe-inline'; frame-ancestors 'self'; base-uri 'none'")
        page = f"""<!doctype html><meta charset="utf-8"><title>Verify to continue</title>
<body style="background:white;font:16px system-ui">
<p id="status">Verifying...</p><div class="cf-turnstile" data-sitekey="{html.escape(self.site)}"
 data-action="{action}" data-appearance="interaction-only" data-callback="verified"
 data-error-callback="failed"></div>
<script nonce="{nonce}" src="/front/turnstile.js" data-widget="{action}"></script>
<script nonce="{nonce}" src="https://challenges.cloudflare.com/turnstile/v0/api.js" async defer></script>"""
        return http.response(200, page=page, headers={"Content-Security-Policy": policy,
                                                      "Referrer-Policy": "no-referrer"})
