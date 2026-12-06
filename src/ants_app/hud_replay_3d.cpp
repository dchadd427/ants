#include "ants_app/hud_replay_3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

#include "ants_app/text_layout.hpp"

namespace ants::app::hud_3d {

namespace {

using assets::ColorRGBA;

// Obsidian-and-gold 3D HUD palette (harmonized with hud_3d_render.cpp; zero 1998 sprite reuse).
constexpr ColorRGBA kDockGlass{10, 15, 21, 226};
constexpr ColorRGBA kDockDeep{7, 11, 16, 220};
constexpr ColorRGBA kDockShadow{3, 5, 8, 186};
constexpr ColorRGBA kDockBorder{162, 182, 204, 74};
constexpr ColorRGBA kDockTopGlint{255, 255, 255, 30};
constexpr ColorRGBA kDivider{148, 166, 186, 50};

constexpr ColorRGBA kGold{242, 192, 86, 255};
constexpr ColorRGBA kGoldBright{255, 226, 138, 255};
constexpr ColorRGBA kLiveRed{234, 68, 78, 255};
constexpr ColorRGBA kLiveRedSoft{255, 132, 138, 255};

constexpr ColorRGBA kTextPrimary{242, 246, 252, 255};
constexpr ColorRGBA kTextSecondary{178, 192, 208, 235};
constexpr ColorRGBA kTextMuted{122, 136, 154, 200};

constexpr ColorRGBA kBtnIdle{20, 28, 36, 214};
constexpr ColorRGBA kBtnHover{34, 46, 60, 236};
constexpr ColorRGBA kBtnPress{10, 16, 22, 244};
constexpr ColorRGBA kBtnActiveGold{54, 42, 18, 236};
constexpr ColorRGBA kBtnActiveRed{64, 20, 26, 236};

constexpr std::array<ColorRGBA, 4> kTeamAccent = {{
    ColorRGBA{56, 208, 118, 255},   // Green
    ColorRGBA{234, 78, 86, 255},    // Red
    ColorRGBA{82, 152, 252, 255},   // Blue
    ColorRGBA{176, 184, 198, 255},  // Black (obsidian-silver)
}};

constexpr std::array<ColorRGBA, 4> kTeamCore = {{
    ColorRGBA{44, 188, 102, 255},
    ColorRGBA{222, 62, 72, 255},
    ColorRGBA{66, 136, 244, 255},
    ColorRGBA{54, 60, 72, 255},
}};

constexpr std::array<const char*, 4> kTeamColorNames = {{"Green", "Red", "Blue", "Black"}};
constexpr std::array<const char*, 5> kSpeedLabels = {{"0.5x", "1x", "2x", "4x", "8x"}};

ColorRGBA with_alpha(ColorRGBA c, uint8_t a) noexcept {
    return ColorRGBA{c.r, c.g, c.b, a};
}

ColorRGBA lerp_color(ColorRGBA a, ColorRGBA b, float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    auto mix = [u](uint8_t x, uint8_t y) -> uint8_t {
        return static_cast<uint8_t>(std::clamp(
            static_cast<int32_t>(std::lround(static_cast<float>(x) + (static_cast<float>(y) - static_cast<float>(x)) * u)),
            0, 255));
    };
    return ColorRGBA{mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), mix(a.a, b.a)};
}

void draw_dock_panel(IRenderer& renderer, const LayoutRect& r, ColorRGBA fill, ColorRGBA border) {
    if (r.w <= 2 || r.h <= 2) return;
    renderer.fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, kDockShadow);
    renderer.fill_rect(r.x + 1, r.bottom(), r.w - 2, 2, ColorRGBA{3, 5, 8, 130});
    renderer.fill_rect(r.x, r.y, r.w, r.h, fill);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, kDockTopGlint);
    }
}

void draw_dock_corners(IRenderer& renderer, const LayoutRect& r, int32_t arm, ColorRGBA gold) {
    if (r.w < arm * 2 + 4 || r.h < arm * 2 + 4) return;
    const ColorRGBA glint{255, 240, 184, 235};
    // Top-left
    renderer.fill_rect(r.x + 1, r.y, arm - 1, 2, gold);
    renderer.fill_rect(r.x, r.y + 1, 2, arm - 1, gold);
    renderer.fill_rect(r.x + 1, r.y + 1, 1, 1, glint);
    // Top-right
    renderer.fill_rect(r.right() - arm, r.y, arm - 1, 2, gold);
    renderer.fill_rect(r.right() - 2, r.y + 1, 2, arm - 1, gold);
    renderer.fill_rect(r.right() - 2, r.y + 1, 1, 1, glint);
    // Bottom-left
    renderer.fill_rect(r.x + 1, r.bottom() - 2, arm - 1, 2, gold);
    renderer.fill_rect(r.x, r.bottom() - arm, 2, arm - 1, gold);
    renderer.fill_rect(r.x + 1, r.bottom() - 2, 1, 1, glint);
    // Bottom-right
    renderer.fill_rect(r.right() - arm, r.bottom() - 2, arm - 1, 2, gold);
    renderer.fill_rect(r.right() - 2, r.bottom() - arm, 2, arm - 1, gold);
    renderer.fill_rect(r.right() - 2, r.bottom() - 2, 1, 1, glint);
}

void draw_small_team_dot(IRenderer& renderer, int32_t cx, int32_t cy, uint8_t team) {
    const size_t t = static_cast<size_t>(team & 3u);
    const ColorRGBA rim = kTeamAccent[t];
    const ColorRGBA core = kTeamCore[t];
    renderer.fill_rect(cx - 3, cy - 3, 6, 6, ColorRGBA{4, 7, 10, 210});
    renderer.fill_rect(cx - 2, cy - 3, 4, 6, rim);
    renderer.fill_rect(cx - 3, cy - 2, 6, 4, rim);
    renderer.fill_rect(cx - 2, cy - 2, 4, 4, core);
    renderer.fill_rect(cx - 1, cy - 2, 2, 1, ColorRGBA{255, 255, 255, (t == 3u) ? uint8_t{110} : uint8_t{175}});
}

void draw_pill_bg(IRenderer& renderer,
                  const LayoutRect& r,
                  bool hovered,
                  bool pressed,
                  bool active,
                  ColorRGBA accent,
                  ColorRGBA active_fill = kBtnActiveGold) {
    if (r.w <= 2 || r.h <= 2) return;
    ColorRGBA bg = kBtnIdle;
    ColorRGBA border = ColorRGBA{148, 166, 186, 56};
    if (pressed) {
        bg = kBtnPress;
        border = accent;
    } else if (active) {
        bg = active_fill;
        border = accent;
    } else if (hovered) {
        bg = kBtnHover;
        border = with_alpha(accent, 195);
    }
    renderer.fill_rect(r.x, r.y, r.w, r.h, bg);
    renderer.draw_rect(r.x, r.y, r.w, r.h, border);
    if (active && r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, with_alpha(accent, 220));
    } else if (!pressed && r.w > 4) {
        renderer.fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, ColorRGBA{255, 255, 255, hovered ? uint8_t{36} : uint8_t{18}});
    }
}

void draw_play_icon(IRenderer& renderer, int32_t cx, int32_t cy, ColorRGBA col) {
    for (int32_t row = -4; row <= 4; ++row) {
        const int32_t span = 5 - (std::abs(row) * 5) / 4;
        if (span > 0) {
            renderer.fill_rect(cx - 2, cy + row, span + 1, 1, col);
        }
    }
}

void draw_pause_icon(IRenderer& renderer, int32_t cx, int32_t cy, ColorRGBA col) {
    renderer.fill_rect(cx - 4, cy - 4, 3, 9, col);
    renderer.fill_rect(cx + 1, cy - 4, 3, 9, col);
}

void draw_restart_icon(IRenderer& renderer, int32_t cx, int32_t cy, ColorRGBA col) {
    renderer.fill_rect(cx - 3, cy - 4, 7, 2, col);
    renderer.fill_rect(cx - 4, cy - 3, 2, 6, col);
    renderer.fill_rect(cx - 3, cy + 3, 6, 2, col);
    renderer.fill_rect(cx + 2, cy + 1, 2, 3, col);
    renderer.fill_rect(cx + 2, cy - 5, 2, 4, col);
    renderer.fill_rect(cx + 4, cy - 4, 1, 2, col);
}

void draw_chevron(IRenderer& renderer, int32_t cx, int32_t cy, bool right, ColorRGBA col) {
    const int32_t dir = right ? 1 : -1;
    renderer.fill_rect(cx - dir, cy - 3, 2, 1, col);
    renderer.fill_rect(cx, cy - 2, 2, 1, col);
    renderer.fill_rect(cx + dir, cy - 1, 2, 3, col);
    renderer.fill_rect(cx, cy + 2, 2, 1, col);
    renderer.fill_rect(cx - dir, cy + 3, 2, 1, col);
}

void draw_oct_circle(IRenderer& renderer, int32_t cx, int32_t cy, int32_t r, ColorRGBA col) {
    if (r <= 1) {
        renderer.fill_rect(cx, cy, 1, 1, col);
        return;
    }
    renderer.fill_rect(cx - r + 1, cy - r, r * 2 - 2, r * 2, col);
    renderer.fill_rect(cx - r, cy - r + 1, r * 2, r * 2 - 2, col);
}

std::string short_colony_label(uint8_t seat, const std::array<std::string, 4>& team_names) {
    const size_t idx = static_cast<size_t>(seat & 3u);
    std::string raw = team_names[idx];
    while (!raw.empty() && raw.front() == ' ') raw.erase(raw.begin());
    while (!raw.empty() && raw.back() == ' ') raw.pop_back();
    if (raw.empty()) return std::string(kTeamColorNames[idx]);
    if (raw.size() > 10) raw.resize(10);
    return raw;
}

std::string plural_word(uint32_t count, const char* singular, const char* plural) {
    return std::to_string(count) + " " + (count == 1u ? singular : plural);
}

std::string bucket_summary_text(const ActivityBucket& b) {
    std::vector<std::string> parts;
    if (b.deaths > 0u) parts.push_back(plural_word(b.deaths, "kill", "kills"));
    if (b.bombs > 0u) parts.push_back(plural_word(b.bombs, "bomb", "bombs"));
    if (b.thefts > 0u) parts.push_back(plural_word(b.thefts, "steal", "steals"));
    if (b.fires > 0u) parts.push_back(plural_word(b.fires, "fire", "fires"));
    if (parts.empty()) {
        if (b.hits >= 3u) parts.push_back("skirmish");
        else if (b.captures >= 2u) parts.push_back("scoring");
        else if (b.orders > 0u) parts.push_back(plural_word(b.orders, "order", "orders"));
        else parts.push_back("quiet");
    }
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0u) out += ", ";
        out += parts[i];
    }
    return out;
}

}  // namespace

// =========================================================================
// ReplayActivityCurve
// =========================================================================

std::string ReplayActivityCurve::format_clock(uint32_t seconds) {
    char buf[32];
    const uint32_t hrs = seconds / 3600u;
    const uint32_t mins = (seconds % 3600u) / 60u;
    const uint32_t secs = seconds % 60u;
    if (hrs > 0u) {
        std::snprintf(buf, sizeof(buf), "%u:%02u:%02u", hrs, mins, secs);
    } else {
        std::snprintf(buf, sizeof(buf), "%u:%02u", mins, secs);
    }
    return std::string(buf);
}

void ReplayActivityCurve::compute_shape(uint32_t total_seconds,
                                        uint32_t& out_bucket_seconds,
                                        size_t& out_bucket_count) noexcept {
    const uint32_t base = std::max<uint32_t>(1u, (total_seconds + kBaseBucketSeconds - 1u) / kBaseBucketSeconds);
    uint32_t factor = 1u;
    while ((base + factor - 1u) / factor > kMaxBuckets) {
        factor *= 2u;
    }
    out_bucket_seconds = kBaseBucketSeconds * factor;
    out_bucket_count = static_cast<size_t>((base + factor - 1u) / factor);
}

void ReplayActivityCurve::clear() noexcept {
    buckets_.clear();
    xs_.clear();
    ys_.clear();
    slopes_.clear();
    bucket_seconds_ = kBaseBucketSeconds;
    total_turns_ = 0u;
    total_seconds_ = 0u;
    peak_smoothed_ = 0.0f;
    full_stats_ = false;
}

ReplayActivityCurve ReplayActivityCurve::from_commands(const replay::Replay& replay) {
    const uint32_t total_turns = std::max<uint32_t>(replay.total_turns, 1u);
    const uint32_t total_sec = std::max<uint32_t>(1u, (total_turns + kTurnsPerSecond - 1u) / kTurnsPerSecond);
    const size_t base_buckets = std::max<size_t>(1u, static_cast<size_t>((total_sec + kBaseBucketSeconds - 1u) / kBaseBucketSeconds));

    std::vector<ActivityBucket> raw(base_buckets);
    for (const replay::TimedCommand& tc : replay.commands) {
        const size_t idx = std::min(base_buckets - 1u, static_cast<size_t>(tc.turn / (kBaseBucketSeconds * kTurnsPerSecond)));
        ActivityBucket& b = raw[idx];
        switch (tc.command.type) {
            case sim::CommandType::GroupAttack:
                ++b.orders;
                b.raw_weight += kWeightOrder * 2.0f;
                break;
            case sim::CommandType::GroupSpecial:
                ++b.orders;
                b.raw_weight += kWeightOrder * 1.75f;
                break;
            case sim::CommandType::GroupMove:
            case sim::CommandType::Hatch:
                ++b.orders;
                b.raw_weight += kWeightOrder;
                break;
            default:
                break;
        }
    }

    ReplayActivityCurve curve;
    curve.buckets_ = std::move(raw);
    curve.finalize(total_turns, kBaseBucketSeconds, false);
    return curve;
}

ReplayActivityCurve ReplayActivityCurve::from_match_stats(const replay::MatchStats& stats,
                                                          const replay::Replay* replay) {
    const uint32_t total_turns = std::max<uint32_t>(
        std::max<uint32_t>(stats.turns, replay != nullptr ? replay->total_turns : 0u), 1u);
    const uint32_t total_sec = std::max<uint32_t>(1u, (total_turns + kTurnsPerSecond - 1u) / kTurnsPerSecond);
    size_t base_buckets = std::max<size_t>(1u, static_cast<size_t>((total_sec + kBaseBucketSeconds - 1u) / kBaseBucketSeconds));
    for (size_t k = 0; k < replay::MatchStats::kActionKinds; ++k) {
        base_buckets = std::max(base_buckets, stats.action[k].size());
    }
    base_buckets = std::max(base_buckets, stats.samples.size());

    std::vector<ActivityBucket> raw(base_buckets);
    auto read_action = [&](replay::MatchStats::Action kind, size_t i) -> uint32_t {
        const auto& vec = stats.action[static_cast<size_t>(kind)];
        return i < vec.size() ? vec[i] : 0u;
    };

    for (size_t i = 0; i < base_buckets; ++i) {
        ActivityBucket& b = raw[i];
        b.deaths = read_action(replay::MatchStats::Action::Death, i);
        b.bombs = read_action(replay::MatchStats::Action::Bomb, i);
        b.thefts = read_action(replay::MatchStats::Action::Theft, i);
        b.fires = read_action(replay::MatchStats::Action::Fire, i);
        b.hits = read_action(replay::MatchStats::Action::Hit, i);
    }

    std::array<int32_t, replay::MatchStats::kSeats> prev_score{};
    for (size_t i = 0; i < stats.samples.size() && i < base_buckets; ++i) {
        int64_t gained = 0;
        for (size_t s = 0; s < replay::MatchStats::kSeats; ++s) {
            const int32_t delta = stats.samples[i].score[s] - prev_score[s];
            if (delta > 0) gained += delta;
            prev_score[s] = stats.samples[i].score[s];
        }
        if (gained > 0) {
            raw[i].captures = static_cast<uint32_t>(std::min<int64_t>(63, (gained + 49) / 50));
        }
    }

    if (replay != nullptr) {
        for (const replay::TimedCommand& tc : replay->commands) {
            const size_t idx = std::min(base_buckets - 1u, static_cast<size_t>(tc.turn / (kBaseBucketSeconds * kTurnsPerSecond)));
            ActivityBucket& b = raw[idx];
            switch (tc.command.type) {
                case sim::CommandType::GroupAttack:
                    ++b.orders;
                    b.raw_weight += kWeightOrder * 2.0f;
                    break;
                case sim::CommandType::GroupSpecial:
                    ++b.orders;
                    b.raw_weight += kWeightOrder * 1.75f;
                    break;
                case sim::CommandType::GroupMove:
                case sim::CommandType::Hatch:
                    ++b.orders;
                    b.raw_weight += kWeightOrder;
                    break;
                default:
                    break;
            }
        }
    }

    for (ActivityBucket& b : raw) {
        b.raw_weight += static_cast<float>(b.deaths) * kWeightDeath +
                        static_cast<float>(b.bombs) * kWeightBomb +
                        static_cast<float>(b.thefts) * kWeightTheft +
                        static_cast<float>(b.fires) * kWeightFire +
                        static_cast<float>(b.hits) * kWeightHit +
                        static_cast<float>(b.captures) * kWeightCapture;
    }

    ReplayActivityCurve curve;
    curve.buckets_ = std::move(raw);
    curve.finalize(total_turns, kBaseBucketSeconds, true);
    return curve;
}

ReplayActivityCurve ReplayActivityCurve::from_buckets(std::vector<ActivityBucket> buckets,
                                                      uint32_t total_turns,
                                                      uint32_t bucket_seconds) {
    ReplayActivityCurve curve;
    for (ActivityBucket& b : buckets) {
        if (b.raw_weight <= 0.0f) {
            b.raw_weight = static_cast<float>(b.deaths) * kWeightDeath +
                           static_cast<float>(b.bombs) * kWeightBomb +
                           static_cast<float>(b.thefts) * kWeightTheft +
                           static_cast<float>(b.fires) * kWeightFire +
                           static_cast<float>(b.hits) * kWeightHit +
                           static_cast<float>(b.captures) * kWeightCapture +
                           static_cast<float>(b.orders) * kWeightOrder;
        }
    }
    curve.buckets_ = std::move(buckets);
    const uint32_t sec = std::max<uint32_t>(1u, bucket_seconds);
    const uint32_t turns = total_turns > 0u
        ? total_turns
        : static_cast<uint32_t>(std::max<size_t>(1u, curve.buckets_.size()) * sec * kTurnsPerSecond);
    curve.finalize(turns, sec, true);
    return curve;
}

void ReplayActivityCurve::finalize(uint32_t total_turns, uint32_t bucket_seconds, bool full_stats) {
    total_turns_ = total_turns;
    total_seconds_ = total_turns / kTurnsPerSecond;
    bucket_seconds_ = std::max<uint32_t>(1u, bucket_seconds);
    full_stats_ = full_stats;
    xs_.clear();
    ys_.clear();
    slopes_.clear();
    peak_smoothed_ = 0.0f;

    if (buckets_.empty()) return;

    while (buckets_.size() > kMaxBuckets) {
        std::vector<ActivityBucket> merged;
        merged.reserve((buckets_.size() + 1u) / 2u);
        for (size_t i = 0; i < buckets_.size(); i += 2u) {
            ActivityBucket m = buckets_[i];
            if (i + 1u < buckets_.size()) {
                const ActivityBucket& n = buckets_[i + 1u];
                m.deaths += n.deaths;
                m.bombs += n.bombs;
                m.thefts += n.thefts;
                m.fires += n.fires;
                m.hits += n.hits;
                m.captures += n.captures;
                m.orders += n.orders;
                m.raw_weight += n.raw_weight;
            }
            merged.push_back(m);
        }
        buckets_ = std::move(merged);
        bucket_seconds_ *= 2u;
    }

    constexpr std::array<float, 3> kKernel = {{3.0f, 2.0f, 1.0f}};
    const size_t n = buckets_.size();
    float peak = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        float sum = 0.0f;
        float wsum = 0.0f;
        for (int j = -2; j <= 2; ++j) {
            const int idx = static_cast<int>(i) + j;
            if (idx < 0 || idx >= static_cast<int>(n)) continue;
            const float kw = kKernel[static_cast<size_t>(std::abs(j))];
            sum += buckets_[static_cast<size_t>(idx)].raw_weight * kw;
            wsum += kw;
        }
        const float sm = (wsum > 0.0f) ? (sum / wsum) : 0.0f;
        buckets_[i].smoothed = sm;
        if (sm > peak) peak = sm;
    }

    peak_smoothed_ = peak;
    if (peak <= 0.0f) return;

    for (size_t i = 0; i < n; ++i) {
        const float ratio = std::clamp(buckets_[i].smoothed / peak, 0.0f, 1.0f);
        buckets_[i].normalized = std::pow(ratio, kPower);
    }

    const float total_sec = std::max(1.0f, static_cast<float>(total_turns_) / static_cast<float>(kTurnsPerSecond));
    xs_.reserve(n + 2u);
    ys_.reserve(n + 2u);
    xs_.push_back(0.0f);
    ys_.push_back(buckets_[0].normalized);
    for (size_t i = 0; i < n; ++i) {
        const float center_sec = std::min((static_cast<float>(i) + 0.5f) * static_cast<float>(bucket_seconds_), total_sec);
        xs_.push_back(std::clamp(center_sec / total_sec, 0.0f, 1.0f));
        ys_.push_back(buckets_[i].normalized);
    }
    xs_.push_back(1.0f);
    ys_.push_back(buckets_[n - 1u].normalized);

    for (size_t i = 1; i < xs_.size(); ++i) {
        if (xs_[i] <= xs_[i - 1u]) {
            xs_[i] = xs_[i - 1u] + 1e-5f;
        }
    }

    const size_t m_count = xs_.size();
    std::vector<float> d(m_count - 1u, 0.0f);
    for (size_t i = 0; i + 1u < m_count; ++i) {
        d[i] = (ys_[i + 1u] - ys_[i]) / (xs_[i + 1u] - xs_[i]);
    }
    slopes_.assign(m_count, 0.0f);
    slopes_[0] = d[0];
    for (size_t i = 1; i + 1u < m_count; ++i) {
        slopes_[i] = (d[i - 1u] * d[i] <= 0.0f) ? 0.0f : 0.5f * (d[i - 1u] + d[i]);
    }
    slopes_[m_count - 1u] = d[m_count - 2u];

    for (size_t i = 0; i + 1u < m_count; ++i) {
        if (std::fabs(d[i]) < 1e-7f) {
            slopes_[i] = 0.0f;
            slopes_[i + 1u] = 0.0f;
            continue;
        }
        const float a = slopes_[i] / d[i];
        const float b = slopes_[i + 1u] / d[i];
        const float h2 = a * a + b * b;
        if (h2 > 9.0f) {
            const float scale = 3.0f / std::sqrt(h2);
            slopes_[i] = scale * a * d[i];
            slopes_[i + 1u] = scale * b * d[i];
        }
    }
}

float ReplayActivityCurve::evaluate(float fraction) const noexcept {
    if (empty() || xs_.size() < 2u) return 0.0f;
    const float x = std::clamp(fraction, 0.0f, 1.0f) * xs_.back();
    size_t k = 0;
    while (k + 2u < xs_.size() && x > xs_[k + 1u]) ++k;
    const float h = xs_[k + 1u] - xs_[k];
    if (h <= 0.0f) return ys_[k];
    const float t = std::clamp((x - xs_[k]) / h, 0.0f, 1.0f);
    const float t2 = t * t;
    const float t3 = t2 * t;
    const float val = (2.0f * t3 - 3.0f * t2 + 1.0f) * ys_[k] +
                      (t3 - 2.0f * t2 + t) * h * slopes_[k] +
                      (-2.0f * t3 + 3.0f * t2) * ys_[k + 1u] +
                      (t3 - t2) * h * slopes_[k + 1u];
    return std::clamp(val, 0.0f, 1.0f);
}

std::vector<ActivityPeak> ReplayActivityCurve::find_peaks(size_t max_peaks,
                                                          float min_height,
                                                          float min_separation) const {
    std::vector<ActivityPeak> cands;
    if (empty() || max_peaks == 0u) return cands;
    const size_t n = buckets_.size();
    const float total_sec = std::max(1.0f, static_cast<float>(total_turns_) / static_cast<float>(kTurnsPerSecond));
    for (size_t i = 0; i < n; ++i) {
        const float v = buckets_[i].normalized;
        if (v < min_height) continue;
        const bool ge_left = (i == 0u) || (v >= buckets_[i - 1u].normalized);
        const bool gt_right = (i + 1u == n) || (v > buckets_[i + 1u].normalized);
        const bool is_peak = (i == 0u && i + 1u == n) || (ge_left && gt_right) || (i + 1u == n && v >= buckets_[i - 1u].normalized);
        if (!is_peak) continue;
        const float center_sec = std::min((static_cast<float>(i) + 0.5f) * static_cast<float>(bucket_seconds_), total_sec);
        const float frac = std::clamp(center_sec / total_sec, 0.0f, 1.0f);
        const uint32_t sec = static_cast<uint32_t>(std::floor(center_sec));
        cands.push_back(ActivityPeak{frac, v, sec, bucket_summary_text(buckets_[i])});
    }
    std::sort(cands.begin(), cands.end(), [](const ActivityPeak& a, const ActivityPeak& b) {
        if (a.height != b.height) return a.height > b.height;
        return a.fraction < b.fraction;
    });
    std::vector<ActivityPeak> chosen;
    for (const ActivityPeak& p : cands) {
        if (chosen.size() >= max_peaks) break;
        bool too_close = false;
        for (const ActivityPeak& kept : chosen) {
            if (std::fabs(kept.fraction - p.fraction) < min_separation) {
                too_close = true;
                break;
            }
        }
        if (!too_close) chosen.push_back(p);
    }
    std::sort(chosen.begin(), chosen.end(), [](const ActivityPeak& a, const ActivityPeak& b) {
        return a.fraction < b.fraction;
    });
    return chosen;
}

std::string ReplayActivityCurve::tooltip_at(float fraction) const {
    const float f = std::clamp(fraction, 0.0f, 1.0f);
    const float total_sec = static_cast<float>(total_turns_) / static_cast<float>(kTurnsPerSecond);
    const uint32_t sec = static_cast<uint32_t>(std::floor(f * total_sec));
    const std::string clock = format_clock(sec);
    if (buckets_.empty()) return clock + " · quiet";
    const size_t idx = std::min(buckets_.size() - 1u, static_cast<size_t>(sec / std::max<uint32_t>(1u, bucket_seconds_)));
    return clock + " · " + bucket_summary_text(buckets_[idx]);
}

// =========================================================================
// ReplayDockLayout
// =========================================================================

ReplayDockLayout ReplayDockLayout::compute(const LayoutRect& bounds,
                                           uint8_t roster_mask,
                                           bool is_live) noexcept {
    ReplayDockLayout out;
    out.panel = bounds;
    if (bounds.w < 220 || bounds.h < 68) return out;

    const int32_t pad_x = 10;
    const int32_t inner_x = bounds.x + pad_x;
    const int32_t inner_w = std::max(80, bounds.w - pad_x * 2);

    // Row 1 (Top): Status badge + Follow-Cam pills (Free | Auto | Active Colonies)
    const int32_t top_y = bounds.y + 6;
    constexpr int32_t kRowH = 20;
    const int32_t badge_w = is_live ? 60 : 66;
    out.badge = LayoutRect{inner_x, top_y, badge_w, kRowH};

    int32_t active_seats = 0;
    for (uint8_t s = 0; s < 4u; ++s) {
        if (((roster_mask >> s) & 1u) != 0) ++active_seats;
    }

    constexpr int32_t kPillGap = 3;
    constexpr int32_t kDividerGap = 7;
    const int32_t free_w = (inner_w < 420) ? 32 : 36;
    const int32_t auto_w = (inner_w < 420) ? 36 : 40;
    const int32_t cam_avail = std::max(80, inner_w - badge_w - 8);
    const int32_t fixed_w = free_w + kPillGap + auto_w + (active_seats > 0 ? (kDividerGap + (active_seats - 1) * kPillGap) : 0);
    const int32_t seat_w = (active_seats > 0)
        ? std::clamp((cam_avail - fixed_w) / active_seats, 42, 74)
        : 0;
    const int32_t total_cam_w = fixed_w + active_seats * seat_w;
    int32_t cx = inner_x + inner_w - total_cam_w;
    if (cx < out.badge.right() + 6) cx = out.badge.right() + 6;

    out.btn_free = LayoutRect{cx, top_y, free_w, kRowH};
    cx = out.btn_free.right() + kPillGap;
    out.btn_auto = LayoutRect{cx, top_y, auto_w, kRowH};
    cx = out.btn_auto.right() + kDividerGap;

    for (uint8_t s = 0; s < 4u; ++s) {
        if (((roster_mask >> s) & 1u) != 0 && seat_w > 0) {
            out.btn_players[s] = LayoutRect{cx, top_y, seat_w, kRowH};
            cx += seat_w + kPillGap;
        } else {
            out.btn_players[s] = LayoutRect{};
        }
    }

    // Row 2 (Middle): YouTube "Most Replayed" smooth filled activity curve directly above scrubber rail
    const int32_t graph_y = top_y + kRowH + 4;
    const int32_t graph_h = std::max(20, bounds.h - 68);
    const int32_t rail_y = graph_y + graph_h;
    constexpr int32_t kRailH = 10;
    out.activity_area = LayoutRect{inner_x, graph_y, inner_w, graph_h};
    out.scrubber_rail = LayoutRect{inner_x, rail_y, inner_w, kRailH};
    out.scrubber_hit = LayoutRect{inner_x - 4, graph_y - 2, inner_w + 8, graph_h + kRailH + 4};

    // Row 3 (Bottom): Video transport (-10s, Play/Pause, +10s/Go Live) + Clock + Speed pills
    const int32_t bot_y = bounds.bottom() - 6 - kRowH;
    const int32_t rw_w = (inner_w < 430) ? 38 : 42;
    const int32_t play_w = 30;
    const int32_t fwd_w = is_live ? ((inner_w < 430) ? 52 : 58) : rw_w;

    out.btn_rewind = LayoutRect{inner_x, bot_y, rw_w, kRowH};
    out.btn_play = LayoutRect{out.btn_rewind.right() + 4, bot_y, play_w, kRowH};
    out.btn_forward = LayoutRect{out.btn_play.right() + 4, bot_y, fwd_w, kRowH};

    const std::array<int32_t, 5> sp_widths = (inner_w < 430)
        ? std::array<int32_t, 5>{{30, 24, 24, 24, 24}}
        : std::array<int32_t, 5>{{34, 28, 28, 28, 28}};
    constexpr int32_t kSpeedGap = 2;
    int32_t speed_total_w = kSpeedGap * 4;
    for (int32_t sw : sp_widths) speed_total_w += sw;
    int32_t sx = inner_x + inner_w - speed_total_w;
    for (size_t i = 0; i < 5u; ++i) {
        out.btn_speeds[i] = LayoutRect{sx, bot_y, sp_widths[i], kRowH};
        sx += sp_widths[i] + kSpeedGap;
    }

    const int32_t clock_x = out.btn_forward.right() + 8;
    const int32_t clock_w = std::max(40, out.btn_speeds[0].x - 8 - clock_x);
    out.clock_rect = LayoutRect{clock_x, bot_y, clock_w, kRowH};

    return out;
}

// =========================================================================
// ReplayDock3D Controller
// =========================================================================

void ReplayDock3D::reset() noexcept {
    hovered_ = Control::None;
    pressed_ = Control::None;
    scrubbing_ = false;
    scrub_hovered_ = false;
    scrub_hover_frac_ = 0.0f;
    scrub_preview_turn_ = 0u;
}

void ReplayDock3D::set_bounds(const LayoutRect& bounds, uint8_t roster_mask, bool is_live) noexcept {
    layout_ = ReplayDockLayout::compute(bounds, roster_mask, is_live);
}

bool ReplayDock3D::shields_point(int32_t x, int32_t y) const noexcept {
    return layout_.panel.w > 0 && layout_.panel.h > 0 && layout_.panel.contains(x, y);
}

void ReplayDock3D::cancel_press() noexcept {
    pressed_ = Control::None;
    scrubbing_ = false;
}

LayoutRect ReplayDock3D::control_rect(Control ctrl) const noexcept {
    switch (ctrl) {
        case Control::Free:     return layout_.btn_free;
        case Control::Auto:     return layout_.btn_auto;
        case Control::Player0:  return layout_.btn_players[0];
        case Control::Player1:  return layout_.btn_players[1];
        case Control::Player2:  return layout_.btn_players[2];
        case Control::Player3:  return layout_.btn_players[3];
        case Control::Rewind:   return layout_.btn_rewind;
        case Control::Play:     return layout_.btn_play;
        case Control::Forward:  return layout_.btn_forward;
        case Control::Speed0:   return layout_.btn_speeds[0];
        case Control::Speed1:   return layout_.btn_speeds[1];
        case Control::Speed2:   return layout_.btn_speeds[2];
        case Control::Speed3:   return layout_.btn_speeds[3];
        case Control::Speed4:   return layout_.btn_speeds[4];
        case Control::Scrubber: return layout_.scrubber_hit;
        case Control::None:     return LayoutRect{};
    }
    return LayoutRect{};
}

ReplayDock3D::Control ReplayDock3D::hit_control(int32_t x, int32_t y, uint8_t roster_mask) const noexcept {
    if (layout_.btn_play.contains(x, y)) return Control::Play;
    if (layout_.btn_rewind.contains(x, y)) return Control::Rewind;
    if (layout_.btn_forward.contains(x, y)) return Control::Forward;
    for (size_t i = 0; i < 5u; ++i) {
        if (layout_.btn_speeds[i].contains(x, y)) {
            return static_cast<Control>(static_cast<uint8_t>(Control::Speed0) + static_cast<uint8_t>(i));
        }
    }
    if (layout_.btn_free.contains(x, y)) return Control::Free;
    if (layout_.btn_auto.contains(x, y)) return Control::Auto;
    for (uint8_t s = 0; s < 4u; ++s) {
        if (((roster_mask >> s) & 1u) != 0 && layout_.btn_players[s].contains(x, y)) {
            return static_cast<Control>(static_cast<uint8_t>(Control::Player0) + s);
        }
    }
    return Control::None;
}

float ReplayDock3D::fraction_for_x(int32_t x) const noexcept {
    const LayoutRect& rail = layout_.scrubber_rail;
    if (rail.w <= 1) return 0.0f;
    return std::clamp(static_cast<float>(x - rail.x) / static_cast<float>(rail.w), 0.0f, 1.0f);
}

uint32_t ReplayDock3D::turn_for_fraction(float frac, const ReplayDockState& state) const noexcept {
    const uint32_t denom = state.total_turns > 0u ? state.total_turns : state.limit_turns;
    if (denom == 0u) return 0u;
    const uint32_t raw = static_cast<uint32_t>(std::lround(static_cast<double>(std::clamp(frac, 0.0f, 1.0f)) * static_cast<double>(denom)));
    const uint32_t cap = state.limit_turns > 0u ? std::min(denom, state.limit_turns) : denom;
    return std::min(raw, cap);
}

bool ReplayDock3D::handle_mouse_down(int32_t x, int32_t y, uint8_t button,
                                     const ReplayDockState& state, ReplayDockCommand& out_cmd) noexcept {
    out_cmd = ReplayDockCommand{};
    if (!state.visible || !shields_point(x, y)) return false;
    if (button != SDL_BUTTON_LEFT) return true;

    if (layout_.scrubber_hit.contains(x, y)) {
        scrubbing_ = true;
        scrub_hovered_ = true;
        scrub_hover_frac_ = fraction_for_x(x);
        scrub_preview_turn_ = turn_for_fraction(scrub_hover_frac_, state);
        pressed_ = Control::None;
        // Preview smoothly while dragging; commit SeekTurn on mouse_up so backward drags never reset the HUD mid-drag.
        return true;
    }

    const Control hit = hit_control(x, y, state.roster_mask);
    if (hit != Control::None) {
        pressed_ = hit;
    }
    return true;
}

bool ReplayDock3D::handle_mouse_up(int32_t x, int32_t y, uint8_t button,
                                   const ReplayDockState& state, ReplayDockCommand& out_cmd) noexcept {
    out_cmd = ReplayDockCommand{};
    if (!state.visible) {
        const bool was_cap = is_captured();
        cancel_press();
        return was_cap;
    }
    if (button != SDL_BUTTON_LEFT) {
        return shields_point(x, y);
    }

    if (scrubbing_) {
        scrubbing_ = false;
        scrub_hover_frac_ = fraction_for_x(x);
        scrub_preview_turn_ = turn_for_fraction(scrub_hover_frac_, state);
        out_cmd = ReplayDockCommand{ReplayDockCommandKind::SeekTurn, static_cast<int>(scrub_preview_turn_)};
        return true;
    }

    const Control was_pressed = pressed_;
    pressed_ = Control::None;
    if (was_pressed == Control::None) {
        return shields_point(x, y);
    }
    if (!control_rect(was_pressed).contains(x, y)) {
        return true;
    }

    switch (was_pressed) {
        case Control::Play:
            if (state.state == ReplayState::Ended || state.state == ReplayState::CutShort) {
                out_cmd = ReplayDockCommand{ReplayDockCommandKind::Restart, 0};
            } else {
                out_cmd = ReplayDockCommand{ReplayDockCommandKind::TogglePause, 0};
            }
            return true;
        case Control::Rewind:
            out_cmd = ReplayDockCommand{ReplayDockCommandKind::JumpRelativeSec, -10};
            return true;
        case Control::Forward:
            if (state.is_live) {
                out_cmd = ReplayDockCommand{ReplayDockCommandKind::JumpToLive, 0};
            } else {
                out_cmd = ReplayDockCommand{ReplayDockCommandKind::JumpRelativeSec, 10};
            }
            return true;
        case Control::Speed0:
        case Control::Speed1:
        case Control::Speed2:
        case Control::Speed3:
        case Control::Speed4: {
            const size_t idx = static_cast<size_t>(static_cast<uint8_t>(was_pressed) - static_cast<uint8_t>(Control::Speed0));
            out_cmd = ReplayDockCommand{ReplayDockCommandKind::SetSpeed100, ReplayDockLayout::kSpeeds100[idx]};
            return true;
        }
        case Control::Free:
            out_cmd = ReplayDockCommand{ReplayDockCommandKind::SetFollowTarget, static_cast<int>(FollowTarget::Free)};
            return true;
        case Control::Auto:
            out_cmd = ReplayDockCommand{ReplayDockCommandKind::SetFollowTarget, static_cast<int>(FollowTarget::Auto)};
            return true;
        case Control::Player0:
        case Control::Player1:
        case Control::Player2:
        case Control::Player3: {
            const int seat = static_cast<int>(static_cast<uint8_t>(was_pressed) - static_cast<uint8_t>(Control::Player0));
            out_cmd = ReplayDockCommand{ReplayDockCommandKind::SetFollowTarget, seat};
            return true;
        }
        case Control::Scrubber:
        case Control::None:
            break;
    }
    return true;
}

bool ReplayDock3D::handle_mouse_motion(int32_t x, int32_t y,
                                       const ReplayDockState& state, ReplayDockCommand& out_cmd) noexcept {
    out_cmd = ReplayDockCommand{};
    if (!state.visible) {
        scrub_hovered_ = false;
        hovered_ = Control::None;
        return false;
    }
    if (scrubbing_) {
        scrub_hovered_ = true;
        scrub_hover_frac_ = fraction_for_x(x);
        scrub_preview_turn_ = turn_for_fraction(scrub_hover_frac_, state);
        return true;
    }
    if (pressed_ != Control::None && !control_rect(pressed_).contains(x, y)) {
        pressed_ = Control::None;
    }
    scrub_hovered_ = layout_.scrubber_hit.contains(x, y);
    if (scrub_hovered_) {
        scrub_hover_frac_ = fraction_for_x(x);
    }
    hovered_ = hit_control(x, y, state.roster_mask);
    return shields_point(x, y);
}

// =========================================================================
// ReplayDock3D Procedural Obsidian & Gold Renderer
// =========================================================================

void ReplayDock3D::render(IRenderer& renderer, const ReplayDockState& state, uint32_t now_ms) const {
    if (!state.visible || layout_.panel.w < 220 || layout_.panel.h < 68) return;

    const LayoutRect& p = layout_.panel;
    const ColorRGBA frame_accent = state.is_live ? with_alpha(kLiveRed, 160) : with_alpha(kGold, 155);
    draw_dock_panel(renderer, p, kDockGlass, kDockBorder);
    draw_dock_corners(renderer, p, 8, frame_accent);

    // 1. Top Row: REPLAY / LIVE Badge + Player Action Follow-Cam Pills
    {
        const LayoutRect& br = layout_.badge;
        const bool paused = (state.state == ReplayState::Paused);
        const bool ended = (state.state == ReplayState::Ended || state.state == ReplayState::CutShort);
        const ColorRGBA badge_accent = state.is_live ? kLiveRed : (paused ? kGoldBright : kGold);
        const ColorRGBA badge_bg = state.is_live ? ColorRGBA{52, 16, 22, 228} : ColorRGBA{36, 29, 15, 224};
        renderer.fill_rect(br.x, br.y, br.w, br.h, badge_bg);
        renderer.draw_rect(br.x, br.y, br.w, br.h, with_alpha(badge_accent, 210));
        renderer.fill_rect(br.x + 1, br.y + 1, br.w - 2, 1, with_alpha(badge_accent, 90));

        const bool pulse_hi = ((now_ms / 550u) & 1u) == 0u;
        const ColorRGBA dot_col = state.is_live
            ? (pulse_hi ? ColorRGBA{255, 92, 98, 255} : ColorRGBA{200, 42, 50, 220})
            : (paused ? ColorRGBA{255, 224, 130, 255} : kGold);
        draw_oct_circle(renderer, br.x + 9, br.y + br.h / 2, 3, dot_col);

        const std::string badge_text = state.is_live
            ? "LIVE"
            : (ended ? "ENDED" : (paused ? "PAUSED" : "REPLAY"));
        const int32_t tx = br.x + 16;
        const int32_t avail_w = std::max(12, br.right() - 4 - tx);
        const int32_t ty = br.y + (br.h - font_cell_height(FontSize::Px10)) / 2;
        renderer.draw_text_squeezed(badge_text, tx, ty, state.is_live ? kLiveRedSoft : kGoldBright, FontSize::Px10, avail_w);

        const auto draw_cam_pill = [&](const LayoutRect& r, Control ctrl, const std::string& label,
                                       bool active, ColorRGBA accent, int team_dot) {
            if (r.w <= 4 || r.h <= 4) return;
            const bool hov = (hovered_ == ctrl);
            const bool prs = (pressed_ == ctrl);
            const ColorRGBA active_fill = (team_dot >= 0)
                ? ColorRGBA{static_cast<uint8_t>(14 + accent.r / 6),
                            static_cast<uint8_t>(18 + accent.g / 6),
                            static_cast<uint8_t>(22 + accent.b / 6), 232}
                : kBtnActiveGold;
            draw_pill_bg(renderer, r, hov, prs, active, accent, active_fill);

            int32_t text_x = r.x + 4;
            if (team_dot >= 0) {
                draw_small_team_dot(renderer, r.x + 8, r.y + r.h / 2, static_cast<uint8_t>(team_dot));
                text_x = r.x + 14;
            }
            const int32_t max_w = std::max(8, r.right() - 4 - text_x);
            const int32_t tw = std::min(max_w, renderer.get_text_width(label, FontSize::Px10));
            const int32_t ty_p = r.y + (r.h - font_cell_height(FontSize::Px10)) / 2 + (prs ? 1 : 0);
            const int32_t draw_x = (team_dot >= 0) ? text_x : (r.x + (r.w - tw) / 2);
            const ColorRGBA col = active ? ColorRGBA{255, 255, 255, 255}
                                         : (hov ? kTextPrimary : kTextSecondary);
            renderer.draw_text_squeezed(label, draw_x, ty_p, col, FontSize::Px10, max_w);
        };

        draw_cam_pill(layout_.btn_free, Control::Free, "Free",
                      state.follow_target == FollowTarget::Free, kTextPrimary, -1);
        draw_cam_pill(layout_.btn_auto, Control::Auto, "Auto",
                      state.follow_target == FollowTarget::Auto, kGold, -1);

        if (layout_.btn_auto.w > 0) {
            renderer.fill_rect(layout_.btn_auto.right() + 3, layout_.btn_auto.y + 3, 1, 14, kDivider);
        }
        for (uint8_t s = 0; s < 4u; ++s) {
            if (((state.roster_mask >> s) & 1u) == 0) continue;
            const Control c = static_cast<Control>(static_cast<uint8_t>(Control::Player0) + s);
            const bool is_locked = (state.follow_target == static_cast<FollowTarget>(static_cast<int>(s)));
            const std::string lbl = short_colony_label(s, state.team_names);
            draw_cam_pill(layout_.btn_players[s], c, lbl, is_locked, kTeamAccent[s], static_cast<int>(s));
        }
    }

    // 2. Middle Zone: YouTube "Most Replayed" Smooth Filled Activity Area Graph + Scrubber Playhead
    const uint32_t display_turn = scrubbing_
        ? scrub_preview_turn_
        : (state.state == ReplayState::Jumping ? state.jump_target : state.turn);
    const uint32_t total_turns = std::max<uint32_t>(state.total_turns, state.limit_turns);
    const float play_frac = (total_turns > 0u)
        ? std::clamp(static_cast<float>(display_turn) / static_cast<float>(total_turns), 0.0f, 1.0f)
        : 0.0f;
    const float limit_frac = (total_turns > 0u && state.limit_turns > 0u)
        ? std::clamp(static_cast<float>(state.limit_turns) / static_cast<float>(total_turns), 0.0f, 1.0f)
        : 1.0f;

    {
        const LayoutRect& gr = layout_.activity_area;
        const LayoutRect& rr = layout_.scrubber_rail;

        renderer.fill_rect(gr.x, gr.y, gr.w, gr.h, ColorRGBA{6, 10, 15, 166});
        renderer.fill_rect(gr.x, gr.y, gr.w, 1, ColorRGBA{148, 166, 186, 28});
        renderer.fill_rect(gr.x, gr.y + gr.h / 2, gr.w, 1, ColorRGBA{148, 166, 186, 16});

        const bool has_curve = (state.activity != nullptr && !state.activity->empty());
        const int32_t play_px = gr.x + static_cast<int32_t>(std::lround(play_frac * static_cast<float>(gr.w)));
        const int32_t hover_px = gr.x + static_cast<int32_t>(std::lround(scrub_hover_frac_ * static_cast<float>(gr.w)));

        if (has_curve && gr.w > 4 && gr.h > 4) {
            const float usable_h = static_cast<float>(gr.h - 4);
            const ColorRGBA played_top = state.is_live ? ColorRGBA{238, 92, 98, 172} : ColorRGBA{248, 202, 92, 174};
            const ColorRGBA played_bot = state.is_live ? ColorRGBA{168, 42, 50, 34} : ColorRGBA{196, 134, 34, 36};
            const ColorRGBA rest_top = scrub_hovered_ ? ColorRGBA{196, 214, 236, 118} : ColorRGBA{170, 190, 212, 92};
            const ColorRGBA rest_bot = ColorRGBA{96, 116, 140, 22};
            const ColorRGBA hover_top = ColorRGBA{244, 204, 112, 122};
            const ColorRGBA hover_bot = ColorRGBA{196, 148, 56, 28};
            const ColorRGBA ridge_played = state.is_live ? kLiveRedSoft : kGoldBright;
            const ColorRGBA ridge_rest = scrub_hovered_ ? ColorRGBA{242, 246, 252, 228} : ColorRGBA{210, 224, 240, 182};

            for (int32_t ix = 0; ix < gr.w; ++ix) {
                const float frac = (static_cast<float>(ix) + 0.5f) / static_cast<float>(gr.w);
                const float val = state.activity->evaluate(frac);
                const float h_f = 2.0f + val * usable_h;
                const float top_f = static_cast<float>(gr.bottom()) - h_f;
                const int32_t top_i = std::clamp(static_cast<int32_t>(std::floor(top_f)), gr.y + 1, gr.bottom() - 1);
                const float aa_frac = std::clamp(1.0f - (top_f - std::floor(top_f)), 0.0f, 1.0f);
                const int32_t col_x = gr.x + ix;
                const bool is_played = (col_x <= play_px);
                const bool in_hover_span = scrub_hovered_ && !is_played && (col_x <= hover_px);

                const ColorRGBA top_c = is_played ? played_top : (in_hover_span ? hover_top : rest_top);
                const ColorRGBA bot_c = is_played ? played_bot : (in_hover_span ? hover_bot : rest_bot);
                const ColorRGBA ridge_c = is_played ? ridge_played : (in_hover_span ? kGold : ridge_rest);

                const int32_t fill_h = gr.bottom() - top_i;
                if (fill_h > 0) {
                    if (fill_h <= 4) {
                        renderer.fill_rect(col_x, top_i, 1, fill_h, lerp_color(top_c, bot_c, 0.45f));
                    } else {
                        const int32_t h1 = fill_h / 3;
                        const int32_t h2 = fill_h / 3;
                        const int32_t h3 = fill_h - h1 - h2;
                        renderer.fill_rect(col_x, top_i, 1, h1, top_c);
                        renderer.fill_rect(col_x, top_i + h1, 1, h2, lerp_color(top_c, bot_c, 0.52f));
                        renderer.fill_rect(col_x, top_i + h1 + h2, 1, h3, bot_c);
                    }
                }

                if (top_i > gr.y) {
                    const uint8_t aa_a = static_cast<uint8_t>(std::lround(static_cast<float>(ridge_c.a) * aa_frac * 0.72f));
                    if (aa_a > 6u) {
                        renderer.fill_rect(col_x, top_i - 1, 1, 1, with_alpha(ridge_c, aa_a));
                    }
                }
                renderer.fill_rect(col_x, top_i, 1, std::min(2, gr.bottom() - top_i), ridge_c);
            }

            const auto peaks = state.activity->find_peaks(4u, 0.62f, 0.08f);
            for (const auto& pk : peaks) {
                const int32_t px = gr.x + static_cast<int32_t>(std::lround(pk.fraction * static_cast<float>(gr.w)));
                const float h_f = 2.0f + pk.height * usable_h;
                const int32_t py = std::clamp(gr.bottom() - static_cast<int32_t>(std::lround(h_f)), gr.y + 2, gr.bottom() - 2);
                const bool near_hover = scrub_hovered_ && std::abs(px - hover_px) <= 14;
                const ColorRGBA halo = with_alpha(kGold, near_hover ? uint8_t{150} : uint8_t{78});
                renderer.fill_rect(px - 2, py - 2, 5, 5, halo);
                renderer.fill_rect(px - 1, py - 1, 3, 3, near_hover ? ColorRGBA{255, 250, 224, 255} : kGoldBright);
            }
        } else if (gr.w > 4 && gr.h > 4) {
            renderer.fill_rect(gr.x, gr.bottom() - 2, gr.w, 2, ColorRGBA{148, 168, 190, 52});
        }

        // Scrubber Track Rail directly flush beneath the activity curve
        const int32_t track_h = 4;
        const int32_t track_y = rr.y + (rr.h - track_h) / 2;
        renderer.fill_rect(rr.x, track_y, rr.w, track_h, kDockDeep);
        renderer.draw_rect(rr.x, track_y, rr.w, track_h, ColorRGBA{148, 166, 186, 62});

        const uint32_t total_sec = total_turns / ReplayActivityCurve::kTurnsPerSecond;
        if (total_sec >= 60u && rr.w > 40) {
            const uint32_t step = (total_sec > 540u) ? 60u : 30u;
            for (uint32_t s = step; s < total_sec; s += step) {
                const int32_t tx = rr.x + static_cast<int32_t>((static_cast<int64_t>(s) * rr.w) / static_cast<int64_t>(total_sec));
                const bool major = (s % 300u == 0u);
                renderer.fill_rect(tx, track_y - (major ? 1 : 0), 1, track_h + (major ? 2 : 0),
                                   ColorRGBA{210, 222, 236, major ? uint8_t{120} : uint8_t{56}});
            }
        }

        if (state.is_live && limit_frac < 0.995f) {
            const int32_t lim_x = rr.x + static_cast<int32_t>(std::lround(limit_frac * static_cast<float>(rr.w)));
            renderer.fill_rect(lim_x, track_y - 1, 2, track_h + 2, with_alpha(kLiveRed, 200));
        }

        const int32_t fill_w = std::clamp(play_px - rr.x, 0, rr.w);
        if (fill_w > 0) {
            const ColorRGBA bar_col = state.is_live ? kLiveRed : kGold;
            const ColorRGBA sheen_col = state.is_live ? kLiveRedSoft : kGoldBright;
            renderer.fill_rect(rr.x, track_y, fill_w, track_h, bar_col);
            renderer.fill_rect(rr.x, track_y, fill_w, 1, sheen_col);
        }

        // Hover vertical guide + glowing dot on the smooth curve + floating tooltip cleanly above the dock
        if (scrub_hovered_ || scrubbing_) {
            const int32_t gx = std::clamp(hover_px, gr.x, gr.right() - 1);
            renderer.fill_rect(gx, gr.y, 1, gr.h + rr.h, ColorRGBA{255, 242, 204, 195});
            if (has_curve) {
                const float val = state.activity->evaluate(scrub_hover_frac_);
                const float usable_h = static_cast<float>(gr.h - 4);
                const int32_t gy = std::clamp(gr.bottom() - static_cast<int32_t>(std::lround(2.0f + val * usable_h)),
                                              gr.y + 2, gr.bottom() - 2);
                draw_oct_circle(renderer, gx, gy, 4, ColorRGBA{5, 9, 14, 220});
                draw_oct_circle(renderer, gx, gy, 3, kGoldBright);
            }

            const std::string tip = has_curve
                ? state.activity->tooltip_at(scrub_hover_frac_)
                : ReplayActivityCurve::format_clock(turn_for_fraction(scrub_hover_frac_, state) / ReplayActivityCurve::kTurnsPerSecond);
            const size_t sep = tip.find(" · ");
            const std::string tip_time = (sep != std::string::npos) ? tip.substr(0u, sep) : tip;
            const std::string tip_rest = (sep != std::string::npos) ? tip.substr(sep) : std::string();
            const int32_t tip_tw = std::min(220, renderer.get_text_width(tip, FontSize::Px10));
            const int32_t tip_w = tip_tw + 14;
            const int32_t tip_h = 16;
            const int32_t tip_x = std::clamp(gx - tip_w / 2, p.x + 4, std::max(p.x + 4, p.right() - 4 - tip_w));
            const int32_t tip_y = p.y - tip_h - 6;
            const LayoutRect tip_r{tip_x, tip_y, tip_w, tip_h};
            draw_dock_panel(renderer, tip_r, ColorRGBA{8, 13, 19, 244}, with_alpha(kGold, 205));
            const int32_t ptr_x = std::clamp(gx, tip_r.x + 5, tip_r.right() - 6);
            renderer.fill_rect(ptr_x - 2, tip_r.bottom(), 5, 1, with_alpha(kGold, 195));
            renderer.fill_rect(ptr_x - 1, tip_r.bottom() + 1, 3, 1, with_alpha(kGold, 175));
            renderer.fill_rect(ptr_x, tip_r.bottom() + 2, 1, 1, with_alpha(kGold, 155));
            const int32_t time_w = renderer.get_text_width(tip_time, FontSize::Px10);
            const int32_t text_y = tip_r.y + (tip_r.h - font_cell_height(FontSize::Px10)) / 2;
            renderer.draw_text(tip_time, tip_r.x + 7, text_y, kGoldBright, FontSize::Px10);
            if (!tip_rest.empty()) {
                renderer.draw_text_squeezed(tip_rest, tip_r.x + 7 + time_w, text_y, kTextPrimary, FontSize::Px10,
                                            std::max(10, tip_r.w - 14 - time_w));
            }
        }

        // Glowing Playhead Thumb
        const int32_t thumb_x = std::clamp(play_px, rr.x + 4, rr.right() - 4);
        const int32_t thumb_y = track_y + track_h / 2;
        const int32_t thumb_r = (scrubbing_ || scrub_hovered_) ? 5 : 4;
        draw_oct_circle(renderer, thumb_x, thumb_y, thumb_r + 1, ColorRGBA{4, 7, 10, 230});
        draw_oct_circle(renderer, thumb_x, thumb_y, thumb_r, state.is_live ? kLiveRed : kGold);
        draw_oct_circle(renderer, thumb_x, thumb_y, std::max(2, thumb_r - 2), ColorRGBA{255, 250, 236, 255});
    }

    // 3. Bottom Row: Transport (-10s, Play/Pause, +10s / Go Live) + Clock + Speed Pills
    {
        {
            const LayoutRect& r = layout_.btn_rewind;
            const bool hov = hovered_ == Control::Rewind;
            const bool prs = pressed_ == Control::Rewind;
            draw_pill_bg(renderer, r, hov, prs, false, kGold);
            const ColorRGBA fg = prs ? kGoldBright : (hov ? ColorRGBA{255, 255, 255, 255} : kTextPrimary);
            const int32_t cy = r.y + r.h / 2 + (prs ? 1 : 0);
            draw_chevron(renderer, r.x + 6, cy, false, fg);
            draw_chevron(renderer, r.x + 11, cy, false, fg);
            const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px10)) / 2 + (prs ? 1 : 0);
            renderer.draw_text_squeezed("10s", r.x + 18, ty, fg, FontSize::Px10, std::max(12, r.w - 20));
        }

        {
            const LayoutRect& r = layout_.btn_play;
            const bool hov = hovered_ == Control::Play;
            const bool prs = pressed_ == Control::Play;
            const bool playing = (state.state == ReplayState::Playing);
            const bool ended = (state.state == ReplayState::Ended || state.state == ReplayState::CutShort);
            draw_pill_bg(renderer, r, hov, prs, !playing, kGold, kBtnActiveGold);
            const ColorRGBA fg = (prs || !playing) ? kGoldBright : (hov ? ColorRGBA{255, 255, 255, 255} : kTextPrimary);
            const int32_t cx = r.x + r.w / 2;
            const int32_t cy = r.y + r.h / 2 + (prs ? 1 : 0);
            if (ended) draw_restart_icon(renderer, cx, cy, fg);
            else if (playing) draw_pause_icon(renderer, cx, cy, fg);
            else draw_play_icon(renderer, cx, cy, fg);
        }

        {
            const LayoutRect& r = layout_.btn_forward;
            const bool hov = hovered_ == Control::Forward;
            const bool prs = pressed_ == Control::Forward;
            if (state.is_live) {
                const bool behind = !state.at_live_edge || state.state == ReplayState::Paused;
                draw_pill_bg(renderer, r, hov, prs, behind, kLiveRed, kBtnActiveRed);
                const int32_t cy = r.y + r.h / 2 + (prs ? 1 : 0);
                draw_oct_circle(renderer, r.x + 8, cy, 2, behind ? kLiveRedSoft : kLiveRed);
                const std::string lbl = behind ? "Go Live" : "At Live";
                const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px10)) / 2 + (prs ? 1 : 0);
                renderer.draw_text_squeezed(lbl, r.x + 14, ty,
                                            behind ? ColorRGBA{255, 240, 240, 255} : kTextSecondary,
                                            FontSize::Px10, std::max(16, r.w - 17));
            } else {
                draw_pill_bg(renderer, r, hov, prs, false, kGold);
                const ColorRGBA fg = prs ? kGoldBright : (hov ? ColorRGBA{255, 255, 255, 255} : kTextPrimary);
                const int32_t cy = r.y + r.h / 2 + (prs ? 1 : 0);
                const int32_t ty = r.y + (r.h - font_cell_height(FontSize::Px10)) / 2 + (prs ? 1 : 0);
                renderer.draw_text_squeezed("10s", r.x + 5, ty, fg, FontSize::Px10, std::max(12, r.w - 20));
                draw_chevron(renderer, r.right() - 13, cy, true, fg);
                draw_chevron(renderer, r.right() - 8, cy, true, fg);
            }
        }

        {
            const LayoutRect& cr = layout_.clock_rect;
            const uint32_t cur_sec = display_turn / ReplayActivityCurve::kTurnsPerSecond;
            const uint32_t lim_sec = (state.is_live && state.limit_turns > 0u)
                ? (state.limit_turns / ReplayActivityCurve::kTurnsPerSecond)
                : (total_turns / ReplayActivityCurve::kTurnsPerSecond);
            const std::string cur_str = ReplayActivityCurve::format_clock(cur_sec);
            const int32_t ty = cr.y + (cr.h - font_cell_height(FontSize::Px12)) / 2;
            if (state.state == ReplayState::Jumping) {
                const std::string jmp = "Seek " + std::to_string(std::clamp(state.jump_percent, 0, 100)) + "%";
                renderer.draw_text_squeezed(jmp, cr.x, ty, kGoldBright, FontSize::Px12, cr.w);
            } else if (state.is_live && state.at_live_edge && state.state == ReplayState::Playing) {
                renderer.draw_text_squeezed(cur_str + " LIVE", cr.x, ty, kTextPrimary, FontSize::Px12, cr.w);
            } else {
                const int32_t cw = renderer.get_text_width(cur_str, FontSize::Px12);
                renderer.draw_text(cur_str, cr.x, ty, kTextPrimary, FontSize::Px12);
                const std::string tot_str = " / " + ReplayActivityCurve::format_clock(lim_sec);
                renderer.draw_text_squeezed(tot_str, cr.x + cw, ty, kTextMuted, FontSize::Px12,
                                            std::max(12, cr.w - cw));
            }
        }

        for (size_t i = 0; i < 5u; ++i) {
            const LayoutRect& sr = layout_.btn_speeds[i];
            const Control c = static_cast<Control>(static_cast<uint8_t>(Control::Speed0) + static_cast<uint8_t>(i));
            const bool active = (state.speed_100 == ReplayDockLayout::kSpeeds100[i]);
            const bool hov = (hovered_ == c);
            const bool prs = (pressed_ == c);
            draw_pill_bg(renderer, sr, hov, prs, active, kGold, kBtnActiveGold);
            const std::string lbl(kSpeedLabels[i]);
            const int32_t max_w = std::max(8, sr.w - 4);
            const int32_t tw = std::min(max_w, renderer.get_text_width(lbl, FontSize::Px10));
            const int32_t tx = sr.x + (sr.w - tw) / 2;
            const int32_t ty = sr.y + (sr.h - font_cell_height(FontSize::Px10)) / 2 + (prs ? 1 : 0);
            const ColorRGBA col = active ? kGoldBright : (hov ? kTextPrimary : kTextSecondary);
            renderer.draw_text_squeezed(lbl, tx, ty, col, FontSize::Px10, max_w);
        }
    }
}

}  // namespace ants::app::hud_3d
