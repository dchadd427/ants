# Browser admission and registration

Set these variables on the hub service and recreate the service to change them.
Use a managed or invisible Turnstile widget registered for the hostname of
`ANTS_HUB_PUBLIC_URL`. Serve the site over HTTPS.

| Variable | Purpose |
| --- | --- |
| `ANTS_TURNSTILE_SITE_KEY` | Public widget key returned by `GET /hub/config` as `turnstileSiteKey` when a guest needs verification. |
| `ANTS_TURNSTILE_SECRET_KEY` | Server-only credential for [Siteverify](https://developers.cloudflare.com/turnstile/get-started/server-side-validation/). Keep it out of source, images, client configuration and logs. |
| `TURNSTILE_GUEST_TTL_SEC` | Guest pass lifetime in seconds. Defaults to 1800 and is bounded to 1 through 43200. |

Leave either key empty to disable the widget and outbound verification in development
and CI. Rate limits still apply. With both keys configured, a missing, invalid or
expired answer is refused. An upstream failure returns 503 and the visitor can retry.
The widget posts its answer to the same origin in a request header. The hub checks
success, hostname and action before issuing an opaque Secure, HttpOnly cookie.
The proxy forwards only the selected pass for each route. Keep the hub behind
the proxy and configure trusted proxies before relying on address limits.

The lobby checks at chat connection and before creating or joining a room.
A guest pass covers both the chat upgrade and game admission for that address.
Expiry does not interrupt an open socket. A new connection after expiry needs
a fresh pass. A match reconnect after expiry may require returning to the lobby.
Match activity reported by the client cannot establish a clean finish, so it
does not extend trust. Guest passes and counters are local to one hub process
and reset on restart.

Web Discord login uses a separate single-use pass valid for two minutes.
A valid session skips the widget. First Discord profile creation consumes the
registration allowance before writing a profile or session. Native local signup
is tracked in #521. When adding that endpoint, verify a dedicated signup action
and consume the same registration allowance before persisting the account.

Electron uses the existing native handshake and skips the browser widget.
An absent Origin is not proof of a native client. Scripts can also use this
path, so the address limits apply to native guests as well.

## Sliding windows

The hub uses the existing trusted client address grouping, including IPv6
prefixes. Guest chat and game socket attempts share 32 admissions per minute.
Guest chat actions share 10 attempts per 10 seconds. Verification allows 10
attempts per minute and new profiles allow 5 per hour. The hub returns 429
for exhausted windows. The internal game gate maps this to a denied upgrade.
Existing concurrent socket caps and game server room creation limits remain
in force.
