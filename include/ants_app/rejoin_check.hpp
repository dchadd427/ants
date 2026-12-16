#pragma once

// Non-blocking Start Menu liveness verification for saved rejoin.txt offers via POST /rejoin-check.
// Read-only verification against the game server's public door (src/ants_server/control.cpp):
//   POST /rejoin-check  {"room":"<code>","key":"<32-hex>"}  (<= 256 bytes)
//   200 {"rejoinable":true,...}   -> authoritative live match (keep and show Rejoin button)
//   200 {"rejoinable":false}      -> authoritative ended/invalid match (forget stale key)
//   any non-200 / network error   -> indeterminate (never delete rejoin.txt; keep fallback offer)
//
// Pure URL/body/response helpers compile on every platform; background worker thread is native-only.

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "ants_app/http_client.hpp"
#include "ants_app/rejoin_store.hpp"
#include "ants_app/start_menu.hpp"
#include "ants_app/version.hpp"

namespace ants::app {

inline constexpr size_t kMaxRejoinCheckRequestBytes = 256u;
inline constexpr size_t kMaxRejoinProbeCandidates = 4u;
inline constexpr int kDefaultRejoinCheckTimeoutMs = 3000;

enum class RejoinProbeOutcome : uint8_t {
    Indeterminate = 0,  // network/DNS/timeout/non-200/malformed JSON -> never delete rejoin.txt
    Live,               // HTTP 200 {"rejoinable": true}
    NotRejoinable,      // HTTP 200 {"rejoinable": false} -> authoritative stale key
};

struct RejoinProbeReply {
    RejoinProbeOutcome outcome{RejoinProbeOutcome::Indeterminate};
    bool transport_failed{false};  // true when HTTP status == 0 (unreachable/timeout/TLS/DNS failure)
};

struct RejoinProbeCandidate {
    RejoinEntry entry;
    ServerAddress server;
    HttpBaseUrl base_url;
    bool has_http_url{false};
};

struct RejoinCheckBatchResult {
    std::optional<RejoinOffer> live_offer;
    std::optional<RejoinOffer> indeterminate_fallback;
    std::vector<net::RejoinKey> stale_keys;
};

using RejoinProbeFn = std::function<RejoinProbeReply(const RejoinProbeCandidate&, const std::atomic<bool>&)>;

/// Derives the HTTP(S) origin for POST /rejoin-check from a parsed ServerAddress.
/// - wss://host[:port]/path -> https://host[:port]
/// - ws://loopback[:port]/path -> http://loopback[:port]
/// - plain TCP loopback -> uses `map_server_url_override` in dev builds when provided
/// - plain TCP non-loopback or missing override -> returns false (cannot HTTP-probe raw game port)
/// Enforces is_http_origin_allowed() and is_url_allowed_in_build().
bool derive_rejoin_check_base_url(const ServerAddress& server,
                                  const std::string& map_server_url_override,
                                  HttpBaseUrl& out,
                                  bool release_build = ants::RELEASE_BUILD);

/// Formats the compact JSON body for POST /rejoin-check (<= kMaxRejoinCheckRequestBytes).
/// Caller is responsible for wiping `out_json` via wipe_string() / ScopedStringWipe once sent.
bool format_rejoin_check_body(const std::string& room, const net::SeatKey& key, std::string& out_json);

/// Strictly classifies an HTTP response from POST /rejoin-check.
/// Only HTTP 200 with a JSON object containing boolean "rejoinable" is authoritative.
RejoinProbeOutcome parse_rejoin_check_response(int status_code, std::string_view body_text);

/// Executes one blocking-with-deadline POST /rejoin-check request (wiping secret material before return).
RejoinProbeReply probe_rejoin_once(const HttpBaseUrl& base,
                                   const std::string& room,
                                   const net::SeatKey& key,
                                   const std::atomic<bool>& cancel_flag,
                                   int timeout_ms = kDefaultRejoinCheckTimeoutMs);

/// Evaluates up to kMaxRejoinProbeCandidates entries (newest first) using `probe_fn`.
/// Stops at the first Live candidate, collects authoritative NotRejoinable entries in `stale_keys`,
/// records the first Indeterminate candidate as fallback without deleting it, and short-circuits
/// repeat transport failures to the same unreachable origin.
RejoinCheckBatchResult evaluate_rejoin_candidates(const std::vector<RejoinProbeCandidate>& candidates,
                                                  const RejoinProbeFn& probe_fn,
                                                  const std::atomic<bool>& cancel_flag);

/// Single lazily-started background worker verifying Start Menu rejoin offers without blocking UI frames.
class RejoinLivenessChecker {
public:
    RejoinLivenessChecker() = default;
    ~RejoinLivenessChecker();
    RejoinLivenessChecker(const RejoinLivenessChecker&) = delete;
    RejoinLivenessChecker& operator=(const RejoinLivenessChecker&) = delete;

    /// Queues a non-blocking check for `candidates`, cancelling any in-flight check immediately.
    /// If `custom_probe` is empty, uses default HTTP POST /rejoin-check via probe_rejoin_once().
    void start_check(std::vector<RejoinProbeCandidate> candidates, RejoinProbeFn custom_probe = {});

    /// Non-blockingly cancels any in-flight check and discards its result.
    void cancel();

    /// Stops the worker thread and joins it cleanly (call during shutdown before destroying RejoinStore).
    void stop();

    /// Non-blocking poll from the UI thread; returns true and populates `out` once the latest check finishes.
    bool take_completed(RejoinCheckBatchResult& out);

    /// True while a check for the latest generation is queued or running.
    bool pending() const;

private:
#if !defined(__EMSCRIPTEN__)
    struct Job {
        uint64_t generation{0};
        std::vector<RejoinProbeCandidate> candidates;
        RejoinProbeFn probe_fn;
        std::shared_ptr<std::atomic<bool>> cancel_flag;
    };

    void worker_loop();
#endif

    mutable std::mutex mu_;
    std::condition_variable cv_;
    uint64_t generation_{0};
    bool pending_{false};
    bool has_completed_{false};
    uint64_t completed_generation_{0};
    RejoinCheckBatchResult completed_{};
#if !defined(__EMSCRIPTEN__)
    bool stop_{false};
    bool has_job_{false};
    Job queued_job_{};
    std::shared_ptr<std::atomic<bool>> active_cancel_;
    std::thread worker_;
#endif
};

}  // namespace ants::app
