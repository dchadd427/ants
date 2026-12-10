#pragma once

// The teams that a match starts with (docs/BOT_PLAY.md, "Alliances"; docs/NETWORK_PORT.md, "Protocol 13"): free for all (the default) or ONE pair of seats as a team, the two other seats too when both play.
// One rule for every way a match starts: a game on this computer (`--teams`, the start menu's Teams row, the web page's `&teams=`), a room on the local network and a server's room (the leader's choice,
// which travels in the start data). Every engine that starts a match calls apply_start_teams with the same value right after init() and before its first tick, with the original's own commands
// (an invitation and its acceptance, applied straight to the engine), so the machines, the referee and an engine that is restored or caught up from nothing agree on every state hash.

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "ants_sim/sim_engine.hpp"

namespace ants::sim {

/// Packed 2-bit per-seat team assignment (protocol 32+): each seat s in 0..3 occupies bits (2*s, 2*s+1).
/// 0 = Solo (unassigned), 1 = Team 1, 2 = Team 2 (3 is invalid). At most three seats may belong to Team 1
/// and at most three to Team 2 (blocking 4v0), representing FFA, 2v1, 2v1v1, 2v2, 3v1, and partial lobby selections in one byte.
inline constexpr uint8_t kSeatTeamSolo = 0;
inline constexpr uint8_t kSeatTeam1 = 1;
inline constexpr uint8_t kSeatTeam2 = 2;

constexpr uint8_t seat_team_at(uint8_t packed, uint8_t seat) noexcept {
    return seat < MAX_PLAYERS ? static_cast<uint8_t>((packed >> (2u * seat)) & 0x03u) : kSeatTeamSolo;
}

constexpr uint8_t set_seat_team(uint8_t packed, uint8_t seat, uint8_t team) noexcept {
    if (seat >= MAX_PLAYERS) return packed;
    const uint8_t shift = static_cast<uint8_t>(2u * seat);
    return static_cast<uint8_t>((packed & static_cast<uint8_t>(~(0x03u << shift))) | ((team & 0x03u) << shift));
}

constexpr uint8_t swap_seat_teams(uint8_t packed, uint8_t from, uint8_t to) noexcept {
    if (from >= MAX_PLAYERS || to >= MAX_PLAYERS || from == to) return packed;
    const uint8_t a = seat_team_at(packed, from);
    const uint8_t b = seat_team_at(packed, to);
    return set_seat_team(set_seat_team(packed, from, b), to, a);
}

constexpr bool valid_seat_teams(uint8_t packed) noexcept {
    unsigned c1 = 0;
    unsigned c2 = 0;
    for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
        const uint8_t t = seat_team_at(packed, s);
        if (t > kSeatTeam2) return false;
        if (t == kSeatTeam1) ++c1;
        else if (t == kSeatTeam2) ++c2;
    }
    return c1 <= 3u && c2 <= 3u;
}

constexpr uint8_t pack_trio(uint8_t a, uint8_t b, uint8_t c, uint8_t team = kSeatTeam1) noexcept {
    if (a >= MAX_PLAYERS || b >= MAX_PLAYERS || c >= MAX_PLAYERS) return 0;
    if (a == b || a == c || b == c) return 0;
    if (team != kSeatTeam1 && team != kSeatTeam2) return 0;
    return set_seat_team(set_seat_team(set_seat_team(0, a, team), b, team), c, team);
}

constexpr uint8_t pack_single_pair(uint8_t a, uint8_t b, uint8_t team = kSeatTeam1) noexcept {
    if (a >= MAX_PLAYERS || b >= MAX_PLAYERS || a == b) return 0;
    if (team != kSeatTeam1 && team != kSeatTeam2) return 0;
    return set_seat_team(set_seat_team(0, a, team), b, team);
}

constexpr uint8_t pack_pair_2v2(uint8_t a, uint8_t b) noexcept {
    if (a >= MAX_PLAYERS || b >= MAX_PLAYERS || a == b) return 0;
    uint8_t out = 0;
    for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
        out = set_seat_team(out, s, (s == a || s == b) ? kSeatTeam1 : kSeatTeam2);
    }
    return out;
}

constexpr uint8_t pack_two_pairs(uint8_t a1, uint8_t b1, uint8_t a2, uint8_t b2) noexcept {
    if (a1 >= MAX_PLAYERS || b1 >= MAX_PLAYERS || a2 >= MAX_PLAYERS || b2 >= MAX_PLAYERS) return 0;
    if (a1 == b1 || a1 == a2 || a1 == b2 || b1 == a2 || b1 == b2 || a2 == b2) return 0;
    uint8_t out = set_seat_team(set_seat_team(0, a1, kSeatTeam1), b1, kSeatTeam1);
    return set_seat_team(set_seat_team(out, a2, kSeatTeam2), b2, kSeatTeam2);
}

constexpr uint8_t mask_seat_teams_to_roster(uint8_t packed, uint8_t roster) noexcept {
    uint8_t out = 0;
    for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
        if (((roster >> s) & 1u) != 0) out = set_seat_team(out, s, seat_team_at(packed, s));
    }
    return out;
}

struct StartTeams {
    bool set{false};                   // false: free for all
    uint8_t a{0};                      // legacy pair: two different seats 0 - 3 (or first complete pair when explicit_teams is true)
    uint8_t b{0};
    uint8_t seat_teams{0};             // packed 2-bit per seat (0=Solo, 1=Team 1, 2=Team 2); used when explicit_teams is true
    bool explicit_teams{false};        // true: explicit per-seat teams (supports FFA, 2v1, 2v1v1, 2v2, partial); false: legacy auto-pair {a, b}

    static constexpr StartTeams ffa() noexcept { return StartTeams{}; }

    static constexpr StartTeams from_seat_teams(uint8_t packed) noexcept {
        StartTeams out{};
        if (packed == 0 || !valid_seat_teams(packed)) return out;
        out.set = true;
        out.explicit_teams = true;
        out.seat_teams = packed;
        for (uint8_t team = kSeatTeam1; team <= kSeatTeam2; ++team) {
            uint8_t found[2]{0, 0};
            size_t n = 0;
            for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
                if (seat_team_at(packed, s) == team && n < 2) found[n++] = s;
            }
            if (n == 2) {
                out.a = found[0];
                out.b = found[1];
                break;
            }
        }
        return out;
    }

    constexpr bool any() const noexcept { return explicit_teams ? (seat_teams != 0) : set; }

    constexpr uint8_t packed() const noexcept {
        if (explicit_teams) return seat_teams;
        if (!set) return 0;
        return pack_pair_2v2(a, b);
    }

    constexpr uint8_t team_of(uint8_t seat) const noexcept {
        if (seat >= MAX_PLAYERS) return kSeatTeamSolo;
        if (explicit_teams) return seat_team_at(seat_teams, seat);
        if (!set || a >= MAX_PLAYERS || b >= MAX_PLAYERS || a == b) return kSeatTeamSolo;
        return (seat == a || seat == b) ? kSeatTeam1 : kSeatTeam2;
    }

    bool operator==(const StartTeams& o) const noexcept {
        if (!any() && !o.any()) return true;
        if (explicit_teams && o.explicit_teams) return seat_teams == o.seat_teams;
        if (!explicit_teams && !o.explicit_teams) return set == o.set && (!set || (a == o.a && b == o.b));
        const StartTeams& leg = explicit_teams ? o : *this;
        const StartTeams& exp = explicit_teams ? *this : o;
        if (!leg.set || leg.a >= MAX_PLAYERS || leg.b >= MAX_PLAYERS || leg.a == leg.b) return false;
        return exp.seat_teams == pack_pair_2v2(leg.a, leg.b);
    }
    bool operator!=(const StartTeams& o) const noexcept { return !(*this == o); }
};

/// "ffa", legacy "A+B" (2v2 on 4 seats, 2v1 on 3), explicit single-pair "A+B-" (2v1v1 on 4 seats, 2v1 on 3),
/// explicit two-pair "A+B,C+D" (2v2), or per-seat "t:ABCD" (4 digits 0=Solo, 1=Team 1, 2=Team 2), in any case.
/// On failure `out` is untouched and `why` says what is wrong.
bool parse_start_teams(std::string_view text, StartTeams& out, std::string& why);
/// Canonical text that parse_start_teams reads back ("ffa", "A+B", "A+B-", or "t:ABCD")
std::string start_teams_text(const StartTeams& teams);

/// Packed 1-byte canonical `seat_teams` for the pairs of a resolved match plan (Pair 0 -> Team 1, Pair 1 -> Team 2, all others -> Solo).
uint8_t pack_start_teams_plan(const std::vector<std::array<uint8_t, 2>>& pairs) noexcept;

/// Toggle `seat` in `target_team` (1 or 2) given active seats `active_roster`. Enforces max 3 per team on 4-seat rosters
/// (max 2 on 3-seat rosters so all active seats can never share one team), 1-click deselect back to Solo, inactive-seat cleanup, and requires 3+ active seats.
uint8_t toggle_seat_in_team(uint8_t packed, uint8_t seat, uint8_t target_team, uint8_t active_roster) noexcept;

/// Short mode badge for UI pills ("FFA", "2v1", "2v1v1", "2v2", "3v1", or "Team 1: 1/2" / "Team 2: 1/2").
std::string start_teams_mode_label(const StartTeams& teams, uint8_t roster);

/// Summary banner text for Match Setup UI (e.g. "3v1 active: Team 1 (Green + Red + Blue) vs Black", or "" for FFA).
std::string start_teams_summary_banner(const StartTeams& teams, uint8_t roster);

/// What a match of `roster` (bit s: seat s plays) makes of the teams: the pairs in the order they are made (the chosen pair, then the two other seats when both play), or `why` (and no pair) when a
/// seat of the pair does not play or the teams would be the whole match (the original ends a match at once in which every live team is allied). Free for all makes nothing and says nothing.
/// `short_why` is the same reason in a form that fits a line of chat with the prefix "No teams: " (the room's notice, at most kMaxChatChars in all): the seat's reason is short already, and
/// names the seat by its color as the pages do ("Black does not play in this match."), where `why` has the digit that the command line takes ("seat 3 does not play in this match.").
struct StartTeamsPlan {
    std::vector<std::array<uint8_t, 2>> pairs;
    std::vector<uint8_t> groups;       // 4-bit seat masks for each resolved allied team (size 2 or 3)
    std::string why;
    std::string short_why;

    bool has_trio() const noexcept {
        for (uint8_t m : groups) {
            unsigned n = 0;
            for (uint8_t s = 0; s < MAX_PLAYERS; ++s) n += (m >> s) & 1u;
            if (n >= 3u) return true;
        }
        return false;
    }
};
StartTeamsPlan plan_start_teams(const StartTeams& teams, uint8_t roster);

/// Packed 1-byte canonical `seat_teams` for a resolved StartTeamsPlan (Group 0 -> Team 1, Group 1 -> Team 2, all others -> Solo).
uint8_t pack_start_teams_plan(const StartTeamsPlan& plan) noexcept;

/// The teams that a start asks for (protocol 13): the room's own, which the room has from the create block that made it (protocol 15; net::RoomMsg::teams()), hold for EVERY start, the automatic start of a full room included; a leader's request
/// counts only when it is what starts the match (`by_leader`) and only in a room that has none of its own. What the seats that play can make of them is plan_start_teams's business.
StartTeams start_teams_for(const StartTeams& room_own, bool by_leader, const StartTeams& asked) noexcept;

/// The choices of a screen for a player at `own_seat` against the bots of `filled_mask` (bit s: a bot at seat s): free for all, then the player with each bot; only while two or more bots play
/// (with one the team would be the whole match: plan_start_teams refuses it).
std::vector<StartTeams> local_team_choices(uint8_t own_seat, uint8_t filled_mask);
/// The choices for the room of `players` seats (2 - 4): free for all first, then the pairs 0+1 and 0+2 and 0+3 for four players, 0+1, 0+2 and 1+2 for three (the third seat plays alone); only free for all for two.
std::vector<StartTeams> room_team_choices(uint8_t players);
/// The choices for a match of the seats in `roster` (bit s: seat s plays; any seats, not the first ones): free for all first, then every way to make teams: four seats: the lowest seat with each of the others
/// (the two left are the other team), three: any two of the three (the third plays alone); only free for all for fewer than three. Bits above seat 3 mean nothing. For the seats 0 to `players` - 1 (2 to 4) it is room_team_choices(players).
std::vector<StartTeams> roster_team_choices(uint8_t roster);
/// A choice as a person reads it, from the color words of the seats that play (`roster`): "Free for all", "Green + Red against Blue + Black", "Green + Red against Blue". A pair that `roster` cannot make
/// is written as "Green + Red" alone.
std::string start_teams_title(const StartTeams& teams, uint8_t roster);

/// Makes the teams in a started match: for each pair of plan_start_teams(teams, engine.roster_mask()) the first seat invites and the second accepts, applied with apply_command (the engine's own News Flash
/// "... are a team now!" is posted, no invitation stays open). Call it after init() and the names, before the first tick. Nothing happens for free for all and for teams that cannot be made.
void apply_start_teams(SimulationEngine& engine, const StartTeams& teams);

}  // namespace ants::sim
