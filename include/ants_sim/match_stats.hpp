#pragma once

#include <cstdint>
#include <array>
#include <utility>
#include <vector>

namespace ants::sim {

constexpr uint8_t MAX_PLAYERS = 4;
constexpr uint8_t ALLIANCE_NONE = 4; // Value 4 indicates independent FFA faction
constexpr uint8_t PLAYER_NEUTRAL = 255;

constexpr uint32_t HATCH_COST_POINTS = 200; // Cost deducted per egg hatched
constexpr int32_t  MAX_THIEF_STEAL   = 50;  // Maximum points stolen per infiltration

/**
 * @brief Statistic type identifier for recording match statistics.
 */
enum class StatType : uint8_t {
    Score        = 0,
    FriendlyLost = 1,
    EnemyKilled  = 2,
    NewHatched   = 3
};

/**
 * @brief 4-stat structure faithfully tracking end-game metrics for re_screen.
 */
struct PlayerMatchStats {
    int32_t  score{0};         // Column 1 (X ~ 496): Net match score
    uint32_t friendly_lost{0}; // Column 2 (X ~ 536): Friendly units killed
    uint32_t enemy_killed{0};  // Column 3 (X ~ 557): Enemy units destroyed
    uint32_t ants_hatched{0};  // Column 4 (X ~ 578): Units hatched from base
    uint32_t new_hatched{0};   // Alias/sync for ants_hatched

    // Diagnostic sub-counters
    uint32_t food_deposited{0};
    uint32_t food_stolen{0};
    uint32_t food_lost{0};
    uint32_t bombs_planted{0};
    uint32_t bombs_defused{0};
    uint32_t fires_lit{0};
    uint32_t bridges_built{0};
};

/**
 * @brief Match progression lifecycle state.
 */
enum class MatchState : uint8_t {
    NotStarted = 0,
    Running    = 1,
    GameOver   = 3
};

/**
 * @brief Alliance invitation status tracking.
 */
struct AllianceInvite {
    uint8_t  from_player{PLAYER_NEUTRAL};
    uint8_t  to_player{PLAYER_NEUTRAL};
    uint32_t expiry_tick{0};
    bool     active{false};
};

/// "No team quit": the game-over message of the original carries the word -1 (FUN_010226c5(-1)) when the clock or the rules ended the match
constexpr uint16_t NO_QUITTER = 0xFFFF;

/**
 * @brief One row of the results screen (Ants.exe FUN_01015136): a team alone, or two allied teams together with the columns added up.
 */
struct ResultRow {
    uint8_t first{PLAYER_NEUTRAL};     // the team that made the row: the lowest-numbered member of an alliance (the sort and the tie rule look at this one only)
    uint8_t second{PLAYER_NEUTRAL};    // second ally; PLAYER_NEUTRAL (the original's word 0xFFFF) when the row is one team
    uint8_t third{PLAYER_NEUTRAL};     // third ally (3v1 teams); PLAYER_NEUTRAL for 1- or 2-seat rows
    int32_t score{0};                  // the teams' own scores added up (not the display score)
    int32_t friendly_lost{0};
    int32_t enemy_killed{0};
    int32_t new_hatched{0};
    int32_t ants_left{0};              // the living ants of the row's teams at the end (the 187 results page; 0 in every other mode)
    bool has_second() const noexcept { return second != PLAYER_NEUTRAL; }
    bool has_third() const noexcept { return third != PLAYER_NEUTRAL; }
    bool contains(uint8_t seat) const noexcept {
        return seat < MAX_PLAYERS && (first == seat || second == seat || third == seat);
    }
    uint8_t member_count() const noexcept {
        return static_cast<uint8_t>((first < MAX_PLAYERS ? 1u : 0u) +
                                    (second < MAX_PLAYERS ? 1u : 0u) +
                                    (third < MAX_PLAYERS ? 1u : 0u));
    }
};

/**
 * @brief Complete match outcome: what the results screen is built from (Ants.exe FUN_010155ac, FUN_01015136).
 * The rows are not stored: every machine builds them for its own team (`rows(local)`), because a tie is broken in favour of the local team.
 */
struct MatchResult {
    bool is_over{false};
    std::vector<uint8_t> winning_players;     // the present teams whose own results screen would play the winner cue (is_winner)
    std::vector<uint8_t> losing_players;      // the other present teams
    std::array<int32_t, MAX_PLAYERS> final_scores{};     // the display score of each team (own score plus its ally's)
    std::array<PlayerMatchStats, MAX_PLAYERS> stats{};
    uint8_t present_mask{0x0F};               // the teams that have a row: in the match and not dropped (the builder skips NULL and dropped teams)
    std::array<uint8_t, MAX_PLAYERS> ally{ALLIANCE_NONE, ALLIANCE_NONE, ALLIANCE_NONE, ALLIANCE_NONE};   // each team's primary ally field (team +0x68)
    std::array<uint8_t, MAX_PLAYERS> ally_mask{};                                                          // 4-bit mask of each team's allies (supports 2- and 3-player teams)
    uint16_t quitter{NO_QUITTER};             // the team whose quit ended the match: its row goes last; NO_QUITTER when the clock or the rules ended it
    /// 187 only (the original's game under the rules number 8 has `tie_standing` below): the team that is the last one standing when the match ends (every other side has no ant left, no egg and no hatch). Its row, or the row of the
    /// alliance it belongs to, goes first whatever the scores are (a kill count only ranks the sides that are not the last ones standing). PLAYER_NEUTRAL otherwise.
    uint8_t standing{PLAYER_NEUTRAL};
    /// The original's game under the last-side rule (rules number 8): the team that is the last one standing when the match ends with nothing left to score. It only decides a TIE: among rows with the
    /// same score its row (or its alliance's) goes first, so the highest score still wins, even for a team with no ant left. PLAYER_NEUTRAL otherwise (and in 187, which uses `standing`).
    uint8_t tie_standing{PLAYER_NEUTRAL};
    std::array<uint32_t, MAX_PLAYERS> ants_left{};   // the living ants of each team at the end (filled in 187 only; 0 in the original's game, whatever the rule)

    /// The alliances that both sides confirm: before the rows are built the screen clears every alliance that the other side does not return,
    /// team by team (FUN_010155ac, 0x1015609 - 0x1015645)
    std::array<uint8_t, MAX_PLAYERS> mutual_allies() const noexcept {
        std::array<uint8_t, MAX_PLAYERS> al = ally;
        for (uint8_t k = 0; k < MAX_PLAYERS; ++k) {
            if (((present_mask >> k) & 1u) == 0) continue;
            const uint8_t a = al[k];
            if (a == ALLIANCE_NONE) continue;
            if (a >= MAX_PLAYERS || al[a] != k) al[k] = ALLIANCE_NONE;
        }
        return al;
    }

    /// Mutual ally bitmasks (bit j set in out[k] iff both k and j are present and mutually allied).
    /// Falls back to the legacy single-ally array when ally_mask is not populated.
    std::array<uint8_t, MAX_PLAYERS> mutual_ally_masks() const noexcept {
        std::array<uint8_t, MAX_PLAYERS> m = ally_mask;
        for (uint8_t k = 0; k < MAX_PLAYERS; ++k) {
            if (((present_mask >> k) & 1u) == 0) {
                m[k] = 0;
                continue;
            }
            if (m[k] == 0 && ally[k] < MAX_PLAYERS && ally[k] != k) {
                m[k] = static_cast<uint8_t>(1u << ally[k]);
            }
            m[k] = static_cast<uint8_t>(m[k] & present_mask & ~(1u << k));
        }
        std::array<uint8_t, MAX_PLAYERS> out{};
        for (uint8_t k = 0; k < MAX_PLAYERS; ++k) {
            for (uint8_t j = 0; j < MAX_PLAYERS; ++j) {
                if (j != k && ((m[k] >> j) & 1u) != 0 && ((m[j] >> k) & 1u) != 0) {
                    out[k] = static_cast<uint8_t>(out[k] | (1u << j));
                }
            }
        }
        return out;
    }

    /// The rows of the results screen of team `local` (FUN_01015136): one row per present team, an alliance (both sides confirmed) in one row that the
    /// lower-numbered team makes; then the exchange sort of 0x1015316: a row moves in front of an earlier row when the earlier one belongs to the quitter,
    /// or (187 only) the moving row is the one of the last team standing, or has a lower score, or an equal score while the moving row is the one of `tie_standing` or, failing that, is made by the local team (a row the quitter made never moves forward).
    std::vector<ResultRow> rows(uint8_t local) const {
        const std::array<uint8_t, MAX_PLAYERS> masks = mutual_ally_masks();
        std::vector<ResultRow> out;
        for (uint8_t k = 0; k < MAX_PLAYERS; ++k) {
            if (((present_mask >> k) & 1u) == 0) continue;
            ResultRow* row = nullptr;
            for (ResultRow& r : out) {
                if (((masks[k] >> r.first) & 1u) != 0) { row = &r; break; }
            }
            if (row == nullptr) {
                out.push_back(ResultRow{});
                row = &out.back();
                row->first = k;
            } else if (row->second == PLAYER_NEUTRAL) {
                row->second = k;
            } else if (row->third == PLAYER_NEUTRAL) {
                row->third = k;
            }
            row->score += stats[k].score;
            row->friendly_lost += static_cast<int32_t>(stats[k].friendly_lost);
            row->enemy_killed += static_cast<int32_t>(stats[k].enemy_killed);
            row->new_hatched += static_cast<int32_t>(stats[k].new_hatched);
            row->ants_left += static_cast<int32_t>(ants_left[k]);
        }
        auto stands = [this](const ResultRow& r) { return standing != PLAYER_NEUTRAL && r.contains(standing); };
        auto wins_tie = [this](const ResultRow& r) { return tie_standing != PLAYER_NEUTRAL && r.contains(tie_standing); };
        for (size_t i = 0; i < out.size(); ++i) {
            for (size_t j = 0; j < i; ++j) {
                bool move_up;
                if (out[i].first == quitter) move_up = false;
                else if (out[j].first == quitter) move_up = true;
                else if (stands(out[i]) != stands(out[j])) move_up = stands(out[i]);
                else if (out[i].score != out[j].score) move_up = out[i].score > out[j].score;
                else if (wins_tie(out[i]) != wins_tie(out[j])) move_up = wins_tie(out[i]);
                else move_up = out[i].first == local;
                if (move_up) std::swap(out[i], out[j]);
            }
        }
        return out;
    }

    /// The cue of team `player_id`'s results screen (0x1015a4a): the winner cue when its own team or its ally is the first team of the top row
    bool is_winner(uint8_t player_id) const {
        if (player_id >= MAX_PLAYERS) return false;
        const std::vector<ResultRow> r = rows(player_id);
        if (r.empty()) return false;
        return r[0].contains(player_id);
    }

    /// Fills winning_players / losing_players: every present team sorted by the cue that its own screen plays
    void decide_winners() {
        winning_players.clear();
        losing_players.clear();
        for (uint8_t p = 0; p < MAX_PLAYERS; ++p) {
            if (((present_mask >> p) & 1u) == 0) continue;
            (is_winner(p) ? winning_players : losing_players).push_back(p);
        }
    }
};

/**
 * @brief A change of a player's score (deposit, theft, hatch cost). The original shows every change as a floating
 * "+N" / "-N" bubble at the player's home tile (Ants.exe FUN_01010cc9 -> FUN_01010560).
 */
struct ScoreChange {
    uint8_t player{0};
    int32_t delta{0};
};

/**
 * @brief Manager class encapsulating 4-player standings, alliances, and economy.
 */
class MatchStatsManager {
public:
    MatchStatsManager() noexcept {
        reset();
    }

    void reset() noexcept {
        score_changes_.clear();
        for (size_t i = 0; i < MAX_PLAYERS; ++i) {
            stats_[i] = PlayerMatchStats{};
            eggs_[i] = 0;
            alliances_[i] = ALLIANCE_NONE;
            ally_mask_[i] = 0;
            pending_invite_[i] = AllianceInvite{};
        }
    }

    // Individual Player Stats
    const PlayerMatchStats& get_player_stats(uint8_t player_id) const noexcept {
        return stats_[player_id < MAX_PLAYERS ? player_id : 0];
    }
    PlayerMatchStats& get_player_stats_mut(uint8_t player_id) noexcept {
        return stats_[player_id < MAX_PLAYERS ? player_id : 0];
    }

    void record_stat(uint8_t player_id, StatType stat, uint32_t value) noexcept {
        if (player_id >= MAX_PLAYERS) return;
        auto& s = stats_[player_id];
        switch (stat) {
            case StatType::Score:
                s.score = static_cast<int32_t>(value);
                break;
            case StatType::FriendlyLost:
                s.friendly_lost = value;
                break;
            case StatType::EnemyKilled:
                s.enemy_killed = value;
                break;
            case StatType::NewHatched:
                s.ants_hatched = value;
                s.new_hatched = value;
                break;
        }
    }

    // Egg Inventory
    uint32_t get_egg_count(uint8_t player_id) const noexcept {
        return (player_id < MAX_PLAYERS) ? eggs_[player_id] : 0;
    }
    void set_egg_count(uint8_t player_id, uint32_t count) noexcept {
        if (player_id < MAX_PLAYERS) eggs_[player_id] = count;
    }

    // Scoring (Individual vs Allied Combined)
    int32_t get_individual_score(uint8_t player_id) const noexcept {
        return (player_id < MAX_PLAYERS) ? stats_[player_id].score : 0;
    }

    void set_individual_score(uint8_t player_id, int32_t score) noexcept {
        if (player_id < MAX_PLAYERS) {
            stats_[player_id].score = score;
        }
    }

    int32_t get_display_score(uint8_t player_id) const noexcept {
        if (player_id >= MAX_PLAYERS) return 0;
        int32_t total = stats_[player_id].score;
        for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
            if (s != player_id && are_allies(player_id, s)) {
                total += stats_[s].score;
            }
        }
        return total;
    }

    // AddScore (Ants.exe 0x1010cc9) just adds: a score can go below zero (two thieves that raid a 60-point hill together take 100);
    // the score box draws 0 for it (FUN_01010452), the results show the real number.
    void add_score(uint8_t player_id, int32_t points) noexcept {
        if (player_id < MAX_PLAYERS) {
            stats_[player_id].score += points;
            if (points != 0) score_changes_.push_back(ScoreChange{player_id, points});
        }
    }


    // Score changes since the last call (consumed by the simulation to spawn score bubbles)
    std::vector<ScoreChange> take_score_changes() noexcept {
        std::vector<ScoreChange> out;
        out.swap(score_changes_);
        return out;
    }

    // Alliance Relationships
    uint8_t get_alliance(uint8_t player_id) const noexcept {
        return (player_id < MAX_PLAYERS) ? alliances_[player_id] : ALLIANCE_NONE;
    }

    uint8_t get_alliance_mask(uint8_t player_id) const noexcept {
        return (player_id < MAX_PLAYERS) ? ally_mask_[player_id] : uint8_t{0};
    }

    bool are_allies(uint8_t p1, uint8_t p2) const noexcept {
        if (p1 >= MAX_PLAYERS || p2 >= MAX_PLAYERS) return false;
        if (p1 == p2) return true;
        return ((ally_mask_[p1] >> p2) & 1u) != 0 && ((ally_mask_[p2] >> p1) & 1u) != 0;
    }

    void set_alliance(uint8_t p1, uint8_t p2) noexcept {
        if (p1 < MAX_PLAYERS && p2 < MAX_PLAYERS && p1 != p2) {
            break_alliance(p1);
            break_alliance(p2);
            ally_mask_[p1] = static_cast<uint8_t>(1u << p2);
            ally_mask_[p2] = static_cast<uint8_t>(1u << p1);
            alliances_[p1] = p2;
            alliances_[p2] = p1;
        }
    }

    /// Adds a mutual alliance between p1 and p2 without breaking existing allies on either seat.
    void add_alliance(uint8_t p1, uint8_t p2) noexcept {
        if (p1 < MAX_PLAYERS && p2 < MAX_PLAYERS && p1 != p2) {
            ally_mask_[p1] = static_cast<uint8_t>(ally_mask_[p1] | (1u << p2));
            ally_mask_[p2] = static_cast<uint8_t>(ally_mask_[p2] | (1u << p1));
            sync_primary_alliance(p1);
            sync_primary_alliance(p2);
        }
    }

    /// Forms full mutual alliances among all seats in `mask` (2 or 3 seats), breaking any prior external alliances.
    void set_team_group(uint8_t mask) noexcept {
        mask = static_cast<uint8_t>(mask & 0x0Fu);
        uint8_t members[MAX_PLAYERS]{};
        size_t n = 0;
        for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
            if (((mask >> s) & 1u) != 0) members[n++] = s;
        }
        if (n < 2) return;
        for (size_t i = 0; i < n; ++i) break_alliance(members[i]);
        for (size_t i = 0; i < n; ++i) {
            ally_mask_[members[i]] = static_cast<uint8_t>(mask & ~(1u << members[i]));
            sync_primary_alliance(members[i]);
        }
    }

    void break_alliance(uint8_t player_id) noexcept {
        if (player_id < MAX_PLAYERS) {
            const uint8_t old_mask = ally_mask_[player_id];
            ally_mask_[player_id] = 0;
            alliances_[player_id] = ALLIANCE_NONE;
            for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
                if (((old_mask >> s) & 1u) != 0) {
                    ally_mask_[s] = static_cast<uint8_t>(ally_mask_[s] & ~(1u << player_id));
                    sync_primary_alliance(s);
                }
            }
        }
    }

    void break_alliance(uint8_t p1, uint8_t p2) noexcept {
        if (p1 < MAX_PLAYERS && p2 < MAX_PLAYERS) {
            ally_mask_[p1] = static_cast<uint8_t>(ally_mask_[p1] & ~(1u << p2));
            ally_mask_[p2] = static_cast<uint8_t>(ally_mask_[p2] & ~(1u << p1));
            sync_primary_alliance(p1);
            sync_primary_alliance(p2);
        }
    }

    // Invites
    void set_pending_invite(uint8_t to_player, uint8_t from_player, uint32_t expiry_tick) noexcept {
        if (to_player < MAX_PLAYERS) {
            pending_invite_[to_player] = AllianceInvite{from_player, to_player, expiry_tick, true};
        }
    }

    const AllianceInvite& get_pending_invite(uint8_t player_id) const noexcept {
        static AllianceInvite empty{};
        return (player_id < MAX_PLAYERS) ? pending_invite_[player_id] : empty;
    }

    void clear_pending_invite(uint8_t player_id) noexcept {
        if (player_id < MAX_PLAYERS) {
            pending_invite_[player_id] = AllianceInvite{};
        }
    }

    // Evaluation at the end of the match: the result holds what the rows are built from; `present_mask` is the set of teams that are in the match
    // and have not dropped, `quitter` the team whose quit ended it.
    MatchResult evaluate_victory(uint8_t present_mask = 0x0F, uint16_t quitter = NO_QUITTER) const {
        MatchResult result{};
        result.is_over = true;
        result.present_mask = static_cast<uint8_t>(present_mask & 0x0Fu);
        result.quitter = quitter;
        for (uint8_t i = 0; i < MAX_PLAYERS; ++i) {
            result.stats[i] = stats_[i];
            result.final_scores[i] = get_display_score(i);
            result.ally[i] = alliances_[i];
            result.ally_mask[i] = ally_mask_[i];
        }
        result.decide_winners();
        return result;
    }

private:
    void sync_primary_alliance(uint8_t p) noexcept {
        if (p >= MAX_PLAYERS) return;
        const uint8_t m = static_cast<uint8_t>(ally_mask_[p] & 0x0Fu & ~(1u << p));
        ally_mask_[p] = m;
        for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
            if (((m >> s) & 1u) != 0) {
                alliances_[p] = s;
                return;
            }
        }
        alliances_[p] = ALLIANCE_NONE;
    }

    std::vector<ScoreChange> score_changes_{};
    std::array<PlayerMatchStats, MAX_PLAYERS> stats_{};
    std::array<uint32_t, MAX_PLAYERS> eggs_{};
    std::array<uint8_t, MAX_PLAYERS> alliances_{};
    std::array<uint8_t, MAX_PLAYERS> ally_mask_{};
    std::array<AllianceInvite, MAX_PLAYERS> pending_invite_{};
};

} // namespace ants::sim
