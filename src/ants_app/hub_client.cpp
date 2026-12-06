// Native Ants & Uncles Hub & Discord Auth client implementation.
#include "ants_app/hub_client.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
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
#if defined(_WIN32)
#include <windows.h>
#include <wincrypt.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif
#endif

namespace ants::app {

namespace {

namespace fs = std::filesystem;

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

bool valid_utf8_str(std::string_view s) noexcept {
    size_t i = 0u;
    while (i < s.size()) {
        const unsigned char b0 = static_cast<unsigned char>(s[i]);
        if (b0 < 0x80u) {
            ++i;
            continue;
        }
        auto cont = [&](size_t k, unsigned char lo, unsigned char hi) noexcept {
            return k < s.size() && static_cast<unsigned char>(s[k]) >= lo && static_cast<unsigned char>(s[k]) <= hi;
        };
        if (b0 >= 0xC2u && b0 <= 0xDFu) {
            if (!cont(i + 1u, 0x80u, 0xBFu)) return false;
            i += 2u;
        } else if (b0 >= 0xE0u && b0 <= 0xEFu) {
            const unsigned char lo = b0 == 0xE0u ? 0xA0u : 0x80u;
            const unsigned char hi = b0 == 0xEDu ? 0x9Fu : 0xBFu;
            if (!cont(i + 1u, lo, hi) || !cont(i + 2u, 0x80u, 0xBFu)) return false;
            i += 3u;
        } else if (b0 >= 0xF0u && b0 <= 0xF4u) {
            const unsigned char lo = b0 == 0xF0u ? 0x90u : 0x80u;
            const unsigned char hi = b0 == 0xF4u ? 0x8Fu : 0xBFu;
            if (!cont(i + 1u, lo, hi) || !cont(i + 2u, 0x80u, 0xBFu) || !cont(i + 3u, 0x80u, 0xBFu)) return false;
            i += 4u;
        } else {
            return false;
        }
    }
    return true;
}

std::string normalize_presence_at(std::string_view at) {
    if (at == "wait") return "wait";
    if (at == "play") return "play";
    return "look";
}

int64_t normalize_ts_ms(int64_t raw) noexcept {
    if (raw <= 0) return 0;
    return raw < 100000000000LL ? (raw * 1000LL) : raw;
}

bool role_is_mod(std::string_view role) noexcept {
    return role == "mod" || role == "admin" || role == "moderator" || role == "owner";
}

void parse_account_object(const AppJson& obj, HubAccount& out) {
    if (!obj.is_object()) {
        out = HubAccount{};
        return;
    }
    std::string name = obj.get("name").as_string_or("");
    if (name.empty()) name = obj.get("who").as_string_or("");
    if (name.empty()) {
        out = HubAccount{};
        return;
    }
    out.signed_in = true;
    out.name = std::move(name);
    out.role = obj.get("role").as_string_or("");
    out.is_mod = obj.get("mod").as_bool_or(false) || role_is_mod(out.role);
    if (out.is_mod && out.role.empty()) out.role = "mod";
}

HubChatLine parse_chat_line_object(const AppJson& obj) {
    HubChatLine line;
    line.who = obj.get("who").as_string_or("");
    if (line.who.empty()) line.who = obj.get("name").as_string_or("");
    line.text = obj.get("text").as_string_or("");
    const AppJson* ts = obj.find("ts");
    if (ts == nullptr) ts = obj.find("at");
    if (ts != nullptr && ts->is_number()) line.ts_ms = normalize_ts_ms(ts->as_int_or(0));
    const std::string role = obj.get("role").as_string_or("");
    line.is_mod = obj.get("mod").as_bool_or(false) || role_is_mod(role);
    line.is_system = obj.get("system").as_bool_or(false) || line.who.empty();
    line.platform = obj.get("platform").as_string_or("");
    if (line.platform.empty()) line.platform = obj.get("client").as_string_or("");
    return line;
}

void parse_players_array(const AppJson& arr, std::vector<HubOnlinePlayer>& out) {
    out.clear();
    if (!arr.is_array()) return;
    out.reserve(arr.size());
    for (size_t i = 0u; i < arr.size(); ++i) {
        const AppJson& item = arr.at(i);
        if (!item.is_object()) continue;
        HubOnlinePlayer p;
        p.name = item.get("name").as_string_or("");
        if (p.name.empty()) p.name = item.get("who").as_string_or("");
        if (p.name.empty()) continue;
        p.at = item.get("at").as_string_or("");
        p.map = item.get("map").as_string_or("");
        p.slot = static_cast<int>(std::max<int64_t>(0, item.get("slot").as_int_or(0)));
        const AppJson* pub = item.find("pub");
        if (pub == nullptr) pub = item.find("public");
        p.is_public = pub != nullptr && pub->as_bool_or(false);
        const std::string role = item.get("role").as_string_or("");
        p.is_mod = item.get("mod").as_bool_or(false) || role_is_mod(role);
        p.platform = item.get("platform").as_string_or("");
        if (p.platform.empty()) p.platform = item.get("client").as_string_or("");
        out.push_back(std::move(p));
    }
}

void wipe_string(std::string& s) noexcept {
    if (!s.empty()) {
        volatile char* p = s.data();
        for (size_t i = 0u; i < s.size(); ++i) p[i] = '\0';
        s.clear();
    }
}

bool default_open_url(const std::string& url) {
#if !defined(__EMSCRIPTEN__) && SDL_VERSION_ATLEAST(2, 0, 14)
    return SDL_OpenURL(url.c_str()) == 0;
#else
    (void)url;
    return false;
#endif
}

#if !defined(__EMSCRIPTEN__)
// Lightweight non-blocking RFC 6455 Text-frame WebSocket client over ants_net TcpStream + TlsClient.
class HubWsLink {
public:
    enum class State : uint8_t { Closed, Connecting, Open, Failed };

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
            send_frame(net::WsOpcode::Close, payload.data(), payload.size());
            flush_out();
        }
        if (tls_) tls_->close();
        if (plain_) plain_->close();
        tls_.reset();
        plain_.reset();
        plain_out_.clear();
        reply_.clear();
        parser_.reset();
        wipe_string(bearer_token_);
        state_ = State::Closed;
        stage_ = Stage::Done;
    }

    State state() const noexcept { return state_; }

    bool send_text(std::string_view text) {
        if (state_ != State::Open || text.size() > kHubMaxWsFrameBytes) return false;
        return send_frame(net::WsOpcode::Text, reinterpret_cast<const uint8_t*>(text.data()), text.size());
    }

    bool send_ping() {
        if (state_ != State::Open) return false;
        return send_frame(net::WsOpcode::Ping, nullptr, 0u);
    }

    void pump(std::vector<std::string>& out_messages) {
        if (state_ == State::Closed || state_ == State::Failed) return;
        const uint64_t now = steady_now_ms();
        if (state_ == State::Connecting && now - started_ms_ > 15000u) {
            fail();
            return;
        }
        if (stage_ == Stage::Transport) {
            if (tls_) {
                const auto st = tls_->advance();
                if (st == net::TlsClient::State::Open) {
                    if (!send_upgrade()) {
                        fail();
                        return;
                    }
                    stage_ = Stage::Upgrade;
                } else if (st == net::TlsClient::State::Failed || st == net::TlsClient::State::Closed) {
                    if (!primed_ && tls_->failure() == net::TlsFailure::Untrusted) {
                        const auto chain = tls_->presented_chain();
                        primed_ = true;
                        if (!chain.empty() && net::prime_system_roots(chain)) {
                            net::reload_system_roots();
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
        uint8_t buf[8192];
        for (int iter = 0; iter < 8; ++iter) {
            const long n = tls_ ? tls_->read(buf, sizeof(buf)) : (plain_ ? plain_->recv(buf, sizeof(buf)) : -1L);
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
    }

private:
    enum class Stage : uint8_t { Transport, Upgrade, Frames, Done };

    bool open_transport() {
        tls_.reset();
        plain_.reset();
        plain_out_.clear();
        reply_.clear();
        parser_.reset();
        started_ms_ = steady_now_ms();
        std::string addr = net::resolve_host(base_.host);
        if (addr.empty()) addr = base_.host;
        auto stream = net::TcpStream::connect(addr, base_.port);
        if (!stream) {
            fail();
            return false;
        }
        if (base_.tls) {
            std::string why;
            tls_ = net::TlsClient::start(std::move(stream), base_.host, net::TlsTrust{}, why);
            if (!tls_) {
                fail();
                return false;
            }
        } else {
            if (!net::is_loopback_host(base_.host)) {
                fail();
                return false;
            }
            plain_ = std::move(stream);
        }
        state_ = State::Connecting;
        stage_ = Stage::Transport;
        return true;
    }

    bool send_upgrade() {
        uint8_t nonce[16];
        if (!net::tls_random(nonce, sizeof(nonce))) return false;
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
        if (is_valid_hub_session_token(bearer_token_)) {
            req += "Authorization: Bearer " + bearer_token_ + "\r\n";
        }
        req += "\r\n";
        return write_raw(reinterpret_cast<const uint8_t*>(req.data()), req.size());
    }

    bool send_frame(net::WsOpcode opcode, const uint8_t* payload, size_t size) {
        std::array<uint8_t, 4> mask{};
        if (!net::tls_random(mask.data(), mask.size())) return false;
        const std::vector<uint8_t> frame = net::ws_encode_frame(opcode, payload, size, true, &mask);
        return write_raw(frame.data(), frame.size());
    }

    bool write_raw(const uint8_t* data, size_t size) {
        if (size == 0u) return true;
        if (tls_) {
            const long n = tls_->write(data, size);
            if (n < 0) return false;
            tls_->flush();
            return true;
        }
        if (plain_) {
            plain_out_.insert(plain_out_.end(), data, data + size);
            flush_out();
            return true;
        }
        return false;
    }

    void flush_out() {
        if (tls_) {
            tls_->flush();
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
                    out_messages.push_back(std::move(ev.text));
                    break;
                case HubTextFrameParser::EventType::Ping:
                    send_frame(net::WsOpcode::Pong, ev.payload.data(), ev.payload.size());
                    break;
                case HubTextFrameParser::EventType::Pong:
                    break;
                case HubTextFrameParser::EventType::Close:
                    send_frame(net::WsOpcode::Close, ev.payload.data(), std::min<size_t>(ev.payload.size(), 2u));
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
        if (tls_) tls_->close();
        if (plain_) plain_->close();
        tls_.reset();
        plain_.reset();
        plain_out_.clear();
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
};
#endif

}  // namespace

// ---- Pure helpers ----

bool is_valid_hub_session_token(std::string_view token) noexcept {
    if (token.size() != 32u) return false;
    for (const char ch : token) {
        const bool hex = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
        if (!hex) return false;
    }
    return true;
}

std::string map_hub_error_code(std::string_view code, std::string_view fallback_detail) {
    if (code == "rate") return "Slow down — you are sending messages too quickly.";
    if (code == "quota") return "You have reached the hourly message limit. Try again later.";
    if (code == "muted") return "Your account is currently muted in lobby chat.";
    if (code == "banned") return "Your account is banned from lobby chat.";
    if (code == "young") return "Your Discord account is too new to chat in the lobby.";
    if (code == "long") return "Message is too long (maximum 300 characters).";
    if (code == "login") return "Sign in with Discord to chat in the Ants & Uncles Lobby.";
    if (code == "here") return "Could not update lobby presence.";
    if (!fallback_detail.empty()) return std::string(fallback_detail);
    if (!code.empty()) return "Hub error (" + std::string(code) + ").";
    return "Hub chat error.";
}

std::string hub_encode_say_json(std::string_view text) {
    AppJson obj = AppJson::make_object();
    obj.set("t", AppJson::make_string("say"));
    obj.set("text", AppJson::make_string(std::string(text)));
    return to_app_json(obj);
}

std::string hub_encode_here_json(const HubPresence& presence) {
    AppJson obj = AppJson::make_object();
    obj.set("t", AppJson::make_string("here"));
    obj.set("at", AppJson::make_string(normalize_presence_at(presence.at)));
    if (!presence.map.empty()) obj.set("map", AppJson::make_string(presence.map));
    if (presence.slot > 0) obj.set("slot", AppJson::make_int(presence.slot));
    obj.set("pub", AppJson::make_bool(presence.is_public));
    return to_app_json(obj);
}

bool hub_parse_ws_message(std::string_view json_text,
                          HubSnapshot& state,
                          uint64_t now_steady_ms,
                          std::string* error) {
    AppJson msg;
    if (!parse_app_json(json_text, msg, error)) return false;
    if (!msg.is_object()) {
        if (error != nullptr) *error = "Hub frame is not a JSON object.";
        return false;
    }
    const std::string t = msg.get("t").as_string_or("");
    if (t == "welcome" || t == "hello" || t == "init") {
        if (const AppJson* you = msg.find("you")) {
            if (you->is_object()) {
                parse_account_object(*you, state.account);
            } else if (you->is_null()) {
                state.account = HubAccount{};
            }
        }
        if (const AppJson* on = msg.find("online"); on != nullptr && on->is_number()) {
            state.online_count = static_cast<int>(std::max<int64_t>(0, on->as_int_or(0)));
        } else if (const AppJson* n = msg.find("n"); n != nullptr && n->is_number()) {
            state.online_count = static_cast<int>(std::max<int64_t>(0, n->as_int_or(0)));
        } else if (const AppJson* c = msg.find("count"); c != nullptr && c->is_number()) {
            state.online_count = static_cast<int>(std::max<int64_t>(0, c->as_int_or(0)));
        }
        const AppJson* hist = msg.find("history");
        if (hist == nullptr) hist = msg.find("lines");
        if (hist == nullptr) hist = msg.find("messages");
        if (hist != nullptr && hist->is_array()) {
            state.lines.clear();
            const size_t total = hist->size();
            const size_t start_idx = total > kHubMaxChatLines ? (total - kHubMaxChatLines) : 0u;
            state.lines.reserve(total - start_idx);
            for (size_t i = start_idx; i < total; ++i) {
                if (hist->at(i).is_object()) {
                    state.lines.push_back(parse_chat_line_object(hist->at(i)));
                }
            }
            ++state.chat_generation;
        }
        const AppJson* pl = msg.find("players");
        if (pl == nullptr) pl = msg.find("who");
        if (pl != nullptr && pl->is_array()) {
            parse_players_array(*pl, state.players);
            if (state.online_count < static_cast<int>(state.players.size())) {
                state.online_count = static_cast<int>(state.players.size());
            }
        }
        ++state.state_generation;
        return true;
    }

    if (t == "line" || t == "say" || t == "chat" || t == "msg") {
        HubChatLine line = parse_chat_line_object(msg);
        if (!line.text.empty()) {
            state.lines.push_back(std::move(line));
            if (state.lines.size() > kHubMaxChatLines) {
                state.lines.erase(state.lines.begin(),
                                  state.lines.begin() + static_cast<std::ptrdiff_t>(state.lines.size() - kHubMaxChatLines));
            }
            ++state.chat_generation;
            ++state.state_generation;
        }
        return true;
    }

    if (t == "online") {
        if (const AppJson* n = msg.find("n"); n != nullptr && n->is_number()) {
            state.online_count = static_cast<int>(std::max<int64_t>(0, n->as_int_or(0)));
        } else if (const AppJson* c = msg.find("count"); c != nullptr && c->is_number()) {
            state.online_count = static_cast<int>(std::max<int64_t>(0, c->as_int_or(0)));
        } else if (const AppJson* on = msg.find("online"); on != nullptr && on->is_number()) {
            state.online_count = static_cast<int>(std::max<int64_t>(0, on->as_int_or(0)));
        }
        if (const AppJson* pl = msg.find("players"); pl != nullptr && pl->is_array()) {
            parse_players_array(*pl, state.players);
        }
        ++state.state_generation;
        return true;
    }

    if (t == "who" || t == "players" || t == "roster") {
        const AppJson* pl = msg.find("players");
        if (pl == nullptr) pl = msg.find("who");
        if (pl == nullptr) pl = msg.find("list");
        if (pl != nullptr && pl->is_array()) {
            parse_players_array(*pl, state.players);
            if (const AppJson* n = msg.find("n"); n != nullptr && n->is_number()) {
                state.online_count = static_cast<int>(std::max<int64_t>(0, n->as_int_or(0)));
            } else if (state.online_count < static_cast<int>(state.players.size())) {
                state.online_count = static_cast<int>(state.players.size());
            }
            ++state.state_generation;
        }
        return true;
    }

    if (t == "err" || t == "error") {
        std::string code = msg.get("code").as_string_or("");
        if (code.empty()) code = msg.get("err").as_string_or("");
        if (code.empty()) code = msg.get("error").as_string_or("");
        std::string detail = msg.get("msg").as_string_or("");
        if (detail.empty()) detail = msg.get("message").as_string_or("");
        if (detail.empty()) detail = msg.get("text").as_string_or("");
        state.last_error_code = code;
        state.last_error = map_hub_error_code(code, detail);
        if (code == "rate" || code == "quota") {
            uint64_t wait_ms = 2000u;
            if (const AppJson* rm = msg.find("retry_after_ms"); rm != nullptr && rm->is_number()) {
                wait_ms = static_cast<uint64_t>(std::clamp<int64_t>(rm->as_int_or(2000), 500, 60000));
            } else if (const AppJson* rs = msg.find("retry"); rs != nullptr && rs->is_number()) {
                wait_ms = static_cast<uint64_t>(std::clamp<int64_t>(rs->as_int_or(2) * 1000, 500, 60000));
            }
            state.rate_limit_until_ms = std::max(state.rate_limit_until_ms, now_steady_ms + wait_ms);
        }
        ++state.state_generation;
        return true;
    }

    if (t == "pong" || t == "ping") {
        return true;
    }

    return true;
}

bool hub_parse_me_json(std::string_view json_text, HubAccount& account_out, HubPlayPass& play_out) {
    account_out = HubAccount{};
    play_out = HubPlayPass{};
    AppJson root;
    if (!parse_app_json(json_text, root) || !root.is_object()) return false;
    if (const AppJson* you = root.find("you")) {
        if (you->is_object()) parse_account_object(*you, account_out);
    }
    if (const AppJson* play = root.find("play"); play != nullptr && play->is_object()) {
        const std::string name = play->get("name").as_string_or("");
        const std::string pass = play->get("pass").as_string_or("");
        if (!name.empty() && net::valid_pass_shape(pass)) {
            play_out.name = name;
            play_out.pass = pass;
        }
    }
    return true;
}

// ---- OS-protected session token storage ----

std::string default_hub_token_store_path() {
#if defined(__EMSCRIPTEN__)
    return {};
#else
    char* pref = SDL_GetPrefPath("Ants", "Ants");
    if (pref == nullptr) return {};
    const fs::path p = fs::path(pref) / "hub_session.dat";
    SDL_free(pref);
    return p.string();
#endif
}

bool hub_token_store_save(const std::string& path, const std::string& token, std::string* error) {
    if (path.empty() || !is_valid_hub_session_token(token)) {
        if (error != nullptr) *error = "Invalid session token or storage path.";
        return false;
    }
#if defined(__EMSCRIPTEN__)
    if (error != nullptr) *error = "OS token storage is unavailable in browser builds.";
    return false;
#elif defined(_WIN32)
    static constexpr const char kEntropy[] = "ants-hub-session-v1";
    DATA_BLOB in_blob{};
    in_blob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(token.data()));
    in_blob.cbData = static_cast<DWORD>(token.size());
    DATA_BLOB entropy_blob{};
    entropy_blob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(kEntropy));
    entropy_blob.cbData = static_cast<DWORD>(sizeof(kEntropy) - 1u);
    DATA_BLOB out_blob{};
    if (!CryptProtectData(&in_blob, L"AntsHubSession", &entropy_blob, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out_blob)) {
        if (error != nullptr) *error = "Windows DPAPI encryption failed.";
        return false;
    }

    const fs::path dest(path);
    std::error_code ec;
    if (!dest.parent_path().empty()) fs::create_directories(dest.parent_path(), ec);
    const fs::path tmp = dest.parent_path() / (dest.filename().string() + ".tmp");
    bool ok = false;
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (out) {
            out.write(reinterpret_cast<const char*>(out_blob.pbData), static_cast<std::streamsize>(out_blob.cbData));
            out.flush();
            ok = static_cast<bool>(out);
        }
    }
    LocalFree(out_blob.pbData);
    if (!ok) {
        fs::remove(tmp, ec);
        if (error != nullptr) *error = "Could not write encrypted token file.";
        return false;
    }
    fs::rename(tmp, dest, ec);
    if (ec) {
        std::error_code rm_ec;
        fs::remove(dest, rm_ec);
        ec.clear();
        fs::rename(tmp, dest, ec);
        if (ec) {
            fs::remove(tmp, rm_ec);
            if (error != nullptr) *error = "Could not finalize encrypted token file.";
            return false;
        }
    }
    return true;
#else
    const fs::path dest(path);
    std::error_code ec;
    if (!dest.parent_path().empty()) fs::create_directories(dest.parent_path(), ec);
    const std::string tmp = (dest.parent_path() / (dest.filename().string() + ".tmp")).string();
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) {
        if (error != nullptr) *error = "Could not create protected token file.";
        return false;
    }
    (void)::fchmod(fd, 0600);
    const ssize_t written = ::write(fd, token.data(), token.size());
    ::close(fd);
    if (written != static_cast<ssize_t>(token.size())) {
        ::unlink(tmp.c_str());
        if (error != nullptr) *error = "Could not write protected token file.";
        return false;
    }
    if (::rename(tmp.c_str(), path.c_str()) != 0) {
        ::unlink(tmp.c_str());
        if (error != nullptr) *error = "Could not finalize protected token file.";
        return false;
    }
    (void)::chmod(path.c_str(), 0600);
    return true;
#endif
}

bool hub_token_store_load(const std::string& path, std::string& out_token, std::string* error) {
    wipe_string(out_token);
    if (path.empty()) return false;
#if defined(__EMSCRIPTEN__)
    if (error != nullptr) *error = "OS token storage is unavailable in browser builds.";
    return false;
#else
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const std::streamsize sz = in.tellg();
    if (sz <= 0 || sz > 65536) {
        if (error != nullptr) *error = "Stored token file is empty or oversized.";
        return false;
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> raw(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char*>(raw.data()), sz)) {
        if (error != nullptr) *error = "Could not read stored token file.";
        return false;
    }
#if defined(_WIN32)
    static constexpr const char kEntropy[] = "ants-hub-session-v1";
    DATA_BLOB in_blob{};
    in_blob.pbData = raw.data();
    in_blob.cbData = static_cast<DWORD>(raw.size());
    DATA_BLOB entropy_blob{};
    entropy_blob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(kEntropy));
    entropy_blob.cbData = static_cast<DWORD>(sizeof(kEntropy) - 1u);
    DATA_BLOB plain_blob{};
    if (!CryptUnprotectData(&in_blob, nullptr, &entropy_blob, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain_blob)) {
        if (error != nullptr) *error = "Windows DPAPI decryption failed.";
        return false;
    }
    std::string candidate(reinterpret_cast<const char*>(plain_blob.pbData), static_cast<size_t>(plain_blob.cbData));
    SecureZeroMemory(plain_blob.pbData, plain_blob.cbData);
    LocalFree(plain_blob.pbData);
#else
    std::string candidate(reinterpret_cast<const char*>(raw.data()), raw.size());
    while (!candidate.empty() && (candidate.back() == '\n' || candidate.back() == '\r')) candidate.pop_back();
#endif
    if (!is_valid_hub_session_token(candidate)) {
        wipe_string(candidate);
        if (error != nullptr) *error = "Stored token failed shape validation.";
        return false;
    }
    out_token = std::move(candidate);
    return true;
#endif
}

bool hub_token_store_clear(const std::string& path) {
    if (path.empty()) return true;
    std::error_code ec;
    fs::remove(fs::path(path), ec);
    return !ec;
}

// ---- RFC 6455 unmasked server Text-frame parser ----

void HubTextFrameParser::reset() noexcept {
    buf_.clear();
    offset_ = 0u;
    fragmented_ = false;
    assembled_.clear();
    done_ = false;
}

void HubTextFrameParser::feed(const uint8_t* data, size_t size) {
    if (done_ || data == nullptr || size == 0u) return;
    buf_.insert(buf_.end(), data, data + size);
}

HubTextFrameParser::Event HubTextFrameParser::next() {
    Event ev;
    if (done_) {
        ev.type = EventType::Error;
        return ev;
    }
    while (true) {
        const size_t avail = buf_.size() - offset_;
        if (avail < 2u) {
            ev.type = EventType::NeedMore;
            return ev;
        }
        const uint8_t b0 = buf_[offset_];
        const uint8_t b1 = buf_[offset_ + 1u];
        const bool fin = (b0 & 0x80u) != 0u;
        const uint8_t rsv = static_cast<uint8_t>(b0 & 0x70u);
        const uint8_t op = static_cast<uint8_t>(b0 & 0x0Fu);
        const bool masked = (b1 & 0x80u) != 0u;
        uint64_t len = static_cast<uint64_t>(b1 & 0x7Fu);
        if (rsv != 0u || masked) {
            done_ = true;
            ev.type = EventType::Error;
            ev.close_code = 1002u;
            return ev;
        }
        size_t hdr = 2u;
        if (len == 126u) {
            if (avail < 4u) {
                ev.type = EventType::NeedMore;
                return ev;
            }
            len = (static_cast<uint64_t>(buf_[offset_ + 2u]) << 8u) | static_cast<uint64_t>(buf_[offset_ + 3u]);
            hdr = 4u;
        } else if (len == 127u) {
            if (avail < 10u) {
                ev.type = EventType::NeedMore;
                return ev;
            }
            if ((buf_[offset_ + 2u] & 0x80u) != 0u) {
                done_ = true;
                ev.type = EventType::Error;
                ev.close_code = 1002u;
                return ev;
            }
            len = 0u;
            for (size_t i = 0u; i < 8u; ++i) len = (len << 8u) | static_cast<uint64_t>(buf_[offset_ + 2u + i]);
            hdr = 10u;
        }
        const bool is_ctrl = (op >= 0x8u);
        if (is_ctrl && (!fin || len > 125u)) {
            done_ = true;
            ev.type = EventType::Error;
            ev.close_code = 1002u;
            return ev;
        }
        if (!is_ctrl && (len > kHubMaxWsFrameBytes || assembled_.size() + static_cast<size_t>(len) > kHubMaxWsFrameBytes)) {
            done_ = true;
            ev.type = EventType::Error;
            ev.close_code = 1009u;
            return ev;
        }
        if (avail < hdr + static_cast<size_t>(len)) {
            ev.type = EventType::NeedMore;
            return ev;
        }
        const uint8_t* payload = buf_.data() + offset_ + hdr;
        const size_t plen = static_cast<size_t>(len);
        offset_ += hdr + plen;
        if (offset_ >= buf_.size()) {
            buf_.clear();
            offset_ = 0u;
        } else if (offset_ > 4096u) {
            buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(offset_));
            offset_ = 0u;
        }

        if (op == 0x9u) {
            ev.type = EventType::Ping;
            ev.payload.assign(payload, payload + plen);
            return ev;
        }
        if (op == 0xAu) {
            ev.type = EventType::Pong;
            ev.payload.assign(payload, payload + plen);
            return ev;
        }
        if (op == 0x8u) {
            done_ = true;
            ev.type = EventType::Close;
            ev.payload.assign(payload, payload + plen);
            ev.close_code = plen >= 2u ? static_cast<uint16_t>((static_cast<uint16_t>(payload[0]) << 8u) | payload[1]) : uint16_t{1000};
            return ev;
        }
        if (op == 0x1u) {
            if (fragmented_) {
                done_ = true;
                ev.type = EventType::Error;
                ev.close_code = 1002u;
                return ev;
            }
            assembled_.assign(reinterpret_cast<const char*>(payload), plen);
            if (fin) {
                if (!valid_utf8_str(assembled_)) {
                    done_ = true;
                    ev.type = EventType::Error;
                    ev.close_code = 1007u;
                    return ev;
                }
                ev.type = EventType::Text;
                ev.text = std::move(assembled_);
                assembled_.clear();
                return ev;
            }
            fragmented_ = true;
            continue;
        }
        if (op == 0x0u) {
            if (!fragmented_) {
                done_ = true;
                ev.type = EventType::Error;
                ev.close_code = 1002u;
                return ev;
            }
            assembled_.append(reinterpret_cast<const char*>(payload), plen);
            if (fin) {
                fragmented_ = false;
                if (!valid_utf8_str(assembled_)) {
                    done_ = true;
                    ev.type = EventType::Error;
                    ev.close_code = 1007u;
                    return ev;
                }
                ev.type = EventType::Text;
                ev.text = std::move(assembled_);
                assembled_.clear();
                return ev;
            }
            continue;
        }
        done_ = true;
        ev.type = EventType::Error;
        ev.close_code = 1003u;
        return ev;
    }
}

// ---- HubClient ----

HubClient::HubClient() : url_opener_(default_open_url) {}

HubClient::~HubClient() {
    stop();
    wipe_string(session_token_);
    wipe_string(poll_token_);
}

void HubClient::set_token_store_path(std::string path) {
    std::lock_guard<std::mutex> lk(mu_);
    token_store_path_ = std::move(path);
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
        if (token_store_path_.empty()) token_store_path_ = default_hub_token_store_path();
        wipe_string(session_token_);
        std::string loaded;
        if (hub_token_store_load(token_store_path_, loaded)) {
            session_token_ = std::move(loaded);
        }
        snapshot_ = HubSnapshot{};
        snapshot_.running = true;
        cmd_start_login_ = false;
        cmd_cancel_login_ = false;
        cmd_logout_ = false;
        cmd_refresh_me_ = !session_token_.empty();
        cmd_reconnect_ws_ = false;
        out_ws_queue_.clear();
        presence_dirty_ = has_presence_;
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
    if (url.empty() || !url_matches_origin(url, base_copy) || !opener) return false;
    return opener(url);
}

void HubClient::cancel_discord_login() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        cmd_start_login_ = false;
        cmd_cancel_login_ = true;
        snapshot_.login.status = HubLoginStatus::Cancelled;
        snapshot_.login.login_url.clear();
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
    if (!valid_utf8_str(clean)) {
        res.error = "Message contains invalid characters.";
        return res;
    }

    const uint64_t now = steady_now_ms();
    std::lock_guard<std::mutex> lk(mu_);
    if (!snapshot_.account.signed_in || !is_valid_hub_session_token(session_token_)) {
        res.error = map_hub_error_code("login");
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
    clean.at = normalize_presence_at(presence.at);
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (has_presence_ && presence_ == clean) return;
        has_presence_ = true;
        presence_ = std::move(clean);
        presence_dirty_ = true;
    }
    cv_.notify_all();
}

HubSnapshot HubClient::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return snapshot_;
}

HubPlayPass HubClient::play_pass() const {
    std::lock_guard<std::mutex> lk(mu_);
    return snapshot_.play_pass;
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
    }
    ++snapshot_.state_generation;
}

void HubClient::do_refresh_me() {
    HttpBaseUrl base_copy;
    std::string token;
    std::string store_path;
    {
        std::lock_guard<std::mutex> lk(mu_);
        base_copy = base_;
        token = session_token_;
        store_path = token_store_path_;
        cmd_refresh_me_ = false;
    }
    if (!is_valid_hub_session_token(token)) {
        wipe_string(token);
        return;
    }
    HttpRequest req;
    req.method = "GET";
    req.path = base_copy.base_path + "/hub/desktop/me";
    req.accept = "application/json";
    req.bearer_token = token;
    req.timeout_ms = 10000;
    req.require_tls_for_remote = true;
    const HttpResponse resp = http_request_once(base_copy, req, stop_);
    wipe_string(token);
    if (stop_.load(std::memory_order_acquire)) return;

    std::lock_guard<std::mutex> lk(mu_);
    if (resp.status_code == 401 || resp.status_code == 403) {
        wipe_string(session_token_);
        hub_token_store_clear(store_path);
        snapshot_.account = HubAccount{};
        snapshot_.play_pass = HubPlayPass{};
        cmd_reconnect_ws_ = true;
        ++snapshot_.state_generation;
        return;
    }
    if (resp.ok()) {
        HubAccount acc;
        HubPlayPass pass;
        if (hub_parse_me_json(resp.body_text(), acc, pass)) {
            if (acc.signed_in) {
                snapshot_.account = std::move(acc);
                snapshot_.play_pass = std::move(pass);
                ++snapshot_.state_generation;
            }
        }
    }
    next_me_refresh_steady_ms_ = steady_now_ms() + static_cast<uint64_t>(kMeRefreshIntervalMs);
}

void HubClient::do_logout() {
    HttpBaseUrl base_copy;
    std::string token;
    std::string store_path;
    {
        std::lock_guard<std::mutex> lk(mu_);
        base_copy = base_;
        token = session_token_;
        store_path = token_store_path_;
        wipe_string(session_token_);
        cmd_logout_ = false;
        snapshot_.account = HubAccount{};
        snapshot_.play_pass = HubPlayPass{};
        cancel_login_locked(HubLoginStatus::Idle, std::string());
        cmd_reconnect_ws_ = true;
        ++snapshot_.state_generation;
    }
    hub_token_store_clear(store_path);
    if (is_valid_hub_session_token(token)) {
        HttpRequest req;
        req.method = "POST";
        req.path = base_copy.base_path + "/hub/desktop/logout";
        req.accept = "application/json";
        req.content_type = "application/json";
        req.bearer_token = token;
        req.body = "{}";
        req.timeout_ms = 8000;
        req.require_tls_for_remote = true;
        (void)http_request_once(base_copy, req, stop_);
    }
    wipe_string(token);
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

    const HttpResponse resp = http_request_once(base_copy, req, stop_);
    if (stop_.load(std::memory_order_acquire)) return;

    AppJson root;
    if (!resp.ok() || !parse_app_json(resp.body_text(), root) || !root.is_object()) {
        std::lock_guard<std::mutex> lk(mu_);
        cancel_login_locked(HubLoginStatus::Failed, resp.error.empty() ? "Could not start Discord sign-in." : resp.error);
        return;
    }
    const std::string login_url = root.get("login_url").as_string_or("");
    const std::string ptok = root.get("poll_token").as_string_or("");
    const int64_t expires_in = std::clamp<int64_t>(root.get("expires_in").as_int_or(300), 30, 600);
    if (ptok.empty() || !url_matches_origin(login_url, base_copy) || login_url.find("/hub/login?desktop=") == std::string::npos) {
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
    poll_token_ = ptok;
    login_expires_steady_ms_ = now + static_cast<uint64_t>(expires_in) * 1000u;
    next_poll_steady_ms_ = now + static_cast<uint64_t>(kDesktopPollIntervalMs);
    snapshot_.login.status = HubLoginStatus::WaitingBrowser;
    snapshot_.login.login_url = login_url;
    snapshot_.login.error = opened ? std::string() : "Could not open browser automatically — click Reopen Browser.";
    ++snapshot_.state_generation;
}

void HubClient::do_poll_login() {
    HttpBaseUrl base_copy;
    std::string ptok;
    std::string store_path;
    {
        std::lock_guard<std::mutex> lk(mu_);
        base_copy = base_;
        ptok = poll_token_;
        store_path = token_store_path_;
    }
    if (ptok.empty()) return;

    AppJson body = AppJson::make_object();
    body.set("poll_token", AppJson::make_string(ptok));
    wipe_string(ptok);

    HttpRequest req;
    req.method = "POST";
    req.path = base_copy.base_path + "/hub/desktop/poll";
    req.accept = "application/json";
    req.content_type = "application/json";
    req.body = to_app_json(body);
    req.timeout_ms = 10000;
    req.require_tls_for_remote = true;

    const HttpResponse resp = http_request_once(base_copy, req, stop_);
    if (stop_.load(std::memory_order_acquire)) return;

    const uint64_t now = steady_now_ms();
    if (resp.status_code == 404 || resp.status_code == 410) {
        std::lock_guard<std::mutex> lk(mu_);
        cancel_login_locked(HubLoginStatus::Failed, "Discord sign-in expired. Try again.");
        return;
    }
    if (!resp.ok()) {
        std::lock_guard<std::mutex> lk(mu_);
        next_poll_steady_ms_ = now + static_cast<uint64_t>(kDesktopPollIntervalMs);
        return;
    }

    AppJson root;
    if (!parse_app_json(resp.body_text(), root) || !root.is_object()) {
        std::lock_guard<std::mutex> lk(mu_);
        next_poll_steady_ms_ = now + static_cast<uint64_t>(kDesktopPollIntervalMs);
        return;
    }
    if (!root.get("done").as_bool_or(false)) {
        std::lock_guard<std::mutex> lk(mu_);
        if (now >= login_expires_steady_ms_) {
            cancel_login_locked(HubLoginStatus::Failed, "Discord sign-in timed out. Try again.");
        } else {
            snapshot_.login.status = HubLoginStatus::Polling;
            next_poll_steady_ms_ = now + static_cast<uint64_t>(kDesktopPollIntervalMs);
        }
        return;
    }

    std::string token = root.get("token").as_string_or("");
    if (!is_valid_hub_session_token(token)) {
        wipe_string(token);
        std::lock_guard<std::mutex> lk(mu_);
        cancel_login_locked(HubLoginStatus::Failed, "Server returned an invalid session token.");
        return;
    }

    HubAccount acc;
    HubPlayPass pass;
    hub_parse_me_json(resp.body_text(), acc, pass);

    std::string save_err;
    (void)hub_token_store_save(store_path, token, &save_err);

    std::lock_guard<std::mutex> lk(mu_);
    wipe_string(session_token_);
    session_token_ = std::move(token);
    if (acc.signed_in) snapshot_.account = std::move(acc);
    if (pass.valid()) snapshot_.play_pass = std::move(pass);
    cancel_login_locked(HubLoginStatus::Completed, std::string());
    next_me_refresh_steady_ms_ = now + static_cast<uint64_t>(kMeRefreshIntervalMs);
    cmd_reconnect_ws_ = true;
    ++snapshot_.state_generation;
}

void HubClient::worker_loop() {
    HubWsLink ws;
    static constexpr uint64_t kBackoffMs[] = {1000u, 2000u, 4000u, 8000u, 15000u};
    size_t backoff_idx = 0u;
    uint64_t next_ws_attempt_ms = 0u;
    uint64_t next_ping_ms = 0u;

    while (!stop_.load(std::memory_order_acquire)) {
        const uint64_t now = steady_now_ms();

        // 1. Check pending auth / HTTP commands.
        bool want_logout = false;
        bool want_start_login = false;
        bool want_cancel_login = false;
        bool want_refresh_me = false;
        bool want_poll_login = false;
        bool want_reconnect = false;
        HttpBaseUrl base_copy;
        std::string token_copy;
        {
            std::lock_guard<std::mutex> lk(mu_);
            want_logout = cmd_logout_;
            want_start_login = cmd_start_login_;
            want_cancel_login = cmd_cancel_login_;
            want_refresh_me = cmd_refresh_me_ || (!session_token_.empty() && next_me_refresh_steady_ms_ > 0u && now >= next_me_refresh_steady_ms_);
            want_poll_login = !poll_token_.empty() && now >= next_poll_steady_ms_;
            want_reconnect = cmd_reconnect_ws_;
            cmd_reconnect_ws_ = false;
            if (want_cancel_login) {
                cmd_cancel_login_ = false;
                cancel_login_locked(HubLoginStatus::Cancelled, std::string());
                want_poll_login = false;
            }
            base_copy = base_;
            token_copy = session_token_;
        }

        if (want_logout) {
            ws.close();
            do_logout();
            backoff_idx = 0u;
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
            if (cmd_reconnect_ws_) {
                want_reconnect = true;
                cmd_reconnect_ws_ = false;
            }
            token_copy = session_token_;
        }
        if (want_reconnect) {
            ws.close();
            backoff_idx = 0u;
            next_ws_attempt_ms = 0u;
        }

        // 2. Maintain /hub/ws connection.
        if (ws.state() == HubWsLink::State::Closed || ws.state() == HubWsLink::State::Failed) {
            if (now >= next_ws_attempt_ms) {
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    snapshot_.ws_status = HubWsStatus::Connecting;
                    ++snapshot_.state_generation;
                }
                if (ws.connect(base_copy, token_copy)) {
                    next_ping_ms = now + static_cast<uint64_t>(kWsPingIntervalMs);
                } else {
                    const uint64_t delay = kBackoffMs[std::min(backoff_idx, sizeof(kBackoffMs) / sizeof(kBackoffMs[0]) - 1u)];
                    if (backoff_idx + 1u < sizeof(kBackoffMs) / sizeof(kBackoffMs[0])) ++backoff_idx;
                    next_ws_attempt_ms = now + delay;
                    std::lock_guard<std::mutex> lk(mu_);
                    snapshot_.ws_status = HubWsStatus::Disconnected;
                    ++snapshot_.state_generation;
                }
            }
        }
        wipe_string(token_copy);

        if (ws.state() == HubWsLink::State::Connecting || ws.state() == HubWsLink::State::Open) {
            const bool was_open = ws.state() == HubWsLink::State::Open;
            std::vector<std::string> incoming;
            ws.pump(incoming);
            const bool is_open = ws.state() == HubWsLink::State::Open;

            if (is_open && !was_open) {
                backoff_idx = 0u;
                next_ping_ms = steady_now_ms() + static_cast<uint64_t>(kWsPingIntervalMs);
                std::lock_guard<std::mutex> lk(mu_);
                snapshot_.ws_status = HubWsStatus::Connected;
                if (has_presence_) presence_dirty_ = true;
                ++snapshot_.state_generation;
            }
            if (!incoming.empty()) {
                const uint64_t ts_now = steady_now_ms();
                std::lock_guard<std::mutex> lk(mu_);
                for (const std::string& raw : incoming) {
                    (void)hub_parse_ws_message(raw, snapshot_, ts_now);
                }
            }
            if (is_open) {
                std::deque<std::string> to_send;
                std::string here_frame;
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    to_send.swap(out_ws_queue_);
                    if (has_presence_ && presence_dirty_) {
                        presence_dirty_ = false;
                        here_frame = hub_encode_here_json(presence_);
                    }
                }
                if (!here_frame.empty()) (void)ws.send_text(here_frame);
                for (const std::string& frame : to_send) {
                    (void)ws.send_text(frame);
                }
                const uint64_t ping_now = steady_now_ms();
                if (ping_now >= next_ping_ms) {
                    (void)ws.send_ping();
                    next_ping_ms = ping_now + static_cast<uint64_t>(kWsPingIntervalMs);
                }
            } else if (ws.state() == HubWsLink::State::Failed || ws.state() == HubWsLink::State::Closed) {
                const uint64_t delay = kBackoffMs[std::min(backoff_idx, sizeof(kBackoffMs) / sizeof(kBackoffMs[0]) - 1u)];
                if (backoff_idx + 1u < sizeof(kBackoffMs) / sizeof(kBackoffMs[0])) ++backoff_idx;
                next_ws_attempt_ms = steady_now_ms() + delay;
                std::lock_guard<std::mutex> lk(mu_);
                snapshot_.ws_status = HubWsStatus::Disconnected;
                ++snapshot_.state_generation;
            }
        }

        // Sleep briefly (20 ms) or wake immediately on a queued command/stop.
        std::unique_lock<std::mutex> lk(mu_);
        cv_.wait_for(lk, std::chrono::milliseconds(20), [this]() {
            return stop_.load(std::memory_order_acquire) ||
                   cmd_start_login_ || cmd_cancel_login_ || cmd_logout_ ||
                   cmd_refresh_me_ || cmd_reconnect_ws_ ||
                   !out_ws_queue_.empty() || presence_dirty_;
        });
    }
    ws.close();
}

#endif

}  // namespace ants::app
