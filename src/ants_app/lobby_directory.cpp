// Background poller and slot-pool layout for GET /lobbies and GET /live.
#include "ants_app/lobby_directory.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <limits>
#include <random>
#include <unordered_set>
#include <utility>

#include "ants_app/start_menu.hpp"
#include "ants_net/name_rules.hpp"

#if !defined(__EMSCRIPTEN__)
#include "ants_net/tls.hpp"
#endif

namespace ants::app {

namespace {

constexpr int kMaxLobbySlot = 4096;  // upper cap for untrusted /lobbies and /live slot numbers (prevents OOM/freeze/signed overflow)

bool is_ascii_digit(char c) noexcept { return c >= '0' && c <= '9'; }

bool is_suffix_char(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

int parse_slot_digits(std::string_view digits) noexcept {
    if (digits.empty() || digits.size() > 6u || digits.front() == '0') return 0;
    int value = 0;
    for (const char c : digits) {
        if (!is_ascii_digit(c)) return 0;
        value = value * 10 + (c - '0');
    }
    return value >= 1 ? value : 0;
}

uint32_t default_random_u32() {
#if !defined(__EMSCRIPTEN__)
    uint8_t bytes[4] = {0, 0, 0, 0};
    bool ok_rnd = false;
    {
        std::lock_guard<std::mutex> lk(app_tls_mutex());
        ok_rnd = net::tls_random(bytes, sizeof(bytes));
    }
    if (ok_rnd) {
        return static_cast<uint32_t>(bytes[0]) |
               (static_cast<uint32_t>(bytes[1]) << 8u) |
               (static_cast<uint32_t>(bytes[2]) << 16u) |
               (static_cast<uint32_t>(bytes[3]) << 24u);
    }
#endif
    std::random_device rd;
    return rd();
}

int explicit_slot_of(int slot_field, std::string_view code) noexcept {
    int s = 0;
    if (slot_field >= 1) s = slot_field;
    else if (!code.empty()) s = parse_room_slot(code);
    return (s >= 1 && s <= kMaxLobbySlot) ? s : 0;
}

#if !defined(__EMSCRIPTEN__)
double random_jitter_unit() noexcept {
    try {
        const uint32_t raw = default_random_u32();
        return static_cast<double>(raw) / static_cast<double>(std::numeric_limits<uint32_t>::max());
    } catch (...) {
        return 0.5;
    }
}
#endif

}  // namespace

uint64_t lobby_directory_backoff_ms(uint32_t consecutive_failures, double jitter_unit) noexcept {
    static constexpr std::array<uint64_t, 5> kLadderMs = {{4000u, 8000u, 15000u, 30000u, 60000u}};
    const size_t idx = consecutive_failures > 0u
        ? std::min<size_t>(static_cast<size_t>(consecutive_failures - 1u), kLadderMs.size() - 1u)
        : 0u;
    const double base = static_cast<double>(kLadderMs[idx]);
    const double u = std::clamp(jitter_unit, 0.0, 1.0);
    const double factor = 0.75 + 0.50 * u;  // +/-25% jitter
    const uint64_t ms = static_cast<uint64_t>(std::llround(base * factor));
    return std::clamp<uint64_t>(ms, 1000u, 60000u);
}

LobbyPoolSizes compute_lobby_pool(int taken_count, int base_size, int step_size) noexcept {
    const int safe_base = base_size > 0 ? base_size : kDefaultLobbyBaseSize;
    const int safe_step = step_size > 0 ? step_size : kDefaultLobbyStepSize;
    const int safe_taken = taken_count > 0 ? taken_count : 0;
    const int total = safe_taken < safe_base
        ? safe_base
        : safe_base + (((safe_taken - safe_base) / safe_step) + 1) * safe_step;
    return LobbyPoolSizes{total, safe_taken, total - safe_taken};
}

int parse_room_slot(std::string_view code) noexcept {
    size_t a = 0u;
    size_t b = code.size();
    while (a < b && (code[a] == ' ' || code[a] == '\t' || code[a] == '\r' || code[a] == '\n')) ++a;
    while (b > a && (code[b - 1u] == ' ' || code[b - 1u] == '\t' || code[b - 1u] == '\r' || code[b - 1u] == '\n')) --b;
    if (a >= b || (b - a) > 64u) return 0;

    std::string lower;
    lower.reserve(b - a);
    for (size_t i = a; i < b; ++i) {
        const char ch = code[i];
        lower.push_back((ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch);
    }

    const std::string_view s(lower);
    if (s.compare(0u, 5u, "room-") == 0) {
        return parse_slot_digits(s.substr(5u));
    }
    if (s.compare(0u, 4u, "bot-") == 0) {
        return parse_slot_digits(s.substr(4u));
    }
    if (s.size() >= 4u && s[0] == 'p') {
        const size_t dash = s.find('-', 1u);
        if (dash == std::string_view::npos || dash <= 1u || dash + 1u >= s.size()) return 0;
        const int slot = parse_slot_digits(s.substr(1u, dash - 1u));
        if (slot <= 0) return 0;
        for (size_t i = dash + 1u; i < s.size(); ++i) {
            if (!is_suffix_char(s[i])) return 0;
        }
        return slot;
    }
    return 0;
}

std::string room_code_for_slot(int slot_number, bool is_private, const std::function<uint32_t()>& random_fn) {
    const int slot = slot_number >= 1 ? slot_number : 1;
    if (!is_private) {
        return "room-" + std::to_string(slot);
    }
    const std::string_view alpha(kRoomCodeAlphabet);
    const uint32_t alpha_len = static_cast<uint32_t>(alpha.size());
    std::string suffix;
    suffix.reserve(kRoomCodeChars);
    for (size_t i = 0u; i < kRoomCodeChars; ++i) {
        const uint32_t r = random_fn ? random_fn() : default_random_u32();
        suffix.push_back(alpha[static_cast<size_t>(r % alpha_len)]);
    }
    return "p" + std::to_string(slot) + "-" + suffix;
}

bool parse_lobbies_json(std::string_view json_text, std::vector<LobbyEntry>& out, std::string* error) {
    out.clear();
    AppJson root;
    if (!parse_app_json(json_text, root, error)) return false;
    if (!root.is_object()) {
        if (error != nullptr) *error = "Expected JSON object from /lobbies.";
        return false;
    }
    const AppJson& list = root.get("lobbies");
    if (!list.is_array()) {
        if (error != nullptr) *error = "Missing lobbies array from /lobbies.";
        return false;
    }
    out.reserve(list.size());
    for (size_t i = 0u; i < list.size(); ++i) {
        const AppJson& item = list.at(i);
        if (!item.is_object()) continue;
        LobbyEntry e;
        e.is_private = item.get("private").as_bool_or(false);
        if (!e.is_private) {
            e.code = item.get("code").as_string_or("");
            e.title = net::sanitize_room_title(item.get("title").as_string_or(""));
        }
        e.host = item.get("host").as_string_or("");
        e.map = item.get("map").as_string_or("");
        e.mode = item.get("mode").as_string_or("highest-score");
        e.fog = item.get("fog").as_bool_or(false);
        e.people = static_cast<int>(std::clamp<int64_t>(item.get("people").as_int_or(0), 0, 4));
        e.bots = static_cast<int>(std::clamp<int64_t>(item.get("bots").as_int_or(0), 0, 4));
        e.free_seats = static_cast<int>(std::clamp<int64_t>(item.get("free").as_int_or(0), 0, 4));
        e.size = static_cast<int>(std::clamp<int64_t>(item.get("size").as_int_or(4), 2, 4));
        e.age_seconds = static_cast<int>(std::clamp<int64_t>(item.get("age").as_int_or(0), 0, 86400LL * 365LL));
        const int64_t raw_slot = item.get("slot").as_int_or(0);
        e.slot = (raw_slot >= 1 && raw_slot <= kMaxLobbySlot) ? static_cast<int>(raw_slot) : 0;
        out.push_back(std::move(e));
    }
    return true;
}

bool parse_live_json(std::string_view json_text, std::vector<LiveMatchEntry>& out, std::string* error) {
    out.clear();
    AppJson root;
    if (!parse_app_json(json_text, root, error)) return false;
    if (!root.is_object()) {
        if (error != nullptr) *error = "Expected JSON object from /live.";
        return false;
    }
    const AppJson& list = root.get("live");
    if (!list.is_array()) {
        if (error != nullptr) *error = "Missing live array from /live.";
        return false;
    }
    out.reserve(list.size());
    for (size_t i = 0u; i < list.size(); ++i) {
        const AppJson& item = list.at(i);
        if (!item.is_object()) continue;
        LiveMatchEntry m;
        m.id = item.get("id").as_string_or("");
        m.map = item.get("map").as_string_or("");
        m.title = net::sanitize_room_title(item.get("title").as_string_or(""));
        m.mode = item.get("mode").as_string_or("highest-score");
        m.started = item.get("started").as_int_or(0);
        m.turns = item.get("turns").as_int_or(0);
        m.seconds = static_cast<int>(std::clamp<int64_t>(item.get("seconds").as_int_or(0), 0, 86400LL * 365LL));
        const int64_t raw_slot = item.get("slot").as_int_or(0);
        m.slot = (raw_slot >= 1 && raw_slot <= kMaxLobbySlot) ? static_cast<int>(raw_slot) : 0;
        const AppJson& players = item.get("players");
        if (players.is_array()) {
            m.players.reserve(players.size());
            for (size_t k = 0u; k < players.size(); ++k) m.players.push_back(players.at(k).as_string_or(""));
        }
        const AppJson& scores = item.get("scores");
        if (scores.is_array()) {
            m.scores.reserve(scores.size());
            for (size_t k = 0u; k < scores.size(); ++k) m.scores.push_back(static_cast<int>(scores.at(k).as_int_or(0)));
        }
        const AppJson& sides = item.get("sides");
        if (sides.is_array()) {
            m.sides.reserve(sides.size());
            for (size_t k = 0u; k < sides.size(); ++k) m.sides.push_back(static_cast<int>(sides.at(k).as_int_or(0)));
        }
        out.push_back(std::move(m));
    }
    return true;
}

LobbySlotLayout compute_slot_layout(const std::vector<LobbyEntry>& lobbies,
                                    const std::vector<LiveMatchEntry>& live,
                                    int base_size,
                                    int step_size) {
    const int safe_base = base_size > 0 ? base_size : kDefaultLobbyBaseSize;
    const int safe_step = step_size > 0 ? step_size : kDefaultLobbyStepSize;

    std::unordered_set<int> occupied;
    occupied.reserve(lobbies.size() + live.size() + 8u);

    auto claim_next_free = [&occupied]() -> int {
        int n = 1;
        while (occupied.find(n) != occupied.end()) ++n;
        occupied.insert(n);
        return n;
    };

    // First pass: anchor explicit server-assigned or code-encoded slots.
    std::vector<int> lobby_slots(lobbies.size(), 0);
    for (size_t i = 0u; i < lobbies.size(); ++i) {
        const int s = explicit_slot_of(lobbies[i].slot, lobbies[i].code);
        if (s >= 1 && occupied.find(s) == occupied.end()) {
            occupied.insert(s);
            lobby_slots[i] = s;
        }
    }
    std::vector<int> live_slots(live.size(), 0);
    for (size_t i = 0u; i < live.size(); ++i) {
        const int s = explicit_slot_of(live[i].slot, std::string_view{});
        if (s >= 1 && occupied.find(s) == occupied.end()) {
            occupied.insert(s);
            live_slots[i] = s;
        }
    }

    LobbySlotLayout layout;
    layout.lobbies.reserve(lobbies.size());
    for (size_t i = 0u; i < lobbies.size(); ++i) {
        LobbyEntry copy = lobbies[i];
        copy.slot = lobby_slots[i] > 0 ? lobby_slots[i] : claim_next_free();
        if (!copy.is_private) ++layout.open_public_count;
        layout.lobbies.push_back(std::move(copy));
    }
    layout.live.reserve(live.size());
    for (size_t i = 0u; i < live.size(); ++i) {
        LiveMatchEntry copy = live[i];
        copy.slot = live_slots[i] > 0 ? live_slots[i] : claim_next_free();
        layout.live.push_back(std::move(copy));
    }

    std::stable_sort(layout.lobbies.begin(), layout.lobbies.end(),
                     [](const LobbyEntry& a, const LobbyEntry& b) { return a.slot < b.slot; });
    std::stable_sort(layout.live.begin(), layout.live.end(),
                     [](const LiveMatchEntry& a, const LiveMatchEntry& b) { return a.slot < b.slot; });

    layout.taken_count = static_cast<int>(layout.lobbies.size() + layout.live.size());
    const LobbyPoolSizes base_pool = compute_lobby_pool(layout.taken_count, safe_base, safe_step);
    int max_occupied = 0;
    for (const int s : occupied) {
        if (s > max_occupied) max_occupied = s;
    }

    int total_slots = std::min(base_pool.total_slots, kMaxLobbySlot);
    if (max_occupied > total_slots) {
        const int64_t diff = static_cast<int64_t>(max_occupied) - static_cast<int64_t>(safe_base);
        const int64_t steps = (diff + static_cast<int64_t>(safe_step) - 1) / static_cast<int64_t>(safe_step);
        const int64_t grown = static_cast<int64_t>(safe_base) + steps * static_cast<int64_t>(safe_step);
        total_slots = static_cast<int>(std::clamp<int64_t>(grown, static_cast<int64_t>(max_occupied), static_cast<int64_t>(kMaxLobbySlot)));
    }
    layout.total_slots = total_slots;

    layout.empty_slot_numbers.reserve(static_cast<size_t>(std::max(0, total_slots - static_cast<int>(occupied.size()))));
    for (int n = 1; n <= total_slots; ++n) {
        if (occupied.find(n) == occupied.end()) {
            layout.empty_slot_numbers.push_back(n);
        }
    }
    layout.empty_slots = static_cast<int>(layout.empty_slot_numbers.size());

    layout.occupied_slots.assign(occupied.begin(), occupied.end());
    std::sort(layout.occupied_slots.begin(), layout.occupied_slots.end());

    int first_free = 1;
    while (occupied.find(first_free) != occupied.end()) ++first_free;
    layout.first_available_slot = first_free;

    return layout;
}

// ---- LobbyDirectory background poller ----

LobbyDirectory::~LobbyDirectory() { stop(); }

bool LobbyDirectory::start(const std::string& base_url, int poll_interval_ms) {
#if defined(__EMSCRIPTEN__)
    (void)base_url;
    (void)poll_interval_ms;
    return false;
#else
    HttpBaseUrl parsed;
    std::string why;
    if (!parse_http_base_url(base_url, parsed, why) || !is_http_origin_allowed(parsed) || !is_url_allowed_in_build(format_http_base_url(parsed))) {
        return false;
    }
    stop();
    {
        std::lock_guard<std::mutex> lk(mu_);
        base_ = std::move(parsed);
        poll_interval_ms_ = std::clamp(poll_interval_ms, 500, 60000);
        refresh_requested_ = false;
        was_offline_ = false;
        consecutive_failures_ = 0u;
        snapshot_ = LobbyDirectorySnapshot{};
        snapshot_.running = true;
        snapshot_.loading = true;
        snapshot_.layout = compute_slot_layout({}, {});
        stop_.store(false, std::memory_order_release);
    }
    worker_ = std::thread([this]() { worker_loop(); });
    return true;
#endif
}

void LobbyDirectory::stop() {
#if !defined(__EMSCRIPTEN__)
    stop_.store(true, std::memory_order_release);
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
#endif
    std::lock_guard<std::mutex> lk(mu_);
    snapshot_.running = false;
    snapshot_.loading = false;
}

void LobbyDirectory::refresh_now() {
#if !defined(__EMSCRIPTEN__)
    if (stop_.load(std::memory_order_acquire)) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        refresh_requested_ = true;
        consecutive_failures_ = 0u;
    }
    cv_.notify_all();
#endif
}

void LobbyDirectory::set_backoff_override_base_ms_for_test(uint64_t base_ms) {
#if !defined(__EMSCRIPTEN__)
    std::lock_guard<std::mutex> lk(mu_);
    backoff_override_base_ms_ = base_ms;
#else
    (void)base_ms;
#endif
}

LobbyDirectorySnapshot LobbyDirectory::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return snapshot_;
}

int LobbyDirectory::first_available_slot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return snapshot_.layout.first_available_slot;
}

int LobbyDirectory::open_public_count() const {
    std::lock_guard<std::mutex> lk(mu_);
    return snapshot_.layout.open_public_count;
}

bool LobbyDirectory::running() const noexcept {
    return !stop_.load(std::memory_order_acquire);
}

#if !defined(__EMSCRIPTEN__)
void LobbyDirectory::worker_loop() {
    while (!stop_.load(std::memory_order_acquire)) {
        poll_once();
        if (stop_.load(std::memory_order_acquire)) break;
        std::unique_lock<std::mutex> lk(mu_);
        uint64_t interval_ms = static_cast<uint64_t>(poll_interval_ms_);
        if (consecutive_failures_ > 0u) {
            if (backoff_override_base_ms_ > 0u) {
                static constexpr std::array<uint64_t, 5> kMult = {{1u, 2u, 4u, 8u, 15u}};
                const size_t idx = std::min<size_t>(static_cast<size_t>(consecutive_failures_ - 1u), kMult.size() - 1u);
                interval_ms = std::max<uint64_t>(10u, backoff_override_base_ms_ * kMult[idx]);
            } else {
                interval_ms = lobby_directory_backoff_ms(consecutive_failures_, random_jitter_unit());
            }
        }
        cv_.wait_for(lk, std::chrono::milliseconds(interval_ms), [this]() {
            return stop_.load(std::memory_order_acquire) || refresh_requested_;
        });
        refresh_requested_ = false;
    }
}

void LobbyDirectory::poll_once() {
    HttpBaseUrl base_copy;
    {
        std::lock_guard<std::mutex> lk(mu_);
        base_copy = base_;
        snapshot_.loading = true;
    }

    HttpRequest req_lobbies;
    req_lobbies.method = "GET";
    req_lobbies.path = base_copy.base_path + "/lobbies";
    req_lobbies.accept = "application/json";
    req_lobbies.timeout_ms = kRequestTimeoutMs;
    req_lobbies.require_tls_for_remote = true;

    const HttpResponse resp_lobbies = http_request_once(base_copy, req_lobbies, stop_);
    if (stop_.load(std::memory_order_acquire)) return;

    // Short-circuit GET /live when GET /lobbies already failed with a transport/timeout error
    // (avoids double 8s offline timeouts and cuts offline request load in half).
    HttpResponse resp_live;
    const bool lobbies_transport_failed = (!resp_lobbies.ok() && resp_lobbies.status_code == 0);
    if (!lobbies_transport_failed) {
        HttpRequest req_live;
        req_live.method = "GET";
        req_live.path = base_copy.base_path + "/live";
        req_live.accept = "application/json";
        req_live.timeout_ms = kRequestTimeoutMs;
        req_live.require_tls_for_remote = true;

        resp_live = http_request_once(base_copy, req_live, stop_);
        if (stop_.load(std::memory_order_acquire)) return;
    }

    std::vector<LobbyEntry> lobbies;
    std::vector<LiveMatchEntry> live;
    std::string err_lobbies;
    std::string err_live;
    const bool lobbies_ok = resp_lobbies.ok() && parse_lobbies_json(resp_lobbies.body_text(), lobbies, &err_lobbies);
    const bool live_ok = !lobbies_transport_failed && resp_live.ok() && parse_live_json(resp_live.body_text(), live, &err_live);

    std::lock_guard<std::mutex> lk(mu_);
    snapshot_.loading = false;
    snapshot_.loaded = true;
    ++snapshot_.generation;
    const bool had_failures = was_offline_ || (consecutive_failures_ > 0u);
    if (lobbies_ok || live_ok) {
        if (!lobbies_ok) lobbies = snapshot_.layout.lobbies;
        if (!live_ok) live = snapshot_.layout.live;
        snapshot_.layout = compute_slot_layout(lobbies, live);
        snapshot_.ok = lobbies_ok;
        snapshot_.error = lobbies_ok ? std::string() : (err_lobbies.empty() ? resp_lobbies.error : err_lobbies);
    } else {
        snapshot_.ok = false;
        snapshot_.error = !err_lobbies.empty() ? err_lobbies
                        : !resp_lobbies.error.empty() ? resp_lobbies.error
                        : !err_live.empty() ? err_live
                        : !resp_live.error.empty() ? resp_live.error
                        : std::string("Could not reach the lobby directory.");
    }
    if (snapshot_.ok) {
        was_offline_ = false;
        consecutive_failures_ = 0u;
        snapshot_.consecutive_failures = 0u;
        snapshot_.recovered_from_offline = had_failures;
    } else {
        was_offline_ = true;
        if (consecutive_failures_ < std::numeric_limits<uint32_t>::max() - 1u) {
            ++consecutive_failures_;
        }
        snapshot_.consecutive_failures = consecutive_failures_;
        snapshot_.recovered_from_offline = false;
    }
}
#endif

}  // namespace ants::app
