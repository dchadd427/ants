#pragma once

// Native Ants & Uncles Hub & Discord Auth client:
// - Per-origin OS-protected session token storage (Windows DPAPI CryptProtectData/CryptUnprotectData;
//   macOS Keychain via Security.framework; Linux libsecret via runtime dlopen with hardened POSIX
//   O_NOFOLLOW|O_EXCL 0600 file fallback; NEVER stored in ants.cfg, logs, or CLI).
// - Hub-mediated Discord OAuth2 desktop handoff (POST /hub/desktop/start -> origin/path/code check ->
//   SDL_OpenURL -> poll POST /hub/desktop/poll -> GET /hub/desktop/me 90s refresh for
//   Protocol 29 play.{name, pass} -> POST /hub/desktop/logout).
// - Live /hub/ws RFC 6455 Text-frame (0x1) WebSocket client over ants_net TcpStream + TlsClient
//   (read-only guest feed when signed out; Authorization: Bearer <32hex> when signed in;
//   reconnect backoff, 25s keepalive ping, dual prod+dev JSON schema parsing, presence, and
//   local soft rate-limit tracking).
// Pure parsing, framing, and error-mapping helpers compile everywhere; native networking is
// guarded with #if !defined(__EMSCRIPTEN__) with clean Emscripten stubs.

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "ants_app/http_client.hpp"
#include "ants_app/team_colors.hpp"
#include "ants_app/version.hpp"

namespace ants::net {
struct RoomMsg;
}

namespace ants::app {

inline constexpr size_t kHubMaxChatLines = 200u;
inline constexpr size_t kHubMaxMessageChars = 300u;
inline constexpr size_t kHubMaxWsFrameBytes = 64u * 1024u;

struct HubAccount {
    bool signed_in{false};
    std::string name;
    std::string role;          // "mod", "admin", or ""
    bool is_mod{false};
};

/// Protocol 29 server-verified name pass issued by the Hub (secret, never logged).
struct HubPlayPass {
    std::string name;
    std::string pass;          // "<unix_ts>.<32hex>" (validated with net::valid_pass_shape)
    std::string origin;        // canonical issuing Hub origin (e.g. "https://play.playants.org")
    bool valid() const noexcept { return !name.empty() && !pass.empty(); }
};

struct HubChatLine {
    std::string who;
    std::string text;
    int64_t ts_ms{0};
    bool is_mod{false};
    bool is_system{false};
    std::string platform;      // "desktop", "web", or ""
};

struct HubOnlinePlayer {
    std::string name;
    std::string at;            // "look", "wait", "play", or ""
    std::string map;
    int slot{0};
    bool is_public{false};
    bool is_mod{false};
    std::string platform;
};

struct HubPresence {
    std::string at{"look"};    // strictly "look", "wait", "play", or "watch"
    std::string map{};
    int slot{0};
    bool is_public{false};
    bool is_solo{false};
    std::string code{};
    int players{0};
    int capacity{0};

    bool operator==(const HubPresence& o) const noexcept {
        return at == o.at && map == o.map && slot == o.slot && is_public == o.is_public &&
               is_solo == o.is_solo && code == o.code && players == o.players && capacity == o.capacity;
    }
    bool operator!=(const HubPresence& o) const noexcept { return !(*this == o); }
};

enum class HubLoginStatus : uint8_t {
    Idle = 0,
    Starting,
    WaitingBrowser,
    Polling,
    Completed,
    Failed,
    Cancelled,
};

struct HubLoginProgress {
    HubLoginStatus status{HubLoginStatus::Idle};
    std::string login_url;     // verified origin URL for "Reopen Browser"
    std::string user_code;     // optional RFC 8628 confirmation code (e.g. "XXXX-XXXX") shown to the user
    std::string error;
};

enum class HubWsStatus : uint8_t {
    Disconnected = 0,
    Connecting,
    Connected,
};

struct HubSnapshot {
    bool running{false};
    HubWsStatus ws_status{HubWsStatus::Disconnected};
    HubAccount account{};
    HubPlayPass play_pass{};
    HubLoginProgress login{};
    int online_count{0};
    std::vector<HubChatLine> lines;
    std::vector<HubOnlinePlayer> players;
    std::string last_error;
    std::string last_error_code;
    uint64_t rate_limit_until_ms{0};
    uint32_t reconnect_attempt{0};
    uint64_t next_retry_steady_ms{0};
    uint64_t chat_generation{0};
    uint64_t history_generation{0};  // Generation of the most recent welcome snapshot.
    uint64_t state_generation{0};
    std::string room_colors_room;
    CustomTeamColors room_colors{};
    uint64_t room_colors_generation{0};
};

struct HubChatSendResult {
    bool queued{false};
    uint32_t retry_after_ms{0};
    std::string error;
};

// ---- Pure validation, protocol, and storage helpers ----

/// True iff `token` is exactly 32 lowercase hexadecimal characters (`^[0-9a-f]{32}$`).
bool is_valid_hub_session_token(std::string_view token) noexcept;

/// Maps Hub error codes (`rate`, `quota`, `muted`, `banned`, `young`, `long`, `login`, `here`) to player-facing text.
std::string map_hub_error_code(std::string_view code, std::string_view fallback_detail = {});

/// Encodes an outgoing Hub chat frame: `{"t":"say","text":"..."}`.
std::string hub_encode_say_json(std::string_view text);

/// True iff `name` passes the hub's map-file validation (printable ASCII, 5..64 chars, no separators,
/// no leading dot, no Windows reserved device name, ending in `.lvl` or `.LVL`).
bool hub_is_valid_map_file(std::string_view name) noexcept;

/// True iff `code` passes the hub's lowercase room-code validation (`^[a-z0-9_-]{1,32}$`).
bool hub_is_valid_room_code(std::string_view code) noexcept;

/// Builds validated `HubPresence` for a seated lobby room (`Phase::Room`), omitting `code`/`slot`
/// when the room is not joinable (private, full, starting, reserved rematch seats, or no leader).
HubPresence hub_presence_for_room(const net::RoomMsg& room, std::string_view room_code, uint8_t my_seat);

/// Encodes an outgoing Hub presence frame: `{"t":"here","at":"look|wait|play|watch",...}`.
std::string hub_encode_here_json(const HubPresence& presence);

/// Formats an RGB color as lowercase `#rrggbb` for Hub `room_colors` wire payloads.
std::string hub_format_color_hex(assets::ColorRGBA color);

/// Encodes an outgoing Hub `room_colors` frame: `{"t":"room_colors","room":"...","colors":["#rrggbb",...]}`.
std::string hub_encode_room_colors_json(std::string_view room, const CustomTeamColors& colors);

/// Encodes an outgoing Hub `room_colors_sync` frame: `{"t":"room_colors_sync","room":"..."}` (empty unsubscribes).
std::string hub_encode_room_colors_sync_json(std::string_view room);

/// Computes polite capped WebSocket reconnect delay (2s -> 4s -> 8s -> 15s -> 30s -> 60s)
/// with +/-25% jitter (`jitter_unit` in [0.0, 1.0], 0.5 = zero jitter), clamped to [1000, 60000] ms.
uint64_t hub_ws_backoff_ms(uint32_t attempt, double jitter_unit = 0.5) noexcept;

/// Parses a single Hub WebSocket JSON message (prod + dev schemas) and mutates `state`.
bool hub_parse_ws_message(std::string_view json_text,
                          HubSnapshot& state,
                          uint64_t now_steady_ms,
                          std::string* error = nullptr,
                          bool* saw_welcome = nullptr);

/// Parses `/hub/desktop/me` or `/hub/desktop/poll` account + Protocol 29 `play.{name, pass}` fields.
bool hub_parse_me_json(std::string_view json_text, HubAccount& account_out, HubPlayPass& play_out);

/// Canonical Hub origin key ("https://host[:port]" or "http://127.0.0.1:port", without path).
std::string hub_origin_key(const HttpBaseUrl& base);

/// Default OS-specific file path for the legacy/base session token store (`<SDL_GetPrefPath>/hub_session.dat`).
std::string default_hub_token_store_path();

/// Origin-scoped session token file path derived from `base_store_path` and `origin` (`hub_session_<16hex>.dat`).
std::string hub_token_store_path_for_origin(const std::string& base_store_path, const HttpBaseUrl& origin);

/// Persists a validated 32-hex session token using OS protection (Windows DPAPI; hardened POSIX 0600 file).
bool hub_token_store_save(const std::string& path, const std::string& token, std::string* error = nullptr);

/// Persists a validated 32-hex session token bound to `origin` (v2 origin-scoped record).
bool hub_token_store_save_for_origin(const std::string& path, const std::string& origin, const std::string& token, std::string* error = nullptr);

/// Loads and validates a stored 32-hex session token (decrypting DPAPI on Windows; reads both legacy and v2 records).
bool hub_token_store_load(const std::string& path, std::string& out_token, std::string* error = nullptr);

/// Loads and validates a stored 32-hex session token ONLY if bound to `expected_origin` (accepts legacy bare tokens ONLY for https://play.playants.org).
bool hub_token_store_load_for_origin(const std::string& path,
                                     const std::string& expected_origin,
                                     std::string& out_token,
                                     std::string* error = nullptr,
                                     bool* was_legacy = nullptr);

/// Removes the stored token file cleanly.
bool hub_token_store_clear(const std::string& path);

/// Defense-in-depth URL validation before launching an external browser (SDL_OpenURL): allows https:// (or dev-only loopback http://), rejects dangerous schemes/characters.
bool is_safe_external_url(const std::string& url, bool release_build = ants::RELEASE_BUILD) noexcept;

/// Validates a Hub desktop login URL: must pass is_safe_external_url, match `expected_base` origin, and have exact path/query prefix `<base_path>/hub/login?desktop=<code>`.
bool is_valid_hub_login_url(const std::string& url, const HttpBaseUrl& expected_base, bool release_build = ants::RELEASE_BUILD) noexcept;

namespace detail {
bool hub_valid_utf8(std::string_view s) noexcept;
std::string hub_normalize_presence_at(std::string_view at);
std::string hub_sanitize_room_code(std::string_view room);
bool hub_os_keyring_save(const std::string& origin, const std::string& token);
bool hub_os_keyring_load(const std::string& origin, std::string& out_token);
void hub_os_keyring_clear(const std::string& origin);
}  // namespace detail

/// Incremental RFC 6455 unmasked server Text-frame (0x1) parser (bounded to kHubMaxWsFrameBytes).
class HubTextFrameParser {
public:
    enum class EventType : uint8_t { NeedMore, Text, Ping, Pong, Close, Error };
    struct Event {
        EventType type{EventType::NeedMore};
        std::string text;
        std::vector<uint8_t> payload;
        uint16_t close_code{1000};
    };

    void reset() noexcept;
    void feed(const uint8_t* data, size_t size);
    Event next();

private:
    std::vector<uint8_t> buf_;
    size_t offset_{0u};
    bool fragmented_{false};
    std::string assembled_;
    bool done_{false};
};

// ---- Native Hub & Discord Auth Client ----

class HubClient {
public:
    static constexpr int kMeRefreshIntervalMs = 90000;
    static constexpr int kDesktopPollIntervalMs = 1500;
    static constexpr int kWsPingIntervalMs = 25000;
    static constexpr uint64_t kWsConnectTimeoutMs = 15000u;
    static constexpr uint64_t kWsLivenessTimeoutMs = 45000u;
    static constexpr uint64_t kWsStabilityWindowMs = 10000u;
    static constexpr uint64_t kWsMinWakeGapMs = 1000u;

    struct WsTimings {
        uint64_t ping_interval_ms{static_cast<uint64_t>(kWsPingIntervalMs)};
        uint64_t connect_timeout_ms{kWsConnectTimeoutMs};
        uint64_t liveness_timeout_ms{kWsLivenessTimeoutMs};
        uint64_t stability_window_ms{kWsStabilityWindowMs};
        uint64_t min_wake_gap_ms{kWsMinWakeGapMs};
        uint64_t backoff_override_base_ms{0u};  // 0 => production 2s..60s ladder + jitter
    };

    HubClient();
    ~HubClient();
    HubClient(const HubClient&) = delete;
    HubClient& operator=(const HubClient&) = delete;

    /// Overrides WebSocket reconnect/liveness timings (for deterministic tests). Call before start().
    void set_ws_timings_for_test(const WsTimings& timings);

    /// Returns worker loop iteration count (for busy-spin regression tests).
    uint64_t worker_iterations_for_test() const noexcept;

    /// Overrides the OS token storage path (tests should pass a temp path). Call before start().
    void set_token_store_path(std::string path);

    /// Overrides the external browser opener (defaults to SDL_OpenURL). Call before start().
    void set_url_opener(std::function<bool(const std::string&)> opener);

    /// Starts the background Hub worker (loads stored token, refreshes /hub/desktop/me, opens /hub/ws).
    /// Requires https:// for remote hosts; allows http:// strictly for loopback.
    bool start(const std::string& base_url);

    /// Stops the background worker and closes any open WebSocket cleanly.
    void stop();

    /// Begins Discord OAuth2 desktop handoff (POST /hub/desktop/start -> verify origin -> open browser -> poll).
    bool start_discord_login();

    /// Re-opens the active verified Discord login URL in the default browser.
    bool reopen_login_browser();

    /// Cancels an in-progress Discord login handoff.
    void cancel_discord_login();

    /// Revokes the Hub session (POST /hub/desktop/logout), wipes OS token storage, and reconnects as guest.
    void logout();

    /// Triggers an immediate GET /hub/desktop/me refresh (e.g. before joining a match to obtain a fresh Protocol 29 pass).
    void refresh_play_pass_now();

    /// Immediately wakes the Hub WebSocket reconnect loop (resets backoff when disconnected,
    /// or sends an immediate keepalive probe when open; rate-guarded to prevent retry storms).
    void reconnect_now();

    /// Sends a Hub lobby chat line. Guests are refused; signed-in players are soft rate-limited (10 burst, 2/s, 30s dup).
    HubChatSendResult send_chat(const std::string& text);

    /// Updates and broadcasts player presence ("look" | "wait" | "play") over /hub/ws.
    void send_presence(const HubPresence& presence);

    /// Subscribes to custom colony colors for `room` (or unsubscribes when `room` is empty) via `room_colors_sync`.
    void send_room_colors_sync(const std::string& room);

    /// Broadcasts the 4-seat custom colony colors for `room` via `room_colors` (signed-in host/leader only).
    void send_room_colors(const std::string& room, const CustomTeamColors& colors);

    /// Thread-safe snapshot for the UI thread.
    HubSnapshot snapshot() const;
    HubPlayPass play_pass() const;
    std::string origin_url() const;
    bool signed_in() const;
    bool running() const noexcept;

private:
#if !defined(__EMSCRIPTEN__)
    void worker_loop();
    void do_refresh_me();
    void do_logout();
    void do_start_login();
    void do_poll_login();
    void cancel_login_locked(HubLoginStatus final_status, const std::string& err);
#endif

    mutable std::mutex mu_;
    std::condition_variable cv_;
    HttpBaseUrl base_{};
    std::string origin_key_;            // canonical "scheme://host[:port]" bound to this HubClient session
    std::string token_store_path_;      // user/test override path (empty => default origin-scoped path + OS keyring)
    std::string active_store_path_;     // resolved path for the current origin
    bool use_os_keyring_{true};         // true unless overridden by set_token_store_path()
    std::function<bool(const std::string&)> url_opener_;

    std::atomic<bool> stop_{true};
    HubSnapshot snapshot_{};
    std::string session_token_;         // secret 32-hex bearer token, never exposed in snapshot or logs

    // Pending commands from UI thread -> worker thread.
    bool cmd_start_login_{false};
    bool cmd_cancel_login_{false};
    bool cmd_logout_{false};
    bool cmd_refresh_me_{false};
#if !defined(__EMSCRIPTEN__)
    bool cmd_force_reconnect_ws_{false};
    bool cmd_wake_reconnect_ws_{false};
    uint64_t last_reconnect_now_ms_{0u};
    WsTimings ws_timings_{};
    std::atomic<uint64_t> worker_iterations_{0u};
#endif
    std::deque<std::string> out_ws_queue_;
    bool has_presence_{false};
    HubPresence presence_{};
    bool presence_dirty_{false};
    std::string color_room_;
    bool color_room_sync_dirty_{false};
    CustomTeamColors pending_room_colors_{};
    bool room_colors_dirty_{false};

    // Active desktop OAuth poll state (owned by worker thread).
    std::string poll_token_;
#if !defined(__EMSCRIPTEN__)
    uint64_t login_expires_steady_ms_{0};
    uint64_t next_poll_steady_ms_{0};
    uint64_t next_me_refresh_steady_ms_{0};
#endif

    // Local soft rate limiter for outgoing Hub chat (burst 10, 2/s, 30s duplicate guard).
    uint32_t chat_tokens_milli_{10000u};
    uint64_t chat_last_refill_ms_{0};
    std::string chat_last_text_;
    uint64_t chat_last_text_ms_{0};

#if !defined(__EMSCRIPTEN__)
    std::thread worker_;
#endif
};

}  // namespace ants::app
