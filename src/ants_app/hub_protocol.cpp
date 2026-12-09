// Pure Ants & Uncles Hub protocol helpers: JSON schema parsing/encoding,
// RFC 6455 unmasked server Text-frame parser, and polite capped reconnect backoff.
#include "ants_app/hub_client.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>

#include "ants_net/protocol.hpp"

namespace ants::app {

namespace detail {

bool hub_valid_utf8(std::string_view s) noexcept {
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

std::string hub_normalize_presence_at(std::string_view at) {
    if (at == "wait") return "wait";
    if (at == "play") return "play";
    return "look";
}

std::string hub_sanitize_room_code(std::string_view room) {
    size_t a = 0u;
    size_t b = room.size();
    while (a < b && (room[a] == ' ' || room[a] == '\t' || room[a] == '\r' || room[a] == '\n')) ++a;
    while (b > a && (room[b - 1u] == ' ' || room[b - 1u] == '\t' || room[b - 1u] == '\r' || room[b - 1u] == '\n')) --b;
    const std::string_view trimmed = room.substr(a, b - a);
    if (trimmed.empty() || trimmed.size() > 32u) return {};
    for (const char ch : trimmed) {
        const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                        (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
        if (!ok) return {};
    }
    return std::string(trimmed);
}

}  // namespace detail

namespace {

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

}  // namespace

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

uint64_t hub_ws_backoff_ms(uint32_t attempt, double jitter_unit) noexcept {
    static constexpr std::array<uint64_t, 6> kLadderMs = {{2000u, 4000u, 8000u, 15000u, 30000u, 60000u}};
    const size_t idx = std::min<size_t>(static_cast<size_t>(attempt), kLadderMs.size() - 1u);
    const double base = static_cast<double>(kLadderMs[idx]);
    const double u = std::clamp(jitter_unit, 0.0, 1.0);
    const double factor = 0.75 + 0.50 * u;  // +/-25% jitter
    const uint64_t ms = static_cast<uint64_t>(std::llround(base * factor));
    return std::clamp<uint64_t>(ms, 1000u, 60000u);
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
    obj.set("at", AppJson::make_string(detail::hub_normalize_presence_at(presence.at)));
    if (!presence.map.empty()) obj.set("map", AppJson::make_string(presence.map));
    if (presence.slot > 0) obj.set("slot", AppJson::make_int(presence.slot));
    obj.set("pub", AppJson::make_bool(presence.is_public));
    return to_app_json(obj);
}

std::string hub_format_color_hex(assets::ColorRGBA color) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(7u, '#');
    out[1] = kHex[(color.r >> 4u) & 0x0Fu];
    out[2] = kHex[color.r & 0x0Fu];
    out[3] = kHex[(color.g >> 4u) & 0x0Fu];
    out[4] = kHex[color.g & 0x0Fu];
    out[5] = kHex[(color.b >> 4u) & 0x0Fu];
    out[6] = kHex[color.b & 0x0Fu];
    return out;
}

std::string hub_encode_room_colors_json(std::string_view room, const CustomTeamColors& colors) {
    AppJson obj = AppJson::make_object();
    obj.set("t", AppJson::make_string("room_colors"));
    obj.set("room", AppJson::make_string(detail::hub_sanitize_room_code(room)));
    AppJson arr = AppJson::make_array();
    for (size_t i = 0u; i < 4u; ++i) {
        if (colors[i].has_value()) {
            arr.push_back(AppJson::make_string(hub_format_color_hex(*colors[i])));
        } else {
            arr.push_back(AppJson::make_string(""));
        }
    }
    obj.set("colors", std::move(arr));
    return to_app_json(obj);
}

std::string hub_encode_room_colors_sync_json(std::string_view room) {
    AppJson obj = AppJson::make_object();
    obj.set("t", AppJson::make_string("room_colors_sync"));
    obj.set("room", AppJson::make_string(detail::hub_sanitize_room_code(room)));
    return to_app_json(obj);
}

bool hub_parse_ws_message(std::string_view json_text,
                          HubSnapshot& state,
                          uint64_t now_steady_ms,
                          std::string* error,
                          bool* saw_welcome) {
    if (saw_welcome != nullptr) *saw_welcome = false;
    AppJson msg;
    if (!parse_app_json(json_text, msg, error)) return false;
    if (!msg.is_object()) {
        if (error != nullptr) *error = "Hub frame is not a JSON object.";
        return false;
    }
    const std::string t = msg.get("t").as_string_or("");
    if (t == "welcome" || t == "hello" || t == "init") {
        if (saw_welcome != nullptr) *saw_welcome = true;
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

    if (t == "room_colors") {
        const std::string room = detail::hub_sanitize_room_code(msg.get("room").as_string_or(""));
        const AppJson* arr = msg.find("colors");
        if (!room.empty() && arr != nullptr && arr->is_array()) {
            CustomTeamColors parsed{};
            for (size_t i = 0u; i < 4u && i < arr->size(); ++i) {
                const std::string raw = arr->at(i).as_string_or("");
                assets::ColorRGBA col{};
                if (raw.size() == 7u && raw[0] == '#' && team_colors::detail::parse_hex_rgb(raw, col)) {
                    parsed[i] = col;
                }
            }
            state.room_colors_room = room;
            state.room_colors = parsed;
            ++state.room_colors_generation;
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
        auto consume_frame = [&]() {
            offset_ += hdr + plen;
            if (offset_ >= buf_.size()) {
                buf_.clear();
                offset_ = 0u;
            } else if (offset_ > 4096u) {
                buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(offset_));
                offset_ = 0u;
            }
        };

        if (op == 0x9u) {
            ev.type = EventType::Ping;
            ev.payload.assign(payload, payload + plen);
            consume_frame();
            return ev;
        }
        if (op == 0xAu) {
            ev.type = EventType::Pong;
            ev.payload.assign(payload, payload + plen);
            consume_frame();
            return ev;
        }
        if (op == 0x8u) {
            done_ = true;
            ev.type = EventType::Close;
            ev.payload.assign(payload, payload + plen);
            ev.close_code = plen >= 2u ? static_cast<uint16_t>((static_cast<uint16_t>(payload[0]) << 8u) | payload[1]) : uint16_t{1000};
            consume_frame();
            return ev;
        }
        if (op == 0x1u) {
            if (fragmented_) {
                done_ = true;
                ev.type = EventType::Error;
                ev.close_code = 1002u;
                consume_frame();
                return ev;
            }
            assembled_.assign(reinterpret_cast<const char*>(payload), plen);
            consume_frame();
            if (fin) {
                if (!detail::hub_valid_utf8(assembled_)) {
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
                consume_frame();
                return ev;
            }
            assembled_.append(reinterpret_cast<const char*>(payload), plen);
            consume_frame();
            if (fin) {
                fragmented_ = false;
                if (!detail::hub_valid_utf8(assembled_)) {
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
        consume_frame();
        done_ = true;
        ev.type = EventType::Error;
        ev.close_code = 1003u;
        return ev;
    }
}

}  // namespace ants::app
