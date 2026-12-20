#include "ants_ai/tactics_guards.hpp"

#include <algorithm>
#include <array>

#include "ants_ai/defence.hpp"
#include "ants_sim/movement_tables.hpp"

namespace ants::ai {

namespace {

constexpr int32_t kSide = 2 * kPocketRadius + 1;
constexpr size_t kWindow = static_cast<size_t>(kSide) * static_cast<size_t>(kSide);

const AntView* find_mine(const BotView& v, uint32_t id) noexcept {
    const auto it = std::lower_bound(v.mine().begin(), v.mine().end(), id, [](const AntView& a, uint32_t want) { return a.id < want; });
    return it != v.mine().end() && it->id == id ? &*it : nullptr;
}

bool is_ally(const BotView& v, uint8_t team) noexcept { return v.ally() < sim::MAX_PLAYERS && team == v.ally(); }

// The fighting strength of an ant: its hit points, a Combat Ant's double (its punch takes 2)
int32_t strength(const AntView& a) noexcept { return static_cast<int32_t>(a.hp) * static_cast<int32_t>(blow_damage(a.type)); }

// The ground of the pocket walks: a tile in the map, with no bomb or fire wall on it, that an ant of the seat walks on
bool is_ground(const sim::Grid& grid, uint8_t seat, sim::TileCoord t, const WalkContext& ctx) {
    return grid.in_bounds(t) && !grid.has_bomb_at(t) && !grid.has_fire_at(t) && MapInfo::walkable(grid, seat, t, ctx);
}

size_t window_slot(sim::TileCoord centre, sim::TileCoord t) noexcept {
    return static_cast<size_t>(t.y - centre.y + kPocketRadius) * static_cast<size_t>(kSide) + static_cast<size_t>(t.x - centre.x + kPocketRadius);
}

// What the walks round one planned mine share (the same centre, solid and opened tiles): whether a tile of the window is ground, and the tiles of a region already found
// open (a side of the mine in such a region is open as well: the region is the same, so is its answer). It keeps the eight walks of a candidate from repeating each
// other (#455: the look cost of AI13.1).
struct PocketMemo {
    std::array<uint8_t, kWindow> ground{};                                                       // 0: not looked at yet, 1: ground, 2: not
    std::array<uint8_t, kWindow> out{};                                                          // 1: in a region that was found open
};

PocketRegion walk_pocket(const BotView& v, uint8_t seat, sim::TileCoord home_entrance, sim::TileCoord centre, sim::TileCoord start, sim::TileCoord solid, sim::TileCoord opened,
                         PocketMemo* memo);

bool seals_side(const BotView& v, uint8_t seat, sim::TileCoord home_entrance, sim::TileCoord bomb, sim::TileCoord stand, PocketMemo* memo) {
    const PocketRegion with = walk_pocket(v, seat, home_entrance, bomb, stand, bomb, sim::TileCoord{-1, -1}, memo);
    if (with.size == 0) return false;                                                            // nobody stands there
    if (with.open) return false;
    if (with.size < 4) return true;                                                              // (the rule before #455: a hole of fewer than four tiles)
    // a closed region: the mine shuts it only when it cut it off from more ground (a small island that is closed anyway is not the mine's doing)
    const PocketRegion without = pocket_region(v, seat, home_entrance, bomb, stand, sim::TileCoord{-1, -1});
    return without.open || without.size > with.size + 1u;
}

}  // namespace

// ---- pockets ------------------------------------------------------------------------------------------------------------------------------------------------

PocketRegion pocket_region(const BotView& v, uint8_t seat, sim::TileCoord home_entrance, sim::TileCoord centre, sim::TileCoord start, sim::TileCoord solid, sim::TileCoord opened) {
    return walk_pocket(v, seat, home_entrance, centre, start, solid, opened, nullptr);
}

namespace {

PocketRegion walk_pocket(const BotView& v, uint8_t seat, sim::TileCoord home_entrance, sim::TileCoord centre, sim::TileCoord start, sim::TileCoord solid, sim::TileCoord opened,
                         PocketMemo* memo) {
    PocketRegion r;
    if (!v.has_grid()) {
        r.open = true;
        return r;
    }
    const sim::Grid& grid = v.grid();
    const WalkContext ctx = v.walk_context();
    const auto ground = [&](sim::TileCoord t) {
        if (t == solid || !grid.in_bounds(t)) return false;
        if (t == opened) return true;                                                            // (the bomb that a defuse takes away: its ground is ground a bomb could be laid on)
        return !grid.has_bomb_at(t) && !grid.has_fire_at(t) && MapInfo::walkable(grid, seat, t, ctx);
    };
    const auto slot = [&](sim::TileCoord t) { return window_slot(centre, t); };
    const auto open = [&](sim::TileCoord t) {
        if (memo == nullptr || t.chebyshev_dist(centre) > kPocketRadius) return ground(t);
        uint8_t& known = memo->ground[slot(t)];
        if (known == 0) known = static_cast<uint8_t>(ground(t) ? 1 : 2);
        return known == 1;
    };
    const auto at_home = [&](sim::TileCoord t) { return home_entrance.x >= 0 && t.chebyshev_dist(home_entrance) <= kPocketHomeTiles; };
    if (!open(start) || start.chebyshev_dist(centre) >= kPocketRadius) {
        r.open = open(start);
        r.size = r.open ? 1u : 0u;
        return r;
    }
    std::array<uint8_t, kWindow> seen{};
    std::vector<sim::TileCoord> queue;
    queue.reserve(kPocketCap);
    queue.push_back(start);
    seen[slot(start)] = 1;
    if (at_home(start)) r.open = true;
    for (size_t i = 0; i < queue.size() && !r.open; ++i) {
        for (uint8_t d = 0; d < 8 && !r.open; ++d) {
            const auto delta = sim::movement::dir_delta(d);
            const sim::TileCoord n{queue[i].x + delta.dcol, queue[i].y + delta.drow};
            if (n.chebyshev_dist(centre) >= kPocketRadius) {                                    // the edge of the window: far from the bomb, no pocket
                if (open(n)) r.open = true;
                continue;
            }
            if (seen[slot(n)] != 0 || !open(n)) continue;
            seen[slot(n)] = 1;
            queue.push_back(n);
            if (at_home(n) || queue.size() >= kPocketCap) r.open = true;
        }
    }
    r.size = queue.size();
    if (memo != nullptr && r.open) {
        for (const sim::TileCoord& t : queue) memo->out[slot(t)] = 1;
    }
    return r;
}

}  // namespace

bool seals_pocket(const BotView& v, uint8_t seat, sim::TileCoord home_entrance, sim::TileCoord bomb, sim::TileCoord stand) {
    return seals_side(v, seat, home_entrance, bomb, stand, nullptr);
}

bool PocketGround::safe_region(const BotView& v, uint8_t seat, sim::TileCoord t) {
    if (!v.has_grid()) return false;
    const sim::Grid& grid = v.grid();
    if (!grid.in_bounds(t)) return false;
    const size_t width = static_cast<size_t>(grid.width());
    if (!built_) {
        region_.assign(width * static_cast<size_t>(grid.height()), 0u);
        built_ = true;
    }
    const auto index = [&](sim::TileCoord p) { return static_cast<size_t>(p.y) * width + static_cast<size_t>(p.x); };
    constexpr uint8_t pending = 1, needs_walk = 2, safe = 3;
    if (region_[index(t)] != 0) return region_[index(t)] == safe;
    const WalkContext ctx = v.walk_context();
    if (!is_ground(grid, seat, t, ctx)) return false;
    queue_.clear();
    queue_.push_back(t);
    region_[index(t)] = pending;
    // Stop once the size threshold is proved. A later search that touches any
    // marked tile inherits the proof without traversing the rest of the map.
    bool enough = false;
    for (size_t i = 0; i < queue_.size() && !enough; ++i) {
        for (uint8_t d = 0; d < 8; ++d) {
            const auto delta = sim::movement::dir_delta(d);
            const sim::TileCoord n{queue_[i].x + delta.dcol, queue_[i].y + delta.drow};
            if (!grid.in_bounds(n)) continue;
            uint8_t& state = region_[index(n)];
            if (state == safe) {
                enough = true;
                break;
            }
            if (state != 0 || !is_ground(grid, seat, n, ctx)) continue;
            state = pending;
            queue_.push_back(n);
            if (queue_.size() > kPocketCap + 1u) {
                enough = true;
                break;
            }
        }
    }
    // When all sides touch, removing the centre loses at most one tile.
    // A closed island of 5..cap-1 tiles still has at least four, and adding
    // the centre back cannot reach the cap. The caller checks the home exit.
    enough = enough || (queue_.size() >= 5u && queue_.size() < kPocketCap);
    for (const auto& tile : queue_) region_[index(tile)] = enough ? safe : needs_walk;
    return enough;
}

namespace {

// Whether the ground sides of a mine all touch each other round it (a side next to another side: the mine splits nothing), and the first of them ({-1,-1}: no ground side)
bool sides_touch(const BotView& v, uint8_t seat, sim::TileCoord bomb, sim::TileCoord& first) {
    const sim::Grid& grid = v.grid();
    const WalkContext ctx = v.walk_context();
    std::array<sim::TileCoord, 8> sides{};
    size_t n = 0;
    for (uint8_t d = 0; d < 8; ++d) {
        const auto delta = sim::movement::dir_delta(d);
        const sim::TileCoord s{bomb.x + delta.dcol, bomb.y + delta.drow};
        if (is_ground(grid, seat, s, ctx)) sides[n++] = s;
    }
    first = n == 0 ? sim::TileCoord{-1, -1} : sides[0];
    if (n == 0) return true;
    std::array<uint8_t, 8> reached{};
    std::array<size_t, 8> queue{};
    size_t len = 1;
    reached[0] = 1;
    for (size_t i = 0; i < len; ++i) {
        for (size_t j = 0; j < n; ++j) {
            if (reached[j] != 0 || sides[queue[i]].chebyshev_dist(sides[j]) > 1) continue;
            reached[j] = 1;
            queue[len++] = j;
        }
    }
    return len == n;
}

}  // namespace

bool seals_any_side(const BotView& v, uint8_t seat, sim::TileCoord home_entrance, sim::TileCoord bomb, PocketGround* ground) {
    if (ground != nullptr && v.has_grid()) {
        sim::TileCoord first{-1, -1};
        const bool home_exit = home_entrance.x >= 0 && bomb.chebyshev_dist(home_entrance) <= kPocketHomeTiles;
        if (!home_exit && sides_touch(v, seat, bomb, first) && (first.x < 0 || ground->safe_region(v, seat, first))) return false;
    }
    PocketMemo memo;
    for (uint8_t d = 0; d < 8; ++d) {
        const auto delta = sim::movement::dir_delta(d);
        const sim::TileCoord stand{bomb.x + delta.dcol, bomb.y + delta.drow};
        if (memo.out[window_slot(bomb, stand)] != 0) continue;                                  // (in a region an earlier side found open)
        if (seals_side(v, seat, home_entrance, bomb, stand, &memo)) return true;
    }
    return false;
}

sim::TileCoord untrap_bomb(const BotView& v, uint8_t seat, sim::TileCoord home_entrance, sim::TileCoord at) {
    const sim::TileCoord none{-1, -1};
    if (!v.has_grid()) return none;
    const auto nearby = [&](const BombView& b) { return b.owner == seat && b.tile.chebyshev_dist(at) < kPocketRadius; };
    if (std::none_of(v.bombs().begin(), v.bombs().end(), nearby)) return none;
    const PocketRegion here = pocket_region(v, seat, home_entrance, at, at, none);
    if (here.open || here.size == 0) return none;
    sim::TileCoord best = none;
    int32_t best_d = 0;
    for (const BombView& b : v.bombs()) {
        if (!nearby(b)) continue;
        // a bomb that the region touches: the region of the Bomber with the bomb taken away gets out
        const PocketRegion out = pocket_region(v, seat, home_entrance, at, at, none, b.tile);
        if (!out.open || out.size <= here.size + 1u) continue;
        const int32_t d = b.tile.chebyshev_dist(at);
        if (best.x < 0 || d < best_d) {
            best = b.tile;
            best_d = d;
        }
    }
    return best;
}

// ---- solo charges -------------------------------------------------------------------------------------------------------------------------------------------

bool solo_charge(const BotView& v, const HillInfo& home, const AntView& a, sim::TileCoord target, const std::vector<uint32_t>& group) {
    if (a.tile.chebyshev_dist(target) <= 1) return false;                                       // already in the fight
    if (home.present && target.chebyshev_dist(home.origin) <= kChargeHomeTiles) return false;   // the defence of the hill
    const AntView* victim = nullptr;
    for (const AntView& e : v.others()) {
        if (e.tile == target && e.hp > 0 && !is_ally(v, e.team)) victim = &e;
    }
    const bool lethal = victim != nullptr && victim->hp <= blow_damage(a.type);
    int32_t foes = 0;
    int32_t foe_strength = 0;
    for (const AntView& e : v.others()) {
        if (e.hp == 0 || is_ally(v, e.team) || e.holding || e.tile.chebyshev_dist(target) > kChargeFoeTiles) continue;
        if (lethal && &e == victim) continue;                                                   // (it falls at the first blow)
        ++foes;
        foe_strength += strength(e);
    }
    if (foes < 2) return false;
    const int32_t reach = a.tile.chebyshev_dist(target) + kChargeFriendTiles;
    int32_t friends = 1;
    int32_t friend_strength = strength(a);
    for (const AntView& m : v.mine()) {
        if (m.id == a.id || m.holding) continue;
        const bool sent = std::find(group.begin(), group.end(), m.id) != group.end();
        if (sent ? m.tile.chebyshev_dist(target) > reach : m.tile.chebyshev_dist(target) > kChargeFriendTiles) continue;
        ++friends;
        friend_strength += strength(m);
    }
    for (const AntView& o : v.others()) {                                                       // the ally's ants near the target help as well
        if (o.hp == 0 || !is_ally(v, o.team) || o.holding || o.tile.chebyshev_dist(target) > kChargeFriendTiles) continue;
        ++friends;
        friend_strength += strength(o);
    }
    return foes > friends && foe_strength * 4 >= friend_strength * 5;
}

size_t solo_charge_veto(TaskContext& c, std::initializer_list<TaskId> exempt) {
    const BotView& v = c.view;
    const HillInfo& home = c.map.hill(c.seat);
    std::vector<uint32_t> halt;
    size_t dropped = 0;
    auto& intents = c.orders.edit();
    for (auto it = intents.begin(); it != intents.end();) {
        sim::Command& cmd = it->command;
        if (cmd.type != sim::CommandType::GroupAttack || cmd.ants.empty()) {
            ++it;
            continue;
        }
        const sim::TileCoord target{cmd.tile_x, cmd.tile_y};
        const std::vector<uint32_t> group = cmd.ants;
        cmd.ants.erase(std::remove_if(cmd.ants.begin(), cmd.ants.end(), [&](uint32_t id) {
            const TaskId owner = c.ledger.owner(id);
            if (std::find(exempt.begin(), exempt.end(), owner) != exempt.end()) return false;
            const AntView* a = find_mine(v, id);
            if (a == nullptr || !solo_charge(v, home, *a, target, group)) return false;
            ++dropped;
            if (a->state == sim::UnitState::Walking && a->tile.chebyshev_dist(target) <= 6) halt.push_back(id);
            return true;
        }), cmd.ants.end());
        if (cmd.ants.empty()) it = intents.erase(it);
        else ++it;
    }
    if (!halt.empty()) {
        std::sort(halt.begin(), halt.end());
        halt.erase(std::unique(halt.begin(), halt.end()), halt.end());
        c.orders.stop(halt, Priority::Urgent);
    }
    return dropped;
}

// ---- the door -----------------------------------------------------------------------------------------------------------------------------------------------

bool door_wanted(const BotView& v, const HillInfo& home) {
    if (!home.present || !v.hill_enterable()) return false;
    for (const AntView& a : v.mine()) {
        if (a.hp == 0 || a.hp > kDoorHp || a.holding || a.carried_points > 0) continue;        // (a hurt carrier is the gate guiding's: its click banks and heals it)
        if (a.state == sim::UnitState::EnteringBase || a.tile == home.entrance) continue;
        if (a.tile.chebyshev_dist(home.entrance) <= kDoorTiles) return true;
    }
    return false;
}

// ---- hatches ------------------------------------------------------------------------------------------------------------------------------------------------

int64_t hatch_return(const HatchCase& h) noexcept {
    if (h.ticks_left <= kHatchLeadTicks) return 0;
    const int64_t by_time = static_cast<int64_t>((h.ticks_left - kHatchLeadTicks) / kTicksPerPoint);
    const int64_t eaters = static_cast<int64_t>(h.ants + h.rival_ants) + 1;
    const int64_t by_food = std::max<int64_t>(h.food_left, 0) / eaters;
    return std::min(by_time, by_food);
}

bool hatch_pays(const HatchCase& h) noexcept {
    if (hatch_return(h) <= kHatchCost) return false;                                            // it never earns its 200 points back
    const bool leading = h.own_score > h.best_rival;
    if (!leading) return true;
    if (h.ants >= 3) return false;                                                               // three ants hold a lead: one lost ant is no emergency
    return h.own_score - kHatchCost > h.best_rival;                                              // never hatch out of the lead
}

HatchCase hatch_case(const BotView& v, const MapInfo& map, uint8_t seat) {
    HatchCase h;
    h.own_score = seat < sim::MAX_PLAYERS ? v.rows()[seat].score : v.score();
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        const TeamRow& row = v.rows()[t];
        if (t == seat || !row.present || row.dropped || is_ally(v, t)) continue;
        h.best_rival = std::max(h.best_rival, row.score);
    }
    h.ants = v.mine().size();
    for (const AntView& e : v.others()) h.rival_ants += is_ally(v, e.team) ? 0u : 1u;
    h.ticks_left = v.ticks_left();
    for (const PileView& p : v.piles()) {
        if (p.lunchbox) continue;
        const PileInfo* info = map.pile(p.index);
        if (info == nullptr || !info->approach[seat].reachable()) continue;
        h.food_left += static_cast<int64_t>(p.remaining) * static_cast<int64_t>(p.value);
    }
    return h;
}

}  // namespace ants::ai
