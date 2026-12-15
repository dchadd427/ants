#pragma once

// Synchronizes steal `SoundID::BaseScoreDn` (scoredn.wav) with the base latch closing
// (`SoundID::ThiefEmerge`, stealc.wav) when client-side order prediction is active.
//
// In networked matches with prediction enabled, `CueRouter` plays own-Thief raid cues
// (`ThiefDive`, `ThiefRummage`, `ThiefEmerge`, and the raid-end `stop`) on the predicted
// tick in lockstep with the 3D bottlecap latch animation, while leaving `BaseScoreDn` on
// the confirmed simulation stream. That introduced a prediction-lead delay (100-600 ms)
// between the latch snapping shut and `scoredn.wav` firing.
//
// `StealScoreCueSync` runs alongside `CueRouter` in `Application::post_tick()`:
//   - On predicted ticks where an own Thief completes a raid (`stop` from an own Thief
//     coinciding with `BaseScoreDn` at an enemy anthill's score coordinates), it plays
//     that `BaseScoreDn` immediately on the predicted tick and books `(x, y) -> tick`.
//   - On confirmed ticks, it suppresses the matching confirmed `BaseScoreDn` within
//     `net::CueRouter::kMatchWindowTicks` and expires stale phantom bookings.
//   - Enemy hatches, enemy raids on the local base, and unpredicted score drops remain
//     strictly on the confirmed stream.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "ants_net/cue_router.hpp"
#include "ants_net/prediction.hpp"
#include "ants_sim/sim_engine.hpp"

namespace ants::app {

class StealScoreCueSync {
public:
    static constexpr uint64_t kMatchWindowTicks = net::CueRouter::kMatchWindowTicks;

    struct Stats {
        uint64_t played_predicted{0};
        uint64_t replays_dropped{0};
        uint64_t repeats_dropped{0};
        uint64_t duplicates_dropped{0};
        uint64_t phantoms{0};
    };

    struct ScoreCoord {
        int32_t x{0};
        int32_t y{0};
        bool operator<(const ScoreCoord& other) const noexcept {
            if (x != other.x) return x < other.x;
            return y < other.y;
        }
        bool operator==(const ScoreCoord& other) const noexcept {
            return x == other.x && y == other.y;
        }
    };

    using IsOwnThief = std::function<bool(uint32_t ant_id)>;
    using IsEnemyHillCoord = std::function<bool(int32_t world_x, int32_t world_y)>;

    /// Extracts predicted own-thief steal `BaseScoreDn` events using caller-supplied predicates
    /// (pure, testable without constructing a full SimulationEngine).
    std::vector<sim::AudioEvent> from_predicted(
        const std::vector<net::Prediction::PredictedAudio>& events,
        const IsOwnThief& is_own_thief,
        const IsEnemyHillCoord& is_enemy_hill_coord) {
        std::vector<sim::AudioEvent> out;
        if (events.empty()) return out;

        // Pass 1: track own Thief IDs across ticks and count non-replay own-Thief raid-end stops per tick.
        std::unordered_map<uint64_t, uint32_t> raid_stops_by_tick;
        for (const net::Prediction::PredictedAudio& pa : events) {
            const sim::AudioEvent& ev = pa.event;
            if (ev.owner == 0u) continue;
            const bool known_thief = own_thieves_.count(ev.owner) > 0u;
            const bool own_thief = known_thief || (is_own_thief && is_own_thief(ev.owner));
            if (!ev.stop &&
                (ev.sound_id == sim::SoundID::ThiefDive ||
                 ev.sound_id == sim::SoundID::ThiefRummage ||
                 ev.sound_id == sim::SoundID::ThiefEmerge)) {
                if (own_thief) {
                    own_thieves_.insert(ev.owner);
                }
                continue;
            }
            if (ev.stop && !pa.replay && own_thief) {
                own_thieves_.insert(ev.owner);
                ++raid_stops_by_tick[pa.tick];
            }
        }

        // Pass 2: match non-replay `BaseScoreDn` at enemy anthill coordinates on ticks where an own Thief finished a raid.
        for (const net::Prediction::PredictedAudio& pa : events) {
            const sim::AudioEvent& ev = pa.event;
            if (ev.stop || ev.sound_id != sim::SoundID::BaseScoreDn) continue;
            if (!is_enemy_hill_coord || !is_enemy_hill_coord(ev.world_x, ev.world_y)) continue;
            if (pa.replay) {
                ++stats_.replays_dropped;
                continue;
            }
            const auto stop_it = raid_stops_by_tick.find(pa.tick);
            if (stop_it == raid_stops_by_tick.end() || stop_it->second == 0u) continue;
            --stop_it->second;

            const ScoreCoord coord{ev.world_x, ev.world_y};
            std::multiset<uint64_t>& ticks = book_[coord];
            if (ticks.find(pa.tick) != ticks.end()) {
                ++stats_.repeats_dropped;
                continue;
            }
            ticks.insert(pa.tick);
            ++stats_.played_predicted;
            out.push_back(ev);
        }

        return out;
    }

    /// Convenience overload wired by `Application::post_tick()`.
    std::vector<sim::AudioEvent> from_predicted(
        const std::vector<net::Prediction::PredictedAudio>& events,
        const sim::SimulationEngine& shown,
        uint8_t local_player_id) {
        if (local_player_id >= sim::MAX_PLAYERS) return {};

        for (const sim::AntSnapshot& ant : shown.get_world_state().ants) {
            if (ant.player_id == local_player_id && ant.type == sim::AntType::Thief) {
                own_thieves_.insert(ant.id);
            }
        }

        std::set<ScoreCoord> enemy_hills;
        for (const ants::assets::AnthillSpawn& hill : shown.grid().anthills()) {
            if (hill.team_id < sim::MAX_PLAYERS && hill.team_id != local_player_id) {
                enemy_hills.insert(ScoreCoord{
                    (static_cast<int32_t>(hill.x) + 1) * 32,
                    (static_cast<int32_t>(hill.y) + 1) * 32
                });
            }
        }

        const auto is_own_thief = [&shown, local_player_id](uint32_t ant_id) {
            for (const sim::AntSnapshot& ant : shown.get_world_state().ants) {
                if (ant.id == ant_id) {
                    return ant.player_id == local_player_id && ant.type == sim::AntType::Thief;
                }
            }
            return false;
        };
        const auto is_enemy_hill = [&enemy_hills](int32_t wx, int32_t wy) {
            return enemy_hills.count(ScoreCoord{wx, wy}) > 0u;
        };
        return from_predicted(events, is_own_thief, is_enemy_hill);
    }

    /// Suppresses confirmed `BaseScoreDn` duplicates that were already played on a predicted tick
    /// within `kMatchWindowTicks`, and expires stale phantom bookings.
    std::vector<sim::AudioEvent> from_confirmed(std::vector<sim::AudioEvent> events, uint64_t confirmed_tick) {
        std::vector<sim::AudioEvent> out;
        out.reserve(events.size());
        for (sim::AudioEvent& ev : events) {
            if (!ev.stop && ev.sound_id == sim::SoundID::BaseScoreDn) {
                const ScoreCoord coord{ev.world_x, ev.world_y};
                const auto it = book_.find(coord);
                if (it != book_.end() && !it->second.empty()) {
                    auto best = it->second.end();
                    uint64_t best_dist = kMatchWindowTicks + 1u;
                    for (auto ti = it->second.begin(); ti != it->second.end(); ++ti) {
                        const uint64_t dist = (*ti >= confirmed_tick) ? (*ti - confirmed_tick) : (confirmed_tick - *ti);
                        if (dist <= kMatchWindowTicks && (best == it->second.end() || dist < best_dist)) {
                            best = ti;
                            best_dist = dist;
                        }
                    }
                    if (best != it->second.end()) {
                        it->second.erase(best);
                        if (it->second.empty()) book_.erase(it);
                        ++stats_.duplicates_dropped;
                        continue;
                    }
                }
            }
            out.push_back(std::move(ev));
        }

        // Expire phantom bookings whose confirmed tick window has passed.
        for (auto it = book_.begin(); it != book_.end();) {
            std::multiset<uint64_t>& ticks = it->second;
            for (auto ti = ticks.begin(); ti != ticks.end();) {
                if (*ti + kMatchWindowTicks < confirmed_tick) {
                    ti = ticks.erase(ti);
                    ++stats_.phantoms;
                } else {
                    ++ti;
                }
            }
            if (ticks.empty()) {
                it = book_.erase(it);
            } else {
                ++it;
            }
        }
        return out;
    }

    void reset() {
        own_thieves_.clear();
        book_.clear();
        stats_ = Stats{};
    }

    const Stats& stats() const noexcept { return stats_; }

    size_t outstanding() const noexcept {
        size_t n = 0u;
        for (const auto& kv : book_) n += kv.second.size();
        return n;
    }

    bool idle() const noexcept { return outstanding() == 0u; }

private:
    std::unordered_set<uint32_t> own_thieves_;
    std::map<ScoreCoord, std::multiset<uint64_t>> book_;
    Stats stats_{};
};

}  // namespace ants::app
