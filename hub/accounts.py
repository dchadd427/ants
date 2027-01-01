"""Same-origin account endpoints. Password work and SMTP never block the hub loop."""
import asyncio
import hashlib
import hmac
import http.client
import json
import re
import secrets
from pathlib import Path

from . import http as web, limits, login, mailer, nickrules, turnstile
from .store import StoreError, accounts as db

PAGE = Path(__file__).with_name("accounts.html").read_text(encoding="utf8")
EMAIL = re.compile(r"[a-z0-9_+%-]+(?:\.[a-z0-9_+%-]+)*@(?:[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?\.)+[a-z]{2,63}")
GENERATED_NAME = re.compile(r"ant[0-9a-f]{10}\Z")
LEGACY_GENERATED_NAME = re.compile(r"Ant[0-9a-f]{10}\Z")
MANAGE = {"link-email", "link-discord", "unlink-email", "unlink-discord", "delete-account",
          "check-username", "set-username", "merge-preview", "confirm-merge"}
ACTIONS = {"register", "verify-email", "login", "forgot-password", "reset-password"} | MANAGE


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
        self.rates = {action: limits.SlidingWindow(30, 60) if action == "check-username" else limits.SlidingWindow(8, 300)
                      for action in ACTIONS}
        self.work = asyncio.Semaphore(2)
        self.lock = asyncio.Lock()
        self.pending = set()

    def _needs_username(self, account, profile=None):
        if profile is None:
            profile = self.store.profile(account)
        if profile is None:
            return False
        uname = profile.username.lower() if LEGACY_GENERATED_NAME.fullmatch(profile.username) else profile.username
        if not GENERATED_NAME.fullmatch(uname):
            return False
        return self.hub.chat.nicknames.row(account) is None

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

    def desktop_page(self, raw_code, user_code, csrf_token):
        nonce = secrets.token_hex(16)
        html = (
            PAGE.replace("@NONCE@", nonce)
            .replace("@DESKTOP_CODE@", raw_code)
            .replace("@DESKTOP_USER_CODE@", user_code)
            .replace("@DESKTOP_CSRF@", csrf_token)
            .replace("@DESKTOP_HIDDEN@", "")
        )
        return nonce, html

    async def handle(self, request, reader, address):
        path, query = request.split()
        action = path.removeprefix("/hub/auth/")
        if action == "account" and request.method == "GET":
            nonce = secrets.token_hex(16)
            policy = (f"default-src 'none'; script-src 'nonce-{nonce}' https://challenges.cloudflare.com; "
                      "frame-src https://challenges.cloudflare.com; connect-src 'self'; style-src 'unsafe-inline'; "
                      "frame-ancestors 'none'; base-uri 'none'; form-action 'none'")
            page = (
                PAGE.replace("@NONCE@", nonce)
                .replace("@DESKTOP_CODE@", "")
                .replace("@DESKTOP_USER_CODE@", "")
                .replace("@DESKTOP_CSRF@", "")
                .replace("@DESKTOP_HIDDEN@", " hidden")
            )
            return web.response(200, page=page,
                                headers={"Content-Security-Policy": policy, "Referrer-Policy": "no-referrer"})
        if action == "methods" and request.method == "GET" and self.auth.same_origin(request, False):
            who = await self.auth.identify(request.headers)
            methods = account = None
            if who:
                dressed = await self.hub.run_db(self.hub.chat.nicknames.dress, who)
                methods = await self.hub.run_db(db.methods, self.store, who.account_id)
                email = await self.hub.run_db(db.email_address, self.store, who.account_id) if methods["email"] else None
                needs_username = await self.hub.run_db(self._needs_username, who.account_id)
                account = {"name": dressed.name, "emailHint": mailer.mask_email(email),
                           "needsUsername": needs_username}
            return web.response(200, {"methods": methods, "account": account, "site": self.hub.admission.site,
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
        run = self.hub.run_db
        if action in MANAGE:
            who = await self.auth.identify(request.headers)
            if not who:
                raise web.HttpError(401, "login")
            if action == "delete-account":
                return await self.delete_account(who, address, data, request.headers)
            if action == "check-username":
                return await self.check_username(who, data)
            if action == "set-username":
                return await self.set_username(who, data)
            if action == "merge-preview":
                return await self.merge_preview(who, data)
            if action == "confirm-merge":
                return await self.confirm_merge(who, address, data, request.headers)
            if action in ("unlink-email", "unlink-discord"):
                return await self.unlink(who.account_id, action)
            if action == "link-discord":
                current_methods = await run(db.methods, self.store, who.account_id)
                if not self.auth.cfg.login_on or current_methods["discord"]:
                    raise web.HttpError(400, "discord")
                state = secrets.token_hex(16)
                ttl = self.hub.limits.state_seconds
                back = "popup" if data.get("next") == "popup" else "home"
                self.auth.states[login.digest(state)] = (self.store.clock() + ttl, back, "", "", who.session)
                while len(self.auth.states) > self.hub.limits.login_states_max:
                    self.auth.states.popitem(last=False)
                return web.response(200, {"url": self.auth.discord.authorize_url(state, prompt="consent")},
                                    {"Set-Cookie": login.cookie_line(login.STATE_COOKIE, state, int(ttl), "Lax")})
        if action in ("register", "forgot-password", "link-email"):
            await self.challenge(data, action)
        email = data.get("email", "").strip().lower()
        valid = len(email) <= 254 and len(email.partition("@")[0]) <= 64 and EMAIL.fullmatch(email)
        ok = web.response(200, {"ok": True})
        if action == "forgot-password":
            if valid and self.mail.enabled:
                # A real SMTP round trip must not reveal whether the account exists.
                self._spawn_mail(self.reset_mail(email))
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
        desktop_code = data.get("desktopCode", "") if action == "login" else ""
        desktop_csrf = data.get("desktopCsrf", "") if action == "login" else ""
        is_desktop = bool(desktop_code or desktop_csrf)
        if is_desktop and (not login.VALUE.fullmatch(desktop_code) or not login.VALUE.fullmatch(desktop_csrf)):
            raise web.HttpError(400, "desktop_expired")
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
            desktop_poll = None
            kind = "web"
            if is_desktop:
                wall = self.store.clock()
                await self.auth.sweep_desktop_async(wall)
                code_key = login.digest(desktop_code)
                csrf_key = login.digest(desktop_csrf)
                confirm_entry = self.auth.desktop_confirms.get(csrf_key)
                code_entry = self.auth.desktop_codes.get(code_key)
                poll_entry = self.auth.desktop_polls.get(code_entry[1]) if code_entry is not None else None
                if (confirm_entry is None or confirm_entry[0] <= wall or confirm_entry[1] != code_key
                        or code_entry is None or code_entry[0] <= wall
                        or poll_entry is None or poll_entry["exp"] <= wall or poll_entry["done"]):
                    raise web.HttpError(400, "desktop_expired")
                self.auth.desktop_codes.pop(code_key, None)
                self.auth.desktop_confirms.pop(csrf_key, None)
                desktop_poll = poll_entry
                kind = poll_entry["kind"]
            value = secrets.token_hex(16)
            policy = self.hub.limits
            profile = await run(self.store.profile, account)
            if profile is not None and db.local(account) and LEGACY_GENERATED_NAME.fullmatch(profile.username):
                fixed = profile.username.lower()
                await run(self.store.set_profile, account, fixed, profile.display, policy.profiles_total)
                profile = profile._replace(username=fixed)
            name = profile.username if profile else "ant" + secrets.token_hex(5)
            if not profile:
                await run(self.store.set_profile, account, name, "", policy.profiles_total)
            await run(self.store.add_session, login.digest(value), account, name, policy.session_seconds,
                      policy.sessions_per_account, policy.sessions_total, kind)
            if hasattr(self.auth, "_sync_role_link"):
                await self.auth._sync_role_link(account)
            if self.auth.pictures is not None:
                await self.auth.pictures.want_async(account)
            if desktop_poll is not None:
                now = self.store.clock()
                await self.auth.sweep_desktop_async(now)
                if desktop_poll["exp"] <= now or desktop_poll["done"]:
                    await self.auth.drop_orphan_desktop_session_async(value, kind)
                    raise web.HttpError(400, "desktop_expired")
                desktop_poll["done"] = True
                desktop_poll["token"] = value
                desktop_poll["exp"] = now + policy.desktop_pickup_seconds
                self.auth.log.event("login", tag=self.auth.log.tag(address))
                return web.response(200, {"ok": True, "desktopDone": True},
                                    {"Set-Cookie": self.auth.clear(login.STATE_COOKIE, "Lax")})
            cookie = login.cookie_line(login.COOKIE, value, int(policy.session_seconds), "Strict")
            payload = {"ok": True}
            if action == "verify-email":
                payload["needsUsername"] = await run(self._needs_username, account)
                payload["name"] = name
            return web.response(200, payload, {"Set-Cookie": cookie})

    async def check_username(self, who, data):
        nicknames = self.hub.chat.nicknames
        raw = data.get("username", "")
        result, nick = await self.hub.run_db(nicknames.check_nick, who.account_id, raw, nicknames.wall())
        payload = {"ok": bool(result["ok"]), "why": result.get("why", ""), "username": nick or ""}
        if "until" in result:
            payload["until"] = result["until"]
        return web.response(200, payload)

    async def set_username(self, who, data):
        run = self.hub.run_db
        nicknames = self.hub.chat.nicknames
        if await run(self.store.is_banned, who.account_id):
            raise web.HttpError(403, "banned")
        if not nicknames.saves.take(who.account_id, self.hub.clock()):
            raise web.HttpError(429, "rate")
        raw = data.get("username", "")
        now = nicknames.wall()

        def _apply():
            nick_field, new_nick = nicknames.check_nick(who.account_id, raw, now)
            if not nick_field["ok"] or not new_nick:
                return False, nick_field, "", ""
            row = nicknames.row(who.account_id)
            tag = row.tag if row is not None else ""
            saved, saved_field = nicknames.save(who.account_id, new_nick, tag, now, nick_field)
            if not saved:
                return False, saved_field, "", ""
            return True, saved_field, new_nick, nickrules.shown(new_nick, tag)

        async with self.lock:
            ok, result, new_nick, shown = await run(_apply)
        if not ok:
            why = result.get("why", "chars")
            status = 503 if why == "busy" else 400
            raise web.HttpError(status, why)
        self.hub.chat.presence.clear_guest_name_collisions(new_nick)
        await nicknames.changed_async(who.account_id, run)
        return web.response(200, {"ok": True, "username": new_nick, "shown": shown})

    async def unlink(self, account, action):
        run = self.hub.run_db
        discord = action == "unlink-discord"
        async with self.lock:
            status = await run(db.unlink_discord if discord else db.unlink_email, self.store, account)
            if status != "ok":
                raise web.HttpError(400, status)
            if discord:
                if hasattr(self.hub.chat.roles, "set_discord_link"):
                    self.hub.chat.roles.set_discord_link(account, None, notify=True)
                await run(self.store.clear_picture, account)
                await self.auth.sync_pictures_async()
                if self.auth.pictures is not None:
                    self.auth.pictures.absent(account)
            methods = await run(db.methods, self.store, account)
        return web.response(200, {"ok": True, "methods": methods})

    async def delete_account(self, who, address, data, headers):
        if data.get("confirm", "").strip().upper() != "DELETE":
            raise web.HttpError(400, "confirm")
        run = self.hub.run_db
        stored = await run(db.password_of, self.store, who.account_id)
        if stored is not None:
            password = data.get("password", "")
            if not 10 <= len(password) <= 256 or not password.isprintable():
                raise web.HttpError(401, "credentials")
            async with self.work:
                hashed = await asyncio.to_thread(password_hash, password, stored)
            if not hmac.compare_digest(stored, hashed):
                raise web.HttpError(401, "credentials")
        # A reset, logout or newly verified email during the hash must invalidate this check.
        async with self.lock:
            if not await self.auth.identify(headers):
                raise web.HttpError(401, "login")
            if stored != await run(db.password_of, self.store, who.account_id):
                raise web.HttpError(401, "credentials")
            return await self.auth.forget_account(who, address)

    def _describe_profile(self, profile, nick):
        if nick is not None:
            return {"name": nick[0], "tag": nick[1] or "", "hasCustomName": True}
        if profile is not None:
            username, display, pick = profile
            shown = display if (pick == "display" and display) else username
            uname = username.lower() if LEGACY_GENERATED_NAME.fullmatch(username) else username
            custom = bool(display) or not GENERATED_NAME.fullmatch(uname)
            return {"name": shown, "tag": "", "hasCustomName": custom}
        return {"name": "Player", "tag": "", "hasCustomName": False}

    async def merge_preview(self, who, data):
        token = data.get("token", "")
        if not login.POLL_TOKEN.fullmatch(token):
            raise web.HttpError(400, "token")
        status, info = await self.hub.run_db(db.preview_merge, self.store, login.digest(token), who.account_id)
        if status == "wrong_account":
            raise web.HttpError(403, "wrong_account")
        if status == "restricted":
            raise web.HttpError(403, "restricted")
        if status != "ok":
            raise web.HttpError(400, "token")
        target_view = self._describe_profile(info["target_profile"], info["target_nick"])
        source_view = self._describe_profile(info["source_profile"], info["source_nick"])
        source_view["emailHint"] = mailer.mask_email(info["email"])
        choose_profile = bool(
            source_view["hasCustomName"]
            and (source_view["name"] != target_view["name"] or source_view["tag"] != target_view["tag"])
        )
        return web.response(200, {
            "ok": True,
            "target": target_view,
            "source": source_view,
            "chooseProfile": choose_profile,
            "expiresIn": info["expires_in"],
        })

    async def confirm_merge(self, who, address, data, headers):
        token = data.get("token", "")
        if not login.POLL_TOKEN.fullmatch(token):
            raise web.HttpError(400, "token")
        keep = data.get("keep", "target")
        if keep not in ("target", "source"):
            raise web.HttpError(400, "body")
        run = self.hub.run_db
        async with self.lock:
            status, merged = await run(db.confirm_merge, self.store, login.digest(token), who.account_id, keep)
            if status == "wrong_account":
                raise web.HttpError(403, "wrong_account")
            if status == "restricted":
                raise web.HttpError(403, "restricted")
            if status != "ok":
                raise web.HttpError(400, "token")
            target = merged["target"]
            source = merged["source"]
            methods = await run(db.methods, self.store, target)
            fresh = await self.auth.identify(headers) or who
            dressed = await run(self.hub.chat.nicknames.dress, fresh)
        self.hub.end_logins(account=source)
        if hasattr(self.hub.chat.roles, "set_discord_link"):
            self.hub.chat.roles.set_discord_link(source, None, notify=False)
        self.hub.chat.commands.forget(source)
        await self.hub.chat.people.forget_async(source, run)
        await self.hub.chat.follows.forget_async(source, run)
        await self.hub.chat.messages.forget_async(source, run)
        await self.auth.sync_pictures_async()
        if hasattr(self.hub.chat.roles, "refresh_discord_link"):
            await self.hub.chat.roles.refresh_discord_link(target, notify=True)
        if self.auth.pictures is not None:
            await self.auth.pictures.want_async(target)
        await self.hub.chat.reactions.reload_ring_async(run)
        if merged.get("chosen_nick"):
            self.hub.chat.presence.clear_guest_name_collisions(merged["chosen_nick"])
        await self.hub.chat.nicknames.changed_async(target, run)
        await self.hub.ensure_secret_async()
        self.hub.log.event(
            "account_merge",
            tag=self.hub.log.tag(address),
            target=self.hub.chat.ref(target),
            source=self.hub.chat.ref(source),
            keep=keep,
        )
        return web.response(200, {
            "ok": True,
            "methods": methods,
            "account": {"name": dressed.name, "emailHint": mailer.mask_email(merged["email"])},
        })

    def _spawn_mail(self, coro):
        if len(self.pending) >= 32:
            coro.close()
            return False
        task = asyncio.create_task(coro)
        self.pending.add(task)
        task.add_done_callback(self.pending.discard)
        return True

    async def reset_mail(self, email):
        try:
            await self.deliver(email, "reset", None, None)
        except StoreError:
            self.hub.log.event("error", where="reset_mail", kind="database")

    async def link_merge_mail(self, email, token, digest):
        try:
            url = f"{self.auth.cfg.origin}/hub/auth/account#merge={token}"
            subject, body, html = mailer.build_merge_email(url)
            sent = await asyncio.to_thread(self.mail.send, email, subject, body, html=html)
            if not sent:
                await self.hub.run_db(db.cancel_merge, self.store, digest)
                self.hub.log.event("error", where="link_merge_mail", kind="mail")
        except (ValueError, OSError, StoreError):
            self.hub.log.event("error", where="link_merge_mail", kind="mail")

    async def link_conflict_mail(self, email):
        try:
            subject, body, html = mailer.build_link_conflict_email(self.auth.cfg.origin)
            sent = await asyncio.to_thread(self.mail.send, email, subject, body, html=html)
            if not sent:
                self.hub.log.event("error", where="link_conflict_mail", kind="mail")
        except (ValueError, OSError):
            self.hub.log.event("error", where="link_conflict_mail", kind="mail")

    async def deliver(self, email, purpose, hashed, session):
        token = secrets.token_hex(32)
        digest = login.digest(token)
        status = await self.hub.run_db(db.issue_status, self.store, purpose, email, hashed, digest, session)
        if status == "merge_issued":
            if session and self.mail.enabled:
                # Send merge confirmation asynchronously so timing and SMTP errors never reveal existence.
                if not self._spawn_mail(self.link_merge_mail(email, token, digest)):
                    await self.hub.run_db(db.cancel_merge, self.store, digest)
            else:
                await self.hub.run_db(db.cancel_merge, self.store, digest)
            return
        if status == "email_conflict":
            if session and self.mail.enabled:
                # Send conflict guidance asynchronously so timing and SMTP errors never reveal existence.
                self._spawn_mail(self.link_conflict_mail(email))
            return
        if status != "issued":
            return
        url = f"{self.auth.cfg.origin}/hub/auth/account#{purpose}={token}"
        subject, body, html = mailer.build_account_email(purpose, url, linking=bool(session))
        if not await asyncio.to_thread(self.mail.send, email, subject, body, html=html):
            await self.hub.run_db(db.cancel, self.store, digest)
            if purpose == "verify":
                raise web.HttpError(503, "mail")
