"""The chat itself: who may say what, the last lines, moderation. No sockets here: a peer is any object with `identity`, `send_text(bytes)`, `close(code, reason)` and `strike()`
(hub/server.py has the real one), so the tests drive this with plain fakes. `charge()` is a refusal that is not counted as a mistake: it costs the socket a frame more.

Messages (JSON, "v":1; docs/HUB.md has the table):
  up    {"t":"say","text":"..."}   {"t":"ping"}   {"t":"who"}   {"t":"here",...}      (the last two: hub/presence.py)
        {"t":"pics","on":true|false}                 the switch of the account's Discord picture (a login is needed; a hub without the Discord login does not know it); switching off deletes the copy at once,
                                                     switching on shows nothing until the next login; the answer is the whole `you` again (the account's every socket; for a request that changes nothing, the asking socket alone), or `err pics` (not a boolean, past the limit, blocked)
        {"t":"dm"|"dmopen"|"dmread"|"dmdel"|"dmreport",...}   private messages (a login is needed; hub/messages.py has the frames and every refusal)
        {"t":"pick","pick":"display"|"username"}     which of its two names the account is shown by (only an account that has a display name as well may); stored, then every socket of
                                                     the account is closed (the same call as a logout's: end_logins), and the page connects again and reads the new name in the welcome
  down  {"t":"welcome",...}  {"t":"line",...}  {"t":"del","id":n}  {"t":"online","n":n}  {"t":"who",...}  {"t":"err","code":"login|rate|quota|muted|banned|long|empty|young|bad|here|pick|pics|power|role|who"}
        {"t":"cmds","rows":[...]}                    the commands that the account has (hub/commands.py): after the welcome of a login and with every `you` that a change of role makes
        {"t":"reply","c":word,"r":code,...}          the private answer to a command of hub/commands.py (/help, /ignore, /unignore, /bots; a word that is not the account's own is `unknown`)
        {"t":"follows","rows":[...]}                 the people that the account follows, to its own sockets only (hub/follows.py); {"t":"msgs"|"msg"|"thread"|"dmx"|"dmreported",...}: private messages (hub/messages.py)
        {"t":"you","you":{...}}                      the whole `you` again, to every socket of an account whose role changed (hub/roles.py: who is a moderator or an administrator) or whose picture
                                                     arrived, went, was switched or blocked (hub/pictures.py `sync`)
        {"t":"ok","c":"mute|unmute|del|kick|ban|unban|nopic|pic"}   the private answer to a moderator's command that was done
        {"t":"bans","rows":[{"u","at"}]}             the private answer to /bans (a username, never an id; the newest 50)
        {"t":"bye","why":"kicked|banned"}            to every socket of a person who was kicked or banned, just before the hub closes it
A line that starts with one `/` is a command and never a line (hub/commands.py: the one table of the commands, their ranks and their answers; docs/HUB_COMMANDS.md); `//` says one slash as a line. A moderator's
commands are /mute username minutes, /unmute username, /del id, /kick username, /ban username, /unban username, /bans, /mutes, /nopic username and /pic username, in any case. Who may do what to whom is
one table (`allowed`); before an action the role of the one who acts and of the one acted on must have been answered by Discord within the last minute (hub/roles.py `fresh`, `confirm`), else an
urgent lookup is waited for, and one that fails refuses the action (`err role`). Every action that is done is written to the moderators' log by a pseudonymous reference of the account (hub/pseudo.py),
never the id; a kick or a ban is told to everybody as a line of the chat that names the person ("<name> was kicked.": a line of the account "" and the name `system`, kept like any other line).
A name is not unique (Discord display names are not), so nothing that a moderator or a page does with a person goes by the name that is shown: a line and `you` carry `k`, a short key of the
account that is made new with every start, and a moderator's `/mute` takes the username, the one name that is unique. The username of an author is sent only to moderators (`u` in a line,
and only where it is not the name shown); the frame of everybody else never holds it.
An `err` and every message that cannot be read count as a mistake of the socket (peer.strike()): twenty in a minute close it. A line is kept only if the account's own limit, the limit of
all accounts together and the size of the database allow it (`rate` otherwise; `quota` when the account has said its lines for the hour or for the day); a moderator's command is never refused for those.
"""
import asyncio
import collections
import hashlib
import hmac
import io
import json
import math
import os
import re

from . import PROTOCOL, admin as adminmod, commands as commandsmod, follows as followsmod, images as imagesmod, messages as messagesmod, nicknames as nicknamesmod, people as peoplemod, presence as presencemod, pseudo, reactions as reactionsmod, session as sessionmod, text as textrules, whispers as whispersmod
from .commands import NEEDS, RANK
from .limits import AccountLimits, RateByAccount, SlidingWindow, TokenBucket
from .store import PICKS, StoreError
from .store.base import IMAGE_NAME, SHOW_OFF, SHOW_ON, ImageGone, parse_reply_to_id

NUMBER = re.compile(r"[0-9]{1,9}\Z")
MAX_CHAT_MUTE_MINUTES = 10080               # a moderator's /mute: a week at the most (the command line has no such bound)
SYSTEM = "system"                           # who a line of the hub's own is from: a reserved name (hub/text.py), which no account can have
BANS_SHOWN = 50                             # the newest bans that /bans lists
MUTES_SHOWN = 50                            # the mutes that /mutes lists (the ones that end soonest first)
PURGE_MINUTES = 60                          # `/ban who purge`: the lines of the person from this many minutes back are taken off every screen
LINE_WORD = re.compile(r"#[0-9]{1,9}\Z")     # a person named by the number of one of their lines: no username has a `#` (hub/text.py NAME)
ROW_WORD = re.compile(r"row:[0-9]{1,9}\Z")   # ... or by the number of their row in the list of the front page (no username has a `:`)
PICS_REFUSED = "pics"                       # the code of the `err` for a `pics` that is not done
PICK_REFUSED = "pick"                       # the code of the `err` for a `pick` that is not done (a page that reads the codes of its lines must not take it for one)
ROOM_COLOR = re.compile(r"#[0-9a-fA-F]{6}\Z")
ROOM_COLORS_MAX = 500
_UNSET = object()                           # distinguishes omitted nick_row (query store) from pre-fetched None (no nickname row; never re-query on-loop)


def dumps(obj):
    return json.dumps(obj, ensure_ascii=False, separators=(",", ":")).encode("utf-8")


def allowed(command, actor, target, same):
    """THE table of the powers: may somebody of role `actor` (`none`, `mod`, `admin`) do `command` to somebody of role `target` (None: the command has no target), `same` when that is themselves? The
    rank of the actor must be the command's; nobody acts on themselves (but anybody with a role may delete a line of their own: that is no power over a person); and the target's rank must be below
    the actor's, so a moderator has no power over a moderator or an administrator, an administrator none over an administrator (and so none over the owner account, which is always one)."""
    if RANK[actor] < NEEDS[command]:
        return False
    if target is None:
        return True
    if same:
        return command == "del"
    return RANK[target] < RANK[actor]


class Chat:
    def __init__(self, store, roles, limits, clock, login):
        self.store = store
        self.roles = roles                          # who is a moderator or an administrator (hub/roles.py): role_of(account) is `none`, `mod` or `admin`
        roles.connected = self.accounts
        roles.changed = self.role_changed
        roles.on_names = self.names_changed
        self.limits = limits
        self.clock = clock
        self.login = login
        self.account_limits = AccountLimits(limits)
        self.guest_chat = SlidingWindow(limits.burst, 10)
        self.global_limit = TokenBucket(limits.global_burst, limits.global_refill_seconds, clock())      # all accounts together: what the database is asked to keep
        self.wait_limits = RateByAccount(limits.roles_urgent_actor_burst, limits.roles_urgent_actor_refill_seconds)      # the commands of a moderator that wait for lookups, across all its sockets
        self.named_limits = RateByAccount(limits.named_lines_burst, limits.named_lines_refill_seconds)               # the kicks and the bans of a moderator: each one is a line for everybody
        self.pick_limits = RateByAccount(limits.pick_burst, limits.pick_refill_seconds)               # an account's switches between its two names, across all its tabs
        self.pics_limits = RateByAccount(limits.pics_burst, limits.pics_refill_seconds)               # an account's switches of its picture, across all its tabs (keyed by the run's key of the account)
        self.commands = commandsmod.Commands(self, dumps)           # the table of the commands, who may use which, the answers, /ignore and /bots (hub/commands.py)
        self.images = None                          # hub/images.py Images (the hub makes it): who may post an image, and the files; none, and no image field anywhere, in the tests that have no hub
        self.delimg_limits = RateByAccount(limits.commands_other_burst, limits.commands_other_refill_seconds)       # a person's deletes of its own images, across all its tabs (the hub's key of the account)
        self.pictures = None                        # hub/pictures.py Pictures on a hub that has the Discord login (the login sets it): none, and no picture field anywhere, on a hub without it
        self.salt = os.urandom(16)                  # the key of an account (key_of) is made with this: it changes with every start, so it names nobody for longer than the hub runs
        self.peers = presencemod.Peers()
        self.presence = presencemod.Presence(self, limits, clock, dumps)       # (who is here: the list of the front page)
        self.people = peoplemod.People(self, limits, clock, dumps)              # (the alerts of an account's bell, invitations to a room, mentions: hub/people.py)
        self.follows = followsmod.Follows(self, limits, clock, dumps)           # (the people that an account follows, and the alert when one of them opens a room: hub/follows.py)
        self.nicknames = nicknamesmod.Nicknames(self, limits, clock, dumps)     # (nicknames, tags, guests' names and the pass for the game server: hub/nicknames.py)
        self.messages = messagesmod.Messages(self, limits, clock, dumps)        # (private messages and the reports of them: hub/messages.py)
        self.reactions = reactionsmod.Reactions(self, limits, clock, dumps)     # (Lobby Chat message reactions: hub/reactions.py)
        self.whispers = whispersmod.Whispers(self, limits, clock, dumps)        # (live whispers & clickable Lobby Invites to players and guests: hub/whispers.py)
        self.channels = None                        # optional hub/channels.py DiscordChannels (attached by Hub)
        self.ref_cache = {}                         # account -> its reference (a keyed hash that never changes while the hub's secret does not: made once)
        self.on_store_error = None                  # called with the error when the database cannot be used for a message (the hub logs it, not more than once in a while)
        self.end_ai = None                          # end_ai(account): the hub's call that disarms the account's Map Maker tab (hub/airelay.py); a kick and a ban call it, whether or not a chat socket is open
        self.end_logins = None                      # end_logins(account=...): the hub's call that closes every socket of an account (a logout's and a forget's too); the hub sets it
        self.on_command_error = None                # called with the error when a command that waited for a lookup failed for a bug (the hub logs its class)
        self.kicks = {}  # (account or address, key) -> monotonic deadline
        self.ip_bans = {}  # address -> display name, all sessions
        self.guest_bans = {}  # address bucket -> (monotonic deadline, guest name at ban time)
        self.busy = {}                              # peer -> the task of its command that waits for a lookup of roles (one at a time for a socket)
        self.bg_tasks = set()                       # background tasks spawned by MariaDB callbacks (cancelled on hub stop)
        self.room_colors = collections.OrderedDict()
        self.room_color_owners = collections.OrderedDict()
        self.color_rooms = {}
        self.secret = None                          # the key of the pseudonymous references (store.secret(), read at the first use)
        self.run_db = None                          # optional async DB offloader set by Hub when MariaDB is active
        self.ring = collections.deque(maxlen=limits.history_lines)
        for line in store.recent_lines(limits.history_lines):
            self.ring.append(line)
        self.deleted_seq = store.last_deletion()
        self.reactions.load_initial()
        try:
            self.pinned = store.pinned_get()
        except StoreError:
            self.pinned = None

    # ---- peers ----------------------------------------------------------------------------------------------------------------------------

    def recent(self):
        """The last lines, oldest first, without those that are past their time (they are deleted from the database; the screens of newcomers must not show them either)."""
        cutoff = int(self.store.clock()) - self.store.retention
        for line in [l for l in self.ring if l.at < cutoff]:
            self.ring.remove(line)
        return list(self.ring)

    def key_of(self, account):
        """A short key of an account for the pages of this run of the hub (a keyed hash: it is made new with every start): a line is its author's by this key and not by its name, which
        is not unique. It says nothing of the account to anybody who does not have the id."""
        return hmac.new(self.salt, account.encode("utf-8"), hashlib.sha256).hexdigest()[:12]

    def is_mod(self, account):
        """Whether the account may moderate: it holds the moderator's or the administrator's role (hub/roles.py)."""
        return self.roles.role_of(account) != "none"

    def accounts(self):
        """The accounts that have a socket open (the roles ask only about these)."""
        return {p.identity.account_id for p in self.peers if p.identity is not None and not getattr(p, "closed", False)}

    def _spawn_bg(self, coro):
        task = asyncio.ensure_future(coro)
        self.bg_tasks.add(task)
        task.add_done_callback(self.bg_tasks.discard)

    async def _send_you_async(self, peers, send_commands=False):
        nick_accounts = {p.identity.account_id for p in peers if p.identity is not None and p.identity.nick and not getattr(p, "closed", False)}
        rows = await self.run_db(lambda: {a: self.nicknames.row(a) for a in nick_accounts}) if nick_accounts else {}
        for peer in peers:
            who = peer.identity
            if who is None or getattr(peer, "closed", False) or peer not in self.peers:
                continue
            peer.send_text(dumps({"t": "you", "you": self.you_of(who, nick_row=rows.get(who.account_id))}))
            if send_commands:
                self.commands.send_list(peer)

    async def _names_changed_async(self, account, nick, display):
        def _update():
            profile = self.store.profile(account)
            if profile is None or not textrules.valid_name(profile.username):
                return None, None
            wanted = nick if nick and nick != profile.username else display
            if wanted == profile.username:
                wanted = ""
            if wanted != profile.display:
                self.store.set_profile(account, profile.username, wanted, self.limits.profiles_total)
                profile = self.store.profile(account)
            if profile is None:
                return None, None
            return profile, self.nicknames.row(account)

        try:
            profile, nick_row = await self.run_db(_update)
        except StoreError as e:
            if self.on_store_error:
                self.on_store_error(e)
            return
        if profile is None:
            return
        display = profile.display if textrules.valid_shown(profile.display) else ""
        peers = [p for p in list(self.peers) if p.identity is not None and p.identity.account_id == account and not getattr(p, "closed", False)]
        if not peers:
            return
        dressed = await self.run_db(lambda: [self.nicknames.dress(sessionmod.renamed(p.identity, profile.username, display, profile.pick)) for p in peers])
        for peer, now in zip(peers, dressed):
            if getattr(peer, "closed", False) or peer not in self.peers or peer.identity is None or peer.identity.account_id != account:
                continue
            if now != peer.identity:
                peer.identity = now
                peer.send_text(dumps({"t": "you", "you": self.you_of(now, nick_row=nick_row)}))

    def role_changed(self, account):
        """The role of an account is not what its pages were told: every socket of it gets the whole `you` again."""
        peers = [p for p in list(self.peers) if p.identity is not None and p.identity.account_id == account and not getattr(p, "closed", False)]
        if self.run_db is not None and any(p.identity.nick for p in peers):
            return self._spawn_bg(self._send_you_async(peers, send_commands=True))
        for peer in peers:
            peer.send_text(dumps({"t": "you", "you": self.you_of(peer.identity)}))
            self.commands.send_list(peer)                  # (the commands that the account has are the commands of its new role)

    def names_changed(self, account, nick, display):
        """The member answer of Discord says the account's server nickname (`nick`, '' for none that may be shown) and its display name (`display`, '' for none, None when the answer did not say). The
        name that an account is shown by is the nickname if there is one, else the display name, else the username: it is kept as the profile's display name (what a login makes of it, which
        the next login makes again), and every socket of the account that is open gets it at once, with a whole `you` frame. A person who chose the username keeps it (only the other name
        changes). Nothing changed: nothing is written and nothing is sent. Lines that were written keep the name they were written with."""
        if display is None and not nick:
            return                                    # (nothing to say: the answer had no display name, and a nickname that is gone leaves what the profile had)
        if self.run_db is not None:
            return self._spawn_bg(self._names_changed_async(account, nick, display))
        try:
            profile = self.store.profile(account)
            if profile is None or not textrules.valid_name(profile.username):
                return
            wanted = nick if nick and nick != profile.username else display       # (a nickname equal to the username is no nickname: the display name stays)
            if wanted == profile.username:
                wanted = ""
            if wanted != profile.display:
                self.store.set_profile(account, profile.username, wanted, self.limits.profiles_total)
                profile = self.store.profile(account)
        except StoreError as e:
            if self.on_store_error:
                self.on_store_error(e)
            return
        if profile is None:
            return
        display = profile.display if textrules.valid_shown(profile.display) else ""
        for peer in list(self.peers):
            who = peer.identity
            if who is None or who.account_id != account or getattr(peer, "closed", False):
                continue
            now = self.nicknames.dress(sessionmod.renamed(who, profile.username, display, profile.pick))
            if now != who:
                peer.identity = now
                peer.send_text(dumps({"t": "you", "you": self.you_of(now)}))

    def picture_changed(self, refs):
        """The pictures of the accounts with these references arrived, went or were switched (hub/pictures.py `sync`): every socket of each gets the whole `you` again."""
        peers = [p for p in list(self.peers) if p.identity is not None and not getattr(p, "closed", False) and self.ref(p.identity.account_id) in refs]
        if self.run_db is not None and any(p.identity.nick for p in peers):
            return self._spawn_bg(self._send_you_async(peers))
        for peer in peers:
            peer.send_text(dumps({"t": "you", "you": self.you_of(peer.identity)}))

    def images_changed(self, refs):
        """The posting of images of the accounts with these references changed (hub/images.py `sync`: a flag was set or lifted, here or by the command line): every socket of each gets the whole `you` again."""
        if not refs:
            return
        peers = [p for p in list(self.peers) if p.identity is not None and not getattr(p, "closed", False) and (refs is imagesmod.EVERYBODY or self.ref(p.identity.account_id) in refs)]
        if self.run_db is not None and any(p.identity.nick for p in peers):
            return self._spawn_bg(self._send_you_async(peers))
        for peer in peers:
            peer.send_text(dumps({"t": "you", "you": self.you_of(peer.identity)}))

    def sync_images(self):
        """The flags are read again at once (after a command that sets or lifts one) and the pages of the accounts that they change are told; a database that refuses leaves it to the clock's look."""
        if self.images is not None and self.images.on:
            try:
                self.images_changed(self.images.sync())
            except StoreError as e:
                if self.on_store_error:
                    self.on_store_error(e)

    def sweep_images(self):
        """The files of the images whose lines are deleted or gone are deleted now (hub/images.py `sweep`): right after the line goes, so that nothing that was taken off the screens stays on the site."""
        if self.images is not None and self.images.files:
            try:
                self.images.sweep()
            except StoreError as e:
                if self.on_store_error:
                    self.on_store_error(e)

    def sync_pictures(self):
        """The pictures are read again after a kick or a ban; a database that refuses leaves it to the clock's look a tick later: the act is done, and its public line and its answer must not depend on a look."""
        if self.pictures is not None:
            try:
                self.pictures.sync()
            except StoreError as e:
                if self.on_store_error:
                    self.on_store_error(e)

    def you_of(self, who, nick_row=_UNSET):
        """What a page is told of its own account (the welcome's `you`, and /hub/me): the name that is shown, `role` (`none`, `mod` or `admin`; from Discord, never from a page), `mod` (true for
        both roles, for pages that read only that), the key of its lines `k`; and, only where the account has a display name as well and so can choose, `pick` (the name that is shown: "display"
        or "username") and `other` (the name that it is not shown by). Nothing else."""
        role = self.roles.role_of(who.account_id)
        you = {"name": who.name, "mod": role != "none", "role": role, "k": self.key_of(who.account_id)}
        if who.nick:
            you.update(self.nicknames.state_of_row(nick_row) if nick_row is not _UNSET else self.nicknames.state(who))       # (the nickname and the tag, when each was set and when it may change again: hub/nicknames.py)
        if who.other:
            you["pick"], you["other"] = who.pick, who.other
            entry = getattr(self.roles, "entries", {}).get(who.account_id)
            if entry is not None and entry.nick and who.name == entry.nick and entry.display and entry.display not in (who.name, who.username):
                you["next"] = entry.display      # (the name that comes after the server nickname: a page whose game cannot take the nickname tries it before the username)
        if self.images is not None and self.images.on:
            you["img"] = self.images.state_of(who.account_id)      # (`on`, `role`, `off` or `wait`: hub/images.py; absent where the hub has no converter)
        if self.pictures is not None:
            ref = self.ref(who.account_id)
            you["pics"] = self.pictures.state_of(ref)
            name = self.pictures.name_of(ref)
            if name:
                you["pic"] = name
        return you

    def welcome(self, peer, names=None, nick_row=_UNSET, want_picture=True):
        you = peer.identity
        if you is not None:
            self.roles.want(you.account_id)                       # (its role is asked at the front of the queue; the welcome says the last answer, and a `you` frame follows a new one)
            if want_picture and self.pictures is not None:
                self.pictures.want(you.account_id)                # (where the roles' check does not say what the picture is, its profile is asked for when that is due)
        lines = [l for l in self.recent() if not self.commands.hides(l, you)]        # (what a person ignores is not in the history that it is sent)
        if names is None and you is not None and self.is_mod(you.account_id):
            names = self.usernames([l.account for l in lines])                       # (only a moderator's welcome has the usernames)
        welcome = {"t": "welcome", "v": PROTOCOL, "you": self.you_of(you, nick_row=nick_row) if you else None, "login": bool(self.login), "presence": True,
                   "online": self.presence.people(), "history": [self.line_of(l, names) for l in lines]}
        if you:
            welcome["me"] = self.presence.row_id(you.account_id)       # (the number of the account's own row in the list: the page leaves that row out of its groups)
        else:
            welcome["me"] = self.presence.guest_row_id(peer)           # (the number of this guest socket's own row in the list)
        ch_payload = self.channels.payload() if self.channels is not None else None
        if ch_payload is not None:
            welcome["channels"] = ch_payload
        if self.pinned is not None:
            welcome["pin"] = {"text": self.pinned["text"], "by": self.pinned["by"]}
        return welcome

    def usernames(self, accounts):
        """account -> username for those of `accounts` whose username is known, for a moderator's eyes: a socket of the account that is open now says it, else the account's profile (an account
        with no profile, a purged one, has none: its lines go without)."""
        here = {p.identity.account_id: p.identity.username for p in self.peers if p.identity is not None and not getattr(p, "closed", False)}
        found = {}
        for account in set(accounts):
            name = here.get(account)
            if name is None:
                try:
                    profile = self.store.profile(account)
                except StoreError:
                    profile = None
                name = profile.username if profile else None
            if name:
                found[account] = name
        return found

    def line_of(self, line, names=None):
        """A line as it goes to a page: `k` is its author's key (the page tells its own lines by it, since names are not unique). `names` (account -> username) is given only for a moderator's
        copy: it adds `u`, the author's username, where that is not the name that the line shows."""
        out = {"id": line.id, "at": line.at, "who": line.name, "text": line.text, "mod": bool(line.mod), "k": self.key_of(line.account) if line.account else ""}
        if line.tag:
            out["tag"] = line.tag                      # (the tag that the author had when it wrote the line: docs/HUB_NICKNAMES.md)
        if line.mod:
            out["role"] = "admin" if line.mod >= RANK["admin"] else "mod"      # (what the author was when it wrote the line: a mark for the pages and never a reason to allow anything)
        if not line.account:
            out["sys"] = True                      # (a line of the hub's own: nobody's, so it has no key)
        if line.img is not None:
            image = line.img
            out["img"] = {"n": image.name, "x": image.x, "w": image.w, "h": image.h, "tw": image.tw, "th": image.th}
            if image.anim:
                out["img"]["a"] = 1                                # (animated: the page plays it while it is on screen)
        username = names.get(line.account) if names else None
        if username and username != line.name:
            out["u"] = username
        marks = self.people.marks.get(line.id)
        if marks:
            out["m"] = marks                           # (the names that the line marks: [start, length, key] in UTF-16 units of `text`; hub/people.py)
        rx = self.reactions.for_line(line.id)
        if rx:
            out["reactions"] = rx
        if line.reply is not None and (not line.reply.at or line.reply.at >= int(self.store.clock()) - self.store.retention):
            out["replyTo"] = {"id": line.reply.id, "author": line.reply.author, "text": line.reply.text}
        return out

    def broadcast(self, obj):
        data = dumps(obj)
        for peer in list(self.peers):
            peer.send_text(data)

    def online(self):
        self.broadcast({"t": "online", "n": self.presence.people()})

    def _reply_ping(self, peer, msg):
        ts = msg.get("ts")
        if presencemod.whole(ts, 0, 9_999_999_999_999):
            peer.send_text(dumps({"t": "online", "n": self.presence.people(), "ts": ts}))
        else:
            peer.send_text(dumps({"t": "online", "n": self.presence.people()}))      # the answer to a ping is the online count: the page learns that the hub is alive

    # ---- messages from a peer -------------------------------------------------------------------------------------------------------------

    def guest_refusal(self, peer, kind):
        if peer.identity is None and kind in ("say", "whisper", "react"):
            now = self.clock()
            if getattr(peer, "guest_mute_until", 0) > now:
                return "muted"
            if not self.guest_chat.take(getattr(peer, "key", "unknown"), now):
                return "rate"
        return None

    def on_text(self, peer, raw):
        """One text frame from a peer: JSON, an object with a "t"."""
        try:
            msg = json.loads(raw, parse_constant=self.refuse_constant)
        except (ValueError, RecursionError):
            return self.mistake(peer, "bad")
        if not isinstance(msg, dict):
            return self.mistake(peer, "bad")
        kind = msg.get("t")
        refusal = self.guest_refusal(peer, kind)
        if refusal:
            return self.mistake(peer, refusal)
        if kind == "ping":
            self._reply_ping(peer, msg)
        elif kind == "say":
            self.on_say(peer, msg.get("text"), msg.get("img"), msg.get("replyTo"))
        elif kind == "del":
            self.on_del(peer, msg)
        elif kind == "delimg":
            self.on_delimg(peer, msg)
        elif kind == "who":
            self.presence.on_who(peer)
        elif kind == "here":
            self.presence.on_here(peer, msg)
        elif kind == "room_colors_sync":
            self.on_room_colors_sync(peer, msg)
        elif kind == "room_colors":
            self.on_room_colors(peer, msg)
        elif kind == "pick":
            self.on_pick(peer, msg)
        elif kind == "name":
            self.nicknames.on_frame(peer, msg)
        elif kind == "seen":
            self.people.on_seen(peer, msg)
        elif kind == "clearalerts":
            self.people.on_clear(peer, msg)
        elif kind == "note":
            self.people.on_note(peer, msg)
        elif kind == "react":
            self.reactions.on_frame(peer, msg)
        elif kind == "whisper":
            self.whispers.on_frame(peer, msg)
        elif kind == "client":
            self.presence.on_client(peer, msg)
        elif kind in messagesmod.FRAMES:
            self.messages.on_frame(peer, kind, msg)
        elif kind == "pics" and self.pictures is not None:
            self.on_pics(peer, msg)
        else:
            self.mistake(peer, "bad")

    async def on_text_async(self, peer, raw, run_db):
        """Async text-frame dispatcher offloading MariaDB store calls off the event loop."""
        try:
            msg = json.loads(raw, parse_constant=self.refuse_constant)
        except (ValueError, RecursionError):
            return self.mistake(peer, "bad")
        if not isinstance(msg, dict):
            return self.mistake(peer, "bad")
        kind = msg.get("t")
        refusal = self.guest_refusal(peer, kind)
        if refusal:
            return self.mistake(peer, refusal)
        if kind == "ping":
            self._reply_ping(peer, msg)
        elif kind == "say":
            await self.on_say_async(peer, msg.get("text"), msg.get("img"), run_db, msg.get("replyTo"))
        elif kind == "del":
            await self.on_del_async(peer, msg, run_db)
        elif kind == "delimg":
            await self.on_delimg_async(peer, msg, run_db)
        elif kind == "who":
            await self.presence.on_who_async(peer, run_db)
        elif kind == "here":
            await self._on_here_async(peer, msg, run_db)
        elif kind == "room_colors_sync":
            self.on_room_colors_sync(peer, msg)
        elif kind == "room_colors":
            await self.on_room_colors_async(peer, msg, run_db)
        elif kind == "pick":
            await self.on_pick_async(peer, msg, run_db)
        elif kind == "name":
            await self.nicknames.on_frame_async(peer, msg, run_db)
        elif kind == "seen":
            await self.people.on_seen_async(peer, msg, run_db)
        elif kind == "clearalerts":
            await self.people.on_clear_async(peer, msg, run_db)
        elif kind == "note":
            await self.people.on_note_async(peer, msg, run_db)
        elif kind == "react":
            await self.reactions.on_frame_async(peer, msg, run_db)
        elif kind == "whisper":
            await self.whispers.on_frame_async(peer, msg, run_db)
        elif kind == "client":
            await self.presence.on_client_async(peer, msg, run_db)
        elif kind in messagesmod.FRAMES:
            await self.messages.on_frame_async(peer, kind, msg, run_db)
        elif kind == "pics" and self.pictures is not None:
            await self.on_pics_async(peer, msg, run_db)
        else:
            self.mistake(peer, "bad")

    async def _on_here_async(self, peer, msg, run_db):
        self.presence.seq += 1
        where = presencemod.parse_here(msg, self.presence.seq)
        room = presencemod.parse_room(msg, self.presence.seq)
        name_present, raw_name, name_ok = self.presence.parse_guest_name_field(msg)
        if where is None or room is False or not name_ok or (room is not None and (where.at != "wait" or peer.identity is None)):
            return self.mistake(peer, presencemod.REFUSED)
        if peer.identity is None:
            self.presence.where[peer] = presencemod.guest_where(where)
            self.presence.rooms.pop(peer, None)
            if name_present:
                prev_name = self.presence.guest_name_of(peer)
                if not raw_name or not raw_name.strip():
                    self.presence.guest_names.pop(peer, None)
                else:
                    cached = self.presence.guest_names.get(peer)
                    if cached is None or cached[0] != raw_name:
                        resolved = await run_db(self.presence.resolve_guest_name, raw_name)
                        if self.presence.alive(peer):
                            self.presence.guest_names[peer] = (raw_name, resolved)
                if self.presence.alive(peer) and self.presence.guest_name_of(peer) != prev_name:
                    self.presence.sent_bytes = None
                    self.presence.sent_staff_bytes = None
                    if self.presence.watchers:
                        await self.presence.refresh_async(self.clock(), run_db)
            return
        self.presence.where[peer] = where
        if room is None:
            self.presence.rooms.pop(peer, None)
        else:
            self.presence.rooms[peer] = room
        await self.follows.room_opened_async(peer, where, run_db)

    async def on_say_async(self, peer, raw, img, run_db, reply_to=None):
        who = peer.identity
        if who is None:
            return self.mistake(peer, "login")
        try:
            banned, muted = await run_db(lambda: (self.store.is_banned(who.account_id), bool(self.store.muted_until(who.account_id))))
        except StoreError as e:
            return self.trouble(peer, e, "rate")
        if banned:
            return self.mistake(peer, "banned")
        if muted:
            return self.mistake(peer, "muted")
        if who.young:
            return self.mistake(peer, "young")
        if img is not None:
            if not (isinstance(img, str) and IMAGE_NAME.match(img)):
                return self.mistake(peer, "bad")
            if self.images is None or not self.images.may_post(who.account_id):
                return self.mistake(peer, "img")
            raw = "" if raw is None else raw
        line, why = textrules.clean_line(raw)
        if why == "empty" and img is not None:
            line, why = "", None
        if why:
            return self.mistake(peer, why)
        if line.startswith("//"):
            line = line[1:]
        elif line.startswith("/"):
            if img is not None:
                return self.mistake(peer, "bad")
            return await self.commands.run_async(peer, line, run_db)
        mod = self.is_mod(who.account_id)
        role = self.roles.role_of(who.account_id)
        now = self.clock()
        if not self.global_limit.ready(now):
            return self.mistake(peer, "rate", count=False)
        counted = line if img is None else "\0" + img
        why = self.account_limits.check(who.account_id, counted, now)
        if why == "quota":
            return self.mistake(peer, "quota", count=False)
        if why:
            return self.mistake(peer, "rate")
        try:
            full = (await run_db(self.store.size)) >= self.limits.db_max_bytes
        except StoreError as e:
            self.account_limits.refund(who.account_id, counted)
            return self.trouble(peer, e, "rate")
        if full:
            self.account_limits.refund(who.account_id, counted)
            return self.mistake(peer, "rate", count=False)
        reply_id = parse_reply_to_id(reply_to)
        self.global_limit.take(now)
        try:
            entry = await run_db(
                self.store.add_line,
                who.account_id,
                who.name,
                line,
                max(RANK[role], 1 if mod else 0),
                image=img,
                tag=who.tag,
                reply_to=reply_id,
            )
        except ImageGone:
            self.account_limits.refund(who.account_id, counted)
            self.global_limit.give_back()
            return self.mistake(peer, "imgid")
        except StoreError as e:
            self.account_limits.refund(who.account_id, counted)
            self.global_limit.give_back()
            return self.trouble(peer, e, "rate")
        self.ring.append(entry)
        marks, named = self.people.scan(entry.text)
        if marks:
            self.people.remember(entry.id, marks)
        self.send_line(entry, who.username)
        if named:
            await self.people.mentions_async(entry, who, named, run_db)

    async def on_del_async(self, peer, msg, run_db):
        who = peer.identity
        if who is None:
            return self.mistake(peer, "login")
        try:
            banned, muted = await run_db(lambda: (self.store.is_banned(who.account_id), bool(self.store.muted_until(who.account_id))))
        except StoreError as e:
            return self.trouble(peer, e, "bad")
        if banned:
            return self.mistake(peer, "banned")
        if muted:
            return self.mistake(peer, "muted")
        if who.young:
            return self.mistake(peer, "young")
        line_id = msg.get("id")
        if set(msg) != {"t", "id"} or type(line_id) is not int or not 0 < line_id < 2 ** 62:
            return self.mistake(peer, "bad")
        if not self.is_mod(who.account_id):
            return self.mistake(peer, "power")
        try:
            return await self.command_async(peer, ("del", line_id, 0), run_db)
        except StoreError as e:
            return self.trouble(peer, e, "bad")

    async def on_delimg_async(self, peer, msg, run_db):
        who = peer.identity
        if who is None:
            return self.mistake(peer, "login")
        line_id = msg.get("id")
        if set(msg) != {"t", "id"} or type(line_id) is not int or not 0 < line_id < 2 ** 62 or self.images is None or not self.images.files:
            return self.mistake(peer, "bad")
        if not self.delimg_limits.take(self.key_of(who.account_id), self.clock()):
            return self.mistake(peer, "rate", count=False)
        ref = self.ref(who.account_id)
        try:
            def _delete():
                if self.store.account_of_line(line_id) != who.account_id or self.store.image_of_line(line_id) is None:
                    return False
                return bool(self.store.delete_line(line_id, ref))
            ok = await run_db(_delete)
        except StoreError as e:
            return self.trouble(peer, e, "bad")
        if not ok:
            return self.mistake(peer, "bad")
        await self.sync_deletions_async(run_db)

    async def on_pick_async(self, peer, msg, run_db):
        who = peer.identity
        if who is None:
            return self.mistake(peer, "login")
        pick = msg.get("pick")
        if pick not in PICKS or not self.pick_limits.take(who.account_id, self.clock()):
            return self.mistake(peer, PICK_REFUSED)
        try:
            done = await run_db(self.store.set_pick, who.account_id, pick)
        except StoreError as e:
            return self.trouble(peer, e, PICK_REFUSED)
        if not done:
            return self.mistake(peer, PICK_REFUSED)
        if self.end_logins:
            self.end_logins(account=who.account_id)

    async def on_pics_async(self, peer, msg, run_db):
        who = peer.identity
        if who is None:
            return self.mistake(peer, "login")
        on = msg.get("on")
        if not isinstance(on, bool) or not self.pics_limits.take(self.key_of(who.account_id), self.clock()):
            return self.mistake(peer, PICS_REFUSED)
        try:
            def _toggle():
                before = self.store.picture_state(who.account_id)
                state = self.store.set_picture_show(who.account_id, SHOW_ON if on else SHOW_OFF)
                return before, state
            before, state = await run_db(_toggle)
        except StoreError as e:
            return self.trouble(peer, e, PICS_REFUSED)
        if state not in (SHOW_ON, SHOW_OFF):
            return self.mistake(peer, PICS_REFUSED)
        try:
            await self.pictures.sync_async(run_db)
        except StoreError as e:
            return self.trouble(peer, e, PICS_REFUSED)
        if on and state == SHOW_ON and before != SHOW_ON and self.pictures is not None:
            await self.pictures.want_async(who.account_id)
        if state == before:
            nick_row = await run_db(self.nicknames.row, who.account_id) if who.nick else None
            peer.send_text(dumps({"t": "you", "you": self.you_of(who, nick_row=nick_row)}))

    def _peer_in_room(self, peer, room):
        if self.color_rooms.get(peer) == room:
            return True
        where = self.presence.where.get(peer)
        return where is not None and where.code == room

    def _release_room_owner_if_unused(self, room, account, exclude=None):
        if not room or not account or self.room_color_owners.get(room) != account:
            return
        for p in self.peers:
            if p is exclude or getattr(p, "closed", False):
                continue
            if p.identity is not None and p.identity.account_id == account and self._peer_in_room(p, room):
                return
        self.room_color_owners.pop(room, None)

    def on_close(self, peer):
        prev = self.color_rooms.pop(peer, None)
        where = self.presence.where.get(peer)
        if peer.identity is not None:
            for room in {prev, where.code if where is not None else None} - {None, ""}:
                self._release_room_owner_if_unused(room, peer.identity.account_id, exclude=peer)

    def on_room_colors_sync(self, peer, msg):
        room = msg.get("room")
        if not isinstance(room, str) or (room != "" and not presencemod.ROOM_CODE.match(room)):
            return self.mistake(peer, "bad")
        prev = self.color_rooms.get(peer)
        if room:
            self.color_rooms[peer] = room
        else:
            self.color_rooms.pop(peer, None)
        if prev and prev != room and peer.identity is not None:
            self._release_room_owner_if_unused(prev, peer.identity.account_id)
        if room:
            saved = self.room_colors.get(room)
            if saved is not None:
                self.room_colors.move_to_end(room)
            peer.send_text(dumps({"t": "room_colors", "room": room, "colors": list(saved) if saved else ["", "", "", ""]}))

    def _apply_room_colors(self, peer, who, msg):
        room, raw = msg.get("room"), msg.get("colors")
        if not isinstance(room, str) or not presencemod.ROOM_CODE.match(room) or not isinstance(raw, list) or len(raw) != 4:
            return self.mistake(peer, "bad")
        if not all(isinstance(c, str) and (c == "" or ROOM_COLOR.match(c)) for c in raw):
            return self.mistake(peer, "bad")
        colors = [c.lower() for c in raw]
        owner = self.room_color_owners.get(room)
        if owner is not None and owner != who.account_id:
            if any(not getattr(p, "closed", False) and p.identity is not None and p.identity.account_id == owner and self._peer_in_room(p, room) for p in self.peers):
                return self.mistake(peer, "power")
        self.room_color_owners[room] = who.account_id
        self.room_color_owners.move_to_end(room)
        while len(self.room_color_owners) > ROOM_COLORS_MAX:
            self.room_colors.pop(self.room_color_owners.popitem(last=False)[0], None)
        prev = self.color_rooms.get(peer)
        self.color_rooms[peer] = room
        if prev and prev != room:
            self._release_room_owner_if_unused(prev, who.account_id)
        if any(colors):
            self.room_colors[room] = colors
            self.room_colors.move_to_end(room)
            while len(self.room_colors) > ROOM_COLORS_MAX:
                self.room_color_owners.pop(self.room_colors.popitem(last=False)[0], None)
        else:
            self.room_colors.pop(room, None)
        payload = dumps({"t": "room_colors", "room": room, "colors": colors})
        for p in list(self.peers):
            if not getattr(p, "closed", False) and self._peer_in_room(p, room):
                p.send_text(payload)

    def on_room_colors(self, peer, msg):
        who = peer.identity
        if who is None:
            return self.mistake(peer, "login")
        try:
            if self.store.is_banned(who.account_id):
                return self.mistake(peer, "banned")
        except StoreError as e:
            return self.trouble(peer, e, "rate")
        self._apply_room_colors(peer, who, msg)

    async def on_room_colors_async(self, peer, msg, run_db):
        who = peer.identity
        if who is None:
            return self.mistake(peer, "login")
        try:
            if await run_db(self.store.is_banned, who.account_id):
                return self.mistake(peer, "banned")
        except StoreError as e:
            return self.trouble(peer, e, "rate")
        if getattr(peer, "closed", False) or peer not in self.peers:
            return
        self._apply_room_colors(peer, who, msg)

    @staticmethod
    def refuse_constant(name):
        raise ValueError(name)

    def mistake(self, peer, code, count=True):
        """Tell the peer what was wrong and count it; the twentieth within a minute closes the socket. (`count=False` is for a refusal that is not the client's doing: it is not a mistake, but
        it is not free either: it costs the socket a frame more of its budget of frames, so a client that keeps asking runs out of it twice as fast.)"""
        peer.send_text(dumps({"t": "err", "code": code}))
        if count:
            peer.strike()
        else:
            peer.charge()

    def trouble(self, peer, error, code):
        """The database could not be used for this message (another process holds its write lock longer than the hub waits, the disk is full or refuses): the peer is told `code`, which is
        not its doing and no mistake, and the socket stays."""
        if self.on_store_error:
            self.on_store_error(error)
        self.mistake(peer, code, count=False)

    def ref(self, account):
        """The pseudonymous reference of an account (hub/pseudo.py): what is written about a person where the Discord id must not be."""
        ref = self.ref_cache.get(account)
        if ref is None:
            if self.secret is None:
                self.secret = self.store.secret()
            if len(self.ref_cache) >= 20000:
                self.ref_cache.clear()
            ref = self.ref_cache[account] = pseudo.reference(self.secret, account)
        return ref

    def handle(self, ref):
        """A short handle of the person with this reference for the pages of this run of the hub (a keyed hash, new with every start, as `key_of` is): a page names a person to the hub by it (a private message, an unfollow),
        and the hub knows only the handles that it sent to that account. It says nothing of the reference to a page."""
        return hmac.new(self.salt, b"handle\0" + ref.encode("ascii"), hashlib.sha256).hexdigest()[:12]

    def refs_online(self):
        """{reference: account} of the people who have a socket open now (a banned account is as much here as any: the callers that must not name it look at the bans)."""
        return {self.ref(a): a for a in self.accounts()}

    def account_of_ref(self, ref):
        """The account with this reference when it has a socket open or wrote a line that is in the chat's memory, else None (the hub never learns an account from a reference: the other way round only)."""
        found = self.refs_online().get(ref)
        if found is not None:
            return found
        for line in self.ring:
            if line.account and self.ref(line.account) == ref:
                return line.account
        return None

    def on_say(self, peer, raw, img=None, reply_to=None):
        who = peer.identity
        if who is None:
            return self.mistake(peer, "login")
        try:
            if self.store.is_banned(who.account_id):
                return self.mistake(peer, "banned")
            if self.store.muted_until(who.account_id):
                return self.mistake(peer, "muted")
        except StoreError as e:
            return self.trouble(peer, e, "rate")
        if who.young:
            return self.mistake(peer, "young")
        if img is not None:
            if not (isinstance(img, str) and IMAGE_NAME.match(img)):
                return self.mistake(peer, "bad")
            if self.images is None or not self.images.may_post(who.account_id):
                return self.mistake(peer, "img")                    # (not allowed now, or no images here: the role, the flag and Discord's answer are the hub's, never the page's)
            raw = "" if raw is None else raw                        # (the caption of an image is optional)
        line, why = textrules.clean_line(raw)
        if why == "empty" and img is not None:
            line, why = "", None
        if why:
            return self.mistake(peer, why)
        if line.startswith("//"):
            line = line[1:]                                        # (`//` is one slash of a line: it goes the way every line goes, with every limit)
        elif line.startswith("/"):
            if img is not None:
                return self.mistake(peer, "bad")                   # (an image has a caption, never a command)
            return self.commands.run(peer, line)                   # (a command is never a line: not kept, not shown, not counted; the commands' own table says who has which)
        mod = self.is_mod(who.account_id)
        role = self.roles.role_of(who.account_id)
        reply_id = parse_reply_to_id(reply_to)
        now = self.clock()
        try:
            full = self.store.size() >= self.limits.db_max_bytes
        except StoreError as e:
            return self.trouble(peer, e, "rate")
        if not self.global_limit.ready(now) or full:
            return self.mistake(peer, "rate", count=False)         # (the hub is busy or full: a client that tries again is not misbehaving)
        counted = line if img is None else "\0" + img                     # (two images with no words are no duplicates of each other)
        why = self.account_limits.check(who.account_id, counted, now)         # (this check is the last: it is the one that counts the line as said)
        if why == "quota":
            return self.mistake(peer, "quota", count=False)        # (the hour's or the day's lines are said: not a mistake, and the page tells it calmly)
        if why:
            return self.mistake(peer, "rate")
        self.global_limit.take(now)
        try:
            entry = self.store.add_line(who.account_id, who.name, line, max(RANK[role], 1 if mod else 0), tag=who.tag, reply_to=reply_id, **({} if img is None else {"image": img}))       # (the role that the author has now: what the line will say of it)
        except ImageGone:
            self.account_limits.refund(who.account_id, counted)
            self.global_limit.give_back()
            return self.mistake(peer, "imgid")                     # (not its upload, used, expired or gone: one answer for all of them)
        except StoreError as e:
            self.account_limits.refund(who.account_id, counted)       # (the line was not kept: it did not cost a token, and the same text may be tried again)
            self.global_limit.give_back()
            return self.trouble(peer, e, "rate")
        self.ring.append(entry)
        marks, named = self.people.scan(entry.text)                # (the names that the line marks, found before it goes out: every screen draws the same ones)
        if marks:
            self.people.remember(entry.id, marks)
        self.send_line(entry, who.username)
        self.people.mentions(entry, who, named)

    def send_line(self, entry, username):
        """A new line to everybody; a moderator gets it with its author's username (`u`) where that is not the name shown, and nobody else ever gets a username."""
        frame = dict({"t": "line"}, **self.line_of(entry))
        everybody = dumps(frame)
        moderators = dumps(dict(frame, u=username)) if username and username != entry.name else everybody
        for peer in list(self.peers):
            who = peer.identity
            if self.commands.hides(entry, who):
                continue                                           # (the line of a person that this account ignores: nothing is sent, and the author is told nothing)
            peer.send_text(moderators if who is not None and self.is_mod(who.account_id) else everybody)

    def on_del(self, peer, msg):
        """`{"t":"del","id":n}`: a moderator or administrator deletes a chat line by id through the same fresh-role, hierarchy, audit-log, and broadcast path as `/del n`."""
        who = peer.identity
        if who is None:
            return self.mistake(peer, "login")
        try:
            if self.store.is_banned(who.account_id):
                return self.mistake(peer, "banned")
            if self.store.muted_until(who.account_id):
                return self.mistake(peer, "muted")
        except StoreError as e:
            return self.trouble(peer, e, "bad")
        if who.young:
            return self.mistake(peer, "young")
        line_id = msg.get("id")
        if set(msg) != {"t", "id"} or type(line_id) is not int or not 0 < line_id < 2 ** 62:
            return self.mistake(peer, "bad")
        if not self.is_mod(who.account_id):
            return self.mistake(peer, "power")
        try:
            return self.command(peer, ("del", line_id, 0))
        except StoreError as e:
            return self.trouble(peer, e, "bad")

    def on_delimg(self, peer, msg):
        """`{"t":"delimg","id":n}`: the account deletes its own image line (a poster has no moderator's `/del`): only a line of its own that carries an image and is not deleted; the file goes with the line (the
        same path as `/del`: the `del` frame, then the sweep). Anything else is `bad`; no row of the moderators' log (it is the account's own line)."""
        who = peer.identity
        if who is None:
            return self.mistake(peer, "login")
        line_id = msg.get("id")
        if set(msg) != {"t", "id"} or type(line_id) is not int or not 0 < line_id < 2 ** 62 or self.images is None or not self.images.files:
            return self.mistake(peer, "bad")
        if not self.delimg_limits.take(self.key_of(who.account_id), self.clock()):
            return self.mistake(peer, "rate", count=False)
        try:
            if self.store.account_of_line(line_id) != who.account_id or self.store.image_of_line(line_id) is None:
                return self.mistake(peer, "bad")
            if not self.store.delete_line(line_id, self.ref(who.account_id)):
                return self.mistake(peer, "bad")
        except StoreError as e:
            return self.trouble(peer, e, "bad")
        self.sync_deletions()

    def on_pick(self, peer, msg):
        """Which of its two names the account is shown by. Refused (a mistake of the socket) with `login` for a guest and with `pick` for anything but one of the two words, past the account's
        limit, and for an account that has no display name. Done: stored, and every socket of the account is closed with the call that a logout uses, so that the pages connect again and read the new name in the
        welcome (a socket's name is fixed at its handshake, as its identity is); lines that were written keep the name they were written with."""
        who = peer.identity
        if who is None:
            return self.mistake(peer, "login")
        pick = msg.get("pick")
        if pick not in PICKS or not self.pick_limits.take(who.account_id, self.clock()):
            return self.mistake(peer, PICK_REFUSED)
        try:
            done = self.store.set_pick(who.account_id, pick)
        except StoreError as e:
            return self.trouble(peer, e, PICK_REFUSED)
        if not done:
            return self.mistake(peer, PICK_REFUSED)
        if self.end_logins:
            self.end_logins(account=who.account_id)

    def on_pics(self, peer, msg):
        """The switch of the account's Discord picture. Refused (a mistake of the socket) with `login` for a guest and with `pics` for anything but a true or a false, past the account's limit, and for an account
        whose picture the operator blocked (a block is not the person's to lift). Done: the copy is deleted first (off) or the switch is remembered (on: nothing is shown until the next login), then every socket of the account gets
        the whole `you` again; when the switch was already in the asked state nothing changed, and the asking socket alone gets the whole `you`. A look that fails ends the call with `err pics` and no `you`. Nothing else of the message is read."""
        who = peer.identity
        if who is None:
            return self.mistake(peer, "login")
        on = msg.get("on")
        if not isinstance(on, bool) or not self.pics_limits.take(self.key_of(who.account_id), self.clock()):
            return self.mistake(peer, PICS_REFUSED)
        try:
            before = self.store.picture_state(who.account_id)
            state = self.store.set_picture_show(who.account_id, SHOW_ON if on else SHOW_OFF)
        except StoreError as e:
            return self.trouble(peer, e, PICS_REFUSED)
        if state not in (SHOW_ON, SHOW_OFF):
            return self.mistake(peer, PICS_REFUSED)
        try:
            self.pictures.sync()
        except StoreError as e:
            return self.trouble(peer, e, PICS_REFUSED)
        if on and state == SHOW_ON and before != SHOW_ON and self.pictures is not None:
            self.pictures.want(who.account_id)                                  # (switched on: where the roles' check will not say what the picture is, it is asked for now)
        if state == before:                                                     # (nothing changed: no frame goes to the account, so the asking socket is answered all the same, and a page's box never waits for nothing)
            peer.send_text(dumps({"t": "you", "you": self.you_of(who)}))

    @staticmethod
    def parse(line):
        """(command, who or line id, minutes) of a moderator's command, or None when it is not one that is written right: single spaces, a person (a username, `#` and the number of one of their lines,
        or `row:` and the number of their row in the list; aim reads it), and for /mute minutes 1 to 10080. `/ban who purge` is a ban that also deletes the person's lines of the last hour (minutes is PURGE_MINUTES)."""
        words = line.split(" ")
        name = words[0].lower()[1:]
        if name == "mute" and len(words) == 3 and NUMBER.match(words[2]) and 1 <= int(words[2]) <= MAX_CHAT_MUTE_MINUTES:
            return name, words[1], int(words[2])
        if name == "ban" and len(words) == 3 and re.fullmatch(r"guest:g[1-9][0-9]{0,15}", words[1]):
            if words[2] == "permanent":
                return name, words[1], -1
            if NUMBER.match(words[2]) and 1 <= int(words[2]) <= 525600:
                return name, words[1], int(words[2])
            return None
        if name == "ban" and len(words) == 3 and words[2] == "purge":
            return name, words[1], PURGE_MINUTES                    # (a ban that also takes the person's lines of the last hour off every screen: the same power as /ban)
        if name in ("unmute", "kick", "ban", "unban", "nopic", "pic", "noimages", "images", "rename") and len(words) == 2:
            return name, words[1], 0
        if name == "del" and len(words) == 2 and NUMBER.match(words[1]):
            return name, int(words[1]), 0
        if name in ("bans", "mutes", "unpin") and len(words) == 1:
            return name, None, 0
        if name == "pin" and len(words) >= 2:
            rest = line.split(" ", 1)[1].strip()
            if 1 <= len(rest) <= 280:
                return name, rest, 0
        return None

    @staticmethod
    def guest_command(job):
        name, arg, minutes = job
        return (name in ("kick", "mute", "unmute", "ban")
                and re.fullmatch(r"guest:g[1-9][0-9]{0,15}", arg) is not None)

    def guest_banned(self, key):
        return key in self.guest_bans and self.guest_bans[key][0] > self.clock()

    def restriction(self, who, address, banned=False):
        """Check immediately before admission. A revoked login can also return as a guest."""
        now = self.clock()
        guest = who is None
        key = ("address", address) if guest else ("account", who.account_id)
        if banned or (guest and self.guest_banned(address)):
            end = self.guest_bans[address][0] if guest and not banned else math.inf
            why = "banned"
        else:
            end = self.kicks.get(key, -math.inf)
            if end <= now:
                self.kicks.pop(key, None)
                return None
            why = "kicked"
        notice = {"t": "bye", "why": why, "seconds": 0 if math.isinf(end) else math.ceil(end - now)}
        if why == "kicked":
            notice["guest"] = guest
        return notice

    def guest_rows(self, bans):
        now, wall = self.clock(), int(self.store.clock())
        if bans:
            for address, name in self.ip_bans.items():
                yield {"name": name, "address": address, "ref": "ip:" + self.ref("ip:" + address), "until": 0}
            for address, (end, shown) in list(self.guest_bans.items()):
                if end <= now:
                    del self.guest_bans[address]
                    continue
                yield {"name": shown, "address": address, "ref": "guest:" + self.ref("ip:" + address),
                       "until": 0 if math.isinf(end) else wall + math.ceil(end - now)}
        else:
            for peer in self.peers:
                end = getattr(peer, "guest_mute_until", 0)
                if peer.identity is None and not peer.closed and end > now:
                    yield {"name": self.presence.guest_name_of(peer), "ref": "guest:" + self.presence.guest_handle_of(peer),
                           "until": wall + math.ceil(end - now)}

    def restore_guest_bans(self, rows):
        now, wall = self.clock(), self.store.clock()
        for address, until, shown in rows:
            if not until or until > wall:
                self.guest_bans[address] = (now + (until - wall) if until else math.inf, shown)

    def moderate_guest(self, peer, job):
        """Called only after fresh staff authorization. Resolve and act without yielding."""
        name, arg, minutes = job
        guest = self.presence.guest_by_handle(arg[6:])
        if guest is None:
            self.mistake(peer, "who")
            return None
        now = self.clock()
        shown = self.presence.guest_name_of(guest)
        notice = ban = None
        if name in ("mute", "unmute"):
            if name == "unmute" and getattr(guest, "guest_mute_until", 0) <= now:
                self.mistake(peer, "bad")
                return None
            guest.guest_mute_until = now + minutes * 60
            guest.send_text(dumps({"t": "guest_mute", "seconds": minutes * 60}))
        else:
            if name == "ban":
                key = getattr(guest, "key", None)
                if not key or key == "unknown":
                    self.mistake(peer, "bad")
                    return None
                self.guest_bans = {k: row for k, row in self.guest_bans.items() if row[0] > now}
                minutes = minutes or 60
                self.guest_bans[key] = (now + minutes * 60 if minutes > 0 else math.inf, shown)
                ban = (key, math.ceil(self.store.clock() + minutes * 60) if minutes > 0 else 0, shown)
            why = "banned" if name == "ban" else "kicked"
            targets = [guest]
            if name == "ban":
                targets = [p for p in self.peers if p.identity is None and not p.closed and getattr(p, "key", None) == key]
            self.remove(targets, why)
            notice = "%s was %s." % (shown, why)
        detail = "permanent" if minutes < 0 else str(minutes) if minutes else ""
        target = self.ref("ip:" + key) if ban else self.ref(arg)
        note = (self.ref(peer.identity.account_id), name, target, detail)
        return note, notice, ban

    def record_guest_action(self, note, ban):
        if ban:
            address, until, shown = ban
            self.store.set_guest_ban(address, until, note, shown)
        else:
            self.store.log_action(note)

    def command(self, peer, job):
        """A moderator's command, read already (`parse`; hub/commands.py has the table that says who may type which). Done at once when the roles of the accounts that it involves were all answered by Discord
        within the last minute; otherwise it waits (a task of its own, one at a time for a socket; a second command meanwhile is `rate`) for an urgent lookup of them, and is refused `role` if that does not give them."""
        if peer in self.busy:
            return self.mistake(peer, "rate", count=False)
        accounts, _, refusal = self.aim(peer.identity, job)
        if refusal:
            return self.mistake(peer, refusal)
        if self.roles.fresh(accounts):
            return self.carry_out(peer, job)
        if not self.wait_limits.take(self.key_of(peer.identity.account_id), self.clock()):
            return self.mistake(peer, "rate")                       # (a moderator who asks for too many lookups at once: refused here, before the hub's share is touched, and counted as a mistake; the buckets are keyed by the run's key of the account, not the id)
        task = asyncio.ensure_future(self.wait_and_carry_out(peer, job, accounts))
        self.busy[peer] = task
        task.add_done_callback(lambda done, peer=peer: self.finished(peer, done))

    def finished(self, peer, task):
        """The task of a command that waited is over: the socket may send another; a bug in it is reported by its class (and the task's error is read, so that nothing prints its text)."""
        self.busy.pop(peer, None)
        if not task.cancelled() and task.exception() is not None and self.on_command_error:
            self.on_command_error(task.exception())

    async def wait_and_carry_out(self, peer, job, accounts):
        try:
            await self.roles.confirm(accounts)                      # (what it says is read again, in carry_out, from the answers themselves: they are fresh, or the command is refused `role`)
            if getattr(peer, "closed", None):
                return                                              # (the socket went while it waited: nothing is written to it, nothing is done)
            who = peer.identity.account_id
            if self.run_db is not None:
                banned, muted = await self.run_db(lambda: (self.store.is_banned(who), bool(self.store.muted_until(who))))
                if banned:
                    return self.mistake(peer, "banned")
                if muted:
                    return self.mistake(peer, "muted")
                await self.carry_out_async(peer, job, self.run_db)
                return
            if self.store.is_banned(who):
                return self.mistake(peer, "banned")
            if self.store.muted_until(who):
                return self.mistake(peer, "muted")
            self.carry_out(peer, job)
        except StoreError as e:
            self.trouble(peer, e, "bad")

    async def aim_async(self, me, job, run_db):
        name, arg, _ = job
        if self.guest_command(job) or name in ("bans", "mutes", "pin", "unpin"):
            return [me.account_id], None, None
        if name == "del":
            target = await run_db(self.store.account_of_line, arg)
            if target is None:
                return None, None, "bad"
            if target == "":
                return None, None, "power"
        else:
            target, refusal = await self.person_of_async(arg, name, run_db)
            if refusal:
                return None, None, refusal
            if target is None or (name == "kick" and not self.sockets_of(target)):
                return None, None, "who"
        return ([me.account_id] if target == me.account_id and name == "del" else [me.account_id, target]), target, None

    async def person_of_async(self, word, name, run_db):
        if LINE_WORD.match(word):
            target = await run_db(self.store.account_of_line, int(word[1:]))
            if target is None:
                return None, "bad"
            if target == "":
                return None, "power"
            return target, None
        if ROW_WORD.match(word):
            number = int(word[4:])
            found = [a for a, i in self.presence.ids.items() if i == number and self.sockets_of(a)]
            return (found[0] if len(found) == 1 else None), None
        if not textrules.valid_name(word):
            return None, None
        here = {p.identity.account_id for p in self.peers if p.identity is not None and p.identity.username == word}
        if len(here) > 1:
            return None, None
        if here:
            return next(iter(here)), None
        def _lookup():
            return self.store.account_of_username(word) or (self.ban_named(word) if name == "unban" else self.mute_named(word) if name == "unmute" else None)
        return await run_db(_lookup), None

    async def usernames_async(self, accounts, run_db):
        here = {p.identity.account_id: p.identity.username for p in self.peers if p.identity is not None and not getattr(p, "closed", False)}
        found, missing = {}, []
        for account in set(accounts):
            name = here.get(account)
            if name:
                found[account] = name
            elif account:
                missing.append(account)
        if missing:
            def _load():
                out = {}
                for acc in missing:
                    try:
                        profile = self.store.profile(acc)
                    except StoreError:
                        profile = None
                    if profile and profile.username:
                        out[acc] = profile.username
                return out
            found.update(await run_db(_load))
        return found

    async def command_async(self, peer, job, run_db):
        if peer in self.busy:
            return self.mistake(peer, "rate", count=False)
        accounts, _, refusal = await self.aim_async(peer.identity, job, run_db)
        if refusal:
            return self.mistake(peer, refusal)
        if self.roles.fresh(accounts):
            return await self.carry_out_async(peer, job, run_db)
        if not self.wait_limits.take(self.key_of(peer.identity.account_id), self.clock()):
            return self.mistake(peer, "rate")
        task = asyncio.ensure_future(self.wait_and_carry_out(peer, job, accounts))
        self.busy[peer] = task
        task.add_done_callback(lambda done, peer=peer: self.finished(peer, done))

    async def carry_out_async(self, peer, job, run_db):
        me = peer.identity
        name, arg, minutes = job
        accounts, target, refusal = await self.aim_async(me, job, run_db)
        if refusal:
            return self.mistake(peer, refusal)
        if not self.roles.fresh(accounts):
            return self.mistake(peer, "role", count=False)
        actor = self.roles.role_of(me.account_id)
        if actor == "none":
            return self.mistake(peer, "role", count=False)
        if not allowed(name, actor, self.roles.role_of(target) if target is not None else None, target == me.account_id):
            return self.mistake(peer, "power")
        by, whom = self.ref(me.account_id), self.ref(target) if target is not None else ""
        if self.guest_command(job):
            result = self.moderate_guest(peer, job)
            if result is None:
                return
            note, notice, ban = result
            await run_db(self.record_guest_action, note, ban)
            if notice:
                await self.announce_async(notice, me, run_db)
            return peer.send_text(dumps({"t": "ok", "c": name}))
        if target is not None and name in ("mute", "ban") and (LINE_WORD.match(arg) or ROW_WORD.match(arg)):
            label = (await self.usernames_async([target], run_db)).get(target) or self.ref(target)
        else:
            label = arg
        if name == "mute":
            await run_db(self.store.mute, target, minutes, by, label, (by, "mute", whom, str(minutes)))
            self.notify_mute(target, minutes)
            await self.presence.refresh_restricted_async(run_db)
        elif name == "unmute":
            ok = await run_db(lambda: bool(self.store.muted_until(target)) and (self.store.mute(target, 0, by, "", (by, "unmute", whom, "")) == 0))
            if not ok:
                return self.mistake(peer, "bad")
            self.notify_mute(target, 0)
            await self.presence.refresh_restricted_async(run_db)
        elif name == "del":
            def _del():
                kind = "del_img" if self.store.image_of_line(arg) is not None else "del"
                return bool(self.store.delete_line(arg, by, note=None if target == me.account_id else (by, kind, whom, str(arg))))
            if not await run_db(_del):
                return self.mistake(peer, "bad")
            await self.sync_deletions_async(run_db)
        elif name == "bans":
            bans = await run_db(self.store.bans)
            rows = [{"u": who, "at": at} for _, who, at, _ in reversed(bans)][:BANS_SHOWN]
            return peer.send_text(dumps({"t": "bans", "rows": rows}))
        elif name == "mutes":
            mrows = (await run_db(self.store.mutes))[:MUTES_SHOWN]
            missing = [a for a, stored, _, _ in mrows if not stored]
            unames = (await self.usernames_async(missing, run_db)) if missing else {}
            rows = []
            for account, stored, until, _ in mrows:
                row = {"u": stored or unames.get(account, ""), "until": until}
                if self.sockets_of(account) and account in self.presence.ids:
                    row["i"] = self.presence.ids[account]
                rows.append(row)
            return peer.send_text(dumps({"t": "mutes", "rows": rows}))
        elif name == "pin":
            self.pinned = await run_db(self.store.pinned_set, arg, me.name, by, (by, "pin", "", ""))
            self.broadcast({"t": "pin", "text": self.pinned["text"], "by": self.pinned["by"]})
        elif name == "unpin":
            if not await run_db(self.store.pinned_clear, (by, "unpin", "", "")):
                return self.mistake(peer, "bad")
            self.pinned = None
            self.broadcast({"t": "pin", "text": None})
        elif name == "unban":
            if not await run_db(self.store.unban, target, (by, "unban", whom, "")):
                return self.mistake(peer, "bad")
            await self.presence.refresh_restricted_async(run_db)
        elif name in ("nopic", "pic"):
            def _pic():
                setter = lambda show, note: self.store.set_picture_show(target, show, operator=True, note=(by,) + note[1:])
                return adminmod.change_picture(self.store, name, whom, self.store.picture_state(target), setter, io.StringIO(), io.StringIO())
            if await run_db(_pic):
                return self.mistake(peer, "bad")
            if self.pictures is not None:
                await self.pictures.sync_async(run_db)
        elif name == "rename":
            gone = await run_db(self.store.nick_drop, target, (by, "rename", whom, ""))
            if not gone:
                return self.mistake(peer, "bad")
            await self.nicknames.changed_async(target, run_db)
        elif name in ("noimages", "images"):
            if not await run_db(self.store.set_noimages, target, name == "noimages", by, (by, name, whom, "")):
                return self.mistake(peer, "bad")
            if self.images is not None and self.images.on:
                try:
                    self.images_changed(await self.images.sync_async(run_db))
                except StoreError as e:
                    if self.on_store_error:
                        self.on_store_error(e)
        elif name == "kick":
            sockets = self.sockets_of(target)
            if not sockets:
                return self.mistake(peer, "who")
            shown = sockets[0].identity.name
            await run_db(self.store.end_sessions, target, (by, "kick", whom, ""))
            if self.end_ai:
                self.end_ai(target)
            self.presence.forget(target)
            self.remove(self.sockets_of(target), "kicked")
            if self.pictures is not None:
                await self.pictures.sync_async(run_db)
            await self.announce_async("%s was kicked." % shown, me, run_db)
        else:
            here = self.sockets_of(target)
            online_name = here[0].identity.name if here else None
            def _ban():
                if self.store.is_banned(target):
                    return None
                shown = online_name or self.profile_shown_name(target) or label or "Someone"
                self.store.ban(target, by, label, note=(by, "ban", whom, ""))
                return shown
            shown = await run_db(_ban)
            if shown is None:
                return self.mistake(peer, "bad")
            await self.presence.refresh_restricted_async(run_db)
            if minutes:
                try:
                    await run_db(self.store.delete_lines_since, target, int(self.store.clock()) - minutes * 60, by, (by, "del", whom, "purge"))
                    await self.sync_deletions_async(run_db)
                except StoreError as e:
                    if self.on_store_error:
                        self.on_store_error(e)
            if self.end_ai:
                self.end_ai(target)
            self.presence.forget(target)
            self.remove(self.sockets_of(target), "banned")
            if self.pictures is not None:
                await self.pictures.sync_async(run_db)
            await self.announce_async("%s was banned." % shown, me, run_db)
        peer.send_text(dumps({"t": "ok", "c": name}))

    async def announce_async(self, text, by, run_db):
        if not self.named_limits.take(self.key_of(by.account_id), self.clock()):
            return
        try:
            entry = await run_db(self.store.add_line, "", SYSTEM, text, False)
        except StoreError as e:
            if self.on_store_error:
                self.on_store_error(e)
            return
        self.ring.append(entry)
        self.broadcast(dict({"t": "line"}, **self.line_of(entry)))

    def aim(self, me, job):
        """(the accounts whose roles the command needs, the account it is done to or None, the code that refuses it or None): who is meant is found again every time, so that what is done is what was
        looked up. `who` for a username that is nobody's here (or two people's), and for a /kick of a person who is not here; `bad` for a line that is not there; /del of one's own line needs nobody's role
        but the one who acts."""
        name, arg, _ = job
        if self.guest_command(job) or name in ("bans", "mutes", "pin", "unpin"):
            return [me.account_id], None, None
        if name == "del":
            target = self.store.account_of_line(arg)
            if target is None:
                return None, None, "bad"
            if target == "":
                return None, None, "power"                          # (a line of the hub's own is nobody's to delete from the chat)
        else:
            target, refusal = self.person_of(arg, name)
            if refusal:
                return None, None, refusal
            if target is None or (name == "kick" and not self.sockets_of(target)):
                return None, None, "who"
        return ([me.account_id] if target == me.account_id and name == "del" else [me.account_id, target]), target, None

    def person_of(self, word, name):
        """(the account that a moderator's word means, the code that refuses it or None). A username as always; `#n`: the author of line n (`bad` when there is no such line any more, `power` for a line of the
        hub's own); `row:n`: the account whose row in the list of the front page is n, when it has a socket open now (else None, which is `who`). The same table of the powers is asked of all three."""
        if LINE_WORD.match(word):
            target = self.store.account_of_line(int(word[1:]))
            if target is None:
                return None, "bad"
            if target == "":
                return None, "power"
            return target, None
        if ROW_WORD.match(word):
            number = int(word[4:])
            found = [a for a, i in self.presence.ids.items() if i == number and self.sockets_of(a)]
            return (found[0] if len(found) == 1 else None), None
        return self.account_named(word) or (self.ban_named(word) if name == "unban" else self.mute_named(word) if name == "unmute" else None), None

    def label_of(self, target, word):
        """The name that a mute or a ban is kept under (what /bans, /mutes, /unban and /unmute show): the word that was typed when it is a username, else the person's username, else (nobody here, no profile) their
        pseudonymous reference (hub/pseudo.py), which those commands take as a name: never the `#n` or `row:n` text, never an id."""
        if not (LINE_WORD.match(word) or ROW_WORD.match(word)):
            return word
        return self.usernames([target]).get(target) or self.ref(target)

    def carry_out(self, peer, job):
        """Do the command, now: the accounts' roles are fresh (else `role`), the table of the powers says yes (else `power`), and what is asked is true of the person (else `bad`: not muted, not banned, already
        banned). Nothing here waits, so what was checked is what is done."""
        me = peer.identity
        name, arg, minutes = job
        accounts, target, refusal = self.aim(me, job)
        if refusal:
            return self.mistake(peer, refusal)
        if not self.roles.fresh(accounts):
            return self.mistake(peer, "role", count=False)
        actor = self.roles.role_of(me.account_id)
        if actor == "none":
            return self.mistake(peer, "role", count=False)         # (no longer a moderator: the answer is fresh, and it says none)
        if not allowed(name, actor, self.roles.role_of(target) if target is not None else None, target == me.account_id):
            return self.mistake(peer, "power")
        by, whom = self.ref(me.account_id), self.ref(target) if target is not None else ""
        label = self.label_of(target, arg) if target is not None and name in ("mute", "ban") else arg
        if self.guest_command(job):
            result = self.moderate_guest(peer, job)
            if result is None:
                return
            note, notice, ban = result
            self.record_guest_action(note, ban)
            if notice:
                self.announce(notice, me)
            return peer.send_text(dumps({"t": "ok", "c": name}))
        if name == "mute":
            self.store.mute(target, minutes, by, label, note=(by, "mute", whom, str(minutes)))
            self.notify_mute(target, minutes)
        elif name == "unmute":
            if not self.store.muted_until(target):
                return self.mistake(peer, "bad")
            self.store.mute(target, 0, by, "", note=(by, "unmute", whom, ""))
            self.notify_mute(target, 0)
        elif name == "del":
            kind = "del_img" if self.store.image_of_line(arg) is not None else "del"          # (the log says that it was an image: the file goes with the line)
            if not self.store.delete_line(arg, by, note=None if target == me.account_id else (by, kind, whom, str(arg))):
                return self.mistake(peer, "bad")
            self.sync_deletions()
        elif name == "bans":
            rows = [{"u": who, "at": at} for _, who, at, _ in reversed(self.store.bans())][:BANS_SHOWN]
            return peer.send_text(dumps({"t": "bans", "rows": rows}))
        elif name == "mutes":
            rows = []
            for account, stored, until, _ in self.store.mutes()[:MUTES_SHOWN]:
                row = {"u": stored or self.usernames([account]).get(account, ""), "until": until}
                if self.sockets_of(account) and account in self.presence.ids:
                    row["i"] = self.presence.ids[account]          # (the row number is public already: the page can say where the person is)
                rows.append(row)
            return peer.send_text(dumps({"t": "mutes", "rows": rows}))
        elif name == "pin":
            self.pinned = self.store.pinned_set(arg, me.name, by, note=(by, "pin", "", ""))
            self.broadcast({"t": "pin", "text": self.pinned["text"], "by": self.pinned["by"]})
        elif name == "unpin":
            if not self.store.pinned_clear(note=(by, "unpin", "", "")):
                return self.mistake(peer, "bad")
            self.pinned = None
            self.broadcast({"t": "pin", "text": None})
        elif name == "unban":
            if not self.store.unban(target, note=(by, "unban", whom, "")):
                return self.mistake(peer, "bad")
        elif name in ("nopic", "pic"):
            setter = lambda show, note: self.store.set_picture_show(target, show, operator=True, note=(by,) + note[1:])
            if adminmod.change_picture(self.store, name, whom, self.store.picture_state(target), setter, io.StringIO(), io.StringIO()):          # (the admin page's own change: its picture block and its lift)
                return self.mistake(peer, "bad")
            self.sync_pictures()
        elif name == "rename":
            if not self.nicknames.reset(target, note=(by, "rename", whom, "")):
                return self.mistake(peer, "bad")                     # (nothing to reset: the person has no nickname and no tag)
        elif name in ("noimages", "images"):
            if not self.store.set_noimages(target, name == "noimages", by, note=(by, name, whom, "")):
                return self.mistake(peer, "bad")                     # (already taken away, or not taken away: nothing to do)
            self.sync_images()
        elif name == "kick":
            sockets = self.sockets_of(target)
            shown = sockets[0].identity.name
            self.store.end_sessions(target, note=(by, "kick", whom, ""))
            if self.end_ai:
                self.end_ai(target)
            self.remove(sockets, "kicked")
            self.sync_pictures()
            self.announce("%s was kicked." % shown, me)
        else:
            if self.store.is_banned(target):
                return self.mistake(peer, "bad")
            shown = self.shown_name(target) or label or "Someone"
            self.store.ban(target, by, label, note=(by, "ban", whom, ""))
            if minutes:
                try:
                    self.store.delete_lines_since(target, int(self.store.clock()) - minutes * 60, by, note=(by, "del", whom, "purge"))
                    self.sync_deletions()                          # (the same path as /del: a bounded number of `del` frames, see drop_lines)
                except StoreError as e:
                    if self.on_store_error:
                        self.on_store_error(e)                     # (the ban is done and stays: the person is removed and the answer is `ok`; the lines can be taken off with /del)
            if self.end_ai:
                self.end_ai(target)
            self.presence.forget(target)                           # (a ban takes the Away row too, whether or not a socket is open)
            self.remove(self.sockets_of(target), "banned")
            self.sync_pictures()
            self.announce("%s was banned." % shown, me)
        peer.send_text(dumps({"t": "ok", "c": name}))

    def notify_mute(self, account, minutes):
        frame = dumps({"t": "account_mute", "seconds": minutes * 60})
        for peer in self.sockets_of(account):
            peer.send_text(frame)

    def sockets_of(self, account):
        return [p for p in self.peers if p.identity is not None and p.identity.account_id == account and not getattr(p, "closed", False)]

    def remove(self, sockets, why):
        """Tell every one of the sockets of a person who was kicked or banned (`bye`), and close them (a clean close, with the word as its reason)."""
        for peer in sockets:
            address = getattr(peer, "key", None)
            if why == "kicked":
                now = self.clock()
                self.kicks = {k: end for k, end in self.kicks.items() if end > now}
                if address and address != "unknown":
                    self.kicks["address", address] = now + 60
                if peer.identity is not None:
                    self.kicks["account", peer.identity.account_id] = now + 60
            permanent = why == "banned" and (peer.identity is not None or getattr(peer, "moderation_ip", "") in self.ip_bans)
            peer.send_text(dumps(self.restriction(peer.identity, address, permanent)))
            peer.close(1000, why)
            self.on_close(peer)
            if peer.identity is not None:
                self.presence.forget(peer.identity.account_id)       # (a person who was kicked or banned is not kept as Away)

    def profile_shown_name(self, account):
        profile = self.store.profile(account)
        if profile is None:
            return None
        return profile.display if profile.pick == "display" and profile.display else profile.username

    def shown_name(self, account):
        """The name that the account is shown by: its open socket's, else its profile's (the display name where that is the pick), else None."""
        here = self.sockets_of(account)
        if here:
            return here[0].identity.name
        return self.profile_shown_name(account)

    def announce(self, text, by):
        """A line of the hub's own to everybody (and into the history, like any line: the same time to live, the same count among the newest 200): the account is "" and the name `system`, a name that no
        account can have. A database that refuses it costs the line, not the action, which was done already; so does a moderator `by` whom too many were made (a burst of `named_lines_burst`, then
        one every `named_lines_refill_seconds`): the kick or the ban is done, its `ok` and its row of the log are there, and the line is not made, so that the history is not pushed out."""
        if not self.named_limits.take(self.key_of(by.account_id), self.clock()):
            return
        try:
            entry = self.store.add_line("", SYSTEM, text, False)
        except StoreError as e:
            if self.on_store_error:
                self.on_store_error(e)
            return
        self.ring.append(entry)
        self.broadcast(dict({"t": "line"}, **self.line_of(entry)))

    def ban_named(self, username):
        """The account that is banned under this username (the name that the ban was made with), when exactly one is: a ban outlives the profile that a login made, so a ban can be lifted by the name that /bans shows."""
        if not textrules.valid_name(username):
            return None
        found = [account for account, name, _, _ in self.store.bans() if name == username]
        return found[0] if len(found) == 1 else None

    def mute_named(self, name):
        """The account that is muted under this name (a username, or the reference that a mute of a person with no profile is kept under), when exactly one is."""
        if not textrules.valid_name(name):
            return None
        found = [account for account, stored, _, _ in self.store.mutes() if stored == name]
        return found[0] if len(found) == 1 else None

    def account_named(self, username):
        """The account that a moderator means by a USERNAME (never by the name that is shown: those are not unique, and two accounts can show the same one): the one that is here with it; of two
        that are here with it (a rename can make two) none, because it is not known which; when nobody is here with it, the one account whose profile has it, and none when several do."""
        if not textrules.valid_name(username):
            return None
        here = {p.identity.account_id for p in self.peers if p.identity is not None and p.identity.username == username}
        if len(here) > 1:
            return None
        return next(iter(here)) if here else self.store.account_of_username(username)

    def drop_lines(self, ids):
        """Take lines off every screen at once (the lines of an account that forgot itself, the lines that were deleted from the command line). The number of frames is bounded, whatever the number
        of lines: a page keeps 100 lines at most and the id of a line only ever grows, so the lines that can be on a screen are the newest 100 of the deleted ones, and the older ones need no frame.
        (One frame for each of 300,000 lines, to each of 300 sockets, is a loop that holds the hub's one thread for minutes.)"""
        gone = set(ids)
        for line in [l for l in self.ring if l.id in gone]:
            self.ring.remove(line)
        self.people.lines_gone(gone)                               # (their marks, and the mention alerts that were of them)
        self.reactions.lines_gone(gone)
        self._scrub_replies(gone)
        self.sweep_images()                                        # (the files of their images go first: a page that is told that a line is gone never finds its file)
        for line_id in sorted(gone)[-self.limits.deleted_announce_max:]:
            self.broadcast({"t": "del", "id": line_id})

    # ---- the clock's work -----------------------------------------------------------------------------------------------------------------

    def sync_deletions(self):
        """Tell everybody about the lines that were deleted since the last look (by a /del here, or by the command line in another process): a bounded number of frames, see drop_lines."""
        rows = self.store.deletions_since(self.deleted_seq)
        if rows:
            self.deleted_seq = rows[-1][0]
            self.drop_lines([line_id for _, line_id in rows])

    async def drop_lines_async(self, ids, run_db):
        gone = set(ids)
        for line in [l for l in self.ring if l.id in gone]:
            self.ring.remove(line)
        await self.people.lines_gone_async(gone, run_db)
        self.reactions.lines_gone(gone)
        self._scrub_replies(gone)
        if self.images is not None and self.images.files:
            try:
                await run_db(self.images.sweep)
            except StoreError as e:
                if self.on_store_error:
                    self.on_store_error(e)
        for line_id in sorted(gone)[-self.limits.deleted_announce_max:]:
            self.broadcast({"t": "del", "id": line_id})

    def _scrub_replies(self, gone_ids):
        if not gone_ids or not any(l.reply is not None and l.reply.id in gone_ids for l in self.ring):
            return
        updated = [l._replace(reply=None) if l.reply is not None and l.reply.id in gone_ids else l for l in self.ring]
        self.ring.clear()
        self.ring.extend(updated)

    async def sync_deletions_async(self, run_db):
        rows = await run_db(self.store.deletions_since, self.deleted_seq)
        if rows:
            self.deleted_seq = rows[-1][0]
            await self.drop_lines_async([line_id for _, line_id in rows], run_db)
