#pragma once

// What the end-of-match screen says besides the original's four numbers (docs/VIEW_AND_HUD.md, "The new look of the results screen"): the damage that every side did and took, the food it carried, its bombs, fires and
// raids, the honors (MVP, First blood, Top Thief, or Last stand in 187) and the Play of the game. All of it is COUNTED by the replay's stats pass (ants_replay/match_stats.hpp, the code that the match pages of the
// replays use) while the match is played, on the CONFIRMED engine, for every tick that it executes; nothing here reaches the simulation, the lock-step rules or any hash.
//
// `ok` is the whole truth of the report: false (a tick was not seen, the pass failed, the match was not played from its first turn) and the screen shows the original's numbers only, never a wrong one.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "ants_replay/match_stats.hpp"
#include "ants_sim/game_mode.hpp"
#include "ants_sim/match_stats.hpp"

namespace ants::app {

struct MatchReport {
    static constexpr size_t kSeats = sim::MAX_PLAYERS;
    static constexpr uint32_t kTurnsPerSecond = 20;
    static constexpr uint32_t kWatchLeadTurns = 2 * kTurnsPerSecond;       // Watch opens the replay 2 seconds before the moment

    bool ok{false};
    uint32_t turns{0};                                                     // how long the match ran, in turns (20 a second)
    uint8_t roster{0};                                                     // bit s: seat s plays
    uint8_t winners{0};                                                    // bit s: seat s is on the winning side, the seats of the first row of result.rows(local_seat) (an alliance is two seats)
    std::array<uint32_t, kSeats> damage_done{};                            // hit points that the seat's ants took from the other seats' ants
    std::array<uint32_t, kSeats> damage_taken{};
    std::array<uint32_t, kSeats> food_trips{};                             // times an ant of the seat picked food up
    std::array<int64_t, kSeats> food_points{};                             // the points it held then
    std::array<uint32_t, kSeats> bombs_set{};
    std::array<uint32_t, kSeats> fires_lit{};
    std::array<uint32_t, kSeats> raids{};                                  // hills raided by the seat's thieves
    std::array<int64_t, kSeats> loot{};                                    // the points those raids took
    std::array<uint32_t, kSeats> raids_home{};                             // the raids among them whose loot got home (a raid on a hill with nothing, and a Thief killed on the way, never do)
    std::array<int64_t, kSeats> loot_home{};                               // the points of those

    /// An honor: the seat that earned it, the number that is shown under it, and the turn it happened (0 for a total of the match)
    struct Honor {
        bool present{false};
        uint8_t seat{0};
        int64_t value{0};
        uint32_t turn{0};
    };
    Honor mvp;                                                             // of the winning side: the highest mixed share (mvp_share), `value` that share in thousandths (the card says "62% of the play"); none when no seat of the side did any of the three things
    Honor first_blood;                                                     // the first kill by a seat that is not its own victim's, none that drowned: the killer, `turn` when
    Honor top_thief;                                                       // the seat with the most raids whose loot got home (none when no raid did, the lower seat wins a tie); `value` those raids, their points are loot_home[seat]. Never in 187
    Honor last_stand;                                                      // 187 only: the seat that was out of ants last of those that did not win; `turn` when it ran out. Never in the original's game

    /// The Play of the game: the winning side's best action-dense moment (strictly winner-only when winners != 0; if the winning side had zero qualifying events, `present` stays false and playback skips
    /// straight to the scorecard), spanning up to 120 seconds with multi-beat chains linked across up to 30-second gaps and a 12-tile step / 36-tile battlefront span. Tempo-scaled combos, rapid bursts,
    /// special-ant takedowns, tactical bonuses, high-value Thief heists brought home, and clutch late-game / lead-swing plays ensure explosive streaks beat slow trickles (full definitions in match_report.cpp).
    /// `bonuses` is a bit mask of the flags below, `knocked_out` is the seat that the first knockout of the moment took out of the match, `loot_stolen` / `raids` record successful home-banked heist loot in the moment,
    /// and `(tile_x, tile_y)` is the weighted centroid of the densest action sub-cluster for crisp Watch camera framing.
    static constexpr uint8_t kKnockedOut  = 1;                             // the kill that took out the last ant of a seat that is out of the match
    static constexpr uint8_t kSavedHill   = 2;                             // a Thief that raided the seat's own hill was killed near it
    static constexpr uint8_t kStoppedLoot = 4;                             // a Thief that carried loot was killed
    static constexpr uint8_t kWipedGroup  = 8;                             // every ant of a group of 3 or more was killed in the moment
    static constexpr uint8_t kBigHeist    = 16;                            // high-value Thief heist (100+ stolen points brought home in the moment)
    static constexpr uint8_t kMultiBurst  = 32;                            // explosive rapid burst (2+ kills within 2 seconds of each other)
    static constexpr uint8_t kClutchSwing = 64;                            // decisive lead flip or close-race play in the final stretch
    static constexpr uint8_t kBombChain = 128;                            // consecutive hostile blasts within two seconds
    struct Play {
        bool present{false};                                               // false: no qualifying kill, bomb chain or big heist happened
        uint8_t seat{0};
        uint32_t kills{0};                                                 // the kills of the moment
        uint32_t points{0};                                                // its score
        uint32_t seconds{0};                                               // from its first event to its last, rounded up to whole seconds (at least 1 for two events or more, 0 for one)
        uint8_t bonuses{0};
        uint8_t knocked_out{0};
        uint32_t turn{0};                                                  // the moment: its first event
        int32_t tile_x{0};                                                 // weighted centroid of the densest action sub-cluster
        int32_t tile_y{0};
        int64_t loot_stolen{0};                                            // positive loot stolen and brought home in this moment
        uint32_t raids{0};                                                 // successful home-banked Thief raids in this moment
        uint32_t peak_turn{0};
        uint32_t end_turn{0};
        enum class FocusKind : uint8_t { Generic, Kill, Bomb, Fire, Raid, Drown };
        struct Focus {
            uint32_t turn{0};
            int32_t x{0}, y{0};
            int64_t weight{0};
            bool dramatic{false};  // High-drama physics/climax beat (bomb blast, KO, wipe, hill save, climax peak) -> 0.5x slow-mo
            // Presentation-only animation timeline (defaults to Generic/0 for synthetic plays; never affects official scoring).
            FocusKind kind{FocusKind::Generic};
            uint32_t subject_id{0};                // victim ant id (Kill/Bomb/Fire/Drown) or thief ant id (Raid)
            uint32_t actor_id{0};                  // killer ant id (Kill/Drown) or thief ant id (Raid)
            uint32_t vis_start_turn{0};            // turn the visible fatal strike/blast/raid animation begins
            uint32_t vis_end_turn{0};              // turn the visible death/blast/raid-emerge animation ends
            uint32_t death_start_turn{0};          // turn victim enters death/drown clip (Kill/Drown)
            std::array<uint32_t, 3> setup_hits{};  // up to 3 final hits leading up to a Kill (within 140t of fatal strike)
            uint8_t setup_hit_count{0};
            bool lethal{false};                    // true for Kills/Drowns and lethal Bomb/Fire traps
        };
        std::vector<Focus> focus{};
        uint32_t watch_turn() const noexcept { return turn > kWatchLeadTurns ? turn - kWatchLeadTurns : 0; }
    };
    Play play;
};

/// The mixed share that decides the MVP: of the three things that a side does (damage done, kills, points banked: what the hill gained, a thief's loot included, so loot is not counted twice) the share of the seat in each total of the match, the shares of the things that anyone
/// did averaged with equal weight (a thing that nobody did is left out), in thousandths. Public so that a test can say it.
uint32_t mvp_share(const replay::MatchStats& stats, uint8_t seat);

/// The report of a match from what the stats pass counted. `result` says who won (its rows and alliances: the seats of the first row of result.rows(local_seat)); `mode` is the rules (187 has Last stand instead of Top Thief).
/// ok is false (and nothing but `turns` is filled) when `stats.ok` is not: the pass could not count the match.
/// The definitions of every number and honor are in the .cpp (and in docs/REPLAYS.md, "The match pages"). A pure function of its arguments: no clock, no disk, no floating point.
MatchReport make_match_report(const replay::MatchStats& stats, const sim::MatchResult& result, sim::GameMode mode, uint8_t local_seat);

}  // namespace ants::app
