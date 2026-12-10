#include "ants_sim/start_teams.hpp"

#include "ants_sim/command.hpp"
#include "ants_sim/game_strings.hpp"

namespace ants::sim {

namespace {

bool is_seat_digit(char c) noexcept { return c >= '0' && c <= '3'; }

// "Green", "Red", "Blue", "Black": the color word of a seat (seat 0 is green, the engine's own numbering)
std::string seat_word(uint8_t seat) { return seat < MAX_PLAYERS ? std::string(strings::color_name(static_cast<uint8_t>(3u - seat))) : std::string(); }

unsigned active_seat_count(uint8_t roster) noexcept {
    unsigned n = 0;
    for (uint8_t s = 0; s < MAX_PLAYERS; ++s) n += (roster >> s) & 1u;
    return n;
}

void collect_team_seats(uint8_t packed, std::vector<uint8_t>& t1, std::vector<uint8_t>& t2) {
    t1.clear();
    t2.clear();
    for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
        const uint8_t team = seat_team_at(packed, s);
        if (team == kSeatTeam1) t1.push_back(s);
        else if (team == kSeatTeam2) t2.push_back(s);
    }
}

void set_missing_seat_reason(StartTeamsPlan& plan, uint8_t seat) {
    const std::string digit = "seat " + std::to_string(static_cast<unsigned>(seat));
    plan.why = digit + " does not play in this match.";
    plan.short_why = (seat < MAX_PLAYERS ? seat_word(seat) : digit) + " does not play in this match.";
}

void set_only_two_reason(StartTeamsPlan& plan) {
    plan.why = "these are the only two seats that play, and a match in which every team is allied ends at once.";
    plan.short_why = "only two seats play: a team of them would end the match at once.";
}

}  // namespace

bool parse_start_teams(std::string_view text, StartTeams& out, std::string& why) {
    if (text.size() == 3 && (text[0] == 'f' || text[0] == 'F') && (text[1] == 'f' || text[1] == 'F') && (text[2] == 'a' || text[2] == 'A')) {
        out = StartTeams{};
        return true;
    }
    if (text.size() == 3 && is_seat_digit(text[0]) && text[1] == '+' && is_seat_digit(text[2])) {
        if (text[0] == text[2]) {
            why = "a team needs two different seats.";
            return false;
        }
        out = StartTeams{true, static_cast<uint8_t>(text[0] - '0'), static_cast<uint8_t>(text[2] - '0')};
        return true;
    }
    if (text.size() == 4 && is_seat_digit(text[0]) && text[1] == '+' && is_seat_digit(text[2]) && text[3] == '-') {
        if (text[0] == text[2]) {
            why = "a team needs two different seats.";
            return false;
        }
        const uint8_t a = static_cast<uint8_t>(text[0] - '0');
        const uint8_t b = static_cast<uint8_t>(text[2] - '0');
        out = StartTeams::from_seat_teams(pack_single_pair(a, b, kSeatTeam1));
        return true;
    }
    if (text.size() == 7 && is_seat_digit(text[0]) && text[1] == '+' && is_seat_digit(text[2]) && text[3] == ',' &&
        is_seat_digit(text[4]) && text[5] == '+' && is_seat_digit(text[6])) {
        const uint8_t a1 = static_cast<uint8_t>(text[0] - '0');
        const uint8_t b1 = static_cast<uint8_t>(text[2] - '0');
        const uint8_t a2 = static_cast<uint8_t>(text[4] - '0');
        const uint8_t b2 = static_cast<uint8_t>(text[6] - '0');
        const uint8_t packed = pack_two_pairs(a1, b1, a2, b2);
        if (packed == 0) {
            why = "a team needs four different seats across the two pairs.";
            return false;
        }
        out = StartTeams::from_seat_teams(packed);
        return true;
    }
    if (text.size() == 6 && (text[0] == 't' || text[0] == 'T') && text[1] == ':') {
        uint8_t packed = 0;
        for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
            const char c = text[2u + s];
            if (c < '0' || c > '2') {
                why = "write ffa, A+B, A+B-, A+B,C+D, or t:ABCD (each digit 0, 1, or 2; at most three per team).";
                return false;
            }
            packed = set_seat_team(packed, s, static_cast<uint8_t>(c - '0'));
        }
        if (!valid_seat_teams(packed)) {
            why = "at most three seats may belong to Team 1 and at most three to Team 2.";
            return false;
        }
        out = StartTeams::from_seat_teams(packed);
        return true;
    }
    why = "write ffa (free for all) or two different seats of 0 to 3 joined by +, for example 0+1, 0+1-, 0+1,2+3, or t:1100.";
    return false;
}

std::string start_teams_text(const StartTeams& teams) {
    if (!teams.any()) return "ffa";
    if (!teams.explicit_teams) {
        return std::string(1, static_cast<char>('0' + teams.a)) + "+" + std::string(1, static_cast<char>('0' + teams.b));
    }
    std::vector<uint8_t> t1;
    std::vector<uint8_t> t2;
    collect_team_seats(teams.seat_teams, t1, t2);
    if (t1.size() == 2 && t2.size() == 2) {
        return std::string(1, static_cast<char>('0' + t1[0])) + "+" + std::string(1, static_cast<char>('0' + t1[1]));
    }
    if (t1.size() == 2 && t2.empty()) {
        return std::string(1, static_cast<char>('0' + t1[0])) + "+" + std::string(1, static_cast<char>('0' + t1[1])) + "-";
    }
    std::string out = "t:";
    for (uint8_t s = 0; s < MAX_PLAYERS; ++s) out.push_back(static_cast<char>('0' + seat_team_at(teams.seat_teams, s)));
    return out;
}

uint8_t pack_start_teams_plan(const std::vector<std::array<uint8_t, 2>>& pairs) noexcept {
    uint8_t packed = 0;
    for (size_t i = 0; i < pairs.size() && i < 2; ++i) {
        const uint8_t team = (i == 0) ? kSeatTeam1 : kSeatTeam2;
        packed = set_seat_team(packed, pairs[i][0], team);
        packed = set_seat_team(packed, pairs[i][1], team);
    }
    return packed;
}

uint8_t pack_start_teams_plan(const StartTeamsPlan& plan) noexcept {
    if (!plan.groups.empty()) {
        uint8_t packed = 0;
        for (size_t i = 0; i < plan.groups.size() && i < 2; ++i) {
            const uint8_t team = (i == 0) ? kSeatTeam1 : kSeatTeam2;
            const uint8_t mask = plan.groups[i];
            for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
                if (((mask >> s) & 1u) != 0) packed = set_seat_team(packed, s, team);
            }
        }
        return packed;
    }
    return pack_start_teams_plan(plan.pairs);
}

uint8_t toggle_seat_in_team(uint8_t packed, uint8_t seat, uint8_t target_team, uint8_t active_roster) noexcept {
    if (seat >= MAX_PLAYERS || (target_team != kSeatTeam1 && target_team != kSeatTeam2)) return packed;
    const unsigned active = active_seat_count(active_roster);
    if (active < 3u) return 0;
    if (((active_roster >> seat) & 1u) == 0) return mask_seat_teams_to_roster(packed, active_roster);
    uint8_t cleaned = mask_seat_teams_to_roster(packed, active_roster);
    if (!valid_seat_teams(cleaned)) cleaned = 0;
    const uint8_t current = seat_team_at(cleaned, seat);
    if (current == target_team) {
        return set_seat_team(cleaned, seat, kSeatTeamSolo);
    }
    const unsigned max_per_team = (active >= 4u) ? 3u : 2u;
    unsigned target_count = 0;
    for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
        if (seat_team_at(cleaned, s) == target_team) ++target_count;
    }
    if (target_count >= max_per_team) return cleaned;
    return set_seat_team(cleaned, seat, target_team);
}

StartTeamsPlan plan_start_teams(const StartTeams& teams, uint8_t roster) {
    StartTeamsPlan plan;
    if (!teams.any()) return plan;
    const auto plays = [roster](uint8_t seat) { return seat < 4 && ((roster >> seat) & 1u) != 0; };
    if (!teams.explicit_teams) {
        if (teams.a == teams.b) {                                                       // (parse refuses it; a message or a struct that says it is told the same)
            plan.why = "a team needs two different seats.";
            plan.short_why = plan.why;
            return plan;
        }
        for (const uint8_t seat : {teams.a, teams.b}) {
            if (!plays(seat)) {
                set_missing_seat_reason(plan, seat);
                return plan;
            }
        }
        std::array<uint8_t, 2> others{};
        size_t count = 0;
        for (uint8_t seat = 0; seat < 4; ++seat) {
            if (plays(seat) && seat != teams.a && seat != teams.b) {
                if (count < others.size()) others[count] = seat;
                ++count;
            }
        }
        if (count == 0) {
            set_only_two_reason(plan);
            return plan;
        }
        plan.pairs.push_back({teams.a, teams.b});
        plan.groups.push_back(static_cast<uint8_t>((1u << teams.a) | (1u << teams.b)));
        if (count == 2) {
            plan.pairs.push_back(others);                                               // (one other seat plays alone)
            plan.groups.push_back(static_cast<uint8_t>((1u << others[0]) | (1u << others[1])));
        }
        return plan;
    }

    if (!valid_seat_teams(teams.seat_teams)) {
        plan.why = "invalid team assignment.";
        plan.short_why = plan.why;
        return plan;
    }
    std::vector<uint8_t> t1;
    std::vector<uint8_t> t2;
    collect_team_seats(teams.seat_teams, t1, t2);
    const unsigned active_total = active_seat_count(roster);
    const auto first_missing = [&](const std::vector<uint8_t>& seats) -> uint8_t {
        for (const uint8_t seat : seats) {
            if (!plays(seat)) return seat;
        }
        return 255;
    };

    if (t1.size() == 3 || t2.size() == 3) {
        const std::vector<uint8_t>& trio = (t1.size() == 3) ? t1 : t2;
        const uint8_t miss = first_missing(trio);
        if (miss != 255) {
            set_missing_seat_reason(plan, miss);
            return plan;
        }
        if (active_total <= 3u) {
            plan.why = "these are all the seats that play, and a match in which every team is allied ends at once.";
            plan.short_why = "all playing seats are on one team: that would end the match at once.";
            return plan;
        }
        const uint8_t mask = static_cast<uint8_t>((1u << trio[0]) | (1u << trio[1]) | (1u << trio[2]));
        plan.groups.push_back(mask);
        plan.pairs.push_back({trio[0], trio[1]});
        plan.pairs.push_back({trio[0], trio[2]});
        plan.pairs.push_back({trio[1], trio[2]});
        return plan;
    }
    if (t1.size() == 2 && t2.size() == 2) {
        const uint8_t miss1 = first_missing(t1);
        if (miss1 != 255) {
            set_missing_seat_reason(plan, miss1);
            return plan;
        }
        if (active_total <= 2u) {
            set_only_two_reason(plan);
            return plan;
        }
        plan.pairs.push_back({t1[0], t1[1]});
        plan.groups.push_back(static_cast<uint8_t>((1u << t1[0]) | (1u << t1[1])));
        if (first_missing(t2) == 255) {
            plan.pairs.push_back({t2[0], t2[1]});
            plan.groups.push_back(static_cast<uint8_t>((1u << t2[0]) | (1u << t2[1])));
        }
        return plan;
    }
    if (t1.size() == 2 || t2.size() == 2) {
        const std::vector<uint8_t>& pair_seats = (t1.size() == 2) ? t1 : t2;
        const uint8_t miss = first_missing(pair_seats);
        if (miss != 255) {
            set_missing_seat_reason(plan, miss);
            return plan;
        }
        if (active_total <= 2u) {
            set_only_two_reason(plan);
            return plan;
        }
        plan.pairs.push_back({pair_seats[0], pair_seats[1]});
        plan.groups.push_back(static_cast<uint8_t>((1u << pair_seats[0]) | (1u << pair_seats[1])));
        return plan;
    }
    // Partial selection (at most one seat on T1/T2): plays as FFA with no error
    return plan;
}

StartTeams start_teams_for(const StartTeams& room_own, bool by_leader, const StartTeams& asked) noexcept {
    if (room_own.any()) return room_own;
    return by_leader ? asked : StartTeams{};
}

std::vector<StartTeams> local_team_choices(uint8_t own_seat, uint8_t filled_mask) {
    std::vector<StartTeams> choices{StartTeams{}};
    size_t filled = 0;
    for (uint8_t seat = 0; seat < 4; ++seat) {
        if (seat != own_seat && ((filled_mask >> seat) & 1u) != 0) ++filled;
    }
    if (own_seat >= 4 || filled < 2) return choices;
    for (uint8_t seat = 0; seat < 4; ++seat) {
        if (seat != own_seat && ((filled_mask >> seat) & 1u) != 0) choices.push_back(StartTeams{true, own_seat, seat});
    }
    return choices;
}

std::vector<StartTeams> room_team_choices(uint8_t players) {
    std::vector<StartTeams> choices{StartTeams{}};
    if (players == 3) {
        choices.push_back(StartTeams{true, 0, 1});
        choices.push_back(StartTeams{true, 0, 2});
        choices.push_back(StartTeams{true, 1, 2});
    } else if (players == 4) {
        choices.push_back(StartTeams{true, 0, 1});
        choices.push_back(StartTeams{true, 0, 2});
        choices.push_back(StartTeams{true, 0, 3});
    }
    return choices;
}

std::vector<StartTeams> roster_team_choices(uint8_t roster) {
    std::vector<StartTeams> choices{StartTeams{}};
    std::array<uint8_t, MAX_PLAYERS> seats{};
    size_t count = 0;
    for (uint8_t seat = 0; seat < MAX_PLAYERS; ++seat) {
        if (((roster >> seat) & 1u) != 0) seats[count++] = seat;
    }
    if (count == 3) {
        choices.push_back(StartTeams{true, seats[0], seats[1]});
        choices.push_back(StartTeams{true, seats[0], seats[2]});
        choices.push_back(StartTeams{true, seats[1], seats[2]});
    } else if (count == 4) {
        for (size_t other = 1; other < 4; ++other) choices.push_back(StartTeams{true, seats[0], seats[other]});
    }
    return choices;
}

std::string start_teams_title(const StartTeams& teams, uint8_t roster) {
    if (!teams.any()) return "Free for all";
    const auto plays = [roster](uint8_t seat) { return seat < 4 && ((roster >> seat) & 1u) != 0; };
    if (!teams.explicit_teams) {
        const std::string pair = seat_word(teams.a) + " + " + seat_word(teams.b);
        if (!plays(teams.a) || !plays(teams.b)) return pair;
        std::string others;
        for (uint8_t seat = 0; seat < 4; ++seat) {
            if (plays(seat) && seat != teams.a && seat != teams.b) others += (others.empty() ? "" : " + ") + seat_word(seat);
        }
        return others.empty() ? pair : pair + " against " + others;
    }
    const StartTeamsPlan plan = plan_start_teams(teams, roster);
    if (plan.groups.empty()) {
        std::vector<uint8_t> t1;
        std::vector<uint8_t> t2;
        collect_team_seats(teams.seat_teams, t1, t2);
        const auto join_seats = [](const std::vector<uint8_t>& v) {
            std::string s;
            for (size_t i = 0; i < v.size(); ++i) {
                if (i > 0) s += " + ";
                s += seat_word(v[i]);
            }
            return s;
        };
        if (t1.size() >= 2) return join_seats(t1);
        if (t2.size() >= 2) return join_seats(t2);
        return "Free for all";
    }
    auto mask_words = [](uint8_t mask) {
        std::string s;
        for (uint8_t seat = 0; seat < MAX_PLAYERS; ++seat) {
            if (((mask >> seat) & 1u) == 0) continue;
            if (!s.empty()) s += " + ";
            s += seat_word(seat);
        }
        return s;
    };
    const std::string g0 = mask_words(plan.groups[0]);
    if (plan.groups.size() >= 2) {
        return g0 + " against " + mask_words(plan.groups[1]);
    }
    std::vector<uint8_t> solos;
    for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
        if (plays(s) && ((plan.groups[0] >> s) & 1u) == 0) solos.push_back(s);
    }
    if (solos.size() == 1) return g0 + " against " + seat_word(solos[0]);
    if (solos.size() == 2) return g0 + " vs " + seat_word(solos[0]) + " vs " + seat_word(solos[1]);
    return g0;
}

std::string start_teams_mode_label(const StartTeams& teams, uint8_t roster) {
    const unsigned active = active_seat_count(roster);
    if (active < 3u || !teams.any()) return "FFA";
    const StartTeamsPlan plan = plan_start_teams(teams, roster);
    if (plan.why.empty() && !plan.groups.empty()) {
        if (plan.has_trio()) return "3v1";
        if (plan.groups.size() >= 2) return "2v2";
        return active >= 4u ? "2v1v1" : "2v1";
    }
    if (teams.explicit_teams) {
        const uint8_t masked = mask_seat_teams_to_roster(teams.seat_teams, roster);
        std::vector<uint8_t> t1;
        std::vector<uint8_t> t2;
        collect_team_seats(masked, t1, t2);
        if (t1.size() == 1) return "Team 1: 1/2";
        if (t2.size() == 1) return "Team 2: 1/2";
    }
    return "FFA";
}

std::string start_teams_summary_banner(const StartTeams& teams, uint8_t roster) {
    const unsigned active = active_seat_count(roster);
    if (active < 3u) return "Need 3+ active seats for teams";
    if (!teams.any()) return std::string();
    const uint8_t masked = teams.explicit_teams ? mask_seat_teams_to_roster(teams.seat_teams, roster) : teams.packed();
    std::vector<uint8_t> t1;
    std::vector<uint8_t> t2;
    collect_team_seats(masked, t1, t2);
    const auto plays = [roster](uint8_t s) { return s < MAX_PLAYERS && ((roster >> s) & 1u) != 0; };
    const auto group_str = [](const std::vector<uint8_t>& v) {
        std::string s;
        for (size_t i = 0; i < v.size(); ++i) {
            if (i > 0) s += " + ";
            s += seat_word(v[i]);
        }
        return s;
    };
    auto all_play = [&](const std::vector<uint8_t>& v) {
        for (uint8_t s : v) {
            if (!plays(s)) return false;
        }
        return !v.empty();
    };
    const bool has_t1 = t1.size() >= 2 && all_play(t1);
    const bool has_t2 = t2.size() >= 2 && all_play(t2);
    if (has_t1 && has_t2) {
        return "2v2 active: Team 1 (" + group_str(t1) + ") vs Team 2 (" + group_str(t2) + ")";
    }
    if (has_t1 || has_t2) {
        const std::vector<uint8_t>& p = has_t1 ? t1 : t2;
        const std::string tname = has_t1 ? "Team 1" : "Team 2";
        std::vector<uint8_t> solos;
        for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
            bool in_p = false;
            for (uint8_t m : p) {
                if (m == s) { in_p = true; break; }
            }
            if (plays(s) && !in_p) solos.push_back(s);
        }
        if (solos.empty()) return std::string();
        const std::string prefix = (p.size() == 3)
            ? "3v1 active: "
            : (solos.size() >= 2 ? "2v1v1 active: " : "2v1 active: ");
        std::string out = prefix + tname + " (" + group_str(p) + ")";
        for (const uint8_t s : solos) out += " vs " + seat_word(s);
        return out;
    }
    if (t1.size() == 1) return "Pick 1 more for Team 1 (or plays FFA)";
    if (t2.size() == 1) return "Pick 1 more for Team 2 (or plays FFA)";
    return std::string();
}

void apply_start_teams(SimulationEngine& engine, const StartTeams& teams) {
    const StartTeamsPlan plan = plan_start_teams(teams, engine.roster_mask());
    for (const uint8_t mask : plan.groups) {
        std::vector<uint8_t> members;
        for (uint8_t s = 0; s < MAX_PLAYERS; ++s) {
            if (((mask >> s) & 1u) != 0) members.push_back(s);
        }
        if (members.size() == 2) {
            Command invite;
            invite.type = CommandType::AllianceInvite;
            invite.issuer = members[0];
            invite.other_player = members[1];
            engine.apply_command(invite);
            Command accept;
            accept.type = CommandType::AllianceAccept;
            accept.issuer = members[1];
            accept.other_player = members[0];
            engine.apply_command(accept);
        } else if (members.size() >= 3) {
            // Form the initial pair through standard commands (for News Flash / audio), then add the 3rd member to the mutual team group.
            Command invite;
            invite.type = CommandType::AllianceInvite;
            invite.issuer = members[0];
            invite.other_player = members[1];
            engine.apply_command(invite);
            Command accept;
            accept.type = CommandType::AllianceAccept;
            accept.issuer = members[1];
            accept.other_player = members[0];
            engine.apply_command(accept);
            engine.form_team_group(mask);
        }
    }
}

}  // namespace ants::sim
