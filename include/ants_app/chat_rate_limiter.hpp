#pragma once

// Client-side soft chat rate limiter (token bucket + optional duplicate guard) shared by
// Ants & Uncles Hub chat, Match Setup room chat, and in-match HUD chat.
// Mirrors server budgets (Hub: burst 10, 2/s, 30s dup; Room/Match: burst 5, 1/s per ants_net/flood.hpp)
// so rapid sends show a friendly local cooldown toast instead of silently dropping or risking disconnect.

#include <cstdint>
#include <string>
#include <string_view>

namespace ants::app {

enum class ChatRateProfile : uint8_t {
    Hub = 0,         // burst 10, refill 2/sec, 30s duplicate guard
    RoomOrMatch = 1  // burst 5, refill 1/sec, no duplicate block
};

struct ChatRateConfig {
    uint32_t burst{5};
    uint32_t per_second{1};
    uint32_t duplicate_window_ms{0};

    static constexpr ChatRateConfig for_profile(ChatRateProfile profile) noexcept {
        if (profile == ChatRateProfile::Hub) {
            return ChatRateConfig{10u, 2u, 30000u};
        }
        return ChatRateConfig{5u, 1u, 0u};
    }
};

struct ChatRateVerdict {
    bool allowed{true};
    bool duplicate{false};
    uint32_t retry_after_ms{0};
    std::string message;
};

class ChatRateLimiter {
public:
    explicit ChatRateLimiter(ChatRateProfile profile = ChatRateProfile::RoomOrMatch) noexcept;
    explicit ChatRateLimiter(ChatRateConfig config) noexcept;

    void set_profile(ChatRateProfile profile) noexcept;
    void set_config(ChatRateConfig config) noexcept;
    const ChatRateConfig& config() const noexcept { return config_; }

    /// Clears token history, duplicate memory, and any active cooldown/notice banner.
    void reset() noexcept;

    /// Evaluates whether `text` may be sent at `now_ms`. Consumes one token only when allowed.
    ChatRateVerdict try_send(std::string_view text, uint64_t now_ms);

    /// Records a server-reported chat error (`rate`, `quota`, `muted`, `banned`, `young`, `long`, `login`)
    /// and returns a human-friendly notice string, updating local toast/cooldown state.
    std::string note_server_error(std::string_view code, uint64_t now_ms, uint32_t retry_after_ms = 0);

    /// Maps a hub error code to a user-facing banner string without mutating state.
    static std::string describe_server_error(std::string_view code, uint32_t retry_after_ms = 0);

    /// Milliseconds remaining until the next send will be permitted (0 if ready now).
    uint32_t cooldown_remaining_ms(uint64_t now_ms) const noexcept;

    /// Returns the active cooldown or error banner text at `now_ms`, or empty string when expired.
    std::string active_notice(uint64_t now_ms) const;

    void clear_notice() noexcept;
    uint64_t sent_count() const noexcept { return sent_count_; }

private:
    static std::string normalize_for_dup(std::string_view text);
    static uint32_t ceil_seconds(uint32_t ms) noexcept;
    void refill_to(uint64_t now_ms) noexcept;

    ChatRateConfig config_{};
    uint64_t tokens_thousandths_{0};
    uint64_t last_refill_ms_{0};
    bool primed_{false};

    std::string last_normalized_;
    uint64_t last_sent_ms_{0};
    bool has_last_sent_{false};
    uint64_t sent_count_{0};

    uint64_t cooldown_until_ms_{0};
    uint64_t notice_until_ms_{0};
    bool notice_is_rate_countdown_{false};
    std::string notice_text_;
};

}  // namespace ants::app
