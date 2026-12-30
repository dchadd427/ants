#include "commander_state.hpp"

#include <algorithm>
#include <cstring>

#include "ants_ai/contact_eta.hpp"

namespace ants::ai {

CommanderParams CommanderParams::for_level(Level level) noexcept {
    // The seat profile supplies reaction time and jitter.
    constexpr CommanderParams levels[] = {
        {100, 400, 18, 12, 120},
        {40, 200, 9, 40, 44},
        {20, 120, 3, 100, 16}
    };
    return levels[static_cast<size_t>(level)];
}

namespace {

using P = CommanderParams;
// Bounds keep every product below 2^32 in the goal and harvest arithmetic.
constexpr CommanderKnob kKnobs[] = {
    {"goal_economy", &P::goal_economy, 1000},
    {"goal_defend", &P::goal_defend, 1000},
    {"goal_raid", &P::goal_raid, 1000},
    {"raid_min_loot", &P::raid_min_loot, 100000},
    {"goal_breach", &P::goal_breach, 1000},
    {"goal_island", &P::goal_island, 1000},
    {"goal_endgame", &P::goal_endgame, 1000},
    {"goal_decisive", &P::goal_decisive, 1000},
    {"challenger_lead_percent", &P::challenger_lead_percent, 1000},
    {"defend_ticks", &P::defend_ticks, 100000},
    {"contested_ticks", &P::contested_ticks, 100000},
    {"contested_fighters", &P::contested_fighters, 10},
    {"eco_bonus", &P::eco_bonus, 1000},
    {"siege_breach_bonus", &P::siege_breach_bonus, 1000},
    {"siege_bomber_pickup", &P::siege_bomber_pickup, 30},
    {"contested_trip_percent", &P::contested_trip_percent, 10000},
    {"pack_per_target", &P::pack_per_target, 10},
    {"pack_crowd", &P::pack_crowd, 10},
    {"pack_hp_weight", &P::pack_hp_weight, 1000},
    {"pack_regap_ticks", &P::pack_regap_ticks, 1000},
    {"chase_timeout_ticks", &P::chase_timeout_ticks, 100000},
    {"retaliate_ticks", &P::retaliate_ticks, 100000},
    {"drown_aim_tiles", &P::drown_aim_tiles, 6},
    {"rejoin_reach", &P::rejoin_reach, 40},
    // Phase 18 playbooks and the situational Cheerio reserve.
    {"playbooks", &P::playbooks, 1},
    {"playbook_eco", &P::playbook_eco, 1000},
    {"playbook_raid", &P::playbook_raid, 1000},
    {"playbook_fire", &P::playbook_fire, 1000},
    {"playbook_cutoff", &P::playbook_cutoff, 1000},
    {"playbook_stall_ticks", &P::playbook_stall_ticks, 100000},
    {"playbook_pivot_percent", &P::playbook_pivot_percent, 100},
    {"fire_base_radius", &P::fire_base_radius, 20},
    {"fire_min_traffic", &P::fire_min_traffic, 50},
    {"cutoff_min_food", &P::cutoff_min_food, 100000},
    {"cutoff_min_detour", &P::cutoff_min_detour, 1000},
    {"cutoff_self_percent", &P::cutoff_self_percent, 1000},
    {"cutoff_trench_tiles", &P::cutoff_trench_tiles, 8},
    {"cheerio_situational", &P::cheerio_situational, 1},
    {"cheerio_tight_margin", &P::cheerio_tight_margin, 100000},
    {"cheerio_threat_radius", &P::cheerio_threat_radius, 40},
    // Phase 19 escorted Fire Base-Burn and Bomber Cut-Off timing.
    {"fire_escort_min", &P::fire_escort_min, 4},
    {"fire_escort_radius", &P::fire_escort_radius, 20},
    {"cutoff_min_tick", &P::cutoff_min_tick, 100000},
    {"cutoff_min_gain", &P::cutoff_min_gain, 1000},
    {"cutoff_threat_radius", &P::cutoff_threat_radius, 20},
    // Phase 20 team coordination and the early rush guard.
    {"team_coord", &P::team_coord, 1},
    {"team_yield_percent", &P::team_yield_percent, 1000},
    {"team_pile_crowd", &P::team_pile_crowd, 10},
    {"team_defend_radius", &P::team_defend_radius, 40},
    {"team_focus_radius", &P::team_focus_radius, 20},
    {"team_assist_reach", &P::team_assist_reach, 20},
    {"team_worker_fights", &P::team_worker_fights, 1},
    {"rush_guard", &P::rush_guard, 1},
    {"rush_window_ticks", &P::rush_window_ticks, 100000},
    {"rush_radius", &P::rush_radius, 40},
    {"rush_line_radius", &P::rush_line_radius, 10},
    {"rush_defenders", &P::rush_defenders, 5},
    // Phase 21 Bomber and Fire Ant meta.
    {"bomber_meta", &P::bomber_meta, 1},
    {"bomb_hat_reach", &P::bomb_hat_reach, 200},
    {"bomb_duel_hat_reach", &P::bomb_duel_hat_reach, 200},
    {"bomb_perimeter", &P::bomb_perimeter, 8},
    {"bomb_ring", &P::bomb_ring, 20},
    {"bomb_lane_gap", &P::bomb_lane_gap, 6},
    {"bomb_fight_reach", &P::bomb_fight_reach, 20},
    {"bomb_defuse_radius", &P::bomb_defuse_radius, 40},
    {"torch_lock", &P::torch_lock, 1},
    {"torch_far", &P::torch_far, 200},
    {"torch_window_ticks", &P::torch_window_ticks, 100000},
    {"torch_hunt_reach", &P::torch_hunt_reach, 20},
    // Phase 22 human-playtest fixes.
    {"thief_guard", &P::thief_guard, 1},
    {"thief_guard_radius", &P::thief_guard_radius, 30},
    {"thief_guard_reach", &P::thief_guard_reach, 30},
    {"thief_guard_workers", &P::thief_guard_workers, 5},
    {"torch_opportunist", &P::torch_opportunist, 2},
    {"torch_open_tick", &P::torch_open_tick, 100000},
    {"torch_hat_radius", &P::torch_hat_radius, 40},
    {"bomb_duel_near", &P::bomb_duel_near, 40},
    {"bomb_duel_far", &P::bomb_duel_far, 200},
    {"bomb_duel_after", &P::bomb_duel_after, 100000},
    {"team_supply_flow", &P::team_supply_flow, 1},
    {"team_hatch_cap", &P::team_hatch_cap, 8},
    // Phase 23 zero-idle Combat Ants and offensive base mines.
    {"combat_harvest", &P::combat_harvest, 2},
    {"combat_leash", &P::combat_leash, 20},
    {"combat_contest_radius", &P::combat_contest_radius, 20},
    {"base_bomb", &P::base_bomb, 2},
    {"base_bomb_count", &P::base_bomb_count, 6},
    {"base_bomb_guard", &P::base_bomb_guard, 20},
    {"base_bomb_reach", &P::base_bomb_reach, 200},
    // Phase 24 contested-midfield-first harvesting.
    {"midfield_first", &P::midfield_first, 2},
    {"midfield_rate_percent", &P::midfield_rate_percent, 200},
    // Phase 24.1 the Fire Ant stands by a shut lock to re-light it.
    {"torch_relight_ticks", &P::torch_relight_ticks, 3600},
    // Phase 25 hole rings kept alive: own, ally and lock walls put out and lit again before they burn out.
    {"ring_keep", &P::ring_keep, 2},
    {"ring_refresh_ticks", &P::ring_refresh_ticks, 3000},
    {"ring_clear", &P::ring_clear, 20},
    {"ring_lock", &P::ring_lock, 2},
    {"ring_thefts", &P::ring_thefts, 20},
    {"ally_ring", &P::ally_ring, 1},
    {"ally_ring_far", &P::ally_ring_far, 60},
    // Phase 26 (#724): Hard CommanderBot Tier-1 survival & recovery.
    {"cage_breach", &P::cage_breach, 1},
    {"smart_clicks", &P::smart_clicks, 1},
    {"chase_leash", &P::chase_leash, 1},
    {"peel_defense", &P::peel_defense, 1},
    {"shore_safety", &P::shore_safety, 1},
    {"island_survival", &P::island_survival, 1},
    {"colony_hygiene", &P::colony_hygiene, 1},
};

// Issue #701: removed switches. Each one's non-default branch lost league play: cheerio_reserve (Phase 16, every
// timing lost TREASURE to Standard), team_control, team_assist and team_rally (Phase 22, TINY 2v2: 1 of 60 won).
constexpr const char* kRetiredKnobs[] = {"cheerio_reserve", "team_control", "team_assist", "team_rally"};

constexpr const char* kStyleNames[] = {"auto", "balanced", "raider", "eco", "powerup", "siege", "thief"};
constexpr const char* kPlaybookNames[] = {"eco", "raid", "fire_burn", "cutoff"};

}  // namespace

const CommanderKnob* commander_knobs(size_t& count) noexcept {
    count = sizeof(kKnobs) / sizeof(kKnobs[0]);
    return kKnobs;
}

const char* const* commander_retired_knobs(size_t& count) noexcept {
    count = sizeof(kRetiredKnobs) / sizeof(kRetiredKnobs[0]);
    return kRetiredKnobs;
}

bool set_commander_param(CommanderParams& p, const std::string& key, int64_t value, std::string& err) {
    for (const char* retired : kRetiredKnobs) {
        if (key != retired) continue;
        if (value == 0) return true;   // the old default: nothing to change
        err = key + " was removed (#701): only 0, its old default, is accepted";
        return false;
    }
    for (const auto& knob : kKnobs) {
        if (key != knob.name) continue;
        if (value < 0 || value > static_cast<int64_t>(knob.max)) {
            err = key + " must be 0.." + std::to_string(knob.max);
            return false;
        }
        p.*knob.field = static_cast<uint32_t>(value);
        return true;
    }
    err = "unknown commander parameter '" + key + "'";
    return false;
}

bool parse_commander_style(const std::string& text, CommanderStyle& out) noexcept {
    std::string lower = text;
    for (auto& ch : lower) if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    for (size_t i = 0; i < sizeof(kStyleNames) / sizeof(kStyleNames[0]); ++i) {
        if (lower != kStyleNames[i]) continue;
        out = static_cast<CommanderStyle>(i);
        return true;
    }
    return false;
}

const char* commander_style_name(CommanderStyle style) noexcept {
    const auto i = static_cast<size_t>(style);
    return i < sizeof(kStyleNames) / sizeof(kStyleNames[0]) ? kStyleNames[i] : "auto";
}

const char* playbook_name(Playbook playbook) noexcept {
    const auto i = static_cast<size_t>(playbook);
    return i < sizeof(kPlaybookNames) / sizeof(kPlaybookNames[0]) ? kPlaybookNames[i] : "eco";
}

bool CommanderPlan::select(const Scores& scores, uint64_t tick, uint32_t minimum_hold, uint32_t lead_percent) {
    const auto best = std::max_element(scores.begin(), scores.end());
    const auto candidate = static_cast<ColonyGoal>(best - scores.begin());
    if (initialized && (candidate == goal || tick - since < minimum_hold ||
                        100ull * *best < uint64_t{lead_percent} * scores[static_cast<size_t>(goal)])) return false;
    const bool switched = initialized;
    goal = candidate;
    since = tick;
    initialized = true;
    return switched;
}

// The bite index unifies duplicate footprints. Attribute each disappearance
// to just the closest contested site at its last observed position.
void CommanderBot::State::assess_food(const BotView& v) {
    const auto& map = *v.map();
    const auto& home = map.hill(v.seat());
    constexpr uint64_t cooldown = 27 * 20;
    for (const auto& seen : last_seen) {
        const auto id = seen.first;
        const auto tile = seen.second;
        if (std::any_of(v.mine().begin(), v.mine().end(), [id](const AntView& a) { return a.id == id; })) continue;
        Zone* lost = nullptr;
        int distance = 6;
        for (auto& entry : zones) {
            auto& z = entry.second;
            const int d = tile.chebyshev_dist(z.anchor);
            if (!z.open || !z.neutral || d >= distance) continue;
            distance = d;
            lost = &z;
        }
        if (!lost) continue;
        if (lost->loss_until > v.tick()) {
            lost->conceded_until = v.tick() + cooldown;
            lost->loss_until = 0;
        } else lost->loss_until = v.tick() + cooldown;
    }
    last_seen.clear();
    for (const auto& a : v.mine()) last_seen[a.id] = a.tile;
    for (auto& entry : zones) entry.second.open = false;
    limits.clear();
    constexpr int rich_bite = 25;
    bool has_reserve = false, rich_center = false;
    escort = fallback = Tile{-1, -1};
    int best = -1, nearest = 10000, frontier_cost = 0;
    uint64_t units = 0, initial = 0;
    for (const auto& p : map.piles()) if (p.index == p.bite_index) initial += p.units;
    for (const auto& p : v.piles()) {
        const auto* info = map.pile(p.index);
        if (!info || info->bite_index != p.index) continue;
        units += p.remaining;
        auto& z = zones[p.index];
        z.anchor = p.anchor;
        const int own = p.anchor.chebyshev_dist(home.entrance);
        int other = 10000;
        z.enemy_closer = false;
        for (uint8_t i = 0; i < sim::MAX_PLAYERS; ++i) {
            if (i == v.seat() || i == v.ally() || v.rows()[i].dropped || !map.hill(i).present) continue;
            const auto& path = info->approach[i];
            if (path.reachable() && path.cost < info->approach[v.seat()].cost) z.enemy_closer = true;
            const int d = p.anchor.chebyshev_dist(map.hill(i).entrance);
            if (d < other) {
                other = d;
                z.enemy = map.hill(i).entrance;
            }
        }
        z.ratio = 100 * own / std::max(1, other);
        z.neutral = z.ratio >= 55 && z.ratio <= 145;
        z.frontier = z.ratio >= 65 && z.ratio <= 125;
        z.power = z.opposition = z.allies = 0;
        const auto power = [](const AntView& a) { return a.hp * (a.type == Type::Combat ? 2 : 1); };
        for (const auto& a : v.mine()) if (a.tile.chebyshev_dist(p.anchor) <= 5) z.power += power(a);
        for (const auto& a : v.others()) {
            if (a.tile.chebyshev_dist(p.anchor) > 5) continue;
            if (a.team != v.ally()) z.opposition += power(a);
            else {
                z.power += power(a);
                if (a.holding || a.type == Type::Worker) ++z.allies;
            }
        }
        if (z.neutral && v.tick() >= z.conceded_until && z.opposition >= 30 &&
            z.opposition > 2 * z.power) z.conceded_until = v.tick() + cooldown;
        z.open = v.tick() >= z.conceded_until;
        if (!z.open || !info->approach[v.seat()].reachable()) continue;
        if (z.ratio < 55 && p.remaining <= 10) has_reserve = true;
        if (z.neutral && p.value >= rich_bite && p.remaining >= 10 && (z.enemy_closer || v.score() < 100) &&
            MapInfo::trip_ticks_for_cost(info->approach[v.seat()].cost) < static_cast<int64_t>(v.ticks_left()))
            rich_center = true;
        if (z.ratio <= 145 && own < nearest && z.allies < 2) {
            nearest = own;
            fallback = info->approach[v.seat()].click;
        }
        if (!z.frontier || z.allies >= 2) continue;
        const int rank = 10000 * p.value / (1 + info->approach[v.seat()].cost);
        if (rank < best || (rank == best && !(mix64(preference ^ p.index) & 1))) continue;
        best = rank;
        frontier_cost = info->approach[v.seat()].cost;
        const int scale = std::max(1, other);
        escort = {p.anchor.x + 3 * (z.enemy.x - p.anchor.x) / scale,
                  p.anchor.y + 3 * (z.enemy.y - p.anchor.y) / scale};
    }
    // Allied squads already divide coverage. In a solo race, keep pressure
    // beyond the first deposits where the enemy has the shorter route.
    race_reserves = rich_center && has_reserve && opening_crew > 3 && v.ally() >= sim::MAX_PLAYERS;
    // Give the first wave a frontier destination when the bank can
    // already pay for a replacement. Empty starts need a fast deposit.
    const bool opening_race = best >= 0 && v.tick() < 80 && v.score() >= 200;
    scarce = units <= 3 || (initial && units * 10 <= initial);
    for (const auto& p : v.piles()) {
        const auto* info = map.pile(p.index);
        if (!info) continue;
        const auto& z = zones[info->bite_index];
        bool yield = false;
        if (v.ally() < sim::MAX_PLAYERS && z.allies && fallback.x >= 0 && !z.frontier) {
            const auto& ally = info->approach[v.ally()];
            const auto& own = info->approach[v.seat()];
            yield = ally.reachable() && (!own.reachable() || ally.cost < own.cost ||
                (ally.cost == own.cost && v.ally() < v.seat()));
        }
        // An unstaked reserve is useful when the ally already covers this
        // pile. Never drop our own workers when both sides are present.
        const bool covered = z.allies >= 2 && !z.opposition && fallback.x >= 0 &&
            std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
                return a.tile.chebyshev_dist(p.anchor) <= 5;
            });
        if (z.open && !covered && !race_reserves && !opening_race && !z.opposition) continue;
        if (!z.open || yield || covered) limits[p.index] = 0;
        // A large stack of cheap bites can otherwise crowd out both rich routes.
        else if (race_reserves && z.neutral && p.value < rich_bite) limits[p.index] = 0;
        // Leave a gatherer for the next rich pile when we lose the footrace.
        else if (race_reserves && z.frontier) limits[p.index] = z.enemy_closer ? 3u : 4u;
        // Small crews need nearby reserves, even during the opening race.
        else if (opening_crew <= 3 && v.ally() < sim::MAX_PLAYERS) continue;
        else if (opening_race && !z.frontier) limits[p.index] = 0;
        else if (z.ratio > 145) {
            const bool steal = !z.opposition && p.value >= 25 && z.ratio <= 250;
            limits[p.index] = steal || (scarce && z.opposition < 20) ? 1u : 0u;
        } else if (best >= 0 && z.ratio < 55 && v.score() >= 200 &&
                   info->approach[v.seat()].cost >= frontier_cost && z.power == 0) limits[p.index] = 0;
    }
    // Short-handed crews cannot afford to leave a reachable route unused.
    if (opening_crew <= 4 && map.piles().size() > 2) limits.clear();
    // Phase 20 (+ Phase 26 ally home-pile exclusion): leave the ally's home and closer worked piles to it.
    if (team_on(v)) team_food(v);
    harvest.set_pile_limits(limits);
}

void CommanderBot::State::command(const BotView& v) {
    const auto& map = *v.map();
    const auto& hill = map.hill(v.seat());
    const bool brawl = v.game_mode() == sim::GameMode::Kills187;
    const bool opening = !plan.initialized;
    next_plan = v.tick() + params.cadence;
    if (opening && !brawl) {
        for (int y = 0; !water && y < map.height(); ++y) {
            for (int x = 0; x < map.width(); ++x) {
                if (v.grid().get_cell({x, y}).terrain_type != sim::TERRAIN_WATER) continue;
                water = true;
                break;
            }
        }
        // Recruit a mobile pair only where we can actually field one.
        const auto ready = std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& a) { return a.type == Type::Combat; });
        const auto hats = std::count_if(map.powerups().begin(), map.powerups().end(), [&](const PowerUpInfo& p) {
            return p.type == Type::Combat && p.approach[v.seat()].reachable();
        });
        escort_opening = ready + hats >= 2;
    }
    if (!brawl) {
        std::vector<Tile> obstacles;
        for (const auto& b : v.bombs()) obstacles.push_back(b.tile);
        for (const auto& f : v.fire_walls()) obstacles.push_back(f.tile);
        const auto& mask = v.walkable_mask(v.seat());
        if (opening || terrain != mask || obstacles != hazards || v.fog_of_war()) {
            gates = GateInfo::analyse(map, v.grid(), v.seat());
            terrain = mask;
            hazards = std::move(obstacles);
        }
        // Keep take-off geometry even when a planted bomb covers its site.
        if (opening || v.fog_of_war()) islands = IslandInfo::analyse(map, v.grid(), v.seat());
        const bool reachable = std::any_of(gates.piles().begin(), gates.piles().end(), [&](const GateTarget& g) {
            return g.free() && std::any_of(v.piles().begin(), v.piles().end(),
                [&](const PileView& p) { return p.index == g.index; });
        });
        if (opening) {
            const bool has_token_row = std::any_of(islands.token_groups().begin(), islands.token_groups().end(),
                [](const TokenGroup& g) { return g.members.size() >= 3u; });
            island_token_map = params.island_survival && !reachable && !v.piles().empty() && gates.home() >= 0 &&
                               gates.bomb_cell_count() == 0 && has_token_row;
        }
        const bool keep_island_sealed = island_token_map && !connected;
        if (reachable && !keep_island_sealed) static_map_open = true;
        const bool was_sealed = sealed;
        const bool raw_sealed = (!reachable || keep_island_sealed) && !v.piles().empty() && gates.home() >= 0;
        const bool dynamic_fire_cage = params.cage_breach && !minefield && !v.fire_walls().empty() &&
            (fire_caged || (raw_sealed && (static_map_open || has_tight_home_fire_cage(v))));
        sealed = raw_sealed && !dynamic_fire_cage;
        if (params.cage_breach && dynamic_fire_cage && !fire_caged) update_fire_cage(v);
        if (was_sealed && !sealed) {
            breach.cancel(ledger);
            field_work.cancel(ledger);
            for (const auto& a : v.mine()) {
                if (!a.holding || map.walking_cost(v.seat(), a.tile) >= 0) flights.erase(a.id);
            }
        }
        if (opening) opening_crew = v.mine().size();
        long_haul = !sealed && !map.piles().empty() && std::none_of(map.piles().begin(), map.piles().end(), [&](const auto& p) {
            const auto& path = p.approach[v.seat()];
            return path.reachable() && path.cost < 700;
        });
        // A temporary launch bomb on an island is not a map minefield.
        if (opening && sealed) escort_opening = false;
        if (opening) minefield = sealed && gates.bomb_cell_count() > 0;
        tactics.gate_map = sealed && minefield;
        if (opening && sealed && !minefield && !island_token_map) {
            plan_breakout(v);
            if (!breakouts.empty()) plan_breakout(v);
        }
        if (connected) long_haul = false;
    }
    shore_rally = {-1, -1};
    bridge = mine = fire = raid = Tile{-1, -1};
    for (const auto& gate : gates.piles()) {
        if (gate.free()) continue;
        if (v.grid().has_fire_at(gate.fire_cell)) fire = gate.fire_cell;
        if (v.grid().has_bomb_at(gate.bomb_cell)) mine = gate.bomb_cell;
    }
    for (const auto& ch : islands.channels()) {
        const auto home = map.hill_component(v.seat());
        if (ch.a != home && ch.b != home) continue;
        const auto* far = islands.component(ch.a == home ? ch.b : ch.a);
        if (!far || std::none_of(v.piles().begin(), v.piles().end(), [&](const PileView& p) {
            return std::find(far->piles.begin(), far->piles.end(), p.index) != far->piles.end();
        })) continue;
        for (size_t i = 0; i < ch.tiles.size(); ++i) {
            const Tile t = ch.tiles[ch.a == home ? i : ch.tiles.size() - 1 - i];
            if (bridge_water(v.grid(), t) && !v.grid().get_cell(t).has_completed_bridge()) {
                bridge = t;
                const auto first = ch.a == home ? ch.tiles.front() : ch.tiles.back();
                for (int y = first.y - 1; y <= first.y + 1; ++y)
                    for (int x = first.x - 1; x <= first.x + 1; ++x)
                        if (map.component(v.seat(), {x, y}) == home &&
                            (shore_rally.x < 0 || Tile{x, y}.chebyshev_dist(hill.entrance) < shore_rally.chebyshev_dist(hill.entrance)))
                            shore_rally = {x, y};
                break;
            }
        }
        if (bridge.x >= 0) break;
    }
    if (!brawl) assess_food(v);
    // Give a contested squad time to reach its formation before reallocating.
    // Actual casualties, interrupted casts and raids can still force an early look.
    if (!sealed && ((!long_haul && escort_opening) || (v.ally() < sim::MAX_PLAYERS && opening_crew > 4)))
        next_plan += params.cadence;
    leader = sim::MAX_PLAYERS;
    int32_t loot = 0;
    int32_t rival_team_score = 0;
    for (uint8_t team = 0; team < sim::MAX_PLAYERS; ++team) {
        const auto& row = v.rows()[team];
        if (team == v.seat() || team == v.ally() || row.dropped || !map.hill(team).present) continue;
        rival_team_score = std::max(rival_team_score, row.score);
        const int32_t hill_score = params.colony_hygiene ? row.individual_score : row.score;
        if (hill_score <= loot) continue;
        leader = team;
        loot = hill_score;
        raid = map.hill(team).entrance;
    }
    const bool danger = hill.present && !brawl && (earliest_enemy_contact_ticks(v, hill.raid, 60) <= 60 ||
        any_enemy(v, [&](const AntView& e) { return e.type == Type::Thief && e.tile.chebyshev_dist(hill.raid) <= 8; }));
    if (danger) defend_until = std::max(defend_until, v.tick() + params.defend_ticks);
    const bool rush = rushing(v) && !danger;
    const bool blocked = fire.x >= 0 || mine.x >= 0;
    const bool empty = v.piles().empty();
    CommanderPlan::Scores scores{
        empty ? 20u : params.goal_economy, v.tick() < defend_until ? params.goal_defend : 10u,
        brawl ? 500u : loot >= static_cast<int64_t>(params.raid_min_loot) ? params.goal_raid : 0u,
        blocked ? params.goal_breach : 0u, bridge.x >= 0 ? params.goal_island : 0u,
        scarce || empty ? params.goal_endgame : 0u
    };
    // Preserve paired escort assignments. Elsewhere the style bonuses stay
    // below active defense and decisive endgames even with Easy jitter.
    if (!brawl && !escort_opening) {
        if (style == CommanderStyle::Eco && !empty && !sealed && !scarce)
            scores[static_cast<size_t>(ColonyGoal::Economy)] += params.eco_bonus;
        if (style == CommanderStyle::Raider && loot > 0)
            scores[static_cast<size_t>(ColonyGoal::Raid)] = 175;
        if (style == CommanderStyle::Thief && loot > 0)
            scores[static_cast<size_t>(ColonyGoal::Raid)] = 155;
        if (style == CommanderStyle::Siege && blocked)
            scores[static_cast<size_t>(ColonyGoal::Breach)] += params.siege_breach_bonus;
    }
    const int32_t compare_score = params.colony_hygiene ? rival_team_score : loot;
    const bool decisive = !brawl && scarce && v.score() != compare_score;
    if (decisive) scores[static_cast<size_t>(ColonyGoal::Endgame)] = params.goal_decisive;
    for (auto& s : scores) if (s) s += rng.below(params.noise + 1);
    if (plan.select(scores, v.tick(), params.minimum_hold, params.challenger_lead_percent)) ++stats.goal_switches;

    lockout = decisive && plan.goal == ColonyGoal::Endgame && v.score() > compare_score;
    pursuit = decisive && plan.goal == ColonyGoal::Endgame && v.score() < compare_score;
    Budget budget;
    switch (plan.goal) {
        case ColonyGoal::Economy:
            if (escort.x >= 0 && earliest_enemy_contact_ticks(v, escort, 60) <= 60) budget.fighters = 2;
            break;
        case ColonyGoal::Defend:
            budget.fighters = danger ? 3u : rush ? params.rush_defenders : 2u;
            if (danger) {
                const auto site = choke(v);
                if (site.x >= 0) {
                    fire = site;
                    if (std::any_of(v.mine().begin(), v.mine().end(), [](const AntView& a) { return a.type == Type::Fire; })) {
                        budget.fire = 1;
                    } else {
                        mine = site;
                        budget.bombers = 1;
                    }
                }
            }
            budget.thieves = raid.x >= 0 ? 1u : 0u;
            break;
        case ColonyGoal::Raid:
            budget.fighters = brawl ? std::min<size_t>(v.mine().size(), profile.max_ants_per_command) :
                (escort.x >= 0 || long_haul ? 3u : 0u);
            budget.thieves = brawl ? 0u : 2u;
            break;
        case ColonyGoal::Breach:
            budget.fire = fire.x >= 0 ? 1u : 0u;
            budget.bombers = mine.x >= 0 ? 1u : 0u;
            break;
        case ColonyGoal::Island: budget.swimmers = bridge.x >= 0 ? 1u : 0u; break;
        case ColonyGoal::Endgame:
            budget.thieves = 2;
            budget.fighters = empty ? 4u : 0u;
            break;
    }
    contested = !brawl && !sealed && any_enemy(v, [&](const AntView& e) {
        if (e.holding || e.carried_points) return true;
        if (escort_opening && std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            return a.type == Type::Combat && a.tile.chebyshev_dist(e.tile) <= 3;
        })) return true;
        return std::any_of(zones.begin(), zones.end(), [&](const auto& entry) {
            return entry.second.frontier && e.tile.chebyshev_dist(entry.second.anchor) <= 6;
        });
    });
    if (contested) contested_until = v.tick() + params.contested_ticks;
    contested = contested || (!sealed && !brawl && v.tick() < contested_until);
    if (contested) budget.fighters = params.contested_fighters;
    // Once construction begins, a quiet look must not release the keeper.
    const auto ring = east_tiles(hill);
    const bool partial = std::any_of(ring.begin(), ring.end(), [&](Tile t) { return v.grid().has_fire_at(t); });
    maintain_wall |= hill.present && !brawl && !sealed && (partial || thefts || danger);
    repairing = false;
    if (!sealed && hill.present && !brawl && (maintain_wall || contested || escort_opening)) {
        for (const auto t : ring) {
            if (v.grid().has_fire_at(t)) continue;
            if (bomb_ground(v.grid(), t)) {
                fire = t;
                repairing = maintain_wall;
                budget.fire = 1;
                break;
            }
        }
    }
    // Phase 18: the playbook may add a burn or cut site after defense and the wall have theirs.
    apply_playbook(v, budget);
    // Phase 21: a Fire Ant may lock an enemy hill that has no Fire Ant to put the walls out.
    plan_lock(v, budget);
    // Phase 25: a dying wall of our hole ring (or the ally's hole ring) may take the Fire Ant, but never an active lock's
    // (`!locking`): that lock keeps it, and our ring waits for repair()'s burn-out re-light.
    plan_ring(v, budget);
    if (long_haul) budget.thieves = 0;
    if (crossing.active() && !sealed) budget.swimmers = 0;
    if (params.cage_breach && (fire_caged || cage_alert)) {
        budget.fire = std::max<size_t>(budget.fire, 1u);
        if (cage_breach_tile.x >= 0) fire = cage_breach_tile;
        if (cage_alert) budget.fighters = std::max<size_t>(budget.fighters, 2u);
    }
    demand = budget;
    allocate(v, sealed ? Budget{} : budget);
}

void CommanderBot::State::allocate(const BotView& v, Budget budget) {
    // Reserve incumbents first. New arrivals fill vacancies, never evict a member.
    std::map<uint32_t, Role> roster;
    const bool brawl = v.game_mode() == sim::GameMode::Kills187;
    auto fill = [&](Role role, Type type, size_t count, bool any) {
        for (int pass = 0; pass < 2; ++pass) {
            for (const auto& a : v.mine()) {
                if (!count || members[a.id].recovering || roster.count(a.id) || (!any && type != a.type)) continue;
                if (role == Role::Assault && a.type == Type::Worker && !v.piles().empty() && a.hp <= 4) continue;
                const bool incumbent = members[a.id].role == role;
                if ((pass == 0) != incumbent || (!incumbent && (a.holding || a.carried_points > 0))) continue;
                roster.emplace(a.id, role);
                --count;
            }
        }
        return count;
    };
    fill(Role::Thief, Type::Thief, budget.thieves, false);
    fill(Role::Bomber, Type::Bomber, budget.bombers, false);
    fill(Role::Fire, Type::Fire, budget.fire, false);
    fill(Role::Swimmer, Type::Swimmer, budget.swimmers, false);
    // A single defender can still intercept a thief.
    const auto vacancies = fill(Role::Assault, Type::Combat, budget.fighters, brawl);
    const bool understaffed = plan.goal == ColonyGoal::Defend && vacancies == budget.fighters && thefts >= 2;
    if (!brawl && budget.fighters && (v.piles().empty() || understaffed))
        fill(Role::Assault, Type::Worker, v.piles().empty() ? vacancies : 1, false);
    // Phase 19: the Combat Ants left over escort a Fire Base-Burn onto the enemy's half.
    fill(Role::Escort, Type::Combat, budget.escorts, false);
    const auto fighters = std::count_if(roster.begin(), roster.end(), [](const auto& p) { return p.second == Role::Assault; });
    if (!brawl && plan.goal != ColonyGoal::Defend && fighters == 1) {
        for (auto& p : roster) if (p.second == Role::Assault) p.second = Role::Economy;
    }
    for (const auto& a : v.mine()) {
        auto& m = members[a.id];
        const Role wanted = roster[a.id];
        if (wanted == m.role || m.recovering || m.action == Action::Heal || m.action == Action::Return || m.action == Action::Plant) continue;
        if ((m.role == Role::Assault || m.role == Role::Fire || m.role == Role::Thief) &&
            v.tick() < m.role_since + params.minimum_hold) continue;
        if (m.role == Role::Assault && phase != SquadPhase::Assemble) {
            phase = SquadPhase::Withdraw;
            continue;
        }
        const auto memory = m.memory;
        m = Member{};
        m.memory = memory;
        m.role = wanted;
        m.role_since = v.tick();
    }
}

}  // namespace ants::ai
