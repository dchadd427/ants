#include "commander_state.hpp"

#include <algorithm>
#include <limits>
#include <queue>

#include "ants_ai/bomb_detour.hpp"
#include "ants_sim/match_stats.hpp"
#include "ants_sim/movement_tables.hpp"

namespace ants::ai {
namespace {
using Tile = sim::TileCoord;
constexpr Tile steps[]{{0, -1}, {1, 0}, {0, 1}, {-1, 0}, {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};

// A defuse is made from a cardinal neighbour. Diagonal walking is fine on
// cleared ground. One mine always costs more than the longest simple walk.
struct Routes {
    static constexpr int64_t infinity = std::numeric_limits<int64_t>::max() / 4;
    const sim::Grid& grid;
    const size_t width;
    std::vector<uint8_t> mask;
    const int64_t penalty;
    struct Field {
        std::vector<int64_t> cost;
        std::vector<Tile> parent;
    };

    explicit Routes(const BotView& v) : grid(v.grid()), width(grid.width()),
        mask(MapInfo::walkable_mask(grid, v.seat(), v.walk_context())),
        penalty(100 + 56 * static_cast<int64_t>(mask.size())) {}

    size_t index(Tile t) const { return static_cast<size_t>(t.y) * width + static_cast<size_t>(t.x); }

    Field search(const std::vector<Tile>& starts, bool reverse, bool swim = false) const {
        Field f;
        f.cost.assign(mask.size(), infinity);
        f.parent.assign(mask.size(), {-1, -1});
        using Node = std::pair<int64_t, size_t>;
        std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
        for (Tile t : starts) {
            if (!grid.in_bounds(t) || !mask[index(t)]) continue;
            const auto cost = reverse && grid.has_bomb_at(t) ? penalty : 0;
            f.cost[index(t)] = cost;
            open.emplace(cost, index(t));
        }
        while (!open.empty()) {
            const auto [cost, i] = open.top();
            open.pop();
            if (cost != f.cost[i]) continue;
            Tile t{static_cast<int32_t>(i % width), static_cast<int32_t>(i / width)};
            for (Tile d : steps) {
                Tile n{t.x + d.x, t.y + d.y};
                if (!grid.in_bounds(n) || !mask[index(n)]) continue;
                const bool diagonal = d.x && d.y;
                if (diagonal && grid.has_bomb_at(reverse ? t : n)) continue;
                const auto next = cost + (diagonal ? 14 : 10) + (grid.has_bomb_at(n) ? penalty : 0) +
                    (swim && bridge_water(grid, n) ? 1000 : 0);
                if (next >= f.cost[index(n)]) continue;
                f.cost[index(n)] = next;
                f.parent[index(n)] = t;
                open.emplace(next, index(n));
            }
        }
        return f;
    }
};

}  // namespace

bool CommanderBot::State::hill_points(const BotView& v, Orders& out) {
    const auto& h = v.map()->hill(v.seat());
    if (!v.rally_rules() || !h.present || v.tick() < next_focus) return false;
    auto send = [&](Tile t, bool queue) {
        Orders click;
        click.rally_point(t, queue);
        return issue(v, out, click.intents().front());
    };
    const auto& grid = v.grid();
    const auto current = queue_of(v);
    if (v.hill_enterable() && v.tick() >= next_queue) {
        next_queue = v.tick() + 20;
        Routes routes(v);
        const auto wall = east_tiles(h);
        auto open = [&](Tile t) {
            return grid.in_bounds(t) && routes.mask[routes.index(t)] && !grid.has_fire_at(t) &&
                !grid.has_bomb_at(t) && !grid.is_solid_object(t) && !on_mound(grid, t);
        };
        auto safe = [&](Tile t) {
            return open(t) && std::find(wall.begin(), wall.end(), t) == wall.end() &&
                std::none_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
                    return e.team != v.ally() && e.hp && e.tile.chebyshev_dist(t) <= 2;
                }) && std::count_if(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
                    return a.idle() && a.tile == t;
                }) < 3;
        };
        // Flood only the hill neighbourhood in the usual case.
        std::vector<Tile> reachable;
        auto visit = [&](Tile t) {
            if (!open(t)) return;
            routes.mask[routes.index(t)] = 0;
            reachable.push_back(t);
        };
        const bool keep = safe(current);
        for (Tile t : h.starts) visit(t);
        Tile best{-1, -1};
        int distance = 1000;
        for (size_t i = 0; i < reachable.size(); ++i) {
            const auto t = reachable[i];
            if (keep && t == current) break;
            for (auto d : steps) visit({t.x + d.x, t.y + d.y});
        }
        for (Tile t : reachable) routes.mask[routes.index(t)] = 1;
        if (!keep || std::find(reachable.begin(), reachable.end(), current) == reachable.end()) {
            for (Tile t : reachable) {
                const int dx = t.x - h.origin.x, dy = t.y - h.origin.y;
                if (dx < -4 || dy < -4 || dx > 7 || dy > 7 || t == v.hill_orders().rally ||
                    grid.get_cell(t).has_completed_bridge() || bridge_water(grid, t) || !safe(t)) continue;
                int exits = 0;
                for (int i = 0; i < 4; ++i) if (open({t.x + steps[i].x, t.y + steps[i].y})) ++exits;
                if (exits < 3 || t.chebyshev_dist(h.entrance) >= distance) continue;
                best = t;
                distance = t.chebyshev_dist(h.entrance);
            }
            if (best.x >= 0 && send(best, true)) return true;
        }
    }
    if (v.tick() < next_rally) return false;
    next_rally = v.tick() + 120;
    Tile point{-1, -1};
    if (defend_until > v.tick() || plan.goal == ColonyGoal::Defend) point = choke(v);
    if (point.x < 0 && contested) point = escort;
    if (point.x < 0 && shore_rally.x >= 0) point = shore_rally;
    if (point.x < 0 && v.game_mode() == sim::GameMode::Kills187) {
        int n = 0, x = 0, y = 0;
        for (const auto& a : v.mine()) if (members[a.id].role == Role::Assault) {
            x += a.tile.x;
            y += a.tile.y;
            ++n;
        }
        if (n) point = {x / n, y / n};
    }
    if (point.x < 0) {
        int busiest = -1;
        for (const auto& p : v.piles()) {
            const auto z = zones.find(p.index);
            if (z == zones.end() || !z->second.open || z->second.ratio > 145) continue;
            int count = 0;
            for (const auto& a : v.mine()) {
                uint32_t pile{};
                if (harvest.assigned_pile(a.id, pile) && pile == p.index) ++count;
            }
            if (count > busiest) {
                busiest = count;
                point = p.anchor;
            }
        }
    }
    const Tile old = v.hill_orders().rally;
    return grid.in_bounds(point) && !on_mound(grid, point) && point != current &&
        (old.x < 0 || old.chebyshev_dist(point) >= 4) && send(point, false);
}

// Find the cheapest accessible approach from a real hostile position.
// Keep the queue clear for our own outgoing workers.
CommanderBot::State::Tile CommanderBot::State::choke(const BotView& v) const {
    const auto& hill = v.map()->hill(v.seat());
    std::vector<Tile> starts;
    for (const auto& e : v.others()) if (e.team != v.ally() && e.hp) starts.push_back(e.tile);
    if (starts.empty()) return {-1, -1};
    const Routes routes(v);
    const auto field = routes.search(starts, false);
    Tile site{-1, -1};
    auto best = Routes::infinity;
    for (Tile d : steps) {
        const Tile t{hill.raid.x + d.x, hill.raid.y + d.y};
        if (!v.grid().in_bounds(t) || !bomb_ground(v.grid(), t) || t.chebyshev_dist(queue_of(v)) <= 1) continue;
        const auto cost = field.cost[routes.index(t)];
        if (cost < best) {
            site = t;
            best = cost;
        }
    }
    return site;
}

bool CommanderBot::State::raid_open(const BotView& v, const AntView& a) const {
    if (leader >= sim::MAX_PLAYERS || raid.x < 0) return false;
    const auto hole = v.map()->hill(leader).raid;
    const Routes routes(v);
    const auto field = routes.search({a.tile}, false);
    for (Tile d : steps) {
        const Tile entry{hole.x + d.x, hole.y + d.y};
        if (v.grid().in_bounds(entry) && !v.grid().has_bomb_at(entry) &&
            field.cost[routes.index(entry)] < routes.penalty) return true;
    }
    return false;
}

// Follow the live approach to an enemy hill. An existing land connection
// beats digging. A defensive cut must lie on a complete, dry route.
bool CommanderBot::State::finish(const BotView& v, Orders& out) {
    const auto& map = *v.map();
    const auto& home = map.hill(v.seat());
    if (!home.present || home.starts.empty()) return false;
    Routes routes(v);
    if (pursuit) {
        for (size_t i = 0; i < routes.mask.size(); ++i) {
            Tile t{static_cast<int32_t>(i % routes.width), static_cast<int32_t>(i / routes.width)};
            if (bridge_water(v.grid(), t) || v.grid().get_cell(t).has_partial_bridge()) routes.mask[i] = 1;
        }
    }
    const auto field = routes.search(home.starts, false, pursuit);
    Tile site{-1, -1}, shore = queue_of(v);
    for (uint8_t i = 0; i < sim::MAX_PLAYERS && site.x < 0; ++i) {
        if (i == v.seat() || i == v.ally() || !map.hill(i).present || v.rows()[i].dropped ||
            (pursuit && i != leader)) continue;
        int64_t best = Routes::infinity;
        Tile end{-1, -1};
        for (Tile d : steps) {
            const auto hole = map.hill(i).raid;
            const Tile t{hole.x + d.x, hole.y + d.y};
            if (!v.grid().in_bounds(t) || field.cost[routes.index(t)] >= best) continue;
            best = field.cost[routes.index(t)];
            end = t;
        }
        for (Tile t = end; t.x >= 0; t = field.parent[routes.index(t)]) {
            if (lockout && v.grid().get_cell(t).has_completed_bridge()) {
                site = t;
                shore = field.parent[routes.index(t)];
            } else if (pursuit && bridge_water(v.grid(), t)) site = t;
        }
    }
    if (pursuit) {
        for (const auto& a : v.mine()) {
            if (a.type == Type::Thief && a.idle() && !a.holding && !v.has_pending_path(a.id) &&
                members[a.id].retry <= v.tick() && thief(v, out, a, members[a.id])) return true;
        }
    }
    bool digger = false, raider = false;
    for (const auto& a : v.mine()) {
        raider |= a.type == Type::Thief;
        if (a.type != Type::Swimmer) continue;
        digger = true;
        if (site.x < 0 || !a.idle() || a.holding || v.has_pending_path(a.id) || members[a.id].retry > v.tick()) continue;
        if (cast(v, out, a, members[a.id], site, Action::Bridge)) return true;
    }
    for (const auto& a : v.mine()) {
        if (a.holding || !a.idle() || v.has_pending_path(a.id)) continue;
        if (lockout && (a.type == Type::Fire || a.type == Type::Combat)) {
            const Tile post = shore.x >= 0 && a.type == Type::Combat ? shore : queue_of(v);
            for (const auto& e : v.others()) {
                if (e.team == v.ally() || e.tile.chebyshev_dist(post) > 6) continue;
                Orders strike;
                strike.attack({a.id}, e.tile);
                if (issue(v, out, strike.intents().front())) return true;
            }
            if (a.tile.chebyshev_dist(post) > 3) {
                Orders guard;
                guard.move({a.id}, post);
                if (issue(v, out, guard.intents().front())) return true;
            }
        }
        if (a.type != Type::Thief && a.type != v.default_ant_type()) continue;
        const auto need = site.x >= 0 && !digger ? Type::Swimmer : Type::Thief;
        if (need == Type::Thief && (!pursuit || raider)) continue;
        if (pursuit && a.type == Type::Thief) continue;
        for (const auto& token : v.powerups()) {
            if (token.kind != need || token.standing_ant || v.tick() < pickup_after[need]) continue;
            Orders recruit;
            recruit.pick_up(a.id, token.tile);
            if (issue(v, out, recruit.intents().front())) {
                pickup_after[need] = v.tick() + 100;
                return true;
            }
        }
    }
    return false;
}

// Only stop for a bite beside the safe return path. The last approach
// must still lead home without a bomb crossing or a second detour.
CommanderBot::State::Tile CommanderBot::State::heal_food(const BotView& v, const AntView& a) const {
    const auto& home = v.map()->hill(v.seat());
    const Tile none{-1, -1};
    if (a.carried_points || v.piles().empty() || !v.grid().in_bounds(a.tile)) return none;
    const Routes routes(v);
    const auto back = routes.search(home.starts, true);
    if (back.cost[routes.index(a.tile)] >= routes.penalty) return none;
    for (Tile t = a.tile; t.x >= 0; t = back.parent[routes.index(t)]) {
        if (std::min(t.chebyshev_dist(home.entrance), t.chebyshev_dist(queue_of(v))) > 5) continue;
        for (const auto d : steps) {
            const Tile bite{t.x + d.x, t.y + d.y};
            if (!v.grid().in_bounds(bite) || v.grid().food_object_at_cell(bite) < 0 || v.powerup_at(bite) ||
                bite.chebyshev_dist(queue_of(v)) >= a.tile.chebyshev_dist(queue_of(v))) continue;
            if (EngineWalks(v).click(a, bite) == EngineWalks::Walk::Clear) return bite;
        }
    }
    return none;
}

bool CommanderBot::State::heal_route(const BotView& v, const AntView& a, Tile& destination) const {
    const auto& home = v.map()->hill(v.seat());
    if (std::find(home.starts.begin(), home.starts.end(), a.tile) != home.starts.end()) return true;
    const Routes routes(v);
    if (!v.grid().in_bounds(a.tile)) return false;
    const auto back = routes.search(home.starts, true);
    if (back.cost[routes.index(a.tile)] >= routes.penalty) return false;
    EngineWalks walks(v);
    for (Tile t = back.parent[routes.index(a.tile)]; t.x >= 0; t = back.parent[routes.index(t)]) {
        if (walks.click(a, t) != EngineWalks::Walk::Clear) break;
        destination = t;
    }
    return destination != home.entrance;
}

bool CommanderBot::State::route_food(const BotView& v, Orders& out) {
    const auto& home = v.map()->hill(v.seat());
    if (!home.present || v.piles().empty() || !v.hill_enterable()) return false;
    if (std::none_of(v.piles().begin(), v.piles().end(), [&](const PileView& p) {
        const auto* info = v.map()->pile(p.index);
        return info && info->approach[v.seat()].reachable();
    })) return false;
    if (std::none_of(v.mine().begin(), v.mine().end(), [](const AntView& a) { return a.type == Type::Bomber; })) return false;
    const Routes routes(v);
    const auto& grid = v.grid();
    const auto back = routes.search(home.starts, true);
    bool assigned = false;
    for (const auto& a : v.mine()) {
        if (a.type != Type::Bomber || !grid.in_bounds(a.tile) || !routes.mask[routes.index(a.tile)]) continue;
        if (!a.idle() || v.has_pending_path(a.id)) {
            assigned = true;
            continue;
        }
        const auto from = routes.search({a.tile}, false);
        if (back.cost[routes.index(a.tile)] == Routes::infinity) continue;
        std::pair<int64_t, int64_t> best{Routes::infinity, 0};
        Tile stand{-1, -1}, click{-1, -1};
        for (const auto& p : v.piles()) {
            const auto* info = v.map()->pile(p.index);
            if (limits.count(p.index) && !limits.at(p.index)) continue;
            const auto consider = [&](Tile cell) {
                for (Tile d : steps) {
                    Tile t{cell.x + d.x, cell.y + d.y};
                    if (!grid.in_bounds(t)) continue;
                    const auto i = routes.index(t);
                    if (from.cost[i] == Routes::infinity || back.cost[i] == Routes::infinity) continue;
                    const auto trip = from.cost[i] + back.cost[i] - (grid.has_bomb_at(t) ? routes.penalty : 0);
                    const auto rank = std::make_pair(trip / routes.penalty,
                        (trip % routes.penalty + 50) * 100 / std::max<int64_t>(1, p.value));
                    if (rank >= best) continue;
                    best = rank;
                    stand = t;
                    click = cell;
                }
            };
            if (info) for (Tile cell : info->cells) consider(cell);
            else consider(p.anchor);
        }
        if (stand.x < 0) continue;
        std::vector<Tile> path;
        // If the bite is already in reach, finish the route home before
        // auto-return can carry the worker into an uncleared mine.
        const auto at = routes.index(stand);
        const bool return_blocked = back.cost[at] >= routes.penalty;
        if (!a.holding && (from.cost[at] >= routes.penalty || !return_blocked)) {
            for (Tile t = stand; t != a.tile; t = from.parent[routes.index(t)]) path.push_back(t);
            std::reverse(path.begin(), path.end());
        }
        if (a.holding || return_blocked) {
            const Tile start = path.empty() ? a.tile : stand;
            for (Tile t = back.parent[routes.index(start)]; t.x >= 0; t = back.parent[routes.index(t)]) path.push_back(t);
        }
        const auto bomb = std::find_if(path.begin(), path.end(), [&](Tile t) { return grid.has_bomb_at(t); });
        if (bomb != path.end() && assigned) continue;
        assigned = true;
        Orders order;
        if (bomb != path.end() && bomb == path.begin()) {
            order.special(a.id, *bomb);
        } else {
            EngineWalks walks(v);
            const Tile destination = a.holding ? home.entrance : click;
            if (bomb == path.end() && (path.empty() || walks.click(a, destination) == EngineWalks::Walk::Clear)) {
                order.move({a.id}, destination);
            } else {
                auto end = bomb;
                while (end != path.begin() && (*std::prev(end) == a.tile || walks.click(a, *std::prev(end)) != EngineWalks::Walk::Clear)) --end;
                if (end == path.begin()) continue;
                order.move({a.id}, *std::prev(end));
            }
        }
        if (issue(v, out, order.intents().front())) return true;
    }
    return false;
}

bool CommanderBot::State::reset_trapped(const BotView& v, Orders& out) {
    const auto& home = v.map()->hill(v.seat());
    if (v.game_mode() != sim::GameMode::HighestScore || !home.present || !v.hill_enterable()) return false;
    if (reset_sent) {
        const auto alive = std::find_if(v.mine().begin(), v.mine().end(), [&](const AntView& a) { return a.id == reset_ant && a.hp; });
        if (alive != v.mine().end() && v.tick() <= reset_until) return true;
        replace = alive == v.mine().end() && !v.hatching();
        reset_sent = false;
        reset_ant = 0;
    }
    // An allied score box can include points we cannot spend.
    if (!v.eggs() || v.hatching() || v.ally() < sim::MAX_PLAYERS || v.score() < static_cast<int32_t>(sim::HATCH_COST_POINTS)) {
        replace = false;
        return false;
    }
    if (replace) {
        Orders hatch;
        hatch.hatch();
        if (issue(v, out, hatch.intents().front())) replace = false;
        return true;
    }
    if (v.bombs().empty() || v.fog_of_war() || home.starts.empty() || v.ticks_left() <= 240) return false;
    for (const auto& a : v.mine()) {
        if (!a.idle() || !a.hp || a.hp > GateInfo::kBombHp || a.holding || a.carried_points ||
            v.has_pending_path(a.id)) continue;
        const Routes routes(v);
        if (!v.grid().in_bounds(a.tile)) continue;
        // Include every escape the class could use, even a route that
        // needs defusing or a Fire ant crossing its own wall.
        auto mask = routes.mask;
        if (a.type == Type::Fire) {
            for (const auto& f : v.fire_walls()) mask[routes.index(f.tile)] = 1;
        } else if (a.type == Type::Swimmer) {
            for (size_t i = 0; i < mask.size(); ++i) {
                Tile t{static_cast<int32_t>(i % routes.width), static_cast<int32_t>(i / routes.width)};
                if (v.grid().terrain_class_at(t) == sim::movement::kTerrainWater && !v.grid().is_solid_object(t))
                    mask[i] = 1;
            }
        }
        for (const auto& b : v.bombs()) mask[routes.index(b.tile)] = a.type == Type::Bomber ? 1 : 0;
        if (!mask[routes.index(a.tile)]) continue;
        std::vector<Tile> queue{a.tile};
        mask[routes.index(a.tile)] = 2;
        for (size_t i = 0; i < queue.size(); ++i) {
            for (Tile d : steps) {
                const Tile n{queue[i].x + d.x, queue[i].y + d.y};
                if (!v.grid().in_bounds(n) || mask[routes.index(n)] != 1) continue;
                mask[routes.index(n)] = 2;
                queue.push_back(n);
            }
        }
        const auto open = [&](Tile t) { return v.grid().in_bounds(t) && mask[routes.index(t)] == 2; };
        if (!open(a.tile) || std::any_of(home.starts.begin(), home.starts.end(), open)) continue;
        const auto beside = [&](Tile t) {
            for (Tile d : steps) if (open({t.x+d.x, t.y+d.y})) return true;
            return false;
        };
        if (std::any_of(v.piles().begin(), v.piles().end(), [&](const PileView& p) {
            const auto* info = v.map()->pile(p.index);
            return beside(p.anchor) || (info && std::any_of(info->cells.begin(), info->cells.end(), beside));
        })) continue;
        if (std::any_of(v.powerups().begin(), v.powerups().end(), [&](const PowerUpView& p) {
            return (p.kind == Type::Bomber || p.kind == Type::Swimmer || p.kind == Type::Fire) && beside(p.tile);
        })) continue;
        for (const auto& b : v.bombs()) {
            if (a.tile.chebyshev_dist(b.tile) != 1 || b.owner == v.seat() || b.owner == v.ally() ||
                !routes.mask[routes.index(b.tile)]) continue;
            Orders reset;
            reset.move({a.id}, b.tile);
            reset_ant = a.id;
            reset_bomb = b.tile;
            reset_until = v.tick() + 80;
            if (issue(v, out, reset.intents().front())) return true;
            reset_ant = 0;
        }
    }
    return false;
}

}  // namespace ants::ai
