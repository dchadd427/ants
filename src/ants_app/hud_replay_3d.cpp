#include "ants_app/hud_replay_3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "ants_app/text_layout.hpp"

namespace ants::app::hud_3d {

namespace {

inline void fnv1a_u64(uint64_t& h, uint64_t v) noexcept {
    for (int i = 0; i < 8; ++i) {
        h ^= (v >> (i * 8)) & 0xFFu;
        h *= 1099511628211ull;
    }
}

inline uint32_t float_bits(float f) noexcept {
    uint32_t bits = 0u;
    std::memcpy(&bits, &f, sizeof(bits));
    return bits;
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
    signature_ = 0u;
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
    signature_ = 0u;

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

    uint64_t sig = 1469598103934665603ull;
    fnv1a_u64(sig, static_cast<uint64_t>(total_turns_));
    fnv1a_u64(sig, static_cast<uint64_t>(bucket_seconds_));
    fnv1a_u64(sig, static_cast<uint64_t>(float_bits(peak_smoothed_)));
    fnv1a_u64(sig, full_stats_ ? 1u : 0u);
    for (float y : ys_) fnv1a_u64(sig, static_cast<uint64_t>(float_bits(y)));
    signature_ = (sig == 0u) ? 1u : sig;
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
                                           bool is_live,
                                           bool fog_of_war_enabled) noexcept {
    ReplayDockLayout out;
    out.panel = bounds;
    if (bounds.w < 220 || bounds.h < 68) return out;

    const int32_t pad_x = 10;
    const int32_t inner_x = bounds.x + pad_x;
    const int32_t inner_w = std::max(80, bounds.w - pad_x * 2);

    // Row 1 (Top): Single player-name row — Status badge + Follow-Cam pills (Free | Auto | Lock | Active Colonies).
    // When Fog of War is off, omit Row 1b completely so the activity curve gets extra vertical breathing room.
    const int32_t pad_y = fog_of_war_enabled
        ? (bounds.h < 96 ? 1 : 6)
        : (bounds.h < 88 ? 2 : 6);
    const int32_t kRowH = fog_of_war_enabled
        ? (bounds.h < 96 ? std::clamp((bounds.h - 31) / 3, 10, 20) : 20)
        : (bounds.h < 88 ? std::clamp((bounds.h - 32) / 2, 12, 20) : 20);
    const int32_t top_y = bounds.y + pad_y;
    const int32_t badge_w = is_live ? 60 : 66;
    out.badge = LayoutRect{inner_x, top_y, badge_w, kRowH};

    int32_t active_seats = 0;
    for (uint8_t s = 0; s < 4u; ++s) {
        if (((roster_mask >> s) & 1u) != 0u) ++active_seats;
    }

    constexpr int32_t kPillGap = 3;
    constexpr int32_t kDividerGap = 7;
    const int32_t free_w = (inner_w < 420) ? 30 : 36;
    const int32_t auto_w = (inner_w < 420) ? 34 : 40;
    const int32_t lock_w = (inner_w < 460) ? 22 : 48;
    const int32_t cam_avail = std::max(80, inner_w - badge_w - 8);
    const int32_t gaps = active_seats > 0 ? kDividerGap + (active_seats - 1) * kPillGap : 0;
    const int32_t fixed_w = free_w + kPillGap + auto_w + kPillGap + lock_w + gaps;
    const int32_t max_seat_fit = (active_seats > 0) ? ((cam_avail - fixed_w) / active_seats) : 0;
    const int32_t min_seat_w = std::min(36, std::max(14, max_seat_fit));
    const int32_t seat_w = (active_seats > 0)
        ? std::clamp(max_seat_fit, min_seat_w, 74)
        : 0;
    const int32_t total_cam_w = fixed_w + active_seats * seat_w;
    int32_t cx = inner_x + inner_w - total_cam_w;
    if (cx < out.badge.right() + 6) cx = out.badge.right() + 6;

    out.btn_free = LayoutRect{cx, top_y, free_w, kRowH};
    cx = out.btn_free.right() + kPillGap;
    out.btn_auto = LayoutRect{cx, top_y, auto_w, kRowH};
    cx = out.btn_auto.right() + kPillGap;
    out.btn_lock = LayoutRect{cx, top_y, lock_w, kRowH};
    cx = out.btn_lock.right() + kDividerGap;

    for (uint8_t s = 0; s < 4u; ++s) {
        const size_t idx = static_cast<size_t>(s);
        if (((roster_mask >> s) & 1u) != 0u && seat_w > 0) {
            out.btn_players[idx] = LayoutRect{cx, top_y, seat_w, kRowH};
            cx += seat_w + kPillGap;
        } else {
            out.btn_players[idx] = LayoutRect{};
        }
    }

    // Row 1b (ONLY when Fog of War is enabled): Compact Vision POV strip ([VISION] [All] | team-colored eye toggles
    // aligned beneath each player pill, never duplicating player names across two rows).
    int32_t graph_y = top_y + kRowH + 4;
    if (fog_of_war_enabled) {
        const int32_t vision_y = top_y + kRowH + 3;
        const int32_t kVisionH = std::min(16, kRowH);
        out.vision_label = LayoutRect{inner_x, vision_y, badge_w, kVisionH};
        const int32_t all_w = free_w;
        const int32_t all_right = (active_seats > 0) ? out.btn_lock.right() : (inner_x + inner_w);
        const int32_t all_x = std::max(out.vision_label.right() + 4, all_right - all_w);
        out.btn_vision_all = LayoutRect{all_x, vision_y, std::max(16, all_right - all_x), kVisionH};
        for (uint8_t s = 0; s < 4u; ++s) {
            const size_t idx = static_cast<size_t>(s);
            if (((roster_mask >> s) & 1u) != 0u && out.btn_players[idx].w > 0) {
                out.btn_vision_players[idx] = LayoutRect{out.btn_players[idx].x, vision_y, out.btn_players[idx].w, kVisionH};
            } else {
                out.btn_vision_players[idx] = LayoutRect{};
            }
        }
        graph_y = vision_y + kVisionH + 4;
    }

    // Row 2: Reserve the rail and its two-pixel hit padding before sizing the graph.
    const int32_t bot_y = bounds.bottom() - pad_y - kRowH;
    constexpr int32_t kRailH = 10;
    const int32_t available_h = bot_y - kRailH - graph_y;
    const int32_t graph_h = std::max(8, available_h - 2);
    const int32_t rail_y = graph_y + graph_h;
    out.activity_area = LayoutRect{inner_x, graph_y, inner_w, graph_h};
    out.scrubber_rail = LayoutRect{inner_x, rail_y, inner_w, kRailH};
    out.scrubber_hit = LayoutRect{inner_x - 4, graph_y - 2, inner_w + 8, graph_h + kRailH + 4};

    // Row 3 (Bottom): Video transport (-10s, Play/Pause, +10s/Go Live) + Clock + Speed pills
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

void ReplayDock3D::set_bounds(const LayoutRect& bounds,
                              uint8_t roster_mask,
                              bool is_live,
                              bool fog_of_war_enabled) noexcept {
    layout_ = ReplayDockLayout::compute(bounds, roster_mask, is_live, fog_of_war_enabled);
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
        case Control::Lock:     return layout_.btn_lock;
        case Control::Player0:  return layout_.btn_players[0];
        case Control::Player1:  return layout_.btn_players[1];
        case Control::Player2:  return layout_.btn_players[2];
        case Control::Player3:  return layout_.btn_players[3];
        case Control::VisionAll:     return layout_.btn_vision_all;
        case Control::VisionPlayer0: return layout_.btn_vision_players[0];
        case Control::VisionPlayer1: return layout_.btn_vision_players[1];
        case Control::VisionPlayer2: return layout_.btn_vision_players[2];
        case Control::VisionPlayer3: return layout_.btn_vision_players[3];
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

ReplayDock3D::Control ReplayDock3D::hit_control(int32_t x, int32_t y, uint8_t roster_mask, bool show_vision) const noexcept {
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
    if (layout_.btn_lock.contains(x, y)) return Control::Lock;
    if (show_vision && layout_.btn_vision_all.w > 0 && layout_.btn_vision_all.contains(x, y)) {
        return Control::VisionAll;
    }
    for (uint8_t s = 0; s < 4u; ++s) {
        if ((roster_mask & static_cast<uint8_t>(1u << s)) == 0u) continue;
        const size_t idx = static_cast<size_t>(s);
        if (show_vision && layout_.btn_vision_players[idx].w > 0 && layout_.btn_vision_players[idx].contains(x, y)) {
            return static_cast<Control>(static_cast<uint8_t>(Control::VisionPlayer0) + s);
        }
        if (layout_.btn_players[idx].contains(x, y)) {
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

    const Control hit = hit_control(x, y, state.roster_mask, state.show_vision_controls());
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
        case Control::Lock:
            out_cmd = ReplayDockCommand{ReplayDockCommandKind::ToggleCameraLock, state.camera_locked ? 0 : 1};
            return true;
        case Control::Player0:
        case Control::Player1:
        case Control::Player2:
        case Control::Player3: {
            const int seat = static_cast<int>(static_cast<uint8_t>(was_pressed) - static_cast<uint8_t>(Control::Player0));
            out_cmd = ReplayDockCommand{ReplayDockCommandKind::SetFollowTarget, seat};
            return true;
        }
        case Control::VisionAll:
            if (state.show_vision_controls()) {
                out_cmd = ReplayDockCommand{ReplayDockCommandKind::SetVisionSeat, kReplayVisionAll};
            }
            return true;
        case Control::VisionPlayer0:
        case Control::VisionPlayer1:
        case Control::VisionPlayer2:
        case Control::VisionPlayer3: {
            if (state.show_vision_controls()) {
                const int seat = static_cast<int>(static_cast<uint8_t>(was_pressed) - static_cast<uint8_t>(Control::VisionPlayer0));
                out_cmd = ReplayDockCommand{ReplayDockCommandKind::SetVisionSeat,
                                            state.vision_seat == seat ? kReplayVisionAll : seat};
            }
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
    hovered_ = hit_control(x, y, state.roster_mask, state.show_vision_controls());
    return shields_point(x, y);
}

}  // namespace ants::app::hud_3d
