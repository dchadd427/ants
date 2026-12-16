"""Live private whispers and clickable Lobby Invites over /hub/ws (Issue #107).

Supports delivering live whispers and Lobby Invites (with validated `inviteCode`) to BOTH:
  - Authenticated online players (matched by `row:N`, shown name, username, or bare name without clan tag)
  - Unauthenticated online guests connected on /hub/ws (matched by guest handle `g<N>` via `toGuest`/`to`, or unique guest name)

Respects bans, mutes, young accounts, ignore lists (silently suppressed for blocked senders), and per-account rate limits.
"""
import re

from . import presence as presencemod, text as textrules
from .limits import RateByAccount
from .store import StoreError

GUEST_HANDLE = re.compile(r"g[1-9][0-9]{0,9}\Z")
ROW_WORD = re.compile(r"row:[1-9][0-9]{0,8}\Z")
TAG_PREFIX = re.compile(r"^\[[^\]\s]{2,5}\]\s+")
ALLOWED_KEYS = frozenset(("t", "to", "text", "inviteCode", "toGuest"))


def _strip_tag(name):
    return TAG_PREFIX.sub("", (name or "").strip()).strip()


class Whispers:
    def __init__(self, chat, limits, clock, dumps):
        self.chat = chat
        self.limits = limits
        self.clock = clock
        self.dumps = dumps
        self.rate = RateByAccount(limits.whisper_burst, limits.whisper_refill_seconds)
        self.next_id = 1

    def forget_idle(self, now):
        self.rate.forget_idle(now)

    def _reply(self, peer, code, text):
        peer.send_text(self.dumps({"t": "reply", "c": "w", "r": code, "text": text}))

    def _validate_frame(self, peer, msg):
        who = peer.identity
        if who is None:
            self.chat.mistake(peer, "login")
            return None
        if not set(msg) <= ALLOWED_KEYS:
            self.chat.mistake(peer, "bad")
            return None
        raw_to = msg.get("to")
        raw_guest = msg.get("toGuest")
        raw_text = msg.get("text")
        raw_code = msg.get("inviteCode")
        if raw_to is not None and not isinstance(raw_to, str):
            self.chat.mistake(peer, "bad")
            return None
        if raw_guest is not None and (not isinstance(raw_guest, str) or (raw_guest != "" and not GUEST_HANDLE.match(raw_guest))):
            self.chat.mistake(peer, "bad")
            return None
        to_str = (raw_to or "").strip()
        guest_handle = (raw_guest or "").strip()
        if not to_str and not guest_handle:
            self._reply(peer, "usage", "Usage: /w PLAYER MESSAGE")
            return None
        if len(to_str) > 64:
            self.chat.mistake(peer, "bad")
            return None
        invite_code = ""
        if raw_code is not None and raw_code != "":
            if not isinstance(raw_code, str) or not presencemod.ROOM_CODE.match(raw_code.strip().lower()):
                self.chat.mistake(peer, "bad")
                return None
            invite_code = raw_code.strip().lower()
        text, why = textrules.clean_line(raw_text)
        if why is None and len(text) > self.limits.dm_chars:
            why = "long"
        if why:
            self.chat.mistake(peer, why)
            return None
        if who.young:
            self.chat.mistake(peer, "young")
            return None
        return who, to_str, guest_handle, text, invite_code

    def _find_guest(self, handle_or_name, by_handle_only=False):
        """Locate an alive unauthenticated guest peer by guest handle or unique guest display name."""
        presence = self.chat.presence
        if handle_or_name and GUEST_HANDLE.match(handle_or_name):
            peer = presence.guest_by_handle(handle_or_name)
            if peer is not None:
                return "guest", peer, presence.guest_name_of(peer)
            if by_handle_only:
                return "nobody", None, handle_or_name
        if by_handle_only:
            return "nobody", None, handle_or_name
        needle = handle_or_name.lower()
        matches = []
        for p in list(self.chat.peers):
            if getattr(p, "closed", False) or p.identity is not None:
                continue
            gname = presence.guest_name_of(p)
            if gname.lower() == needle:
                matches.append((p, gname))
        if len(matches) == 1:
            return "guest", matches[0][0], matches[0][1]
        if len(matches) > 1:
            return "ambiguous", None, handle_or_name
        return "nobody", None, handle_or_name

    def _resolve_target(self, sender_account, to_str, guest_handle, banned):
        """Resolve recipient among online authenticated players (excluding banned) or online unauthenticated guests."""
        if guest_handle:
            return self._find_guest(guest_handle, by_handle_only=True)
        if GUEST_HANDLE.match(to_str):
            kind, target, label = self._find_guest(to_str, by_handle_only=True)
            if kind == "guest":
                return kind, target, label
        if ROW_WORD.match(to_str):
            row_num = int(to_str[4:])
            found = [
                a for a, ident in self.chat.presence.ids.items()
                if ident == row_num and a not in banned and self.chat.sockets_of(a)
            ]
            if len(found) == 1:
                acc = found[0]
                if acc == sender_account:
                    return "self", None, to_str
                return "account", acc, self.chat.sockets_of(acc)[0].identity.name
            return "nobody", None, to_str

        needle = to_str.lower()
        bare_needle = _strip_tag(to_str).lower()
        exact_accounts = {}
        bare_accounts = {}
        for p in list(self.chat.peers):
            if getattr(p, "closed", False) or p.identity is None:
                continue
            ident = p.identity
            if ident.account_id in banned:
                continue
            shown = ident.name
            uname = ident.username
            if shown.lower() == needle or uname.lower() == needle:
                exact_accounts[ident.account_id] = shown
            elif bare_needle and _strip_tag(shown).lower() == bare_needle:
                bare_accounts[ident.account_id] = shown

        chosen = exact_accounts if exact_accounts else bare_accounts
        if len(chosen) == 1:
            acc, shown = next(iter(chosen.items()))
            if acc == sender_account:
                return "self", None, shown
            return "account", acc, shown
        if len(chosen) > 1:
            return "ambiguous", None, to_str

        return self._find_guest(to_str, by_handle_only=False)

    def _deliver(self, peer, who, to_str, guest_handle, text, invite_code, banned):
        if not self.rate.take(self.chat.key_of(who.account_id), self.clock()):
            return self.chat.mistake(peer, "rate", count=False)
        kind, target, recipient_name = self._resolve_target(who.account_id, to_str, guest_handle, banned)
        if kind == "self":
            return self._reply(peer, "self", "You cannot whisper yourself.")
        if kind == "ambiguous":
            return self._reply(peer, "ambiguous", "Multiple online players match that name.")
        if kind == "nobody":
            return self._reply(peer, "nobody", "%s is not online right now." % (to_str or guest_handle))

        msg_id = self.next_id
        self.next_id += 1
        frame = {
            "t": "whisper",
            "id": msg_id,
            "from": who.name,
            "to": recipient_name,
            "text": text,
            "at": int(self.chat.store.clock()),
        }
        if invite_code:
            frame["inviteCode"] = invite_code
        if kind == "guest":
            frame["toGuest"] = self.chat.presence.guest_handle_of(target)
        data = self.dumps(frame)

        for s in self.chat.sockets_of(who.account_id):
            s.send_text(data)

        if kind == "account":
            target_ref = self.chat.ref(target)
            sender_ref = self.chat.ref(who.account_id)
            blocked = self.chat.commands.ignores_ref(target_ref, sender_ref, who.account_id)
            if blocked:
                return
            for s in self.chat.sockets_of(target):
                s.send_text(data)
        elif kind == "guest":
            if not getattr(target, "closed", False) and target in self.chat.peers:
                target.send_text(data)

    def on_frame(self, peer, msg):
        parsed = self._validate_frame(peer, msg)
        if parsed is None:
            return
        who, to_str, guest_handle, text, invite_code = parsed
        try:
            if self.chat.store.is_banned(who.account_id):
                return self.chat.mistake(peer, "banned")
            if self.chat.store.muted_until(who.account_id):
                return self.chat.mistake(peer, "muted")
        except StoreError as e:
            return self.chat.trouble(peer, e, "rate")
        banned = self.chat.presence.restricted()[0]
        self._deliver(peer, who, to_str, guest_handle, text, invite_code, banned)

    async def on_frame_async(self, peer, msg, run_db):
        parsed = self._validate_frame(peer, msg)
        if parsed is None:
            return
        who, to_str, guest_handle, text, invite_code = parsed
        try:
            banned_me, muted_me = await run_db(
                lambda: (self.chat.store.is_banned(who.account_id), bool(self.chat.store.muted_until(who.account_id)))
            )
        except StoreError as e:
            return self.chat.trouble(peer, e, "rate")
        if banned_me:
            return self.chat.mistake(peer, "banned")
        if muted_me:
            return self.chat.mistake(peer, "muted")
        banned = (await self.chat.presence.refresh_restricted_async(run_db))[0]
        self._deliver(peer, who, to_str, guest_handle, text, invite_code, banned)
