#pragma once

// Background poller and slot-pool layout for the game server's public directory endpoints:
//   GET /lobbies  (open public lobbies + locked private room placeholders)
//   GET /live     (in-progress matches)
// Matches electron-client/src/lobby_pool.js 1:1 (50-slot base pool, +10 expansion steps,
// structured room codes `room-<N>` for public and `p<N>-<rand6>` for private rooms).
// Pure parsing and layout functions compile on every platform; background polling is native-only.

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "ants_app/http_client.hpp"

namespace ants::app {

inline constexpr int kDefaultLobbyBaseSize = 50;
inline constexpr int kDefaultLobbyStepSize = 10;

struct LobbyPoolSizes {
    int total_slots{kDefaultLobbyBaseSize};
    int taken_count{0};
    int empty_slots{kDefaultLobbyBaseSize};
};

/// One waiting room reported by GET /lobbies (public open room or locked private placeholder).
struct LobbyEntry {
    std::string code;          // room code (empty when is_private == true)
    std::string title;         // optional public custom room title (empty when is_private == true)
    bool is_private{false};    // true for locked private room placeholders (no join code disclosed)
    std::string host;          // leader display name
    std::string map;           // map file name (e.g. "TREASURE.LVL")
    std::string mode{"highest-score"};
    bool fog{false};
    int people{0};
    int bots{0};
    int free_seats{0};
    int size{4};
    int age_seconds{0};
    int slot{0};               // 1-based lobby slot number (0 if unassigned before compute_slot_layout)
};

/// One in-progress match reported by GET /live.
struct LiveMatchEntry {
    std::string id;
    std::string map;
    std::string title;         // optional public custom room title
    std::string mode{"highest-score"};
    int64_t started{0};
    int64_t turns{0};
    int seconds{0};
    int slot{0};               // 1-based lobby slot number (0 if unassigned before compute_slot_layout)
    std::vector<std::string> players;
    std::vector<int> scores;
    std::vector<int> sides;
};

/// Result of assigning every active lobby and live match to a stable 1-based slot number.
struct LobbySlotLayout {
    int total_slots{kDefaultLobbyBaseSize};
    int taken_count{0};
    int empty_slots{kDefaultLobbyBaseSize};
    int first_available_slot{1};
    int open_public_count{0};
    std::vector<int> empty_slot_numbers;
    std::vector<int> occupied_slots;
    std::vector<LobbyEntry> lobbies;
    std::vector<LiveMatchEntry> live;
};

/// Snapshot exposed to the UI thread by LobbyDirectory (mutex-guarded copy, never blocks rendering).
struct LobbyDirectorySnapshot {
    bool running{false};
    bool loading{false};
    bool loaded{false};
    bool ok{false};
    std::string error;
    uint64_t generation{0};    // monotonically incremented on every completed poll
    uint32_t consecutive_failures{0};
    bool recovered_from_offline{false};
    LobbySlotLayout layout{};
};

/// Computes polite capped offline poll delay (4s -> 8s -> 15s -> 30s -> 60s)
/// with +/-25% jitter (`jitter_unit` in [0.0, 1.0], 0.5 = zero jitter), clamped to [1000, 60000] ms.
uint64_t lobby_directory_backoff_ms(uint32_t consecutive_failures, double jitter_unit = 0.5) noexcept;

/// Computes dynamic lobby pool sizing (50 base, +10 steps when filled).
LobbyPoolSizes compute_lobby_pool(int taken_count,
                                  int base_size = kDefaultLobbyBaseSize,
                                  int step_size = kDefaultLobbyStepSize) noexcept;

/// Extracts a 1-based slot number from `room-<N>`, `bot-<N>`, or `p<N>-<suffix>`; returns 0 otherwise.
int parse_room_slot(std::string_view code) noexcept;

/// Generates a valid server room code bound to `slot_number`:
///   public  -> "room-<slot>"
///   private -> "p<slot>-<rand6>" using kRoomCodeAlphabet (CSPRNG by default, or `random_fn` for tests).
std::string room_code_for_slot(int slot_number,
                               bool is_private,
                               const std::function<uint32_t()>& random_fn = {});

/// Parses the JSON body of GET /lobbies into `out`.
bool parse_lobbies_json(std::string_view json_text, std::vector<LobbyEntry>& out, std::string* error = nullptr);

/// Parses the JSON body of GET /live into `out`.
bool parse_live_json(std::string_view json_text, std::vector<LiveMatchEntry>& out, std::string* error = nullptr);

/// Two-pass slot assignment matching electron-client/src/lobby_pool.js 1:1.
LobbySlotLayout compute_slot_layout(const std::vector<LobbyEntry>& lobbies,
                                    const std::vector<LiveMatchEntry>& live,
                                    int base_size = kDefaultLobbyBaseSize,
                                    int step_size = kDefaultLobbyStepSize);

/// Non-blocking background poller for GET /lobbies and GET /live.
class LobbyDirectory {
public:
    static constexpr int kDefaultPollIntervalMs = 4000;
    static constexpr int kRequestTimeoutMs = 8000;

    LobbyDirectory() = default;
    ~LobbyDirectory();
    LobbyDirectory(const LobbyDirectory&) = delete;
    LobbyDirectory& operator=(const LobbyDirectory&) = delete;

    /// Starts (or restarts) polling `<base_url>/lobbies` and `<base_url>/live`.
    /// Requires https:// for remote servers; allows http:// only for loopback (127.0.0.1 / localhost / ::1).
    bool start(const std::string& base_url, int poll_interval_ms = kDefaultPollIntervalMs);

    /// Stops background polling and joins the worker thread.
    void stop();

    /// Triggers an immediate poll on the background thread (no-op if not running).
    void refresh_now();

    /// Overrides the offline backoff base delay (for deterministic tests; 0 => production 4s..60s + jitter).
    void set_backoff_override_base_ms_for_test(uint64_t base_ms);

    /// Thread-safe snapshot for the UI thread.
    LobbyDirectorySnapshot snapshot() const;

    /// Convenience accessors reading the latest snapshot.
    int first_available_slot() const;
    int open_public_count() const;
    bool running() const noexcept;

private:
#if !defined(__EMSCRIPTEN__)
    void worker_loop();
    void poll_once();
#endif

    mutable std::mutex mu_;
    std::condition_variable cv_;
    HttpBaseUrl base_{};
    std::atomic<bool> stop_{true};
    LobbyDirectorySnapshot snapshot_{};
#if !defined(__EMSCRIPTEN__)
    int poll_interval_ms_{kDefaultPollIntervalMs};
    bool refresh_requested_{false};
    bool was_offline_{false};
    uint32_t consecutive_failures_{0u};
    uint64_t backoff_override_base_ms_{0u};
    std::thread worker_;
#endif
};

}  // namespace ants::app
