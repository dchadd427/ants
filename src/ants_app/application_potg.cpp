// Play of the Game (POTG) cinema time-remapping, attributed live-action speed guards, wall-time
// speed slewing, and subject-locked broadcast camera tracking (docs/REPLAYS.md "Highlight playback").

#include <algorithm>
#include <array>
#include <cmath>

#include "ants_app/application.hpp"

namespace ants::app {

namespace {

// Shared Play of the Game time-remapping constants (20 turns = 1.0 s).
// Kills log at RemoveAnt (after melee swing + knockback flight + death clip), while Thief raids log
// at the start of the 70-turn infiltrate/emerge clip (atcr501). Per-beat Focus timelines align
// slow-motion directly to the actual visible animations rather than fixed post-removal holds.
constexpr uint32_t kPotgPreRollTurns = 48u;               // 2.40 s fallback pre-roll for synthetic plays
constexpr uint32_t kPotgSetupLeadTurns = 14u;             // 0.70 s approach before first visible hit/raid/blast
constexpr uint32_t kPotgMaxPreLeadTurns = 200u;           // cap clip pull-back at 10.0 s before play.turn
constexpr uint32_t kPotgOutroTurns = 20u;                 // 1.00 s sim (~1.08-1.21 s wall) crisp outro after last visible anim
constexpr uint32_t kPotgMaxClipTurns = 128u * MatchReport::kTurnsPerSecond;
constexpr double kPotgShortGapMaxTurns = 34.0;            // <= 1.70 s gaps stay calm (1.15x) instead of brief FF whips
constexpr double kPotgRampTurns = 6.0;                    // base scheduled basin transition (scales up for high-speed braking)
constexpr double kPotgOutroEaseTurns = 7.0;               // crisp 0.35 s sim C0-continuous outro ease to 1.00x
constexpr double kPotgClearHalfWPx = 8.5 * 32.0;          // clear 1.65x broadcast half-width (960/1.65/2 minus margin)
constexpr double kPotgClearHalfHPx = 4.5 * 32.0;          // clear 1.65x broadcast half-height below 46px banner

double potg_smoothstep(double x) noexcept {
    const double u = std::clamp(x, 0.0, 1.0);
    return u * u * (3.0 - 2.0 * u);
}

void potg_beat_bounds(const MatchReport::Play::Focus& ev, double& out_start, double& out_end) noexcept {
    using Kind = MatchReport::Play::FocusKind;
    const double t = static_cast<double>(ev.turn);
    switch (ev.kind) {
        case Kind::Kill:
        case Kind::Drown: {
            out_end = ev.vis_end_turn > 0u ? static_cast<double>(ev.vis_end_turn) : t;
            const double fatal = ev.vis_start_turn > 0u
                ? static_cast<double>(ev.vis_start_turn)
                : std::max(0.0, out_end - (ev.kind == Kind::Drown ? 55.0 : 36.0));
            out_start = fatal;
            for (uint8_t h = 0u; h < ev.setup_hit_count && h < ev.setup_hits.size(); ++h) {
                if (ev.setup_hits[h] > 0u) {
                    out_start = std::min(out_start, static_cast<double>(ev.setup_hits[h]));
                }
            }
            out_start = std::max(0.0, out_start - 4.0);
            break;
        }
        case Kind::Bomb:
            out_start = ev.vis_start_turn > 0u ? static_cast<double>(ev.vis_start_turn) : std::max(0.0, t - 3.0);
            out_end = ev.vis_end_turn > 0u ? static_cast<double>(ev.vis_end_turn) : (t + (ev.lethal ? 36.0 : 15.0));
            break;
        case Kind::Fire:
            out_start = ev.vis_start_turn > 0u ? static_cast<double>(ev.vis_start_turn) : std::max(0.0, t - 3.0);
            out_end = ev.vis_end_turn > 0u ? static_cast<double>(ev.vis_end_turn) : (t + 16.0);
            break;
        case Kind::Raid:
            out_start = ev.vis_start_turn > 0u ? static_cast<double>(ev.vis_start_turn) : std::max(0.0, t - 8.0);
            out_end = ev.vis_end_turn > ev.turn ? static_cast<double>(ev.vis_end_turn) : (t + 84.0);
            break;
        case Kind::Generic:
        default:
            out_start = std::max(0.0, t - 30.0);
            out_end = t;
            break;
    }
}

bool potg_ant_in_clear_frame(const sim::AntSnapshot& ant, AutoCamera::Point focus) noexcept {
    return std::abs(static_cast<double>(ant.px) - focus.x) <= kPotgClearHalfWPx &&
           std::abs(static_cast<double>(ant.py) - focus.y) <= kPotgClearHalfHPx;
}

bool potg_ant_is_burn_overlay(const sim::AntSnapshot& ant) noexcept {
    return ant.state == sim::UnitState::Burn || ant.burn_elapsed_ms >= 0;
}

}  // namespace

Application::PotgClip Application::potg_clip(const MatchReport::Play& play, uint32_t total) noexcept {
    // Pull clip start ahead of the earliest visible setup hit / strike / blast / raid so the final
    // 2-3 hits and approach play out cleanly, and extend clip end past the latest visible animation
    // completion (death, drown, bomb blast, or full Thief dive + emerge + loot carry) plus a crisp ~1.1s outro.
    uint32_t earliest_vis = play.turn;
    bool have_vis_start = false;
    uint32_t latest_vis = std::max({play.turn, play.peak_turn, play.end_turn});
    for (const auto& ev : play.focus) {
        if (ev.vis_start_turn > 0u) {
            earliest_vis = have_vis_start ? std::min(earliest_vis, ev.vis_start_turn) : ev.vis_start_turn;
            have_vis_start = true;
        }
        for (uint8_t h = 0u; h < ev.setup_hit_count && h < ev.setup_hits.size(); ++h) {
            if (ev.setup_hits[h] > 0u) {
                earliest_vis = have_vis_start ? std::min(earliest_vis, ev.setup_hits[h]) : ev.setup_hits[h];
                have_vis_start = true;
            }
        }
        latest_vis = std::max(latest_vis, std::max(ev.turn, ev.vis_end_turn));
    }
    uint32_t raw_start = 0u;
    if (have_vis_start) {
        const uint32_t vis_lead = earliest_vis > kPotgSetupLeadTurns ? (earliest_vis - kPotgSetupLeadTurns) : 0u;
        const uint32_t floor_start = play.turn > kPotgMaxPreLeadTurns ? (play.turn - kPotgMaxPreLeadTurns) : 0u;
        const uint32_t default_start = play.turn > kPotgPreRollTurns ? (play.turn - kPotgPreRollTurns) : 0u;
        raw_start = std::max(floor_start, std::min(vis_lead, default_start));
    } else {
        raw_start = play.turn > kPotgPreRollTurns ? (play.turn - kPotgPreRollTurns) : 0u;
    }
    const uint32_t start = std::min(raw_start, total);
    const uint32_t limit = start + std::min(total - start, kPotgMaxClipTurns);
    const uint32_t last = std::min(limit, latest_vis);
    return {start, last + std::min(limit - last, kPotgOutroTurns)};
}

bool Application::potg_raid_phase_hidden(double elapsed_turns) noexcept {
    // Matches units_3d.cpp Thief raid (atcr501, 3.51 s) underground skip where burrow_depth > 0.94f:
    // completely hidden underground from 2.764 s to 3.241 s (~55.3 to ~64.8 turns after raid start).
    const double t_sec = elapsed_turns / static_cast<double>(MatchReport::kTurnsPerSecond);
    return t_sec >= 2.764 && t_sec <= 3.241;
}

float Application::potg_slew_speed(float current, float target, float dt) noexcept {
    const float cur = std::clamp(current, 0.25f, 12.0f);
    const float tgt = std::clamp(target, 0.25f, 12.0f);
    const float dt_s = std::clamp(dt, 0.0f, 0.050f);
    if (dt_s <= 0.0f || std::abs(tgt - cur) < 1e-4f) return tgt;
    // Wall-time log-space slew: crisp ~0.18 s deceleration into visible action, smooth ~0.28 s acceleration out.
    const float rate = (tgt < cur) ? 14.0f : 8.0f;
    const float alpha = 1.0f - std::exp(-rate * dt_s);
    const float next = std::exp(std::log(cur) + (std::log(tgt) - std::log(cur)) * alpha);
    return (std::abs(next - tgt) < 0.01f) ? tgt : std::clamp(next, 0.25f, 12.0f);
}

float Application::potg_live_action_speed(const MatchReport::Play& play,
                                          const sim::WorldState& world,
                                          AutoCamera::Point focus,
                                          double turn) noexcept {
    using Kind = MatchReport::Play::FocusKind;
    constexpr float kNoCap = 12.0f;
    float cap = kNoCap;
    const uint8_t hero_seat = play.seat & 3u;

    bool has_attributed_beats = false;
    bool in_unattributed_window = play.focus.empty();
    bool raid_hidden_now = false;
    for (const auto& ev : play.focus) {
        if (ev.subject_id != 0u) has_attributed_beats = true;
        double ev_s = 0.0, ev_e = 0.0;
        potg_beat_bounds(ev, ev_s, ev_e);
        if (ev.subject_id == 0u && turn >= ev_s - 8.0 && turn <= ev_e + 12.0) {
            in_unattributed_window = true;
        }
        if (ev.kind == Kind::Raid && potg_raid_phase_hidden(turn - static_cast<double>(ev.turn))) {
            raid_hidden_now = true;
        }
    }

    for (const sim::AntSnapshot& ant : world.ants) {
        const bool is_burn = potg_ant_is_burn_overlay(ant);
        // Never skip frozen dud-bomb Burn ants (units_3d.cpp renders BlownUp while ant.frozen is true).
        if (ant.frozen && !is_burn) continue;

        const bool is_death_or_drown =
            ant.state == sim::UnitState::Dead ||
            ant.state == sim::UnitState::Drowning ||
            ant.action == sim::AntUnit::kActionDeath ||
            ant.action == sim::AntUnit::kActionDrown ||
            ant.is_drowning;
        const bool is_blast_or_knock =
            ant.state == sim::UnitState::Knockback ||
            ant.action == sim::AntUnit::kActionBlast ||
            ant.action == sim::AntUnit::kActionBlown ||
            is_burn;
        const bool is_hit_flinch =
            ant.state == sim::UnitState::Flinch ||
            ant.action == sim::AntUnit::kActionHit;
        const bool is_raid =
            ant.action == sim::AntUnit::kActionRaid ||
            ant.state == sim::UnitState::Infiltrating;

        // 1. Direct participant attribution: track the exact featured victim/raider IDs so deaths,
        //    fatal flights, dud-bomb burns, final setup hits, and visible Thief dives never fast-forward,
        //    while ignoring unrelated enemy-vs-enemy, 2v2 allied, or off-screen noise.
        bool matched_subject = false;
        for (const auto& ev : play.focus) {
            if (ev.subject_id == 0u || ev.subject_id != ant.id) continue;
            double ev_s = 0.0, ev_e = 0.0;
            potg_beat_bounds(ev, ev_s, ev_e);
            if (turn < ev_s - 6.0 || turn > ev_e + 24.0) continue;
            matched_subject = true;
            if (ev.kind == Kind::Kill || ev.kind == Kind::Drown) {
                if (is_death_or_drown || is_blast_or_knock || (ant.hp == 0u && is_hit_flinch)) {
                    cap = std::min(cap, 0.50f);
                } else if (is_hit_flinch) {
                    const double fatal_t = ev.vis_start_turn > 0u ? static_cast<double>(ev.vis_start_turn) : (ev_e - 36.0);
                    bool in_setup = (turn >= fatal_t - 4.0);
                    for (uint8_t h = 0u; h < ev.setup_hit_count && h < ev.setup_hits.size(); ++h) {
                        const double ht = static_cast<double>(ev.setup_hits[h]);
                        if (ht > 0.0 && turn >= ht - 2.0 && turn <= ht + 28.0) {
                            in_setup = true;
                            break;
                        }
                    }
                    if (in_setup) cap = std::min(cap, 0.75f);
                }
            } else if (ev.kind == Kind::Bomb || ev.kind == Kind::Fire) {
                if (is_death_or_drown || is_blast_or_knock) {
                    const float trap_spd = ev.lethal ? 0.50f : (play.kills == 0u ? 0.75f : 0.95f);
                    cap = std::min(cap, trap_spd);
                }
            } else if (ev.kind == Kind::Raid) {
                if (is_raid) {
                    const double rel = turn - static_cast<double>(ev.turn);
                    if (!potg_raid_phase_hidden(rel)) {
                        cap = std::min(cap, rel >= 30.0 ? 0.60f : 0.85f);
                    }
                }
            }
        }
        if (matched_subject) continue;

        // 2. Fallback for unattributed/synthetic plays (subject_id == 0): strictly gated to the clear
        //    rectangular 1.65x broadcast viewport (8.5 x 4.5 tiles) and active beat windows.
        if (!potg_ant_in_clear_frame(ant, focus)) continue;
        if (ant.player_id == hero_seat && is_raid && !raid_hidden_now && !has_attributed_beats) {
            cap = std::min(cap, 0.65f);
        } else if (in_unattributed_window && !has_attributed_beats &&
                   (is_death_or_drown || is_blast_or_knock)) {
            if (play.focus.empty() || ant.player_id != hero_seat) {
                cap = std::min(cap, 0.50f);
            }
        }
    }
    return cap;
}

float Application::potg_speed(double turn, const MatchReport::Play& play, bool live_physics_drama) noexcept {
    // Event-aligned cinema time-remapping driven by actual visible animation intervals:
    //   - Kills / Drowns: final 2-3 setup hits at 0.80x, fatal strike/flight at 0.55x-0.65x,
    //     complete death/drown animation at 0.50x, releasing cleanly at removal with zero empty tail.
    //   - Lethal bombs / fires: 0.50x across the full blast + death; non-lethal traps: tight 0.75x
    //     (pure bomb chain) or 0.95x (inside kill highlight) covering only the explosion & flight arc.
    //   - Thief raids: 0.85x pry-yanks -> 0.60x cap-pop & headfirst dive -> 1.75x hidden underground
    //     phase -> 0.65x pop-out emergence carrying stolen points.
    //   - Short intra-duel gaps (<= 1.7 s) stay calm at 1.15x; longer travel gaps fast-forward at 3x-12x.
    using Kind = MatchReport::Play::FocusKind;
    constexpr double kPreRollSpeed = 2.5;
    constexpr double kMinFastSpeed = 3.0;
    constexpr double kMaxFastSpeed = 12.0;
    constexpr double kShortGapSpeed = 1.15;
    constexpr double kRaidHiddenSpeed = 1.75;
    constexpr double kTargetWallSec = 13.5;
    constexpr double kPreRollWallSec = 0.55;

    if (live_physics_drama) return 0.50f;

    struct SpeedWindow {
        double start{0.0};
        double end{0.0};
        double speed{1.0};
    };
    std::array<SpeedWindow, 64> windows{};
    size_t win_count = 0u;
    std::array<SpeedWindow, 32> bridges{};
    size_t bridge_count = 0u;

    auto push_win = [&](double s, double e, double spd) noexcept {
        if (win_count >= windows.size()) return;
        s = std::max(0.0, s);
        e = std::max(s, e);
        windows[win_count++] = SpeedWindow{s, e, spd};
    };
    auto push_bridge = [&](double s, double e, double spd) noexcept {
        if (bridge_count >= bridges.size() || e <= s) return;
        bridges[bridge_count++] = SpeedWindow{std::max(0.0, s), e, spd};
    };

    const auto& events = play.focus;
    double last_vis_end = static_cast<double>(std::max({play.turn, play.peak_turn, play.end_turn}));
    double outro_start_spd = 0.75;

    if (events.empty()) {
        const double peak = static_cast<double>(play.peak_turn);
        last_vis_end = peak;
        outro_start_spd = 0.75;
        push_win(peak - 30.0, peak, 0.75);
    } else {
        last_vis_end = 0.0;
        for (const auto& ev : events) {
            double ev_s = 0.0, ev_e = 0.0;
            potg_beat_bounds(ev, ev_s, ev_e);
            double ev_tail_spd = 0.75;
            switch (ev.kind) {
                case Kind::Kill:
                case Kind::Drown: {
                    const double vis_end = ev_e;
                    const double fatal_start = ev.vis_start_turn > 0u
                        ? static_cast<double>(ev.vis_start_turn)
                        : std::max(0.0, vis_end - (ev.kind == Kind::Drown ? 55.0 : 36.0));
                    const double raw_death = ev.death_start_turn > 0u
                        ? static_cast<double>(ev.death_start_turn)
                        : std::max(0.0, vis_end - (ev.kind == Kind::Drown ? 45.0 : 18.0));
                    const double death_start = std::clamp(raw_death, fatal_start, vis_end);
                    for (uint8_t h = 0u; h < ev.setup_hit_count && h < ev.setup_hits.size(); ++h) {
                        const double ht = static_cast<double>(ev.setup_hits[h]);
                        if (ht > 0.0 && ht + 3.0 < fatal_start) {
                            push_win(ht - 4.0, std::min(ht + 24.0, fatal_start), 0.80);
                        }
                    }
                    const double strike_spd = (ev.dramatic || ev.kind == Kind::Drown) ? 0.55 : 0.65;
                    push_win(fatal_start - 4.0, death_start, strike_spd);
                    push_win(death_start, vis_end, 0.50);
                    ev_tail_spd = 0.50;
                    break;
                }
                case Kind::Bomb:
                    if (ev.lethal) {
                        push_win(ev_s, ev_e, 0.50);
                        ev_tail_spd = 0.50;
                    } else {
                        const double non_lethal_spd = (play.kills == 0u) ? 0.75 : 0.95;
                        push_win(ev_s, ev_e, non_lethal_spd);
                        ev_tail_spd = non_lethal_spd;
                    }
                    break;
                case Kind::Fire: {
                    const double fire_spd = ev.lethal ? 0.50 : (play.kills == 0u ? 0.75 : 0.95);
                    push_win(ev_s, ev_e, fire_spd);
                    ev_tail_spd = fire_spd;
                    break;
                }
                case Kind::Raid: {
                    const double t0 = static_cast<double>(ev.turn);
                    const double hide_s = t0 + 2.764 * static_cast<double>(MatchReport::kTurnsPerSecond);
                    const double hide_e = t0 + 3.241 * static_cast<double>(MatchReport::kTurnsPerSecond);
                    push_win(ev_s, t0 + 32.0, 0.85);
                    push_win(t0 + 32.0, hide_s, 0.60);
                    push_bridge(hide_s, hide_e, kRaidHiddenSpeed);
                    push_win(hide_e, ev_e, 0.65);
                    ev_tail_spd = 0.65;
                    break;
                }
                case Kind::Generic:
                default:
                    push_win(ev_s, ev_e, ev.dramatic ? 0.50 : 0.75);
                    ev_tail_spd = ev.dramatic ? 0.50 : 0.75;
                    break;
            }
            if (ev_e > last_vis_end) {
                last_vis_end = ev_e;
                outro_start_spd = ev_tail_spd;
            } else if (ev_e == last_vis_end) {
                outro_start_spd = std::min(outro_start_spd, ev_tail_spd);
            }
        }
    }

    // Crisp C0-continuous outro after the final visible animation finishes: immediately begins easing
    // from the final beat's speed back to 1.00x over 0.35 s sim (~1.06-1.15 s total outro wall time).
    if (turn >= last_vis_end) {
        const double ease = potg_smoothstep((turn - last_vis_end) / kPotgOutroEaseTurns);
        return static_cast<float>(outro_start_spd + (1.0 - outro_start_spd) * ease);
    }

    std::sort(windows.begin(), windows.begin() + static_cast<std::ptrdiff_t>(win_count),
              [](const SpeedWindow& a, const SpeedWindow& b) { return a.start < b.start; });

    const double tps = static_cast<double>(MatchReport::kTurnsPerSecond);
    const double first_win_start = win_count > 0u ? windows[0].start : last_vis_end;
    double beat_wall_sec = 0.0;
    double gap_turns = 0.0;
    if (win_count > 0u) {
        double seg_s = windows[0].start;
        double seg_e = windows[0].end;
        double seg_spd = windows[0].speed;
        for (size_t i = 1u; i < win_count; ++i) {
            if (windows[i].start <= seg_e) {
                seg_e = std::max(seg_e, windows[i].end);
                seg_spd = std::min(seg_spd, windows[i].speed);
            } else {
                beat_wall_sec += (seg_e - seg_s) / (tps * std::max(0.50, seg_spd));
                const double gap = windows[i].start - seg_e;
                bool covered_by_raid = false;
                for (size_t b = 0u; b < bridge_count; ++b) {
                    if (bridges[b].start <= seg_e + 1.0 && bridges[b].end >= windows[i].start - 1.0) {
                        covered_by_raid = true;
                        break;
                    }
                }
                if (covered_by_raid) {
                    beat_wall_sec += gap / (tps * kRaidHiddenSpeed);
                } else if (gap <= kPotgShortGapMaxTurns) {
                    push_bridge(seg_e, windows[i].start, kShortGapSpeed);
                    beat_wall_sec += gap / (tps * kShortGapSpeed);
                } else {
                    gap_turns += gap;
                }
                seg_s = windows[i].start;
                seg_e = windows[i].end;
                seg_spd = windows[i].speed;
            }
        }
        beat_wall_sec += (seg_e - seg_s) / (tps * std::max(0.50, seg_spd));
    }

    const double fixed_wall_sec = kPreRollWallSec + beat_wall_sec + 1.15;
    const double gap_wall_budget = std::clamp(kTargetWallSec - fixed_wall_sec, 1.5, 4.8);
    const double raw_fast = gap_turns > 0.0 ? ((gap_turns / tps) / gap_wall_budget) : kMinFastSpeed;
    const double fast_speed = std::clamp(raw_fast, kMinFastSpeed, kMaxFastSpeed);

    double cruise = (turn < first_win_start) ? kPreRollSpeed : fast_speed;
    for (size_t b = 0u; b < bridge_count; ++b) {
        if (turn >= bridges[b].start && turn <= bridges[b].end) {
            cruise = std::min(cruise, bridges[b].speed);
        }
    }

    double spd = cruise;
    for (size_t i = 0u; i < win_count; ++i) {
        const auto& w = windows[i];
        // Scale braking lead-in distance with cruise speed so high-speed 6x-12x travel always finishes
        // decelerating smoothly before the visible hit/blast/death/dive window begins.
        const double ramp_in = std::max(kPotgRampTurns, std::max(0.0, cruise - w.speed) * 1.75);
        if (turn >= w.start && turn <= w.end) {
            spd = std::min(spd, w.speed);
        } else if (turn >= w.start - ramp_in && turn < w.start) {
            const double u = potg_smoothstep((w.start - turn) / ramp_in);
            spd = std::min(spd, w.speed + (cruise - w.speed) * u);
        } else if (turn > w.end && turn <= w.end + kPotgRampTurns) {
            const double u = potg_smoothstep((turn - w.end) / kPotgRampTurns);
            spd = std::min(spd, w.speed + (cruise - w.speed) * u);
        }
    }
    return static_cast<float>(spd);
}

// Interpolate smoothly along the winning seat's chronological local beats across multi-beat RTS chains,
// pre-positioning across [prev_end, next_start] so the camera arrives before the next visible strike lands.
AutoCamera::Point Application::potg_focus(const MatchReport::Play& play, double turn) noexcept {
    if (play.focus.empty()) {
        return {32.0 * static_cast<double>(play.tile_x) + 16.0,
                32.0 * static_cast<double>(play.tile_y) + 16.0};
    }

    const auto& events = play.focus;
    auto centroid_at = [&](uint32_t key_turn) -> AutoCamera::Point {
        double sx = 0.0;
        double sy = 0.0;
        double sw = 0.0;
        for (const auto& ev : events) {
            if (ev.turn != key_turn) continue;
            const double w = static_cast<double>(std::max<int64_t>(1, ev.weight));
            sx += (32.0 * static_cast<double>(ev.x) + 16.0) * w;
            sy += (32.0 * static_cast<double>(ev.y) + 16.0) * w;
            sw += w;
        }
        if (sw <= 0.0) {
            return {32.0 * static_cast<double>(play.tile_x) + 16.0,
                    32.0 * static_cast<double>(play.tile_y) + 16.0};
        }
        return {sx / sw, sy / sw};
    };

    auto beat_arrive = [](const MatchReport::Play::Focus& ev) noexcept -> double {
        if (ev.vis_start_turn == 0u && ev.setup_hit_count == 0u) return static_cast<double>(ev.turn);
        double s = 0.0, e = 0.0;
        potg_beat_bounds(ev, s, e);
        return s;
    };
    auto beat_depart = [](const MatchReport::Play::Focus& ev) noexcept -> double {
        if (ev.vis_end_turn == 0u) return static_cast<double>(ev.turn);
        return static_cast<double>(std::max(ev.turn, ev.vis_end_turn));
    };

    if (turn <= beat_arrive(events.front())) {
        return centroid_at(events.front().turn);
    }
    if (turn >= beat_depart(events.back())) {
        return centroid_at(events.back().turn);
    }

    // Walk adjacent distinct-turn groups so pre-positioning finishes by the next beat's visible start.
    size_t idx = 0u;
    while (idx < events.size()) {
        const uint32_t cur_turn = events[idx].turn;
        double cur_depart = beat_depart(events[idx]);
        size_t next_idx = idx + 1u;
        while (next_idx < events.size() && events[next_idx].turn == cur_turn) {
            cur_depart = std::max(cur_depart, beat_depart(events[next_idx]));
            ++next_idx;
        }
        if (next_idx >= events.size()) return centroid_at(cur_turn);
        const uint32_t next_turn = events[next_idx].turn;
        double next_arrive = beat_arrive(events[next_idx]);
        for (size_t j = next_idx + 1u; j < events.size() && events[j].turn == next_turn; ++j) {
            next_arrive = std::min(next_arrive, beat_arrive(events[j]));
        }
        if (turn <= next_arrive) {
            const AutoCamera::Point p0 = centroid_at(cur_turn);
            if (turn <= cur_depart) return p0;
            const AutoCamera::Point p1 = centroid_at(next_turn);
            const double t0 = cur_depart;
            const double t1 = (next_arrive > t0 + 1.0) ? next_arrive : static_cast<double>(next_turn);
            if (t1 <= t0) return p1;
            const double u = std::clamp((turn - t0) / (t1 - t0), 0.0, 1.0);
            const double ease = u * u * (3.0 - 2.0 * u);
            return {p0.x + (p1.x - p0.x) * ease, p0.y + (p1.y - p0.y) * ease};
        }
        idx = next_idx;
    }
    return centroid_at(events.back().turn);
}

AutoCamera::Point Application::potg_live_focus(const MatchReport::Play& play,
                                               const sim::WorldState& world,
                                               double turn,
                                               float playback_speed) noexcept {
    using Kind = MatchReport::Play::FocusKind;
    const AutoCamera::Point anchor = potg_focus(play, turn);
    if (world.ants.empty()) return anchor;

    // Identify the active beat whose visible animation window covers `turn` (including 12-turn lead-in
    // so the camera frames the subject cleanly before the first hit/blast/dive begins).
    const MatchReport::Play::Focus* active_ev = nullptr;
    AutoCamera::Point beat_pt = anchor;
    double best_score = 1.0e9;
    for (const auto& ev : play.focus) {
        double ev_s = 0.0, ev_e = 0.0;
        potg_beat_bounds(ev, ev_s, ev_e);
        if (turn < ev_s - 12.0 || turn > ev_e + 6.0) continue;
        const double dist_mid = std::abs(turn - 0.5 * (ev_s + ev_e));
        const bool inside = (turn >= ev_s && turn <= ev_e);
        const double score = dist_mid + (inside ? 0.0 : 1000.0);
        if (score < best_score) {
            best_score = score;
            active_ev = &ev;
            beat_pt = {32.0 * static_cast<double>(ev.x) + 16.0,
                       32.0 * static_cast<double>(ev.y) + 16.0};
        }
    }

    // Subject-locked framing: directly track the active beat's exact victim/raider (`subject_id`)
    // including 0-HP dying ants, drowning ants, frozen dud-bomb Burn ants, and bomb victims even when
    // the Bomber walked away or traded out!
    if (active_ev != nullptr && active_ev->subject_id != 0u) {
        const sim::AntSnapshot* subject = nullptr;
        const sim::AntSnapshot* actor = nullptr;
        for (const sim::AntSnapshot& ant : world.ants) {
            const bool is_burn = potg_ant_is_burn_overlay(ant);
            if (ant.frozen && !is_burn) continue;
            if (ant.id == active_ev->subject_id) subject = &ant;
            if (active_ev->actor_id != 0u && ant.id == active_ev->actor_id) actor = &ant;
        }
        if (subject != nullptr) {
            const AutoCamera::Point subj_pt{static_cast<double>(subject->px), static_cast<double>(subject->py)};
            if (active_ev->kind == Kind::Raid) {
                return subj_pt;
            }
            if (actor != nullptr && actor != subject) {
                const AutoCamera::Point act_pt{static_cast<double>(actor->px), static_cast<double>(actor->py)};
                if (std::hypot(subj_pt.x - act_pt.x, subj_pt.y - act_pt.y) <= 8.0 * 32.0) {
                    return {subj_pt.x * 0.65 + act_pt.x * 0.35, subj_pt.y * 0.65 + act_pt.y * 0.35};
                }
            }
            return {subj_pt.x * 0.85 + beat_pt.x * 0.15, subj_pt.y * 0.85 + beat_pt.y * 0.15};
        }
        if (actor != nullptr) {
            const AutoCamera::Point act_pt{static_cast<double>(actor->px), static_cast<double>(actor->py)};
            if (std::hypot(act_pt.x - beat_pt.x, act_pt.y - beat_pt.y) <= 6.0 * 32.0) {
                return {act_pt.x * 0.50 + beat_pt.x * 0.50, act_pt.y * 0.50 + beat_pt.y * 0.50};
            }
        }
    }

    const bool in_beat_impact = (active_ev != nullptr);
    const AutoCamera::Point theater_center = in_beat_impact ? beat_pt : anchor;
    constexpr double kTheaterRadiusPx = 14.0 * 32.0;
    const uint8_t hero_seat = play.seat & 3u;

    double sum_x = 0.0;
    double sum_y = 0.0;
    double sum_w = 0.0;
    double best_hero_w = 0.0;
    AutoCamera::Point best_hero_pt = theater_center;

    for (const sim::AntSnapshot& ant : world.ants) {
        const bool is_burn = potg_ant_is_burn_overlay(ant);
        if (ant.player_id != hero_seat || ant.hp == 0u || ant.state == sim::UnitState::Dead || (ant.frozen && !is_burn)) {
            continue;
        }
        const double ax = static_cast<double>(ant.px);
        const double ay = static_cast<double>(ant.py);
        const double dist = std::hypot(ax - theater_center.x, ay - theater_center.y);
        if (dist > kTheaterRadiusPx) continue;

        double activity = 1.0;
        if (ant.action == sim::AntUnit::kActionAttack || ant.engaged || ant.state == sim::UnitState::Attacking) {
            activity = 12.0;
        } else if (ant.action == sim::AntUnit::kActionPlant ||
                   ant.action == sim::AntUnit::kActionIgnite ||
                   ant.action == sim::AntUnit::kActionRaid ||
                   ant.action == sim::AntUnit::kActionDefuse ||
                   ant.state == sim::UnitState::PlantingBomb ||
                   ant.state == sim::UnitState::DefusingBomb ||
                   ant.state == sim::UnitState::PlacingFire ||
                   ant.state == sim::UnitState::Infiltrating) {
            activity = 10.0;
        } else if (ant.type == sim::AntType::Thief && (ant.is_holding || ant.carried_points > 0)) {
            activity = 9.0;
        } else if (ant.action == sim::AntUnit::kActionHit ||
                   ant.action == sim::AntUnit::kActionBlast ||
                   ant.action == sim::AntUnit::kActionBlown ||
                   ant.action == sim::AntUnit::kActionStun ||
                   ant.state == sim::UnitState::Flinch ||
                   ant.state == sim::UnitState::Knockback ||
                   ant.state == sim::UnitState::Stunned ||
                   is_burn) {
            activity = 7.0;
        } else if (ant.action == sim::AntUnit::kActionWalk ||
                   ant.state == sim::UnitState::Walking ||
                   ant.state == sim::UnitState::Swimming) {
            activity = 3.5;
        }

        const double prox = 1.0 / (1.0 + dist / 160.0);
        const double w = activity * prox;
        sum_x += ax * w;
        sum_y += ay * w;
        sum_w += w;
        if (w > best_hero_w) {
            best_hero_w = w;
            best_hero_pt = {ax, ay};
        }
    }

    if (sum_w <= 0.0) return in_beat_impact ? beat_pt : anchor;

    // Frame nearby enemies actively fighting, flying from a 4-tile punch/blast, drowning, or dying
    // within 6 tiles of the hero ant so both combatants remain centered inside the 1.65x broadcast frame.
    double combat_x = sum_x;
    double combat_y = sum_y;
    double combat_w = sum_w;
    constexpr double kEngagementRadiusPx = 6.0 * 32.0;
    for (const sim::AntSnapshot& ant : world.ants) {
        const bool is_burn = potg_ant_is_burn_overlay(ant);
        if (ant.player_id == hero_seat || (ant.frozen && !is_burn)) continue;
        const bool in_fight = ant.engaged ||
            ant.is_drowning ||
            is_burn ||
            ant.state == sim::UnitState::Knockback ||
            ant.action == sim::AntUnit::kActionAttack ||
            ant.action == sim::AntUnit::kActionHit ||
            ant.action == sim::AntUnit::kActionBlast ||
            ant.action == sim::AntUnit::kActionBlown ||
            ant.action == sim::AntUnit::kActionDrown ||
            ant.action == sim::AntUnit::kActionDeath;
        if (!in_fight) continue;
        const double ex = static_cast<double>(ant.px);
        const double ey = static_cast<double>(ant.py);
        const double dist_hero = std::hypot(ex - best_hero_pt.x, ey - best_hero_pt.y);
        if (dist_hero > kEngagementRadiusPx) continue;
        const double ew = 0.45 * best_hero_w / (1.0 + dist_hero / 96.0);
        combat_x += ex * ew;
        combat_y += ey * ew;
        combat_w += ew;
    }

    const AutoCamera::Point live_pt{combat_x / combat_w, combat_y / combat_w};
    if (in_beat_impact) {
        return {live_pt.x * 0.60 + beat_pt.x * 0.40, live_pt.y * 0.60 + beat_pt.y * 0.40};
    }
    // During sped-up travel bridges (> 1.5x), lean smoothly toward the cubic Hermite beat path
    // so rapid ant state/action switches at 3x-12x do not whip the camera target back and forth.
    const double ff_u = std::clamp((static_cast<double>(playback_speed) - 1.5) / 3.5, 0.0, 1.0);
    const double live_w = 0.75 - 0.50 * ff_u;  // 0.75 at <= 1.5x -> 0.25 at >= 5.0x
    const double anchor_w = 1.0 - live_w;
    return {live_pt.x * live_w + anchor.x * anchor_w, live_pt.y * live_w + anchor.y * anchor_w};
}

AutoCamera::Point Application::potg_smooth_focus(AutoCamera::Point current, AutoCamera::Point target,
                                                 float dt, float playback_speed) noexcept {
    const double dt_s = std::clamp(static_cast<double>(dt), 0.0, 0.1);
    if (dt_s <= 0.0) return current;
    const double spd = std::clamp(static_cast<double>(playback_speed), 0.5, 12.0);
    // Tight 24 px deadzone in slow-mo keeps knockbacks/deaths/raids centered; widens smoothly to 80 px
    // during fast-forward (> 1.5x) with heavy low-excess damping to reject jitter while scaling pan
    // velocity smoothly on genuine cross-map travel so action never slips out of the 1.65x frame.
    const double ff_u = std::clamp((spd - 1.5) / 4.5, 0.0, 1.0);
    const double deadzone = 24.0 + 56.0 * ff_u;  // 0.75 tile at <= 1.5x -> 2.50 tiles at >= 6x

    const double dx = target.x - current.x;
    const double dy = target.y - current.y;
    const double dist = std::hypot(dx, dy);
    if (dist <= deadzone || dist < 1e-4) return current;

    // Move only on the excess outside the deadzone for C0-continuous velocity with zero boundary pop.
    const double excess = dist - deadzone;
    const double travel_ease = potg_smoothstep((excess - 36.0) / 124.0);

    const double base_stiffness = 4.2 - 2.5 * ff_u;       // 4.2 s^-1 at <= 1.5x -> 1.7 s^-1 at >= 6x (jitter rejection)
    const double travel_stiffness = 5.0 + 3.0 * ff_u;     // up to 8.0 s^-1 at >= 6x on large cross-map pans
    const double stiffness = base_stiffness + (travel_stiffness - base_stiffness) * travel_ease;

    const double base_max_speed = 260.0 - 80.0 * ff_u;    // 260 px/s at <= 1.5x -> 180 px/s at >= 6x (small excess)
    const double speed_scale = std::clamp(spd / 1.5, 1.0, 8.0);
    const double travel_max_speed = 280.0 + 140.0 * speed_scale;  // 420 px/s at <= 1.5x -> 1400 px/s at 12x
    const double max_speed = base_max_speed + (travel_max_speed - base_max_speed) * travel_ease;

    const double alpha = 1.0 - std::exp(-dt_s * stiffness);
    const double step = std::min(excess * alpha, max_speed * dt_s);
    const double frac = step / dist;
    return {current.x + dx * frac, current.y + dy * frac};
}

}  // namespace ants::app
