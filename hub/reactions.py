"""Lobby Chat message reactions (Issue #105): validation, rate limits, persistence, and real-time broadcast.

Up frame:
  {"t": "react", "id": <int line_id>, "emoji": "<single emoji grapheme>"}
Down frame (broadcast to every connected peer):
  {"t": "react", "id": <int line_id>, "reactions": {"<emoji>": ["Alice", "Bob"], ...}}
"""
import unicodedata

from .limits import RateByAccount
from .store import StoreError

MAX_EMOJI_CODEPOINTS = 16
MAX_EMOJI_BYTES = 32
ZWJ = "\u200d"
VS16 = "\ufe0f"
KEYCAP = "\u20e3"
KEYCAP_BASES = frozenset("0123456789#*")


def _is_regional(cp):
    return 0x1F1E6 <= cp <= 0x1F1FF


def _is_skin_tone(cp):
    return 0x1F3FB <= cp <= 0x1F3FF


def _is_emoji_base(cp):
    if 0x1F000 <= cp <= 0x1FAFF and not _is_regional(cp) and not _is_skin_tone(cp):
        return True
    if 0x2600 <= cp <= 0x27BF or 0x2300 <= cp <= 0x23FF or 0x2B00 <= cp <= 0x2BFF:
        return True
    if 0x25AA <= cp <= 0x25FE or 0x2194 <= cp <= 0x21AA or 0x2934 <= cp <= 0x2935:
        return True
    return cp in (0x00A9, 0x00AE, 0x203C, 0x2049, 0x2122, 0x2139, 0x3030, 0x303D, 0x3297, 0x3299)


def _valid_single_component(part):
    """Validate one emoji component (no ZWJ): either a single emoji base (+ optional VS16/skin tone),
    a keycap sequence, a pair of regional indicators, or a black-flag subdivision tag sequence."""
    if not part:
        return False
    # Keycap sequence: 0-9, #, or * + optional VS16 + U+20E3
    if len(part) in (2, 3) and part[0] in KEYCAP_BASES and part[-1] == KEYCAP:
        return len(part) == 2 or part[1] == VS16
    # Regional indicator flag pair (exactly 2 regional indicator letters)
    if len(part) == 2 and _is_regional(ord(part[0])) and _is_regional(ord(part[1])):
        return True
    # Subdivision flag: U+1F3F4 + 1..6 lowercase ASCII tag chars + U+E007F
    if len(part) >= 3 and ord(part[0]) == 0x1F3F4 and ord(part[-1]) == 0xE007F:
        return len(part) <= 8 and all(0xE0030 <= ord(c) <= 0xE007A for c in part[1:-1])
    # Standard emoji base + optional VS16 + optional Fitzpatrick skin tone
    cp0 = ord(part[0])
    if not _is_emoji_base(cp0):
        return False
    if unicodedata.category(part[0]) in ("Cc", "Cf", "Cs", "Co", "Cn"):
        return False
    rest = part[1:]
    if not rest:
        return True
    if rest == VS16:
        return True
    if len(rest) == 1 and _is_skin_tone(ord(rest[0])):
        return True
    if len(rest) == 2 and rest[0] == VS16 and _is_skin_tone(ord(rest[1])):
        return True
    return False


def valid_reaction_emoji(raw):
    """Return True iff `raw` is a single safe Unicode emoji grapheme suitable for a chat reaction."""
    if not isinstance(raw, str) or not (1 <= len(raw) <= MAX_EMOJI_CODEPOINTS):
        return False
    if len(raw.encode("utf-8")) > MAX_EMOJI_BYTES:
        return False
    if "<" in raw or ">" in raw:
        return False
    for ch in raw:
        cat = unicodedata.category(ch)
        if ch != ZWJ and cat in ("Cc", "Cf", "Cs", "Co", "Cn", "Zs", "Zl", "Zp"):
            return False
    parts = raw.split(ZWJ)
    if not (1 <= len(parts) <= 4):
        return False
    return all(_valid_single_component(p) for p in parts)


class Reactions:
    def __init__(self, chat, limits, clock, dumps):
        self.chat = chat
        self.limits = limits
        self.clock = clock
        self.dumps = dumps
        self.rate = RateByAccount(limits.react_burst, limits.react_refill_seconds)
        self.cache = {}  # line_id -> {emoji: [name, ...]} for lines in chat.ring

    def load_initial(self):
        """Populate in-memory cache for lines currently in chat.ring (called on startup)."""
        ids = [line.id for line in self.chat.ring]
        if not ids:
            return
        try:
            self.cache = self.chat.store.reactions_for_lines(ids)
        except StoreError:
            self.cache = {}

    def for_line(self, line_id):
        return self.cache.get(line_id)

    def lines_gone(self, ids):
        for line_id in ids:
            self.cache.pop(line_id, None)

    def reload_ring(self):
        """Refresh cached reactions for all lines in chat.ring (e.g. after Forget me)."""
        ids = [line.id for line in self.chat.ring]
        if not ids:
            self.cache.clear()
            return
        try:
            fresh = self.chat.store.reactions_for_lines(ids)
        except StoreError:
            return
        changed = []
        for line_id in ids:
            before = self.cache.get(line_id) or {}
            after = fresh.get(line_id) or {}
            if before != after:
                changed.append((line_id, after))
        self.cache = fresh
        for line_id, grouped in changed:
            self.chat.broadcast({"t": "react", "id": line_id, "reactions": grouped})

    async def reload_ring_async(self, run_db):
        """Async version of reload_ring: DB fetch runs off-loop, WS broadcast stays on the event loop."""
        ids = [line.id for line in self.chat.ring]
        if not ids:
            self.cache.clear()
            return
        try:
            fresh = await run_db(self.chat.store.reactions_for_lines, ids)
        except StoreError:
            return
        changed = []
        for line_id in ids:
            before = self.cache.get(line_id) or {}
            after = fresh.get(line_id) or {}
            if before != after:
                changed.append((line_id, after))
        self.cache = fresh
        for line_id, grouped in changed:
            self.chat.broadcast({"t": "react", "id": line_id, "reactions": grouped})

    def forget_idle(self, now):
        self.rate.forget_idle(now)

    def _validate_frame(self, peer, msg):
        who = peer.identity
        if who is None:
            self.chat.mistake(peer, "login")
            return None
        line_id = msg.get("id")
        emoji = msg.get("emoji")
        if set(msg) != {"t", "id", "emoji"} or type(line_id) is not int or not 0 < line_id < 2 ** 62 or not valid_reaction_emoji(emoji):
            self.chat.mistake(peer, "bad")
            return None
        if who.young:
            self.chat.mistake(peer, "young")
            return None
        return who, line_id, emoji

    def _finish_toggle(self, peer, line_id, status, grouped):
        if status == "gone":
            return self.chat.mistake(peer, "bad")
        if status == "full":
            return self.chat.mistake(peer, "rate", count=False)
        if any(l.id == line_id for l in self.chat.ring):
            if grouped:
                self.cache[line_id] = grouped
            else:
                self.cache.pop(line_id, None)
        self.chat.broadcast({"t": "react", "id": line_id, "reactions": grouped})

    def on_frame(self, peer, msg):
        parsed = self._validate_frame(peer, msg)
        if parsed is None:
            return
        who, line_id, emoji = parsed
        try:
            if self.chat.store.is_banned(who.account_id):
                return self.chat.mistake(peer, "banned")
            if self.chat.store.muted_until(who.account_id):
                return self.chat.mistake(peer, "muted")
        except StoreError as e:
            return self.chat.trouble(peer, e, "rate")
        if not self.rate.take(self.chat.key_of(who.account_id), self.clock()):
            return self.chat.mistake(peer, "rate", count=False)
        try:
            if self.chat.store.size() >= self.limits.db_max_bytes:
                return self.chat.mistake(peer, "rate", count=False)
            status, grouped = self.chat.store.reaction_toggle(
                line_id, self.chat.ref(who.account_id), who.name, emoji, self.limits.react_max_emojis
            )
        except StoreError as e:
            return self.chat.trouble(peer, e, "rate")
        self._finish_toggle(peer, line_id, status, grouped)

    async def on_frame_async(self, peer, msg, run_db):
        parsed = self._validate_frame(peer, msg)
        if parsed is None:
            return
        who, line_id, emoji = parsed
        try:
            banned, muted = await run_db(
                lambda: (self.chat.store.is_banned(who.account_id), bool(self.chat.store.muted_until(who.account_id)))
            )
        except StoreError as e:
            return self.chat.trouble(peer, e, "rate")
        if banned:
            return self.chat.mistake(peer, "banned")
        if muted:
            return self.chat.mistake(peer, "muted")
        if not self.rate.take(self.chat.key_of(who.account_id), self.clock()):
            return self.chat.mistake(peer, "rate", count=False)
        try:
            if (await run_db(self.chat.store.size)) >= self.limits.db_max_bytes:
                return self.chat.mistake(peer, "rate", count=False)
            ref = self.chat.ref(who.account_id)
            status, grouped = await run_db(
                self.chat.store.reaction_toggle, line_id, ref, who.name, emoji, self.limits.react_max_emojis
            )
        except StoreError as e:
            return self.chat.trouble(peer, e, "rate")
        self._finish_toggle(peer, line_id, status, grouped)
