#include "ants_ai/contact_eta.hpp"
#include "ants_ai/opportunity_task.hpp"
#include "ants_ai/standard_tasks.hpp"
#include "ants_ai/thief_guard.hpp"
#include "standard_tasks_shared.hpp"

#include <algorithm>
#include <array>
#include <iterator>

#include "ants_ai/bomb_detour.hpp"
#include "ants_ai/island_info.hpp"
#include "ants_sim/movement_tables.hpp"

namespace ants::ai {

using standard_detail::find_ant;
using standard_detail::occupied;
using standard_detail::tile_index;

namespace {

// Whether an ant that stands on `from` can walk to `to` on the map as it is now (bridges and all): a Fire Ant that was left on another island (a corner row of ISLANDS) cannot, and an order that names
// a tile it cannot walk to ends in "Can't go there." again and again (plan.fire_home_only). The tile the ant stands on counts as walkable whatever it holds (a Fire Ant stands in the fire of its own
// wall), and so does the whole mound if it stands on one: no walk may enter a mound, but an ant inside walks out of it
bool walks_to(const BotView& v, uint8_t seat, sim::TileCoord from, sim::TileCoord to) {
    const sim::Grid& grid = v.grid();
    if (!grid.in_bounds(from) || !grid.in_bounds(to)) return false;
    std::vector<uint8_t> mask = v.walkable_mask(seat);
    mask[tile_index(grid, from)] = 1;
    for (const assets::AnthillSpawn& ah : grid.anthills()) {
        const int32_t bx = static_cast<int32_t>(ah.x);
        const int32_t by = static_cast<int32_t>(ah.y);
        if (from.x < bx || from.x > bx + 3 || from.y < by || from.y > by + 3) continue;
        for (int32_t y = by; y <= by + 3; ++y) {
            for (int32_t x = bx; x <= bx + 3; ++x) {
                const sim::TileCoord t{x, y};
                if (grid.in_bounds(t) && sim::movement::terrain_walkable(grid.terrain_class_at(t))) mask[tile_index(grid, t)] = 1;
            }
        }
    }
    std::vector<sim::TileCoord> sources;                                                  // the ant walks to a tile next to the target (the target itself may be a wall of fire)
    for (int32_t dy = -1; dy <= 1; ++dy) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            const sim::TileCoord n{to.x + dx, to.y + dy};
            if ((dx != 0 || dy != 0) && grid.in_bounds(n) && mask[tile_index(grid, n)] != 0) sources.push_back(n);
        }
    }
    if (sources.empty()) return false;
    const std::vector<int32_t> field = MapInfo::cost_field(grid, mask, sources);
    return !field.empty() && field[tile_index(grid, from)] >= 0;
}

// A free tile next to `tile` for the ant that stands on it to step to (the ant is the one that is to order a special order onto the tile: a click on a tile with an ant on it, the ordering
// ant included, is no special order; a person moves the ant aside first): walkable, no ant, no power-up, no fire wall; {-1, -1} when there is none
sim::TileCoord step_aside(const BotView& v, uint8_t seat, sim::TileCoord tile) {
    static const int32_t kOffsets[8][2] = {{2, 0}, {-2, 0}, {0, 2}, {0, -2}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    for (const auto& o : kOffsets) {
        const sim::TileCoord t{tile.x + o[0], tile.y + o[1]};
        if (!v.grid().in_bounds(t) || v.grid().has_fire_at(t) || v.powerup_at(t) != nullptr || occupied(v, t)) continue;
        if (MapInfo::walkable(v.grid(), seat, t, v.walk_context())) return t;
    }
    return sim::TileCoord{-1, -1};
}

}  // namespace

// ---- WallTask -------------------------------------------------------------------------------------------------------------------------------------------

// Whether a fire wall of the ring round the own gate is not to be put out now (a report after play: the bots just extinguish all of the fire and leave the Fire Ant that lights it free to light it
// again): an enemy Fire Ant is near the tile (the fighters go after it, FightTask::start_fire_defence) for plan.fire_defence_hold ticks at the most (`hold_over`: one that no blow reaches, on a wall
// or a power-up, would hold the walls for the 3,600 ticks that they burn), or the enemy's force near it is stronger than the own (the Fire Ant would walk into it)
bool fired_in_wall(const BotView& v, const HillInfo& hill, const LevelPlan& plan, sim::TileCoord tile, bool hold_over) {
    bool on_ring = false;
    for (const sim::TileCoord& r : SabotageTask::ring_of(hill)) on_ring = on_ring || r == tile;
    if (!on_ring) return false;
    for (const AntView& e : v.others()) {
        if (!hold_over && e.type == sim::AntType::Fire && e.tile.chebyshev_dist(tile) <= plan.fire_defence_wait && !(v.ally() < sim::MAX_PLAYERS && e.team == v.ally())) return true;
    }
    const Strength theirs = enemy_strength(v, tile, 6, 0, 4);
    if (theirs.n == 0) return false;
    Strength own;
    for (const AntView& a : v.mine()) {
        if (a.tile.chebyshev_dist(tile) <= 8 && !a.holding) own.add(a.hp, blow_damage(a.type));
    }
    return own.value() < theirs.value();
}

void WallTask::on_command(const sim::Command& command, Bot::Fate fate, uint64_t tick) {
    if (command.type != sim::CommandType::GroupSpecial || command.ants.size() != 1 || command.ants[0] != keeper_) return;
    if (counter_job_.decided != 0 && counter_job_.sent == kPending && counter_job_.tile.x == command.tile_x && counter_job_.tile.y == command.tile_y) {
        if (fate == Bot::Fate::Sent) counter_job_.sent = tick;
        else counter_job_ = Job{};
        return;
    }
    for (auto it = jobs_.begin(); it != jobs_.end(); ++it) {
        Job& j = it->second;
        if (j.sent != kPending || j.tile.x != command.tile_x || j.tile.y != command.tile_y) continue;
        if (fate == Bot::Fate::Sent) j.sent = tick;
        else jobs_.erase(it);                                              // it never left: order it again
        return;
    }
}

void WallTask::step(TaskContext& c) {
    const BotView& v = c.view;
    const uint64_t now = v.tick();
    const LevelPlan& plan = tactics_.plan;
    const HillInfo& hill = c.map.hill(c.seat);
    if (!hill.present || !v.has_grid()) return;
    const sim::Grid& grid = v.grid();
    const bool check_walk = plan.fire_home_only && !tactics_.gate_map && !tactics_.field_map;     // (a keeper that was left on another island cannot walk to its walls; a walled map's keeper is judged by its goals)
    // the walls of the ring round the own gate wait for the fighters to deal with the Fire Ant that lit them (fired_in_wall), but not for ever
    bool ring_lit = false;
    for (const sim::TileCoord& r : SabotageTask::ring_of(hill)) ring_lit = ring_lit || (grid.in_bounds(r) && grid.has_fire_at(r));
    if (!ring_lit) ring_lit_since_ = 0;
    else if (ring_lit_since_ == 0) ring_lit_since_ = now;
    const bool hold_over = ring_lit_since_ != 0 && now >= ring_lit_since_ + plan.fire_defence_hold;
    // 1. the keeper: an own Fire Ant. It is claimed (taken from the economy, in which a Fire Ant harvests) only while it has work, and given back when it has none
    const auto wounded = [&](const AntView& ant) {
        return plan.r5_tactics && (ant.hp <= 3 || (ant.hp <= 5 && v.hill_enterable() && home_distance(v, ant, hill) <= 7));
    };
    if (keeper_ != 0) {
        const AntView* k = find_ant(v.mine(), keeper_);
        if (k == nullptr || k->type != sim::AntType::Fire || wounded(*k)) {
            if (plan.r5_tactics) {
                c.ledger.release(keeper_, id());
                counter_job_ = Job{};
            }
            keeper_ = 0;
            jobs_.clear();
            retry_until_.clear();
            retries_.clear();
        } else if (c.ledger.owner(keeper_) != id() && c.ledger.owner(keeper_) != kNoTask && c.ledger.rank(c.ledger.owner(keeper_)) >= c.ledger.rank(id())) {
            jobs_.clear();                                                                // a task of a higher rank has it
        }
    }
    if (keeper_ == 0) {
        for (const AntView& a : v.mine()) {
            if (wounded(a)) continue;
            if (a.type == sim::AntType::Fire && a.hp >= 3) {
                keeper_ = a.id;
                break;
            }
        }
    }
    tactics_.wall_keeper = keeper_;
    if (keeper_ == 0) return;
    const AntView* keeper = find_ant(v.mine(), keeper_);
    if (keeper == nullptr) return;
    if (plan.r5_tactics && c.ledger.rank(c.ledger.owner(keeper_)) > c.ledger.rank(id())) return;
    if (plan.r5_tactics && c.ledger.owner(keeper_) == id()) {
        const auto unsafe = [&](const Job& j) {
            return grid.has_fire_at(j.tile) == j.extinguish && abort_walk_in(c, *keeper, j.tile);
        };
        if ((counter_job_.decided && unsafe(counter_job_)) ||
            std::any_of(jobs_.begin(), jobs_.end(), [&](const auto& item) { return unsafe(item.second); })) {
            jobs_.clear();
            counter_job_ = Job{};
            cast_after_ = now + 24u;
            c.ledger.release(keeper_, id());
        }
    }
    if (now < cast_after_) return;
    const EastState st = east_state(grid, hill);
    const std::array<sim::TileCoord, 3> tiles = east_tiles(hill);

    const bool ring_finish = plan.wall_ring_finish;

    // 2. what became of the orders
    for (auto it = jobs_.begin(); it != jobs_.end();) {
        const int i = it->first;
        Job& j = it->second;
        const bool done = j.extinguish ? st.tile[static_cast<size_t>(i)] != EastTile::Wall : st.tile[static_cast<size_t>(i)] != EastTile::Open;
        if (done) {
            retries_.erase(i);
            retry_until_.erase(i);
            it = jobs_.erase(it);
        } else if (ring_finish && (keeper->holding || keeper->carried_points > 0)) {
            // picked up food during reaction delay before the special order could apply: drop the stale job without blacklisting the tile so it can deposit and finish the ring
            it = jobs_.erase(it);
        } else if (!ring_finish) {
            if (j.sent != kPending && now >= j.sent + 140u && keeper->idle()) {
                failed_until_[i] = now + 300u;                                            // the ant is idle again and the tile is as it was: something stands there, or the order failed
                ++failures_;
                it = jobs_.erase(it);
            } else if (j.sent == kPending && now > j.decided + 200u) {
                it = jobs_.erase(it);
            } else {
                ++it;
            }
        } else {
            const bool stalled = j.sent != kPending && now >= j.sent + 16u && keeper->idle() && !v.has_pending_path(keeper_);
            if (stalled) {
                if (j.idle_since == 0) j.idle_since = now;
            } else {
                j.idle_since = 0;
            }
            const bool timed_out = j.sent != kPending && now >= j.sent + 140u && keeper->idle();
            const bool aborted = (j.idle_since != 0 && now >= j.idle_since + 12u) || (j.sent != kPending && now >= j.sent + 8u && keeper->state == sim::UnitState::CantGo);
            if (timed_out || aborted) {
                if (!j.extinguish && ++retries_[i] <= 4u) {
                    retry_until_[i] = now + 12u;
                } else {
                    failed_until_[i] = now + 300u;                                        // the ant is idle again and the tile is as it was: something stands there, or the order failed
                    retries_.erase(i);
                    ++failures_;
                }
                it = jobs_.erase(it);
            } else if (j.sent == kPending && now > j.decided + 200u) {
                it = jobs_.erase(it);
            } else {
                ++it;
            }
        }
    }

    // 2b. the enemy wall that is being put out
    if (counter_job_.decided != 0) {
        bool still = false;
        for (const FireWallView& w : v.fire_walls()) still = still || w.tile == counter_job_.tile;
        if (!still) {
            ++extinguished_;
            counter_job_ = Job{};
        } else if (counter_job_.sent != kPending && now >= counter_job_.sent + 140u && keeper->idle()) {
            counter_black_[static_cast<int64_t>(counter_job_.tile.y) * 4096 + counter_job_.tile.x] = now + 300u;
            ++failures_;
            counter_job_ = Job{};
        } else if (counter_job_.sent == kPending && now > counter_job_.decided + 200u) {
            counter_job_ = Job{};
        }
    }
    for (auto it = counter_black_.begin(); it != counter_black_.end();) it = it->second <= now ? counter_black_.erase(it) : std::next(it);

    // (requested: an enemy Fire Ant that puts out the walls of the hole is killed or driven out of the base before they are lit again; the keeper cannot break off its clip, so an enemy next
    // to it gets a free hit) no wall is lit, renewed, or extinguished while an enemy works at the hole (intruder_post), or while an enemy Fire Ant that was seen putting out a wall of the hole is still in the
    // base (in_base), unless a Thief is about to raid (kRaidNearTiles of the raid tile); and never on a tile with an enemy ant within kFreeHitTiles that stands there and could strike (it carries nothing; one that walks past is no threat).
    // The fight takes the intruder on, the keeper with it (FightTask::start_intruder_fights). Any enemy Fire Ant in the base held the walls in a first cut: in matches of four bots Fire Ants
    // pass by all the time, the hole stood open and the Thieves raided more
    constexpr int32_t kRaidNearTiles = 6;
    constexpr int32_t kFreeHitTiles = 2;
    bool intruded = false;
    bool doser_in_base = false;
    if (plan.intruder_defence) {
        for (const AntView& e : v.others()) {
            if (v.ally() < sim::MAX_PLAYERS && e.team == v.ally()) continue;
            const bool at_hole = intruder_post(v, hill, e, true).x >= 0;
            intruded = intruded || at_hole;
            if (at_hole && e.type == sim::AntType::Fire && e.state == sim::UnitState::ExtinguishingFire) dosers_.insert(e.id);
        }
        for (auto it = dosers_.begin(); it != dosers_.end();) {
            const AntView* e = find_ant(v.others(), *it);
            if (e == nullptr || !in_base(hill, e->tile)) {
                it = dosers_.erase(it);                                                   // dead, out of sight, or out of the base
            } else {
                doser_in_base = true;
                ++it;
            }
        }
    }
    bool raid_near = false;
    for (const ThiefSighting& t : tactics_.memory.thieves()) raid_near = raid_near || (!t.carrying && t.tile.chebyshev_dist(hill.raid) <= kRaidNearTiles);
    intruded = intruded || (doser_in_base && !raid_near);
    if (plan.r5_tactics && (!jobs_.empty() || counter_job_.decided != 0 ||
        !standard_detail::orderable_now(*keeper, true) || c.ledger.rank(c.ledger.owner(keeper_)) > c.ledger.rank(id()))) return;
    const auto free_hit = [&](sim::TileCoord tile) {
        if (plan.r5_tactics) return cast_threatened(v, *keeper, tile);
        if (!plan.intruder_defence) return false;
        if (plan.r3_tactics) return standard_detail::cast_threatened(v, c.map, *keeper, tile);
        for (const AntView& e : v.others()) {
            if (!(v.ally() < sim::MAX_PLAYERS && e.team == v.ally()) && !e.holding && e.state != sim::UnitState::Walking && e.tile.chebyshev_dist(tile) <= kFreeHitTiles) return true;
        }
        return false;
    };

    // 3. is there work? un-walling our own gate ring comes first when walled in; then an open hole tile to build on, or a wall to renew
    bool have_counter = counter_job_.decided != 0;
    sim::TileCoord counter_tile = counter_job_.tile;
    const bool sealed_by_fire = plan.score_discipline && plan.counters && standard_detail::own_hill_sealed_by_fire(v, c.map, c.seat);
    if (plan.score_discipline && plan.counters && !have_counter && (ring_lit || sealed_by_fire) && (!intruded || plan.r5_tactics)) {
        int32_t best_r = 0;
        bool keeper_mobbed = false;
        if (plan.r3_tactics) {
            for (const AntView& e : v.others()) {
                if ((v.ally() < sim::MAX_PLAYERS && e.team == v.ally())) continue;
                const bool active = e.type == sim::AntType::Combat || e.state == sim::UnitState::Attacking || e.state == sim::UnitState::Walking;
                if (active && e.tile.chebyshev_dist(keeper->tile) <= 2) {
                    keeper_mobbed = true;
                    break;
                }
            }
        }
        const bool skip_free_hit = !plan.r5_tactics && sealed_by_fire && keeper->hp >= 6 && !keeper_mobbed;
        for (const sim::TileCoord& r : SabotageTask::ring_of(hill)) {
            if (!grid.in_bounds(r) || !grid.has_fire_at(r) || (!skip_free_hit && free_hit(r))) continue;
            const auto b = counter_black_.find(static_cast<int64_t>(r.y) * 4096 + r.x);
            if (b != counter_black_.end() && b->second > now) continue;
            if (plan.fire_defence && (!plan.r5_tactics || tactics_.fire_def_active) && !sealed_by_fire && fired_in_wall(v, hill, plan, r, hold_over)) continue;
            int32_t d = keeper->tile.chebyshev_dist(r);
            if (plan.r5_tactics) {
                int32_t nearest = 16;
                for (const auto& e : v.others()) {
                    if (e.team != v.ally() && e.type == sim::AntType::Fire) nearest = std::min(nearest, r.chebyshev_dist(e.tile));
                }
                d -= 100 * nearest;
            }
            if (!have_counter || d < best_r) {
                have_counter = true;
                best_r = d;
                counter_tile = r;
            }
        }
        // Also catch wider human fire rings (e.g. y = origin.y - 3, x = origin.x - 2..origin.x + 4) that seal our hill without touching the 8 tight ring tiles
        if (!have_counter && sealed_by_fire) {
            for (const FireWallView& w : v.fire_walls()) {
                bool is_hole = false;
                for (const sim::TileCoord& e : tiles) is_hole = is_hole || e == w.tile;
                if (is_hole || w.tile.chebyshev_dist(hill.origin) > 6 || (!skip_free_hit && free_hit(w.tile))) continue;
                if (plan.own_ground_counters && hazard_ground(v, c.map, plan, w.tile) != HazardGround::Own) continue;
                const auto b = counter_black_.find(static_cast<int64_t>(w.tile.y) * 4096 + w.tile.x);
                if (b != counter_black_.end() && b->second > now) continue;
                const int32_t d = keeper->tile.chebyshev_dist(w.tile);
                if (!have_counter || d < best_r) {
                    have_counter = true;
                    best_r = d;
                    counter_tile = w.tile;
                }
            }
        }
    }
    int pick = -1;
    int32_t best_d = 0;
    bool waiting_retry = false;
    if (tactics_.incoming_raid_squad) open_until_ = 0;
    const bool opening = now < open_until_;                                              // (the thief trap: one wall is put out and no wall is lit until the window closes)
    if (tactics_.wall_demand && !opening && !have_counter && !intruded) {
        for (int i = 0; i < 3; ++i) {
            if (st.tile[static_cast<size_t>(i)] != EastTile::Open || free_hit(tiles[static_cast<size_t>(i)])) continue;
            const auto f = failed_until_.find(i);
            if (f != failed_until_.end() && f->second > now) continue;
            const auto r = retry_until_.find(i);
            if (r != retry_until_.end() && r->second > now) {
                waiting_retry = true;
                continue;
            }
            const int32_t d = keeper->tile.chebyshev_dist(tiles[static_cast<size_t>(i)]);
            if (pick < 0 || d < best_d) {
                pick = i;
                best_d = d;
            }
        }
    }
    int renew = -1;
    if (tactics_.wall_demand && pick < 0 && !waiting_retry && !have_counter && !intruded && plan.renew_lead_ticks > 0) {
        // calm: no thief within twelve tiles of the raid tile (it would be there before a new wall: the tile is open for about 60 ticks, a thief needs 8 per tile)
        bool calm = true;
        for (const ThiefSighting& t : tactics_.memory.thieves()) calm = calm && t.tile.chebyshev_dist(hill.raid) > 12;
        for (int i = 0; i < 3 && calm && renew < 0; ++i) {
            // Do not run a path search for a wall thousands of ticks from expiry.
            if (plan.r5_tactics) {
                const auto tile = tiles[static_cast<size_t>(i)];
                const uint64_t lit_at = tactics_.memory.wall_seen(tile);
                const uint64_t eta = 8u * static_cast<uint64_t>(keeper->tile.chebyshev_dist(tile)) + 30u;
                if (!lit_at || now + plan.renew_lead_ticks + eta < lit_at + sim::LIFETIME_180S_TICKS) continue;
            }
            if (st.tile[static_cast<size_t>(i)] != EastTile::Wall || renew_blacked(i, now) || free_hit(tiles[static_cast<size_t>(i)])) continue;
            const uint64_t seen = tactics_.memory.wall_seen(tiles[static_cast<size_t>(i)]);
            const uint64_t travel = 8u * static_cast<uint64_t>(keeper->tile.chebyshev_dist(tiles[static_cast<size_t>(i)])) + 30u;       // the ant may be away at a pile
            if (seen == 0 || now + plan.renew_lead_ticks + travel < seen + sim::LIFETIME_180S_TICKS) continue;
            if (seen + sim::LIFETIME_180S_TICKS >= now + v.ticks_left()) continue;        // it outlives the match (the engine arms the burn-out timer only while more than 180 s remain)
            renew = i;
        }
    }
    if (opening && renew < 0 && jobs_.empty()) {                                          // the wall nearest to the keeper goes out
        int32_t best_open = 0;
        for (int i = 0; i < 3; ++i) {
            if (st.tile[static_cast<size_t>(i)] != EastTile::Wall || renew_blacked(i, now)) continue;
            const int32_t d = keeper->tile.chebyshev_dist(tiles[static_cast<size_t>(i)]);
            if (renew < 0 || d < best_open) {
                renew = i;
                best_open = d;
            }
        }
    }
    // an enemy wall in the way of the economy that this ant could put out (the walls in front of the own thief hole and of the ally's are not enemy walls)
    if (plan.counters && !have_counter && pick < 0 && !waiting_retry && renew < 0) {
        const HillInfo* ally_hill = v.ally() < sim::MAX_PLAYERS && c.map.hill(v.ally()).present ? &c.map.hill(v.ally()) : nullptr;
        int32_t best = 0;
        int best_harm = 0;
        for (const FireWallView& w : v.fire_walls()) {
            bool ours = false;
            for (const sim::TileCoord& e : tiles) ours = ours || e == w.tile;
            if (ally_hill != nullptr) {
                for (const sim::TileCoord& e : east_tiles(*ally_hill)) ours = ours || e == w.tile;
            }
            const auto b = counter_black_.find(static_cast<int64_t>(w.tile.y) * 4096 + w.tile.x);
            if (ours || (b != counter_black_.end() && b->second > now)) continue;
            if (plan.fire_defence && (!plan.r5_tactics || (tactics_.fire_def_active && !sealed_by_fire)) && fired_in_wall(v, hill, plan, w.tile, hold_over)) continue;          // a wall of the ring round the own gate: not before the Fire Ant that lights it is dealt with
            const int harm = harm_to(v, c.map, plan, w.tile, false, &tactics_.shut_in);                              // the own economy first, then the ally's
            if (harm == 0) continue;
            if (plan.own_ground_counters && harm >= 1) {
                if (tactics_.wall_demand && w.tile.chebyshev_dist(hill.origin) > plan.counter_keeper_leash) continue;        // the keeper stays at its hole while the walls are wanted
                if (v.mine().size() <= tactics_.reserve_of(v) && (harm == 2 || hazard_ground(v, c.map, plan, w.tile) != HazardGround::Own)) continue;   // the last ants do not leave their own ground (the ally's yard is not theirs)
            }
            const int32_t d = keeper->tile.chebyshev_dist(w.tile);
            if (!have_counter || harm < best_harm || (harm == best_harm && d < best)) {
                if ((plan.score_discipline || plan.r5_tactics) && free_hit(w.tile)) continue;
                have_counter = true;
                best = d;
                best_harm = harm;
                counter_tile = w.tile;
            }
        }
    }
    // When the walk itself makes an extinguish unsafe, approach under cover first.
    // The actual special still has to pass the full contact check on a later look.
    if (plan.r5_tactics && sealed_by_fire && !have_counter && jobs_.empty() && keeper->hp > 3 &&
        standard_detail::orderable_now(*keeper, true) && !v.has_pending_path(keeper_)) {
        sim::TileCoord stage{-1, -1};
        int32_t safest = -1;
        for (const auto& r : SabotageTask::ring_of(hill)) {
            if (!grid.in_bounds(r) || !grid.has_fire_at(r) || occupied(v, r)) continue;
            const int32_t contact = earliest_enemy_contact_ticks(v, r, 120);
            if (contact <= 26 + 6 || contact <= safest) continue;
            safest = contact;
            stage = r;
        }
        if (stage.x >= 0 && c.ledger.take(keeper_, id())) {
            if (keeper->idle() || keeper->state == sim::UnitState::Stunned) c.orders.move({keeper_}, stage, Priority::Urgent);
            return;
        }
    }
    // Close the distance without committing to a clip. From a safe cardinal
    // neighbour the next look can evaluate just the ignition and reaction time.
    if (plan.r5_tactics && tactics_.wall_demand && !opening && !have_counter && !intruded &&
        pick < 0 && renew < 0 && !waiting_retry && !keeper->holding && !keeper->carried_points &&
        !v.has_pending_path(keeper_) && keeper->tile.chebyshev_dist(hill.raid) > 2) {
        for (size_t i = 0; i < tiles.size(); ++i) {
            if (st.tile[i] != EastTile::Open) continue;
            const sim::TileCoord side{tiles[i].x + 1, tiles[i].y};
            if (occupied(v, side) || !MapInfo::walkable(grid, c.seat, side, v.walk_context()) ||
                grid.has_bomb_at(side) || v.powerup_at(side) || keeper->tile == side ||
                !walk_reaches(c.map, c.seat, keeper->tile, side)) continue;
            AntView staged = *keeper;
            staged.tile = side;
            if (cast_threatened(v, staged, tiles[i])) continue;
            const TaskId owner_before_stage = c.ledger.owner(keeper_);
            if (c.ledger.take(keeper_, id())) {
                if (keeper->idle() || owner_before_stage != id() || keeper->state == sim::UnitState::Stunned)
                    c.orders.move({keeper_}, side, Priority::Normal);
                return;
            }
        }
    }
    const bool work = !jobs_.empty() || pick >= 0 || renew >= 0 || have_counter || waiting_retry;
    if (!work) {
        if (c.ledger.owner(keeper_) == id()) c.ledger.release(keeper_, id());          // nothing to do: back to the economy
        return;
    }
    const bool laden_ok = sealed_by_fire && have_counter && pick < 0 && renew < 0;
    if (ring_finish && (keeper->holding || keeper->carried_points > 0) && !laden_ok) {
        if (c.ledger.owner(keeper_) == id()) c.ledger.release(keeper_, id());          // carrying food: let the economy deposit it before building walls (except when sealed by fire)
        return;
    }
    const TaskId owner = c.ledger.owner(keeper_);
    if (owner != id()) {
        if (((keeper->holding || keeper->carried_points > 0) && !laden_ok) || !keeper->takes_orders()) return;     // it is busy with a harvest: the work waits for the deposit (except when sealed by fire)
        if (!c.ledger.take(keeper_, id())) return;
    }
    // (an ant that walks to a pile can be ordered as well: its harvest loop is the engine's, the claim alone does not stop it)
    if (!jobs_.empty() || !standard_detail::orderable_now(*keeper, plan.r3_tactics || plan.r5_tactics) || ((keeper->holding || keeper->carried_points > 0) && !laden_ok)) return;

    // 4. build
    if (pick >= 0) {
        const uint64_t max_delay = c.profile.reaction_delay + c.profile.reaction_delay * c.profile.jitter_percent / 100u;
        const uint64_t step_wait = max_delay + 16u;
        const sim::TileCoord target = tiles[static_cast<size_t>(pick)];
        if (keeper->tile == target) {                                                     // the ant stands on the tile: nothing can be lit under it; it steps out of the way first
            if (!ring_finish) {
                const sim::TileCoord away{target.x + 2, target.y};
                if (v.powerup_at(away) == nullptr && grid.in_bounds(away)) c.orders.move({keeper_}, away, Priority::Normal);
                failed_until_[pick] = now + 30u;
                return;
            }
            const sim::TileCoord aside = step_aside(v, c.seat, target);
            if (aside.x >= 0) c.orders.move({keeper_}, aside, Priority::Normal);
            if (++retries_[pick] <= 4u) {
                retry_until_[pick] = now + step_wait;
            } else {
                failed_until_[pick] = now + 300u;
                retries_.erase(pick);
            }
            return;
        }
        sim::Command probe;
        probe.type = sim::CommandType::GroupSpecial;
        probe.tile_x = static_cast<int16_t>(target.x);
        probe.tile_y = static_cast<int16_t>(target.y);
        probe.ants = {keeper_};
        const bool blocked = occupied(v, target) || v.predict_ack(probe) == 0;
        if (!ring_finish && blocked) {                                                    // the cursor would not show the target cursor there (an ant stands on it): later
            failed_until_[pick] = now + 40u;
            return;
        }
        if (check_walk && !walks_to(v, c.seat, keeper->tile, target)) {          // the keeper cannot walk to the hole (it stands on another island): no order, and the ant is the economy's
            failed_until_[pick] = now + 600u;
            ++unreachable_;
            c.ledger.release(keeper_, id());
            return;
        }
        if (blocked) {                                                                    // the cursor would not show the target cursor there (an ant stands on it): later
            bool moved = false;
            if (keeper->tile.chebyshev_dist(target) > 2 || (keeper->state == sim::UnitState::Walking && keeper->tile.chebyshev_dist(target) > 1)) {
                const sim::TileCoord aside = step_aside(v, c.seat, target);
                if (aside.x >= 0 && aside != keeper->tile) {
                    c.orders.move({keeper_}, aside, Priority::Normal);
                    moved = true;
                }
            }
            if (++retries_[pick] <= 4u) {
                retry_until_[pick] = now + (moved ? step_wait : std::max<uint64_t>(16u, c.profile.decision_interval));
            } else {
                failed_until_[pick] = now + 300u;
                retries_.erase(pick);
            }
            return;
        }
        c.orders.special(keeper_, target, Priority::Normal);
        Job j;
        j.tile = target;
        j.decided = now;
        jobs_[pick] = j;
        ++walls_ordered_;
        return;
    }

    // 5b. an enemy wall that is in the way: put it out
    if (have_counter && renew < 0 && counter_job_.decided == 0) {
        sim::Command probe;
        probe.type = sim::CommandType::GroupSpecial;
        probe.tile_x = static_cast<int16_t>(counter_tile.x);
        probe.tile_y = static_cast<int16_t>(counter_tile.y);
        probe.ants = {keeper_};
        if (keeper->tile == counter_tile) {                                               // the keeper itself stands on the wall: it steps aside first
            const sim::TileCoord aside = step_aside(v, c.seat, counter_tile);
            if (aside.x >= 0) c.orders.move({keeper_}, aside, Priority::Normal);
            counter_black_[static_cast<int64_t>(counter_tile.y) * 4096 + counter_tile.x] = now + 20u;
            return;
        }
        if (occupied(v, counter_tile)) {                                                  // another ant stands on the wall (a fire ant stands on fire): no click puts it out, the ant is the thing to deal with
            counter_black_[static_cast<int64_t>(counter_tile.y) * 4096 + counter_tile.x] = now + 20u;
            return;
        }
        if (v.predict_ack(probe) == 0) {
            counter_black_[static_cast<int64_t>(counter_tile.y) * 4096 + counter_tile.x] = now + 100u;
            return;
        }
        if (check_walk && !walks_to(v, c.seat, keeper->tile, counter_tile)) {
            counter_black_[static_cast<int64_t>(counter_tile.y) * 4096 + counter_tile.x] = now + 600u;
            ++unreachable_;
            return;
        }
        c.orders.special(keeper_, counter_tile, Priority::Normal);
        counter_job_.tile = counter_tile;
        counter_job_.decided = now;
        counter_job_.sent = kPending;
        counter_job_.extinguish = true;
        return;
    }

    // 5. renew: the wall is put out (and lit again at the next look: the tile is open then)
    if (renew >= 0) {
        sim::Command probe;
        probe.type = sim::CommandType::GroupSpecial;
        probe.tile_x = static_cast<int16_t>(tiles[static_cast<size_t>(renew)].x);
        probe.tile_y = static_cast<int16_t>(tiles[static_cast<size_t>(renew)].y);
        probe.ants = {keeper_};
        if (keeper->tile == tiles[static_cast<size_t>(renew)]) {                          // the keeper stands on the wall that is to be put out: it steps aside first
            const sim::TileCoord aside = step_aside(v, c.seat, keeper->tile);
            if (aside.x >= 0) c.orders.move({keeper_}, aside, Priority::Normal);
            return;
        }
        if (occupied(v, tiles[static_cast<size_t>(renew)]) || v.predict_ack(probe) == 0) return;
        if (check_walk && !walks_to(v, c.seat, keeper->tile, tiles[static_cast<size_t>(renew)])) {   // the keeper cannot walk to the wall: as with a wall to build, no order, no new look for a while, and the ant is the economy's
            renew_black_[renew] = now + 600u;
            ++unreachable_;
            c.ledger.release(keeper_, id());
            return;
        }
        c.orders.special(keeper_, tiles[static_cast<size_t>(renew)], Priority::Normal);
        Job j;
        j.tile = tiles[static_cast<size_t>(renew)];
        j.decided = now;
        j.extinguish = true;
        jobs_[renew] = j;
        ++renewals_;
    }
}

// ---- BombTask -------------------------------------------------------------------------------------------------------------------------------------------

int harm_to(const BotView& view, const MapInfo& map, const LevelPlan& plan, sim::TileCoord tile, bool map_owned, const std::vector<sim::TileCoord>* shut_in) noexcept {
    if (harms_economy(view, map, plan, tile, map_owned)) return 1;
    if (plan.rescue_thief && shut_in != nullptr && shuts_in_own_thief(*shut_in, map, tile)) {                  // (the wall that shuts in an own Thief: the points in its hands are the economy's too)
        for (const AntView& e : view.others()) {                                                   // (an ant of another team beside the wall: the Fire Ant that walks there is lost with the loot it was sent for)
            if (plan.rescue_guard != 0 && e.hp > 0 && e.tile.chebyshev_dist(tile) <= static_cast<int32_t>(plan.rescue_guard)) return 0;
        }
        return 1;
    }
    const uint8_t ally = view.ally();
    if (!plan.ally_help || ally >= sim::MAX_PLAYERS) return 0;
    if (plan.own_ground_counters && !map_owned && ally_hazard_ground(view, map, plan, tile) == HazardGround::Foreign) return 0;      // nor is a third team's base the ally's business
    const HillInfo& hill = map.hill(ally);
    if (hill.present && tile.chebyshev_dist(hill.origin) <= plan.counter_hill_radius) return 2;
    for (const PileView& p : view.piles()) {
        const PileInfo* info = map.pile(p.index);
        if (info == nullptr || !info->approach[ally].reachable()) continue;
        if (tile.chebyshev_dist(p.anchor) <= plan.counter_pile_radius + 1) return 2;
    }
    return 0;
}

bool harms_economy(const BotView& view, const MapInfo& map, const LevelPlan& plan, sim::TileCoord tile, bool map_owned) noexcept {
    if (plan.own_ground_counters && !map_owned && hazard_ground(view, map, plan, tile) == HazardGround::Foreign) return false;      // another team's base is none of the bot's business
    for (const PileView& p : view.piles()) {
        const PileInfo* info = map.pile(p.index);
        if (info == nullptr || !info->approach[view.seat()].reachable()) continue;
        if (tile.chebyshev_dist(p.anchor) <= plan.counter_pile_radius + 1) return true;
    }
    const HillInfo& hill = map.hill(view.seat());
    if (hill.present && tile.chebyshev_dist(hill.origin) <= plan.counter_hill_radius) {
        if (plan.smart_counters && view.has_grid() && ((view.grid().has_fire_at(tile) && harmless_lone_fire(view, hill, tile)) || (view.grid().has_bomb_at(tile) && harmless_stray_bomb(view, map, hill, tile)))) return false;
        return true;
    }
    return false;
}

void BombTask::on_command(const sim::Command& command, Bot::Fate fate, uint64_t tick) {
    if (actor_ == 0 || sent_ != kPending || command.ants.size() != 1 || command.ants[0] != actor_) return;
    if (command.tile_x != target_.x || command.tile_y != target_.y) return;
    if (command.type != (defuse_ ? sim::CommandType::GroupSpecial : sim::CommandType::GroupMove)) return;
    if (fate == Bot::Fate::Sent) sent_ = tick;
    else actor_ = 0;                                                    // it never left (its claim is given back at the next look)
}

void BombTask::step(TaskContext& c) {
    const BotView& v = c.view;
    const uint64_t now = v.tick();
    const LevelPlan& plan = tactics_.plan;
    for (auto it = black_.begin(); it != black_.end();) it = it->second <= now ? black_.erase(it) : std::next(it);
    for (const uint32_t ant : c.ledger.ants_of(id())) {
        if (ant != actor_) c.ledger.release(ant, id());
    }
    if (!plan.counters || !v.has_grid() || now < cast_after_) return;
    // the job that is under way
    if (actor_ != 0) {
        const AntView* a = find_ant(v.mine(), actor_);
        bool still = false;
        for (const BombView& b : v.bombs()) still = still || b.tile == target_;
        bool over = false;
        if (a == nullptr || c.ledger.owner(actor_) != id()) {
            over = true;
        } else if (plan.r5_tactics && still && defuse_ && abort_walk_in(c, *a, target_)) {
            c.ledger.release(actor_, id());
            actor_ = 0;
            walking_ = false;
            cast_after_ = now + 24u;
            return;
        } else if (!still) {
            if (defuse_) ++defused_;
            else ++set_off_;
            over = true;
        } else if (sent_ != kPending && now >= sent_ + 160u && a->idle()) {
            black_[key_of(target_)] = now + 300u;                           // it did not get there (or did nothing): the bomb is left alone for a while
            ++failures_;
            over = true;
        } else if (walking_) {
            // (plan.bomb_route) the Bomber is on its way to the tile beside the bomb: from there the defuse is the one step the engine takes itself, over no other bomb
            if (a->tile == side_ || (a->idle() && a->tile.chebyshev_dist(side_) <= 1)) {
                sim::Command probe;
                probe.type = sim::CommandType::GroupSpecial;
                probe.tile_x = static_cast<int16_t>(target_.x);
                probe.tile_y = static_cast<int16_t>(target_.y);
                probe.ants = {actor_};
                if (occupied(v, target_) || v.predict_ack(probe) == 0) {
                    black_[key_of(target_)] = now + 100u;
                    over = true;
                } else if ((plan.r5_tactics ? cast_threatened(v, *a, target_) : plan.r3_tactics && standard_detail::cast_threatened(v, c.map, *a, target_))) {
                    over = true;
                } else {
                    c.orders.special(actor_, target_, Priority::Normal);
                    walking_ = false;
                    decided_ = now;
                    sent_ = kPending;
                }
            } else if (now > decided_ + 400u || (a->idle() && now > decided_ + 80u)) {
                black_[key_of(target_)] = now + 300u;                       // it did not get there: the bomb is left alone for a while
                ++failures_;
                over = true;
            }
        } else if (sent_ == kPending && now > decided_ + 200u) {
            over = true;
        }
        if (over) {
            c.ledger.release(actor_, id());
            actor_ = 0;
            walking_ = false;
        } else {
            return;
        }
    }
    // (plan.breach) the bombs that shut the thief hole of a hill worth a raid: the last of the jobs (harm 4), after the bombs that harm the own economy, the ally's and a busy route
    const int breach_hill = RaidTask::breach_team(v, c.map, plan, c.seat);
    const int breach = RaidTask::breach_by_thief(v, c.map, plan, breach_hill) ? -1 : breach_hill;   // (a Thief nearer to the hole steps on a bomb itself: RaidTask)
    const auto breach_bomb = [&](const BombView& b) {
        if (breach < 0) return false;
        for (const sim::TileCoord& e : east_tiles(c.map.hill(static_cast<uint8_t>(breach)))) {
            if (e == b.tile) return true;
        }
        return false;
    };
    // the harmful bombs, the nearest to the hill first
    const HillInfo& hill = c.map.hill(c.seat);
    const BombView* pick = nullptr;
    int32_t best = 0;
    int best_harm = 0;
    HazardGround pick_ground = HazardGround::Own;
    const bool few_ants = v.mine().size() <= tactics_.reserve_of(v);                                   // (the last ants stay out of every chore that leaves the own ground)
    for (const BombView& b : v.bombs()) {
        if (b.owner == c.seat || (v.ally() < sim::MAX_PLAYERS && b.owner == v.ally()) || (plan.gate_spare_map_bombs && tactics_.gate_goals_live && b.owner >= sim::MAX_PLAYERS)) continue;   // an own or an allied bomb is no enemy's; a gate map's own bombs (no team, 255) are its gate, which the live gate goals defuse on their way (goals exhausted or in the fallback: countered as on any map)
        const auto bl = black_.find(key_of(b.tile));
        if (bl != black_.end() && bl->second > now) continue;
        int harm = harm_to(v, c.map, plan, b.tile, b.owner >= sim::MAX_PLAYERS, &tactics_.shut_in);                 // the own economy first, then the ally's (only a Bomber goes there)
        if (harm == 0 && breach_bomb(b)) harm = 4;
        if (harm == 0) continue;
        HazardGround ground = HazardGround::Own;
        if (harm == 4) {
            if (few_ants) continue;                                                                      // (a breach is another hill's ground)
            ground = HazardGround::Foreign;
        } else if (plan.own_ground_counters && b.owner < sim::MAX_PLAYERS) {
            ground = harm == 2 ? HazardGround::Foreign : hazard_ground(v, c.map, plan, b.tile);          // (the ally's yard is not the bot's own ground)
            if (ground != HazardGround::Own && few_ants) continue;                                       // the last ants do not leave their own ground
        }
        const int32_t d = hill.present ? b.tile.chebyshev_dist(hill.origin) : 0;
        if (pick == nullptr || harm < best_harm || (harm == best_harm && d < best)) {
            pick = &b;
            best = d;
            best_harm = harm;
            pick_ground = ground;
        }
    }
    // (plan.bomb_route) the Bomber chooses: of the bombs that harm the seat (the own economy first, the ally's next, then the bombs that shut a busy route) the one it reaches soonest without crossing
    // another bomb of another team, and it walks to a tile beside it that holds no bomb before it defuses
    const AntView* routed_actor = nullptr;
    const BombView* routed_pick = nullptr;
    sim::TileCoord routed_side{-1, -1};
    const uint8_t route_ally = v.ally();
    const bool foreign_bomb = std::any_of(v.bombs().begin(), v.bombs().end(), [&](const BombView& b) { return b.owner != c.seat && !(route_ally < sim::MAX_PLAYERS && b.owner == route_ally); });
    if (plan.bomb_route && v.has_grid() && foreign_bomb) {                                              // (no bomb of another team on the map: nothing to choose, and the walk maps are not made)
        const sim::Grid& grid = v.grid();
        const int gw = static_cast<int>(grid.width());
        const auto at = [&](sim::TileCoord t) { return static_cast<size_t>(t.y) * static_cast<size_t>(gw) + static_cast<size_t>(t.x); };
        const uint32_t bomber_hp = plan.own_ground_counters ? plan.counter_bomber_hp : 3u;
        std::vector<uint8_t> open = v.walkable_mask(c.seat);
        std::vector<uint8_t> safe = open;
        const uint8_t ally = v.ally();
        for (const BombView& b : v.bombs()) {
            if (grid.in_bounds(b.tile) && b.owner != c.seat && !(ally < sim::MAX_PLAYERS && b.owner == ally)) safe[at(b.tile)] = 0;
        }
        struct Cand {
            const BombView* bomb;
            int harm;
        };
        std::vector<Cand> cands;
        for (const BombView& b : v.bombs()) {
            if (b.owner == c.seat || (ally < sim::MAX_PLAYERS && b.owner == ally) || (b.owner >= sim::MAX_PLAYERS && plan.gate_spare_map_bombs && tactics_.gate_goals_live)) continue;
            const auto bl = black_.find(key_of(b.tile));
            if (bl != black_.end() && bl->second > now) continue;
            const int harm = harm_to(v, c.map, plan, b.tile, b.owner >= sim::MAX_PLAYERS, &tactics_.shut_in);
            if (harm == 0) continue;
            if (plan.own_ground_counters && b.owner < sim::MAX_PLAYERS && few_ants && (hazard_ground(v, c.map, plan, b.tile) != HazardGround::Own || harm == 2)) continue;
            cands.push_back(Cand{&b, harm});
        }
        if (cands.empty() && breach >= 0 && !few_ants) {                                                  // (plan.breach) no bomb harms the seat: the bombs of the hole to open
            for (const BombView& b : v.bombs()) {
                const auto bl = black_.find(key_of(b.tile));
                if ((bl == black_.end() || bl->second <= now) && breach_bomb(b)) cands.push_back(Cand{&b, 4});
            }
        }
        if ((cands.empty() || cands.front().harm == 4) && !v.bombs().empty()) {                           // no bomb harms the hill or a pile: the bombs that shut a busy route (every 60 looks' worth of ticks, the walk is measured)
            if (route_tick_ == 0 || now >= route_tick_ + 60u) {
                route_tick_ = now;
                find_route_bombs(v, c.map, open);
            }
            for (const BombView& b : v.bombs()) {
                if (b.owner == c.seat || (ally < sim::MAX_PLAYERS && b.owner == ally)) continue;
                const auto bl = black_.find(key_of(b.tile));
                if (bl != black_.end() && bl->second > now) continue;
                if (std::find(route_bombs_.begin(), route_bombs_.end(), b.tile) != route_bombs_.end()) cands.push_back(Cand{&b, 3});
            }
        }
        if (!cands.empty()) {
            int rt_harm = 99;
            int32_t rt_cost = 0;
            for (const AntView& a : v.mine()) {
                if (a.type != sim::AntType::Bomber || a.hp < bomber_hp || a.holding || a.carried_points > 0 || !standard_detail::orderable_now(a, plan.r3_tactics || plan.r5_tactics)) continue;
                const TaskId owner = c.ledger.owner(a.id);
                if (owner != kNoTask && owner != id() && c.ledger.rank(owner) >= c.ledger.rank(id())) continue;
                if (!grid.in_bounds(a.tile)) continue;
                std::vector<int32_t> field;                                                              // (the Bomber's walks over no bomb of another team: made when it is first needed)
                for (const Cand& k : cands) {
                    if (k.harm > rt_harm) continue;
                    sim::TileCoord side{-1, -1};
                    int32_t side_cost = -1;
                    static const int kSideX[4] = {0, 0, -1, 1};
                    static const int kSideY[4] = {-1, 1, 0, 0};
                    for (int s4 = 0; s4 < 4; ++s4) {
                        const sim::TileCoord n{k.bomb->tile.x + kSideX[s4], k.bomb->tile.y + kSideY[s4]};
                        if (n == a.tile) {
                            side = n;
                            side_cost = 0;
                            break;
                        }
                        if (!grid.in_bounds(n) || safe[at(n)] == 0 || occupied(v, n)) continue;
                        if (field.empty()) field = MapInfo::cost_field(grid, safe, a.tile);
                        const int32_t d = field[at(n)];
                        if (d >= 0 && (side_cost < 0 || d < side_cost)) {
                            side = n;
                            side_cost = d;
                        }
                    }
                    if (side_cost < 0) continue;
                    if (k.harm < rt_harm || side_cost < rt_cost) {
                        rt_harm = k.harm;
                        rt_cost = side_cost;
                        routed_actor = &a;
                        routed_pick = k.bomb;
                        routed_side = side;
                    }
                }
            }
        }
    }
    if (plan.bomb_route && routed_actor != nullptr) {
        sim::Command probe;
        probe.type = sim::CommandType::GroupSpecial;
        probe.tile_x = static_cast<int16_t>(routed_pick->tile.x);
        probe.tile_y = static_cast<int16_t>(routed_pick->tile.y);
        probe.ants = {routed_actor->id};
        if (occupied(v, routed_pick->tile) || v.predict_ack(probe) == 0) {
            black_[key_of(routed_pick->tile)] = now + 100u;
            return;
        }
        if ((plan.r5_tactics ? cast_threatened(v, *routed_actor, routed_pick->tile) : plan.r3_tactics && standard_detail::cast_threatened(v, c.map, *routed_actor, routed_pick->tile))) return;
        if (!c.ledger.take(routed_actor->id, id())) return;
        const bool beside = routed_side == routed_actor->tile || !BombDetour::approach_crosses(v, *routed_actor, routed_pick->tile);       // (the engine's own walk to the bomb crosses no other: the order goes as it was)
        if (beside) {
            c.orders.special(routed_actor->id, routed_pick->tile, Priority::Normal);
        } else {
            c.orders.move({routed_actor->id}, routed_side, Priority::Normal);
            walking_ = true;
            side_ = routed_side;
            ++side_walks_;
        }
        if (std::find(route_bombs_.begin(), route_bombs_.end(), routed_pick->tile) != route_bombs_.end()) ++routed_;
        actor_ = routed_actor->id;
        target_ = routed_pick->tile;
        defuse_ = true;
        decided_ = now;
        sent_ = kPending;
        return;
    }
    if (pick == nullptr) return;
    // a Bomber defuses it; without one a healthy idle worker sets it off
    const AntView* actor = nullptr;
    bool defuse = false;
    int32_t actor_d = 0;
    for (const AntView& a : v.mine()) {
        if (plan.bomb_route) break;                                                                      // (the Bomber's choice is made above: one that reaches no bomb over a clear walk stays out)
        if (a.type != sim::AntType::Bomber || a.hp < (plan.own_ground_counters ? plan.counter_bomber_hp : 3u) || a.holding || a.carried_points > 0 || !standard_detail::orderable_now(a, plan.r3_tactics || plan.r5_tactics)) continue;
        const TaskId owner = c.ledger.owner(a.id);
        if (owner != kNoTask && owner != id() && c.ledger.rank(owner) >= c.ledger.rank(id())) continue;
        const int32_t d = a.tile.chebyshev_dist(pick->tile);
        if (actor == nullptr || d < actor_d) {
            actor = &a;
            actor_d = d;
            defuse = true;
        }
    }
    // (a worker does not walk to the ally's base to set a bomb off, and with own-ground counters only steps on a bomb on the own ground, and not as one of the last ants)
    if (actor == nullptr && plan.bomb_hit && best_harm == 1 && (!plan.own_ground_counters || (pick_ground == HazardGround::Own && !few_ants))) {
        for (const AntView& a : v.mine()) {
            if (a.type != v.default_ant_type() || a.hp < 8 || a.holding || a.carried_points > 0 || !a.idle() || v.powerup_at(a.tile) != nullptr) continue;
            const TaskId owner = c.ledger.owner(a.id);
            if (owner != kNoTask && owner != id() && c.ledger.rank(owner) >= c.ledger.rank(id())) continue;
            const int32_t d = a.tile.chebyshev_dist(pick->tile);
            if (actor == nullptr || d < actor_d) {
                actor = &a;
                actor_d = d;
            }
        }
    }
    if (actor == nullptr) return;
    if (defuse) {
        sim::Command probe;
        probe.type = sim::CommandType::GroupSpecial;
        probe.tile_x = static_cast<int16_t>(pick->tile.x);
        probe.tile_y = static_cast<int16_t>(pick->tile.y);
        probe.ants = {actor->id};
        if (occupied(v, pick->tile) || v.predict_ack(probe) == 0) {
            black_[key_of(pick->tile)] = now + 100u;
            return;
        }
        if ((plan.r5_tactics ? cast_threatened(v, *actor, pick->tile) : plan.r3_tactics && standard_detail::cast_threatened(v, c.map, *actor, pick->tile))) return;
    }
    if (!c.ledger.take(actor->id, id())) return;
    if (defuse) c.orders.special(actor->id, pick->tile, Priority::Normal);
    else c.orders.move({actor->id}, pick->tile, Priority::Normal);
    actor_ = actor->id;
    target_ = pick->tile;
    defuse_ = defuse;
    decided_ = now;
    sent_ = kPending;
}

// The bombs of other teams that shut a route the seat works (plan.bomb_route): for the piles nearest to the hill, the walk from the hill's queue row to the pile as the engine takes it (bombs of other teams
// are walked over) and the walk that goes round them; when there is none, or it is more than a quarter longer, the bombs on the first walk are what is in the way (the first three of them).
void BombTask::find_route_bombs(const BotView& view, const MapInfo& map, const std::vector<uint8_t>& open_mask) {
    route_bombs_.clear();
    const HillInfo& hill = map.hill(view.seat());
    if (!hill.present || hill.starts.empty() || !view.has_grid()) return;
    const sim::Grid& grid = view.grid();
    const int w = static_cast<int>(grid.width());
    const auto at = [&](sim::TileCoord t) { return static_cast<size_t>(t.y) * static_cast<size_t>(w) + static_cast<size_t>(t.x); };
    std::vector<uint8_t> safe = open_mask;
    std::vector<uint8_t> bomb(open_mask.size(), 0);
    bool foreign = false;
    const uint8_t ally = view.ally();
    for (const BombView& b : view.bombs()) {
        if (!grid.in_bounds(b.tile) || b.owner == view.seat() || (ally < sim::MAX_PLAYERS && b.owner == ally)) continue;
        safe[at(b.tile)] = 0;
        bomb[at(b.tile)] = 1;
        foreign = true;
    }
    if (!foreign) return;                                                                                  // (no bomb of another team: no route is shut by one, and the two walks are not made)
    const std::vector<int32_t> all = MapInfo::cost_field(grid, open_mask, hill.starts);
    const std::vector<int32_t> round = MapInfo::cost_field(grid, safe, hill.starts);
    std::vector<std::pair<int32_t, const PileView*>> piles;
    for (const PileView& p : view.piles()) {
        const PileInfo* info = map.pile(p.index);
        if (info == nullptr || !info->approach[view.seat()].reachable() || p.remaining == 0) continue;
        piles.emplace_back(info->approach[view.seat()].cost, &p);
    }
    std::sort(piles.begin(), piles.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first < b.first : a.second->index < b.second->index; });   // (a total order: equal costs go by the pile's number, so the four kept do not depend on the library's sort)
    if (piles.size() > 4) piles.resize(4);
    static const int kDx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
    static const int kDy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
    for (const auto& entry : piles) {
        const PileInfo* info = map.pile(entry.second->index);
        sim::TileCoord start{-1, -1};
        int32_t cost_all = -1;
        int32_t cost_round = -1;
        for (const sim::TileCoord& cell : info->cells) {
            for (int k = 0; k < 8; ++k) {
                const sim::TileCoord n{cell.x + kDx[k], cell.y + kDy[k]};
                if (!grid.in_bounds(n)) continue;
                const int32_t step = static_cast<int32_t>(MapInfo::step_cost(grid, n, cell));
                if (all[at(n)] >= 0 && (cost_all < 0 || all[at(n)] + step < cost_all)) {
                    cost_all = all[at(n)] + step;
                    start = n;
                }
                if (round[at(n)] >= 0 && (cost_round < 0 || round[at(n)] + step < cost_round)) cost_round = round[at(n)] + step;
            }
        }
        if (cost_all < 0 || start.x < 0) continue;
        const bool shut = cost_round < 0 || cost_round > cost_all + cost_all / 4 + 40;
        if (!shut) continue;
        sim::TileCoord cur = start;                                                                        // down the field of the engine's walk to the hill: the bombs on the way
        for (int guard = 0; guard < 4096 && all[at(cur)] > 0 && route_bombs_.size() < 3; ++guard) {
            sim::TileCoord next = cur;
            int32_t best = all[at(cur)];
            for (int k = 0; k < 8; ++k) {
                const sim::TileCoord n{cur.x + kDx[k], cur.y + kDy[k]};
                if (!grid.in_bounds(n) || all[at(n)] < 0) continue;
                if (all[at(n)] < best) {
                    best = all[at(n)];
                    next = n;
                }
            }
            if (next == cur) break;
            cur = next;
            if (bomb[at(cur)] != 0) route_bombs_.push_back(cur);
        }
    }
}

// ---- MineTask -------------------------------------------------------------------------------------------------------------------------------------------

void MineTask::finish(AntLedger& ledger) {
    for (const auto& j : jobs_) ledger.release(j.first, id());
    jobs_.clear();
    Task::finish(ledger);
}

void MineTask::on_command(const sim::Command& command, Bot::Fate fate, uint64_t tick) {
    if (command.type != sim::CommandType::GroupSpecial || command.ants.size() != 1) return;
    const auto it = jobs_.find(command.ants[0]);
    if (it == jobs_.end() || it->second.sent != kPending) return;
    if (it->second.tile.x != command.tile_x || it->second.tile.y != command.tile_y) return;
    if (fate == Bot::Fate::Sent) {
        it->second.sent = tick;
        return;
    }
    cool_[key_of(it->second.tile)] = tick + (fate == Bot::Fate::Filtered ? 300u : 60u);          // it never left (the claim is given back at the next look)
    jobs_.erase(it);
}

// The tiles round the piles that an enemy works, where the enemy is no further than the bot (see the class). Every candidate is scored by how much nearer the enemy is (the walking costs of the two
// hills' fields) less 25 for every tile of distance from the pile; the best come first.
// Filter before ranking so a defended gate cannot displace a viable mid-map pile.
// At dispatch, verify the escorts belong to the selected Bomber's local group.
uint32_t MineTask::defensive_count(const BotView& v, const HillInfo& hill) {
    uint32_t count = 0;
    for (const auto& b : v.bombs()) {
        if (b.owner == v.seat() && (b.tile.chebyshev_dist(hill.origin) <= kHomeFar || b.tile.chebyshev_dist(hill.raid) <= 8)) ++count;
    }
    return count;
}

static bool exposed_mine(const TaskContext& c, const Tactics& tactics, sim::TileCoord tile, const AntView* actor = nullptr) {
    if (!tactics.plan.r5_tactics) return false;
    const BotView& v = c.view;
    const auto& hill = c.map.hill(c.seat);
    if ((!hill.present || tile.chebyshev_dist(hill.origin) > 9) &&
        std::count_if(v.others().begin(), v.others().end(), [&](const auto& e) {
            return e.hp && e.team != v.ally() && e.tile.chebyshev_dist(tile) <= 10;
        }) >= 2 && std::none_of(v.mine().begin(), v.mine().end(), [&](const auto& mate) {
            return mate.hp && mate.type == sim::AntType::Combat && mate.tile.chebyshev_dist(tile) <= 6 &&
                   (!actor || mate.tile.chebyshev_dist(actor->tile) <= 6);
        })) return true;
    for (uint8_t team = 0; team < sim::MAX_PLAYERS; ++team) {
        if (team == c.seat || team == v.ally() || !c.map.hill(team).present || tile.chebyshev_dist(c.map.hill(team).origin) > 14) continue;
        int alive = 0;
        for (const auto& foe : v.others()) if (foe.team == team && foe.hp) ++alive;
        if (alive < 2) continue;
        for (const auto& bomber : v.mine()) {
            if (bomber.type != sim::AntType::Bomber || (actor && actor->id != bomber.id)) continue;
            int escorts = 0;
            for (const auto& mate : v.mine()) {
                if (mate.hp && mate.type == sim::AntType::Combat && mate.tile.chebyshev_dist(bomber.tile) <= 8) ++escorts;
            }
            if (escorts >= 2) return false;
        }
        return true;
    }
    return false;
}

// Treat the proposed mine as solid. Check every possible approach because
// the engine can choose a different side while the Bomber is walking.
static bool traps_tile(const BotView& v, uint8_t seat, sim::TileCoord bomb, sim::TileCoord stand) {
    const auto open = [&](sim::TileCoord t) {
        return t != bomb && v.grid().in_bounds(t) && !v.grid().has_bomb_at(t) && !v.grid().has_fire_at(t) &&
               MapInfo::walkable(v.grid(), seat, t, v.walk_context());
    };
    if (!open(stand)) return false;
    std::array<sim::TileCoord, 4> seen{stand};
    size_t count = 1;
    for (size_t i = 0; i < count; ++i) {
        for (uint8_t d = 0; d < 8; ++d) {
            const auto delta = sim::movement::dir_delta(d);
            const sim::TileCoord next{seen[i].x + delta.dcol, seen[i].y + delta.drow};
            const auto end = seen.begin() + static_cast<std::ptrdiff_t>(count);
            if (!open(next) || std::find(seen.begin(), end, next) != end) continue;
            seen[count++] = next;
            if (count == seen.size()) return false;
        }
    }
    return true;
}

static bool traps_approach(const BotView& v, uint8_t seat, sim::TileCoord bomb) {
    for (uint8_t d = 0; d < 8; d = static_cast<uint8_t>(d + 2)) {
        const auto delta = sim::movement::dir_delta(d);
        if (traps_tile(v, seat, bomb, {bomb.x + delta.dcol, bomb.y + delta.drow})) return true;
    }
    return false;
}

static bool mine_active_pile(const BotView& v, const HillInfo& home, const PileView& p, bool gone) {
    if (!gone && v.ticks_left() < 3000u) return false;
    const int32_t distance = p.anchor.chebyshev_dist(home.origin);
    if (home.present && distance <= 22) return true;
    if (v.ticks_left() >= 5400u && (!home.present || distance <= 24)) return true;
    return std::any_of(v.others().begin(), v.others().end(), [&](const AntView& e) {
        return e.hp && e.team != v.ally() && e.tile.chebyshev_dist(p.anchor) <= 10;
    });
}

void MineTask::collect_pile_targets(TaskContext& c, std::vector<Target>& out) const {
    const BotView& v = c.view;
    const LevelPlan& plan = tactics_.plan;
    const sim::Grid& grid = v.grid();
    const uint64_t now = v.tick();
    if (plan.mine_per_pile == 0) return;
    const std::vector<int32_t>& own_field = c.map.cost_field_of(c.seat);
    if (own_field.empty()) return;
    const HillInfo& own_hill = c.map.hill(c.seat);
    const int32_t width = static_cast<int32_t>(grid.width());
    for (const PileView& p : v.piles()) {
        if (p.lunchbox || p.remaining < plan.mine_min_units) continue;
        if (plan.r5_tactics && !mine_active_pile(v, own_hill, p, tactics_.gone)) continue;
        const PileInfo* info = c.map.pile(p.index);
        if (info == nullptr || !info->approach[c.seat].reachable() || info->cells.empty()) continue;
        const int32_t own_cost = info->approach[c.seat].cost;
        std::vector<const std::vector<int32_t>*> foes;                                   // the cost fields of the hills of the enemies that work the pile
        bool leader_works = false;                                                       // (a bot that is behind) the leader is one of them: his food is what the mines are for
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            const TeamRow& row = v.rows()[t];
            if (t == c.seat || !row.present || row.dropped || (v.ally() < sim::MAX_PLAYERS && t == v.ally()) || !c.map.hill(t).present) continue;
            const Approach& ap = info->approach[t];
            bool works = ap.reachable() && static_cast<int64_t>(ap.cost) * 100 <= static_cast<int64_t>(own_cost) * plan.mine_percent;
            for (const AntView& e : v.others()) works = works || (e.team == t && e.tile.chebyshev_dist(p.anchor) <= 6);
            const std::vector<int32_t>& field = c.map.cost_field_of(t);
            if (works && !field.empty()) {
                foes.push_back(&field);
                leader_works = leader_works || (plan.behind_war && tactics_.standing.war >= 1 && static_cast<int>(t) == tactics_.standing.leader);
            }
        }
        if (foes.empty()) continue;
        const auto by_pile = [&](sim::TileCoord t) {                                     // within two tiles of a cell of the pile: where the mines of this pile are laid
            for (const sim::TileCoord& q : info->cells) {
                if (q.chebyshev_dist(t) <= 2) return true;
            }
            return false;
        };
        uint32_t standing = 0;                                                           // the mines that stand, or are being laid, at this pile
        for (const BombView& b : v.bombs()) standing += b.owner == c.seat && by_pile(b.tile) ? 1u : 0u;
        for (const auto& j : jobs_) standing += by_pile(j.second.tile) ? 1u : 0u;
        if (standing >= plan.mine_per_pile) continue;
        std::vector<Target> here;
        std::set<int64_t> seen;
        for (const sim::TileCoord& cell : info->cells) {
            for (int32_t dy = -2; dy <= 2; ++dy) {
                for (int32_t dx = -2; dx <= 2; ++dx) {
                    const sim::TileCoord t{cell.x + dx, cell.y + dy};
                    if (!grid.in_bounds(t) || !seen.insert(key_of(t)).second) continue;
                    bool in_pile = false;
                    int32_t ring = 9;
                    for (const sim::TileCoord& q : info->cells) {
                        in_pile = in_pile || q == t;
                        ring = std::min(ring, q.chebyshev_dist(t));
                    }
                    if (in_pile || ring > 2) continue;
                    if (!grid.get_cell(t).can_place_bomb() || v.powerup_at(t) != nullptr || occupied(v, t)) continue;
                    if (plan.r5_tactics && traps_approach(v, c.seat, t)) continue;
                    const auto cl = cool_.find(key_of(t));
                    if (cl != cool_.end() && cl->second > now) continue;
                    if (own_hill.present && t.chebyshev_dist(own_hill.origin) <= 6) continue;           // never at home
                    bool crowded = false;
                    for (const BombView& b : v.bombs()) crowded = crowded || b.tile.chebyshev_dist(t) < static_cast<int32_t>(plan.mine_apart);
                    for (const auto& j : jobs_) crowded = crowded || j.second.tile.chebyshev_dist(t) < static_cast<int32_t>(plan.mine_apart);
                    if (crowded) continue;
                    const size_t idx = static_cast<size_t>(t.y) * static_cast<size_t>(width) + static_cast<size_t>(t.x);
                    const int32_t mine_cost = own_field[idx];
                    int32_t foe_cost = -1;
                    for (const std::vector<int32_t>* f : foes) {
                        if ((*f)[idx] >= 0 && (foe_cost < 0 || (*f)[idx] < foe_cost)) foe_cost = (*f)[idx];
                    }
                    if (mine_cost < 0 || foe_cost < 0 || foe_cost > mine_cost) continue;               // only where the enemy is no further than the bot (a mine in front of the own workers blocks their way: R7)
                    if (exposed_mine(c, tactics_, t)) continue;
                    // An alternating Bomber is coming from home. Prefer
                    // a stand away from defenders before committing the trip.
                    int32_t risk = 0;
                    if (plan.r5_tactics && plan.home_first) {
                        for (const auto& e : v.others()) {
                            if (e.team != v.ally() && e.hp) risk = std::max(risk, 11 - e.tile.chebyshev_dist(t));
                        }
                    }
                    here.push_back(Target{t, (mine_cost - foe_cost) - 100 * risk - 25 * ring + (leader_works ? 40 : 0)});
                }
            }
        }
        std::stable_sort(here.begin(), here.end(), [](const Target& x, const Target& y) { return x.score > y.score; });
        // the best few that keep apart from each other (two mines side by side are one mine with a neighbour)
        uint32_t need = plan.mine_per_pile - standing;
        std::vector<Target> chosen;
        for (const Target& t : here) {
            if (chosen.size() >= need) break;
            bool apart = true;
            for (const Target& o : chosen) apart = apart && o.tile.chebyshev_dist(t.tile) >= static_cast<int32_t>(plan.mine_apart);
            if (apart) chosen.push_back(t);
        }
        for (const Target& t : chosen) out.push_back(t);
    }
}

// The mines at a pile on an island that no walker of the seat reaches (the ring pile of ISLANDS, which the Swimmers of the hills carry from): a free Bomber stands on its island (MinerFlightTask
// flew it there), and the tiles two or three steps from a cell of the pile are mined, `plan.island_mine_apart` tiles from each other, `plan.island_mine_count` at a time. A mine hurts the ant of
// any other team that steps on it (it loses two hit points and is thrown four tiles back, and its walk ends); the path finder of the seat's own ants goes round the seat's own mines (R7), so with
// the mines apart the way to the pile stays open for them, and the tiles next to the pile are left free.
void MineTask::collect_island_targets(TaskContext& c, std::vector<Target>& out) const {
    const BotView& v = c.view;
    const LevelPlan& plan = tactics_.plan;
    const sim::Grid& grid = v.grid();
    const uint64_t now = v.tick();
    if (!plan.island_mines || plan.island_mine_count == 0) return;
    const HillInfo& own_hill = c.map.hill(c.seat);
    for (const PileView& p : v.piles()) {
        if (p.lunchbox || p.remaining < plan.mine_min_units) continue;
        if (plan.r5_tactics && !mine_active_pile(v, own_hill, p, tactics_.gone)) continue;
        const PileInfo* info = c.map.pile(p.index);
        if (info == nullptr || info->approach[c.seat].reachable() || info->cells.empty()) continue;
        // the island of the pile that a free Bomber of the seat stands on
        int32_t comp = -1;
        for (const AntView& a : v.mine()) {
            if (a.type != sim::AntType::Bomber || a.hp < 5 || !a.takes_orders()) continue;
            const TaskId owner = c.ledger.owner(a.id);
            if (owner != kNoTask && owner != id() && c.ledger.rank(owner) > 1) continue;
            const int32_t here = c.map.ant_component(c.seat, a.tile);
            if (here < 0) continue;
            for (const sim::TileCoord& cell : info->cells) {
                for (int32_t dy = -1; dy <= 1 && comp < 0; ++dy) {
                    for (int32_t dx = -1; dx <= 1; ++dx) {
                        if (c.map.component(c.seat, sim::TileCoord{cell.x + dx, cell.y + dy}) == here) comp = here;
                    }
                }
            }
            if (comp >= 0) break;
        }
        if (comp < 0) continue;
        const auto by_pile = [&](sim::TileCoord t) {
            for (const sim::TileCoord& q : info->cells) {
                if (q.chebyshev_dist(t) <= 3) return true;
            }
            return false;
        };
        uint32_t standing = 0;
        for (const BombView& b : v.bombs()) standing += b.owner == c.seat && by_pile(b.tile) ? 1u : 0u;
        for (const auto& j : jobs_) standing += by_pile(j.second.tile) ? 1u : 0u;
        if (standing >= plan.island_mine_count) continue;
        std::vector<Target> here;
        std::set<int64_t> seen;
        for (const sim::TileCoord& cell : info->cells) {
            for (int32_t dy = -3; dy <= 3; ++dy) {
                for (int32_t dx = -3; dx <= 3; ++dx) {
                    const sim::TileCoord t{cell.x + dx, cell.y + dy};
                    if (!grid.in_bounds(t) || !seen.insert(key_of(t)).second) continue;
                    int32_t ring = 9;
                    for (const sim::TileCoord& q : info->cells) ring = std::min(ring, q.chebyshev_dist(t));
                    if (ring < 2 || ring > 3) continue;
                    if (c.map.component(c.seat, t) != comp) continue;
                    if (!grid.get_cell(t).can_place_bomb() || v.powerup_at(t) != nullptr || occupied(v, t)) continue;
                    if (plan.r5_tactics && traps_approach(v, c.seat, t)) continue;
                    const auto cl = cool_.find(key_of(t));
                    if (cl != cool_.end() && cl->second > now) continue;
                    if (own_hill.present && t.chebyshev_dist(own_hill.origin) <= 6) continue;
                    bool crowded = false;
                    for (const BombView& b : v.bombs()) crowded = crowded || b.tile.chebyshev_dist(t) < static_cast<int32_t>(plan.island_mine_apart);
                    for (const auto& j : jobs_) crowded = crowded || j.second.tile.chebyshev_dist(t) < static_cast<int32_t>(plan.island_mine_apart);
                    if (crowded) continue;
                    Target target;
                    target.tile = t;
                    target.score = 100 - 20 * (ring - 2);
                    target.comp = comp;
                    here.push_back(target);
                }
            }
        }
        std::stable_sort(here.begin(), here.end(), [](const Target& x, const Target& y) { return x.score > y.score; });
        const uint32_t need = plan.island_mine_count - standing;
        std::vector<Target> chosen;
        for (const Target& t : here) {
            if (chosen.size() >= need) break;
            bool apart = true;
            for (const Target& o : chosen) apart = apart && o.tile.chebyshev_dist(t.tile) >= static_cast<int32_t>(plan.island_mine_apart);
            if (apart) chosen.push_back(t);
        }
        for (const Target& t : chosen) out.push_back(t);
    }
}

// With no pile to mine: the ring round the gate of the best opponent (the tiles that SabotageTask lights), plan.mine_gate mines at a time.
void MineTask::collect_gate_targets(TaskContext& c, std::vector<Target>& out) const {
    const BotView& v = c.view;
    const LevelPlan& plan = tactics_.plan;
    const sim::Grid& grid = v.grid();
    const uint64_t now = v.tick();
    const uint32_t limit = behind_mining() ? std::max(plan.mine_gate, plan.behind_mine_gate) : plan.mine_gate;       // (a loser from plan.behind_mine_tier on lays more of the ring)
    if (limit == 0) return;
    int victim = -1;
    int32_t best = -1;
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        const TeamRow& row = v.rows()[t];
        if (t == c.seat || !row.present || row.dropped || (v.ally() < sim::MAX_PLAYERS && t == v.ally()) || !c.map.hill(t).present) continue;
        if (row.score > best) {
            best = row.score;
            victim = t;
        }
    }
    if (victim < 0) return;
    const std::array<sim::TileCoord, 8> ring = SabotageTask::ring_of(c.map.hill(static_cast<uint8_t>(victim)));
    uint32_t standing = 0;
    for (const sim::TileCoord& t : ring) {
        for (const BombView& b : v.bombs()) standing += b.owner == c.seat && b.tile == t ? 1u : 0u;
        for (const auto& j : jobs_) standing += j.second.tile == t ? 1u : 0u;
    }
    if (standing >= limit) return;
    for (const sim::TileCoord& t : ring) {
        if (!grid.in_bounds(t) || !grid.get_cell(t).can_place_bomb() || v.powerup_at(t) != nullptr || occupied(v, t)) continue;
        if (plan.r5_tactics && traps_approach(v, c.seat, t)) continue;
        const auto cl = cool_.find(key_of(t));
        if (cl != cool_.end() && cl->second > now) continue;
        bool taken = false;
        for (const BombView& b : v.bombs()) taken = taken || b.tile == t;
        for (const auto& j : jobs_) taken = taken || j.second.tile == t;
        if (exposed_mine(c, tactics_, t)) continue;
        if (!taken) out.push_back(Target{t, 0});
    }
}

// Round the own hill: the open tiles five to nine tiles from it that lie on the enemy's way to it (the enemy's walking cost to the tile and the bot's own from its queue row add up to little more than the
// enemy's walk to the hill), plan.mine_home standing at a time, plan.mine_home_apart tiles apart from every other mine. An enemy walk does not go round a bomb of the bot (the engine's path finder skips only the
// walker's own and the ally's), so a rush of many ants walks into them, and the bot's own carriers walk round them. Never within two tiles of a pile (a pile near home is worked), and only on open
// ground (seven of the eight neighbours are walkable) so that no corridor of the own economy is closed by one.
void MineTask::collect_home_targets(TaskContext& c, std::vector<Target>& out, bool early) const {
    const BotView& v = c.view;
    const LevelPlan& plan = tactics_.plan;
    const sim::Grid& grid = v.grid();
    const uint64_t now = v.tick();
    bool have_fire = false;
    for (const AntView& a : v.mine()) {
        if (a.type == sim::AntType::Fire) { have_fire = true; break; }
    }
    const bool emergency_sealed = plan.r3_tactics && tactics_.sealed_in && !have_fire;
    const uint32_t eff_mine_home = emergency_sealed ? std::max<uint32_t>(plan.mine_home, 3u) : plan.mine_home;
    if (eff_mine_home == 0 || (now < plan.mine_home_after && !emergency_sealed && !early)) return;
    const HillInfo& own_hill = c.map.hill(c.seat);
    const std::vector<int32_t>& own_field = c.map.cost_field_of(c.seat);
    if (!own_hill.present || own_field.empty()) return;
    const int32_t width = static_cast<int32_t>(grid.width());
    std::vector<const std::vector<int32_t>*> foes;                                       // the cost fields of the enemies' hills, with what an enemy pays to reach the own queue row
    std::vector<int32_t> foe_home;
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        const TeamRow& row = v.rows()[t];
        if (t == c.seat || !row.present || row.dropped || (v.ally() < sim::MAX_PLAYERS && t == v.ally()) || !c.map.hill(t).present || !tactics_.memory.plays(t)) continue;      // (an enemy that has not moved yet comes nowhere)
        const std::vector<int32_t>& field = c.map.cost_field_of(t);
        if (field.empty()) continue;
        int32_t to_home = -1;                                                            // the enemy's walk to the ring round the gate (the queue row itself is the owner's) plus the own walk from the queue row to it
        for (const sim::TileCoord& r : SabotageTask::ring_of(own_hill)) {
            if (!grid.in_bounds(r)) continue;
            const size_t ri = static_cast<size_t>(r.y) * static_cast<size_t>(width) + static_cast<size_t>(r.x);
            if (own_field[ri] < 0 || field[ri] < 0) continue;
            if (to_home < 0 || own_field[ri] + field[ri] < to_home) to_home = own_field[ri] + field[ri];
        }
        if (to_home < 0) continue;
        foes.push_back(&field);
        foe_home.push_back(to_home);
    }
    if (foes.empty()) return;
    uint32_t standing = 0;                                                               // the mines that stand, or are being laid, round the hill
    for (const BombView& b : v.bombs()) standing += b.owner == c.seat && b.tile.chebyshev_dist(own_hill.origin) <= kHomeFar ? 1u : 0u;
    for (const auto& j : jobs_) standing += j.second.tile.chebyshev_dist(own_hill.origin) <= kHomeFar ? 1u : 0u;
    if (standing >= eff_mine_home) return;
    const auto walkable = [&](sim::TileCoord t) {
        return grid.in_bounds(t) && own_field[static_cast<size_t>(t.y) * static_cast<size_t>(width) + static_cast<size_t>(t.x)] >= 0;
    };
    std::vector<Target> here;
    for (int32_t dy = -kHomeFar; dy <= kHomeFar; ++dy) {
        for (int32_t dx = -kHomeFar; dx <= kHomeFar; ++dx) {
            const sim::TileCoord t{own_hill.origin.x + dx, own_hill.origin.y + dy};
            const int32_t ring = t.chebyshev_dist(own_hill.origin);
            if (ring < kHomeNear || ring > kHomeFar || !grid.in_bounds(t)) continue;
            if (!grid.get_cell(t).can_place_bomb() || v.powerup_at(t) != nullptr || occupied(v, t)) continue;
            if (plan.r5_tactics && traps_approach(v, c.seat, t)) continue;
            const auto cl = cool_.find(key_of(t));
            if (cl != cool_.end() && cl->second > now) continue;
            const size_t idx = static_cast<size_t>(t.y) * static_cast<size_t>(width) + static_cast<size_t>(t.x);
            if (own_field[idx] < 0) continue;
            int32_t lane = -1;                                                           // how far off the enemy's shortest way to the hill the tile lies (cost units); -1: no enemy comes this way
            for (size_t i = 0; i < foes.size(); ++i) {
                const int32_t f = (*foes[i])[idx];
                if (f < 0) continue;
                const int32_t off = f + own_field[idx] - foe_home[i];
                if (off <= kHomeLaneSlack && (lane < 0 || off < lane)) lane = std::max(off, 0);
            }
            if (lane < 0) continue;
            int32_t open = 0;
            for (int32_t ny = -1; ny <= 1; ++ny) {
                for (int32_t nx = -1; nx <= 1; ++nx) open += (nx != 0 || ny != 0) && walkable(sim::TileCoord{t.x + nx, t.y + ny}) ? 1 : 0;
            }
            if (open < 7) continue;
            bool by_pile = false;
            bool on_route = false;
            for (const PileView& p : v.piles()) {
                const PileInfo* info = c.map.pile(p.index);
                if (info == nullptr) continue;
                for (const sim::TileCoord& q : info->cells) by_pile = by_pile || q.chebyshev_dist(t) <= 2;
                // (plan.mine_home_off_route) nor on the way of the bot's own carriers to a pile: own bombs block their walks, and on a map whose food lies between the hills that way is also the
                // enemy's lane to the gate, where every bot of a room laid its field and all of them lost 17 percent of their food on TREASURE. The way is estimated: the walk to the tile plus
                // twenty cost units a tile of the straight rest of it costs no more than the walk to the pile and a little
                if (plan.mine_home_off_route && !by_pile && !on_route && p.remaining >= plan.mine_min_units && info->approach[c.seat].reachable() && !info->cells.empty()) {
                    int32_t near = 1 << 20;
                    for (const sim::TileCoord& q : info->cells) near = std::min(near, q.chebyshev_dist(t));
                    on_route = own_field[idx] + 20 * near <= info->approach[c.seat].cost + kRouteSlack;
                }
                if (by_pile || (on_route && !plan.home_on_route)) break;                          // (the tile is turned down whatever the other piles say)
            }
            // A depleted pile drops out of the HUD list while carriers are
            // still leaving it. Preserve the visible map's pile clearances.
            if (plan.r5_tactics && plan.home_on_route && !by_pile) {
                for (uint32_t i = 0; const auto* pile = c.map.pile(i); ++i) {
                    for (const auto cell : pile->cells) by_pile = by_pile || cell.chebyshev_dist(t) <= 2;
                    if (by_pile) break;
                }
            }
            if (emergency_sealed) on_route = false;
            if (by_pile || (on_route && !(plan.home_on_route && lane <= plan.home_route_lane))) continue;      // (plan.home_on_route: the way of the carriers is open to a mine where the enemy's shortest way runs)
            bool crowded = false;
            for (const BombView& b : v.bombs()) crowded = crowded || b.tile.chebyshev_dist(t) < static_cast<int32_t>(plan.mine_home_apart);
            for (const auto& j : jobs_) crowded = crowded || j.second.tile.chebyshev_dist(t) < static_cast<int32_t>(plan.mine_home_apart);
            if (crowded) continue;
            here.push_back(Target{t, 100 - lane - 12 * std::abs(ring - 7), true});          // on the lane and about seven tiles out first
        }
    }
    std::stable_sort(here.begin(), here.end(), [](const Target& x, const Target& y) { return x.score > y.score; });
    const uint32_t need = eff_mine_home - standing;
    std::vector<Target> chosen;
    for (const Target& t : here) {
        if (chosen.size() >= need) break;
        bool apart = true;
        for (const Target& o : chosen) apart = apart && o.tile.chebyshev_dist(t.tile) >= static_cast<int32_t>(plan.mine_home_apart);
        if (apart) chosen.push_back(t);
    }
    for (const Target& t : chosen) out.push_back(t);
}

// (r4_tactics, Issue #132) Adaptive anti-raid mining: once enemy thefts hit our hill (`raid_pressure >= 1`),
// plant 2..4 mines along enemy approaches to our east thief hole (`own_hill.raid`, rings 3..8), strictly keeping
// `east_tiles`, `ThiefGuardTask` posts, piles, and our own carrier lanes clear.
void MineTask::collect_raid_targets(TaskContext& c, std::vector<Target>& out, bool early) const {
    const BotView& v = c.view;
    const LevelPlan& plan = tactics_.plan;
    const sim::Grid& grid = v.grid();
    const uint64_t now = v.tick();
    if (!early && (!plan.r4_tactics || tactics_.raid_pressure == 0u)) return;
    const HillInfo& own_hill = c.map.hill(c.seat);
    const std::vector<int32_t>& own_field = c.map.cost_field_of(c.seat);
    if (!own_hill.present || own_field.empty()) return;
    const int32_t width = static_cast<int32_t>(grid.width());
    const uint32_t cap = early ? 2u : std::min<uint32_t>(4u, 1u + static_cast<uint32_t>(tactics_.raid_pressure));
    uint32_t standing = 0u;
    for (const BombView& b : v.bombs()) {
        if (b.owner == c.seat && b.tile.chebyshev_dist(own_hill.raid) <= 8) ++standing;
    }
    for (const auto& j : jobs_) {
        if (j.second.raid || j.second.tile.chebyshev_dist(own_hill.raid) <= 8) ++standing;
    }
    if (standing >= cap) return;

    std::vector<const std::vector<int32_t>*> foes;
    std::vector<int32_t> foe_to_raid;
    const auto east = east_tiles(own_hill);
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        const TeamRow& row = v.rows()[t];
        if (t == c.seat || !row.present || row.dropped || (v.ally() < sim::MAX_PLAYERS && t == v.ally()) || !c.map.hill(t).present || !tactics_.memory.plays(t)) continue;
        const std::vector<int32_t>& field = c.map.cost_field_of(t);
        if (field.empty()) continue;
        int32_t best_cost = -1;
        for (const sim::TileCoord& e : east) {
            if (!grid.in_bounds(e)) continue;
            const size_t ei = static_cast<size_t>(e.y) * static_cast<size_t>(width) + static_cast<size_t>(e.x);
            if (own_field[ei] < 0 || field[ei] < 0) continue;
            if (best_cost < 0 || own_field[ei] + field[ei] < best_cost) best_cost = own_field[ei] + field[ei];
        }
        if (best_cost < 0) continue;
        foes.push_back(&field);
        foe_to_raid.push_back(best_cost);
    }
    if (foes.empty()) return;

    const auto walkable = [&](sim::TileCoord t) {
        return grid.in_bounds(t) && own_field[static_cast<size_t>(t.y) * static_cast<size_t>(width) + static_cast<size_t>(t.x)] >= 0;
    };
    const int32_t apart_min = static_cast<int32_t>(std::max<uint32_t>(plan.mine_home_apart, 2u));
    std::vector<Target> here;
    std::vector<Target> fallback;
    for (int32_t dy = -8; dy <= 8; ++dy) {
        for (int32_t dx = -8; dx <= 8; ++dx) {
            const sim::TileCoord t{own_hill.raid.x + dx, own_hill.raid.y + dy};
            const int32_t ring = t.chebyshev_dist(own_hill.raid);
            if (ring < 3 || ring > 8 || !grid.in_bounds(t)) continue;
            if (!grid.get_cell(t).can_place_bomb() || v.powerup_at(t) != nullptr || occupied(v, t)) continue;
            if (plan.r5_tactics && traps_approach(v, c.seat, t)) continue;
            const auto cl = cool_.find(key_of(t));
            if (cl != cool_.end() && cl->second > now) continue;
            // Never mine east_tiles (reserved for walls & blockers) or ThiefGuardTask guard posts (+/-1 tile).
            bool reserved = false;
            for (const sim::TileCoord& e : east) reserved = reserved || (e == t);
            for (size_t n = 0; n < 5 && !reserved; ++n) {
                if (ThiefGuardTask::post_of(own_hill, n).chebyshev_dist(t) <= 1) reserved = true;
            }
            if (reserved) continue;
            const size_t idx = static_cast<size_t>(t.y) * static_cast<size_t>(width) + static_cast<size_t>(t.x);
            if (own_field[idx] < 0) continue;
            int32_t lane = -1;
            for (size_t i = 0; i < foes.size(); ++i) {
                const int32_t f = (*foes[i])[idx];
                if (f < 0) continue;
                const int32_t off = f + own_field[idx] - foe_to_raid[i];
                if (off <= kHomeLaneSlack + (early ? 240 : 40) && (lane < 0 || off < lane)) lane = std::max(off, 0);
            }
            if (lane < 0) continue;
            int32_t open = 0;
            for (int32_t ny = -1; ny <= 1; ++ny) {
                for (int32_t nx = -1; nx <= 1; ++nx) open += (nx != 0 || ny != 0) && walkable(sim::TileCoord{t.x + nx, t.y + ny}) ? 1 : 0;
            }
            if (open < (early ? 5 : 7)) continue;
            bool by_pile = false;
            bool on_route = false;
            for (const PileView& p : v.piles()) {
                const PileInfo* info = c.map.pile(p.index);
                if (info == nullptr) continue;
                for (const sim::TileCoord& q : info->cells) by_pile = by_pile || q.chebyshev_dist(t) <= 2;
                if (!by_pile && !on_route && p.remaining >= plan.mine_min_units && info->approach[c.seat].reachable() && !info->cells.empty()) {
                    int32_t near = 1 << 20;
                    for (const sim::TileCoord& q : info->cells) near = std::min(near, q.chebyshev_dist(t));
                    on_route = own_field[idx] + 20 * near <= info->approach[c.seat].cost + kRouteSlack;
                }
                if (by_pile || (!early && on_route)) break;
            }
            if (by_pile || (!early && on_route)) continue;
            if (early) {
                // The cost bound above includes broad detours to distant piles.
                // Keep actual traffic and both ends of the delivery lane clear.
                const auto gate = own_hill.entrance;
                if (t.chebyshev_dist(gate) <= 2 || t.chebyshev_dist(own_hill.queue) <= 2) continue;
                bool traffic = false;
                for (const auto& a : v.mine()) {
                    if (!a.holding && !a.carried_points) continue;
                    if (a.tile.chebyshev_dist(t) + t.chebyshev_dist(gate) <= a.tile.chebyshev_dist(gate) + 1) traffic = true;
                }
                if (traffic) continue;
            }
            bool crowded = false;
            for (const BombView& b : v.bombs()) crowded = crowded || b.tile.chebyshev_dist(t) < apart_min;
            for (const auto& j : jobs_) crowded = crowded || j.second.tile.chebyshev_dist(t) < apart_min;
            if (crowded) continue;
            Target tgt;
            tgt.tile = t;
            tgt.score = 100 - lane - 6 * std::abs(ring - 5);
            // Early, prefer open ground with room for traffic on both sides.
            // With eight minutes or less, cover the direct east approach.
            if (early) tgt.score += v.ticks_left() > 9600u ? 20 * open :
                30 * (t.x - own_hill.raid.x) - 20 * std::abs(t.y - own_hill.raid.y);
            tgt.home = true;
            tgt.raid = true;
            if (on_route || open < 7) fallback.push_back(tgt);
            else here.push_back(tgt);
        }
    }
    if (here.empty()) here.swap(fallback);
    std::stable_sort(here.begin(), here.end(), [](const Target& x, const Target& y) { return x.score > y.score; });
    const uint32_t need = cap - standing;
    std::vector<Target> chosen;
    for (const Target& t : here) {
        if (chosen.size() >= need) break;
        bool apart = true;
        for (const Target& o : chosen) apart = apart && o.tile.chebyshev_dist(t.tile) >= apart_min;
        if (apart) chosen.push_back(t);
    }
    for (const Target& t : chosen) out.push_back(t);
}

bool home_mine_turn(const LevelPlan& plan, uint32_t home_laid, uint32_t other_laid) noexcept {
    return plan.home_first && plan.mine_home > 0 && home_laid < std::min<uint32_t>(plan.mine_home, other_laid / 2u + 2u);
}

void MineTask::step(TaskContext& c) {
    const BotView& v = c.view;
    const uint64_t now = v.tick();
    const LevelPlan& plan = tactics_.plan;
    for (auto it = cool_.begin(); it != cool_.end();) it = it->second <= now ? cool_.erase(it) : std::next(it);
    std::set<int64_t> mines;                                                             // the bot's own mines now; one that was there at the last look and is not any more went off or was defused
    for (const BombView& b : v.bombs()) {
        if (b.owner == c.seat) mines.insert(key_of(b.tile));
    }
    for (const int64_t k : known_) {
        if (mines.count(k) == 0) {
            ++gone_;
            const bool was_raid = known_raid_.erase(k) != 0;
            cool_[k] = now + (was_raid ? uint64_t{60} : static_cast<uint64_t>(plan.mine_replant_ticks));
        }
    }
    known_ = mines;
    for (const uint32_t ant : c.ledger.ants_of(id())) {
        if (jobs_.count(ant) == 0) c.ledger.release(ant, id());
    }
    bool have_fire = false;
    for (const AntView& a : v.mine()) {
        if (a.type == sim::AntType::Fire) { have_fire = true; break; }
    }
    const bool emergency_sealed = plan.r3_tactics && tactics_.sealed_in && !have_fire;
    const uint32_t eff_mine_home = emergency_sealed ? std::max<uint32_t>(plan.mine_home, 3u) : plan.mine_home;
    const auto& home = c.map.hill(c.seat);
    // Leave custom home-only schedules alone. In mixed plans, protect home before going abroad.
    const bool mixed = plan.mine_gate || (plan.behind_war && plan.behind_mine_gate) || (plan.mine_per_pile && plan.mine_home_after);
    size_t active_enemies = 0;
    if (plan.r5_tactics && mixed && !tactics_.gone) {
        for (uint8_t team = 0; team < sim::MAX_PLAYERS; ++team) {
            const auto& row = v.rows()[team];
            if (team != c.seat && team != v.ally() && row.present && !row.dropped) ++active_enemies;
        }
    }
    const bool defend_first = active_enemies == 1 && std::any_of(v.piles().begin(), v.piles().end(), [&](const auto& p) {
        const auto* info = c.map.pile(p.index);
        return p.remaining && info && info->approach[c.seat].reachable();
    });
    const bool early = plan.r5_tactics && home.present && plan.mine_home > 0u && mixed && v.ticks_left() > 1200u &&
        std::any_of(v.mine().begin(), v.mine().end(), [](const AntView& a) { return a.type == sim::AntType::Bomber && a.hp >= 5; }) &&
        defensive_count(v, home) < (defend_first ? 2u : 4u);
    const bool raid_mine_on = plan.r4_tactics && tactics_.raid_pressure >= 1u;
    const bool on = (plan.mine_per_pile > 0 || plan.mine_gate > 0 || plan.behind_mine_gate > 0 || eff_mine_home > 0 || raid_mine_on) && v.has_grid() && (early || !tactics_.guard_stance) && v.ticks_left() > 300;
    for (auto it = jobs_.begin(); it != jobs_.end();) {                                  // the jobs under way
        const Job& j = it->second;
        const AntView* a = find_ant(v.mine(), it->first);
        bool over = false;
        if (a == nullptr || c.ledger.owner(it->first) != id() || !on) {
            over = true;
        } else if (plan.r5_tactics && !mines.count(key_of(j.tile)) &&
                   ((tactics_.base_fire_in && !j.home && !j.raid && a->state == sim::UnitState::Walking) ||
                    ((a->state == sim::UnitState::Walking || a->idle()) &&
                     ((a->tile.chebyshev_dist(j.tile) <= 6 && cast_threatened(v, *a, j.tile)) ||
                      (!j.home && !j.raid && exposed_mine(c, tactics_, j.tile, a)))))) {
            tactics_.retreat_requests.push_back(a->id);
            mine_after_[a->id] = now + (j.home || j.raid ? 160u : 400u);
            // In the alternating schedule a failed pile trip also blocks
            // the next home mine. Skip this approach on the next rotation.
            if (!j.home && !j.raid) for (int dy = -6; dy <= 6; ++dy) for (int dx = -6; dx <= 6; ++dx) {
                const sim::TileCoord nearby{j.tile.x + dx, j.tile.y + dy};
                if (v.grid().in_bounds(nearby)) cool_[key_of(nearby)] = now + 1800u;
            }
            if (home.present) c.orders.move({a->id}, home.queue, Priority::Urgent);
            over = true;
        } else if (mines.count(key_of(j.tile)) != 0) {
            ++planted_;
            home_planted_ += j.home ? 1u : 0u;
            raid_planted_ += j.raid ? 1u : 0u;
            island_planted_ += j.island ? 1u : 0u;
            if (j.raid) known_raid_.insert(key_of(j.tile));
            over = true;
        } else if (j.sent != kPending && ((now >= j.sent + 200u && a->idle()) || now >= j.sent + 700u)) {
            cool_[key_of(j.tile)] = now + 300u;                                          // it did not get there (or did nothing): the tile is left alone for a while
            ++failures_;
            over = true;
        } else if (j.sent == kPending && now > j.decided + 200u) {
            over = true;
        }
        if (over) {
            if (c.ledger.owner(it->first) == id()) c.ledger.release(it->first, id());
            it = jobs_.erase(it);
        } else {
            ++it;
        }
    }
    const bool behind_free = plan.behind_war && tactics_.standing.war >= 1 && tactics_.standing.war >= plan.behind_free_tier;      // (a bot far behind lays mines with ants that have work: it will not out-eat the leader)
    const bool sealed_home = emergency_sealed && eff_mine_home > 0;
    const bool free_to_mine = !plan.war_free_only || tactics_.surplus > 0 || behind_free || behind_mining() || sealed_home || raid_mine_on;
    if (now < cast_after_ || !on || (!early && !free_to_mine && !(eff_mine_home > 0 && now >= plan.mine_home_after))) return;
    const bool low_ant_guard = plan.score_discipline && v.game_mode() == sim::GameMode::HighestScore && v.mine().size() <= 2 && tactics_.memory.last_loss() != 0 && !tactics_.gone && !tactics_.no_work;
    if (low_ant_guard && !sealed_home && !early) return;
    std::vector<Target> targets;
    const bool home_turn = sealed_home || home_mine_turn(plan, home_planted_, planted_ - home_planted_);   // (plan.home_first: a home mine before a pile mine while fewer have been laid than the pile mines earn)
    if (early && !sealed_home && (!defend_first || home_planted_ < 2u)) {
        // The shortest approach can overlap every carrier route. Look farther
        // to either side before giving up, keeping the same route exclusions.
        collect_raid_targets(c, targets, true);
        if (targets.empty()) collect_home_targets(c, targets, true);
    }
    // In a duel with food to bank, free the Bomber for deliveries after
    // covering the hole. Extra minefields cost a whole harvester.
    if (defend_first && !sealed_home && targets.empty()) return;
    if (sealed_home) collect_home_targets(c, targets);
    if (targets.empty() && raid_mine_on) collect_raid_targets(c, targets);
    if (targets.empty() && home_turn && !sealed_home) collect_home_targets(c, targets);
    if (!low_ant_guard && !tactics_.base_fire_in) {
        if (targets.empty() && free_to_mine) collect_pile_targets(c, targets);
        if (targets.empty() && free_to_mine) collect_island_targets(c, targets);
        if (targets.empty() && !home_turn) collect_home_targets(c, targets);
        if (targets.empty() && free_to_mine) collect_gate_targets(c, targets);
    }
    if (targets.empty()) return;
    std::stable_sort(targets.begin(), targets.end(), [](const Target& x, const Target& y) { return x.score > y.score; });
    for (size_t i = 0; i < targets.size() && i < 3; ++i) {                               // one new job at a look
        const sim::TileCoord tile = targets[i].tile;
        const AntView* actor = nullptr;
        int32_t actor_d = 0;
        for (const AntView& a : v.mine()) {
            if (a.type != sim::AntType::Bomber || a.hp < 5 || a.holding || a.carried_points > 0 || !standard_detail::orderable_now(a, plan.r3_tactics || plan.r5_tactics) || jobs_.count(a.id) != 0) continue;
            if (plan.r5_tactics && now < mine_after_[a.id]) continue;
            // Home-only plans never send a Bomber across the map. Adjacent hills on
            // compact maps can put the entire defensive lane inside the attack radius.
            if ((!targets[i].home || mixed) && exposed_mine(c, tactics_, tile, &a)) continue;
            if (targets[i].comp >= 0 && c.map.ant_component(c.seat, a.tile) != targets[i].comp) continue;      // (a mine on an island is laid by a Bomber that stands on it)
            if (plan.island_mine_reach && targets[i].comp < 0) {                         // (plan.island_mine_reach: nor is a mine on another island's ground laid by a Bomber that cannot walk there)
                const int32_t here = c.map.ant_component(c.seat, a.tile);
                const int32_t there = c.map.component(c.seat, tile);
                if (here >= 0 && there >= 0 && here != there) continue;
            }
            const TaskId owner = c.ledger.owner(a.id);
            if (owner != kNoTask && owner != id() && c.ledger.rank(owner) > 1) continue;                  // (only an ant of the economy: the Bombers of the expedition, the power-up trips and the walls are theirs)
            const int32_t d = a.tile.chebyshev_dist(tile);
            if (plan.r5_tactics && d == 1 && traps_tile(v, c.seat, tile, a.tile)) continue;
            if (plan.r5_tactics ? cast_threatened(v, a, tile) : plan.r3_tactics && standard_detail::cast_threatened(v, c.map, a, tile)) {
                if (plan.r5_tactics) cool_[key_of(tile)] = now + 24u;
                continue;
            }
            if (actor == nullptr || d < actor_d) {
                actor = &a;
                actor_d = d;
            }
        }
        if (actor == nullptr) {
            if (plan.r5_tactics) continue;
            return;
        }                                                    // no Bomber is free
        sim::Command probe;
        probe.type = sim::CommandType::GroupSpecial;
        probe.tile_x = static_cast<int16_t>(tile.x);
        probe.tile_y = static_cast<int16_t>(tile.y);
        probe.ants = {actor->id};
        if (v.predict_ack(probe) == 0) {
            cool_[key_of(tile)] = now + 100u;
            continue;
        }
        if (!c.ledger.take(actor->id, id())) continue;
        c.orders.special(actor->id, tile, Priority::Normal);
        Job j;
        j.tile = tile;
        j.decided = now;
        j.home = targets[i].home;
        j.island = targets[i].comp >= 0;
        j.raid = targets[i].raid;
        jobs_[actor->id] = j;
        return;
    }
}

}  // namespace ants::ai
