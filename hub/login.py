"""The Discord login of the chat hub (docs/HUB_LOGIN.md, "Login"): who a visitor is, from one cookie and the one scope `identify`.

The pages (nginx passes these five, /hub/pic/<name>.png and /hub/ws to the hub, docker/nginx.conf):
  GET  /hub/login?next=home|room|admin|mapmaker|matches|match|popup[&id=<match id>]   a random state (128 bits, one use, 10 minutes) is kept here and in a short cookie, and the visitor is sent to Discord
  GET  /hub/callback               Discord sends the visitor back with a code: the state of the cookie, of the address and of this hub must be one, the code is exchanged (hub/discord.py),
                                   the id, the username and the display name are kept (a login: the SHA-256 of a random cookie value, the id, the username, 30 days; and the account's
                                   profile, refreshed at every login: the username, the display name if it has a usable one, and which of the two the account is shown by) and the
                                   visitor goes back to the front page
  GET  /hub/me                     who the cookie says the visitor is: what the welcome's `you` says (same origin only)
  POST /hub/logout                 ends this login (same origin only: the Origin and Sec-Fetch-Site of a page of the site)
  POST /hub/forget                 ends every login of the account and deletes its chat lines (same origin only), after the person's likes of replays were asked back at the game server's counts door (hub/likedoor.py;
                                   a door that is on and does not answer does not stop it: the answer says `"likes":"later"` and the hub asks again by its clock, see hub/likedoor.py); a ban or a mute stays, by id, whatever the account does
  GET  /hub/pic/<name>.png         the small copy of a Discord picture that hub/pictures.py kept (it is fetched after the callback has answered, never before; a login does not wait for it)
and, for a WebSocket, identify(): the login's cookie in the handshake is who the socket is for its whole life.

Rules that the tests hold (tests/scripts/test_hub_login.py, test_hub_likes.py): the return address is one of a fixed list of words and never what the visitor wrote (the word `match` brings a visitor back to that match's page,
and the one thing taken from the request for it is an id of the exact shape of a match id, `MATCH_ID`: an id that does not have it makes the way back /matches, and the address is made only from the id that was checked); a state is good for one callback whatever it
ends in; the cookie of the state is `__Host-` (a sibling subdomain cannot set it), so is the login's; a Discord that fails costs the visitor a calm page and the readers nothing; no
token, no code, no state, no cookie value, no id and no name is ever logged; a name is untrusted text (the username is checked as a name and refuses the login if it is not one; the display
name is cleaned by text.clean_shown and is never a reason to refuse or fail a login: one that cannot be shown is none, and the chat shows the username; both are only ever written into a JSON body).
"""
import asyncio
import collections
import hashlib
import hmac
import json
import re
import secrets
import urllib.parse

from . import config, discord as discordmod, gamedoor, http, limits as limitmod, pictures as picturesmod, nickrules, session, text
from .store import StoreError

COOKIE = "__Host-ants_hub"                  # the login: a random 128-bit value, Path=/, Secure, HttpOnly, SameSite=Strict (only its SHA-256 is kept)
STATE_COOKIE = "__Host-ants_oauth"          # the state of a login on its way: SameSite=Lax, because Discord's way back is a navigation from another site
VALUE = re.compile(r"[0-9a-f]{32}\Z")
POLL_TOKEN = re.compile(r"[0-9a-f]{64}\Z")  # 256-bit desktop handoff poll token
BEARER = re.compile(r"Bearer ([0-9a-f]{32})\Z")     # native desktop Authorization header carrying a 128-bit session token
DIGITS = re.compile(r"[0-9]{1,10}\Z")
DESKTOP_PREFIX = "/hub/desktop/"
CONFIRM_PATH = "/hub/login/confirm"
DESKTOP_MAX_BODY = 512
USER_CODE_ALPHABET = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ"
USER_CODE = re.compile(r"[2-9A-HJ-NP-Z]{4}-[2-9A-HJ-NP-Z]{4}\Z")
CODE = re.compile(r"[\x21-\x7e]{1,512}\Z")
NEXT = {"home": "/", "room": "/#room"}      # where the visitor goes back to: a fixed list, chosen by a word
NEXT["admin"] = "/admin"                    # (the admin page's "Log in with Discord": hub/admindoor.py)
NEXT["mapmaker"] = "/mapmaker"            # (the Map Maker's "Connect an AI" sheet: a person who is not logged in is sent back to the page that they came from, docs/MAP_AI.md)
NEXT["matches"] = "/matches"              # (the list of matches: a heart's "Log in with Discord", docs/REPLAY_COUNTS.md)
NEXT["match"] = "/match"                  # (one match's page: with `&id=<match id>`, which is checked, the way back is /match?id=<id>: `way_back`)
NEXT["popup"] = "/"                       # (the web lobby's OAuth popup: finishes with POPUP_DONE_HTML instead of redirecting to /, while error pages link safely to /)
MATCH_ID = re.compile(r"ants-[A-Za-z0-9_]{1,24}-[0-9]{8}-[0-9]{6}Z(?:-[0-9]{1,4})?\Z")      # the shape of a match's id (the only thing of the request that the address of `match` is made from)
DISCORD_EPOCH_MS = 1420070400000            # the time that the first bits of a Discord id count from
MAX_QUERY = 1500

PAGES = {                                   # kind -> (status, heading, line)
    "unavailable": (503, "Login unavailable, try again later", "The chat can still be read without logging in."),
    "rejected": (400, "That login did not work", "Go back to the front page and press Log in again."),
    "expired": (400, "That login has run out", "It was used already, or it is older than ten minutes. Go back to the front page and press Log in again."),
    "cookie": (400, "Your browser did not keep the login cookie", "Allow cookies for this site and press Log in again."),
    "denied": (400, "Login cancelled", "Nothing was kept. The chat can still be read without logging in."),
    "name": (400, "This Discord name cannot be used here", "The chat takes names of lower-case letters, digits, underscores and dots."),
    "reserved": (400, "This Discord name cannot be used here", "It looks too much like a name that the chat keeps for itself. Change your Discord username and log in again."),
    "busy": (429, "Too many tries", "Wait a minute and press Log in again."),
    "site": (403, "Log in from the front page", "Open the front page and press Log in there."),
}
_AUTH_PAGE_CSS = (
    "*{box-sizing:border-box}"
    "body{margin:0;min-height:100vh;display:flex;align-items:center;justify-content:center;"
    "font:15px/1.55 Inter,system-ui,-apple-system,Segoe UI,Roboto,sans-serif;color:#e6edf7;"
    "background:radial-gradient(ellipse at top,#132238 0%,#070b11 65%)}"
    "main{width:min(460px,calc(100% - 32px));margin:16px;padding:28px 28px 26px;"
    "background:rgba(15,23,35,.92);border:1px solid rgba(148,163,184,.2);border-radius:14px;"
    "box-shadow:0 20px 50px rgba(0,0,0,.55),inset 0 1px 0 rgba(255,255,255,.06)}"
    "h1{margin:0 0 10px;font-size:21px;font-weight:700;line-height:1.3;letter-spacing:-.01em;color:#f5c542}"
    "p{margin:0 0 18px;color:#cbd5e1}"
    ".code{margin:18px 0;padding:14px 16px;font:700 28px/1.2 ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;"
    "letter-spacing:.14em;text-align:center;color:#fde68a;background:rgba(7,11,17,.85);"
    "border:1px solid rgba(245,197,66,.4);border-radius:10px}"
    "a,button{display:inline-flex;align-items:center;justify-content:center;min-height:42px;padding:0 18px;"
    "font:600 14px/1 Inter,system-ui,sans-serif;cursor:pointer;color:#052e16;"
    "background:linear-gradient(135deg,#22c55e,#16a34a);border:1px solid rgba(34,197,94,.55);"
    "border-radius:9px;text-decoration:none;box-shadow:0 4px 14px rgba(34,197,94,.28);transition:filter .15s}"
    "a:hover,button:hover{filter:brightness(1.08)}"
    "a:focus-visible,button:focus-visible{outline:2px solid #f5c542;outline-offset:3px}"
    ".note{margin:16px 0 0;font-size:13px;color:#94a3b8}"
)
TEMPLATE = (
    '<!doctype html>\n<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">'
    '<title>Ants &amp; Uncles - Log in</title>\n<style>' + _AUTH_PAGE_CSS + '</style></head>'
    '<body><main><h1>@HEADING@</h1><p>@LINE@</p><a href="@BACK@">Back to the front page</a></main></body></html>\n'
)
PAGE_HEADERS = (("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'"), ("Referrer-Policy", "no-referrer"),
                ("X-Frame-Options", "DENY"))
POPUP_DONE_HEADERS = (("Content-Security-Policy", "default-src 'none'; script-src 'self'; style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'"), ("Referrer-Policy", "no-referrer"),
                      ("X-Frame-Options", "DENY"))
CONFIRM_PAGE_HEADERS = (("Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; base-uri 'none'; form-action 'self' https://discord.com; frame-ancestors 'none'"), ("Referrer-Policy", "strict-origin-when-cross-origin"),
                        ("X-Frame-Options", "DENY"))
DESKTOP_CONFIRM_HTML = (
    '<!doctype html>\n<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">'
    '<title>Ants &amp; Uncles - Confirm desktop sign in</title>\n<style>' + _AUTH_PAGE_CSS + '</style></head>'
    '<body><main><h1>Sign in to Ants desktop?</h1><p>Check that this code matches the one shown in the Ants desktop app before continuing to Discord:</p>'
    '<p class="code">@USER_CODE@</p><form method="POST" action="/hub/login/confirm"><input type="hidden" name="code" value="@CODE@">'
    '<input type="hidden" name="csrf" value="@CSRF@"><button type="submit">Continue to Discord</button></form>'
    '<p class="note">This gives a desktop app full access to your account; continue only if you started it on your own computer. If you did not start this from Ants, close this tab.</p></main></body></html>\n'
)
DESKTOP_DONE_HTML = (
    '<!doctype html>\n<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">'
    '<title>Ants &amp; Uncles - Signed in</title>\n<style>' + _AUTH_PAGE_CSS + 'p{margin:0}</style></head>'
    '<body><main><h1>Signed in - return to Ants</h1><p>You can close this tab and return to the Ants desktop app.</p></main></body></html>\n'
)
POPUP_DONE_HTML = (
    '<!doctype html>\n<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">'
    '<title>Ants &amp; Uncles - Signed in</title>\n<style>' + _AUTH_PAGE_CSS + '</style></head>'
    '<body><main><h1>Signed in!</h1><p>You can close this window.</p><button type="button" id="close-btn">Close window</button></main>'
    '<script src="/auth_popup_done.js" defer></script></body></html>\n'
)


def make_user_code():
    """An 8-character human-verifiable code formatted XXXX-XXXX (40 bits from an unambiguous 32-char alphabet)."""
    raw = "".join(secrets.choice(USER_CODE_ALPHABET) for _ in range(8))
    return raw[:4] + "-" + raw[4:]


def no_duplicate_keys(pairs):
    keys = [k for k, _ in pairs]
    if len(set(keys)) != len(keys):
        raise ValueError("duplicate key")
    return dict(pairs)


def digest(value):
    """What is kept of a cookie's value: its SHA-256 in hex (a copy of the database does not log anybody in)."""
    return hashlib.sha256(value.encode("ascii")).hexdigest()


def way_back(word, ident=""):
    """The address that a word of NEXT stands for. The word `match` stands for /match?id=<id>, where `ident` is an id that `start` kept because it has the shape of a match id (none else is kept), or for
    the list of matches when there is none."""
    if word == "match":
        return "%s?id=%s" % (NEXT["match"], ident) if ident else NEXT["matches"]
    return NEXT[word]


def cookies_of(header):
    """name -> value of a Cookie header. A name that comes twice maps to None: a visitor's own cookie and one that a page of another site tossed cannot be told apart, so neither is believed."""
    found = {}
    for part in header.split(";"):
        name, equals, value = part.strip().partition("=")
        if equals and name:
            found[name] = None if name in found else value.strip()
    return found


def params_of(query):
    """name -> value of a query; a name that comes twice maps to None. A query that is too long, or has too many fields, is empty."""
    if len(query) > MAX_QUERY:
        return {}
    try:
        pairs = urllib.parse.parse_qsl(query, keep_blank_values=True, max_num_fields=30, errors="replace")
    except ValueError:
        return {}
    found = {}
    for name, value in pairs:
        found[name] = None if name in found else value
    return found


def cookie_line(name, value, seconds, same_site):
    return "%s=%s; Path=/; Max-Age=%d; Secure; HttpOnly; SameSite=%s" % (name, value, seconds, same_site)


class DiscordLogin(session.Sessions):
    login = True

    def __init__(self, cfg):
        self.cfg = cfg
        self.hub = self.store = self.limits = self.log = self.discord = self.pictures = self.picture_route = None        # (attach() has them)
        self.states = collections.OrderedDict()                     # SHA-256 of a state -> (when it runs out, the word for where the visitor goes back to, the match id that the word `match` needs else '', desktop poll key else '')
        self.desktop_codes = collections.OrderedDict()              # SHA-256 of a desktop login_code -> (when it runs out, poll_key, user_code, address)
        self.desktop_confirms = collections.OrderedDict()           # SHA-256 of a desktop confirm CSRF token -> (when it runs out, code_key, address)
        self.desktop_polls = collections.OrderedDict()              # SHA-256 of a desktop poll_token -> {"exp", "code_key", "address", "done", "token"}
        self.routes = {"/hub/login": self.start, "/hub/callback": self.callback, "/hub/me": self.me, "/hub/logout": self.logout, "/hub/forget": self.forget}

    def attach(self, hub):
        self.hub, self.store, self.limits, self.log = hub, hub.store, hub.limits, hub.log
        self.discord = discordmod.Discord(self.cfg, self.limits)
        self.pictures = picturesmod.Pictures(self.store, self.discord, self.limits, self.log, hub.clock, self.cfg.discord_bot_token, hub.chat.roles)
        self.pictures.run_db = hub.run_db if hub.db_adapter is not None else None
        self.picture_route = self.pictures.serve             # (GET /hub/pic/<name>.png: the hub asks for it by its prefix)
        self.pictures.on_change = hub.chat.picture_changed    # (the chat tells the sockets of an account whose picture arrived, went or was switched)
        hub.chat.pictures = self.pictures
        hub.chat.roles.on_avatar, hub.chat.roles.on_absent = self.pictures.refresh, self.pictures.absent       # (the roles' check hands over the picture code that it sees, and who is not in the server)
        self.rate_login = limitmod.RateByAddress(self.limits.login_burst, self.limits.login_refill_seconds)
        self.rate_local = limitmod.RateByAddress(8, 10)
        self.rate_register = limitmod.RateByAddress(3, 300)
        self.hash_slots = asyncio.Semaphore(2)
        self.rate_callback = limitmod.RateByAddress(self.limits.login_burst, self.limits.login_refill_seconds)
        self.rate_session = limitmod.RateByAddress(self.limits.session_burst, self.limits.session_refill_seconds)
        self.rate_desktop_start = limitmod.RateByAddress(self.limits.desktop_start_burst, self.limits.desktop_start_refill_seconds)
        self.rate_desktop_poll = limitmod.RateByAddress(self.limits.desktop_poll_burst, self.limits.desktop_poll_refill_seconds)

    def sync_pictures(self):
        """The pictures are read again after something here ended a login (the pages of the account are told at once); a database that refuses leaves it to the hub's clock, one tick later."""
        try:
            self.pictures.sync()
        except StoreError:
            pass

    async def sync_pictures_async(self):
        try:
            await self.pictures.sync_async(self.hub.run_db if self.hub is not None else None)
        except StoreError:
            pass

    def forget_idle(self, now, wall):
        """Called by the hub's clock once a minute: the buckets that are full again, and the logins that were started and never finished."""
        for rate in (self.rate_local, self.rate_register, self.rate_login, self.rate_callback, self.rate_session, self.rate_desktop_start, self.rate_desktop_poll):
            rate.forget_idle(now)
        self.sweep(wall)
        self.sweep_desktop(wall)
        self.pictures.forget_idle(now)

    async def forget_idle_async(self, now, wall):
        for rate in (self.rate_local, self.rate_register, self.rate_login, self.rate_callback, self.rate_session, self.rate_desktop_start, self.rate_desktop_poll):
            rate.forget_idle(now)
        self.sweep(wall)
        await self.sweep_desktop_async(wall)
        self.pictures.forget_idle(now)

    def sweep(self, wall):
        while self.states and next(iter(self.states.values()))[0] <= wall:
            self.states.popitem(last=False)

    def drop_orphan_desktop_session(self, token):
        """Delete a completed desktop login whose client never picked it up (expired or evicted)."""
        if not token:
            return
        try:
            if self.store.delete_session(digest(token), kind="desktop"):
                self.sync_pictures()
        except StoreError:
            pass

    async def drop_orphan_desktop_session_async(self, token):
        if not token:
            return
        try:
            deleted = await self.hub.run_db(self.store.delete_session, digest(token), "desktop")
            if deleted:
                await self.sync_pictures_async()
        except StoreError:
            pass

    def _collect_expired_desktop_tokens(self, wall):
        orphans = []
        for code_key in [k for k, v in self.desktop_codes.items() if v[0] <= wall]:
            self.desktop_codes.pop(code_key, None)
        for confirm_key in [k for k, v in self.desktop_confirms.items() if v[0] <= wall]:
            self.desktop_confirms.pop(confirm_key, None)
        for poll_key in [k for k, v in self.desktop_polls.items() if v["exp"] <= wall]:
            entry = self.desktop_polls.pop(poll_key, None)
            if entry is not None:
                self.desktop_codes.pop(entry["code_key"], None)
                if entry["done"] and entry["token"]:
                    orphans.append(entry["token"])
        return orphans

    def sweep_desktop(self, wall):
        for token in self._collect_expired_desktop_tokens(wall):
            self.drop_orphan_desktop_session(token)

    async def sweep_desktop_async(self, wall):
        for token in self._collect_expired_desktop_tokens(wall):
            await self.drop_orphan_desktop_session_async(token)

    # ---- who a socket is -------------------------------------------------------------------------------------------------------------------

    def young(self, account):
        """Whether the account is younger than ANTS_HUB_MIN_ACCOUNT_DAYS: its age is in its id (a Discord id counts milliseconds from 2015 in its first 42 bits)."""
        days = self.cfg.min_account_days
        if days <= 0:
            return False
        if config.LOCAL_ID.fullmatch(account):
            return self.store.clock() - int(account[1:11]) < days * 86400
        made = (int(account) >> 22) + DISCORD_EPOCH_MS
        return self.store.clock() * 1000 - made < days * 86400 * 1000

    @staticmethod
    def bearer_of(headers):
        """The 32-hex session token carried by `Authorization: Bearer <32hex>`, or None."""
        m = BEARER.match(headers.get("authorization", ""))
        return m.group(1) if m else None

    def who_of_token(self, value, kind=None):
        """The Identity that a raw 32-hex session token names (matching `kind` when given), or None."""
        if not value or not VALUE.match(value):
            return None
        key = digest(value)
        row = self.store.session(key, kind=kind)
        if row is None:
            return None
        scope = kind or "web"
        account, username, expires = row
        young = self.young(account)
        if config.LOCAL_ID.fullmatch(account):
            # Consecutive dots cannot occur in a Discord handle. Keep moderation
            # keys distinct even if someone later adopts the same Discord name.
            return session.Identity(account, username, young, key, expires, ".." + username, kind=scope)
        profile = self.store.profile(account)
        if profile is None or not text.valid_name(profile.username):
            return session.Identity(account, username, young, key, expires, kind=scope)          # (a login from before profiles were kept: the username, as it always was)
        username = profile.username                                                              # (the profile is the newer of the two: it is from the account's last login)
        display = profile.display if text.valid_shown(profile.display) else ""
        if not display:
            return session.Identity(account, username, young, key, expires, username, kind=scope)
        if profile.pick == "display":
            return session.Identity(account, display, young, key, expires, username, "display", username, kind=scope)
        return session.Identity(account, username, young, key, expires, username, "username", display, kind=scope)

    def who_of(self, headers):
        """The Identity of a request, or None. Browser requests (carrying Origin, Cookie or Sec-Fetch-Site) authenticate only via a `web` login cookie; native desktop handshakes (no Origin, Cookie or Sec-Fetch-Site) authenticate only via a `desktop` Authorization: Bearer token."""
        if "origin" not in headers and "cookie" not in headers and "sec-fetch-site" not in headers:
            return self.who_of_token(self.bearer_of(headers), kind="desktop")
        return self.who_of_token(cookies_of(headers.get("cookie", "")).get(COOKIE), kind="web")

    async def identify(self, headers):
        if self.hub is not None:
            return await self.hub.run_db(self.who_of, headers)
        return self.who_of(headers)

    # ---- the answers -----------------------------------------------------------------------------------------------------------------------

    @staticmethod
    def fail(status, code, headers=None):
        return http.response(status, {"error": code}, headers)

    def page(self, kind, back=NEXT["home"], cookies=()):
        """`back` is the address that the page's link goes to (a value of NEXT, or what `way_back` made)."""
        status, heading, line = PAGES[kind]
        html = TEMPLATE.replace("@HEADING@", heading).replace("@LINE@", line).replace("@BACK@", back)
        return http.response(status, headers=list(PAGE_HEADERS) + [("Set-Cookie", c) for c in cookies], page=html)

    def clear(self, name, same_site):
        return cookie_line(name, "", 0, same_site)

    def same_origin(self, request, post):
        """A request that the front page itself made: the Origin of the site (always sent with a POST; a same-origin GET may have none) and Sec-Fetch-Site same-origin, both of them."""
        if not self.cfg.origin:
            return False
        origin, site = request.headers.get("origin"), request.headers.get("sec-fetch-site")
        if post:
            return bool(origin) and origin == self.cfg.origin and site == "same-origin"
        return (origin is None or (bool(origin) and origin == self.cfg.origin)) and site == "same-origin"

    def confirm_page_headers(self):
        """CSP + security headers for GET /hub/login?desktop=<code>: permits the POST redirect to https://discord.com (and the local test authorize origin in tests)."""
        form_action = "'self' https://discord.com"
        if self.discord is not None and self.discord.test:
            parts = urllib.parse.urlsplit(self.discord.authorize_base)
            if parts.scheme and parts.netloc:
                test_origin = "%s://%s" % (parts.scheme, parts.netloc)
                if test_origin != "https://discord.com":
                    form_action += " " + test_origin
        csp = "default-src 'none'; style-src 'unsafe-inline'; base-uri 'none'; form-action %s; frame-ancestors 'none'" % form_action
        return [("Content-Security-Policy", csp), ("Referrer-Policy", "strict-origin-when-cross-origin"), ("X-Frame-Options", "DENY")]

    # ---- /hub/login ------------------------------------------------------------------------------------------------------------------------

    async def start(self, request, address):
        if request.method != "GET":
            return self.fail(405, "method", {"Allow": "GET"})
        site = request.headers.get("sec-fetch-site")
        if site is not None and site not in ("same-origin", "none"):        # (a link of another site, or of a sibling subdomain, cannot start a login: only the front page's button, or the address typed;
            return self.page("site")                                         # and it is turned away before the limit is asked, so that a hostile page cannot spend a visitor's tries)
        if not self.rate_login.take(address, self.hub.clock()):
            return self.page("busy")
        params = params_of(request.split()[1])
        wall = self.store.clock()
        self.sweep(wall)
        if "desktop" in params:
            raw_code = params.get("desktop")
            await self.sweep_desktop_async(wall)
            if not isinstance(raw_code, str) or not VALUE.match(raw_code):
                return self.page("expired")
            desktop_code_key = digest(raw_code)
            code_entry = self.desktop_codes.get(desktop_code_key)
            if code_entry is None or code_entry[0] <= wall:
                return self.page("expired")
            poll_entry = self.desktop_polls.get(code_entry[1])
            if poll_entry is None or poll_entry["exp"] <= wall or poll_entry["done"]:
                return self.page("expired")
            existing_cookie = cookies_of(request.headers.get("cookie", "")).get(STATE_COOKIE)
            confirm_token = None
            if existing_cookie and VALUE.match(existing_cookie):
                existing_entry = self.desktop_confirms.get(digest(existing_cookie))
                if (existing_entry is not None and existing_entry[0] > wall
                        and existing_entry[1] == desktop_code_key):
                    confirm_token = existing_cookie
            if confirm_token is None:
                confirm_token = secrets.token_hex(16)
                self.desktop_confirms[digest(confirm_token)] = (min(code_entry[0], wall + self.limits.desktop_start_seconds), desktop_code_key, address)
                while len(self.desktop_confirms) > self.limits.desktop_pending_max:
                    self.desktop_confirms.popitem(last=False)
            html = DESKTOP_CONFIRM_HTML.replace("@USER_CODE@", code_entry[2]).replace("@CODE@", raw_code).replace("@CSRF@", confirm_token)
            return http.response(200, headers=self.confirm_page_headers() + [("Set-Cookie", cookie_line(STATE_COOKIE, confirm_token, int(self.limits.desktop_start_seconds), "Lax"))], page=html)
        wanted = params.get("next")
        back = wanted if wanted in NEXT else "home"                      # (a word of the list, else Home: the address is never made from what was sent)
        ident = params.get("id") if back == "match" else None
        if not (isinstance(ident, str) and MATCH_ID.match(ident)):
            ident = ""                                                    # (the one thing taken from the request for an address: an id of the shape of a match id, and nothing else is kept)
        state = secrets.token_hex(16)
        self.states[digest(state)] = (wall + self.limits.state_seconds, back, ident, "")
        while len(self.states) > self.limits.login_states_max:
            self.states.popitem(last=False)
        return http.response(302, headers=[("Location", self.discord.authorize_url(state)), ("Referrer-Policy", "no-referrer"),
                                           ("Set-Cookie", cookie_line(STATE_COOKIE, state, int(self.limits.state_seconds), "Lax"))])

    async def confirm_serve(self, request, reader, address):
        """POST /hub/login/confirm: explicit user confirmation for desktop login handoff (RFC 8628 user-code verification), consuming the one-shot code and redirecting to Discord with prompt=consent."""
        if request.method != "POST":
            return self.fail(405, "method", {"Allow": "POST"})
        if "?" in request.path:
            return self.fail(404, "not_found")
        if not self.same_origin(request, True):
            return self.page("site")
        if not self.rate_login.take(address, self.hub.clock()):
            return self.page("busy")
        h = request.headers
        if "transfer-encoding" in h:
            return self.fail(400, "body")
        if h.get("content-type", "").split(";")[0].strip().lower() != "application/x-www-form-urlencoded":
            return self.fail(415, "type")
        length_raw = h.get("content-length", "")
        if not DIGITS.match(length_raw) or int(length_raw) < 1:
            return self.fail(400, "body")
        length = int(length_raw)
        if length > DESKTOP_MAX_BODY:
            return self.fail(413, "body")
        try:
            raw = await asyncio.wait_for(reader.readexactly(length), self.limits.handshake_seconds)
            form = params_of(raw.decode("ascii"))
        except (asyncio.IncompleteReadError, asyncio.TimeoutError, UnicodeDecodeError):
            return self.fail(400, "body")
        gone = [self.clear(STATE_COOKIE, "Lax")]
        mine = cookies_of(h.get("cookie", "")).get(STATE_COOKIE)
        if not mine or not VALUE.match(mine):
            return self.page("cookie", NEXT["home"], gone)
        confirm_entry = self.desktop_confirms.pop(digest(mine), None)
        csrf = form.get("csrf")
        if not isinstance(csrf, str) or not VALUE.match(csrf) or not hmac.compare_digest(mine.encode("ascii"), csrf.encode("ascii")):
            return self.page("expired", NEXT["home"], gone)
        wall = self.store.clock()
        self.sweep(wall)
        await self.sweep_desktop_async(wall)
        if confirm_entry is None or confirm_entry[0] <= wall:
            return self.page("expired", NEXT["home"], gone)
        raw_code = form.get("code")
        if not isinstance(raw_code, str) or not VALUE.match(raw_code):
            return self.page("expired", NEXT["home"], gone)
        code_key = digest(raw_code)
        if code_key != confirm_entry[1]:
            return self.page("expired", NEXT["home"], gone)
        code_entry = self.desktop_codes.pop(code_key, None)              # (single attempt: the desktop code is consumed at confirmation)
        if code_entry is None or code_entry[0] <= wall:
            return self.page("expired", NEXT["home"], gone)
        poll_key = code_entry[1]
        poll_entry = self.desktop_polls.get(poll_key)
        if poll_entry is None or poll_entry["exp"] <= wall or poll_entry["done"]:
            return self.page("expired", NEXT["home"], gone)
        state = secrets.token_hex(16)
        self.states[digest(state)] = (wall + self.limits.state_seconds, "home", "", poll_key)
        while len(self.states) > self.limits.login_states_max:
            self.states.popitem(last=False)
        return http.response(302, headers=[("Location", self.discord.authorize_url(state, prompt="consent")), ("Referrer-Policy", "no-referrer"),
                                           ("Set-Cookie", cookie_line(STATE_COOKIE, state, int(self.limits.state_seconds), "Lax"))])

    # ---- /hub/callback ---------------------------------------------------------------------------------------------------------------------

    async def callback(self, request, address):
        if request.method != "GET":
            return self.fail(405, "method", {"Allow": "GET"})
        if not self.rate_callback.take(address, self.hub.clock()):
            return self.page("busy")
        try:
            return await self.finish(request, address)
        except Exception as e:                                               # (a bug costs one visitor a calm page, never the hub)
            self.log.event("login_failed", kind="bug", error=type(e).__name__)
            return self.page("unavailable", cookies=[self.clear(STATE_COOKIE, "Lax")])

    async def finish(self, request, address):
        params = params_of(request.split()[1])
        cookies = cookies_of(request.headers.get("cookie", ""))
        gone = [self.clear(STATE_COOKIE, "Lax")]
        state, mine = params.get("state"), cookies.get(STATE_COOKIE)
        kept = None
        if isinstance(state, str) and VALUE.match(state):
            kept = self.states.pop(digest(state), None)                      # (one use: the state is gone whatever the rest of this call ends in; nothing waits between here and the pop)
        back = way_back(kept[1], kept[2]) if kept else NEXT["home"]
        desktop_poll_key = kept[3] if kept and len(kept) > 3 else ""
        if not mine or not VALUE.match(mine):
            return self.page("cookie", back, gone)
        if not isinstance(state, str) or not VALUE.match(state) or not hmac.compare_digest(mine.encode("ascii"), state.encode("ascii")):
            return self.page("expired", back, gone)
        if kept is None or kept[0] <= self.store.clock():
            return self.page("expired", back, gone)
        if params.get("error") is not None:                                  # (the visitor said no at Discord, or Discord refused: `error` is not shown and not kept)
            return self.page("denied", back, gone)
        code = params.get("code")
        if not isinstance(code, str) or not CODE.match(code):
            return self.page("expired", back, gone)
        if desktop_poll_key:
            wall = self.store.clock()
            await self.sweep_desktop_async(wall)
            poll_entry = self.desktop_polls.get(desktop_poll_key)
            if poll_entry is None or poll_entry["exp"] <= wall or poll_entry["done"]:
                return self.page("expired", NEXT["home"], gone)
        try:
            account, name, shown, avatar = await self.discord.who(code)
        except discordmod.DiscordError as e:
            self.log.event("login_failed", kind=e.kind, status=e.status, tag=self.log.tag(address))
            return self.page("rejected" if e.kind == "rejected" else "unavailable", back, gone)
        if not config.ACCOUNT_ID.match(account) or not text.valid_name(name):
            self.log.event("login_failed", kind="name", tag=self.log.tag(address))
            return self.page("name", back, gone)
        if config.LOCAL_ID.fullmatch(account) or name.startswith(".."):
            return self.page("name", back, gone)
        if text.reserved(name):
            self.log.event("login_failed", kind="reserved", tag=self.log.tag(address))
            return self.page("reserved", back, gone)
        display = self.display_of(shown, name)
        value = secrets.token_hex(16)
        kind = "desktop" if desktop_poll_key else "web"
        old = cookies.get(COOKIE) if not desktop_poll_key else None
        old_key = digest(old) if (old and VALUE.match(old)) else None
        try:
            fresh = await self.save_login(account, name, display, value, kind, old_key)
        except StoreError as e:
            self.log.event("login_failed", kind="database", error=type(e).__name__)
            return self.page("unavailable", back, gone)
        if desktop_poll_key:
            wall = self.store.clock()
            await self.sweep_desktop_async(wall)
            poll_entry = self.desktop_polls.get(desktop_poll_key)
            if poll_entry is None or poll_entry["exp"] <= wall or poll_entry["done"]:
                await self.drop_orphan_desktop_session_async(value)
                return self.page("expired", NEXT["home"], gone)
            poll_entry["done"] = True
            poll_entry["token"] = value
            poll_entry["exp"] = wall + self.limits.desktop_pickup_seconds
            self.log.event("login", tag=self.log.tag(address))
            if fresh and self.hub.analytics.collector is not None:
                await self.hub.run_analytics(self.hub.analytics.collector.signup)
            await self.pictures.offer_async(account, avatar)
            return http.response(200, headers=list(PAGE_HEADERS) + [("Set-Cookie", gone[0])], page=DESKTOP_DONE_HTML)
        self.log.event("login", tag=self.log.tag(address))
        if fresh and self.hub.analytics.collector is not None:
            await self.hub.run_analytics(self.hub.analytics.collector.signup)
        await self.pictures.offer_async(account, avatar)                              # (the picture is fetched after this answer, in the background: it never delays or fails a login)
        session_cookie = self.session_cookie(value)
        if kept[1] == "popup":
            return http.response(200, headers=list(POPUP_DONE_HEADERS) + [("Set-Cookie", session_cookie), ("Set-Cookie", gone[0])], page=POPUP_DONE_HTML)
        return http.response(302, headers=[("Location", back), ("Referrer-Policy", "no-referrer"), ("Set-Cookie", session_cookie),
                                           ("Set-Cookie", gone[0])])

    def session_cookie(self, value):
        return cookie_line(COOKIE, value, int(self.limits.session_seconds), "Strict")

    async def save_login(self, account, name, display, value, kind, old_key, credentials=None):
        def save():
            local = credentials is not None
            # Recheck after hashing so a concurrent Forget cannot revive a login.
            if local and self.store.local_credentials(name) != credentials:
                return None
            fresh = self.store.profile(account) is None
            handle = ".." + name if local else name
            self.store.set_profile(account, handle, display, self.limits.profiles_total)
            self.store.add_session(digest(value), account, name, self.limits.session_seconds,
                                   self.limits.sessions_per_account, self.limits.sessions_total, kind=kind)
            dropped = bool(old_key and self.store.delete_session(old_key, kind="web"))
            return fresh, dropped

        result = await self.hub.run_db(save)
        if result is None:
            return None
        fresh, dropped = result
        if dropped:
            self.hub.end_logins(session=old_key)
            await self.sync_pictures_async()
        return fresh

    async def local_serve(self, request, reader, address):
        if request.method != "POST":
            return self.fail(405, "method", {"Allow": "POST"})
        if "?" in request.path or "transfer-encoding" in request.headers:
            return self.fail(400, "body")
        if not self.same_origin(request, True):
            return self.fail(403, "origin")
        if request.headers.get("content-type", "").split(";")[0].strip().lower() != "application/json":
            return self.fail(415, "body")
        length = request.headers.get("content-length", "")
        if not DIGITS.fullmatch(length) or not 0 < int(length) <= 2048:
            return self.fail(400, "body")
        register = request.path == "/hub/register"
        now = self.hub.clock()
        if not self.rate_local.take(address, now) or (register and not self.rate_register.take(address, now)):
            return self.fail(429, "rate")
        try:
            raw = await asyncio.wait_for(reader.readexactly(int(length)), self.limits.handshake_seconds)
            data = json.loads(raw.decode("utf-8"), object_pairs_hook=no_duplicate_keys)
            if not isinstance(data, dict) or set(data) != {"username", "password"}:
                return self.fail(400, "body")
            name, password = data["username"], data["password"]
            if not isinstance(name, str) or not name.isascii() or not text.valid_name(name.lower()):
                return self.fail(400, "username")
            name = name.lower()
            if register and nickrules.check_nickname(name)[1]:
                return self.fail(400, "username")
            if not isinstance(password, str) or not 12 <= len(password) <= 128 or not password.strip():
                return self.fail(400, "password")
            encoded = password.encode("utf-8")
        except (asyncio.IncompleteReadError, asyncio.TimeoutError, ValueError, RecursionError):
            return self.fail(400, "body")

        try:
            row = None if register else await self.hub.run_db(self.store.local_credentials, name)
            salt = row[1] if row else secrets.token_bytes(16)
            # Unknown users do the same work. Bound memory even on cancellation.
            if self.hash_slots.locked():
                return self.fail(503, "busy")
            await self.hash_slots.acquire()
            task = asyncio.create_task(asyncio.to_thread(hashlib.scrypt, encoded, salt=salt,
                                                         n=32768, r=8, p=3, maxmem=48 << 20, dklen=32))
            task.add_done_callback(lambda _: self.hash_slots.release())
            verifier = await asyncio.shield(task)
            if register:
                account = "9%010d%09d" % (int(self.store.clock()), secrets.randbelow(10**9))
                if (await self.hub.run_db(self.store.nick_owner, text.squash(name)) or
                        not await self.hub.run_db(self.store.create_local, name, account, salt, verifier)):
                    return self.fail(409, "taken")
                row = (account, salt, verifier)
            elif not hmac.compare_digest(verifier, row[2] if row else bytes(32)) or not row:
                return self.fail(401, "credentials")

            value = secrets.token_hex(16)
            old = cookies_of(request.headers.get("cookie", "")).get(COOKIE)
            old_key = digest(old) if old and VALUE.match(old) else None
            if await self.save_login(row[0], name, "", value, "web", old_key, row) is None:
                return self.fail(401, "credentials")
        except (StoreError, MemoryError, ValueError):
            return self.fail(503, "busy")
        if register and self.hub.analytics.collector is not None:
            await self.hub.run_analytics(self.hub.analytics.collector.signup)
        cookie = self.session_cookie(value)
        return http.response(200, {"ok": True}, [("Set-Cookie", cookie)])

    def display_of(self, shown, username):
        """The display name to keep for what Discord said of it: what text.clean_shown makes of it, and none when that is the username itself (there is nothing to choose between). It never fails
        and never refuses: a login is never refused or failed for a display name that is missing, null, not text, too long, empty once cleaned, or a lookalike of a reserved name."""
        try:
            display = text.clean_shown(shown)
        except Exception as e:                                               # (a bug in the cleaner costs the person their display name, not their login)
            self.log.event("login_note", kind="display", error=type(e).__name__)
            return ""
        return "" if display == username else display

    # ---- /hub/me, /hub/logout, /hub/forget -------------------------------------------------------------------------------------------------

    def guard(self, request, address, method):
        """None when the request may go on, else the answer that refuses it."""
        if request.method != method:
            return self.fail(405, "method", {"Allow": method})
        if request.split()[1]:
            return self.fail(404, "not_found")
        if not self.rate_session.take(address, self.hub.clock()):
            return self.fail(429, "rate", {"Retry-After": "5"})
        if not self.same_origin(request, method == "POST"):
            return self.fail(403, "origin")
        return None

    async def me(self, request, address):
        refused = self.guard(request, address, "GET")
        if refused:
            return refused
        try:
            who = await self.hub.run_db(self.who_of, request.headers)
        except StoreError:
            return self.fail(503, "busy")
        body = {"login": True, "you": None}
        if self.cfg.login_client_id:
            body["discord_client_id"] = self.cfg.login_client_id
        if who is not None:
            who = await self.hub.run_db(self.hub.chat.nicknames.dress, who)                          # (the nickname and the tag, when the account has them: docs/HUB_NICKNAMES.md)
            if self.hub.db_adapter is not None and self.pictures is not None and self.pictures.seen is None:
                await self.pictures.first_look_async(self.hub.run_db)
            body["you"] = await self.hub.you_of_async(who)
            body["play"] = await self.hub.run_db(self.hub.chat.nicknames.play, who)                  # (the name that the account plays under and its pass for the game server: the page tells both in its Hello)
        return http.response(200, body)

    async def logout(self, request, address):
        refused = self.guard(request, address, "POST")
        if refused:
            return refused
        value = cookies_of(request.headers.get("cookie", "")).get(COOKIE)
        try:
            if value and VALUE.match(value):
                key = digest(value)
                if await self.hub.run_db(self.store.delete_session, key, "web"):
                    self.hub.end_logins(session=key)
                    await self.sync_pictures_async()                                      # (the store took the picture with the account's last login: the pages are told)
        except StoreError:
            return self.fail(503, "busy")
        self.log.event("logout", tag=self.log.tag(address))
        return http.response(200, {"ok": True}, [("Set-Cookie", cookie_line(COOKIE, "", 0, "Strict"))])

    async def forget(self, request, address):
        refused = self.guard(request, address, "POST")
        if refused:
            return refused
        try:
            who = await self.hub.run_db(self.who_of, request.headers)
            if who is None:
                return self.fail(401, "login", [("Set-Cookie", cookie_line(COOKIE, "", 0, "Strict"))])
            likes, later = 0, False
            if self.hub.likes.wanted:                                # (the likes of replays are taken back first, at the game server; Forget me never depends on that door: what it does not answer is tried
                await self.hub.ensure_secret_async()
                ref = self.hub.chat.ref(who.account_id)              # again by the hub's clock, and everything that the hub owns is deleted here and now)
                try:
                    likes = await self.hub.likes.forget_likes(ref)
                except gamedoor.DoorError as e:
                    if e.kind == "off":                              # (no good key: no pass can be made, so nothing can be asked; the setting is on, the door is shut: there is nothing to queue)
                        self.log.event("forget_likes_skipped", kind=e.kind)
                    else:
                        self.log.event("forget_likes_failed", kind=e.kind)
                        later = self.hub.likes.queue(ref)
            lines = await self.hub.run_db(self.store.forget, who.account_id, self.hub.chat.deleted_seq)
        except StoreError:
            return self.fail(503, "busy")
        self.hub.end_logins(account=who.account_id)
        self.hub.chat.commands.forget(who.account_id)               # (the list of the people that it ignores, and its place on the lists of the others)
        await self.hub.chat.people.forget_async(who.account_id, self.hub.run_db)                 # (its invitations, and the alerts of the others that are from it)
        await self.hub.chat.follows.forget_async(who.account_id, self.hub.run_db)                # (the people that it followed and every follow of it are out of the store: the lists that are open are sent again)
        await self.hub.chat.messages.forget_async(who.account_id, self.hub.run_db)               # (its private messages, for the others of them as well)
        await self.sync_pictures_async()
        await self.hub.chat.drop_lines_async(lines, self.hub.run_db)
        await self.hub.chat.reactions.reload_ring_async(self.hub.run_db)
        self.log.event("forget", tag=self.log.tag(address), lines=len(lines), likes=likes)
        return http.response(200, {"ok": True, "likes": "later"} if later else {"ok": True}, [("Set-Cookie", cookie_line(COOKIE, "", 0, "Strict"))])

    # ---- /hub/desktop/start, /hub/desktop/poll, /hub/desktop/me, /hub/desktop/logout ------------------------------------------------------

    def desktop_guard(self, request, method):
        """None when a native desktop request may go on, else the answer that refuses it (rejects browser Origin, Sec-Fetch-Site and Cookie)."""
        if request.method != method:
            return self.fail(405, "method", {"Allow": method})
        if "?" in request.path:
            return self.fail(404, "not_found")
        h = request.headers
        if "origin" in h or "sec-fetch-site" in h or "cookie" in h:
            return self.fail(403, "origin")
        if "transfer-encoding" in h:
            return self.fail(400, "body")
        return None

    async def desktop_serve(self, request, reader, address):
        path = request.split()[0]
        if path == "/hub/desktop/start":
            return await self.desktop_start(request, reader, address)
        if path == "/hub/desktop/poll":
            return await self.desktop_poll(request, reader, address)
        if path == "/hub/desktop/me":
            return await self.desktop_me(request, address)
        if path == "/hub/desktop/logout":
            return await self.desktop_logout(request, address)
        return self.fail(404, "not_found")

    async def desktop_start(self, request, reader, address):
        refused = self.desktop_guard(request, "POST")
        if refused:
            return refused
        length_raw = request.headers.get("content-length", "0")
        if not DIGITS.match(length_raw):
            return self.fail(400, "body")
        length = int(length_raw)
        if length > DESKTOP_MAX_BODY:
            return self.fail(413, "body")
        if not self.rate_desktop_start.take(address, self.hub.clock()):
            return self.fail(429, "rate", {"Retry-After": "6"})
        if length > 0:
            try:
                raw = await asyncio.wait_for(reader.readexactly(length), self.limits.handshake_seconds)
                parsed = json.loads(raw.decode("utf-8"), object_pairs_hook=no_duplicate_keys)
            except (asyncio.IncompleteReadError, asyncio.TimeoutError, UnicodeDecodeError, ValueError):
                return self.fail(400, "body")
            if not isinstance(parsed, dict):
                return self.fail(400, "body")
        if not self.cfg.origin:
            return self.fail(503, "unavailable")
        wall = self.store.clock()
        await self.sweep_desktop_async(wall)
        poll_token = secrets.token_hex(32)
        login_code = secrets.token_hex(16)
        user_code = make_user_code()
        poll_key = digest(poll_token)
        code_key = digest(login_code)
        exp = wall + self.limits.desktop_start_seconds
        self.desktop_codes[code_key] = (exp, poll_key, user_code, address)
        self.desktop_polls[poll_key] = {"exp": exp, "code_key": code_key, "address": address, "done": False, "token": None}
        while len(self.desktop_polls) > self.limits.desktop_pending_max:
            _, dropped = self.desktop_polls.popitem(last=False)
            self.desktop_codes.pop(dropped["code_key"], None)
            if dropped["done"] and dropped["token"]:
                await self.drop_orphan_desktop_session_async(dropped["token"])
        return http.response(200, {
            "login_url": "%s/hub/login?desktop=%s" % (self.cfg.origin, login_code),
            "poll_token": poll_token,
            "user_code": user_code,
            "expires_in": int(self.limits.desktop_start_seconds),
        })

    async def desktop_poll(self, request, reader, address):
        refused = self.desktop_guard(request, "POST")
        if refused:
            return refused
        if request.headers.get("content-type", "").split(";")[0].strip().lower() != "application/json":
            return self.fail(415, "type")
        length_raw = request.headers.get("content-length", "")
        if not DIGITS.match(length_raw) or int(length_raw) < 1:
            return self.fail(400, "body")
        length = int(length_raw)
        if length > DESKTOP_MAX_BODY:
            return self.fail(413, "body")
        if not self.rate_desktop_poll.take(address, self.hub.clock()):
            return self.fail(429, "rate", {"Retry-After": "2"})
        try:
            raw = await asyncio.wait_for(reader.readexactly(length), self.limits.handshake_seconds)
            body = json.loads(raw.decode("utf-8"), object_pairs_hook=no_duplicate_keys)
        except (asyncio.IncompleteReadError, asyncio.TimeoutError, UnicodeDecodeError, ValueError):
            return self.fail(400, "body")
        poll_token = body.get("poll_token") if isinstance(body, dict) else None
        if not isinstance(poll_token, str) or not POLL_TOKEN.match(poll_token):
            return self.fail(400, "poll_token")
        wall = self.store.clock()
        await self.sweep_desktop_async(wall)
        poll_key = digest(poll_token)
        entry = self.desktop_polls.get(poll_key)
        if entry is None or entry["exp"] <= wall:
            return self.fail(404, "expired")
        if not entry["done"]:
            return http.response(200, {"done": False})
        self.desktop_polls.pop(poll_key, None)
        token = entry["token"]
        try:
            who = await self.hub.run_db(self.who_of_token, token, "desktop")
            if who is None:
                self.desktop_codes.pop(entry["code_key"], None)
                return self.fail(404, "expired")
            who = await self.hub.run_db(self.hub.chat.nicknames.dress, who)
            if self.hub.db_adapter is not None and self.pictures is not None and self.pictures.seen is None:
                await self.pictures.first_look_async(self.hub.run_db)
            reply = {
                "done": True,
                "token": token,
                "you": await self.hub.you_of_async(who),
                "play": await self.hub.run_db(self.hub.chat.nicknames.play, who),
            }
        except StoreError:
            self.desktop_polls[poll_key] = entry
            return self.fail(503, "busy")
        self.desktop_codes.pop(entry["code_key"], None)
        return http.response(200, reply)

    async def desktop_me(self, request, address):
        refused = self.desktop_guard(request, "GET")
        if refused:
            return refused
        if request.headers.get("content-length", "0") != "0":
            return self.fail(400, "body")
        if not self.rate_session.take(address, self.hub.clock()):
            return self.fail(429, "rate", {"Retry-After": "5"})
        token = self.bearer_of(request.headers)
        if not token:
            return self.fail(401, "login")
        try:
            who = await self.hub.run_db(self.who_of_token, token, "desktop")
        except StoreError:
            return self.fail(503, "busy")
        if who is None:
            return self.fail(401, "login")
        who = await self.hub.run_db(self.hub.chat.nicknames.dress, who)
        if self.hub.db_adapter is not None and self.pictures is not None and self.pictures.seen is None:
            await self.pictures.first_look_async(self.hub.run_db)
        body = {
            "login": True,
            "you": await self.hub.you_of_async(who),
            "play": await self.hub.run_db(self.hub.chat.nicknames.play, who),
        }
        if self.cfg.login_client_id:
            body["discord_client_id"] = self.cfg.login_client_id
        return http.response(200, body)

    async def desktop_logout(self, request, address):
        refused = self.desktop_guard(request, "POST")
        if refused:
            return refused
        if request.headers.get("content-length", "0") != "0":
            return self.fail(400, "body")
        if not self.rate_session.take(address, self.hub.clock()):
            return self.fail(429, "rate", {"Retry-After": "5"})
        token = self.bearer_of(request.headers)
        if not token:
            return self.fail(401, "login")
        try:
            key = digest(token)
            if await self.hub.run_db(self.store.delete_session, key, "desktop"):
                self.hub.end_logins(session=key)
                await self.sync_pictures_async()
        except StoreError:
            return self.fail(503, "busy")
        self.log.event("logout", tag=self.log.tag(address))
        return http.response(200, {"ok": True})
