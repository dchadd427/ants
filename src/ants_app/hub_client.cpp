// Native Ants & Uncles Hub & Discord Auth client implementation.
#include "ants_app/hub_client.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <limits>
#include <random>
#include <utility>

#if defined(__has_include)
  #if __has_include(<SDL.h>)
    #include <SDL.h>
  #elif __has_include(<SDL2/SDL.h>)
    #include <SDL2/SDL.h>
  #endif
#else
  #include <SDL2/SDL.h>
#endif

#include "ants_app/start_menu.hpp"
#include "ants_net/address.hpp"
#include "ants_net/protocol.hpp"

#if !defined(__EMSCRIPTEN__)
#include "ants_net/tcp.hpp"
#include "ants_net/tls.hpp"
#include "ants_net/ws.hpp"
#include "ants_net/wss.hpp"
#endif

namespace ants::app {

namespace {

uint64_t steady_now_ms() noexcept {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::string trim_ws(std::string_view sv) {
    size_t a = 0u;
    size_t b = sv.size();
    while (a < b && (sv[a] == ' ' || sv[a] == '\t' || sv[a] == '\r' || sv[a] == '\n')) ++a;
    while (b > a && (sv[b - 1u] == ' ' || sv[b - 1u] == '\t' || sv[b - 1u] == '\r' || sv[b - 1u] == '\n')) --b;
    return std::string(sv.substr(a, b - a));
}

bool default_open_url(const std::string& url) {
    if (!is_safe_external_url(url)) return false;
#if !defined(__EMSCRIPTEN__) && SDL_VERSION_ATLEAST(2, 0, 14)
    return SDL_OpenURL(url.c_str()) == 0;
#else
    (void)url;
    return false;
#endif
}

bool valid_user_code(std::string_view code) noexcept {
    if (code.empty() || code.size() > 24u) return false;
    for (const char c : code) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
        if (!ok) return false;
    }
    return true;
}

constexpr const char* kProdHubOrigin = "https://beta.playants.org";
constexpr size_t kMaxHubPlainOutBytes = 4u * 1024u * 1024u;

#if !defined(__EMSCRIPTEN__)

double random_jitter_unit() noexcept {
    uint32_t raw = 0u;
    uint8_t bytes[4] = {0, 0, 0, 0};
    bool ok_rnd = false;
    { std::lock_guard<std::mutex> lk(app_tls_mutex()); ok_rnd = net::tls_random(bytes, sizeof(bytes)); }
    if (ok_rnd) {
        raw = static_cast<uint32_t>(bytes[0]) |
              (static_cast<uint32_t>(bytes[1]) << 8u) |
              (static_cast<uint32_t>(bytes[2]) << 16u) |
              (static_cast<uint32_t>(bytes[3]) << 24u);
    } else {
        try {
            std::random_device rd;
            raw = rd();
        } catch (...) {
            return 0.5;
        }
    }
    return static_cast<double>(raw) / static_cast<double>(std::numeric_limits<uint32_t>::max());
}

uint64_t compute_ws_retry_delay_ms(uint32_t attempt, const HubClient::WsTimings& timings) noexcept {
    if (timings.backoff_override_base_ms > 0u) {
        static constexpr std::array<uint64_t, 6> kMultipliers = {{1u, 2u, 4u, 8u, 15u, 30u}};
        const size_t idx = std::min<size_t>(static_cast<size_t>(attempt), kMultipliers.size() - 1u);
        return std::max<uint64_t>(10u, timings.backoff_override_base_ms * kMultipliers[idx]);
    }
    return hub_ws_backoff_ms(attempt, random_jitter_unit());
}

// Lightweight non-blocking RFC 6455 Text-frame WebSocket client over ants_net TcpStream + TlsClient.
class HubWsLink {
public:
    enum class State : uint8_t { Closed, Connecting, Open, Failed };
    ~HubWsLink() { close(); }

    bool connect(const HttpBaseUrl& base, const std::string& bearer_token) {
        close();
        base_ = base;
        bearer_token_ = bearer_token;
        primed_ = false;
        return open_transport();
    }

    void close() {
        if (state_ == State::Open) {
            const auto payload = net::ws_close_payload(net::kWsCloseNormal);
            (void)send_frame(net::WsOpcode::Close, payload.data(), payload.size());
            flush_out();
        }
        if (tls_) { std::lock_guard<std::mutex> lk(app_tls_mutex()); tls_->close(); tls_.reset(); }
        if (plain_) plain_->close();
        plain_.reset();
        plain_out_.clear();
        reply_.clear();
        parser_.reset();
        wipe_string(bearer_token_);
        state_ = State::Closed;
        stage_ = Stage::Done;
        started_ms_ = 0u;
        last_rx_ms_ = 0u;
    }

    State state() const noexcept { return state_; }
    uint64_t last_rx_ms() const noexcept { return last_rx_ms_; }

    bool send_text(std::string_view text) {
        if (state_ != State::Open || text.size() > kHubMaxWsFrameBytes) return false;
        return send_frame(net::WsOpcode::Text, reinterpret_cast<const uint8_t*>(text.data()), text.size());
    }

    bool send_ping() {
        if (state_ != State::Open) return false;
        return send_frame(net::WsOpcode::Ping, nullptr, 0u);
    }

    void pump(std::vector<std::string>& out_messages, uint64_t connect_timeout_ms, uint64_t liveness_timeout_ms) {
        if (state_ == State::Closed || state_ == State::Failed) return;
        const uint64_t now = steady_now_ms();
        if (state_ == State::Connecting && now >= started_ms_ && (now - started_ms_) > connect_timeout_ms) {
            fail();
            return;
        }
        if (stage_ == Stage::Transport) {
            if (tls_) {
                net::TlsClient::State st = net::TlsClient::State::Closed;
                net::TlsFailure fail_kind = net::TlsFailure::None;
                std::vector<std::string> chain;
                {
                    std::lock_guard<std::mutex> lk(app_tls_mutex());
                    st = tls_->advance();
                    if (st == net::TlsClient::State::Failed || st == net::TlsClient::State::Closed) {
                        fail_kind = tls_->failure();
                        if (!primed_ && fail_kind == net::TlsFailure::Untrusted) chain = tls_->presented_chain();
                    }
                }
                if (st == net::TlsClient::State::Open) {
                    if (!send_upgrade()) { fail(); return; }
                    stage_ = Stage::Upgrade;
                } else if (st == net::TlsClient::State::Failed || st == net::TlsClient::State::Closed) {
                    if (!primed_ && fail_kind == net::TlsFailure::Untrusted) {
                        primed_ = true;
                        if (!chain.empty() && net::prime_system_roots(chain)) {
                            { std::lock_guard<std::mutex> lk(app_tls_mutex()); net::reload_system_roots(); }
                            if (open_transport()) return;
                        }
                    }
                    fail();
                    return;
                }
                return;
            }
            if (plain_) {
                const auto st = plain_->state();
                if (st == net::TcpStream::State::Open) {
                    if (!send_upgrade()) {
                        fail();
                        return;
                    }
                    stage_ = Stage::Upgrade;
                } else if (st == net::TcpStream::State::Failed || st == net::TcpStream::State::Closed) {
                    fail();
                    return;
                }
                return;
            }
            fail();
            return;
        }

        flush_out();
        if (state_ == State::Failed || state_ == State::Closed) return;

        uint8_t buf[8192];
        for (int iter = 0; iter < 8; ++iter) {
            long n = -1L;
            if (tls_) { std::lock_guard<std::mutex> lk(app_tls_mutex()); n = tls_->read(buf, sizeof(buf)); }
            else if (plain_) { n = plain_->recv(buf, sizeof(buf)); }
            if (n > 0) {
                const size_t got = static_cast<size_t>(n);
                if (stage_ == Stage::Upgrade) {
                    reply_.append(reinterpret_cast<const char*>(buf), got);
                    const net::WssReply r = net::wss_parse_reply(reply_, key_b64_);
                    if (r.status == net::WssReply::Status::NeedMore) continue;
                    if (r.status == net::WssReply::Status::Refused) {
                        fail();
                        return;
                    }
                    const std::string leftover = reply_.substr(r.consumed);
                    reply_.clear();
                    stage_ = Stage::Frames;
                    state_ = State::Open;
                    last_rx_ms_ = steady_now_ms();
                    if (!leftover.empty()) {
                        parser_.feed(reinterpret_cast<const uint8_t*>(leftover.data()), leftover.size());
                        if (!drain_frames(out_messages)) return;
                    }
                } else if (stage_ == Stage::Frames) {
                    parser_.feed(buf, got);
                    if (!drain_frames(out_messages)) return;
                }
            } else if (n < 0) {
                fail();
                return;
            } else {
                break;
            }
        }
        flush_out();
        if (state_ == State::Open && liveness_timeout_ms > 0u) {
            const uint64_t rx_now = steady_now_ms();
            if (rx_now >= last_rx_ms_ && (rx_now - last_rx_ms_) > liveness_timeout_ms) {
                fail();
                return;
            }
        }
    }

private:
    enum class Stage : uint8_t { Transport, Upgrade, Frames, Done };

    bool open_transport() {
        if (tls_) { std::lock_guard<std::mutex> lk(app_tls_mutex()); tls_.reset(); }
        plain_.reset();
        plain_out_.clear();
        reply_.clear();
        parser_.reset();
        if (ants::RELEASE_BUILD) net::set_block_loopback_connects(true);
        std::string addr = net::resolve_host(base_.host);
        // Record connect-timeout baseline AFTER blocking DNS resolution so slow DNS cannot trip connect timeout.
        started_ms_ = steady_now_ms();
        last_rx_ms_ = 0u;
        if (ants::RELEASE_BUILD) {
            if (addr.empty() || net::is_loopback_host(addr)) {
                fail();
                return false;
            }
        } else if (addr.empty()) {
            addr = base_.host;
        }
        if (!base_.tls) {
            if (net::block_loopback_connects() || !net::is_strict_dev_loopback(base_.host) || !net::is_loopback_host(addr)) {
                fail();
                return false;
            }
        }
        auto stream = net::TcpStream::connect(addr, base_.port);
        if (!stream) {
            fail();
            return false;
        }
        if (base_.tls) {
            std::string why;
            { std::lock_guard<std::mutex> lk(app_tls_mutex()); tls_ = net::TlsClient::start(std::move(stream), base_.host, net::TlsTrust{}, why); }
            if (!tls_) {
                fail();
                return false;
            }
        } else {
            plain_ = std::move(stream);
        }
        state_ = State::Connecting;
        stage_ = Stage::Transport;
        return true;
    }

    bool send_upgrade() {
        uint8_t nonce[16];
        { std::lock_guard<std::mutex> lk(app_tls_mutex()); if (!net::tls_random(nonce, sizeof(nonce))) return false; }
        key_b64_ = net::ws_base64_encode(nonce, sizeof(nonce));
        std::string host_hdr = (base_.host.find(':') != std::string::npos) ? ("[" + base_.host + "]") : base_.host;
        const uint16_t def_port = base_.tls ? uint16_t{443} : uint16_t{80};
        if (base_.port != def_port) host_hdr += ":" + std::to_string(base_.port);
        const std::string target = base_.base_path + "/hub/ws";
        std::string req =
            "GET " + target + " HTTP/1.1\r\n"
            "Host: " + host_hdr + "\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Key: " + key_b64_ + "\r\n"
            "Sec-WebSocket-Version: 13\r\n";
        ScopedStringWipe req_guard{req};
        if (is_valid_hub_session_token(bearer_token_)) {
            req += "Authorization: Bearer " + bearer_token_ + "\r\n";
        }
        req += "\r\n";
        return write_raw(reinterpret_cast<const uint8_t*>(req.data()), req.size());
    }

    bool send_frame(net::WsOpcode opcode, const uint8_t* payload, size_t size) {
        std::array<uint8_t, 4> mask{};
        { std::lock_guard<std::mutex> lk(app_tls_mutex()); if (!net::tls_random(mask.data(), mask.size())) return false; }
        const std::vector<uint8_t> frame = net::ws_encode_frame(opcode, payload, size, true, &mask);
        return write_raw(frame.data(), frame.size());
    }

    bool write_raw(const uint8_t* data, size_t size) {
        if (size == 0u) return true;
        if (tls_) {
            long n = -1L;
            net::TlsClient::State st = net::TlsClient::State::Closed;
            {
                std::lock_guard<std::mutex> lk(app_tls_mutex());
                n = tls_->write(data, size);
                if (n >= 0) { tls_->flush(); st = tls_->state(); }
            }
            if (n < 0 || st == net::TlsClient::State::Failed || st == net::TlsClient::State::Closed) { fail(); return false; }
            return true;
        }
        if (plain_) {
            if (size > kMaxHubPlainOutBytes || plain_out_.size() > kMaxHubPlainOutBytes - size) {
                fail();
                return false;
            }
            plain_out_.insert(plain_out_.end(), data, data + size);
            flush_out();
            return state_ != State::Failed;
        }
        return false;
    }

    void flush_out() {
        if (tls_) {
            net::TlsClient::State st = net::TlsClient::State::Open;
            { std::lock_guard<std::mutex> lk(app_tls_mutex()); tls_->flush(); st = tls_->state(); }
            if (st == net::TlsClient::State::Failed || st == net::TlsClient::State::Closed) fail();
            return;
        }
        if (plain_ && !plain_out_.empty()) {
            const long n = plain_->send(plain_out_.data(), plain_out_.size());
            if (n > 0) {
                plain_out_.erase(plain_out_.begin(), plain_out_.begin() + static_cast<std::ptrdiff_t>(n));
            } else if (n < 0) {
                fail();
            }
        }
    }

    bool drain_frames(std::vector<std::string>& out_messages) {
        while (true) {
            HubTextFrameParser::Event ev = parser_.next();
            switch (ev.type) {
                case HubTextFrameParser::EventType::NeedMore:
                    return true;
                case HubTextFrameParser::EventType::Text:
                    last_rx_ms_ = steady_now_ms();
                    out_messages.push_back(std::move(ev.text));
                    break;
                case HubTextFrameParser::EventType::Ping:
                    last_rx_ms_ = steady_now_ms();
                    if (!send_frame(net::WsOpcode::Pong, ev.payload.data(), ev.payload.size())) {
                        return false;
                    }
                    break;
                case HubTextFrameParser::EventType::Pong:
                    last_rx_ms_ = steady_now_ms();
                    break;
                case HubTextFrameParser::EventType::Close:
                    (void)send_frame(net::WsOpcode::Close, ev.payload.data(), std::min<size_t>(ev.payload.size(), 2u));
                    flush_out();
                    fail();
                    return false;
                case HubTextFrameParser::EventType::Error:
                    fail();
                    return false;
            }
        }
    }

    void fail() {
        if (tls_) { std::lock_guard<std::mutex> lk(app_tls_mutex()); tls_->close(); tls_.reset(); }
        if (plain_) plain_->close();
        plain_.reset();
        wipe_bytes(plain_out_);
        wipe_string(bearer_token_);
        state_ = State::Failed;
        stage_ = Stage::Done;
    }

    HttpBaseUrl base_{};
    std::string bearer_token_;
    std::unique_ptr<net::TlsClient> tls_;
    std::unique_ptr<net::TcpStream> plain_;
    std::vector<uint8_t> plain_out_;
    std::string key_b64_;
    std::string reply_;
    HubTextFrameParser parser_;
    State state_{State::Closed};
    Stage stage_{Stage::Done};
    bool primed_{false};
    uint64_t started_ms_{0u};
    uint64_t last_rx_ms_{0u};
};
#endif

}  // namespace

// ---- HubClient ----

HubClient::HubClient() : url_opener_(default_open_url) {}

HubClient::~HubClient() {
    stop();
    wipe_string(session_token_);
    wipe_string(poll_token_);
    wipe_string(snapshot_.play_pass.pass);
}

void HubClient::set_ws_timings_for_test(const WsTimings& timings) {
#if !defined(__EMSCRIPTEN__)
    std::lock_guard<std::mutex> lk(mu_);
    ws_timings_ = timings;
#else
    (void)timings;
#endif
}

uint64_t HubClient::worker_iterations_for_test() const noexcept {
#if !defined(__EMSCRIPTEN__)
    return worker_iterations_.load(std::memory_order_acquire);
#else
    return 0u;
#endif
}

void HubClient::set_token_store_path(std::string path) {
    std::lock_guard<std::mutex> lk(mu_);
    token_store_path_ = std::move(path);
    use_os_keyring_ = token_store_path_.empty();
}

void HubClient::set_url_opener(std::function<bool(const std::string&)> opener) {
    std::lock_guard<std::mutex> lk(mu_);
    url_opener_ = opener ? std::move(opener) : std::function<bool(const std::string&)>(default_open_url);
}

bool HubClient::start(const std::string& base_url) {
#if defined(__EMSCRIPTEN__)
    (void)base_url;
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
        origin_key_ = hub_origin_key(base_);
        const std::string legacy_default_path = default_hub_token_store_path();
        if (token_store_path_.empty()) {
            active_store_path_ = hub_token_store_path_for_origin(legacy_default_path, base_);
        } else {
            active_store_path_ = token_store_path_;
        }
        wipe_string(session_token_);
        std::string loaded;
        ScopedStringWipe loaded_guard{loaded};
        bool found = false;
        if (use_os_keyring_ && detail::hub_os_keyring_load(origin_key_, loaded)) found = true;
        bool was_legacy = false;
        if (!found && hub_token_store_load_for_origin(active_store_path_, origin_key_, loaded, nullptr, &was_legacy)) {
            found = true;
            if (was_legacy) {
                (void)hub_token_store_save_for_origin(active_store_path_, origin_key_, loaded);
            }
        }
        // Seamless one-time migration of legacy unscoped hub_session.dat strictly for https://beta.playants.org.
        if (!found && origin_key_ == kProdHubOrigin && token_store_path_.empty() &&
            !legacy_default_path.empty() && legacy_default_path != active_store_path_) {
            if (hub_token_store_load_for_origin(legacy_default_path, origin_key_, loaded, nullptr, &was_legacy)) {
                found = true;
                bool migrated = use_os_keyring_ && detail::hub_os_keyring_save(origin_key_, loaded);
                if (!migrated) migrated = hub_token_store_save_for_origin(active_store_path_, origin_key_, loaded);
                if (migrated) (void)hub_token_store_clear(legacy_default_path);
            }
        }
        if (found) {
            session_token_ = std::move(loaded);
        }
        snapshot_ = HubSnapshot{};
        snapshot_.running = true;
        cmd_start_login_ = false;
        cmd_cancel_login_ = false;
        cmd_logout_ = false;
        cmd_refresh_me_ = !session_token_.empty();
        cmd_force_reconnect_ws_ = false;
        cmd_wake_reconnect_ws_ = false;
        last_reconnect_now_ms_ = 0u;
        worker_iterations_.store(0u, std::memory_order_release);
        out_ws_queue_.clear();
        presence_dirty_ = has_presence_;
        color_room_sync_dirty_ = !color_room_.empty();
        room_colors_dirty_ = false;
        stop_.store(false, std::memory_order_release);
    }
    worker_ = std::thread([this]() { worker_loop(); });
    return true;
#endif
}

void HubClient::stop() {
#if !defined(__EMSCRIPTEN__)
    stop_.store(true, std::memory_order_release);
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
#endif
    std::lock_guard<std::mutex> lk(mu_);
    snapshot_.running = false;
    snapshot_.ws_status = HubWsStatus::Disconnected;
    snapshot_.online_count = 0;
    snapshot_.players.clear();
    snapshot_.next_retry_steady_ms = 0u;
}

bool HubClient::start_discord_login() {
#if defined(__EMSCRIPTEN__)
    return false;
#else
    if (stop_.load(std::memory_order_acquire)) return false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        cmd_start_login_ = true;
        cmd_cancel_login_ = false;
        snapshot_.login.status = HubLoginStatus::Starting;
        snapshot_.login.login_url.clear();
        snapshot_.login.user_code.clear();
        snapshot_.login.error.clear();
        ++snapshot_.state_generation;
    }
    cv_.notify_all();
    return true;
#endif
}

bool HubClient::reopen_login_browser() {
    std::string url;
    HttpBaseUrl base_copy;
    std::function<bool(const std::string&)> opener;
    {
        std::lock_guard<std::mutex> lk(mu_);
        url = snapshot_.login.login_url;
        base_copy = base_;
        opener = url_opener_;
    }
    if (url.empty() || !is_valid_hub_login_url(url, base_copy) || !opener) return false;
    return opener(url);
}

void HubClient::cancel_discord_login() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        cmd_start_login_ = false;
        cmd_cancel_login_ = true;
        snapshot_.login.status = HubLoginStatus::Cancelled;
        snapshot_.login.login_url.clear();
        snapshot_.login.user_code.clear();
        snapshot_.login.error.clear();
        ++snapshot_.state_generation;
    }
    cv_.notify_all();
}

void HubClient::logout() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        cmd_logout_ = true;
        cmd_start_login_ = false;
        cmd_cancel_login_ = true;
    }
    cv_.notify_all();
}

void HubClient::refresh_play_pass_now() {
    if (stop_.load(std::memory_order_acquire)) return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        cmd_refresh_me_ = true;
    }
    cv_.notify_all();
}

void HubClient::reconnect_now() {
#if !defined(__EMSCRIPTEN__)
    if (stop_.load(std::memory_order_acquire)) return;
    const uint64_t now = steady_now_ms();
    bool notify = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        const uint64_t gap = ws_timings_.min_wake_gap_ms;
        if (last_reconnect_now_ms_ == 0u || now < last_reconnect_now_ms_ || (now - last_reconnect_now_ms_) >= gap) {
            last_reconnect_now_ms_ = now;
            cmd_wake_reconnect_ws_ = true;
            notify = true;
        }
    }
    if (notify) cv_.notify_all();
#endif
}

HubChatSendResult HubClient::send_chat(const std::string& text) {
    HubChatSendResult res;
    std::string clean = trim_ws(text);
    if (clean.empty()) {
        res.error = "Cannot send an empty message.";
        return res;
    }
    if (clean.size() > kHubMaxMessageChars) {
        res.error = map_hub_error_code("long");
        return res;
    }
    if (!detail::hub_valid_utf8(clean)) {
        res.error = "Message contains invalid characters.";
        return res;
    }

    const uint64_t now = steady_now_ms();
    std::lock_guard<std::mutex> lk(mu_);
    if (!snapshot_.account.signed_in || !is_valid_hub_session_token(session_token_)) {
        res.error = map_hub_error_code("login");
        return res;
    }
    if (snapshot_.ws_status == HubWsStatus::Disconnected) {
        res.error = "Reconnecting to Ants & Uncles Lobby...";
        return res;
    }
    if (now < snapshot_.rate_limit_until_ms) {
        res.retry_after_ms = static_cast<uint32_t>(std::min<uint64_t>(snapshot_.rate_limit_until_ms - now, 60000u));
        res.error = map_hub_error_code("rate");
        return res;
    }
    // Local soft rate limiter matching Hub server limits (burst 10, 2/s refill, 30s duplicate guard).
    if (chat_last_refill_ms_ == 0u) {
        chat_last_refill_ms_ = now;
        chat_tokens_milli_ = 10000u;
    } else {
        const uint64_t dt = std::min<uint64_t>(now - chat_last_refill_ms_, 60000u);
        chat_last_refill_ms_ = now;
        chat_tokens_milli_ = static_cast<uint32_t>(std::min<uint64_t>(10000u, static_cast<uint64_t>(chat_tokens_milli_) + dt * 2u));
    }
    if (!chat_last_text_.empty() && chat_last_text_ == clean && (now - chat_last_text_ms_) < 30000u) {
        res.retry_after_ms = static_cast<uint32_t>(30000u - (now - chat_last_text_ms_));
        res.error = "Please avoid repeating the same message.";
        return res;
    }
    if (chat_tokens_milli_ < 1000u) {
        const uint32_t wait_ms = (1000u - chat_tokens_milli_ + 1u) / 2u;
        res.retry_after_ms = std::max<uint32_t>(wait_ms, 500u);
        snapshot_.rate_limit_until_ms = now + res.retry_after_ms;
        snapshot_.last_error_code = "rate";
        snapshot_.last_error = map_hub_error_code("rate");
        ++snapshot_.state_generation;
        res.error = snapshot_.last_error;
        return res;
    }

    chat_tokens_milli_ -= 1000u;
    chat_last_text_ = clean;
    chat_last_text_ms_ = now;
    out_ws_queue_.push_back(hub_encode_say_json(clean));
    if (out_ws_queue_.size() > 32u) out_ws_queue_.pop_front();
    res.queued = true;
    cv_.notify_all();
    return res;
}

void HubClient::send_presence(const HubPresence& presence) {
    HubPresence clean = presence;
    clean.at = detail::hub_normalize_presence_at(presence.at);
    bool should_wake = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (has_presence_ && presence_ == clean) return;
        has_presence_ = true;
        presence_ = std::move(clean);
        presence_dirty_ = true;
        should_wake = (snapshot_.ws_status == HubWsStatus::Connected);
    }
    if (should_wake) cv_.notify_all();
}

void HubClient::send_room_colors_sync(const std::string& room) {
    const std::string clean = detail::hub_sanitize_room_code(room);
    bool should_wake = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (clean == color_room_ && !color_room_sync_dirty_) return;
        color_room_ = clean;
        pending_room_colors_ = CustomTeamColors{};
        room_colors_dirty_ = false;
        snapshot_.room_colors_room.clear();
        snapshot_.room_colors = CustomTeamColors{};
        color_room_sync_dirty_ = true;
        should_wake = (snapshot_.ws_status == HubWsStatus::Connected);
    }
    if (should_wake) cv_.notify_all();
}

void HubClient::send_room_colors(const std::string& room, const CustomTeamColors& colors) {
    const std::string clean = detail::hub_sanitize_room_code(room);
    if (clean.empty()) return;
    bool should_wake = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        color_room_ = clean;
        pending_room_colors_ = colors;
        if (snapshot_.account.signed_in && is_valid_hub_session_token(session_token_)) {
            room_colors_dirty_ = true;
            should_wake = (snapshot_.ws_status == HubWsStatus::Connected);
        }
    }
    if (should_wake) cv_.notify_all();
}

HubSnapshot HubClient::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return snapshot_;
}

HubPlayPass HubClient::play_pass() const {
    std::lock_guard<std::mutex> lk(mu_);
    return snapshot_.play_pass;
}

std::string HubClient::origin_url() const {
    std::lock_guard<std::mutex> lk(mu_);
    return origin_key_;
}

bool HubClient::signed_in() const {
    std::lock_guard<std::mutex> lk(mu_);
    return snapshot_.account.signed_in;
}

bool HubClient::running() const noexcept {
    return !stop_.load(std::memory_order_acquire);
}

#if !defined(__EMSCRIPTEN__)

void HubClient::cancel_login_locked(HubLoginStatus final_status, const std::string& err) {
    wipe_string(poll_token_);
    login_expires_steady_ms_ = 0u;
    next_poll_steady_ms_ = 0u;
    snapshot_.login.status = final_status;
    snapshot_.login.error = err;
    if (final_status != HubLoginStatus::WaitingBrowser && final_status != HubLoginStatus::Polling) {
        snapshot_.login.login_url.clear();
        snapshot_.login.user_code.clear();
    }
    ++snapshot_.state_generation;
}

void HubClient::do_refresh_me() {
    HttpBaseUrl base_copy;
    std::string origin_copy;
    std::string token;
    ScopedStringWipe token_guard{token};
    std::string store_path;
    bool use_keyring = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        base_copy = base_;
        origin_copy = origin_key_;
        token = session_token_;
        store_path = active_store_path_;
        use_keyring = use_os_keyring_;
        cmd_refresh_me_ = false;
    }
    if (!is_valid_hub_session_token(token)) {
        return;
    }
    HttpRequest req;
    ScopedStringWipe req_tok_guard{req.bearer_token};
    req.method = "GET";
    req.path = base_copy.base_path + "/hub/desktop/me";
    req.accept = "application/json";
    req.bearer_token = token;
    req.timeout_ms = 10000;
    req.require_tls_for_remote = true;
    HttpResponse resp = http_request_once(base_copy, req, stop_);
    ScopedBytesWipe resp_guard{resp.body};
    if (stop_.load(std::memory_order_acquire)) return;

    std::lock_guard<std::mutex> lk(mu_);
    if (origin_key_ != origin_copy) return;  // origin switched while in-flight: never wipe another origin's store
    if (resp.status_code == 401 || resp.status_code == 403) {
        wipe_string(session_token_);
        wipe_string(snapshot_.play_pass.pass);
        if (use_keyring) detail::hub_os_keyring_clear(origin_copy);
        hub_token_store_clear(store_path);
        snapshot_.account = HubAccount{};
        snapshot_.play_pass = HubPlayPass{};
        cmd_force_reconnect_ws_ = true;
        ++snapshot_.state_generation;
        return;
    }
    if (resp.ok()) {
        HubAccount acc;
        HubPlayPass pass;
        if (hub_parse_me_json(resp.body_text(), acc, pass)) {
            if (acc.signed_in) {
                if (pass.valid()) pass.origin = origin_copy;
                snapshot_.account = std::move(acc);
                wipe_string(snapshot_.play_pass.pass);
                snapshot_.play_pass = std::move(pass);
                ++snapshot_.state_generation;
            }
        }
    }
    next_me_refresh_steady_ms_ = steady_now_ms() + static_cast<uint64_t>(kMeRefreshIntervalMs);
}

void HubClient::do_logout() {
    HttpBaseUrl base_copy;
    std::string origin_copy;
    std::string token;
    ScopedStringWipe token_guard{token};
    std::string store_path;
    bool use_keyring = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        base_copy = base_;
        origin_copy = origin_key_;
        token = session_token_;
        store_path = active_store_path_;
        use_keyring = use_os_keyring_;
        wipe_string(session_token_);
        wipe_string(snapshot_.play_pass.pass);
        cmd_logout_ = false;
        snapshot_.account = HubAccount{};
        snapshot_.play_pass = HubPlayPass{};
        cancel_login_locked(HubLoginStatus::Idle, std::string());
        cmd_force_reconnect_ws_ = true;
        ++snapshot_.state_generation;
    }
    if (use_keyring) detail::hub_os_keyring_clear(origin_copy);
    hub_token_store_clear(store_path);
    if (is_valid_hub_session_token(token)) {
        HttpRequest req;
        ScopedStringWipe req_tok_guard{req.bearer_token};
        req.method = "POST";
        req.path = base_copy.base_path + "/hub/desktop/logout";
        req.accept = "application/json";
        req.bearer_token = token;
        req.body.clear();  // Empty body => Content-Length: 0 (required by hub/login.py desktop_logout)
        req.timeout_ms = 8000;
        req.require_tls_for_remote = true;
        (void)http_request_once(base_copy, req, stop_);
    }
}

void HubClient::do_start_login() {
    HttpBaseUrl base_copy;
    std::function<bool(const std::string&)> opener;
    {
        std::lock_guard<std::mutex> lk(mu_);
        base_copy = base_;
        opener = url_opener_;
        cmd_start_login_ = false;
    }
    HttpRequest req;
    req.method = "POST";
    req.path = base_copy.base_path + "/hub/desktop/start";
    req.accept = "application/json";
    req.content_type = "application/json";
    req.body = "{}";
    req.timeout_ms = 10000;
    req.require_tls_for_remote = true;

    HttpResponse resp = http_request_once(base_copy, req, stop_);
    ScopedBytesWipe resp_guard{resp.body};
    if (stop_.load(std::memory_order_acquire)) return;

    AppJson root;
    if (!resp.ok() || !parse_app_json(resp.body_text(), root) || !root.is_object()) {
        std::lock_guard<std::mutex> lk(mu_);
        cancel_login_locked(HubLoginStatus::Failed, resp.error.empty() ? "Could not start Discord sign-in." : resp.error);
        return;
    }
    const std::string login_url = root.get("login_url").as_string_or("");
    std::string ptok = root.get("poll_token").as_string_or("");
    ScopedStringWipe ptok_guard{ptok};
    const std::string raw_ucode = root.get("user_code").as_string_or("");
    const std::string ucode = valid_user_code(raw_ucode) ? raw_ucode : std::string();
    const int64_t expires_in = std::clamp<int64_t>(root.get("expires_in").as_int_or(300), 1, 600);
    if (ptok.empty() || !is_valid_hub_login_url(login_url, base_copy)) {
        std::lock_guard<std::mutex> lk(mu_);
        cancel_login_locked(HubLoginStatus::Failed, "Server returned an invalid sign-in URL.");
        return;
    }

    const bool opened = opener ? opener(login_url) : false;
    const uint64_t now = steady_now_ms();
    std::lock_guard<std::mutex> lk(mu_);
    if (cmd_cancel_login_) {
        cmd_cancel_login_ = false;
        cancel_login_locked(HubLoginStatus::Cancelled, std::string());
        return;
    }
    wipe_string(poll_token_);
    poll_token_ = std::move(ptok);
    login_expires_steady_ms_ = now + static_cast<uint64_t>(expires_in) * 1000u;
    next_poll_steady_ms_ = now + static_cast<uint64_t>(kDesktopPollIntervalMs);
    snapshot_.login.status = HubLoginStatus::WaitingBrowser;
    snapshot_.login.login_url = login_url;
    snapshot_.login.user_code = ucode;
    snapshot_.login.error = opened ? std::string() : "Could not open browser automatically — click Reopen Browser.";
    ++snapshot_.state_generation;
}

void HubClient::do_poll_login() {
    HttpBaseUrl base_copy;
    std::string origin_copy;
    std::string ptok;
    ScopedStringWipe ptok_guard{ptok};
    std::string store_path;
    bool use_keyring = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        base_copy = base_;
        origin_copy = origin_key_;
        ptok = poll_token_;
        store_path = active_store_path_;
        use_keyring = use_os_keyring_;
    }
    if (ptok.empty()) return;

    HttpRequest req;
    ScopedStringWipe req_body_guard{req.body};
    {
        AppJson body = AppJson::make_object();
        body.set("poll_token", AppJson::make_string(ptok));
        req.body = to_app_json(body);
    }
    wipe_string(ptok);

    req.method = "POST";
    req.path = base_copy.base_path + "/hub/desktop/poll";
    req.accept = "application/json";
    req.content_type = "application/json";
    req.timeout_ms = 10000;
    req.require_tls_for_remote = true;

    HttpResponse resp = http_request_once(base_copy, req, stop_);
    ScopedBytesWipe resp_guard{resp.body};
    wipe_string(req.body);
    if (stop_.load(std::memory_order_acquire)) return;

    const uint64_t now = steady_now_ms();
    if (resp.status_code == 404 || resp.status_code == 410) {
        std::lock_guard<std::mutex> lk(mu_);
        cancel_login_locked(HubLoginStatus::Failed, "Discord sign-in expired. Try again.");
        return;
    }
    if (resp.status_code == 400 || resp.status_code == 403 || resp.status_code == 415) {
        std::lock_guard<std::mutex> lk(mu_);
        const std::string detail = (resp.status_code == 403)
            ? "Discord sign-in could not be verified from this network address. Try again."
            : ("Discord sign-in failed (HTTP " + std::to_string(resp.status_code) + "). Try again.");
        cancel_login_locked(HubLoginStatus::Failed, detail);
        return;
    }
    if (!resp.ok()) {
        std::lock_guard<std::mutex> lk(mu_);
        if (login_expires_steady_ms_ > 0u && now >= login_expires_steady_ms_) {
            cancel_login_locked(HubLoginStatus::Failed, "Discord sign-in timed out. Try again.");
        } else {
            next_poll_steady_ms_ = now + static_cast<uint64_t>(kDesktopPollIntervalMs);
        }
        return;
    }

    AppJson root;
    if (!parse_app_json(resp.body_text(), root) || !root.is_object()) {
        std::lock_guard<std::mutex> lk(mu_);
        if (login_expires_steady_ms_ > 0u && now >= login_expires_steady_ms_) {
            cancel_login_locked(HubLoginStatus::Failed, "Discord sign-in timed out. Try again.");
        } else {
            next_poll_steady_ms_ = now + static_cast<uint64_t>(kDesktopPollIntervalMs);
        }
        return;
    }
    if (!root.get("done").as_bool_or(false)) {
        std::lock_guard<std::mutex> lk(mu_);
        if (login_expires_steady_ms_ > 0u && now >= login_expires_steady_ms_) {
            cancel_login_locked(HubLoginStatus::Failed, "Discord sign-in timed out. Try again.");
        } else {
            if (snapshot_.login.status != HubLoginStatus::Polling) {
                snapshot_.login.status = HubLoginStatus::Polling;
                ++snapshot_.state_generation;
            }
            next_poll_steady_ms_ = now + static_cast<uint64_t>(kDesktopPollIntervalMs);
        }
        return;
    }

    std::string token = root.get("token").as_string_or("");
    ScopedStringWipe token_guard{token};
    if (!is_valid_hub_session_token(token)) {
        std::lock_guard<std::mutex> lk(mu_);
        cancel_login_locked(HubLoginStatus::Failed, "Server returned an invalid session token.");
        return;
    }

    HubAccount acc;
    HubPlayPass pass;
    hub_parse_me_json(resp.body_text(), acc, pass);
    if (pass.valid()) pass.origin = origin_copy;

    bool saved = use_keyring && detail::hub_os_keyring_save(origin_copy, token);
    if (!saved) {
        std::string save_err;
        (void)hub_token_store_save_for_origin(store_path, origin_copy, token, &save_err);
    }

    std::lock_guard<std::mutex> lk(mu_);
    if (origin_key_ != origin_copy) return;
    wipe_string(session_token_);
    session_token_ = std::move(token);
    if (acc.signed_in) snapshot_.account = std::move(acc);
    if (pass.valid()) {
        wipe_string(snapshot_.play_pass.pass);
        snapshot_.play_pass = std::move(pass);
    }
    cancel_login_locked(HubLoginStatus::Completed, std::string());
    next_me_refresh_steady_ms_ = now + static_cast<uint64_t>(kMeRefreshIntervalMs);
    cmd_force_reconnect_ws_ = true;
    ++snapshot_.state_generation;
}

void HubClient::worker_loop() {
    HubWsLink ws;
    uint32_t backoff_attempt = 0u;
    uint64_t next_ws_attempt_ms = 0u;
    uint64_t next_ping_ms = 0u;
    bool saw_welcome = false;
    uint64_t welcome_ms = 0u;

    auto schedule_disconnect = [&](uint64_t now_ms) {
        saw_welcome = false;
        welcome_ms = 0u;
        WsTimings timings_copy{};
        {
            std::lock_guard<std::mutex> lk(mu_);
            timings_copy = ws_timings_;
        }
        const uint64_t delay = compute_ws_retry_delay_ms(backoff_attempt, timings_copy);
        if (backoff_attempt < std::numeric_limits<uint32_t>::max() - 1u) {
            ++backoff_attempt;
        }
        next_ws_attempt_ms = now_ms + delay;
        std::lock_guard<std::mutex> lk(mu_);
        snapshot_.ws_status = HubWsStatus::Disconnected;
        snapshot_.online_count = 0;
        snapshot_.players.clear();
        snapshot_.reconnect_attempt = backoff_attempt;
        snapshot_.next_retry_steady_ms = next_ws_attempt_ms;
        ++snapshot_.state_generation;
    };

    while (!stop_.load(std::memory_order_acquire)) {
        worker_iterations_.fetch_add(1u, std::memory_order_acq_rel);
        const uint64_t now = steady_now_ms();

        // 1. Check pending auth / HTTP commands.
        bool want_logout = false;
        bool want_start_login = false;
        bool want_cancel_login = false;
        bool want_refresh_me = false;
        bool want_poll_login = false;
        bool want_force_reconnect = false;
        bool want_wake_reconnect = false;
        HttpBaseUrl base_copy;
        WsTimings timings{};
        std::string token_copy;
        ScopedStringWipe token_copy_guard{token_copy};
        {
            std::lock_guard<std::mutex> lk(mu_);
            want_logout = cmd_logout_;
            want_start_login = cmd_start_login_;
            want_cancel_login = cmd_cancel_login_;
            want_refresh_me = cmd_refresh_me_ || (!session_token_.empty() && next_me_refresh_steady_ms_ > 0u && now >= next_me_refresh_steady_ms_);
            want_poll_login = !poll_token_.empty() && now >= next_poll_steady_ms_;
            want_force_reconnect = cmd_force_reconnect_ws_;
            cmd_force_reconnect_ws_ = false;
            want_wake_reconnect = cmd_wake_reconnect_ws_;
            cmd_wake_reconnect_ws_ = false;
            if (want_cancel_login) {
                cmd_cancel_login_ = false;
                cancel_login_locked(HubLoginStatus::Cancelled, std::string());
                want_poll_login = false;
            }
            base_copy = base_;
            timings = ws_timings_;
            token_copy = session_token_;
        }

        if (want_logout) {
            ws.close();
            saw_welcome = false;
            welcome_ms = 0u;
            do_logout();
            backoff_attempt = 0u;
            next_ws_attempt_ms = 0u;
            wipe_string(token_copy);
            continue;
        }
        if (want_start_login) {
            do_start_login();
        }
        if (want_poll_login) {
            do_poll_login();
        }
        if (want_refresh_me) {
            do_refresh_me();
        }

        // Re-check token/reconnect after HTTP operations.
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (cmd_force_reconnect_ws_) {
                want_force_reconnect = true;
                cmd_force_reconnect_ws_ = false;
            }
            if (cmd_wake_reconnect_ws_) {
                want_wake_reconnect = true;
                cmd_wake_reconnect_ws_ = false;
            }
            token_copy = session_token_;
        }
        if (want_force_reconnect) {
            ws.close();
            saw_welcome = false;
            welcome_ms = 0u;
            backoff_attempt = 0u;
            next_ws_attempt_ms = 0u;
        } else if (want_wake_reconnect) {
            if (ws.state() == HubWsLink::State::Closed || ws.state() == HubWsLink::State::Failed) {
                backoff_attempt = 0u;
                next_ws_attempt_ms = 0u;
            } else if (ws.state() == HubWsLink::State::Open) {
                next_ping_ms = 0u;  // Send immediate keepalive probe without tearing down a healthy socket.
            }
        }

        // 2. Maintain /hub/ws connection (always sample fresh timestamps after blocking HTTP/DNS).
        if (ws.state() == HubWsLink::State::Closed || ws.state() == HubWsLink::State::Failed) {
            const uint64_t conn_now = steady_now_ms();
            if (conn_now >= next_ws_attempt_ms) {
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    snapshot_.ws_status = HubWsStatus::Connecting;
                    snapshot_.next_retry_steady_ms = 0u;
                    ++snapshot_.state_generation;
                }
                saw_welcome = false;
                welcome_ms = 0u;
                const bool started = ws.connect(base_copy, token_copy);
                const uint64_t after_conn_now = steady_now_ms();
                if (started) {
                    next_ping_ms = after_conn_now + timings.ping_interval_ms;
                } else {
                    schedule_disconnect(after_conn_now);
                }
            }
        }
        wipe_string(token_copy);

        if (ws.state() == HubWsLink::State::Connecting || ws.state() == HubWsLink::State::Open) {
            const bool was_open = ws.state() == HubWsLink::State::Open;
            std::vector<std::string> incoming;
            ws.pump(incoming, timings.connect_timeout_ms, timings.liveness_timeout_ms);

            if (ws.state() == HubWsLink::State::Open && !was_open) {
                next_ping_ms = steady_now_ms() + timings.ping_interval_ms;
                std::lock_guard<std::mutex> lk(mu_);
                snapshot_.ws_status = HubWsStatus::Connected;
                snapshot_.next_retry_steady_ms = 0u;
                if (has_presence_) presence_dirty_ = true;
                if (!color_room_.empty()) {
                    if (team_colors::has_overrides(pending_room_colors_) &&
                        is_valid_hub_session_token(session_token_)) {
                        room_colors_dirty_ = true;
                    } else {
                        color_room_sync_dirty_ = true;
                    }
                }
                if (!session_token_.empty() && !snapshot_.play_pass.valid()) {
                    cmd_refresh_me_ = true;
                }
                ++snapshot_.state_generation;
            }
            if (!incoming.empty()) {
                const uint64_t ts_now = steady_now_ms();
                bool got_welcome = false;
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    for (const std::string& raw : incoming) {
                        bool is_welcome = false;
                        (void)hub_parse_ws_message(raw, snapshot_, ts_now, nullptr, &is_welcome);
                        if (is_welcome) got_welcome = true;
                    }
                }
                if (got_welcome && !saw_welcome) {
                    saw_welcome = true;
                    welcome_ms = ts_now;
                }
            }
            if (ws.state() == HubWsLink::State::Open) {
                const uint64_t open_now = steady_now_ms();
                if (saw_welcome && backoff_attempt > 0u && open_now >= welcome_ms &&
                    (open_now - welcome_ms) >= timings.stability_window_ms) {
                    backoff_attempt = 0u;
                    std::lock_guard<std::mutex> lk(mu_);
                    if (snapshot_.reconnect_attempt != 0u) {
                        snapshot_.reconnect_attempt = 0u;
                        ++snapshot_.state_generation;
                    }
                }

                std::deque<std::string> to_send;
                std::string here_frame;
                std::string color_sync_frame;
                std::string room_colors_frame;
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    to_send.swap(out_ws_queue_);
                    if (has_presence_ && presence_dirty_) {
                        presence_dirty_ = false;
                        here_frame = hub_encode_here_json(presence_);
                    }
                    if (color_room_sync_dirty_) {
                        color_room_sync_dirty_ = false;
                        color_sync_frame = hub_encode_room_colors_sync_json(color_room_);
                    }
                    if (room_colors_dirty_) {
                        room_colors_dirty_ = false;
                        if (!color_room_.empty() && is_valid_hub_session_token(session_token_)) {
                            room_colors_frame = hub_encode_room_colors_json(color_room_, pending_room_colors_);
                        }
                    }
                }
                bool send_ok = true;
                if (!here_frame.empty()) send_ok = ws.send_text(here_frame);
                if (send_ok && !color_sync_frame.empty()) send_ok = ws.send_text(color_sync_frame);
                if (send_ok && !room_colors_frame.empty()) send_ok = ws.send_text(room_colors_frame);
                if (send_ok) {
                    for (const std::string& frame : to_send) {
                        if (!ws.send_text(frame)) {
                            send_ok = false;
                            break;
                        }
                    }
                }
                if (send_ok && ws.state() == HubWsLink::State::Open) {
                    const uint64_t ping_now = steady_now_ms();
                    if (ping_now >= next_ping_ms) {
                        (void)ws.send_ping();
                        next_ping_ms = steady_now_ms() + timings.ping_interval_ms;
                    }
                }
            }
            if (ws.state() == HubWsLink::State::Failed || ws.state() == HubWsLink::State::Closed) {
                schedule_disconnect(steady_now_ms());
            }
        }

        // Sleep calmly until the next socket pump (20 ms while active) or next scheduled deadline when disconnected.
        // Only wake on out_ws_queue_/presence_dirty_ when the socket is actually Open (prevents 100% CPU busy-spin offline).
        const bool ws_open = (ws.state() == HubWsLink::State::Open);
        const bool ws_active = (ws.state() == HubWsLink::State::Connecting || ws_open);
        std::unique_lock<std::mutex> lk(mu_);
        uint64_t sleep_ms = ws_active ? 20u : 5000u;
        if (!ws_active) {
            const uint64_t sleep_now = steady_now_ms();
            auto clamp_deadline = [&](uint64_t deadline) {
                if (deadline <= sleep_now) sleep_ms = 0u;
                else sleep_ms = std::min<uint64_t>(sleep_ms, deadline - sleep_now);
            };
            clamp_deadline(next_ws_attempt_ms);
            if (!poll_token_.empty()) clamp_deadline(next_poll_steady_ms_);
            if (!session_token_.empty() && next_me_refresh_steady_ms_ > 0u) clamp_deadline(next_me_refresh_steady_ms_);
        }
        if (sleep_ms > 0u) {
            cv_.wait_for(lk, std::chrono::milliseconds(sleep_ms), [this, ws_open]() {
                return stop_.load(std::memory_order_acquire) ||
                       cmd_start_login_ || cmd_cancel_login_ || cmd_logout_ ||
                       cmd_refresh_me_ || cmd_force_reconnect_ws_ || cmd_wake_reconnect_ws_ ||
                       (ws_open && (!out_ws_queue_.empty() || presence_dirty_ ||
                                    color_room_sync_dirty_ || room_colors_dirty_));
            });
        }
    }
    ws.close();
}

#endif

}  // namespace ants::app
