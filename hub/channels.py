"""Allowlisted official Discord #channel mentions for Lobby Chat (Issue #102).

Strictly scoped to public text/announcement/forum channels in the configured `ANTS_HUB_DISCORD_GUILD`:
  - Never exposes private channels where `@everyone` (role id == guild_id) has VIEW_CHANNEL (1 << 10) denied.
  - Never exposes channels marked `block_all` (allow_write=False) in the Owner's `discord_bridge_channels` disallow list.
  - Never allows arbitrary external URLs: clients only receive `{guild, list: [{name, id}, ...]}` where every
    guild/channel id is a valid Discord snowflake and every name is a clean lowercase slug.
"""
import asyncio
import re

from . import config as configmod, discord as discordmod
from .store import StoreError

CHANNEL_SLUG = re.compile(r"[a-z0-9][a-z0-9_-]{0,99}\Z")
PUBLIC_CHANNEL_TYPES = frozenset((0, 5, 15, 16))     # GUILD_TEXT, GUILD_ANNOUNCEMENT, GUILD_FORUM, GUILD_MEDIA
VIEW_CHANNEL_BIT = 1 << 10                           # Discord permission flag VIEW_CHANNEL (1024)


def parse_channels_env(raw):
    """Parse `ANTS_HUB_DISCORD_CHANNELS` (`slug:snowflake,slug2:snowflake2`) -> tuple of `(slug, channel_id)`.
    Raises `configmod.ConfigError` on invalid entries."""
    text = (raw or "").strip()
    if not text:
        return ()
    seen = set()
    out = []
    for part in text.split(","):
        item = part.strip()
        if not item:
            raise configmod.ConfigError("ANTS_HUB_DISCORD_CHANNELS entries must be slug:channel_id pairs")
        name, sep, cid = item.partition(":")
        slug = name.strip().lstrip("#").lower()
        cid = cid.strip()
        if not sep or not CHANNEL_SLUG.match(slug) or not configmod.SNOWFLAKE.match(cid):
            raise configmod.ConfigError("ANTS_HUB_DISCORD_CHANNELS entries must be slug:channel_id pairs")
        if slug in seen:
            continue
        seen.add(slug)
        out.append((slug, cid))
    return tuple(out)


def is_public_guild_channel(ch, guild_id, blocked_ids=frozenset()):
    """Return `(slug, channel_id)` if Discord channel dict `ch` is a public text/forum/announcement channel
    in `guild_id` not denied to `@everyone` and not blocked by the disallow list; else None."""
    if not isinstance(ch, dict):
        return None
    cid = ch.get("id")
    if not isinstance(cid, str) or not configmod.SNOWFLAKE.match(cid) or cid in blocked_ids:
        return None
    if ch.get("type") not in PUBLIC_CHANNEL_TYPES:
        return None
    raw_name = ch.get("name")
    if not isinstance(raw_name, str):
        return None
    slug = raw_name.strip().lower()
    if not CHANNEL_SLUG.match(slug):
        return None
    overwrites = ch.get("permission_overwrites")
    if isinstance(overwrites, list):
        for ow in overwrites:
            if not isinstance(ow, dict):
                continue
            # In Discord, the @everyone role's ID equals the guild ID (type 0 = role).
            if str(ow.get("id", "")) == guild_id and ow.get("type") in (0, "0", "role", None):
                try:
                    deny = int(ow.get("deny", 0) or 0)
                except (TypeError, ValueError):
                    return None
                if deny & VIEW_CHANNEL_BIT:
                    return None
    return slug, cid


class DiscordChannels:
    """Maintains the allowlisted official public Discord channels for Lobby Chat `#channel` pills and autocomplete."""

    def __init__(self, cfg, store, limits, clock, log, client=None):
        self.cfg = cfg
        self.store = store
        self.limits = limits
        self.clock = clock
        self.log = log
        self.client = client
        self.guild_id = cfg.discord_guild if (cfg and cfg.discord_guild and configmod.SNOWFLAKE.match(cfg.discord_guild)) else ""
        self.static = tuple(getattr(cfg, "discord_channels", ()) or ()) if self.guild_id else ()
        self.entries = []         # list of {"name": slug, "id": snowflake}
        self.next_refresh = float("-inf")
        self.task = None
        self.on_change = None     # callback(payload_dict) invoked when live channel list changes
        if self.static:
            self.entries = [{"name": s, "id": cid} for s, cid in self.static[:limits.discord_channels_max]]

    def payload(self):
        """Return `{"guild": id, "list": [{"name", "id"}, ...]}` when non-empty, else None."""
        if not self.guild_id or not self.entries:
            return None
        return {"guild": self.guild_id, "list": list(self.entries)}

    def _bot_token(self):
        if not self.cfg:
            return ""
        return self.cfg.discord_bot_token or self.cfg.discord_bridge_token or ""

    def can_discover(self):
        return bool(self.guild_id and not self.static and self._bot_token())

    def stop(self):
        if self.task is not None:
            self.task.cancel()
            self.task = None

    def maybe_refresh(self, now, run_db=None):
        if not self.can_discover() or self.task is not None or now < self.next_refresh:
            return
        self.next_refresh = now + self.limits.discord_channels_refresh_seconds
        self.task = asyncio.ensure_future(self._refresh(run_db))
        self.task.add_done_callback(self._done)

    def _done(self, task):
        if self.task is task:
            self.task = None
        if not task.cancelled():
            task.exception()

    async def refresh_now(self, run_db=None):
        """Fetch public channels once from Discord API and update `self.entries`."""
        if not self.can_discover():
            return self.payload()
        await self._refresh(run_db)
        return self.payload()

    async def _refresh(self, run_db=None):
        token = self._bot_token()
        if not token or not self.guild_id:
            return
        client = self.client or discordmod.Discord(self.cfg, self.limits)
        try:
            status, data, _ = await client.guild_channels(self.guild_id, token)
        except discordmod.DiscordError:
            return
        if status != 200 or not isinstance(data, list):
            return
        blocked = set()
        if self.store is not None:
            try:
                rows = await run_db(self.store.discord_bridge_channels) if run_db is not None else self.store.discord_bridge_channels()
                blocked = {r.channel_id for r in rows if not r.allow_write}
            except StoreError:
                pass
        seen = set()
        found = []
        for ch in data:
            parsed = is_public_guild_channel(ch, self.guild_id, blocked)
            if parsed is None:
                continue
            slug, cid = parsed
            if slug in seen:
                continue
            seen.add(slug)
            found.append({"name": slug, "id": cid})
        found.sort(key=lambda item: item["name"])
        found = found[:self.limits.discord_channels_max]
        if found != self.entries:
            self.entries = found
            if self.on_change is not None and self.entries:
                self.on_change(self.payload())
