"""Same-origin account endpoints. Password work and SMTP never block the hub loop."""
import asyncio
import hashlib
import hmac
import http.client
import json
import re
import secrets
from pathlib import Path

from . import http as web, limits, login, turnstile
from .store import StoreError, accounts as db

PAGE = Path(__file__).with_name("accounts.html").read_text(encoding="utf8")
EMAIL = re.compile(r"[a-z0-9_+%-]+(?:\.[a-z0-9_+%-]+)*@(?:[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?\.)+[a-z]{2,63}")
ACTIONS = {"register", "verify-email", "login", "forgot-password", "reset-password", "link-email", "link-discord"}


def password_hash(password, stored=None):
    salt = bytes.fromhex(stored.split("$")[1]) if stored else secrets.token_bytes(16)
    key = hashlib.scrypt(password.encode(), salt=salt, n=2**15, r=8, p=3, maxmem=64 << 20, dklen=32)
    return "scrypt$" + salt.hex() + "$" + key.hex()


class Accounts:
    def __init__(self, sessions):
        self.auth = sessions
        self.hub = sessions.hub
        self.store = sessions.store
        if hasattr(self.store, "ensure_accounts"):
            self.store.ensure_accounts()
        self.mail = sessions.cfg.mailer
        self.rates = {action: limits.SlidingWindow(8, 300) for action in ACTIONS}
        self.work = asyncio.Semaphore(2)
        self.lock = asyncio.Lock()
        self.pending = set()

    async def challenge(self, data, action):
        admission = self.hub.admission
        if not admission.secret:
            return
        token = data.get("turnstileToken", data.get("cf-turnstile-response", ""))
        if not 1 <= len(token) <= 2048:
            raise web.HttpError(403, "challenge")
        try:
            result = await asyncio.to_thread(turnstile.siteverify, admission.secret, token)
        except (OSError, ValueError, http.client.HTTPException):
            raise web.HttpError(503, "challenge_unavailable") from None
        if (not isinstance(result, dict) or result.get("success") is not True
                or result.get("hostname") != admission.hostname or result.get("action") != action):
            raise web.HttpError(403, "challenge")

    async def serve(self, request, reader, address):
        try:
            return await self.handle(request, reader, address)
        except StoreError:
            raise web.HttpError(503, "busy") from None

    async def handle(self, request, reader, address):
        path, query = request.split()
        action = path.removeprefix("/hub/auth/")
        if action == "account" and request.method == "GET":
            nonce = secrets.token_hex(16)
            policy = (f"default-src 'none'; script-src 'nonce-{nonce}' https://challenges.cloudflare.com; "
                      "frame-src https://challenges.cloudflare.com; connect-src 'self'; style-src 'unsafe-inline'; "
                      "frame-ancestors 'none'; base-uri 'none'; form-action 'none'")
            return web.response(200, page=PAGE.replace("@NONCE@", nonce),
                                headers={"Content-Security-Policy": policy, "Referrer-Policy": "no-referrer"})
        if action == "methods" and request.method == "GET" and self.auth.same_origin(request, False):
            who = await self.auth.identify(request.headers)
            methods = await self.hub.run_db(db.methods, self.store, who.account_id) if who else None
            return web.response(200, {"methods": methods, "site": self.hub.admission.site,
                                      "discord": self.auth.cfg.login_on, "mail": self.mail.enabled})
        if action not in ACTIONS:
            raise web.HttpError(404, "path")
        if request.method == "GET" and action == "verify-email":
            data = login.params_of(query)
        else:
            if request.method != "POST":
                raise web.HttpError(405, "method")
            if not self.auth.same_origin(request, True):
                raise web.HttpError(403, "origin")
            if request.headers.get("content-type", "").split(";")[0] != "application/json":
                raise web.HttpError(415, "json")
            size = request.headers.get("content-length", "")
            if not login.DIGITS.fullmatch(size) or int(size) > 8192 or "transfer-encoding" in request.headers:
                raise web.HttpError(400, "body")
            try:
                raw = await asyncio.wait_for(reader.readexactly(int(size)), self.hub.limits.handshake_seconds)
                data = json.loads(raw.decode(), object_pairs_hook=login.no_duplicate_keys)
            except (ValueError, RecursionError, asyncio.IncompleteReadError, asyncio.TimeoutError):
                raise web.HttpError(400, "body") from None
        if not isinstance(data, dict) or any(not isinstance(v, str) for v in data.values()):
            raise web.HttpError(400, "body")
        if not self.rates[action].take(address, self.hub.clock()):
            raise web.HttpError(429, "rate")
        if action in ("register", "forgot-password"):
            await self.challenge(data, action)
        run = self.hub.run_db
        if action in ("link-email", "link-discord"):
            who = await self.auth.identify(request.headers)
            if not who:
                raise web.HttpError(401, "login")
            if action == "link-discord":
                if not self.auth.cfg.login_on or not db.local(who.account_id):
                    raise web.HttpError(400, "discord")
                state = secrets.token_hex(16)
                ttl = self.hub.limits.state_seconds
                back = "popup" if data.get("next") == "popup" else "home"
                self.auth.states[login.digest(state)] = (self.store.clock() + ttl, back, "", "", who.session)
                while len(self.auth.states) > self.hub.limits.login_states_max:
                    self.auth.states.popitem(last=False)
                return web.response(200, {"url": self.auth.discord.authorize_url(state, prompt="consent")},
                                    {"Set-Cookie": login.cookie_line(login.STATE_COOKIE, state, int(ttl), "Lax")})
        email = data.get("email", "").strip().lower()
        valid = len(email) <= 254 and len(email.partition("@")[0]) <= 64 and EMAIL.fullmatch(email)
        ok = web.response(200, {"ok": True})
        if action == "forgot-password":
            if valid and self.mail.enabled and len(self.pending) < 32:
                # A real SMTP round trip must not reveal whether the account exists.
                task = asyncio.create_task(self.reset_mail(email))
                self.pending.add(task)
                task.add_done_callback(self.pending.discard)
            return ok
        token = data.get("token", "")
        if action in ("verify-email", "reset-password") and not login.POLL_TOKEN.fullmatch(token):
            raise web.HttpError(400, "token")
        if action != "verify-email":
            password = data.get("password", "")
            if not 10 <= len(password) <= 256 or not password.isprintable():
                raise web.HttpError(401 if action == "login" else 400, "credentials")
            row = await run(db.credentials, self.store, email) if action == "login" and valid else None
            async with self.work:
                hashed = await asyncio.to_thread(password_hash, password, row[1] if row else None)
        if action in ("register", "link-email"):
            if not valid:
                raise web.HttpError(400, "email")
            if not self.mail.enabled:
                raise web.HttpError(503, "mail")
            if action == "register" and not self.hub.admission.register(address):
                raise web.HttpError(429, "rate")
            await self.deliver(email, "verify", hashed, who.session if action == "link-email" else None)
            return ok
        # Serialize final credential check and session creation against password changes.
        async with self.lock:
            if action == "login":
                if (not row or not hmac.compare_digest(row[1], hashed)
                        or row != await run(db.credentials, self.store, email)):
                    raise web.HttpError(401, "credentials")
                account = row[0]
            else:
                reset = action == "reset-password"
                account = await run(db.consume, self.store, login.digest(token),
                                    "reset" if reset else "verify", hashed if reset else None)
                if not account:
                    raise web.HttpError(400, "token")
                if reset:
                    self.hub.end_logins(account=account)
                    return ok
            value = secrets.token_hex(16)
            policy = self.hub.limits
            profile = await run(self.store.profile, account)
            name = profile.username if profile else "Ant" + secrets.token_hex(5)
            if not profile:
                await run(self.store.set_profile, account, name, "", policy.profiles_total)
            await run(self.store.add_session, login.digest(value), account, name, policy.session_seconds,
                      policy.sessions_per_account, policy.sessions_total)
            cookie = login.cookie_line(login.COOKIE, value, int(policy.session_seconds), "Strict")
            return web.response(200, {"ok": True}, {"Set-Cookie": cookie})

    async def reset_mail(self, email):
        try:
            await self.deliver(email, "reset", None, None)
        except StoreError:
            self.hub.log.event("error", where="reset_mail", kind="database")

    async def deliver(self, email, purpose, hashed, session):
        token = secrets.token_hex(32)
        digest = login.digest(token)
        if not await self.hub.run_db(db.issue, self.store, purpose, email, hashed, digest, session):
            return
        subject = "Verify your email" if purpose == "verify" else "Reset your password"
        url = f"{self.auth.cfg.origin}/hub/auth/account#{purpose}={token}"
        body = f"{subject} for Ants & Uncles:\n{url}\n\nOnly continue if you requested this yourself."
        if not await asyncio.to_thread(self.mail.send, email, subject, body):
            await self.hub.run_db(db.cancel, self.store, digest)
            if purpose == "verify":
                raise web.HttpError(503, "mail")
