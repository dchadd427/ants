// Non-blocking Start Menu liveness verification for saved rejoin.txt offers via POST /rejoin-check.
#include "ants_app/rejoin_check.hpp"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace ants::app {

namespace {

constexpr size_t kMaxRejoinCheckResponseBytes = 4096u;

RejoinProbeReply default_http_probe(const RejoinProbeCandidate& cand, const std::atomic<bool>& cancel_flag) {
    if (!cand.has_http_url) {
        return RejoinProbeReply{RejoinProbeOutcome::Indeterminate, false};
    }
    return probe_rejoin_once(cand.base_url, cand.entry.room, cand.entry.key, cancel_flag);
}

}  // namespace

bool derive_rejoin_check_base_url(const ServerAddress& server,
                                  const std::string& map_server_url_override,
                                  HttpBaseUrl& out,
                                  bool release_build) {
    std::string raw;
    if (!server.tcp) {
        raw = derive_map_server_url(server_url(server));
    } else if (!release_build && !map_server_url_override.empty() && is_loopback_host(server.host)) {
        raw = map_server_url_override;
    } else {
        return false;
    }
    if (raw.empty()) return false;

    HttpBaseUrl parsed;
    std::string why;
    if (!parse_http_base_url(raw, parsed, why)) return false;
    if (!is_http_origin_allowed(parsed)) return false;
    if (!is_url_allowed_in_build(format_http_base_url(parsed), release_build)) return false;
    out = std::move(parsed);
    return true;
}

bool format_rejoin_check_body(const std::string& room, const net::SeatKey& key, std::string& out_json) {
    wipe_string(out_json);
    if (room.empty() || !net::valid_room_code(room) || net::key_is_zero(key)) return false;
    std::string hex = rejoin_key_hex(key);
    ScopedStringWipe wipe_hex{hex};
    std::string body;
    body.reserve(24u + room.size() + hex.size());
    body += "{\"room\":\"";
    body += room;
    body += "\",\"key\":\"";
    body += hex;
    body += "\"}";
    if (body.size() > kMaxRejoinCheckRequestBytes) {
        wipe_string(body);
        return false;
    }
    out_json = std::move(body);
    return true;
}

RejoinProbeOutcome parse_rejoin_check_response(int status_code, std::string_view body_text) {
    if (status_code != 200 || body_text.empty() || body_text.size() > kMaxRejoinCheckResponseBytes) {
        return RejoinProbeOutcome::Indeterminate;
    }
    AppJson root;
    if (!parse_app_json(body_text, root) || !root.is_object()) {
        return RejoinProbeOutcome::Indeterminate;
    }
    const AppJson* rejoinable = root.find("rejoinable");
    if (rejoinable == nullptr || !rejoinable->is_bool()) {
        return RejoinProbeOutcome::Indeterminate;
    }
    const AppJson* lobby = root.find("lobby");
    if (lobby != nullptr && lobby->as_bool_or(false)) {
        return RejoinProbeOutcome::NotRejoinable;
    }
    return rejoinable->as_bool_or(false) ? RejoinProbeOutcome::Live : RejoinProbeOutcome::NotRejoinable;
}

RejoinProbeReply probe_rejoin_once(const HttpBaseUrl& base,
                                   const std::string& room,
                                   const net::SeatKey& key,
                                   const std::atomic<bool>& cancel_flag,
                                   int timeout_ms) {
    RejoinProbeReply reply{};
    if (cancel_flag.load(std::memory_order_acquire)) return reply;

    HttpRequest req;
    req.method = "POST";
    req.path = base.base_path + "/rejoin-check";
    req.accept = "application/json";
    req.content_type = "application/json";
    req.timeout_ms = timeout_ms > 0 ? timeout_ms : kDefaultRejoinCheckTimeoutMs;
    req.max_body_bytes = kMaxRejoinCheckResponseBytes;
    req.require_tls_for_remote = true;
    req.read_error_body = false;

    ScopedStringWipe wipe_body{req.body};
    if (!format_rejoin_check_body(room, key, req.body)) {
        return reply;
    }

    const HttpResponse resp = http_request_once(base, req, cancel_flag);
    reply.transport_failed = (resp.status_code == 0);
    if (cancel_flag.load(std::memory_order_acquire)) {
        reply.outcome = RejoinProbeOutcome::Indeterminate;
        return reply;
    }
    reply.outcome = parse_rejoin_check_response(resp.status_code, resp.body_text());
    return reply;
}

RejoinCheckBatchResult evaluate_rejoin_candidates(const std::vector<RejoinProbeCandidate>& candidates,
                                                  const RejoinProbeFn& probe_fn,
                                                  const std::atomic<bool>& cancel_flag) {
    RejoinCheckBatchResult result{};
    const RejoinProbeFn& effective_probe = probe_fn ? probe_fn : RejoinProbeFn(default_http_probe);
    const size_t limit = std::min(candidates.size(), kMaxRejoinProbeCandidates);
    std::unordered_set<std::string> failed_origins;

    for (size_t i = 0u; i < limit; ++i) {
        if (cancel_flag.load(std::memory_order_acquire)) break;
        const RejoinProbeCandidate& cand = candidates[i];
        const std::string origin = cand.has_http_url ? format_http_base_url(cand.base_url) : std::string();
        if (!origin.empty() && failed_origins.find(origin) != failed_origins.end()) {
            if (!result.indeterminate_fallback.has_value()) {
                result.indeterminate_fallback = RejoinOffer{cand.entry.room, cand.entry.seat, cand.server};
            }
            continue;
        }

        const RejoinProbeReply reply = effective_probe(cand, cancel_flag);
        if (cancel_flag.load(std::memory_order_acquire)) break;

        if (reply.outcome == RejoinProbeOutcome::Live) {
            result.live_offer = RejoinOffer{cand.entry.room, cand.entry.seat, cand.server};
            result.indeterminate_fallback.reset();
            break;
        }
        if (reply.outcome == RejoinProbeOutcome::NotRejoinable) {
            net::RejoinKey stale{};
            stale.server = cand.entry.server;
            stale.room = cand.entry.room;
            stale.seat = cand.entry.seat;
            stale.key = cand.entry.key;
            result.stale_keys.push_back(std::move(stale));
            continue;
        }
        if (!result.indeterminate_fallback.has_value()) {
            result.indeterminate_fallback = RejoinOffer{cand.entry.room, cand.entry.seat, cand.server};
        }
        if (reply.transport_failed && !origin.empty()) {
            failed_origins.insert(origin);
        }
    }
    return result;
}

RejoinLivenessChecker::~RejoinLivenessChecker() {
    stop();
}

void RejoinLivenessChecker::start_check(std::vector<RejoinProbeCandidate> candidates, RejoinProbeFn custom_probe) {
#if defined(__EMSCRIPTEN__)
    (void)candidates;
    (void)custom_probe;
#else
    std::lock_guard<std::mutex> lk(mu_);
    if (stop_) return;
    if (active_cancel_) {
        active_cancel_->store(true, std::memory_order_release);
    }
    ++generation_;
    has_completed_ = false;
    completed_ = RejoinCheckBatchResult{};

    if (candidates.empty()) {
        pending_ = false;
        has_job_ = false;
        active_cancel_.reset();
        return;
    }

    auto flag = std::make_shared<std::atomic<bool>>(false);
    active_cancel_ = flag;
    queued_job_.generation = generation_;
    queued_job_.candidates = std::move(candidates);
    queued_job_.probe_fn = std::move(custom_probe);
    queued_job_.cancel_flag = std::move(flag);
    has_job_ = true;
    pending_ = true;

    if (!worker_.joinable()) {
        worker_ = std::thread([this]() { worker_loop(); });
    }
    cv_.notify_one();
#endif
}

void RejoinLivenessChecker::cancel() {
#if !defined(__EMSCRIPTEN__)
    std::lock_guard<std::mutex> lk(mu_);
    if (active_cancel_) {
        active_cancel_->store(true, std::memory_order_release);
        active_cancel_.reset();
    }
    ++generation_;
    pending_ = false;
    has_job_ = false;
    has_completed_ = false;
    completed_ = RejoinCheckBatchResult{};
#endif
}

void RejoinLivenessChecker::stop() {
#if !defined(__EMSCRIPTEN__)
    {
        std::lock_guard<std::mutex> lk(mu_);
        stop_ = true;
        if (active_cancel_) {
            active_cancel_->store(true, std::memory_order_release);
            active_cancel_.reset();
        }
        ++generation_;
        pending_ = false;
        has_job_ = false;
        has_completed_ = false;
        completed_ = RejoinCheckBatchResult{};
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
#endif
}

bool RejoinLivenessChecker::take_completed(RejoinCheckBatchResult& out) {
    std::lock_guard<std::mutex> lk(mu_);
    if (!has_completed_ || completed_generation_ != generation_) {
        return false;
    }
    out = std::move(completed_);
    completed_ = RejoinCheckBatchResult{};
    has_completed_ = false;
    return true;
}

bool RejoinLivenessChecker::pending() const {
    std::lock_guard<std::mutex> lk(mu_);
    return pending_;
}

#if !defined(__EMSCRIPTEN__)
void RejoinLivenessChecker::worker_loop() {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait(lk, [this]() { return stop_ || has_job_; });
            if (stop_) return;
            job = std::move(queued_job_);
            queued_job_ = Job{};
            has_job_ = false;
        }

        if (!job.cancel_flag || job.cancel_flag->load(std::memory_order_acquire)) {
            continue;
        }

        RejoinCheckBatchResult res = evaluate_rejoin_candidates(job.candidates, job.probe_fn, *job.cancel_flag);
        const bool cancelled = job.cancel_flag->load(std::memory_order_acquire);

        std::lock_guard<std::mutex> lk(mu_);
        if (stop_) return;
        if (!cancelled && job.generation == generation_) {
            completed_ = std::move(res);
            completed_generation_ = job.generation;
            has_completed_ = true;
            pending_ = false;
        }
    }
}
#endif

}  // namespace ants::app
