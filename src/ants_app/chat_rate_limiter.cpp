#include "ants_app/chat_rate_limiter.hpp"

#include <algorithm>
#include <cctype>

namespace ants::app {

namespace {

std::string format_rate_message(uint32_t seconds) {
    const uint32_t s = std::max<uint32_t>(1u, seconds);
    return "Slow down \xE2\x80\x94 wait " + std::to_string(s) + "s before sending again (Rate limited)";
}

std::string format_dup_message(uint32_t seconds) {
    const uint32_t s = std::max<uint32_t>(1u, seconds);
    return "Slow down \xE2\x80\x94 wait " + std::to_string(s) + "s before repeating that message";
}

}  // namespace

ChatRateLimiter::ChatRateLimiter(ChatRateProfile profile) noexcept
    : config_(ChatRateConfig::for_profile(profile)) {}

ChatRateLimiter::ChatRateLimiter(ChatRateConfig config) noexcept
    : config_(config) {}

void ChatRateLimiter::set_profile(ChatRateProfile profile) noexcept {
    set_config(ChatRateConfig::for_profile(profile));
}

void ChatRateLimiter::set_config(ChatRateConfig config) noexcept {
    config_ = config;
    reset();
}

void ChatRateLimiter::reset() noexcept {
    tokens_thousandths_ = 0;
    last_refill_ms_ = 0;
    primed_ = false;
    last_normalized_.clear();
    last_sent_ms_ = 0;
    has_last_sent_ = false;
    sent_count_ = 0;
    cooldown_until_ms_ = 0;
    notice_until_ms_ = 0;
    notice_is_rate_countdown_ = false;
    notice_text_.clear();
}

uint32_t ChatRateLimiter::ceil_seconds(uint32_t ms) noexcept {
    if (ms == 0u) return 1u;
    return std::max<uint32_t>(1u, (ms + 999u) / 1000u);
}

std::string ChatRateLimiter::normalize_for_dup(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    bool in_space = true;
    for (char ch : text) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (std::isspace(c) != 0) {
            if (!in_space) {
                out.push_back(' ');
                in_space = true;
            }
        } else {
            out.push_back(static_cast<char>(std::tolower(c)));
            in_space = false;
        }
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

void ChatRateLimiter::refill_to(uint64_t now_ms) noexcept {
    const uint64_t capacity = static_cast<uint64_t>(std::max<uint32_t>(1u, config_.burst)) * 1000u;
    if (!primed_) {
        primed_ = true;
        tokens_thousandths_ = capacity;
        last_refill_ms_ = now_ms;
        return;
    }
    if (now_ms <= last_refill_ms_) {
        last_refill_ms_ = now_ms;
        return;
    }
    const uint64_t elapsed = now_ms - last_refill_ms_;
    const uint64_t rate = static_cast<uint64_t>(config_.per_second);
    if (rate > 0u) {
        const uint64_t max_add = capacity > tokens_thousandths_ ? (capacity - tokens_thousandths_) : 0u;
        const uint64_t add = (elapsed > max_add / rate) ? max_add : (elapsed * rate);
        tokens_thousandths_ = std::min<uint64_t>(capacity, tokens_thousandths_ + add);
    }
    last_refill_ms_ = now_ms;
}

ChatRateVerdict ChatRateLimiter::try_send(std::string_view text, uint64_t now_ms) {
    ChatRateVerdict verdict{};
    const std::string norm = normalize_for_dup(text);
    if (norm.empty()) {
        verdict.allowed = false;
        return verdict;
    }

    refill_to(now_ms);

    // Respect explicit server-imposed cooldown (e.g. hub "rate" error) first.
    if (cooldown_until_ms_ > now_ms) {
        const uint64_t diff = cooldown_until_ms_ - now_ms;
        verdict.allowed = false;
        verdict.retry_after_ms = static_cast<uint32_t>(std::min<uint64_t>(diff, 600000u));
        verdict.message = notice_is_rate_countdown_
            ? format_rate_message(ceil_seconds(verdict.retry_after_ms))
            : (notice_text_.empty() ? format_rate_message(ceil_seconds(verdict.retry_after_ms)) : notice_text_);
        notice_until_ms_ = std::max(notice_until_ms_, now_ms + std::max<uint32_t>(verdict.retry_after_ms, 2200u));
        return verdict;
    }

    // Duplicate message guard (Hub profile: 30s window). Never consumes a token on reject.
    if (config_.duplicate_window_ms > 0u && has_last_sent_ && norm == last_normalized_ && now_ms >= last_sent_ms_) {
        const uint64_t since_last = now_ms - last_sent_ms_;
        if (since_last < static_cast<uint64_t>(config_.duplicate_window_ms)) {
            const uint32_t remain = static_cast<uint32_t>(static_cast<uint64_t>(config_.duplicate_window_ms) - since_last);
            verdict.allowed = false;
            verdict.duplicate = true;
            verdict.retry_after_ms = remain;
            verdict.message = format_dup_message(ceil_seconds(remain));
            notice_text_ = verdict.message;
            notice_is_rate_countdown_ = false;
            notice_until_ms_ = now_ms + 3200u;
            return verdict;
        }
    }

    // Token bucket check.
    if (tokens_thousandths_ < 1000u) {
        const uint64_t need = 1000u - tokens_thousandths_;
        const uint64_t rate = std::max<uint64_t>(1u, static_cast<uint64_t>(config_.per_second));
        const uint32_t retry_ms = static_cast<uint32_t>((need + rate - 1u) / rate);
        verdict.allowed = false;
        verdict.retry_after_ms = retry_ms;
        verdict.message = format_rate_message(ceil_seconds(retry_ms));
        cooldown_until_ms_ = now_ms + retry_ms;
        notice_text_ = verdict.message;
        notice_is_rate_countdown_ = true;
        notice_until_ms_ = now_ms + std::max<uint32_t>(retry_ms + 400u, 2600u);
        return verdict;
    }

    tokens_thousandths_ -= 1000u;
    last_normalized_ = norm;
    last_sent_ms_ = now_ms;
    has_last_sent_ = true;
    ++sent_count_;
    clear_notice();
    verdict.allowed = true;
    return verdict;
}

std::string ChatRateLimiter::describe_server_error(std::string_view code, uint32_t retry_after_ms) {
    if (code == "rate") {
        return format_rate_message(ceil_seconds(retry_after_ms > 0u ? retry_after_ms : 2000u));
    }
    if (code == "quota") {
        return "Chat quota reached \xE2\x80\x94 try again later";
    }
    if (code == "muted") {
        return "You are currently muted in Ants & Uncles Lobby";
    }
    if (code == "banned") {
        return "Your access to Ants & Uncles has been suspended.";
    }
    if (code == "young") {
        return "Discord account must be at least 7 days old to chat";
    }
    if (code == "long") {
        return "Message is too long to send";
    }
    if (code == "login") {
        return "Sign in with Discord to chat in Ants & Uncles Lobby";
    }
    if (code.empty()) {
        return "Message could not be sent";
    }
    return std::string("Chat notice: ") + std::string(code);
}

std::string ChatRateLimiter::note_server_error(std::string_view code, uint64_t now_ms, uint32_t retry_after_ms) {
    const uint32_t effective_retry = (code == "rate") ? (retry_after_ms > 0u ? retry_after_ms : 2000u) : retry_after_ms;
    const std::string msg = describe_server_error(code, effective_retry);
    notice_text_ = msg;
    notice_is_rate_countdown_ = (code == "rate");
    if (effective_retry > 0u) {
        cooldown_until_ms_ = std::max(cooldown_until_ms_, now_ms + effective_retry);
        notice_until_ms_ = std::max(notice_until_ms_, now_ms + std::max<uint32_t>(effective_retry + 400u, 3200u));
    } else {
        notice_until_ms_ = now_ms + 5000u;
    }
    return msg;
}

uint32_t ChatRateLimiter::cooldown_remaining_ms(uint64_t now_ms) const noexcept {
    uint64_t rem = 0u;
    if (cooldown_until_ms_ > now_ms) {
        rem = cooldown_until_ms_ - now_ms;
    }
    if (primed_ && tokens_thousandths_ < 1000u) {
        const uint64_t rate = std::max<uint64_t>(1u, static_cast<uint64_t>(config_.per_second));
        const uint64_t elapsed = now_ms > last_refill_ms_ ? (now_ms - last_refill_ms_) : 0u;
        const uint64_t capacity = static_cast<uint64_t>(std::max<uint32_t>(1u, config_.burst)) * 1000u;
        const uint64_t projected = std::min<uint64_t>(capacity, tokens_thousandths_ + elapsed * rate);
        if (projected < 1000u) {
            const uint64_t need = 1000u - projected;
            rem = std::max<uint64_t>(rem, (need + rate - 1u) / rate);
        }
    }
    return static_cast<uint32_t>(std::min<uint64_t>(rem, 600000u));
}

std::string ChatRateLimiter::active_notice(uint64_t now_ms) const {
    if (now_ms >= notice_until_ms_ && now_ms >= cooldown_until_ms_) {
        return {};
    }
    if (notice_is_rate_countdown_) {
        const uint32_t rem = cooldown_remaining_ms(now_ms);
        if (rem > 0u) return format_rate_message(ceil_seconds(rem));
    }
    return notice_text_;
}

void ChatRateLimiter::clear_notice() noexcept {
    cooldown_until_ms_ = 0;
    notice_until_ms_ = 0;
    notice_is_rate_countdown_ = false;
    notice_text_.clear();
}

}  // namespace ants::app
