#pragma once

// League-of-Legends-style 4-way teammate tactical pings (Danger, Missing, Assistance, Attack).
// Pure client/UI layer piggybacking on team-only ChatMsg ("~PING:<D|M|H|A>:<tx>:<ty>") so
// enemies never receive teammate pings and ants_sim / golden hashes / replays stay untouched.

#include "ants_assets/chd_parser.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace ants::app {

enum class PingKind : uint8_t {
    Danger = 0,
    Missing = 1,
    Assistance = 2,
    Attack = 3,
};

inline constexpr uint64_t kPingDurationMs = 3000u;
inline constexpr size_t kMaxActivePings = 12u;
inline constexpr int32_t kPingWheelDeadzonePx = 24;
inline constexpr std::string_view kPingWirePrefix = "~PING:";

struct TacticalPing {
    PingKind kind{PingKind::Danger};
    uint8_t sender{0};
    float world_x{0.0f};
    float world_y{0.0f};
    uint64_t created_ms{0};
    std::string sender_name;
};

struct PingWheelState {
    bool active{false};
    bool from_minimap{false};
    int32_t anchor_x{0};
    int32_t anchor_y{0};
    int32_t cur_x{0};
    int32_t cur_y{0};
    float world_x{0.0f};
    float world_y{0.0f};
    PingKind selected{PingKind::Danger};
    bool dragged{false};
};

// 4-way radial slice selector: deadzone (< 24 px) -> Danger (dragged=false);
// else Up=Danger, Left=Missing, Right=Assistance, Down=Attack.
inline PingKind select_ping_slice(int32_t dx, int32_t dy, bool* dragged_out = nullptr) noexcept {
    const int64_t lx = static_cast<int64_t>(dx);
    const int64_t ly = static_cast<int64_t>(dy);
    const int64_t deadzone_sq = static_cast<int64_t>(kPingWheelDeadzonePx) * static_cast<int64_t>(kPingWheelDeadzonePx);
    if (lx * lx + ly * ly < deadzone_sq) {
        if (dragged_out != nullptr) *dragged_out = false;
        return PingKind::Danger;
    }
    if (dragged_out != nullptr) *dragged_out = true;
    const int64_t ax = lx < 0 ? -lx : lx;
    const int64_t ay = ly < 0 ? -ly : ly;
    if (ay >= ax) {
        return ly < 0 ? PingKind::Danger : PingKind::Attack;
    }
    return lx < 0 ? PingKind::Missing : PingKind::Assistance;
}

// LoL-style token-bucket anti-spam limiter:
// - Burst cap of 6 pings
// - Refills 1 token every 4,000 ms
// - Attempting to ping at 0 tokens triggers a 5,000 ms lockout cooldown
struct PingRateLimiter {
    static constexpr uint32_t kMaxBurst = 6u;
    static constexpr uint64_t kRefillIntervalMs = 4000u;
    static constexpr uint64_t kLockoutDurationMs = 5000u;

    uint32_t tokens{kMaxBurst};
    uint64_t last_refill_ms{0};
    uint64_t lockout_until_ms{0};
    bool initialized{false};

    void reset() noexcept {
        tokens = kMaxBurst;
        last_refill_ms = 0;
        lockout_until_ms = 0;
        initialized = false;
    }

    bool try_consume(uint64_t now_ms, uint64_t* lockout_remaining_ms = nullptr) noexcept {
        if (!initialized) {
            initialized = true;
            last_refill_ms = now_ms;
        }
        if (now_ms < lockout_until_ms) {
            if (lockout_remaining_ms != nullptr) {
                *lockout_remaining_ms = lockout_until_ms - now_ms;
            }
            return false;
        }
        if (tokens < kMaxBurst && now_ms > last_refill_ms) {
            const uint64_t elapsed = now_ms - last_refill_ms;
            const uint64_t gained = elapsed / kRefillIntervalMs;
            if (gained > 0u) {
                const uint64_t next_tokens = static_cast<uint64_t>(tokens) + gained;
                tokens = static_cast<uint32_t>(std::min<uint64_t>(kMaxBurst, next_tokens));
                if (tokens >= kMaxBurst) {
                    last_refill_ms = now_ms;
                } else {
                    last_refill_ms += gained * kRefillIntervalMs;
                }
            }
        }
        if (tokens == 0u) {
            lockout_until_ms = now_ms + kLockoutDurationMs;
            if (lockout_remaining_ms != nullptr) {
                *lockout_remaining_ms = kLockoutDurationMs;
            }
            return false;
        }
        if (tokens == kMaxBurst) {
            last_refill_ms = now_ms;
        }
        --tokens;
        if (lockout_remaining_ms != nullptr) {
            *lockout_remaining_ms = 0u;
        }
        return true;
    }
};

inline bool is_ping_wire_message(std::string_view text) noexcept {
    return text.size() >= kPingWirePrefix.size() &&
           text.substr(0, kPingWirePrefix.size()) == kPingWirePrefix;
}

inline std::string encode_ping(PingKind kind, int32_t tx, int32_t ty) {
    char code = 'D';
    switch (kind) {
        case PingKind::Danger:     code = 'D'; break;
        case PingKind::Missing:    code = 'M'; break;
        case PingKind::Assistance: code = 'H'; break;
        case PingKind::Attack:     code = 'A'; break;
    }
    std::string out;
    out.reserve(24);
    out.append(kPingWirePrefix);
    out.push_back(code);
    out.push_back(':');
    out.append(std::to_string(tx));
    out.push_back(':');
    out.append(std::to_string(ty));
    return out;
}

inline bool decode_ping(std::string_view text, PingKind* out_kind, int32_t* out_tx, int32_t* out_ty) noexcept {
    if (!is_ping_wire_message(text)) return false;
    const std::string_view rest = text.substr(kPingWirePrefix.size());
    if (rest.size() < 5u || rest[1] != ':') return false;

    PingKind kind = PingKind::Danger;
    switch (rest[0]) {
        case 'D': kind = PingKind::Danger; break;
        case 'M': kind = PingKind::Missing; break;
        case 'H': kind = PingKind::Assistance; break;
        case 'A': kind = PingKind::Attack; break;
        default: return false;
    }

    const std::string_view coords = rest.substr(2);
    const size_t sep = coords.find(':');
    if (sep == std::string_view::npos || sep == 0u || sep + 1u >= coords.size()) return false;

    const std::string_view xs = coords.substr(0, sep);
    const std::string_view ys = coords.substr(sep + 1u);

    int32_t tx = 0;
    int32_t ty = 0;
    const auto rx = std::from_chars(xs.data(), xs.data() + xs.size(), tx);
    if (rx.ec != std::errc{} || rx.ptr != xs.data() + xs.size()) return false;
    const auto ry = std::from_chars(ys.data(), ys.data() + ys.size(), ty);
    if (ry.ec != std::errc{} || ry.ptr != ys.data() + ys.size()) return false;

    if (out_kind != nullptr) *out_kind = kind;
    if (out_tx != nullptr) *out_tx = tx;
    if (out_ty != nullptr) *out_ty = ty;
    return true;
}

inline ants::assets::ColorRGBA ping_color(PingKind kind) noexcept {
    switch (kind) {
        case PingKind::Danger:     return ants::assets::ColorRGBA{240, 82, 90, 255};
        case PingKind::Missing:    return ants::assets::ColorRGBA{245, 196, 67, 255};
        case PingKind::Assistance: return ants::assets::ColorRGBA{46, 230, 184, 255};
        case PingKind::Attack:     return ants::assets::ColorRGBA{255, 107, 43, 255};
    }
    return ants::assets::ColorRGBA{240, 82, 90, 255};
}

inline const char* ping_label(PingKind kind) noexcept {
    switch (kind) {
        case PingKind::Danger:     return "DANGER";
        case PingKind::Missing:    return "MISSING";
        case PingKind::Assistance: return "ASSIST";
        case PingKind::Attack:     return "ATTACK";
    }
    return "DANGER";
}

inline const char* ping_glyph(PingKind kind) noexcept {
    switch (kind) {
        case PingKind::Danger:     return "!";
        case PingKind::Missing:    return "?";
        case PingKind::Assistance: return "+";
        case PingKind::Attack:     return "X";
    }
    return "!";
}

// Custom synthesized tactical ping sound IDs (generated at 44.1 kHz 16-bit PCM by AudioMixer).
inline constexpr uint32_t kPingSoundBase = 10001u;
inline constexpr uint32_t kPingSoundDanger = kPingSoundBase + 0u;
inline constexpr uint32_t kPingSoundMissing = kPingSoundBase + 1u;
inline constexpr uint32_t kPingSoundAssistance = kPingSoundBase + 2u;
inline constexpr uint32_t kPingSoundAttack = kPingSoundBase + 3u;

inline uint32_t ping_sound_id(PingKind kind) noexcept {
    switch (kind) {
        case PingKind::Danger:     return kPingSoundDanger;
        case PingKind::Missing:    return kPingSoundMissing;
        case PingKind::Assistance: return kPingSoundAssistance;
        case PingKind::Attack:     return kPingSoundAttack;
    }
    return kPingSoundDanger;
}

}  // namespace ants::app
