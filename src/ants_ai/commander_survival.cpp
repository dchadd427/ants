// Phase 26 (#724): Hard CommanderBot Tier-1 Survival & Recovery.
//
// Implements the 3-Model Bot Council survival pillars behind opt-in CommanderParams switches:
//   - cage_breach:    separate dynamic fire_caged from static sealed; prevent cages, breach with living Fire Ant,
//                     allow non-Worker Fire hat recovery, and hatch for bank denial/defense while caged.
//   - chase_leash:    persistent per-ant chase memory & smart recall (with guaranteed Stop fallback), <=7-tile
//                     enemy-hill exclusion (including engine 0x0F auto-engages), anchor leash, and 160-tick timeout.
//   - peel_defense:   Score-mode all-hands step_rush_peel (mobilizing Workers, carriers >4 tiles from entrance, and
//                     specialists; rally if outnumbered, focus-fire once ours_power >= enemy_power).
//   - shore_safety:   4-tile directional self-drowning exposure using reverse knock_flight() + water_push_blows().
//   - colony_hygiene: Sole Fire Ant VIP protection, strategic replacement hatching down to 2400 ticks left,
//                     team_hatch_cap enforcement, and 2v2 ally cage rescue.
#include "commander_state.hpp"

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <iterator>
#include <limits>
#include <vector>

#include "ants_ai/bomb_detour.hpp"
#include "ants_ai/hazard_safety.hpp"
#include "ants_ai/knock.hpp"
#include "ants_ai/reach_guard.hpp"
#include "ants_ai/tactics_guards.hpp"
#include "ants_sim/movement_tables.hpp"
#include "commander_util.hpp"

namespace ants::ai {

using commander_util::occupied;
using commander_util::power;

namespace {

constexpr sim::TileCoord kDirs8[]{{0, -1}, {1, 0}, {0, 1}, {-1, 0}, {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
constexpr sim::TileCoord kDirs4[]{{0, -1}, {1, 0}, {0, 1}, {-1, 0}};

int32_t sign_i32(int32_t d) noexcept { return (d > 0) - (d < 0); }

bool is_east_wall(const HillInfo& hill, sim::TileCoord t) noexcept {
    const auto east = east_tiles(hill);
    return t == east[0] || t == east[1] || t == east[2];
}

int32_t min_dist_to_starts(const HillInfo& hill, sim::TileCoord t) noexcept {
    int32_t best = hill.entrance.x >= 0 ? t.chebyshev_dist(hill.entrance) : 1000;
    for (const sim::TileCoord s : hill.starts) best = std::min(best, t.chebyshev_dist(s));
    return best;
}

// Probe the whole group once, using the same attack reachability rules as resolve_click().
void drop_cut_off(const BotView& v, std::vector<std::pair<int32_t, const AntView*>>& defenders, sim::TileCoord t) {
    if (defenders.empty()) return;
    Orders probe;
    std::vector<uint32_t> ids;
    for (const auto& d : defenders) ids.push_back(d.second->id);
    probe.attack(ids, t);
    for (const auto& g : ReachGuard::filter(v, v.seat(), probe)) {
        const auto refused = [&](const auto& d) { return std::find(g.ants.begin(), g.ants.end(), d.second->id) != g.ants.end(); };
        defenders.erase(std::remove_if(defenders.begin(), defenders.end(), refused), defenders.end());
    }
}
}  // namespace

bool CommanderBot::State::has_walkable_neighbor(const BotView& v, Tile t) const {
    if (!v.has_grid()) return false;
    const auto& grid = v.grid();
    const WalkContext ctx = v.walk_context();
    for (const Tile d : kDirs8) {
        const Tile n{t.x + d.x, t.y + d.y};
        if (!grid.in_bounds(n) || grid.has_fire_at(n) || grid.has_bomb_at(n)) continue;
        if (MapInfo::walkable(grid, v.seat(), n, ctx)) return true;
    }
    return false;
}

bool CommanderBot::State::can_reach_home(const BotView& v, const AntView& a) const {
    if (!v.has_grid() || !v.map() || !v.hill_enterable()) return false;
    const auto& home = v.map()->hill(v.seat());
    if (!home.present || home.starts.empty()) return false;
    const auto& grid = v.grid();
    if (a.type == Type::Swimmer) {
        return std::any_of(home.starts.begin(), home.starts.end(), [&](Tile s) {
            return grid.in_bounds(s) && !grid.has_fire_at(s);
        });
    }
    const int32_t hill_comp = v.map()->hill_component(v.seat());
    const int32_t ant_comp = v.map()->ant_component(v.seat(), a.tile);
    if (a.type == Type::Fire) return hill_comp < 0 || ant_comp < 0 || ant_comp == hill_comp;
    if (v.fire_walls().empty() && v.bombs().empty()) return hill_comp < 0 || ant_comp < 0 || ant_comp == hill_comp;

    const int32_t w = static_cast<int32_t>(grid.width());
    const int32_t h = static_cast<int32_t>(grid.height());
    if (w <= 0 || h <= 0) return false;
    const auto& mask = v.walkable_mask(v.seat());
    const size_t cell_count = static_cast<size_t>(w) * static_cast<size_t>(h);
    if (mask.size() != cell_count) return false;
    const auto idx = [w](Tile t) -> size_t { return static_cast<size_t>(t.y) * static_cast<size_t>(w) + static_cast<size_t>(t.x); };

    std::vector<uint8_t> seen(cell_count, 0u);
    std::vector<Tile> q;
    q.reserve(256);
    for (const Tile s : home.starts) {
        if (!grid.in_bounds(s) || !mask[idx(s)]) continue;
        seen[idx(s)] = 1u;
        q.push_back(s);
    }
    for (size_t head = 0; head < q.size(); ++head) {
        const Tile cur = q[head];
        if (cur.chebyshev_dist(a.tile) <= 1) return true;
        for (const Tile d : kDirs8) {
            const Tile n{cur.x + d.x, cur.y + d.y};
            if (!grid.in_bounds(n)) continue;
            const size_t ni = idx(n);
            if (seen[ni] || !mask[ni]) continue;
            seen[ni] = 1u;
            q.push_back(n);
        }
    }
    return false;
}

bool CommanderBot::State::has_tight_home_fire_cage(const BotView& v) const {
    if (!v.has_grid() || !v.map() || minefield) return false;
    const auto& home = v.map()->hill(v.seat());
    if (!home.present || home.starts.empty()) return false;
    size_t close_fires = 0;
    for (const auto& f : v.fire_walls()) {
        if (min_dist_to_starts(home, f.tile) <= 5) ++close_fires;
    }
    return close_fires >= 3;
}

void CommanderBot::State::update_fire_cage(const BotView& v) {
    if (!params.cage_breach || v.game_mode() == sim::GameMode::Kills187 || minefield || !v.has_grid() || !v.map()) {
        fire_caged = false;
        cage_alert = false;
        cage_caster = 0;
        cage_breach_tile = Tile{-1, -1};
        return;
    }
    const auto& grid = v.grid();
    const auto& map = *v.map();
    const auto& home = map.hill(v.seat());
    if (!home.present || home.starts.empty()) {
        fire_caged = false;
        cage_alert = false;
        cage_caster = 0;
        cage_breach_tile = Tile{-1, -1};
        return;
    }

    // Track newly lit non-east fire walls within 6 tiles of home.entrance.
    for (auto it = known_home_fires.begin(); it != known_home_fires.end();) {
        const Tile t{it->first, it->second};
        if (!grid.in_bounds(t) || !grid.has_fire_at(t)) it = known_home_fires.erase(it);
        else ++it;
    }
    recent_home_fires.erase(std::remove_if(recent_home_fires.begin(), recent_home_fires.end(), [&](const auto& entry) {
        return v.tick() > entry.first + 300 || !grid.in_bounds(entry.second) || !grid.has_fire_at(entry.second);
    }), recent_home_fires.end());

    size_t home_fire_count = 0;
    for (const auto& f : v.fire_walls()) {
        if (is_east_wall(home, f.tile) || f.tile == burn) continue;
        const int32_t d_home = std::min(f.tile.chebyshev_dist(home.entrance), min_dist_to_starts(home, f.tile));
        if (d_home > 4) continue;
        bool near_enemy_hill = false;
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            if (t == v.seat() || t == v.ally() || !map.hill(t).present) continue;
            const auto& eh = map.hill(t);
            if (is_east_wall(eh, f.tile) || f.tile.chebyshev_dist(eh.entrance) <= d_home) {
                near_enemy_hill = true;
                break;
            }
        }
        if (near_enemy_hill) continue;
        ++home_fire_count;
        if (known_home_fires.insert({f.tile.x, f.tile.y}).second) {
            recent_home_fires.emplace_back(v.tick(), f.tile);
        }
    }

    // Detect an enemy Fire Ant actively caging our hill (<= 6 tiles from entrance/starts with >= 2 walls).
    cage_caster = 0;
    int32_t best_caster_d = 1000;
    for (const AntView* e : enemies(v)) {
        if (e->type != Type::Fire) continue;
        const int32_t d = std::min(e->tile.chebyshev_dist(home.entrance), min_dist_to_starts(home, e->tile));
        if (d <= 6 && d < best_caster_d) {
            best_caster_d = d;
            cage_caster = e->id;
        }
    }
    cage_alert = cage_caster != 0 && (home_fire_count >= 2 || recent_home_fires.size() >= 2);
    if (cage_alert) defend_until = std::max(defend_until, v.tick() + params.defend_ticks);

    const bool was_caged = fire_caged;
    fire_caged = false;
    cage_breach_tile = Tile{-1, -1};
    if (v.fire_walls().empty()) {
        if (was_caged) next_plan = 0;
        return;
    }

    const int32_t w = static_cast<int32_t>(grid.width());
    const int32_t h = static_cast<int32_t>(grid.height());
    const size_t cell_count = static_cast<size_t>(w) * static_cast<size_t>(h);
    const auto& mask = v.walkable_mask(v.seat());
    if (w <= 0 || h <= 0 || mask.size() != cell_count) return;
    const auto idx = [w](Tile t) -> size_t { return static_cast<size_t>(t.y) * static_cast<size_t>(w) + static_cast<size_t>(t.x); };

    // 1. Live BFS from home.starts respecting live fire walls.
    std::vector<uint8_t> live(cell_count, 0u);
    std::vector<Tile> q;
    q.reserve(512);
    for (const Tile s : home.starts) {
        if (!grid.in_bounds(s) || !mask[idx(s)]) continue;
        live[idx(s)] = 1u;
        q.push_back(s);
    }
    for (size_t head = 0; head < q.size(); ++head) {
        const Tile cur = q[head];
        for (const Tile d : kDirs8) {
            const Tile n{cur.x + d.x, cur.y + d.y};
            if (!grid.in_bounds(n)) continue;
            const size_t ni = idx(n);
            if (live[ni] || !mask[ni]) continue;
            live[ni] = 1u;
            q.push_back(n);
        }
    }

    const auto reached_live = [&](Tile t) {
        for (const Tile d : kDirs8) {
            const Tile n{t.x + d.x, t.y + d.y};
            if (grid.in_bounds(n) && live[idx(n)]) return true;
        }
        return grid.in_bounds(t) && live[idx(t)] != 0u;
    };

    bool any_pile_live = false;
    for (const auto& p : v.piles()) {
        if (reached_live(p.anchor)) {
            any_pile_live = true;
            break;
        }
    }

    const int32_t hill_comp = map.hill_component(v.seat());
    std::vector<const AntView*> stranded;
    for (const auto& a : v.mine()) {
        if (a.type == Type::Fire || a.type == Type::Swimmer) continue;
        const int32_t ac = map.ant_component(v.seat(), a.tile);
        if (hill_comp >= 0 && ac >= 0 && ac != hill_comp) continue;
        if (!reached_live(a.tile)) stranded.push_back(&a);
    }

    const bool maybe_caged = !any_pile_live && !v.piles().empty();
    if (!maybe_caged) {
        if (was_caged) next_plan = 0;
        return;
    }
    // Distinguish a real dynamic fire cage (or tight home fire ring) from a static tick-0 map-wide wall (Commander 18).
    if (!static_map_open && !has_tight_home_fire_cage(v)) {
        if (was_caged) next_plan = 0;
        return;
    }

    // 2. 0-1 BFS from home.starts treating fire walls on walkable terrain as cost 1 to find the minimal breach wall.
    constexpr int32_t kInf = 1 << 20;
    std::vector<int32_t> fdist(cell_count, kInf);
    std::vector<Tile> first_fire(cell_count, Tile{-1, -1});
    std::deque<Tile> dq;
    for (const Tile s : home.starts) {
        if (!grid.in_bounds(s)) continue;
        const size_t si = idx(s);
        if (mask[si]) {
            fdist[si] = 0;
            dq.push_front(s);
        } else if (grid.has_fire_at(s) && sim::movement::terrain_walkable(grid.terrain_class_at(s))) {
            fdist[si] = 1;
            first_fire[si] = s;
            dq.push_back(s);
        }
    }
    while (!dq.empty()) {
        const Tile cur = dq.front();
        dq.pop_front();
        const size_t ci = idx(cur);
        const int32_t cd = fdist[ci];
        for (const Tile d : kDirs8) {
            const Tile n{cur.x + d.x, cur.y + d.y};
            if (!grid.in_bounds(n)) continue;
            const size_t ni = idx(n);
            int32_t step = -1;
            if (mask[ni]) step = 0;
            else if (grid.has_fire_at(n) && sim::movement::terrain_walkable(grid.terrain_class_at(n)) && !is_east_wall(home, n)) step = 1;
            if (step < 0) continue;
            const int32_t nd = cd + step;
            if (nd >= fdist[ni]) continue;
            fdist[ni] = nd;
            first_fire[ni] = first_fire[ci].x >= 0 ? first_fire[ci] : (step > 0 ? n : Tile{-1, -1});
            if (step == 0) dq.push_front(n);
            else dq.push_back(n);
        }
    }

    // Score candidate first_fire tiles by how many blocked piles & stranded ants they unlock with minimum wall count.
    std::map<std::pair<int32_t, int32_t>, std::pair<int32_t, int32_t>> wall_scores;  // tile -> {min_walls, unlock_weight}
    auto record_target = [&](Tile goal, int32_t weight) {
        int32_t best_d = kInf;
        Tile best_w{-1, -1};
        for (const Tile d : kDirs8) {
            const Tile n{goal.x + d.x, goal.y + d.y};
            if (!grid.in_bounds(n)) continue;
            const size_t ni = idx(n);
            if (fdist[ni] > 0 && fdist[ni] < best_d && first_fire[ni].x >= 0) {
                best_d = fdist[ni];
                best_w = first_fire[ni];
            }
        }
        if (grid.in_bounds(goal)) {
            const size_t ti = idx(goal);
            if (fdist[ti] > 0 && fdist[ti] < best_d && first_fire[ti].x >= 0) {
                best_d = fdist[ti];
                best_w = first_fire[ti];
            }
        }
        if (best_w.x < 0) return;
        auto& slot = wall_scores[{best_w.x, best_w.y}];
        if (slot.first == 0 || best_d < slot.first) slot.first = best_d;
        slot.second += weight;
    };

    for (const auto& p : v.piles()) {
        if (!reached_live(p.anchor)) record_target(p.anchor, 2);
    }
    for (const AntView* a : stranded) {
        record_target(a->tile, a->holding ? 5 : 3);
    }

    if (wall_scores.empty()) {
        if (was_caged) next_plan = 0;
        return;
    }
    fire_caged = true;

    Tile fire_ant_pos = home.entrance;
    for (const auto& a : v.mine()) {
        if (a.type == Type::Fire) {
            fire_ant_pos = a.tile;
            break;
        }
    }

    int32_t best_walls = kInf;
    int32_t best_weight = -1;
    int32_t best_dist = kInf;
    for (const auto& [xy, score] : wall_scores) {
        const Tile wt{xy.first, xy.second};
        const int32_t walls = score.first;
        const int32_t weight = score.second;
        const int32_t d = min_dist_to_starts(home, wt) * 4 + wt.chebyshev_dist(fire_ant_pos);
        if (walls < best_walls || (walls == best_walls && (weight > best_weight || (weight == best_weight && d < best_dist)))) {
            best_walls = walls;
            best_weight = weight;
            best_dist = d;
            cage_breach_tile = wt;
        }
    }
    if (!was_caged) next_plan = 0;
}

bool CommanderBot::State::step_cage_breach(const BotView& v, GatedOrders& out) {
    if (!params.cage_breach || v.game_mode() == sim::GameMode::Kills187) return false;
    if (!fire_caged && !cage_alert) return false;
    const auto& home = v.map()->hill(v.seat());
    if (!home.present) return false;

    const size_t living_fire = static_cast<size_t>(std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& a) {
        return a.type == Type::Fire && a.hp > 0;
    }));

    // 1. Active fire cage + living Fire Ant: immediately extinguish the blocking cage wall!
    if (fire_caged && living_fire > 0 && cage_breach_tile.x >= 0 && v.grid().has_fire_at(cage_breach_tile)) {
        const AntView* chosen = nullptr;
        int32_t best_key = 1 << 20;
        for (const auto& a : v.mine()) {
            if (a.type != Type::Fire || !a.takes_orders() || v.has_pending_path(a.id) || pilot(a.id)) continue;
            const auto& m = members[a.id];
            if (m.action == Action::Extinguish && m.site == cage_breach_tile &&
                (a.state == sim::UnitState::Walking || v.tick() < m.retry)) {
                chosen = nullptr;
                break;
            }
            const int32_t key = a.tile.chebyshev_dist(cage_breach_tile) + (a.holding ? 12 : 0);
            if (key < best_key) {
                best_key = key;
                chosen = &a;
            }
        }
        if (chosen) {
            auto& m = members[chosen->id];
            if (chosen->tile == cage_breach_tile || occupied(v, cage_breach_tile)) {
                if (chosen->tile == cage_breach_tile) {
                    for (const Tile d : kDirs4) {
                        const Tile step{cage_breach_tile.x + d.x, cage_breach_tile.y + d.y};
                        if (!v.grid().in_bounds(step) || occupied(v, step) || on_mound(v.grid(), step) ||
                            !sim::movement::terrain_walkable(v.grid().terrain_class_at(step))) continue;
                        Orders move_off;
                        move_off.move({chosen->id}, step, Priority::Urgent);
                        if (issue(v, out, move_off.intents().front())) {
                            ++stats.cage_breaches;
                            return true;
                        }
                    }
                }
            } else {
                Orders ext;
                ext.special(chosen->id, cage_breach_tile, Priority::Urgent);
                if (issue(v, out, ext.intents().front())) {
                    if (!last_issue_detoured) {
                        m.action = Action::Extinguish;
                        m.site = cage_breach_tile;
                        m.retry = v.tick() + profile.reaction_delay + 12;
                    } else {
                        m.retry = v.tick() + 15;
                    }
                    ++stats.cage_breaches;
                    return true;
                }
            }
        }
    }

    // 2. Cage prevention: focus-fire enemy Fire Ant lighting >=2 walls near home.entrance + extinguish fresh walls!
    if (cage_alert && cage_caster != 0) {
        const AntView* caster = nullptr;
        for (const AntView* e : enemies(v)) {
            if (e->id == cage_caster && threat_ok(v, *e, kSkipHats | kSkipMound)) {
                caster = e;
                break;
            }
        }
        if (caster && v.tick() >= cage_attack_after) {
            std::vector<std::pair<int32_t, const AntView*>> cands;
            for (const auto& a : v.mine()) {
                if (!a.takes_orders() || v.has_pending_path(a.id) || pilot(a.id) || a.id == reset_ant || a.hp <= 2) continue;
                const auto& m = members[a.id];
                if (m.recovering && can_reach_home(v, a)) continue;
                if (params.peel_defense && v.tick() < m.memory.retreat_until) continue;
                if ((a.holding || a.carried_points) && !fire_caged && a.tile.chebyshev_dist(home.entrance) <= 4) continue;
                const int32_t d = a.tile.chebyshev_dist(caster->tile);
                if (d > 12) continue;
                if (!approach_safe(v, a, *caster)) continue;
                if (a.state == sim::UnitState::Attacking && d <= 1) continue;
                // Non-Fire ants cannot enter fire tiles to deal melee damage: only Combat Ants at d >= 2 approach to
                // surround an active cager (so they strike the instant it steps off); never bounce Workers or d <= 1 ants.
                if (fire_tile_blocked(v, a, caster->tile) && (a.type != Type::Combat || d <= 1)) continue;
                if (m.memory.chase_target == caster->id && a.state == sim::UnitState::Walking) continue;
                if (d > 2 && chasing_other(v, a, caster->id)) continue;
                const int32_t role_rank = a.type == Type::Combat ? 0 : a.type == Type::Worker ? 1 : a.type == Type::Fire ? 3 : 2;
                cands.emplace_back(role_rank * 100 + d, &a);
            }
            std::stable_sort(cands.begin(), cands.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
            std::vector<uint32_t> pack;
            for (const auto& [rank, ant] : cands) {
                (void)rank;
                if (pack.size() >= profile.max_ants_per_command) break;
                pack.push_back(ant->id);
            }
            if (!pack.empty()) {
                pending_attack_anchor = home.entrance;
                pending_attack_leash = 10;
                Orders strike;
                strike.attack(pack, caster->tile, Priority::Urgent, true);
                allow_cage_fire = v.grid().has_fire_at(caster->tile);
                const bool sent = issue(v, out, strike.intents().front());
                allow_cage_fire = false;
                if (sent) {
                    cage_attack_after = v.tick() + 30;
                    target = caster->id;
                    ++stats.cage_breaches;
                    return true;
                }
            }
        }
        // Extinguish fresh non-east walls near home.entrance with our living Fire Ant.
        if (living_fire > 0 && !recent_home_fires.empty()) {
            const Tile fresh = recent_home_fires.back().second;
            if (v.grid().has_fire_at(fresh) && !occupied(v, fresh)) {
                for (const auto& a : v.mine()) {
                    if (a.type != Type::Fire || !a.takes_orders() || v.has_pending_path(a.id) || pilot(a.id)) continue;
                    auto& m = members[a.id];
                    if (m.action == Action::Extinguish && m.site == fresh &&
                        (a.state == sim::UnitState::Walking || v.tick() < m.retry)) break;
                    if (v.tick() < m.retry) continue;
                    Orders ext;
                    ext.special(a.id, fresh, Priority::Urgent);
                    if (issue(v, out, ext.intents().front())) {
                        if (!last_issue_detoured) {
                            m.action = Action::Extinguish;
                            m.site = fresh;
                            m.retry = v.tick() + profile.reaction_delay + 12;
                        }
                        ++stats.cage_breaches;
                        return true;
                    }
                }
            }
        }
    }

    // 3. Fire-caged with 0 living Fire Ants: break Worker-only lock so nearest spare ant grabs any reachable Fire hat!
    if (fire_caged && living_fire == 0) {
        const AntView* best_ant = nullptr;
        Tile best_hat{-1, -1};
        int32_t best_score = 1 << 20;
        for (const auto& p : v.powerups()) {
            if (p.kind != Type::Fire || p.standing_ant || p.standing_team != 255) continue;
            for (const auto& a : v.mine()) {
                if (!a.takes_orders() || v.has_pending_path(a.id) || pilot(a.id) || a.id == reset_ant) continue;
                const auto& m = members[a.id];
                if ((a.holding || a.carried_points) && can_reach_home(v, a)) continue;
                if (m.site == p.tile && a.state == sim::UnitState::Walking) {
                    best_ant = nullptr;
                    best_score = -1;
                    break;
                }
                const int32_t type_pen = a.type == Type::Worker ? 0 : (a.type == Type::Bomber || a.type == Type::Thief) ? 8 : 16;
                const int32_t sc = type_pen + a.tile.chebyshev_dist(p.tile);
                if (sc < best_score) {
                    best_score = sc;
                    best_ant = &a;
                    best_hat = p.tile;
                }
            }
            if (best_score < 0) break;
        }
        if (best_ant && best_hat.x >= 0) {
            Orders grab;
            grab.pick_up(best_ant->id, best_hat, Priority::Urgent);
            if (issue(v, out, grab.intents().front())) {
                auto& m = members[best_ant->id];
                m.site = best_hat;
                m.retry = v.tick() + 40;
                ++stats.cage_breaches;
                return true;
            }
        }
    }

    // 4. Hatch while fire_caged: delegate to strategic_hatch() so ticks_left, lead_safe, and escape/raid guards apply uniformly.
    if (fire_caged && strategic_hatch(v)) {
        Orders hatch;
        hatch.hatch();
        if (issue(v, out, hatch.intents().front())) {
            ++stats.cage_breaches;
            ++stats.island_hatches;
            return true;
        }
    }

    return false;
}

bool CommanderBot::State::self_drown_exposed(const BotView& v, const AntView& a, Tile pos, int32_t enemy_radius) const {
    if (!params.shore_safety || a.type == Type::Swimmer || !v.has_grid()) return false;
    const auto& grid = v.grid();
    if (!grid.in_bounds(pos)) return false;

    bool water_near = false;
    for (int32_t dy = -4; dy <= 4 && !water_near; ++dy) {
        for (int32_t dx = -4; dx <= 4; ++dx) {
            const Tile t{pos.x + dx, pos.y + dy};
            if (grid.in_bounds(t) && grid.terrain_class_at(t) == sim::movement::kTerrainWater &&
                !grid.get_cell(t).has_completed_bridge()) {
                water_near = true;
                break;
            }
        }
    }
    if (!water_near) return false;

    const auto mit = members.find(a.id);
    const bool dribbled = !connected && !sealed && !island_token_map &&
                          mit != members.end() && mit->second.memory.recent_hits >= 2;

    for (const AntView* e : enemies(v)) {
        const int32_t d = e->tile.chebyshev_dist(pos);
        if (d > enemy_radius) continue;
        if (e->state == sim::UnitState::Drowning || e->state == sim::UnitState::Dead || e->state == sim::UnitState::EnteringBase) continue;
        const bool check_dribble = e->type != Type::Combat && dribbled && d <= 2;
        // Combat Ants have 4-tile knockback; non-Combat enemies knock 1 tile (adjacent) or chain-dribble when already dribbled.
        if (e->type != Type::Combat && d > 1 && !check_dribble) continue;
        const Tile stand = d <= 1 ? e->tile : Tile{pos.x + sign_i32(e->tile.x - pos.x), pos.y + sign_i32(e->tile.y - pos.y)};
        const int range = knock_range(e->type);
        const KnockFlight flight = knock_flight(grid, pos, stand, range);
        if (flight.flies && grid.in_bounds(flight.land) &&
            grid.terrain_class_at(flight.land) == sim::movement::kTerrainWater &&
            !grid.get_cell(flight.land).has_completed_bridge()) {
            return true;
        }
        if (check_dribble) {
            const int32_t push_x = sign_i32(pos.x - e->tile.x);
            const int32_t push_y = sign_i32(pos.y - e->tile.y);
            if (push_x != 0 || push_y != 0) {
                for (int32_t step = 1; step <= 3; ++step) {
                    const Tile w{pos.x + push_x * step, pos.y + push_y * step};
                    if (!grid.in_bounds(w)) break;
                    if (grid.terrain_class_at(w) == sim::movement::kTerrainWater && !grid.get_cell(w).has_completed_bridge()) {
                        return true;
                    }
                    if (!MapInfo::walkable(grid, v.seat(), w, v.walk_context())) break;
                }
            }
        }
    }
    return false;
}

CommanderBot::State::Tile CommanderBot::State::safe_shore_tile(const BotView& v, const AntView& a) const {
    const Tile none{-1, -1};
    if (!v.has_grid()) return none;
    const auto& grid = v.grid();
    const WalkContext ctx = v.walk_context();
    const auto& home = v.map()->hill(v.seat());
    const int32_t ant_comp = v.map() ? v.map()->ant_component(v.seat(), a.tile) : -1;
    EngineWalks walks(v);
    Tile best = none;
    int32_t best_score = -1000000;
    for (int32_t dy = -4; dy <= 4; ++dy) {
        for (int32_t dx = -4; dx <= 4; ++dx) {
            const int32_t step = std::max(std::abs(dx), std::abs(dy));
            if (step < 1 || step > 4) continue;
            const Tile t{a.tile.x + dx, a.tile.y + dy};
            if (!grid.in_bounds(t) || on_mound(grid, t) || v.powerup_at(t) ||
                grid.has_bomb_at(t) || (a.type != Type::Fire && grid.has_fire_at(t)) || occupied(v, t)) continue;
            if (!MapInfo::walkable(grid, v.seat(), t, ctx)) continue;
            if (ant_comp >= 0 && v.map()->ant_component(v.seat(), t) != ant_comp) continue;
            if (self_drown_exposed(v, a, t, 4)) continue;
            int32_t water_d = 5;
            for (int32_t wy = -4; wy <= 4; ++wy) {
                for (int32_t wx = -4; wx <= 4; ++wx) {
                    const int32_t wd = std::max(std::abs(wx), std::abs(wy));
                    if (wd >= water_d) continue;
                    const Tile w{t.x + wx, t.y + wy};
                    if (grid.in_bounds(w) && grid.terrain_class_at(w) == sim::movement::kTerrainWater &&
                        !grid.get_cell(w).has_completed_bridge()) {
                        water_d = wd;
                    }
                }
            }
            int32_t score = water_d * 40 - step * 10;
            if (home.present) score -= t.chebyshev_dist(home.entrance) * 2;
            for (const AntView* e : enemies(v)) {
                const int32_t ed = t.chebyshev_dist(e->tile);
                if (ed <= 5) score += ed * 8;
            }
            if (score > best_score && walks.click(a, t) == EngineWalks::Walk::Clear) {
                best_score = score;
                best = t;
            }
        }
    }
    return best;
}

bool CommanderBot::State::base_backoff_active(const BotView& v, uint8_t enemy_team, Tile target_tile,
                                              size_t attacking_count) const {
    if (!params.peel_defense || v.game_mode() == sim::GameMode::Kills187 || !v.map()) return false;
    if (enemy_team >= sim::MAX_PLAYERS || v.tick() >= enemy_base_backoff_until[enemy_team]) return false;
    const auto& map = *v.map();
    const auto& eh = map.hill(enemy_team);
    if (!eh.present) return false;
    const auto& home = map.hill(v.seat());
    const int32_t d_eh = target_tile.chebyshev_dist(eh.entrance);
    const int32_t d_own = home.present ? target_tile.chebyshev_dist(home.entrance) : 1000;
    if (d_eh > 16 || d_eh >= d_own) return false;
    int64_t total_food = 0;
    for (const auto& p : v.piles()) {
        if (!p.lunchbox) total_food += static_cast<int64_t>(p.remaining) * static_cast<int64_t>(p.value);
    }
    if (total_food < 400) return false;
    size_t grouped = attacking_count;
    if (v.ally() < sim::MAX_PLAYERS) {
        for (const auto& o : v.others()) {
            if (o.team == v.ally() && o.hp > 0 && !o.holding && !o.carried_points &&
                o.type == Type::Combat && o.tile.chebyshev_dist(target_tile) <= 10) {
                ++grouped;
            }
        }
    }
    // Situational pivot: back off small piecemeal (1-2 ant) dives into a defended enemy base after repeated
    // failed losses while open food remains; still attack decisively when >=3 grouped fighters commit together.
    return grouped < 3u;
}

bool CommanderBot::State::near_enemy_hill_danger(const BotView& v, const AntView& a, const AntView* foe) const {
    if (!v.map()) return false;
    if (a.type == Type::Thief || a.type == Type::Fire || a.type == Type::Bomber) return false;
    const auto& map = *v.map();
    const auto& home = map.hill(v.seat());
    const int32_t dist_own = home.present ? a.tile.chebyshev_dist(home.entrance) : 1000;
    const bool is_team = v.ally() < sim::MAX_PLAYERS;
    int32_t ours = power(a) + ally_strength(v, a.tile, 8);
    for (const auto& m : v.mine()) {
        if (m.id != a.id && !m.holding && m.tile.chebyshev_dist(a.tile) <= 8) ours += power(m);
    }
    const bool lone_diver = (ours == power(a));
    const int32_t hill_r = lone_diver ? 10 : (is_team ? 5 : 7);
    const HillInfo* eh_near = nullptr;
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        if (t == v.seat() || t == v.ally() || !v.rows()[t].present || v.rows()[t].dropped) continue;
        const auto& eh = map.hill(t);
        if (!eh.present) continue;
        const Tile center{eh.origin.x + 1, eh.origin.y + 1};
        const int32_t da = std::min(a.tile.chebyshev_dist(eh.entrance), a.tile.chebyshev_dist(center));
        if (da <= hill_r && da < dist_own) {
            eh_near = &eh;
            break;
        }
    }
    if (!eh_near) return false;
    // Count real hostile defenders (Combat Ants within 5 tiles, non-carrying enemies within 3 tiles, plus for a
    // lone diver any non-carrying defender within 7 tiles of the enemy hill entrance — catches 0-Combat human bases).
    int32_t foes = 0;
    for (const AntView* e : enemies(v)) {
        if (e->holding || e->carried_points) continue;
        const int32_t de = e->tile.chebyshev_dist(a.tile);
        const bool base_def = lone_diver && e->tile.chebyshev_dist(eh_near->entrance) <= 7;
        if (base_def || (e->type == Type::Combat ? de <= 5 : de <= 3)) foes += power(*e);
    }
    if (foe && a.tile.chebyshev_dist(foe->tile) <= 1 && foe->hp <= blow_damage(a.type) && ours >= foes) return false;
    // Abort lone dives into a defended enemy base sooner; grouped pushes only abort when clearly outnumbered.
    const int32_t margin = lone_diver ? 10 : (is_team ? 30 : ((a.type == Type::Combat && a.hp >= 6) ? 20 : 15));
    return foes >= ours + margin || (a.hp <= 3 && foes > 0);
}

bool CommanderBot::State::issue_recall_or_stop(const BotView& v, GatedOrders& out, const AntView& a, Tile preferred) {
    const auto& home = v.map()->hill(v.seat());
    auto try_move = [&](Tile dest) {
        if (dest.x < 0 || dest == a.tile) return false;
        Orders order;
        order.move({a.id}, dest, Priority::Urgent);
        return issue(v, out, order.intents().front());
    };
    if (try_move(preferred)) return true;
    if (home.present && v.hill_enterable() && !fire_caged) {
        if (try_move(home.entrance)) return true;
        if (try_move(queue_of(v))) return true;
        if (!home.starts.empty() && try_move(home.starts.front())) return true;
    }
    const Tile safe = safe_shore_tile(v, a);
    if (try_move(safe)) return true;
    Orders halt;
    halt.stop({a.id}, Priority::Urgent);
    return issue(v, out, halt.intents().front());
}

bool CommanderBot::State::trapped_in_fire_cage(const BotView& v, const AntView& a) const {
    return params.cage_breach && fire_caged && a.type != Type::Fire && can_reach_home(v, a);
}

bool CommanderBot::State::sole_fire_vip(const BotView& v, const AntView& a) const {
    if (!params.colony_hygiene || v.game_mode() == sim::GameMode::Kills187 || a.type != Type::Fire) return false;
    size_t fires = 0;
    for (const auto& o : v.mine()) fires += (o.type == Type::Fire && o.hp > 0) ? 1u : 0u;
    return fires == 1;
}

bool CommanderBot::State::hat_camped(const BotView& v, Tile t) const {
    if ((!params.peel_defense && !params.shore_safety) || !v.has_grid()) return false;
    int32_t foes = 0;
    bool any_enemy_close = false;
    for (const AntView* e : enemies(v)) {
        if (e->state == sim::UnitState::Drowning || e->state == sim::UnitState::Dead || e->state == sim::UnitState::EnteringBase) continue;
        if (e->tile.chebyshev_dist(t) > 4) continue;
        if (e->holding && e->type != Type::Combat) continue;
        foes += power(*e);
        any_enemy_close = true;
    }
    if (!any_enemy_close) return false;
    int32_t ours = ally_strength(v, t, 4);
    for (const auto& o : v.mine()) {
        if (o.hp && !o.holding && !o.carried_points && o.tile.chebyshev_dist(t) <= 4) ours += power(o);
    }
    if (foes > ours) return true;
    // Shoreline hat trap: on open maps (never island maps where every hat borders water), skip hats <= 2 tiles of
    // unbridged water when a Combat Ant or >= 2 hostiles lurk within 4 tiles ready to knock a picker in.
    if (params.shore_safety && !connected && !sealed && !island_token_map) {
        size_t threat_near = 0;
        bool combat_near = false;
        for (const AntView* e : enemies(v)) {
            if (e->state == sim::UnitState::Drowning || e->state == sim::UnitState::Dead || e->state == sim::UnitState::EnteringBase) continue;
            if (e->tile.chebyshev_dist(t) > 4 || (e->holding && e->type != Type::Combat)) continue;
            ++threat_near;
            if (e->type == Type::Combat) combat_near = true;
        }
        if (combat_near || threat_near >= 2u) {
            const auto& grid = v.grid();
            for (int32_t dy = -2; dy <= 2; ++dy) {
                for (int32_t dx = -2; dx <= 2; ++dx) {
                    const Tile w{t.x + dx, t.y + dy};
                    if (grid.in_bounds(w) && grid.terrain_class_at(w) == sim::movement::kTerrainWater &&
                        !grid.get_cell(w).has_completed_bridge()) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

bool CommanderBot::State::approach_safe(const BotView& v, const AntView& a, const AntView& foe) const {
    const auto mit = members.find(a.id);
    if (mit != members.end() && (params.peel_defense || params.chase_leash) &&
        v.tick() < mit->second.memory.retreat_until) {
        return false;
    }
    if (params.shore_safety && a.type != Type::Swimmer && foe.hp > blow_damage(a.type)) {
        const int32_t d = a.tile.chebyshev_dist(foe.tile);
        const Tile app = d <= 1 ? a.tile : Tile{foe.tile.x + sign_i32(a.tile.x - foe.tile.x),
                                                foe.tile.y + sign_i32(a.tile.y - foe.tile.y)};
        if (self_drown_exposed(v, a, app, 2)) return false;
    }
    return true;
}

CommanderBot::State::Tile CommanderBot::State::predicted_knock_land(const BotView& v, const AntView& e) const {
    const auto it = enemy_flights.find(e.id);
    if (it != enemy_flights.end() && it->second.land.x >= 0 && v.has_grid() && v.grid().in_bounds(it->second.land)) {
        return it->second.land;
    }
    return e.tile;
}

bool CommanderBot::State::step_leash_chases(const BotView& v, GatedOrders& out) {
    if (v.game_mode() == sim::GameMode::Kills187) return false;
    const auto& home = v.map()->hill(v.seat());

    if (params.chase_leash) {
        for (const auto& a : v.mine()) {
            auto& m = members[a.id];
            // 0. Universal submerged-target abandonment & CantGo refusal shun: never spam CantGo on an underwater or
            // unreachable target; drop chase cleanly when target submerges so we re-acquire once it resurfaces.
            if (m.memory.chase_target != 0 && !pilot(a.id) && a.id != reset_ant) {
                if (a.state == sim::UnitState::CantGo) {
                    m.memory.shun_enemy = m.memory.chase_target;
                    m.memory.shun_until = v.tick() + 60u;
                    m.memory.chase_target = 0;
                    m.memory.combo_target = 0;
                    continue;
                }
                const AntView* chased_foe = nullptr;
                for (const AntView* e : enemies(v)) {
                    if (e->id == m.memory.chase_target) { chased_foe = e; break; }
                }
                if (chased_foe && ant_submerged(v, *chased_foe)) {
                    if (target == chased_foe->id) target = 0;
                    m.memory.chase_target = 0;
                    m.memory.combo_target = 0;
                    if (a.state == sim::UnitState::Walking && a.takes_orders() && !v.has_pending_path(a.id)) {
                        Orders halt;
                        halt.stop({a.id}, Priority::Urgent);
                        if (issue(v, out, halt.intents().front())) return true;
                    }
                    continue;
                }
            }
            if (!a.takes_orders() || v.has_pending_path(a.id) || pilot(a.id) || a.id == reset_ant) continue;
            if (v.tick() < m.memory.leash_until) continue;

            // 1. Tracked GroupAttack chases.
            if (m.memory.chase_target != 0) {
                if (a.idle()) {
                    m.memory.chase_target = 0;
                    continue;
                }
                const AntView* foe = nullptr;
                for (const AntView* e : enemies(v)) {
                    if (e->id == m.memory.chase_target) {
                        foe = e;
                        break;
                    }
                }
                // Target died or vanished: clear memory silently and let the ant immediately resume work/combat!
                if (!foe) {
                    m.memory.chase_target = 0;
                    continue;
                }
                const int32_t dist_foe = a.tile.chebyshev_dist(foe->tile);
                const bool lethal_now = dist_foe <= 1 && foe->hp <= blow_damage(a.type);
                const int32_t leash = m.memory.chase_leash > 0 ? m.memory.chase_leash
                    : (a.type == Type::Combat ? (m.role == Role::Assault ? 18 : 14) : m.action == Action::Guard ? 12 : 8);
                const auto* hat_camp = v.powerup_at(foe->tile);
                const bool on_hat_camp = hat_camp != nullptr && hat_camp->standing_ant == foe->id;
                const bool bad_target = a.state == sim::UnitState::Walking && (dist_foe <= 1 || v.tick() >= m.memory.chase_started + 20) &&
                    dist_foe <= 2 &&
                    (foe->state == sim::UnitState::EnteringBase || on_mound(v.grid(), foe->tile) || on_hat_camp);
                const bool hill_danger = (v.tick() >= m.memory.chase_started + 20 || a.hp <= 3) &&
                    near_enemy_hill_danger(v, a, foe);
                const bool ally_brawl = v.ally() < sim::MAX_PLAYERS && ally_strength(v, foe->tile, 4) > 0;
                const bool kited_far = !ally_brawl && !foe->holding && foe->hp > 4 && dist_foe > 2 && !rushing(v) &&
                    !(home.present && foe->tile.chebyshev_dist(home.entrance) <= 12) &&
                    v.tick() >= m.memory.chase_started + 60 && m.memory.chase_anchor.x >= 0 &&
                    a.tile.chebyshev_dist(m.memory.chase_anchor) > leash &&
                    foe->tile.chebyshev_dist(m.memory.chase_anchor) > leash;
                const bool stale = !ally_brawl && !lethal_now && dist_foe > 2 && dist_foe <= 8 && m.memory.chase_last_hit > 0 &&
                    v.tick() >= m.memory.chase_last_hit + 160;
                if (bad_target || hill_danger || kited_far || stale) {
                    bool issued_ok = false;
                    std::vector<uint32_t> recalled{a.id};
                    if (hill_danger || (a.hp <= 5 && home.present && v.hill_enterable() && !fire_caged)) {
                        Tile dest = (a.hp <= 5 && home.present && v.hill_enterable() && !fire_caged) ? home.entrance
                            : (home.present && !fire_caged ? queue_of(v) : safe_shore_tile(v, a));
                        // Healthy ant stepping out of enemy-hill danger: step 8 tiles toward home to exit the 7-tile zone cleanly.
                        if (hill_danger && a.hp > 5 && home.present) {
                            const int32_t dx = sign_i32(home.entrance.x - a.tile.x);
                            const int32_t dy = sign_i32(home.entrance.y - a.tile.y);
                            const Tile step_back{a.tile.x + dx * 8, a.tile.y + dy * 8};
                            if (v.grid().in_bounds(step_back) &&
                                MapInfo::walkable(v.grid(), v.seat(), step_back, v.walk_context())) {
                                dest = step_back;
                            }
                            // Pull back adjacent squadmate Combat Ants in the same hill-danger zone together in one click
                            // so the pair never splits or ping-pongs one at a time.
                            if (a.type == Type::Combat) {
                                for (const auto& u : v.mine()) {
                                    if (u.id == a.id || u.type != Type::Combat || !u.takes_orders() ||
                                        v.has_pending_path(u.id) || pilot(u.id) || u.id == reset_ant ||
                                        u.tile.chebyshev_dist(a.tile) > 4) continue;
                                    if (v.tick() < members[u.id].memory.retreat_until) continue;
                                    if (recalled.size() < profile.max_ants_per_command &&
                                        near_enemy_hill_danger(v, u, foe)) {
                                        recalled.push_back(u.id);
                                    }
                                }
                            }
                        }
                        if (recalled.size() > 1u && dest.x >= 0) {
                            Orders pull;
                            pull.move(recalled, dest, Priority::Urgent);
                            issued_ok = issue(v, out, pull.intents().front());
                        }
                        if (!issued_ok) {
                            recalled.assign(1, a.id);
                            issued_ok = issue_recall_or_stop(v, out, a, dest);
                        }
                        if (issued_ok) {
                            for (const uint32_t rid : recalled) {
                                const auto rit = std::find_if(v.mine().begin(), v.mine().end(),
                                                              [rid](const AntView& u) { return u.id == rid; });
                                const bool low_hp = rit != v.mine().end() && rit->hp <= 5;
                                const uint64_t lock_ticks = hill_danger ? (low_hp ? 40u : 50u) : (low_hp ? 35u : 18u);
                                members[rid].memory.retreat_until = v.tick() + lock_ticks;
                            }
                        }
                    } else {
                        Orders halt;
                        halt.stop({a.id}, Priority::Urgent);
                        issued_ok = issue(v, out, halt.intents().front());
                    }
                    if (issued_ok) {
                        for (const uint32_t rid : recalled) {
                            auto& rm = members[rid];
                            rm.memory.chase_target = 0;
                            rm.memory.leash_until = v.tick() + 80;
                            rm.memory.shun_enemy = foe->id;
                            rm.memory.shun_until = v.tick() + (hill_danger ? 80u : 60u);
                            if (rm.action == Action::Guard) rm.action = Action::Harvest;
                        }
                        ++stats.chase_leashes;
                        return true;
                    }
                }
                continue;
            }

            // 2. Guard engine 0x0F auto-engages pulling an outnumbered Combat Ant <=7 tiles of an enemy hill.
            uint32_t pile_idx{};
            if (a.type == Type::Combat && a.state == sim::UnitState::Walking && !a.holding && !a.carried_points &&
                !harvest.assigned_pile(a.id, pile_idx) && v.tick() >= m.memory.ordered_move_until &&
                m.role != Role::Escort && m.action != Action::Heal && v.tick() >= m.memory.retreat_until) {
                const AntView* near_foe = nullptr;
                for (const AntView* e : enemies(v)) {
                    if (e->tile.chebyshev_dist(a.tile) <= 2) {
                        near_foe = e;
                        break;
                    }
                }
                if (near_foe && near_enemy_hill_danger(v, a, near_foe)) {
                    Tile dest = home.present && !fire_caged ? queue_of(v) : safe_shore_tile(v, a);
                    if (a.hp > 5 && home.present) {
                        const int32_t dx = sign_i32(home.entrance.x - a.tile.x);
                        const int32_t dy = sign_i32(home.entrance.y - a.tile.y);
                        const Tile step_back{a.tile.x + dx * 8, a.tile.y + dy * 8};
                        if (v.grid().in_bounds(step_back) &&
                            MapInfo::walkable(v.grid(), v.seat(), step_back, v.walk_context())) {
                            dest = step_back;
                        }
                    }
                    if (issue_recall_or_stop(v, out, a, dest)) {
                        m.memory.retreat_until = v.tick() + (a.hp <= 5 ? 40u : 50u);
                        m.memory.leash_until = v.tick() + 100;
                        m.memory.shun_enemy = near_foe->id;
                        m.memory.shun_until = v.tick() + 80;
                        ++stats.chase_leashes;
                        return true;
                    }
                }
            }
        }
    }

    // 3. Sole Fire Ant VIP survival pull-back when deep & unescorted under threat (never abort an active
    // enemy-hill fire lock or playbook burn mission!).
    if (params.colony_hygiene && home.present) {
        for (const auto& a : v.mine()) {
            if (!sole_fire_vip(v, a) || !a.takes_orders() || v.has_pending_path(a.id) || pilot(a.id)) continue;
            auto& m = members[a.id];
            if ((locking && m.role == Role::Fire) || m.playbook || m.recovering || m.action == Action::Heal ||
                v.tick() < m.memory.retreat_until) continue;
            if (a.tile.chebyshev_dist(home.entrance) <= 10 || escorts_near(v, a) > 0) continue;
            if (enemy_fighter_near(v, a.tile, 5) || enemy_strength(v, a.tile, 4) > power(a)) {
                const Tile back = (v.hill_enterable() && !fire_caged && a.hp <= 6) ? home.entrance : fire_fallback(v, a);
                if (issue_recall_or_stop(v, out, a, back)) {
                    m.action = Action::Harvest;
                    m.memory.retreat_until = v.tick() + 40;
                    ++stats.fire_retreats;
                    return true;
                }
            }
        }
    }

    // 4. 4-tile shoreline self-drowning & adjacent fatal-bomb-knockback reflex for non-Swimmers.
    if (params.shore_safety && v.tick() >= shore_dodge_after) {
        const auto enemy_bomb_at = [&](Tile t) {
            if (!v.grid().in_bounds(t) || !v.grid().has_bomb_at(t)) return false;
            for (const auto& b : v.bombs()) {
                if (b.tile == t && b.owner != v.seat() && b.owner != v.ally()) return true;
            }
            return false;
        };
        for (const auto& a : v.mine()) {
            if (a.type == Type::Swimmer || !a.takes_orders() || a.holding || a.carried_points ||
                v.has_pending_path(a.id) || pilot(a.id) || a.id == reset_ant) continue;
            auto& m = members[a.id];
            if (m.recovering || m.action == Action::Heal || v.tick() < m.memory.retreat_until) continue;
            bool exposed = self_drown_exposed(v, a, a.tile, 2);
            // #395: also step off a tile where an adjacent enemy's knockback would throw a vulnerable ant directly onto an enemy bomb.
            if (!exposed && !v.bombs().empty() && a.hp <= 6 && !connected && !sealed) {
                for (const AntView* e : enemies(v)) {
                    if (e->state == sim::UnitState::Drowning || e->state == sim::UnitState::Dead ||
                        e->state == sim::UnitState::EnteringBase) continue;
                    const int32_t d = e->tile.chebyshev_dist(a.tile);
                    if (d > 1) continue;
                    const KnockFlight fl = knock_flight(v.grid(), a.tile, e->tile, knock_range(e->type));
                    if (fl.flies && enemy_bomb_at(fl.land)) {
                        exposed = true;
                        break;
                    }
                }
            }
            if (!exposed) continue;
            int32_t our_str = ally_strength(v, a.tile, 3);
            for (const auto& u : v.mine()) {
                if (u.tile.chebyshev_dist(a.tile) <= 3) our_str += power(u);
            }
            if (a.type == Type::Combat && a.hp >= 7 && our_str >= enemy_strength(v, a.tile, 3)) continue;
            // Don't dodge away if we have an immediate 1-hit kill/drown right beside us.
            const bool finishing = any_enemy(v, [&](const AntView& e) {
                if (a.tile.chebyshev_dist(e.tile) > 1) return false;
                const auto shot = kill_shot(v.grid(), e.tile, e.hp, e.type, a.tile, a.type);
                return shot.kind == KillKind::Blow || shot.kind == KillKind::Water;
            });
            if (finishing) continue;
            const Tile safe = safe_shore_tile(v, a);
            if (safe.x < 0) continue;
            Orders dodge;
            dodge.move({a.id}, safe, Priority::Urgent);
            if (issue(v, out, dodge.intents().front())) {
                m.memory.retreat_until = v.tick() + 25;
                shore_dodge_after = v.tick() + 4;
                ++stats.drown_dodges;
                return true;
            }
        }
    }
    return false;
}

bool CommanderBot::State::step_rush_peel(const BotView& v, GatedOrders& out) {
    if (!params.peel_defense || v.game_mode() == sim::GameMode::Kills187) return false;
    const auto& home = v.map()->hill(v.seat());
    if (!home.present) return false;

    const auto& map = *v.map();
    const auto on_food = [&](Tile t) {
        return std::any_of(v.piles().begin(), v.piles().end(), [&](const PileView& p) {
            return t.chebyshev_dist(p.anchor) <= 3;
        });
    };
    // Count active hostile threats invading home: in 1v1 >=3 within 12 or >=2 within 7; in 2v2 require
    // genuine doorstep presence (<=8 / <=5) so two enemy colonies passing midfield never yank our harvesters.
    const bool is_team = v.ally() < sim::MAX_PLAYERS;
    const int32_t mass_r = is_team ? 7 : 10;
    const int32_t close_r = is_team ? 5 : 6;
    const int32_t hit_r = is_team ? 6 : 8;
    std::vector<const AntView*> close_threats;
    std::vector<const AntView*> mass_threats;
    for (const AntView* e : enemies(v)) {
        if (!threat_ok(v, *e, kTargetable)) continue;
        if (v.grid().terrain_class_at(e->tile) == sim::movement::kTerrainWater) continue;
        const int32_t d_ent = e->tile.chebyshev_dist(home.entrance);
        if (d_ent > mass_r) continue;
        const bool enemy_closer_home = !map.hill(e->team).present ||
            d_ent <= e->tile.chebyshev_dist(map.hill(e->team).entrance);
        if (!enemy_closer_home) continue;
        if (e->type == Type::Worker && (e->holding || (d_ent > close_r && on_food(e->tile)))) continue;
        if (is_team && e->type == Type::Worker && d_ent > close_r &&
            ally_strength(v, e->tile, 4) > 0 &&
            std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
                return a.tile.chebyshev_dist(e->tile) <= 4;
            })) continue;
        mass_threats.push_back(e);
        if (d_ent <= close_r) close_threats.push_back(e);
    }
    const auto& peel_threats = mass_threats.size() >= 3u ? mass_threats : close_threats;

    bool damaged_near_home = false;
    bool any_dribbled = false;
    for (const auto& hit : struck) {
        const uint32_t aid = hit.first;
        const auto it = std::find_if(v.mine().begin(), v.mine().end(), [aid](const AntView& a) { return a.id == aid; });
        if (it == v.mine().end()) continue;
        const int32_t dv = it->tile.chebyshev_dist(home.entrance);
        if (dv > hit_r) continue;
        damaged_near_home = true;
        const auto mit = members.find(aid);
        if (mit != members.end() && mit->second.memory.recent_hits >= 2) any_dribbled = true;
    }

    // Trigger Worker/carrier militia on a genuine rush (in 2v2: >=4 doorstep invaders or >=3 close while hitting us;
    // in 1v1: >=3 mass, active close invasion while hitting us, or dribble).
    const bool active_invasion = is_team
        ? (mass_threats.size() >= 4u || (damaged_near_home && close_threats.size() >= 3u))
        : (mass_threats.size() >= 3u || (damaged_near_home && close_threats.size() >= 2u) || any_dribbled);
    if (!active_invasion) {
        home_invasion_until = 0;
        return false;
    }
    const bool all_in_rush = !is_team && (mass_threats.size() >= 4u || close_threats.size() >= 3u);

    // Pick lowest-HP / highest-priority grounded hostile threat within mass_r tiles of home.entrance.
    const AntView* threat = nullptr;
    int32_t best_cost = 1 << 20;
    for (const AntView* e : enemies(v)) {
        if (!threat_ok(v, *e, kTargetable)) continue;
        if (e->state == sim::UnitState::Knockback) continue;
        if (v.grid().terrain_class_at(e->tile) == sim::movement::kTerrainWater) continue;
        const int32_t dh = e->tile.chebyshev_dist(home.entrance);
        if (dh > mass_r) continue;
        bool hitting_us = false;
        bool hitting_vip = false;
        for (const auto& hit : rescue_crises) {
            const uint32_t aid = hit.first;
            if (hit.second.enemy != e->id) continue;
            hitting_us = true;
            const auto it = std::find_if(v.mine().begin(), v.mine().end(), [aid](const AntView& a) { return a.id == aid; });
            if (it != v.mine().end() && (it->type == Type::Fire || it->type == Type::Combat || it->holding)) hitting_vip = true;
        }
        const bool in_peel = std::find(peel_threats.begin(), peel_threats.end(), e) != peel_threats.end();
        if (!hitting_us && !in_peel) continue;
        const int32_t sticky_pen = (target != 0 && e->id == target) ? -120 : 0;
        const int32_t cost = 6 * dh + 35 * static_cast<int32_t>(e->hp) + sticky_pen - (e->hp < 10 ? 150 : 0) -
                             (hitting_us ? 300 : 0) - (hitting_vip ? 120 : 0) -
                             (e->type == Type::Fire ? 200 : e->type == Type::Thief ? 180 : 0);
        if (cost < best_cost) {
            best_cost = cost;
            threat = e;
        }
    }
    if (!threat) {
        home_invasion_until = 0;
        return false;
    }

    // Stage 1C-R4: exclude blocked and cut-off defenders before deciding whether to call Workers.
    const int32_t foe_power = enemy_strength(v, threat->tile, 4);
    std::vector<std::pair<int32_t, const AntView*>> defenders;
    for (const auto& a : v.mine()) {
        if (!a.takes_orders() || v.has_pending_path(a.id) || pilot(a.id) || a.id == reset_ant ||
            refusals.is_blocked(a.id, sim::CommandType::GroupAttack, threat->tile, v.tick())) continue;
        const int32_t dt = a.tile.chebyshev_dist(threat->tile);
        if (dt > 14 || a.tile.chebyshev_dist(home.entrance) > 18) continue;
        const auto& m = members[a.id];
        if (params.chase_leash && m.memory.shun_enemy == threat->id && v.tick() < m.memory.shun_until &&
            threat->tile.chebyshev_dist(home.entrance) > 8) continue;
        const bool dribble = m.memory.recent_hits >= 2 && dt <= 1;
        if (!dribble && (a.hp <= 2 || (a.type != Type::Worker && a.type != Type::Combat && a.hp < 4) || m.recovering ||
                         m.action == Action::Heal || v.tick() < m.memory.retreat_until)) continue;
        if (fire_tile_blocked(v, a, threat->tile) || bomber_reserved(v, a, *threat)) continue;   // Stage 1C: no Bomber poach
        // Stage 1C-R2: a HillGuard post, or a walk committed at another enemy, neither answers nor counts.
        if (guard_posted(v, a) || (dt > 2 && walk_held(v, a, threat) && m.memory.walk_victim != threat->id)) continue;
        if ((a.holding || a.carried_points) && struck.count(a.id) == 0 &&
            ((!fire_caged && a.tile.chebyshev_dist(home.entrance) <= 4) ||
             (peel_threats.size() < 2u && !fire_caged && !dribble && a.hp > m.retreat_hp))) continue;
        if (sole_fire_vip(v, a) && dt > 1) continue;
        const Tile app = dt <= 1 ? a.tile : Tile{threat->tile.x + sign_i32(a.tile.x - threat->tile.x),
                                                 threat->tile.y + sign_i32(a.tile.y - threat->tile.y)};
        if (params.shore_safety && a.type != Type::Swimmer && threat->hp > blow_damage(a.type) && self_drown_exposed(v, a, app, 4)) continue;
        if (trapped_in_fire_cage(v, a) && dt > 1) {
            EngineWalks walks(v);
            if (std::none_of(std::begin(kDirs8), std::end(kDirs8), [&](sim::TileCoord d) {
                    const Tile adj{threat->tile.x + d.x, threat->tile.y + d.y};
                    return v.grid().in_bounds(adj) && !v.grid().has_fire_at(adj) && walks.click(a, adj) != EngineWalks::Walk::None;
                })) continue;
        }
        defenders.emplace_back((a.type == Type::Combat ? 0 : (a.holding ? 20 : 10)) + dt, &a);
    }
    drop_cut_off(v, defenders, threat->tile);
    int32_t engaged_power = ally_strength(v, threat->tile, 2), ready_combat_power = engaged_power;
    size_t attacking_now = 0, ready_combat_count = 0;
    const auto count_ready = [&](const AntView& a) {
        if (a.type != Type::Combat || a.tile.chebyshev_dist(threat->tile) > 10 || a.hp < 4 || members[a.id].recovering) return;
        ready_combat_power += power(a);
        ++ready_combat_count;
    };
    for (const auto& a : v.mine()) {
        if (a.state != sim::UnitState::Attacking || a.tile.chebyshev_dist(threat->tile) > 2) continue;
        const auto& m = members[a.id].memory;
        const bool chasing = m.chase_target == threat->id || (m.combo_target == threat->id && v.tick() < m.combo_until);
        const auto other_adjacent = [&](const AntView& o) { return o.id != threat->id && a.tile.chebyshev_dist(o.tile) <= 1; };
        if (!chasing && (a.tile.chebyshev_dist(threat->tile) > 1 || any_enemy(v, other_adjacent))) continue;
        engaged_power += power(a);
        ++attacking_now;
        count_ready(a);
    }
    for (const auto& d : defenders) count_ready(*d.second);
    const bool need_workers = ready_combat_power < foe_power + 15 || (all_in_rush && ready_combat_count < 2u);
    if (!need_workers && !any_dribbled) { home_invasion_until = 0; return false; }
    if (!need_workers) {   // (a Combat stand: the other defenders stay on food unless dribbled at the threat)
        const auto stays = [&](const std::pair<int32_t, const AntView*>& d) {
            return d.second->type != Type::Combat && !(members[d.second->id].memory.recent_hits >= 2 &&
                                                         d.second->tile.chebyshev_dist(threat->tile) <= 1);
        };
        defenders.erase(std::remove_if(defenders.begin(), defenders.end(), stays), defenders.end());
    }
    if (defenders.empty()) return false;
    int32_t ours_power = engaged_power;
    for (const auto& d : defenders) ours_power += power(*d.second);
    std::stable_sort(defenders.begin(), defenders.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    // Home-hill stand: on genuine all-in rushes (4v6 / 5v6), never paralyze counter-focus-fire when holding >=55%
    // local power with >=2 defenders; on normal skirmishes require ours_power >= foe_power.
    const size_t total_home_fighters = defenders.size() + attacking_now;
    const bool critically_wiped = total_home_fighters <= 2u && peel_threats.size() >= 5u;
    const bool stand_and_focus = ours_power >= foe_power ||
        (all_in_rush && !critically_wiped && total_home_fighters >= 2u && ours_power * 100 >= foe_power * 55);

    if (stand_and_focus) {
        std::vector<uint32_t> pack;
        int32_t committed = engaged_power;
        bool any_idle_chain = false;
        for (const auto& d : defenders) {
            if (pack.size() >= profile.max_ants_per_command) break;
            const auto& a = *d.second;
            if (a.tile.chebyshev_dist(threat->tile) > 2 && walk_held(v, a, threat)) continue;
            const auto& m = members[a.id].memory;
            if (all_in_rush && a.idle() && m.combo_target == threat->id && v.tick() < m.combo_until) any_idle_chain = true;
            pack.push_back(a.id);
            committed += power(a);
            // Leave extra harvesters on food once we have decisive focus-fire superiority (except during massive 4+ rushes).
            if (peel_threats.size() < 4u && committed >= foe_power + 15) break;
        }
        const bool throttle_ok = any_idle_chain ? (v.tick() >= rush_peel_chain_after) : (v.tick() >= rush_peel_after);
        if (pack.empty() || !throttle_ok) return false;
        pending_attack_anchor = home.entrance;
        pending_attack_leash = 14;
        const int32_t required_power = (!all_in_rush && !any_dribbled) ? std::max(1, foe_power - engaged_power) : 0;
        if (!chase(v, out, pack, *threat, true, required_power)) return false;
        home_invasion_until = all_in_rush ? (v.tick() + 20u) : 0;
        rush_peel_after = v.tick() + (all_in_rush ? 24u : 60u);
        rush_peel_chain_after = v.tick() + 10u;
        for (const uint32_t id : last_issued_ants) {
            if (members[id].memory.recent_hits >= 2) {
                members[id].recovering = false;
                members[id].memory.recent_hits = 0;
            }
        }
        target = threat->id;
        ++stats.rush_peels;
        return true;
    }

    // Critically outnumbered (<=2 vs >=5 or <55% power): pull threatened defenders toward home to heal/kite cleanly.
    if (is_team && mass_threats.size() < 3u) return false;
    if (v.tick() < rush_peel_after) return false;
    const Tile rally_tile = !fire_caged && queue_of(v).x >= 0 ? queue_of(v) : home.entrance;
    std::vector<uint32_t> rally_pack;
    for (const auto& [k, ant] : defenders) {
        (void)k;
        if (ant->tile.chebyshev_dist(threat->tile) <= 4 && ant->tile.chebyshev_dist(rally_tile) > 2 &&
            rally_pack.size() < profile.max_ants_per_command) {
            rally_pack.push_back(ant->id);
        }
    }
    if (rally_pack.empty()) return false;
    Orders regroup_order;
    regroup_order.move(rally_pack, rally_tile, Priority::Urgent);
    if (!issue(v, out, regroup_order.intents().front())) return false;
    rush_peel_after = v.tick() + 60;
    ++stats.rush_peels;
    return true;
}

bool CommanderBot::State::step_rescue_ally(const BotView& v, GatedOrders& out) {
    return rescue_ally(v, out);
}

// Phase 26.4/26.5: Active friendly-ant rescue. Reads rescue_crises (which persists across victim retaliate/retreat)
// and dispatches 1-2 nearby healthy teammates to collapse 2v1 on the attacker whenever local power outmatches it.
bool CommanderBot::State::rescue_ally(const BotView& v, GatedOrders& out) {
    if (!params.peel_defense || v.game_mode() == sim::GameMode::Kills187 || sealed || connected || minefield) return false;
    if (rescue_crises.empty() || v.tick() < rescue_after || !v.map()) return false;
    const auto& home = v.map()->hill(v.seat());
    const bool is_team = v.ally() < sim::MAX_PLAYERS;

    struct Crisis {
        const AntView* victim{};
        const AntView* foe{};
        int32_t priority{};
    };
    std::vector<Crisis> crises;
    for (const auto& [aid, hit] : rescue_crises) {
        const auto vit = std::find_if(v.mine().begin(), v.mine().end(), [aid](const AntView& a) { return a.id == aid; });
        if (vit == v.mine().end() || !vit->hp) continue;
        const AntView* foe = nullptr;
        for (const AntView* e : enemies(v)) {
            if (e->id == hit.enemy) { foe = e; break; }
        }
        if (!foe || !threat_ok(v, *foe, kTargetable)) continue;
        if (foe->state == sim::UnitState::Drowning || foe->state == sim::UnitState::EnteringBase) continue;
        if (v.grid().terrain_class_at(foe->tile) == sim::movement::kTerrainWater &&
            !v.grid().get_cell(foe->tile).has_completed_bridge()) continue;
        const int32_t d_home = home.present ? vit->tile.chebyshev_dist(home.entrance) : 100;
        const bool vip = vit->type == Type::Combat || vit->type == Type::Fire || vit->holding || vit->carried_points > 0;
        int32_t prio = 0;
        if (vip) prio += 100;
        if (d_home <= 12) prio += 60;
        if (vit->hp <= 6) prio += 50;
        prio += (10 - static_cast<int32_t>(vit->hp)) * 5;
        prio -= std::min(d_home, 40);
        crises.push_back(Crisis{&*vit, foe, prio});
    }
    if (crises.empty()) return false;
    std::stable_sort(crises.begin(), crises.end(), [](const Crisis& a, const Crisis& b) {
        return a.priority != b.priority ? a.priority > b.priority : a.victim->id < b.victim->id;
    });

    for (const Crisis& cr : crises) {
        const AntView& victim = *cr.victim;
        const AntView& foe = *cr.foe;
        const auto& vm = members[victim.id];
        const int32_t d_home = home.present ? victim.tile.chebyshev_dist(home.entrance) : 100;
        const bool combat_or_fire_vip = victim.type == Type::Combat || victim.type == Type::Fire;
        const bool vip_victim = combat_or_fire_vip || victim.holding || victim.carried_points > 0;
        const bool near_home = d_home <= 10;
        const bool worker_rescue_ok = combat_or_fire_vip || victim.hp <= 5 || vm.memory.recent_hits >= 2 ||
                                      (foe.type != Type::Worker && (vip_victim || near_home));
        const bool skip_non_combat = !worker_rescue_ok ||
                                     (is_team && !combat_or_fire_vip && victim.hp >= 6 && vm.memory.recent_hits < 2);

        std::vector<std::pair<int32_t, const AntView*>> helpers;
        size_t already_engaging = 0;
        int32_t engaging_power = 0;
        for (const auto& a : v.mine()) {
            if (a.id == victim.id || !a.hp) continue;
            const auto& m = members[a.id];
            const int32_t df = a.tile.chebyshev_dist(foe.tile);
            const bool swinging_on_foe = a.state == sim::UnitState::Attacking && df <= 1 &&
                (m.memory.chase_target == foe.id || m.memory.combo_target == foe.id ||
                 std::none_of(enemies(v).begin(), enemies(v).end(), [&](const AntView* o) {
                     return o->id != foe.id && a.tile.chebyshev_dist(o->tile) <= 1;
                 }));
            if (swinging_on_foe || (a.state == sim::UnitState::Walking && m.memory.chase_target == foe.id && df <= 10)) {
                ++already_engaging;
                engaging_power += power(a);
                continue;
            }
            if (!a.takes_orders() || v.has_pending_path(a.id) || pilot(a.id) || a.id == reset_ant) continue;
            if (m.recovering || m.action == Action::Heal || !approach_safe(v, a, foe)) continue;
            if ((repairing && m.role == Role::Fire) || m.playbook || sole_fire_vip(v, a)) continue;
            const auto owner = assignment(a.id);
            if (owner == Role::Vault || owner == Role::Expedition || owner == Role::Ferry || owner == Role::Link) continue;
            if (foe.state == sim::UnitState::Knockback && df < 3) continue;
            if (fire_tile_blocked(v, a, foe.tile) || bomber_reserved(v, a, foe)) continue;   // Stage 1C: no Bomber poach
            if (params.chase_leash && ((m.memory.shun_enemy == foe.id && v.tick() < m.memory.shun_until) ||
                                       near_enemy_hill_danger(v, a, &foe))) continue;
            const bool carrying = a.holding || a.carried_points > 0;
            const bool close_to_bank = home.present && !fire_caged && a.tile.chebyshev_dist(home.entrance) <= 4;
            if (a.type == Type::Combat) {
                const int32_t max_r = (vip_victim || near_home) ? 14 : 12;
                if (df > max_r || a.hp < 4) continue;
                if (carrying && (close_to_bank || (!vip_victim && !near_home))) continue;
            } else {
                if (skip_non_combat) continue;
                const int32_t max_r = combat_or_fire_vip ? 7 : 5;
                const uint8_t min_hp = is_team ? 5u : 4u;
                if (df > max_r || a.hp < min_hp) continue;
                if (carrying && (close_to_bank || !near_home || !combat_or_fire_vip)) continue;
            }
            const int32_t rank = (a.type == Type::Combat ? 0 : 100) + (carrying ? 40 : 0) + df * 4;
            helpers.emplace_back(rank, &a);
        }
        if (helpers.empty()) continue;

        const int32_t foe_str = enemy_strength(v, foe.tile, 5);
        // Only count the victim's strength if it can actively stand and fight (not fleeing/flinching/knocked back/stunned).
        const bool victim_incapacitated = victim.state == sim::UnitState::Flinch ||
                                          victim.state == sim::UnitState::Knockback ||
                                          victim.state == sim::UnitState::Stunned;
        const bool victim_can_fight = victim.hp >= 4 && !victim_incapacitated && !vm.recovering &&
                                      vm.action != Action::Heal && v.tick() >= vm.memory.retreat_until &&
                                      !(victim.holding && home.present && victim.tile.chebyshev_dist(home.entrance) <= 4);
        int32_t base_ours = (victim_can_fight ? power(victim) : 0) + ally_strength(v, foe.tile, 4) + engaging_power;
        if (already_engaging >= 2u && base_ours >= foe_str + 10) continue;

        std::stable_sort(helpers.begin(), helpers.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        std::vector<uint32_t> pack;
        int32_t total_ours = base_ours;
        const size_t want_helpers = (foe_str > base_ours + 20) ? 3u : 2u;
        for (const auto& [r, h] : helpers) {
            (void)r;
            if (pack.size() >= want_helpers || pack.size() >= profile.max_ants_per_command) break;
            pack.push_back(h->id);
            total_ours += power(*h);
            if (pack.size() >= 1u && total_ours >= foe_str + 12 && already_engaging + pack.size() >= 2u) break;
        }
        if (pack.empty()) continue;
        // Require genuine superiority (+4 power, or >= even on <=4 HP foe) so Workers never suicide into guarded fights.
        if (foe.hp > 4 ? (total_ours < foe_str + 4) : (total_ours < foe_str)) continue;

        if (victim.idle() && victim.takes_orders() && victim_can_fight && !v.has_pending_path(victim.id) &&
            approach_safe(v, victim, foe) && !fire_tile_blocked(v, victim, foe.tile) &&
            (foe.state != sim::UnitState::Knockback || victim.tile.chebyshev_dist(foe.tile) >= 3) &&
            pack.size() < profile.max_ants_per_command) {
            pack.push_back(victim.id);
        }

        pending_attack_anchor = victim.tile;
        pending_attack_leash = 10;
        if (!chase(v, out, pack, foe, false)) continue;
        rescue_after = v.tick() + 8u;
        bool has_combat = false;
        for (const uint32_t id : last_issued_ants) {
            auto& mem = members[id].memory;
            mem.combo_target = foe.id;
            mem.combo_until = v.tick() + 40u;
            const auto it = std::find_if(v.mine().begin(), v.mine().end(), [id](const AntView& u) { return u.id == id; });
            if (it != v.mine().end() && it->type == Type::Combat) has_combat = true;
        }
        if (has_combat) {
            target = foe.id;
            pursue_tile = foe.tile;
            pursue_tick = v.tick();
        }
        ++stats.rush_peels;
        return true;
    }
    return false;
}

bool CommanderBot::State::strategic_hatch(const BotView& v) const {
    if (!v.eggs() || v.hatching()) return false;
    const int32_t my_score = params.colony_hygiene ? v.individual_score() : v.score();
    if (my_score < 200) return false;

    const size_t cap = v.ally() < sim::MAX_PLAYERS ? params.team_hatch_cap : 3u;
    HatchCase hc = hatch_case(v, *v.map(), v.seat());

    const bool lead_safe = hc.own_score <= hc.best_rival || hc.own_score - kHatchCost > hc.best_rival;

    // Fire-cage hatching: respect ticks_left (>=2400u, or >=3600u with 0 living Fire Ants and no reachable Fire hat
    // unless a Thief actively threatens our bank) and never throw away a lead (lead_safe || thief_raiding).
    if (params.cage_breach && fire_caged && v.mine().size() < std::max<size_t>(cap, 4u)) {
        const auto& home = v.map()->hill(v.seat());
        const bool thief_raiding = home.present && any_enemy(v, [&](const AntView& e) {
            return e.type == Type::Thief && e.tile.chebyshev_dist(home.raid) <= 6;
        });
        const bool living_fire = std::any_of(v.mine().begin(), v.mine().end(), [](const AntView& a) {
            return a.type == Type::Fire && a.hp > 0;
        });
        const bool fire_hat_outside = !living_fire && std::any_of(v.powerups().begin(), v.powerups().end(), [](const PowerUpView& p) {
            return p.kind == Type::Fire && !p.standing_ant && p.standing_team == 255;
        });
        const uint32_t min_ticks = (!living_fire && !thief_raiding && !fire_hat_outside) ? 3600u : 2400u;
        if (v.ticks_left() >= min_ticks && (lead_safe || thief_raiding)) {
            return true;
        }
    }

    // Bridged/island maps: only hatch when short-handed (<=2 ants) with plenty of time left (>=3 min) so a new
    // Worker pays back its 200-pt cost; never burn 200 pts mid/late game on a 3rd+ landlocked Worker.
    if (connected) {
        if (!params.island_survival) return false;
        if (v.mine().size() <= 2u && v.ticks_left() >= 3600u) {
            int64_t all_food = 0;
            for (const auto& p : v.piles()) {
                if (!p.lunchbox) all_food += static_cast<int64_t>(p.remaining) * static_cast<int64_t>(p.value);
            }
            return all_food >= 400;
        }
        return false;
    }
    if (params.island_survival && sealed && !minefield) {
        if (v.mine().size() <= 2u && v.ticks_left() >= 3600u) {
            int64_t all_food = 0;
            for (const auto& p : v.piles()) {
                if (!p.lunchbox) all_food += static_cast<int64_t>(p.remaining) * static_cast<int64_t>(p.value);
            }
            return all_food >= 400;
        }
        return false;
    }

    // Situational open-map hatching (NO hard fixed hatch cap — comeback/near-wipe hatching stays alive,
    // while reflexive hatch-and-feed spirals and unpayable late-game/lead-throwing hatches are prevented).
    const int64_t all_eaters = static_cast<int64_t>(v.mine().size() + v.others().size()) + 1;
    const int64_t adj_by_food = std::max<int64_t>(hc.food_left, 0) / std::max<int64_t>(all_eaters, 1);
    const int64_t adj_return = std::min(hatch_return(hc), adj_by_food);
    const bool leading = hc.own_score > hc.best_rival;
    const bool comfortable_lead = !leading || hc.own_score - kHatchCost > hc.best_rival + 100;

    // Anti-hatch-and-feed death spiral guard (ONLY when >=2 ants remain; NEVER blocks 0-1 ant comeback survival!).
    if (params.colony_hygiene && !fire_caged && v.mine().size() >= 2u) {
        const bool chain_feed = last_hatch_tick != 0 && v.tick() < last_hatch_tick + 1200u && recent_losses.size() >= 2u;
        const bool late_bleed = recent_losses.size() >= 3u && v.ticks_left() < 6000u;
        if (chain_feed || late_bleed) return false;
    }

    // Open maps: situational comeback & replacement hatching with realistic payback and lead safety.
    if (params.colony_hygiene && v.ticks_left() >= 3600u && hc.food_left >= 200) {
        // Near-wipe comeback (0-1 ants left): keep colony alive whenever food & time allow payback without throwing lead.
        if (v.mine().size() <= 1u && hc.food_left >= 400 && lead_safe) {
            return true;
        }
        // Short-handed (2 ants left): only hatch when team-adjusted return pays back the 200-pt egg cost.
        if (v.mine().size() == 2u && adj_return > kHatchCost && lead_safe) {
            return true;
        }
        // Fire replacement (only below 3 ants so we never burn 200 pts on a 4th ant for a Fire hat).
        if (v.mine().size() < 3u && (thefts > 0 || maintain_wall) && comfortable_lead && adj_return > kHatchCost) {
            const bool no_fire = std::none_of(v.mine().begin(), v.mine().end(), [](const AntView& a) {
                return a.type == Type::Fire && a.hp > 0;
            });
            const bool fire_hat_reachable = no_fire && std::any_of(v.powerups().begin(), v.powerups().end(), [&](const PowerUpView& p) {
                return p.kind == Type::Fire && !p.standing_ant && v.map()->walking_cost(v.seat(), p.tile) >= 0;
            });
            if (fire_hat_reachable) return true;
        }
    }

    if (v.mine().size() >= cap) return false;
    // 4th-ant team guard: require ample time (>=5 min), solid team-adjusted return, and lead buffer so teams never
    // throw away a mid/late lead on a 4th ant that cannot pay back 200 pts.
    if (params.colony_hygiene && v.mine().size() >= 3u) {
        if (v.ticks_left() < 6000u || adj_return <= kHatchCost + 100 || !comfortable_lead) return false;
    }
    // Always preserve hatch_pays() (including its ants>=3 lead guard).
    return hatch_pays(hc);
}

bool CommanderBot::State::ally_cage_rescue(const BotView& v, GatedOrders& out) {
    if (!params.colony_hygiene || !params.cage_breach || v.ally() >= sim::MAX_PLAYERS ||
        v.game_mode() == sim::GameMode::Kills187 || fire_caged || cage_alert || repairing || locking) return false;
    const auto& theirs = v.map()->hill(v.ally());
    if (!theirs.present || theirs.starts.empty() || v.rows()[v.ally()].dropped) return false;
    // Skip if the ally already has a Fire Ant near its hill.
    if (std::any_of(v.others().begin(), v.others().end(), [&](const AntView& o) {
        return o.team == v.ally() && o.type == Type::Fire && o.hp > 0 && o.tile.chebyshev_dist(theirs.entrance) <= 14;
    })) return false;
    std::vector<Tile> cage_walls;
    for (const auto& f : v.fire_walls()) {
        if (!is_east_wall(theirs, f.tile) && min_dist_to_starts(theirs, f.tile) <= 4 && !occupied(v, f.tile)) {
            cage_walls.push_back(f.tile);
        }
    }
    if (cage_walls.size() < 3) return false;
    for (const auto& a : v.mine()) {
        if (a.type != Type::Fire || a.hp < 5 || !a.takes_orders() || a.holding || a.carried_points ||
            v.has_pending_path(a.id) || pilot(a.id)) continue;
        auto& m = members[a.id];
        if (m.recovering || m.action == Action::Heal || m.action == Action::Extinguish) continue;
        Tile best = cage_walls.front();
        int32_t bd = a.tile.chebyshev_dist(best);
        for (const Tile t : cage_walls) {
            const int32_t d = a.tile.chebyshev_dist(t);
            if (d < bd) {
                bd = d;
                best = t;
            }
        }
        Orders ext;
        ext.special(a.id, best, Priority::Urgent);
        if (issue(v, out, ext.intents().front())) {
            if (!last_issue_detoured) {
                m.action = Action::Extinguish;
                m.site = best;
                m.retry = v.tick() + 1;
            }
            ++stats.cage_breaches;
            return true;
        }
    }
    return false;
}

}  // namespace ants::ai
