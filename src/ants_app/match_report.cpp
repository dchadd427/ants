#include "ants_app/match_report.hpp"

#include <algorithm>
#include <cstdlib>
#include <vector>

// The numbers and the honors of the results screen (match_report.hpp), made from what the stats pass counted (ants_replay/match_stats.hpp). Pure: a function of its arguments, whole numbers only (a thousandth is an integer
// division, never a float), so that every machine that counted the same match says the same words.
//
// THE DEFINITIONS (the owner's; docs/REPLAYS.md "The match pages" has them too)
//   Winning side   the seats of the first row of result.rows(local_seat): one seat, or two for an alliance. The honors and the play are about every seat of the match, except the MVP (a seat of the winning side) and the Last stand (a
//                  seat that is not on it).
//   MVP            the seat of the winning side with the highest mvp_share (ties: the lower seat); no MVP when that share is 0. `value` is that share (thousandths). The three things are the damage done, the kills and the points that the seat's hill gained (MatchStats::banked, a thief's loot
//                  included, so loot is not a thing of its own).
//   First blood    the first kill, by turn and then by the order they were counted, whose killer is a real team that is not its victim's own. A death by drowning has no killer and is nobody's. None when there is none.
//   Top Thief      the seat with the most raids whose loot got home (stats.raids_home: a raid on a hill with nothing, and a Thief that was killed on the way, are begun and never home; more than 0; ties: the lower seat). The
//                  card says the raids and their points (stats.loot_home). Not in 187, which has the Last stand instead: of the seats that are not on the winning side and ran out of ants for good during the match
//                  (no ant, no egg, no hatch: stats.out_turn), the one that did LAST; none when none did. (A seat that was wiped out and came back from an egg did not run out.)
//   Play of the game  the best localized, action-dense moment of one seat within 10 seconds (200 turns) and a 12-tile cluster radius (Chebyshev distance, fitting comfortably in one viewport).
//                  Candidate events for a seat are its valid kills (another seat's ant, not drowned) and its successful Thief raids whose loot got home (`Raid::got_home && Raid::points > 0`).
//                  Within each 10-second sliding window starting at an event, spatial clusters within 12 tiles of a seed event are scored independently (and trimmed tightly to the cluster's first..last turn)
//                  so unrelated skirmishes across the map never pad duration or drag the Watch camera away from the real fight. Pure-heist plays (0 kills) require at least 100 loot stolen home.
//                  Points (pure integer):
//                    10         base per kill, PLUS escalating multi-kill combo (+6 for 2nd, +12 for 3rd, +18 for 4th, +22 for 5th+)
//                    +3         special-ant kill (`victim_type != 0`, i.e., Bomber/Fire/Thief/Combat/Swimmer)
//                    +8         rapid burst (`kMultiBurst`) per consecutive kill pair <= 40 turns (2 s) apart, up to 4 links (+32 max)
//                    +18        knockout (`kKnockedOut`): last ant lost by a playing seat before `out_turn`
//                    +12        saved hill (`kSavedHill`): Thief raiding killer's own hill killed within 4 tiles of its 4x4 mound
//                    +10..+22   stopped loot (`kStoppedLoot`): Thief carrying loot killed (+10 base, plus min(12, loot_points / 25) when > 0)
//                    +18        wiped group (`kWipedGroup`): kill leaving 0 mates within 4 tiles after >= 3 kills of that victim seat within 4 tiles in the moment (once per place per victim seat)
//                    heist      min(loot, 250) / 5 + min(40, max(0, loot - 250) / 25); if loot >= 100 sets `kBigHeist` (+16 plus min(raids - 1, 3) * 6)
//                    +8         clutch swing (`kClutchSwing`): substantial play in a >= 2 min match (`turns >= 2400`) with samples that flips the lead (after first 25%) or occurs in a tight (<= 20%) final-25% race
//                  Focus tile `(tile_x, tile_y)`: weighted integer centroid of the densest sub-cluster within 6 tiles inside the moment.
//                  Tie-breaking: higher points -> more kills -> bigger loot_stolen -> tighter seconds -> later turn -> winning side -> lower seat.
//   MVP share      mvp_share() below.
namespace ants::app {

namespace {

using replay::MatchStats;
constexpr size_t kSeats = MatchReport::kSeats;

constexpr uint32_t kMomentTurns = 10 * MatchReport::kTurnsPerSecond;                 // a moment spans less than 10 seconds (200 turns)
constexpr int32_t kClusterRadius = 12;                                               // spatial locality radius (Chebyshev tiles): one cohesive battle/heist area
constexpr int32_t kFocusRadius = 6;                                                  // sub-cluster radius for Watch camera action centroid
constexpr uint32_t kKillPoints = 10;
constexpr uint32_t kSpecialKillPoints = 3;
constexpr uint32_t kRapidGapTurns = 2 * MatchReport::kTurnsPerSecond;                // 2 seconds (40 turns) between kills counts as a rapid burst
constexpr uint32_t kRapidBurstPoints = 8;
constexpr uint32_t kMaxRapidLinks = 4;
constexpr uint32_t kKnockoutPoints = 18;
constexpr uint32_t kSavedHillPoints = 12;
constexpr uint32_t kStoppedLootPoints = 10;
constexpr uint32_t kMaxStoppedLootScale = 12;
constexpr uint32_t kWipedGroupPoints = 18;
constexpr int64_t kBigHeistMinLoot = 100;                                            // 2+ full 50-pt real-game Thief raids or a single 100+ pt heist
constexpr uint32_t kBigHeistPoints = 16;
constexpr uint32_t kExtraHeistRaidPoints = 6;
constexpr uint32_t kMaxExtraHeistRaids = 3;
constexpr uint32_t kClutchMinMatchTurns = 2400;                                      // 2 minutes of play before clutch bonuses apply
constexpr uint32_t kClutchSwingPoints = 8;
constexpr size_t kGroupMin = 3;                                                      // a group is 3 ants or more (of one seat, within MatchStats::kMatesTiles tiles of each other)
constexpr int32_t kHillSide = 4;                                                     // a hill is a mound of 4 by 4 tiles (sim/grid.cpp, configure_anthill_cells)
constexpr int32_t kHillNearTiles = 4;                                                // "near" a hill: within 4 tiles of its mound, as far as a bomb throws an ant

bool plays(uint8_t roster, size_t seat) { return seat < kSeats && ((roster >> seat) & 1u) != 0; }

bool are_allies(size_t a, size_t b, const std::array<uint8_t, kSeats>& ally) {
    return a < kSeats && b < kSeats && a != b && ally[a] == b && ally[b] == a;
}

// A kill that is somebody's: a real team that is not the victim's own did it (the pass leaves the killer of a team's own ant empty), and the ant did not drown
bool is_kill_of_a_seat(const MatchStats::Kill& kill) { return !kill.drowned && kill.killer < kSeats && kill.killer != kill.victim; }

int32_t distance(int32_t ax, int32_t ay, int32_t bx, int32_t by) { return std::max(std::abs(ax - bx), std::abs(ay - by)); }

int32_t round_div_i64(int64_t num, int64_t den) {
    if (den <= 0) return 0;
    return static_cast<int32_t>(num >= 0 ? (num + den / 2) / den : -((-num + den / 2) / den));
}

uint32_t multi_kill_combo_bonus(uint32_t kill_index_zero_based) {
    switch (kill_index_zero_based) {
        case 0: return 0u;
        case 1: return 6u;
        case 2: return 12u;
        case 3: return 18u;
        default: return 22u;
    }
}

// ---- the Play of the game ----------------------------------------------------------------------------------------------------------------------------

// Whether the tile is within kHillNearTiles tiles of the mound of the seat's hill (0 away on the mound itself); a seat without a hill has no tile near it
bool near_hill(const MatchStats& st, uint8_t seat, int32_t x, int32_t y) {
    if (seat >= kSeats || st.hill_x[seat] < 0) return false;
    const int32_t hx = st.hill_x[seat];
    const int32_t hy = st.hill_y[seat];
    const int32_t dx = std::max({hx - x, 0, x - (hx + kHillSide - 1)});
    const int32_t dy = std::max({hy - y, 0, y - (hy + kHillSide - 1)});
    return std::max(dx, dy) <= kHillNearTiles;
}

// A scored event of a seat: either a kill (with its intrinsic per-kill score and bonuses) or a successful Thief raid whose loot got home
struct ScoredEvent {
    bool is_kill{true};
    uint32_t turn{0};
    int32_t tile_x{0};
    int32_t tile_y{0};
    const MatchStats::Kill* kill{nullptr};
    uint32_t kill_points{0};
    uint8_t kill_bonuses{0};
    int32_t raid_points{0};
    int64_t focus_weight{10};
};

int64_t best_opponent_box(const MatchStats::Sample& sm,
                          uint8_t roster,
                          size_t seat,
                          const std::array<uint8_t, kSeats>& ally,
                          bool& has_opp) {
    has_opp = false;
    int64_t best_box = 0;
    for (size_t o = 0; o < kSeats; ++o) {
        if (!plays(roster, o) || o == seat || are_allies(seat, o, ally)) continue;
        const int64_t b = static_cast<int64_t>(sm.box[o]);
        if (!has_opp || b > best_box) {
            best_box = b;
            has_opp = true;
        }
    }
    return best_box;
}

bool is_clutch_swing(const MatchStats& st,
                     size_t seat,
                     const std::array<uint8_t, kSeats>& ally,
                     uint32_t t_start,
                     uint32_t t_end,
                     bool has_raids) {
    if (st.turns < kClutchMinMatchTurns || st.samples.empty() || seat >= kSeats) return false;

    const MatchStats::Sample* before = nullptr;
    for (const MatchStats::Sample& sm : st.samples) {
        if (sm.turn <= t_start) before = &sm;
        else break;
    }

    const uint32_t after_target = t_end + (has_raids ? 2u * MatchStats::kSampleTurns : 0u);
    const MatchStats::Sample* after = &st.samples.back();
    for (const MatchStats::Sample& sm : st.samples) {
        if (sm.turn >= after_target) {
            after = &sm;
            break;
        }
    }

    bool has_opp_a = false;
    const int64_t opp_a = best_opponent_box(*after, st.roster, seat, ally, has_opp_a);
    if (!has_opp_a) return false;
    const int64_t my_a = static_cast<int64_t>(after->box[seat]);

    int64_t my_b = 0;
    int64_t opp_b = 0;
    if (before != nullptr) {
        bool has_opp_b = false;
        opp_b = best_opponent_box(*before, st.roster, seat, ally, has_opp_b);
        if (!has_opp_b) opp_b = 0;
        my_b = static_cast<int64_t>(before->box[seat]);
    }

    // 1. Lead flip after the opening quarter of the match
    if (static_cast<uint64_t>(t_start) * 4u >= static_cast<uint64_t>(st.turns) &&
        opp_b > 0 && my_b <= opp_b && my_a > opp_a) {
        return true;
    }

    // 2. Decisive final 25% of the match: tight race (within 20% of the leader) or breaking open a close game to take/cement the lead
    if (static_cast<uint64_t>(t_end) * 4u >= static_cast<uint64_t>(st.turns) * 3u) {
        const int64_t lead_b = std::max(my_b, opp_b);
        const int64_t lead_a = std::max(my_a, opp_a);
        const bool close_before = lead_b > 0 && std::abs(my_b - opp_b) * 5 <= lead_b;
        const bool close_after = lead_a > 0 && std::abs(my_a - opp_a) * 5 <= lead_a;
        if (close_after || (close_before && my_a >= opp_a)) return true;
    }

    return false;
}

void compute_focus_tile(const std::vector<const ScoredEvent*>& cluster,
                        const std::vector<int64_t>& weights,
                        int32_t& out_x,
                        int32_t& out_y) {
    if (cluster.empty()) {
        out_x = 0;
        out_y = 0;
        return;
    }
    size_t best_center = 0;
    int64_t best_local = -1;
    int64_t best_self = -1;
    for (size_t i = 0; i < cluster.size(); ++i) {
        int64_t local = 0;
        for (size_t j = 0; j < cluster.size(); ++j) {
            if (distance(cluster[j]->tile_x, cluster[j]->tile_y, cluster[i]->tile_x, cluster[i]->tile_y) <= kFocusRadius) {
                local += weights[j];
            }
        }
        if (local > best_local || (local == best_local && weights[i] > best_self)) {
            best_local = local;
            best_self = weights[i];
            best_center = i;
        }
    }
    int64_t sum_x = 0;
    int64_t sum_y = 0;
    int64_t sum_w = 0;
    const ScoredEvent& anchor = *cluster[best_center];
    for (size_t j = 0; j < cluster.size(); ++j) {
        if (distance(cluster[j]->tile_x, cluster[j]->tile_y, anchor.tile_x, anchor.tile_y) <= kFocusRadius) {
            sum_x += static_cast<int64_t>(cluster[j]->tile_x) * weights[j];
            sum_y += static_cast<int64_t>(cluster[j]->tile_y) * weights[j];
            sum_w += weights[j];
        }
    }
    out_x = round_div_i64(sum_x, sum_w);
    out_y = round_div_i64(sum_y, sum_w);
}

// Strict weak ordering for candidate Plays:
// higher points -> more kills -> bigger loot_stolen -> tighter seconds -> later turn -> winning side -> lower seat
bool better_play(const MatchReport::Play& a, const MatchReport::Play& b, uint8_t winners) {
    if (!a.present) return false;
    if (!b.present) return true;
    if (a.points != b.points) return a.points > b.points;
    if (a.kills != b.kills) return a.kills > b.kills;
    if (a.loot_stolen != b.loot_stolen) return a.loot_stolen > b.loot_stolen;
    if (a.seconds != b.seconds) return a.seconds < b.seconds;
    if (a.turn != b.turn) return a.turn > b.turn;
    const bool a_win = a.seat < kSeats && ((winners >> a.seat) & 1u) != 0u;
    const bool b_win = b.seat < kSeats && ((winners >> b.seat) & 1u) != 0u;
    if (a_win != b_win) return a_win;
    return a.seat < b.seat;
}

// Score a single spatially-clustered candidate moment (events already sorted by turn)
MatchReport::Play score_cluster(const MatchStats& st,
                                size_t seat,
                                const std::array<uint8_t, kSeats>& ally,
                                const std::vector<const ScoredEvent*>& cluster) {
    MatchReport::Play play;
    if (cluster.empty()) return play;

    std::vector<const MatchStats::Kill*> cluster_kills;
    cluster_kills.reserve(cluster.size());
    std::vector<int64_t> focus_weights;
    focus_weights.reserve(cluster.size());

    uint32_t kill_idx = 0;
    uint32_t prev_kill_turn = 0;
    uint32_t rapid_links = 0;
    bool knocked = false;
    std::vector<const MatchStats::Kill*> wiped;

    for (size_t i = 0; i < cluster.size(); ++i) {
        const ScoredEvent& ev = *cluster[i];
        int64_t w = ev.focus_weight;
        if (ev.is_kill) {
            const MatchStats::Kill& kill = *ev.kill;
            play.points += ev.kill_points + multi_kill_combo_bonus(kill_idx);
            if (kill_idx > 0 && kill.turn - prev_kill_turn <= kRapidGapTurns) {
                ++rapid_links;
            }
            prev_kill_turn = kill.turn;
            ++kill_idx;
            ++play.kills;
            play.bonuses = static_cast<uint8_t>(play.bonuses | ev.kill_bonuses);
            if ((ev.kill_bonuses & MatchReport::kKnockedOut) != 0 && !knocked) {
                knocked = true;
                play.knocked_out = kill.victim;
            }
            cluster_kills.push_back(&kill);
            if (kill.mates_near == 0) {
                const auto close = [&](const MatchStats::Kill& other) {
                    return other.victim == kill.victim &&
                           distance(other.tile_x, other.tile_y, kill.tile_x, kill.tile_y) <= MatchStats::kMatesTiles;
                };
                size_t group = 0;
                for (const MatchStats::Kill* earlier : cluster_kills) group += close(*earlier) ? 1u : 0u;
                if (group >= kGroupMin &&
                    !std::any_of(wiped.begin(), wiped.end(), [&](const MatchStats::Kill* earlier) { return close(*earlier); })) {
                    wiped.push_back(&kill);
                    play.points += kWipedGroupPoints;
                    play.bonuses = static_cast<uint8_t>(play.bonuses | MatchReport::kWipedGroup);
                    w += 4;
                }
            }
        } else {
            ++play.raids;
            play.loot_stolen += static_cast<int64_t>(ev.raid_points);
        }
        focus_weights.push_back(w);
    }

    // Pure-heist plays (0 kills) require at least kBigHeistMinLoot (100 pts) brought home so routine single raids don't hijack POTG
    if (play.kills == 0 && play.loot_stolen < kBigHeistMinLoot) return MatchReport::Play{};

    if (rapid_links > 0) {
        play.points += std::min<uint32_t>(rapid_links, kMaxRapidLinks) * kRapidBurstPoints;
        play.bonuses = static_cast<uint8_t>(play.bonuses | MatchReport::kMultiBurst);
    }

    if (play.loot_stolen > 0) {
        const int64_t first_tier = std::min<int64_t>(play.loot_stolen, 250);
        const int64_t extra_tier = std::max<int64_t>(0, play.loot_stolen - 250);
        play.points += static_cast<uint32_t>(first_tier / 5) +
                       static_cast<uint32_t>(std::min<int64_t>(40, extra_tier / 25));
        if (play.loot_stolen >= kBigHeistMinLoot) {
            play.points += kBigHeistPoints;
            if (play.raids > 1u) {
                play.points += std::min<uint32_t>(play.raids - 1u, kMaxExtraHeistRaids) * kExtraHeistRaidPoints;
            }
            play.bonuses = static_cast<uint8_t>(play.bonuses | MatchReport::kBigHeist);
        }
    }

    const uint32_t t_start = cluster.front()->turn;
    const uint32_t t_end = cluster.back()->turn;
    const bool substantial = play.kills >= 2u ||
                             (play.bonuses & (MatchReport::kKnockedOut | MatchReport::kSavedHill |
                                              MatchReport::kWipedGroup | MatchReport::kBigHeist)) != 0u;
    if (substantial && is_clutch_swing(st, seat, ally, t_start, t_end, play.raids > 0u)) {
        play.points += kClutchSwingPoints;
        play.bonuses = static_cast<uint8_t>(play.bonuses | MatchReport::kClutchSwing);
    }

    play.present = true;
    play.seat = static_cast<uint8_t>(seat);
    play.turn = t_start;
    const uint32_t event_count = play.kills + play.raids;
    const uint32_t span = t_end - t_start;
    play.seconds = event_count <= 1u ? 0u : std::max(1u, (span + MatchReport::kTurnsPerSecond - 1u) / MatchReport::kTurnsPerSecond);
    compute_focus_tile(cluster, focus_weights, play.tile_x, play.tile_y);
    return play;
}

// The Play of the game: the best localized, action-dense moment of any seat
MatchReport::Play make_play(const MatchStats& st, uint8_t winners, const std::array<uint8_t, kSeats>& ally) {
    // the kill that knocked a seat out: of the kills of an ant of a seat that ran out of ants for good, the last one at or before the turn that it did
    std::vector<bool> knockout(st.kills.size(), false);
    for (size_t seat = 0; seat < kSeats; ++seat) {
        if (!plays(st.roster, seat) || st.out_turn[seat] < 0) continue;
        for (size_t k = st.kills.size(); k-- > 0;) {
            if (st.kills[k].victim != seat || st.kills[k].turn > static_cast<uint32_t>(st.out_turn[seat])) continue;
            knockout[k] = is_kill_of_a_seat(st.kills[k]);
            break;
        }
    }

    // Build per-seat event streams: kills + successful home-banked Thief raids
    std::array<std::vector<ScoredEvent>, kSeats> by_seat;
    for (size_t k = 0; k < st.kills.size(); ++k) {
        const MatchStats::Kill& kill = st.kills[k];
        if (!is_kill_of_a_seat(kill)) continue;
        ScoredEvent ev;
        ev.is_kill = true;
        ev.turn = kill.turn;
        ev.tile_x = kill.tile_x;
        ev.tile_y = kill.tile_y;
        ev.kill = &kill;
        ev.kill_points = kKillPoints + (kill.victim_type != 0 ? kSpecialKillPoints : 0u);
        ev.focus_weight = 10 + (kill.victim_type != 0 ? 2 : 0);
        if (knockout[k]) {
            ev.kill_points += kKnockoutPoints;
            ev.kill_bonuses = static_cast<uint8_t>(ev.kill_bonuses | MatchReport::kKnockedOut);
            ev.focus_weight += 6;
        }
        if (kill.raid_on == kill.killer && near_hill(st, kill.killer, kill.tile_x, kill.tile_y)) {
            ev.kill_points += kSavedHillPoints;
            ev.kill_bonuses = static_cast<uint8_t>(ev.kill_bonuses | MatchReport::kSavedHill);
            ev.focus_weight += 5;
        }
        if (kill.carried_loot) {
            const uint32_t denied_scale = kill.loot_points > 0
                ? std::min<uint32_t>(kMaxStoppedLootScale, static_cast<uint32_t>(kill.loot_points) / 25u)
                : 0u;
            ev.kill_points += kStoppedLootPoints + denied_scale;
            ev.kill_bonuses = static_cast<uint8_t>(ev.kill_bonuses | MatchReport::kStoppedLoot);
            ev.focus_weight += 4;
        }
        by_seat[kill.killer].push_back(ev);
    }

    for (const MatchStats::Raid& raid : st.raids) {
        if (!raid.got_home || raid.points <= 0 || raid.thief >= kSeats || raid.victim >= kSeats || raid.thief == raid.victim) continue;
        ScoredEvent ev;
        ev.is_kill = false;
        ev.turn = raid.turn;
        ev.tile_x = raid.tile_x;
        ev.tile_y = raid.tile_y;
        ev.raid_points = raid.points;
        ev.focus_weight = raid.points >= 50 ? 10 : 8;
        by_seat[raid.thief].push_back(ev);
    }

    MatchReport::Play best;
    std::vector<const ScoredEvent*> cluster;
    for (size_t seat = 0; seat < kSeats; ++seat) {
        std::vector<ScoredEvent>& events = by_seat[seat];
        std::stable_sort(events.begin(), events.end(), [](const ScoredEvent& a, const ScoredEvent& b) { return a.turn < b.turn; });

        for (size_t first = 0, last = 0; first < events.size(); ++first) {
            last = std::max(last, first);
            while (last + 1 < events.size() && events[last + 1].turn - events[first].turn < kMomentTurns) ++last;

            // Fast path: if every event in the time window lies within kClusterRadius of events[first], score once
            bool all_near_first = true;
            for (size_t i = first + 1; i <= last; ++i) {
                if (distance(events[i].tile_x, events[i].tile_y, events[first].tile_x, events[first].tile_y) > kClusterRadius) {
                    all_near_first = false;
                    break;
                }
            }
            if (all_near_first) {
                cluster.clear();
                for (size_t i = first; i <= last; ++i) cluster.push_back(&events[i]);
                const MatchReport::Play cand = score_cluster(st, seat, ally, cluster);
                if (better_play(cand, best, winners)) best = cand;
                continue;
            }

            // Otherwise, evaluate each spatial cluster within kClusterRadius of a seed event that anchors events[first]
            // (any cluster not containing events[first] has an earlier-excluded start and will be evaluated when `first` reaches its start)
            for (size_t seed = first; seed <= last; ++seed) {
                if (distance(events[first].tile_x, events[first].tile_y, events[seed].tile_x, events[seed].tile_y) > kClusterRadius) continue;
                cluster.clear();
                for (size_t i = first; i <= last; ++i) {
                    if (distance(events[i].tile_x, events[i].tile_y, events[seed].tile_x, events[seed].tile_y) <= kClusterRadius) {
                        cluster.push_back(&events[i]);
                    }
                }
                const MatchReport::Play cand = score_cluster(st, seat, ally, cluster);
                if (better_play(cand, best, winners)) best = cand;
            }
        }
    }
    return best;
}

}  // namespace

uint32_t mvp_share(const replay::MatchStats& st, uint8_t seat) {
    if (!plays(st.roster, seat)) return 0;
    // the three things, for every seat: damage done, kills (a drowned ant is nobody's), points banked (the hill's gain, a thief's loot included: loot is not a thing of its own, it would count twice; never below 0)
    std::array<std::array<int64_t, kSeats>, 3> things{};
    for (size_t s = 0; s < kSeats; ++s) {
        things[0][s] = st.damage_dealt[s];
        things[2][s] = std::max<int64_t>(0, st.banked[s]);
    }
    for (const MatchStats::Kill& kill : st.kills) {
        if (is_kill_of_a_seat(kill)) ++things[1][kill.killer];
    }
    int64_t sum = 0;
    int64_t done = 0;                                                        // the things that somebody did
    for (const auto& thing : things) {
        int64_t total = 0;
        for (size_t s = 0; s < kSeats; ++s) total += plays(st.roster, s) ? thing[s] : 0;
        if (total <= 0) continue;
        ++done;
        sum += thing[seat] * 1000 / total;
    }
    return done == 0 ? 0u : static_cast<uint32_t>(sum / done);
}

MatchReport make_match_report(const replay::MatchStats& st, const sim::MatchResult& result, sim::GameMode mode, uint8_t local_seat) {
    MatchReport report;
    report.turns = st.turns;
    if (!st.ok) return report;
    report.ok = true;
    report.roster = st.roster;

    // the totals
    for (size_t s = 0; s < kSeats; ++s) {
        report.damage_done[s] = st.damage_dealt[s];
        report.damage_taken[s] = st.damage_taken[s];
        report.food_trips[s] = st.food_trips[s];
        report.food_points[s] = st.food_points[s];
        report.bombs_set[s] = st.bombs_planted[s];
        report.fires_lit[s] = st.fires_lit[s];
        report.raids_home[s] = st.raids_home[s];
        report.loot_home[s] = st.loot_home[s];
    }
    for (const MatchStats::Raid& raid : st.raids) {
        if (raid.thief >= kSeats) continue;
        ++report.raids[raid.thief];
        report.loot[raid.thief] += raid.points;
    }

    // the winning side: the seats of the first row of the results
    const std::vector<sim::ResultRow> rows = result.rows(local_seat);
    if (!rows.empty()) {
        if (rows[0].first < kSeats) report.winners = static_cast<uint8_t>(report.winners | (1u << rows[0].first));
        if (rows[0].has_second() && rows[0].second < kSeats) report.winners = static_cast<uint8_t>(report.winners | (1u << rows[0].second));
        if (rows[0].has_third() && rows[0].third < kSeats) report.winners = static_cast<uint8_t>(report.winners | (1u << rows[0].third));
    }
    report.winners = static_cast<uint8_t>(report.winners & st.roster);

    // MVP: the highest mixed share of the winning side
    uint32_t best = 0;
    for (size_t s = 0; s < kSeats; ++s) {
        if (((report.winners >> s) & 1u) == 0) continue;
        const uint32_t share = mvp_share(st, static_cast<uint8_t>(s));
        if (share > best) {                                                 // (strictly: the lower seat keeps a tie)
            best = share;
            report.mvp = MatchReport::Honor{true, static_cast<uint8_t>(s), static_cast<int64_t>(share), 0};
        }
    }

    // First blood: the first kill that is a seat's, by turn, and of kills of the same turn the one counted first
    for (const MatchStats::Kill& kill : st.kills) {
        if (!is_kill_of_a_seat(kill)) continue;
        if (!report.first_blood.present || kill.turn < report.first_blood.turn) report.first_blood = MatchReport::Honor{true, kill.killer, 0, kill.turn};      // (strictly: of two on one turn the earlier stays)
    }

    if (mode == sim::GameMode::Kills187) {
        // Last stand: of the seats that did not win and ran out of ants for good, the one that did last
        int32_t latest = -1;
        for (size_t s = 0; s < kSeats; ++s) {
            if (!plays(st.roster, s) || ((report.winners >> s) & 1u) != 0 || st.out_turn[s] < 0) continue;
            if (st.out_turn[s] > latest) {                                  // (strictly: the lower seat keeps a tie)
                latest = st.out_turn[s];
                report.last_stand = MatchReport::Honor{true, static_cast<uint8_t>(s), 0, static_cast<uint32_t>(st.out_turn[s])};
            }
        }
    } else {
        // Top Thief: the seat with the most raids whose loot got home, when any did
        uint32_t most = 0;
        for (size_t s = 0; s < kSeats; ++s) {
            if (st.raids_home[s] <= most) continue;                         // (strictly: the lower seat keeps a tie)
            most = st.raids_home[s];
            report.top_thief = MatchReport::Honor{true, static_cast<uint8_t>(s), static_cast<int64_t>(most), 0};
        }
    }

    report.play = make_play(st, report.winners, result.ally);
    return report;
}

}  // namespace ants::app
