#include "ants_server/bot_match_spec.hpp"

#include <algorithm>
#include <cstring>

#include "ants_net/protocol.hpp"

namespace ants::server {

namespace {

struct Word {
    const char* text;
    BotLevelChoice level;
};
const Word kLevelWords[] = {{"rmh", BotLevelChoice::RandomMediumHard}, {"easy", BotLevelChoice::Easy}, {"medium", BotLevelChoice::Medium}, {"hard", BotLevelChoice::Hard}, {"random", BotLevelChoice::RandomAny}};

const char* level_word(BotLevelChoice level) {
    for (const Word& w : kLevelWords) {
        if (w.level == level) return w.text;
    }
    return "rmh";
}

const char* rules_word(BotRules rules) { return rules == BotRules::HighestScore ? "highest-score" : rules == BotRules::Kills187 ? "187" : "random"; }
const char* teams_word(BotTeamsChoice teams) { return teams == BotTeamsChoice::FreeForAll ? "ffa" : teams == BotTeamsChoice::Split ? "split" : "random"; }

// A number from 2 to 4 in the page's words: "2", "3", "4", or the number itself
int bots_from(const ctl::JsonValue& v) {
    if (v.is_int()) return v.as_int_or(0) >= 2 && v.as_int_or(0) <= 4 ? static_cast<int>(v.as_int_or(0)) : -1;
    if (v.is_string() && v.str().size() == 1 && v.str()[0] >= '2' && v.str()[0] <= '4') return v.str()[0] - '0';
    return -1;
}

}  // namespace

// The lists that a server starts with (docs/SERVER_REPLAYS.md "The lists"): the original's game has the six maps of the original game and three of the library, 187 has five of the six (ISLANDS is a map where nobody can be struck) and an approved map of the players
const std::vector<BotRotationEntry>& bot_rotation_defaults(bool kills_187) {
    static const std::vector<BotRotationEntry> kHighestScore = {{"TINY.LVL", false},   {"SMALL.LVL", false},  {"MEDIUM.LVL", false},   {"GAUNTLET.LVL", false}, {"TREASURE.LVL", false},
                                                                {"ISLANDS.LVL", false}, {"POPcOrN.lvl", false}, {"HELLRAISER.lvl", false}, {"Bombz Away.lvl", false}};
    static const std::vector<BotRotationEntry> k187 = {{"TINY.LVL", false}, {"SMALL.LVL", false}, {"MEDIUM.LVL", false}, {"GAUNTLET.LVL", false}, {"TREASURE.LVL", false}, {"Fight Island.lvl", true}};
    return kills_187 ? k187 : kHighestScore;
}

const std::vector<BotSplit>& bot_splits(uint8_t bots) {
    static const std::vector<BotSplit> kFour = {{"12-34", {0, 1}}, {"13-24", {0, 2}}, {"14-23", {0, 3}}};
    static const std::vector<BotSplit> kThree = {{"1-23", {1, 2}}, {"2-13", {0, 2}}, {"3-12", {0, 1}}};
    static const std::vector<BotSplit> kNone;
    return bots == 4 ? kFour : bots == 3 ? kThree : kNone;
}

bool bot_map_name_shape_ok(const std::string& name) {
    if (name.empty() || name.size() > 96 || !net::valid_map_name(name)) return false;
    if (name.size() < 5) return false;
    const std::string tail = name.substr(name.size() - 4);
    return (tail[0] == '.') && (tail[1] == 'l' || tail[1] == 'L') && (tail[2] == 'v' || tail[2] == 'V') && (tail[3] == 'l' || tail[3] == 'L');
}

bool parse_bot_what(const ctl::JsonValue& json, BotWhat& out, std::string& error, uint32_t max_count) {
    BotWhat what;
    if (!json.is_object()) {
        error = "bad_count";
        return false;
    }
    const ctl::JsonValue& count = json.get("count");
    if (!count.is_int() || count.as_int_or(0) < 1 || count.as_int_or(0) > static_cast<int64_t>(max_count)) {
        error = "bad_count";
        return false;
    }
    what.count = static_cast<uint32_t>(count.as_int_or(1));

    if (json.has("every_s")) {                                                              // (left out: every match at once, as a schedule that was kept before there was a spacing)
        const ctl::JsonValue& every = json.get("every_s");
        if (!every.is_int() || every.as_int_or(-1) < 0 || every.as_int_or(-1) > static_cast<int64_t>(kBotSpacingMaxS) || every.as_int_or(-1) % static_cast<int64_t>(kBotSpacingStepS) != 0) {
            error = "bad_spacing";
            return false;
        }
        what.every_s = static_cast<uint32_t>(every.as_int_or(0));
    }

    const ctl::JsonValue& map = json.get("map");
    if (!map.is_string() || !(map.str() == kBotMapRotation || map.str() == kBotMapOriginal || map.str() == kBotMapPlayers || bot_map_name_shape_ok(map.str()))) {
        error = "bad_map";
        return false;
    }
    what.spec.map = map.str();

    const ctl::JsonValue& rules = json.get("rules");
    if (!rules.is_string() || !(rules.str() == "highest-score" || rules.str() == "187" || rules.str() == "random")) {
        error = "bad_rules";
        return false;
    }
    what.spec.rules = rules.str() == "highest-score" ? BotRules::HighestScore : rules.str() == "187" ? BotRules::Kills187 : BotRules::Random;

    const ctl::JsonValue& bots = json.get("bots");
    if (bots.is_string() && bots.str() == "random") {
        what.spec.bots = 0;
    } else {
        const int n = bots_from(bots);
        if (n < 0) {
            error = "bad_bots";
            return false;
        }
        what.spec.bots = static_cast<uint8_t>(n);
    }

    const ctl::JsonValue& levels = json.get("levels");
    if (!levels.is_array() || levels.size() > 4) {
        error = "bad_levels";
        return false;
    }
    for (size_t i = 0; i < levels.size(); ++i) {
        bool known = false;
        if (levels.at(i).is_string()) {
            for (const Word& w : kLevelWords) {
                if (levels.at(i).str() == w.text) {
                    what.spec.levels[i] = w.level;
                    known = true;
                }
            }
        }
        if (!known) {
            error = "bad_levels";
            return false;
        }
    }

    const ctl::JsonValue& teams = json.get("teams");
    if (!teams.is_string() || !(teams.str() == "ffa" || teams.str() == "split" || teams.str() == "random")) {
        error = "bad_teams";
        return false;
    }
    what.spec.teams = teams.str() == "ffa" ? BotTeamsChoice::FreeForAll : teams.str() == "split" ? BotTeamsChoice::Split : BotTeamsChoice::Random;
    if (what.spec.teams == BotTeamsChoice::Split) {
        const std::vector<BotSplit>& splits = bot_splits(what.spec.bots);        // (a split needs a number of bots: with 2, or with a draw of the number, there is none)
        const ctl::JsonValue& split = json.get("split");
        bool found = false;
        for (size_t i = 0; i < splits.size() && split.is_string(); ++i) {
            if (split.str() == splits[i].text) {
                what.spec.split = static_cast<int>(i);
                found = true;
            }
        }
        if (!found) {
            error = "bad_split";
            return false;
        }
    }
    out = what;
    return true;
}

ctl::JsonValue bot_what_json(const BotWhat& what) {
    ctl::JsonValue o = ctl::JsonValue::make_object();
    o.set("count", ctl::JsonValue::make_int(static_cast<int64_t>(what.count)));
    o.set("every_s", ctl::JsonValue::make_int(static_cast<int64_t>(what.every_s)));
    o.set("map", ctl::JsonValue::make_string(what.spec.map));
    o.set("rules", ctl::JsonValue::make_string(rules_word(what.spec.rules)));
    o.set("bots", ctl::JsonValue::make_string(what.spec.bots == 0 ? std::string("random") : std::to_string(what.spec.bots)));
    ctl::JsonValue levels = ctl::JsonValue::make_array();
    for (size_t i = 0; i < what.spec.levels.size(); ++i) levels.push_back(ctl::JsonValue::make_string(level_word(what.spec.levels[i])));          // (four, whatever the number of bots: a page that raises it finds a level for each)
    o.set("levels", std::move(levels));
    o.set("teams", ctl::JsonValue::make_string(teams_word(what.spec.teams)));
    const std::vector<BotSplit>& splits = bot_splits(what.spec.bots);
    o.set("split", ctl::JsonValue::make_string(what.spec.teams == BotTeamsChoice::Split && what.spec.split >= 0 && static_cast<size_t>(what.spec.split) < splits.size() ? splits[static_cast<size_t>(what.spec.split)].text : ""));
    return o;
}

std::string bot_spacing_words(uint32_t every_s) {
    const uint32_t whole = every_s / 60, rest = every_s % 60;
    return "one every " + std::to_string(whole) + (rest != 0 ? ".5" : "") + (whole == 1 && rest == 0 ? " minute" : " minutes");
}

std::string bot_what_words(const BotWhat& what) {
    std::string map = what.spec.map == kBotMapRotation ? "rotation map" : what.spec.map == kBotMapOriginal ? "original map" : what.spec.map == kBotMapPlayers ? "players' map" : what.spec.map;
    std::string text = std::to_string(what.count) + (what.count == 1 ? " match" : " matches") + ", " + map + ", ";
    text += what.spec.rules == BotRules::Random ? "random rules" : what.spec.rules == BotRules::Kills187 ? "rules 187" : "rules highest score";
    text += ", " + (what.spec.bots == 0 ? std::string("2 to 4") : std::to_string(what.spec.bots)) + " bots";
    if (what.count > 1 && what.every_s != 0) text += ", " + bot_spacing_words(what.every_s);
    return text;
}

namespace {

// Partitions `bots` indices into allied sides based on `teams`: allied groups first (from plan.groups),
// then each remaining ungrouped bot as a size-1 solo side.
std::vector<std::vector<size_t>> partition_bot_sides(const std::vector<ai::BotSpec>& bots, const sim::StartTeams& teams) {
    uint8_t roster = 0;
    for (const ai::BotSpec& b : bots) {
        if (b.seat < sim::MAX_PLAYERS) roster = static_cast<uint8_t>(roster | (1u << b.seat));
    }
    const sim::StartTeamsPlan plan = sim::plan_start_teams(teams, roster);
    std::vector<std::vector<size_t>> sides;
    uint8_t grouped = 0;
    if (plan.why.empty()) {
        for (const uint8_t mask : plan.groups) {
            std::vector<size_t> side;
            for (size_t i = 0; i < bots.size(); ++i) {
                if (bots[i].seat < sim::MAX_PLAYERS && ((static_cast<unsigned>(mask) >> bots[i].seat) & 1u) != 0u) {
                    side.push_back(i);
                }
            }
            if (!side.empty()) {
                grouped = static_cast<uint8_t>(grouped | mask);
                sides.push_back(std::move(side));
            }
        }
    }
    for (size_t i = 0; i < bots.size(); ++i) {
        if (bots[i].seat < sim::MAX_PLAYERS && ((static_cast<unsigned>(grouped) >> bots[i].seat) & 1u) == 0u) {
            sides.push_back(std::vector<size_t>{i});
        }
    }
    return sides;
}

}  // namespace

bool bot_match_composition_fair(const std::vector<ai::BotSpec>& bots, const sim::StartTeams& teams) {
    if (bots.size() < 2u || bots.size() > sim::MAX_PLAYERS) return false;
    const std::vector<std::vector<size_t>> sides = partition_bot_sides(bots, teams);
    if (sides.size() < 2u) return false;

    size_t max_side = 0;
    size_t min_side = sim::MAX_PLAYERS + 1u;
    for (const std::vector<size_t>& s : sides) {
        max_side = std::max(max_side, s.size());
        min_side = std::min(min_side, s.size());
    }

    // FFA (all sides size 1): matched difficulties across every seat.
    if (max_side == 1u) {
        const ai::Level first = bots[sides[0][0]].level;
        for (size_t i = 1; i < sides.size(); ++i) {
            if (bots[sides[i][0]].level != first) return false;
        }
        return true;
    }

    // 2v2 (two sides of size 2): symmetric sorted difficulty multisets.
    if (sides.size() == 2u && sides[0].size() == 2u && sides[1].size() == 2u) {
        std::array<ai::Level, 2> a{bots[sides[0][0]].level, bots[sides[0][1]].level};
        std::array<ai::Level, 2> b{bots[sides[1][0]].level, bots[sides[1][1]].level};
        if (a[0] > a[1]) std::swap(a[0], a[1]);
        if (b[0] > b[1]) std::swap(b[0], b[1]);
        return a == b;
    }

    // Asymmetric handicap (2v1, 3v1, or 2v1v1): the outnumbered solo side(s) must share one
    // difficulty strictly stronger than the uniform difficulty of the larger allied team.
    if (max_side >= 2u && min_side == 1u) {
        bool have_group = false;
        ai::Level group_level = ai::Level::Easy;
        bool have_solo = false;
        ai::Level solo_level = ai::Level::Hard;
        for (const std::vector<size_t>& s : sides) {
            if (s.size() >= 2u) {
                if (have_group) return false;
                have_group = true;
                group_level = bots[s[0]].level;
                for (size_t k = 1; k < s.size(); ++k) {
                    if (bots[s[k]].level != group_level) return false;
                }
            } else {
                const ai::Level lv = bots[s[0]].level;
                if (!have_solo) {
                    have_solo = true;
                    solo_level = lv;
                } else if (lv != solo_level) {
                    return false;
                }
            }
        }
        return have_group && have_solo && static_cast<uint8_t>(group_level) < static_cast<uint8_t>(solo_level);
    }

    return false;
}

void assign_fair_bot_levels(std::vector<ai::BotSpec>& bots, const sim::StartTeams& teams, bool allow_easy, uint32_t draw_main, uint32_t draw_order) {
    if (bots.empty()) return;
    const std::vector<std::vector<size_t>> sides = partition_bot_sides(bots, teams);
    if (sides.empty()) return;

    size_t max_side = 0;
    size_t min_side = sim::MAX_PLAYERS + 1u;
    for (const std::vector<size_t>& s : sides) {
        max_side = std::max(max_side, s.size());
        min_side = std::min(min_side, s.size());
    }

    // 1. FFA (all solo seats): matched difficulty across all seats.
    if (max_side == 1u) {
        ai::Level lv = ai::Level::Medium;
        if (allow_easy) {
            const uint32_t pick = draw_main % 3u;
            lv = pick == 0u ? ai::Level::Easy : pick == 1u ? ai::Level::Medium : ai::Level::Hard;
        } else {
            lv = (draw_main % 2u) == 0u ? ai::Level::Medium : ai::Level::Hard;
        }
        for (ai::BotSpec& b : bots) b.level = lv;
        return;
    }

    // 2. 2v2 (two pairs): symmetric pair difficulties, with unbiased seat order within each pair.
    if (sides.size() == 2u && sides[0].size() == 2u && sides[1].size() == 2u) {
        ai::Level hi = ai::Level::Hard;
        ai::Level lo = ai::Level::Hard;
        if (allow_easy) {
            static constexpr std::array<std::array<ai::Level, 2>, 6> kAny2v2{{
                {ai::Level::Hard, ai::Level::Hard},
                {ai::Level::Medium, ai::Level::Medium},
                {ai::Level::Easy, ai::Level::Easy},
                {ai::Level::Hard, ai::Level::Medium},
                {ai::Level::Hard, ai::Level::Easy},
                {ai::Level::Medium, ai::Level::Easy},
            }};
            const auto& chosen = kAny2v2[draw_main % kAny2v2.size()];
            hi = chosen[0];
            lo = chosen[1];
        } else {
            static constexpr std::array<std::array<ai::Level, 2>, 3> kRmh2v2{{
                {ai::Level::Hard, ai::Level::Hard},
                {ai::Level::Medium, ai::Level::Medium},
                {ai::Level::Hard, ai::Level::Medium},
            }};
            const auto& chosen = kRmh2v2[draw_main % kRmh2v2.size()];
            hi = chosen[0];
            lo = chosen[1];
        }
        for (uint32_t si = 0; si < 2u; ++si) {
            const bool swap_slots = ((draw_order >> si) & 1u) != 0u;
            bots[sides[si][0]].level = swap_slots ? lo : hi;
            bots[sides[si][1]].level = swap_slots ? hi : lo;
        }
        return;
    }

    // 3. Asymmetric handicap (2v1, 3v1 boss raid, or 2v1v1): allied team weaker, solo boss stronger.
    if (max_side >= 2u && min_side == 1u) {
        ai::Level group_lv = ai::Level::Medium;
        ai::Level solo_lv = ai::Level::Hard;
        if (allow_easy) {
            if (max_side >= 3u) {
                static constexpr std::array<std::array<ai::Level, 2>, 3> kAny3v1{{
                    {ai::Level::Easy, ai::Level::Hard},
                    {ai::Level::Medium, ai::Level::Hard},
                    {ai::Level::Easy, ai::Level::Medium},
                }};
                const auto& chosen = kAny3v1[draw_main % kAny3v1.size()];
                group_lv = chosen[0];
                solo_lv = chosen[1];
            } else {
                static constexpr std::array<std::array<ai::Level, 2>, 3> kAny2v1{{
                    {ai::Level::Medium, ai::Level::Hard},
                    {ai::Level::Easy, ai::Level::Medium},
                    {ai::Level::Easy, ai::Level::Hard},
                }};
                const auto& chosen = kAny2v1[draw_main % kAny2v1.size()];
                group_lv = chosen[0];
                solo_lv = chosen[1];
            }
        } else {
            // RandomMediumHard: 2 Medium vs 1 Hard (for 2v1) or 3 Medium vs 1 Hard (for 3v1).
            group_lv = ai::Level::Medium;
            solo_lv = ai::Level::Hard;
        }
        for (const std::vector<size_t>& s : sides) {
            const ai::Level lv = s.size() >= 2u ? group_lv : solo_lv;
            for (const size_t idx : s) bots[idx].level = lv;
        }
    }
}

}  // namespace ants::server
