# Owner-Only Discord MCP + REST Bridge

A self-hosted **Discord MCP (Streamable HTTP) + REST bridge** built into `ants-hub` (`hub/discorddoor.py`, `hub/discordmcp.py`, `hub/discordtools.py`) so multiple AI agents (**Antigravity**, **Claude**, **Cursor**, custom scripts, etc.) can read/search Discord channels and post to allowlisted channels without ever seeing the raw Discord bot token.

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
     - `read`: `list_channels`, `read_messages`, `search_messages`.
     - `write`: all `read` tools plus `post_message` (only to channels explicitly marked `allow_write=true`).
4. **Default-Deny Channel Allowlist & Mention Safety:**
   - AI agents cannot list, read, search, or post to any channel unless the Owner explicitly adds its Discord channel ID to the allowlist.
   - `post_message` requires **both** a `write`-scoped key **and** a channel with `allow_write=true`, and always sends `allowed_mentions: {"parse": []}` so AI agents can never ping `@everyone`, `@here`, or roles.
   - All human-typed Discord message contents, author names, and channel labels are marked with `untrusted: true` and `untrusted_fields` (plus an explicit untrusted-data warning in MCP responses).
5. **Rate Limiting & Audit Logging:**
   - Enforced at both nginx (`ants_hub_discord`, `ants_hub_discord_calls`) and hub levels: per-key burst/refill, global hourly cap, stricter write burst/refill, and per-address bad-key lockout.
   - Every tool call logs metadata only (`at`, `key_id`, `tool`, `channel_id`, `ok`, `ms`) — never secrets or message bodies.

## Server Configuration

Set the following environment variables on `ants-hub` (e.g. in your server `.env` file used with `docker-compose.stack.yml` or `docker-compose.staging.yml`; never commit tokens to git):

| Variable | Required | Default | Description |
| --- | --- | --- | --- |
| `ANTS_HUB_OWNER` | Yes (for management) | *(unset)* | Discord user ID (snowflake) of the site Owner. Only this account can view/manage the Discord Bridge. |
| `DISCORD_BOT_TOKEN` | Yes (to enable) | *(unset = OFF)* | Discord bot token with `View Channels`, `Read Message History`, and (for write channels) `Send Messages` / `Embed Links` permissions. |
| `ANTS_DISCORD_BRIDGE` | No | `on` | Set to `off` to force-disable the bridge at the server level even when `DISCORD_BOT_TOKEN` is set. |
| `ANTS_DISCORD_BRIDGE_GUILD` | No | `ANTS_HUB_DISCORD_GUILD` | Optional Discord guild/server ID used to enrich `list_channels` with live channel names/topics (only for allowlisted channels). |

## Owner Setup in `/admin`

1. Sign in as the **Owner** account (`ANTS_HUB_OWNER`) and open `/admin`.
2. Open the **Discord Bridge** tab (only visible to the Owner).
3. Add one or more **Allowlisted Channels** by Discord channel ID (enable **Allow write** only on channels where AI agents are allowed to post).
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
| `list_channels` | `read` | `{}` |
| `list_threads` | `read` | `channel_id` (allowlisted forum/parent channel), optional `include_archived` (default `true`), `limit` (1-50) |
| `read_messages` | `read` | `channel_id`, optional `thread_id` (verified child of `channel_id`), `limit` (1-50), `before`, `after` |
| `search_messages` | `read` | `channel_id`, `query`, optional `thread_id`, `author`, `limit` (1-50), `scan_limit` (1-100), `before` |
| `post_message` | `write` | `channel_id`, `content` (1-2000 chars) and/or `embed` (`title`, `description`, `color`, `url`, `fields`, `footer`) |

### Common Workflows

1. **Triaging `#feature-requests` & `#bug-reports` (including Forum Channels):**
   - Allowlist `#feature-requests` and `#bug-reports` as **read-only** (`allow_write: false`).
   - AI calls `list_channels`, then `list_threads` on a forum channel, then `read_messages` / `search_messages` passing `channel_id` + `thread_id`.
2. **Posting Formatted "What's New" Release Announcements:**
   - Allowlist `#announcements` / `#whats-new` with `allow_write: true`, and issue a `write`-scoped key for your release agent.
   - AI calls `post_message` with an `embed` containing `title`, `description`, `color`, categorized `fields` (e.g. *New Features*, *Bug Fixes*, *Improvements*), and `footer`. Server-side `allowed_mentions: {"parse": []}` guarantees no accidental `@everyone` pings.
