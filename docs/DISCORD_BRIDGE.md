# Owner-Only Discord MCP + REST Bridge

A self-hosted **Discord MCP (Streamable HTTP) + REST bridge** built into `ants-hub` (`hub/discorddoor.py`, `hub/discordmcp.py`, `hub/discordtools.py`) so multiple AI agents (**Antigravity**, **Claude**, **Cursor**, custom scripts, etc.) can read/search Discord guild channels and post to permitted channels without ever seeing the raw Discord bot token.

## Security Model

1. **Strictly Owner-Only Management:**
   - Management endpoints (`/hub/discord/manage/*`) and the **Discord Bridge** tab in `/admin` are visible and accessible **strictly to the site Owner** (`ANTS_HUB_OWNER`).
   - Non-owner Administrators, Moderators, and regular users **never see the tab** and receive `403 {"error": "owner_only"}` on every management endpoint (anonymous callers receive `401 {"error": "login"}`).
   - All management POST requests require `Origin` matching `ANTS_HUB_PUBLIC_URL`, `Sec-Fetch-Site: same-origin`, `Content-Type: application/json`, and a per-session CSRF token (`X-Ants-Csrf`).
2. **Server-Side Bot Token Only (Fail-Closed by Default):**
   - `DISCORD_BOT_TOKEN` lives strictly in the hub container's environment (`Config.discord_bridge_token`, `repr=False`).
   - It is **never** returned in any API response, error message, config summary, or log line.
   - When `DISCORD_BOT_TOKEN` is unset (the default), or when `ANTS_DISCORD_BRIDGE=off`, or when the Owner toggles the runtime kill switch off, all AI endpoints fail closed with `503 {"error": "bridge_off"}`.
3. **Per-Agent Revocable Bearer Keys:**
   - Format: `antsdc_<8-hex-id>_<43-char-base64url-secret>` (256 bits of entropy).
   - Only the SHA-256 hex digest is stored in SQLite/MariaDB (`discord_bridge_keys`), verified with constant-time `hmac.compare_digest` (even when the key ID does not exist).
   - The full key is shown **once** on creation and can be revoked immediately by the Owner.
   - Scopes:
     - `read`: `list_channels`, `list_threads`, `read_messages`, `search_messages`.
     - `write`: all `read` tools plus the message, thread, and forum actions below (only on guild channels/threads not blocked on the disallow list).
4. **Guild-Scoped Default-Allow with Disallow List (Blocklist) & Mention Safety:**
   - All non-category channels inside the configured Discord guild (`ANTS_DISCORD_BRIDGE_GUILD`, falling back to `ANTS_HUB_DISCORD_GUILD`) that the bot has Discord permissions to see are allowed by default (readable by `read` and `write` keys, writable by `write` keys).
   - **Strict Guild Boundary:** If no guild ID is configured, or if an AI passes a channel/thread ID outside the configured guild (e.g. another server or DM), the bridge fails closed with `403 {"error": "channel_not_allowed"}`.
   - **Owner Disallow List (Blocklist):** The Owner can explicitly add sensitive/private channel (or thread) IDs to the disallow list in two modes:
     - `block_all` (default): completely hides the channel from `list_channels` and blocks every read and write on that channel and its children.
     - `block_write`: keeps the channel readable (`can_write: false` in `list_channels`) while blocking all mutations, even with a write key.
   - All mutations require a `write`-scoped key on a non-blocked guild channel (and verify `thread_id`'s `parent_id == channel_id` in the configured guild whenever `thread_id` is supplied). Posts, edits, and thread starters always use `allowed_mentions: {"parse": []}` to suppress everyone, here, role, and user pings.
   - All human-typed Discord message contents, author names, thread titles, forum tag names, and channel labels are marked with `untrusted: true` and `untrusted_fields` (plus an explicit untrusted-data warning in MCP responses).
5. **Rate Limiting & Full Persistent Audit Logging:**
   - Enforced at both nginx (`ants_hub_discord`, `ants_hub_discord_calls`) and hub levels: per-key burst/refill, global hourly cap, stricter write burst/refill, and per-address bad-key lockout.
   - Every tool call (including read, search, post, thread actions, and refused/failed attempts) is persisted in Hub's database (`discord_bridge_log`, SQLite + MariaDB compatible) with timestamp, agent/key public ID & label snapshot, tool name, target channel/thread ID & name, message ID (for posts), concise bounded summary, result status (`ok` or error code), and latency in milliseconds — **never** raw bearer tokens or `DISCORD_BOT_TOKEN`.
   - The Owner can inspect, filter (by action, status, agent/key, channel/thread, date range, and text search), and paginate the full audit trail inside `/admin` -> **Discord Bridge** -> **AI Agent History** (`POST /hub/discord/manage/history`, strictly Owner-only + CSRF + same-origin).

## Server Configuration

Set the following environment variables on `ants-hub` (e.g. in your server `.env` file used with `docker-compose.stack.yml`; never commit tokens to git):

| Variable | Required | Default | Description |
| --- | --- | --- | --- |
| `ANTS_HUB_OWNER` | Yes (for management) | *(unset)* | Discord user ID (snowflake) of the site Owner. Only this account can view/manage the Discord Bridge. |
| `DISCORD_BOT_TOKEN` | Yes (to enable) | *(unset = OFF)* | Discord bot token with `View Channels`, `Read Message History`, and (for write/thread actions) `Send Messages`, `Send Messages in Threads`, `Embed Links`, and `Manage Threads` permissions. Grant additional permissions only for the actions in use, such as Add Reactions, Pin Messages, Create Public Threads, and Manage Channels for forum settings. |
| `ANTS_DISCORD_BRIDGE` | No | `on` | Set to `off` to force-disable the bridge at the server level even when `DISCORD_BOT_TOKEN` is set. |
| `ANTS_DISCORD_BRIDGE_GUILD` | Yes (or `ANTS_HUB_DISCORD_GUILD`) | `ANTS_HUB_DISCORD_GUILD` | Discord guild/server ID whose channels are exposed by the bridge. Enforces the guild boundary; if unset, all channel tools fail closed with `403 channel_not_allowed`. |

## Owner Setup in `/admin`

1. Sign in as the **Owner** account (`ANTS_HUB_OWNER`) and open `/admin`.
2. Open the **Discord Bridge** tab (only visible to the Owner).
3. By default, all visible channels in the configured guild are accessible. Add any sensitive/private channels (such as `#staff-only` or `#mod-log`) to the **Disallowed Channels (Blocklist)** using `Block read + write (hide completely)`, or use `Block writes only (read-only)` on channels where AIs should read but never post.
4. Create a per-agent **API key** (choose `read` or `write` scope and 7 / 30 / 90 day expiry) and copy the `antsdc_...` bearer token immediately (shown once).
5. Use the **Pause bridge** button at any time as an instant runtime kill switch.

## Connecting AI Clients

### Streamable HTTP MCP (`/hub/discord/mcp`)

Compatible with **Antigravity**, **Claude**, **Cursor**, and any Streamable HTTP MCP client:

```json
{
  "mcpServers": {
    "ants-discord": {
      "url": "https://<your-site>/hub/discord/mcp",
      "headers": {
        "Authorization": "Bearer antsdc_<id>_<secret>"
      }
    }
  }
}
```

### REST API (`/hub/discord/v1/call`)

```bash
curl -X POST "https://<your-site>/hub/discord/v1/call" \
  -H "Authorization: Bearer antsdc_<id>_<secret>" \
  -H "Content-Type: application/json" \
  -d '{"tool": "list_channels", "args": {}}'
```

OpenAPI 3.1 schema (when enabled): `GET https://<your-site>/hub/discord/v1/openapi.json`.

### Available Tools

| Tool | Scope | Arguments |
| --- | --- | --- |
| `list_channels` | `read` | `{}` (returns all non-category channels in the configured guild not hidden by `block_all`, including `available_tags` for forum channels) |
| `list_threads` | `read` | `channel_id` (accessible guild forum/parent channel), optional `include_archived` (default `true`), `limit` (1-50) |
| `read_messages` | `read` | `channel_id`, optional `thread_id` (verified child of `channel_id`), `limit` (1-50), `before`, `after` |
| `search_messages` | `read` | `channel_id`, `query`, optional `thread_id`, `author`, `limit` (1-50), `scan_limit` (1-100), `before` |
| `post_message` | `write` | `channel_id`, optional `thread_id` (verified child of `channel_id`), `content` (1-2000 chars) and/or `embed` (`title`, `description`, `color`, `url`, `fields`, `footer`) |
| `update_thread` | `write` | `channel_id`, `thread_id` (verified child of `channel_id`), and at least one of `archived` (bool), `locked` (bool), `applied_tags` (0-5 tag snowflakes), or `name` (1-100 chars) |
| `edit_message` | `write` | `channel_id`, optional `thread_id`, `message_id`, `content` (1-2000 chars), optional `embed` as for posting |
| `delete_message` | `write` | `channel_id`, optional `thread_id`, `message_id` |
| `add_reaction` | `write` | `channel_id`, optional `thread_id`, `message_id`, `emoji` (Unicode or `name:id`, encoded by the bridge) |
| `pin_message` | `write` | `channel_id`, optional `thread_id`, `message_id`, `pinned` (true to pin, false to unpin) |
| `create_thread` | `write` | `channel_id`, `name` (1-100 chars), `content` (1-2000 chars), optional `applied_tags` (up to five IDs, forums only) |
| `manage_forum_tags` | `write` | Forum `channel_id`, `action` (`add`, `remove`, `set`), `tags` (array of names, 1-20 chars each, up to 20 total tags) |
| `update_forum_guidelines` | `write` | Forum `channel_id`, `topic` (up to 4096 chars, empty string clears guidelines) |

Reads and searches keep the numeric `attachments` count. Each `attachment_items` entry includes `id`, `filename`, `content_type`, `size`, `width`, `height`, `url`, and `proxy_url`. Only HTTPS links on `cdn.discordapp.com` and `media.discordapp.net` survive filtering. Other links become null. Treat filenames and linked content as untrusted data.

Edits and deletes fetch the exact message and require its author ID to match the bot identity cached for the current token. A mismatch returns `403 not_bot_author`. A forum post includes its starter in one request. A public text thread requires two requests. If the second fails, use the returned thread ID with `post_message` to retry the starter.

Forum tag names match case-insensitively. For example, `{"action":"add","tags":["Tracked","In Progress","Shipped","Duplicate","Needs Info"]}` with a forum `channel_id` keeps existing IDs, moderation flags, and emoji. `set` replaces the full list and `set` with `[]` clears it. The bridge serializes local tag changes, but simultaneous edits from other clients can overwrite one another.

### Common Workflows

1. **Blocking Private Channels & Protecting Read-Only Channels:**
   - Add private channels (e.g. `#admin-chat`, `#mod-log`) to the **Disallow List** with mode `block_all` (`Block read + write`) so they never appear in `list_channels` and cannot be read or written.
   - Add channels like `#rules` or `#feature-requests` with mode `block_write` (`Block writes only`) so AI agents can read/triage them without ever posting there.
2. **Triaging & Closing `#feature-requests` & `#bug-reports` (including Forum Channels):**
   - Issue a `read`-scoped key for read-only triage agents, or a `write`-scoped key for agents that reply to and close resolved forum posts.
   - AI calls `list_channels` (which includes `available_tags` on forum channels), then `list_threads` on a forum channel, then `read_messages` / `search_messages` passing `channel_id` + `thread_id`.
   - With a `write`-scoped key, AI can reply inside a forum post using `post_message` with `channel_id` + `thread_id`, and close/lock/tag/rename it using `update_thread` (for example, `{"archived": true, "applied_tags": ["<implemented-tag-id>"]}`).
3. **Posting Formatted "What's New" Release Announcements:**
   - Issue a `write`-scoped key for your release agent (and ensure `#announcements` / `#whats-new` is not write-blocked).
   - AI calls `post_message` with an `embed` containing `title`, `description`, `color`, categorized `fields` (e.g. *New Features*, *Bug Fixes*, *Improvements*), and `footer`. Server-side `allowed_mentions: {"parse": []}` guarantees no accidental `@everyone` pings.
