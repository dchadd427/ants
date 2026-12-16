#include "ants_ai/trade_evaluator.hpp"
#include "ants_ai/contact_eta.hpp"
#include "ants_ai/standard_tasks.hpp"
#include "standard_tasks_shared.hpp"

#include <algorithm>
#include <iterator>

#include "ants_ai/island_info.hpp"
#include "ants_ai/standard_bot.hpp"
#include "ants_sim/movement_tables.hpp"

namespace ants::ai {

using standard_detail::find_ant;
using standard_detail::kMinFightHp;

namespace {

constexpr uint8_t kKeepFightHp = 3;           // ... and one that has fewer than this leaves a fight it is in
constexpr int32_t kThiefRadius = 16;          // an enemy Thief this close to the own raid tile is on its way (or standing in front of the hole)
constexpr uint64_t kShunTicks = 900;          // an enemy ant that no order reached is left alone this long (45 s)
constexpr uint64_t kBlowTicks = 6;            // an attack order is one blow: an ant that is idle this long after the order LEFT has done it (or cannot)
constexpr uint64_t kCantGoWindow = 24;        // an attack that shows "can't go" within this many ticks of leaving was refused by the path finder
constexpr int32_t kInClipDistance = 2;        // plan.hit_in_clip: an ant at least this many tiles (Chebyshev) from a target that is in its hit clip may be ordered at it (its walk takes 17 ticks or more; the clip is 21 to 26)
constexpr uint64_t kIntruderBound = 1200;     // the fight of an intruder lasts this long at the most (it ends sooner when the intruder has left the base: in_base)
constexpr uint64_t kIntruderGather = 60;      // the odds of the fight of an intruder are weighed once its force has gathered (the level's defenders), or this long after it began
constexpr int32_t kIntruderNear = 3;          // ... against the enemy ants within this many tiles of the intruder, the intruder too
constexpr uint64_t kIntruderOddsPercent = 50; // ... and called off when the force has less than this share of their strength (one ant against two: a quarter)
constexpr uint64_t kIntruderShun = 300;       // an intruder whose fight was called off on the odds is left alone this long (15 s)
constexpr uint8_t kIntruderFinishHp = 2;      // ... unless it has this many hit points or fewer and the ants round it do not outweigh the force by those odds: then it is finished

}  // namespace

// ---- FightTask ------------------------------------------------------------------------------------------------------------------------------------------

namespace {

// How many tiles of the ring round the own gate burn (SabotageTask::ring_of: eight tiles; the queue row inside is shut off when they all do)
size_t ring_walls_lit(const BotView& v, const HillInfo& hill) {
    size_t n = 0;
    for (const sim::TileCoord& t : SabotageTask::ring_of(hill)) n += v.grid().in_bounds(t) && v.grid().has_fire_at(t) ? 1u : 0u;
    return n;
}

// The ring is lit so far that the carriers cannot bank (or the ants inside cannot leave): an ant that stands still holding food earns nothing while it waits, so it may strike (it keeps its food)
constexpr size_t kShutRingWalls = 5;

// A fire hunt recruits the ants that stand within this many tiles of its target
constexpr int32_t kFireHuntReach = 20;

// An ant of the stand batch's hunt of a Fire Ant that fires the own gate in (plan.fire_draft): any type that takes orders and is healthy; with food only a carrier that stands still while the ring is
// shut (it cannot bank anyway). `shut` is that state
bool draft_ant(const BotView& v, const AntView& a, bool accept_stun, bool shut) {
    if (!standard_detail::orderable_now(a, accept_stun) || a.hp < kMinFightHp || v.powerup_at(a.tile) != nullptr) return false;
    if (a.holding || a.carried_points > 0) return shut && a.idle();
    return true;
}

// The Fire Ant that the duel leaves alone: the one that keeps the walls of the thief hole while a thief threatens (0: none).
// Released to fight if a non-walking enemy Fire Ant is already within 2 tiles of the keeper itself (Issue #52).
uint32_t duel_spare_of(const Tactics& t, const BotView& v) noexcept {
    if (t.base_fire_in) return 0u;
    if (t.plan.fire_duel_walls || !t.wall_demand || t.wall_keeper == 0u) return 0u;
    if (t.plan.score_discipline) {
        const AntView* keeper = find_ant(v.mine(), t.wall_keeper);
        if (keeper != nullptr) {
            for (const AntView& e : v.others()) {
                if (v.ally() < sim::MAX_PLAYERS && e.team == v.ally()) continue;
                if (e.type == sim::AntType::Fire && e.state != sim::UnitState::Walking && e.tile.chebyshev_dist(keeper->tile) <= 2) return 0u;
            }
        }
    }
    return t.wall_keeper;
}

}  // namespace

bool FightTask::shunned(uint32_t enemy, uint64_t tick) const noexcept {
    const auto it = shunned_.find(enemy);
    return it != shunned_.end() && it->second > tick;
}

std::vector<uint32_t> FightTask::defenders_of(uint32_t enemy) const {
    std::vector<uint32_t> out;
    const auto it = fights_.find(enemy);
    if (it != fights_.end()) {
        for (const auto& d : it->second.defenders) out.push_back(d.first);
    }
    return out;
}

void FightTask::on_command(const sim::Command& command, Bot::Fate fate, uint64_t tick) {
    const bool move = command.type == sim::CommandType::GroupMove;
    if (command.type != sim::CommandType::GroupAttack && !(move && tactics_.plan.r5_tactics)) return;
    for (auto& f : fights_) {
        for (const uint32_t ant : command.ants) {
            const auto it = f.second.defenders.find(ant);
            if (it == f.second.defenders.end() || it->second.sent != kPending) continue;
            if (tactics_.plan.r5_tactics && (it->second.staging != move ||
                it->second.clicked != sim::TileCoord{command.tile_x, command.tile_y})) continue;
            if (fate == Bot::Fate::Sent) it->second.sent = tick;                 // the clock of this blow starts when the order LEFT
            else it->second.ordered = false;                                     // it never left: the ant is ordered again at the next look
        }
    }
}

void FightTask::unreachable(const sim::Command& command) {
    if (command.type != sim::CommandType::GroupAttack) return;
    for (auto& f : fights_) {
        for (const uint32_t ant : command.ants) {
            if (f.second.defenders.count(ant) != 0) f.second.dead_end = true;
        }
    }
}

void FightTask::start_fights(TaskContext& c) {
    const BotView& v = c.view;
    const uint64_t now = v.tick();
    const LevelPlan& plan = tactics_.plan;
    for (auto it = tactics_.strikers.begin(); it != tactics_.strikers.end();) {
        it = now > it->second + 120u ? tactics_.strikers.erase(it) : std::next(it);
    }
    if (plan.score_discipline) {
        for (const Hit& h : tactics_.memory.hits()) {
            const AntView* best = nullptr;
            int32_t best_d = 0;
            for (const AntView& e : v.others()) {
                const int32_t d = e.tile.chebyshev_dist(h.tile);
                if (d > 2 || (v.ally() < sim::MAX_PLAYERS && e.team == v.ally())) continue;
                if (best == nullptr || d < best_d) {
                    best = &e;
                    best_d = d;
                }
            }
            if (best != nullptr) tactics_.strikers[best->id] = now;
        }
    }
    const bool at_reserve = v.mine().size() <= tactics_.reserve_of(v);
    if (at_reserve && !plan.r3_tactics) return;                 // the last ants stay out of every fight (a wipe-out forces a hatch of 200 points, or ends the team)
    // a blow: the attacker is the enemy ant that can be attacked and stands nearest to the place of the blow (within two tiles)
    for (const Hit& h : tactics_.memory.hits()) {
        const AntView* best = nullptr;
        int32_t best_d = 0;
        for (const AntView& e : v.others()) {
            const int32_t d = e.tile.chebyshev_dist(h.tile);
            if (d > 2 || !attackable(v, e) || shunned(e.id, now)) continue;
            // the nearest; with the hit points on the view the one that dies soonest (the fewest blows), the nearest of those
            const int32_t key = plan.health_aware ? static_cast<int32_t>(blows_to_kill(e.hp, 1)) * 4 + d : d;
            if (best == nullptr || key < best_d) {                               // (v.others() is by id, so the lower id wins a tie)
                best = &e;
                best_d = key;
            }
        }
        if (best == nullptr) continue;
        // (r3_tactics) When at the last-ant reserve (<= 2 ants), still allow anti-water sidestep escape for any ant,
        // and in-place self-defence for typed non-Worker ants (e.g. Fire/Combat/Bomber) so a lone Fire Ant never stands passively getting punched.
        if (at_reserve) {
            const AntView* victim = find_ant(v.mine(), h.ant);
            if (plan.r5_tactics && victim && victim->hp <= 2 && v.hill_enterable() && home_distance(v, *victim, c.map.hill(c.seat)) < kNoContact) continue;
            if (victim == nullptr || victim->holding || victim->carried_points > 0 || victim->hp < 2u || v.powerup_at(victim->tile) != nullptr) continue;
            const bool water_risk = standard_detail::water_push_danger(v, *victim, *best);
            const Strength nearby = enemy_strength(v, victim->tile, 2, 0u, 3u, &tactics_.strikers, now);
            const bool outmatched = nearby.n >= 2u || (best->type == sim::AntType::Combat && victim->type != sim::AntType::Combat) ||
                                    (victim->hp <= 3u && best->hp > victim->hp);
            if (water_risk || outmatched) {
                tactics_.retreat_requests.push_back(victim->id);
                tactics_.retreat_threats[victim->id] = best->tile;
                continue;
            }
            if (!plan.idle_hunt && victim->type == sim::AntType::Worker) continue;
            const auto it = fights_.find(best->id);
            if (it != fights_.end()) {
                it->second.last_alarm = now;
                it->second.victims.push_back(h.ant);
                continue;
            }
            Fight f;
            f.target = best->id;
            f.anchor = victim->tile;
            f.started = now;
            f.last_alarm = now;
            f.self_defence = true;
            f.victims.push_back(h.ant);
            fights_.emplace(best->id, std::move(f));
            ++fights_started_;
            continue;
        }
        // (r3_tactics) If a struck non-Swimmer ant is being pushed toward water without adjacent backup, sidestep away from water immediately.
        if (plan.r3_tactics) {
            const AntView* victim = find_ant(v.mine(), h.ant);
            if (victim != nullptr && !victim->holding && victim->carried_points == 0 && standard_detail::water_push_danger(v, *victim, *best)) {
                size_t close_mates = 0;
                for (const AntView& m : v.mine()) {
                    if (m.id != victim->id && !m.holding && m.hp >= kMinFightHp && m.tile.chebyshev_dist(victim->tile) <= 2) ++close_mates;
                }
                if (close_mates == 0) {
                    tactics_.retreat_requests.push_back(victim->id);
                    tactics_.retreat_threats[victim->id] = best->tile;
                    continue;
                }
            }
        }
        // Under score_discipline && idle_swap, if an isolated own ant is struck inside the attacker's base, disengage it via RetreatTask instead of opening a losing defence fight there.
        if (plan.score_discipline && plan.idle_swap && best->team < sim::MAX_PLAYERS && c.map.hill(best->team).present && in_base(c.map.hill(best->team), h.tile)) {
            const AntView* victim = find_ant(v.mine(), h.ant);
            if (victim != nullptr && victim->type != sim::AntType::Thief && !victim->holding && victim->carried_points == 0) {
                size_t backup = 0;
                for (const AntView& m : v.mine()) {
                    if (m.id != victim->id && !m.holding && m.carried_points == 0 && m.hp >= kMinFightHp && m.tile.chebyshev_dist(victim->tile) <= 4) ++backup;
                }
                if (backup == 0) {
                    tactics_.retreat_requests.push_back(victim->id);
                    tactics_.retreat_threats[victim->id] = best->tile;
                    continue;
                }
            }
        }
        const auto it = fights_.find(best->id);
        if (it != fights_.end()) {
            it->second.last_alarm = now;
            if (plan.victim_answers && !it->second.offence && !it->second.fire && !it->second.thief) it->second.victims.push_back(h.ant);   // (only a fight that answers a blow takes defenders)
            continue;
        }
        Fight f;
        f.target = best->id;
        f.anchor = h.tile;
        f.started = now;
        f.last_alarm = now;
        if (best->team < sim::MAX_PLAYERS && c.map.hill(best->team).present) f.prev_target_hill_d = best->tile.chebyshev_dist(c.map.hill(best->team).entrance);
        if (plan.victim_answers) f.victims.push_back(h.ant);
        fights_.emplace(best->id, std::move(f));
        ++fights_started_;
    }
    if (at_reserve) return;
    // a blow on an ant of the ally: answered by the ants that are near it (nobody walks across the map)
    if (plan.ally_help) {
        for (const sim::TileCoord& tile : tactics_.memory.ally_hits()) {
            const AntView* best = nullptr;
            int32_t best_d = 0;
            for (const AntView& e : v.others()) {
                const int32_t d = e.tile.chebyshev_dist(tile);
                if (d > 2 || !attackable(v, e) || shunned(e.id, now)) continue;
                if (best == nullptr || d < best_d) {
                    best = &e;
                    best_d = d;
                }
            }
            if (best == nullptr) continue;
            const auto it = fights_.find(best->id);
            if (it != fights_.end()) {
                it->second.last_alarm = now;
                continue;
            }
            bool near = false;
            for (const AntView& a : v.mine()) {
                if (can_fight(v, a, plan.r3_tactics || plan.r5_tactics) && a.tile.chebyshev_dist(best->tile) <= plan.ally_help_radius) near = true;
            }
            if (!near) continue;
            Fight f;
            f.target = best->id;
            f.anchor = tile;
            f.started = now;
            f.last_alarm = now;
            f.ally = true;
            fights_.emplace(best->id, std::move(f));
            ++fights_started_;
        }
    }
    // a thief on its way to the own hill (Medium and Hard)
    const HillInfo& hill = c.map.hill(c.seat);
    if (plan.intercepts && hill.present && v.has_grid()) {
        for (const ThiefSighting& t : tactics_.memory.thieves()) {
            if (t.carrying || t.tile.chebyshev_dist(hill.raid) > kThiefRadius) continue;
            const AntView* e = find_ant(v.others(), t.ant);
            // A thief that WALKS to the hill is not chased (measured: the defenders run after a tile that it has left and cross its path without a contact, the raid starts all the
            // same, and the ants are lost to the economy); it is stopped by the walls and hit by the guard. One that STANDS near the hill is a target that cannot run: it waits in
            // front of the walls ("can't go"), or for its next order, and may be attacked
            if (e == nullptr || e->state == sim::UnitState::Walking || !attackable(v, *e) || shunned(e->id, now)) continue;
            const auto it = fights_.find(e->id);
            if (it != fights_.end()) {
                it->second.last_alarm = now;
                it->second.thief = true;
                continue;
            }
            Fight f;
            f.target = e->id;
            f.thief = true;
            f.anchor = hill.origin;
            f.started = now;
            f.last_alarm = now;
            fights_.emplace(e->id, std::move(f));
            ++fights_started_;
        }
    }
}

static bool hole_intruder(const HillInfo& hill, const AntView& e) {
    return (e.type == sim::AntType::Fire || (e.type == sim::AntType::Thief && !e.holding)) &&
           in_base(hill, e.tile) && e.tile.chebyshev_dist(hill.raid) <= 5 && e.tile.x >= hill.origin.x + 3 &&
           e.tile.y >= hill.origin.y + 1;
}

// An intruder (every level, plan.intruder_defence): an enemy ant that lights or puts out fire, plants or defuses a bomb at the own thief hole or the ring round the gate, or a Fire or Bomber Ant that
// stands on one of those tiles (intruder_post). A report from play: the bots answered damage only, so a Fire Ant that put out the walls of the hole or fired the gate in was left alone while the
// keeper lit them again or the counters put them out (docs/BOT_FIGHT.md, "The intruder audit"). Its fight takes the keeper of the walls too when it works at the hole (the one ant that reaches a
// target that stands on fire), and it is not one of the fire hunts (start_fire_defence: one at a time, an odds check): an intruder is always answered. A fire hunt that runs against it becomes its
// fight (this runs after start_fire_defence)
void FightTask::start_intruder_fights(TaskContext& c) {
    const BotView& v = c.view;
    const uint64_t now = v.tick();
    const HillInfo& hill = c.map.hill(c.seat);
    if (!tactics_.plan.intruder_defence || !hill.present || !v.has_grid()) return;
    const bool last = v.mine().size() <= tactics_.reserve_of(v);
    const uint32_t duel_spare = duel_spare_of(tactics_, v);
    for (const AntView& e : v.others()) {
        const bool raid = tactics_.plan.r5_tactics && e.team != v.ally() && hole_intruder(hill, e);
        const bool intercept = tactics_.incoming_raid_squad && e.type == sim::AntType::Thief && !e.holding &&
            e.team != v.ally() && e.tile.chebyshev_dist(hill.raid) <= 14 && attackable(v, e);
        if (last && !raid) continue;
        sim::TileCoord post = intruder_post(v, hill, e);
        if (intercept && post.x < 0) post = e.tile;
        if (raid && post.x < 0) post = hill.raid;
        if (post.x < 0 && tactics_.plan.r3_tactics && tactics_.sealed_in &&
            !(v.ally() < sim::MAX_PLAYERS && e.team == v.ally()) &&
            (e.type == sim::AntType::Fire || e.type == sim::AntType::Thief) &&
            in_base(hill, e.tile)) {
            post = e.tile;
        }
        if (post.x < 0 || shunned(e.id, now)) continue;
        bool at_hole = raid;
        for (const sim::TileCoord& t : east_tiles(hill)) at_hole = at_hole || t == post;
        bool fire_striker = false;                                                // (a target on a fire wall is in reach of an own Fire Ant only; the keeper stays at the hole against a thief unless the intruder is there)
        for (const AntView& a : v.mine()) fire_striker = fire_striker || (a.type == sim::AntType::Fire && (at_hole || a.id != duel_spare) && draft_ant(v, a, tactics_.plan.r3_tactics || tactics_.plan.r5_tactics, false));
        if (!attackable(v, e, fire_striker)) continue;
        const auto it = fights_.find(e.id);
        if (it != fights_.end()) {                                            // a fight of another kind against it becomes the intruder's (its defenders stay)
            Fight& f = it->second;
            if (!f.intruder) ++intruder_fights_;
            f.intruder = true;
            f.fire = f.raider = f.thief = f.offence = f.hunt = f.assault = f.vicinity = f.ally = false;
            f.anchor = post;
            f.last_alarm = now;
            continue;
        }
        Fight f;
        f.target = e.id;
        f.intruder = true;
        f.anchor = post;
        f.started = now;
        f.last_alarm = now;
        fights_.emplace(e.id, std::move(f));
        ++fights_started_;
        ++intruder_fights_;
    }
}

// The defence against being fired in (plan.fire_defence, after a report that the other team just extinguishes all of the fire and does not try to kill the fire ant that is firing them in): while
// fire walls stand on the ring round the own gate the enemy Fire Ant that lights them, an enemy Fire Ant within plan.fire_defence_radius tiles of the own hill, is hunted by the fighters (the
// level's defenders and plan.fire_defence_extra more, a Combat Ant first), a wounded one first; the walls are put out afterwards (WallTask)
void FightTask::start_fire_defence(TaskContext& c) {
    const BotView& v = c.view;
    const uint64_t now = v.tick();
    const LevelPlan& plan = tactics_.plan;
    if ((!plan.fire_defence && !plan.raider_hunt) || !v.has_grid()) return;
    const HillInfo& hill = c.map.hill(c.seat);
    if (!hill.present) return;
    if (v.mine().size() <= tactics_.reserve_of(v)) return;
    const uint32_t duel_spare = duel_spare_of(tactics_, v);
    size_t walls = 0;
    for (const sim::TileCoord& t : SabotageTask::ring_of(hill)) walls += v.grid().in_bounds(t) && v.grid().has_fire_at(t) ? 1u : 0u;
    const bool ring = plan.fire_defence && (walls != 0 || tactics_.base_fire_in);                                              // walls stand on the ring: the Fire Ant that lights them is the target
    // (plan.fire_duel, the stand batch) an own Fire Ant that can strike: the enemy Fire Ant stands on a fire wall, where no other ant's order reaches it, and the Fire Ant's blow throws it off the wall
    std::vector<sim::TileCoord> strikers;                                                            // (where they stand: the hunt recruits within kFireHuntReach tiles of its target only)
    if (plan.fire_duel && ring) {
        for (const AntView& a : v.mine()) {
            if (a.type != sim::AntType::Fire || a.id == duel_spare || !draft_ant(v, a, tactics_.plan.r3_tactics || tactics_.plan.r5_tactics, plan.fire_draft && walls >= kShutRingWalls)) continue;
            const TaskId owner = c.ledger.owner(a.id);
            if (owner == StandardBot::kIslands || owner == StandardBot::kExpedition) continue;
            if (owner == kNoTask || owner == id() || c.ledger.rank(owner) < c.ledger.rank(id())) strikers.push_back(a.tile);
        }
    }
    const auto striker_near = [&](const AntView& e) {
        for (const sim::TileCoord& t : strikers) {
            if (t.chebyshev_dist(e.tile) <= kFireHuntReach) return true;
        }
        return false;
    };
    const bool raid_intercept_on = plan.r4_tactics && tactics_.raid_pressure >= 1u;
    if (!ring && !plan.raider_hunt && !raid_intercept_on) return;
    size_t active_fire = 0;
    bool fire_ant_hunted = false;
    for (const auto& f : fights_) {
        if (!f.second.fire) continue;
        ++active_fire;
        const AntView* t = find_ant(v.others(), f.first);
        fire_ant_hunted = fire_ant_hunted || !f.second.raider || (t != nullptr && t->type == sim::AntType::Fire);
    }
    const bool spare_for_two = v.mine().size() >= plan.fight_reserve + plan.defenders + plan.fire_defence_extra + 2u;
    if (!tactics_.base_fire_in && active_fire >= (plan.smart_counters && ring && walls == 1 && !fire_ant_hunted && spare_for_two ? 2u : 1u)) return;
    // (plan.raider_hunt, the war batch; requested: try to kill their fire ant if they try to come for them) an enemy Fire or Bomber Ant near the own hill, or at a pile the own ants work, whether
    // or not walls stand: the blows stop what it is doing (a hit cancels an ability) and send it home when it is down to one hit point
    const auto near_work = [&](const AntView& e) {
        if (e.tile.chebyshev_dist(hill.origin) <= plan.raider_radius) return true;
        if (!plan.raider_piles) return false;
        for (const PileView& p : v.piles()) {
            if (p.lunchbox || p.anchor.chebyshev_dist(e.tile) > 4) continue;
            for (const AntView& a : v.mine()) {
                if (a.tile.chebyshev_dist(p.anchor) <= 8) return true;
            }
        }
        return false;
    };
    const AntView* best = nullptr;
    int32_t best_key = 0;
    bool best_ring = false;
    bool best_raid_intercept = false;
    const auto is_raid_escort = [&](const AntView& e) -> bool {
        if (!raid_intercept_on || e.type != sim::AntType::Fire) return false;
        const int32_t dr = e.tile.chebyshev_dist(hill.raid);
        if (tactics_.incoming_raid_squad && !e.holding && dr <= 14) return true;
        if (dr > plan.fire_defence_radius + 6) return false;
        const sim::TileCoord prev = tactics_.memory.enemy_fire_before(e.id);
        const bool closing = prev.x < 0 || prev.chebyshev_dist(hill.raid) >= dr;
        if (!closing && dr > plan.fire_defence_radius) return false;
        for (const AntView& o : v.others()) {
            if (o.type == sim::AntType::Thief && o.team == e.team && o.hp > 0 && o.tile.chebyshev_dist(e.tile) <= 5) return true;
        }
        return false;
    };
    for (const AntView& e : v.others()) {
        const bool fire_ant = e.type == sim::AntType::Fire;
        if ((!fire_ant && !(plan.raider_hunt && e.type == sim::AntType::Bomber)) || fights_.count(e.id) != 0 || !attackable(v, e, fire_ant && striker_near(e)) || shunned(e.id, now)) continue;
        if (v.ally() < sim::MAX_PLAYERS && e.team == v.ally()) continue;
        const int32_t d = e.tile.chebyshev_dist(hill.origin);
        const bool ring_target = ring && fire_ant && d <= plan.fire_defence_radius;
        const bool raid_escort = !ring_target && is_raid_escort(e);
        if ((active_fire >= 1 && !ring_target) || (!ring_target && !raid_escort && !(plan.raider_hunt && near_work(e)))) continue;
        // Odds check: avoid letting an enemy Fire Ant bait our fighters into a losing trap
        if (plan.score_discipline && fire_ant) {
            const size_t wanted_fire = plan.defenders + (ring_target ? plan.fire_defence_extra : plan.raider_extra);
            const bool fire_draft_shut = ring_target && plan.fire_draft && walls >= kShutRingWalls;
            std::vector<const AntView*> near_fire;
            for (const AntView& a : v.mine()) {
                const bool fire_striker = ring_target && plan.fire_duel && a.type == sim::AntType::Fire && a.id != duel_spare && draft_ant(v, a, tactics_.plan.r3_tactics || tactics_.plan.r5_tactics, fire_draft_shut);
                if (!(can_fight(v, a, plan.r3_tactics || plan.r5_tactics) || fire_striker || (ring_target && plan.fire_draft && draft_ant(v, a, tactics_.plan.r3_tactics || tactics_.plan.r5_tactics, fire_draft_shut)))) continue;
                if (a.tile.chebyshev_dist(e.tile) > (ring_target && plan.fire_draft && a.type == sim::AntType::Combat ? plan.fire_draft_far : kFireHuntReach + (raid_escort ? 4 : 0))) continue;
                if (plan.reach_fights && !fire_striker && !walk_reaches(c.map, c.seat, a.tile, e.tile)) continue;
                const TaskId owner = c.ledger.owner(a.id);
                if (owner == StandardBot::kIslands || owner == StandardBot::kExpedition) continue;
                if (owner != kNoTask && c.ledger.rank(owner) >= 3 && !(fire_striker && c.ledger.rank(owner) < c.ledger.rank(id()))) continue;
                near_fire.push_back(&a);
            }
            std::stable_sort(near_fire.begin(), near_fire.end(), [&](const AntView* x, const AntView* y) {
                const bool cx = x->type == sim::AntType::Combat;
                const bool cy = y->type == sim::AntType::Combat;
                if (cx != cy) return cx;
                return x->tile.chebyshev_dist(e.tile) < y->tile.chebyshev_dist(e.tile);
            });
            if (near_fire.size() > wanted_fire) near_fire.resize(wanted_fire);
            Strength own_fire;
            for (const AntView* a : near_fire) own_fire.add(a->hp, blow_damage(a->type));
            const Strength theirs_fire = enemy_strength(v, e.tile, plan.skirmish_near, (plan.r5_tactics || raid_escort) ? 0u : e.id, plan.skirmish_enemy_cap, &tactics_.strikers, now, plan.r5_tactics ? &hill : nullptr);
            const uint32_t req_pct = raid_escort ? 100u : 80u;
            if (theirs_fire.n > 0 && own_fire.value() * 100u < theirs_fire.value() * req_pct) continue;
        }
        int32_t key = plan.health_aware ? static_cast<int32_t>(blows_to_kill(e.hp, 1)) * 4 + d : d;
        if (tactics_.base_fire_in && ring_target) {
            if (e.state == sim::UnitState::PlacingFire) key -= 300;
            if (d <= 6) key -= 150;
        }
        if (best == nullptr || key < best_key) {
            best = &e;
            best_key = key;
            best_ring = ring_target;
            best_raid_intercept = raid_escort;
        }
    }
    if (best == nullptr) return;
    Fight f;
    f.target = best->id;
    f.anchor = best_ring ? hill.origin : best_raid_intercept ? hill.raid : best->tile;
    f.started = now;
    f.last_alarm = now;
    f.fire = true;
    f.raider = !best_ring && !best_raid_intercept;
    f.raid_intercept = best_raid_intercept;
    fights_.emplace(best->id, std::move(f));
    ++fights_started_;
    if (best_ring) ++fire_hunts_;
    else ++raider_hunts_;
}

namespace {

// An ant for the assault: one that stands idle with empty hands (nothing to harvest or no way to it; a worker of that kind too, at every tier, and from the pull tier without the surplus that the other
// tiers ask for), and, when the bot is far enough behind (pull), a Combat Ant wherever it is (it is a worker that fights: it harvests between the blows). A worker on its way to a pile or carrying food
// is never taken: it kills nothing above two hit points and the food is what the assault is not for
bool assault_ant(const AntView& a, bool pull, bool eg, bool discipline) noexcept {
    if (discipline && !eg && (a.type == sim::AntType::Bomber || a.type == sim::AntType::Thief)) return false;
    return (a.idle() && !a.holding && a.carried_points == 0) || (pull && a.type == sim::AntType::Combat);
}

bool flanked_by(sim::TileCoord target, const std::vector<const AntView*>& near) noexcept {
    int32_t min_dx = 0, max_dx = 0, min_dy = 0, max_dy = 0;
    for (const AntView* a : near) {
        if (a == nullptr || a->tile.chebyshev_dist(target) > 2) return false;
        min_dx = std::min(min_dx, a->tile.x - target.x);
        max_dx = std::max(max_dx, a->tile.x - target.x);
        min_dy = std::min(min_dy, a->tile.y - target.y);
        max_dy = std::max(max_dy, a->tile.y - target.y);
    }
    return (min_dx < 0 && max_dx > 0) || (min_dy < 0 && max_dy > 0);
}

}  // namespace

// The bot's own fights, begun without a blow on an ant of its own (decisions 2 and 14 of the contest plan). The free ants (can_fight: they carry nothing, are healthy, take orders; the ants of a
// pick-up, a raid, a wall or a bomb are never taken, nor the last ants) attack an enemy ant when their force is clearly stronger than what answers near it:
//   hunt      (plan.hunt, every level) a KILL that is available of a WOUNDED ant: by kill_plan (the real blows: one lands per hit clip, only a Combat Ant's punch finishes an ant, so the plan is built on
//             Combat Ants and an opener for an odd number of hit points) within plan.hunt_blows blows, and the force has plan.hunt_odds_percent of the strength near the target. The hit points of
//             every ant are on the view. The scope is Easy: what stands within plan.hunt_next tiles of a free ant; Medium and Hard also what is within the leash of the own hill and at a pile that the
//             own ants work, and Hard the carriers of the leading team wherever they are. The hunt is kept until the target is dead or out of reach, nobody is left to hunt it, or its clock runs out
//             (the odds that it began with are not asked again: a wounded target is finished; the fight is bound to its target, a fresh enemy does not take the ants away), and the ants go back
//             to the economy afterwards
//   skirmish  (plan.skirmish, Hard) pressure: a carrier on its way (a blow clears its walk and it stands with its food until its owner sends it on) or a worker at a pile, with plan.skirmish_odds_percent
// Strength is the square law's number: the sum of the hit points times the sum of the damage of a round. What answers near the target are the plan.*_enemy_cap strongest enemy ants within
// plan.*_near tiles that carry nothing (the standard bot of Hard sends three).
void FightTask::start_offence(TaskContext& c) {
    const BotView& v = c.view;
    const uint64_t now = v.tick();
    const LevelPlan& plan = tactics_.plan;
    const Standing& st = tactics_.standing;
    const bool pressure_fights = plan.catchup && st.tier >= plan.catchup_workers_tier;               // behind the leader enough: the skirmish opens for every level, and even trades are taken
    // (the war batch, plan.assault) free ants - nothing to harvest, the economy has nowhere to send them - go for the enemy ants: with the food gone the score is fixed and an ant at home earns nothing
    // (plan.behind_war) a bot that is behind does not wait for the food to be gone: it begins sooner, asks for less of the odds, sends one more ant when it is far behind, takes ants that have work from the
    // war tier plan.behind_free_tier on, and goes for the ants of the leader first
    const uint8_t war = plan.behind_war ? st.war : 0;
    const bool pull = war >= 1 && war >= plan.behind_free_tier;                                      // (from the war tier plan.behind_free_tier on the Combat Ants are taken off the piles for the assault, and the surplus of free ants is no longer asked for)
    const uint64_t assault_from = war >= 1 ? std::min<uint64_t>(plan.assault_after, plan.behind_assault_after) : plan.assault_after;
    const bool eg = tactics_.gone && plan.gone;                                                // (the food-gone batch: no food to walk to, so no wait and no surplus)
    const bool last_ants = v.mine().size() <= tactics_.reserve_of(v);                           // the last ants stay out of every fight (idle_hunt: but with nothing to bank and nothing to lose only the last one) ...
    const Memory& m = tactics_.memory;
    const bool has_ally = v.ally() < sim::MAX_PLAYERS && v.rows()[v.ally()].present && !v.rows()[v.ally()].dropped;
    const bool team_struck = plan.score_discipline && has_ally && v.mine().size() >= 4 && !m.ally_hits().empty();
    const size_t assault_min = eg ? plan.gone_assault_min : plan.assault_min;
    const bool assault_on = plan.assault && (eg || now >= assault_from) && (eg || tactics_.surplus >= plan.assault_min || pull || team_struck) && v.ticks_left() > 200;
    const uint32_t assault_odds = plan.assault_odds_percent * (100u - std::min<uint32_t>(plan.score_discipline ? 20u : 80u, plan.behind_odds_ease * war)) / 100u;
    const size_t assault_force = plan.assault_force + (war >= 2 ? 1u : 0u);
    if (!(plan.skirmish || plan.hunt || pressure_fights || assault_on) || !v.has_grid() || now < offence_pause_until_ || tactics_.guard_stance) return;     // (the leader of the last minute guards: no offence)
    const uint32_t odds_scale = plan.catchup && st.tier >= 3 ? 50u : pressure_fights ? 70u : 100u;
    if (last_ants && !(eg && plan.assault)) return;                                                  // ... except, with the food gone, an assault on a team that has more to lose than the bot (wipe_pays)
    const int32_t my_loss = std::min<int32_t>(200, std::max<int32_t>(0, v.score()));                // a wipe-out forces a hatch of min(score, 200) points: what the bot loses if its last ants die
    const auto wipe_pays = [&](const AntView& e) {                                                    // a gamble with the last ants is taken against a team that has more to lose than the bot, or that is well ahead of it (a team that is behind loses no place by losing a fight)
        if (e.team >= sim::MAX_PLAYERS) return false;
        const int32_t theirs = v.rows()[e.team].score;
        const int32_t margin = static_cast<int32_t>(plan.gone_margin);
        return std::min<int32_t>(200, std::max<int32_t>(0, theirs)) >= my_loss + margin || theirs >= v.score() + 2 * margin;
    };
    std::set<uint32_t> busy;                                                                         // the ants of the fights that run
    for (const auto& f : fights_) {
        for (const auto& d : f.second.defenders) busy.insert(d.first);
    }
    std::vector<const AntView*> pool;
    for (const AntView& a : v.mine()) {
        if (!can_fight(v, a, plan.r3_tactics || plan.r5_tactics) || busy.count(a.id) != 0) continue;
        const TaskId owner = c.ledger.owner(a.id);
        if (owner != kNoTask && owner != id() && c.ledger.rank(owner) >= 3) continue;               // the ants of a pick-up, a raid, a wall or a bomb are not taken
        pool.push_back(&a);
    }
    if (pool.empty()) return;
    const HillInfo& hill = c.map.hill(c.seat);
    const int leader = tactics_.standing.leader;
    // the scope of a hunt
    const auto in_scope = [&](const AntView& e, uint32_t w_blows) {
        for (const AntView* a : pool) {
            if (a->tile.chebyshev_dist(e.tile) <= plan.hunt_next) return true;                       // next to the own ants: Easy's whole scope
        }
        if (plan.water_hunt && w_blows == 1 && e.state != sim::UnitState::Walking) {
            for (const AntView* a : pool) {
                if (a->tile.chebyshev_dist(e.tile) <= plan.hunt_reach) return true;
            }
        }
        if (!plan.hunt_wide) return false;
        if (hill.present && e.tile.chebyshev_dist(hill.origin) <= plan.leash_tiles) return true;       // within the leash of the own hill
        for (const PileView& p : v.piles()) {                                                        // at a pile that the own ants work
            if (p.anchor.chebyshev_dist(e.tile) > 4) continue;
            for (const AntView& a : v.mine()) {
                if (a.tile.chebyshev_dist(p.anchor) <= 8) return true;
            }
        }
        return plan.hunt_leader_carriers && e.holding && leader >= 0 && e.team == leader;
    };
    // the force that can be called to a target: the pool within `reach`, a Combat Ant first, then the nearest, at most `force`
    const auto form = [&](const AntView& e, int32_t reach, size_t force, bool assault = false) {
        std::vector<const AntView*> near;
        for (const AntView* a : pool) {
            if (a->tile.chebyshev_dist(e.tile) > reach || (assault && !assault_ant(*a, pull, eg, plan.score_discipline)) || (plan.reach_fights && !walk_reaches(c.map, c.seat, a->tile, e.tile))) continue;       // (reach_fights: no walk, no blow)
            near.push_back(a);
        }
        std::stable_sort(near.begin(), near.end(), [&](const AntView* x, const AntView* y) {
            const bool cx = x->type == sim::AntType::Combat;
            const bool cy = y->type == sim::AntType::Combat;
            if (cx != cy) return cx;
            return x->tile.chebyshev_dist(e.tile) < y->tile.chebyshev_dist(e.tile);
        });
        if (near.size() > force) near.resize(force);
        return near;
    };
    const bool running = offence_running() >= 1;                                                     // one at a time (the next target is chosen when it is over)
    const AntView* best = nullptr;
    int32_t best_score = 0;
    bool best_hunt = false;
    bool best_vicinity = false;
    bool best_assault = false;
    uint32_t best_odds = assault_odds;                                                               // (the odds that the chosen assault asked for)
    for (const AntView& e : v.others()) {
        if (fights_.count(e.id) != 0 || !attackable(v, e) || shunned(e.id, now)) continue;
        if (plan.r4_tactics && tactics_.is_chase_shunned(e.id, now) && !(hill.present && in_base(hill, e.tile))) continue;
        if (plan.r3_tactics && st.lead_tier >= 2u && hill.present && e.tile.chebyshev_dist(hill.origin) > plan.leash_tiles + 4) continue;
        const bool deep = plan.score_discipline && e.team < sim::MAX_PLAYERS && in_base(c.map.hill(e.team), e.tile);
        // a kill that is available: of a WOUNDED ant (or a non-Swimmer near unbridged water), by the plan of the real blows (kill_plan or water_push_blows); a survivor with one
        // hit point that already walks home is out of reach unless it is on the water's edge
        const std::vector<const AntView*> near_hunt = plan.hunt ? form(e, plan.hunt_reach, plan.hunt_force) : std::vector<const AntView*>{};
        const uint32_t raw_w_blows = (plan.hunt && plan.water_hunt) ? water_push_blows(v, e, near_hunt) : 0u;
        const bool water_ready = raw_w_blows == 1
            ? (e.state != sim::UnitState::Walking || e.hp < sim::AntUnit::MAX_HP || (!near_hunt.empty() && near_hunt.front()->idle() && near_hunt.front()->tile.chebyshev_dist(e.tile) <= 2))
            : (raw_w_blows > 1 && e.hp < sim::AntUnit::MAX_HP);
        const uint32_t w_blows = water_ready ? raw_w_blows : 0u;
        if (plan.hunt && !last_ants && e.hp >= 1 && (e.hp < sim::AntUnit::MAX_HP || w_blows > 0) && !(e.hp == 1 && e.state == sim::UnitState::Walking && w_blows == 0 && !plan.r5_tactics) && in_scope(e, w_blows)) {
            Strength own;
            size_t combats = 0;
            for (const AntView* a : near_hunt) {
                if (!plan.r5_tactics || in_base(hill, e.tile) || a->tile.chebyshev_dist(e.tile) <= 6) own.add(a->hp, blow_damage(a->type));
                combats += a->type == sim::AntType::Combat ? 1u : 0u;
            }
            const size_t others = near_hunt.size() - combats;
            KillPlan kill = kill_plan(e.hp, combats, others);
            const bool v_hunt = !kill.possible && plan.vicinity_hunt && e.hp == 3 && combats == 0 && others >= 3 && e.state != sim::UnitState::Walking && flanked_by(e.tile, near_hunt);
            if (v_hunt) {
                kill.possible = true;
                kill.blows = 3;
            }
            if (w_blows > 0 && (!kill.possible || w_blows < kill.blows)) {
                kill.possible = true;
                kill.blows = w_blows;
            }
            const uint32_t max_blows = w_blows > 0 ? std::max<uint32_t>(plan.hunt_blows, 4u) : (v_hunt ? 3u : plan.hunt_blows);
            const bool adjacent_hunt = std::any_of(near_hunt.begin(), near_hunt.end(), [&](const AntView* a) { return a->tile.chebyshev_dist(e.tile) <= 1; });
            const bool deep_ok = !deep || (plan.r3_tactics ? ((kill.blows == 1u || w_blows == 1u) && adjacent_hunt) : (near_hunt.size() >= 2u || kill.blows == 1u || w_blows == 1u));
            if (kill.possible && kill.blows <= max_blows && !near_hunt.empty() && deep_ok) {
                const Strength theirs = (plan.r3_tactics && deep)
                    ? base_guard_strength(v, c.map, e.team, e.tile, plan.skirmish_near + 2, plan.skirmish_enemy_cap, &tactics_.strikers, now)
                    : enemy_strength(v, e.tile, plan.skirmish_near, deep ? 0u : e.id, plan.skirmish_enemy_cap, plan.score_discipline ? &tactics_.strikers : nullptr, now);
                const uint32_t req_odds = w_blows == 1 ? 50u : plan.hunt_odds_percent;
                if (own.value() * 100u >= theirs.value() * req_odds * odds_scale / 100u) {
                    available_.insert(e.id);
                    const int32_t water_bonus = w_blows == 1 ? 120 : (w_blows > 0 ? 60 : 0);
                    const int32_t finish_bonus = plan.r5_tactics && e.hp <= 4 ? (e.hp <= 2 ? 240 : 120) : 0;
                    const int32_t score = 300 + finish_bonus + water_bonus - 12 * static_cast<int32_t>(kill.blows) - 4 * near_hunt.front()->tile.chebyshev_dist(e.tile) + (10 - static_cast<int32_t>(std::min<uint32_t>(e.hp, 10u))) * 6;
                    if (!running && (best == nullptr || score > best_score)) {
                        best = &e;
                        best_score = score;
                        best_hunt = true;
                        best_vicinity = v_hunt && w_blows == 0;
                        best_assault = false;
                    }
                    continue;
                }
            }
        }
        // the assault: the nearest enemy ant that the force of free ants outweighs (a raider, a wounded ant and a carrier first)
        if (assault_on && !running && (!last_ants || wipe_pays(e)) && !(plan.r3_tactics && st.lead_tier >= 2u)) {
            const std::vector<const AntView*> near = form(e, plan.assault_reach, assault_force, true);
            const size_t min_assault = deep ? std::max<size_t>(assault_min, 2u) : assault_min;
            if (!near.empty() && near.size() >= min_assault && !(plan.r3_tactics && deep && st.lead_tier >= 1u)) {
                Strength own;
                for (const AntView* a : near) if (!plan.r5_tactics || in_base(hill, e.tile) || a->tile.chebyshev_dist(e.tile) <= 6) own.add(a->hp, blow_damage(a->type));
                const Strength theirs = (plan.r3_tactics && deep)
                    ? base_guard_strength(v, c.map, e.team, e.tile, plan.skirmish_near + 2, plan.skirmish_enemy_cap, &tactics_.strikers, now)
                    : enemy_strength(v, e.tile, plan.skirmish_near, deep ? 0u : e.id, plan.skirmish_enemy_cap, plan.score_discipline ? &tactics_.strikers : nullptr, now);
                bool wipe = false;                                                                         // (the food-gone batch) a team that shows few ants: killing them all forces a hatch (min(score, 200) off the box)
                if (eg && plan.gone_wipe_ants > 0 && e.team < sim::MAX_PLAYERS && v.rows()[e.team].score >= plan.gone_wipe_box) {
                    uint32_t shown = 0;
                    for (const AntView& o : v.others()) shown += o.team == e.team ? 1u : 0u;
                    wipe = shown <= plan.gone_wipe_ants;
                }
                const uint32_t odds = !eg ? assault_odds : wipe ? plan.gone_wipe_odds_percent : plan.gone_odds_percent;      // (with the food gone a fight pays only when it is won: the odds are asked for, a wipe-out is worth less of them)
                bool has_non_combat = false;
                for (const AntView* a : near) {
                    if (a->type != sim::AntType::Combat) has_non_combat = true;
                }
                uint32_t eff_odds = (plan.score_discipline && !eg && has_non_combat) ? std::max<uint32_t>(odds, 100u) : odds;
                if (deep && !wipe) eff_odds = std::max<uint32_t>(eff_odds, plan.r3_tactics ? 130u : 110u);
                if (plan.r3_tactics && st.lead_tier >= 1u && !wipe) eff_odds += 30u;
                if (own.value() * 100u >= theirs.value() * eff_odds) {
                    int32_t score = 100 - 3 * near.front()->tile.chebyshev_dist(e.tile) + (10 - static_cast<int32_t>(std::min<uint32_t>(e.hp, 10u))) * 8;
                    if (e.type == sim::AntType::Fire || e.type == sim::AntType::Bomber) score += 60;
                    if (e.holding) score += 40;
                    if (war >= 1 && leader >= 0 && e.team == leader) score += 50;                     // the leader's ants: what he has not banked yet is what the bot can still take from him
                    if (wipe) score += 80;
                    if (best == nullptr || (!best_hunt && score > best_score)) {
                        best = &e;
                        best_score = score;
                        best_hunt = false;
                        best_vicinity = false;
                        best_assault = true;
                        best_odds = eff_odds;
                    }
                }
            }
        }
        // pressure: a carrier on its way, a worker at a pile
        if (!(plan.skirmish || pressure_fights) || running || last_ants || e.type == sim::AntType::Thief) continue;
        int32_t value = 0;
        if (e.holding) {
            value = 100;                                                                             // a carrier: a blow costs its owner the walk and the time to send it on
        } else {
            for (const PileView& p : v.piles()) {
                if (p.anchor.chebyshev_dist(e.tile) <= 3) value = 50;                                // a worker at a pile
            }
        }
        if (value == 0) continue;
        if (plan.r3_tactics && deep) continue;
        const std::vector<const AntView*> near = form(e, plan.skirmish_reach, plan.skirmish_force);
        const size_t min_skirmish = deep ? std::max<size_t>(plan.skirmish_min_force, 2u) : plan.skirmish_min_force;
        if (near.size() < min_skirmish) continue;
        Strength own;
        for (const AntView* a : near) if (!plan.r5_tactics || in_base(hill, e.tile) || a->tile.chebyshev_dist(e.tile) <= 6) own.add(a->hp, blow_damage(a->type));
        const Strength theirs = enemy_strength(v, e.tile, plan.skirmish_near, deep ? 0u : e.id, plan.skirmish_enemy_cap);
        const uint32_t req_skirmish_odds = plan.skirmish_odds_percent + (plan.r3_tactics && st.lead_tier >= 1u ? 30u : 0u);
        if (own.value() * 100u < theirs.value() * req_skirmish_odds * odds_scale / 100u) continue;      // not the stronger force
        int32_t score = value - 4 * near.front()->tile.chebyshev_dist(e.tile);
        if (plan.health_aware) {
            score += static_cast<int32_t>(10u - std::min<uint32_t>(e.hp, 10u)) * 12;                 // a wounded ant first
            if (blows_to_kill(e.hp, own.dmg) <= 1) score += 80;                                      // one round of blows kills it
        }
        if (best == nullptr || (!best_hunt && score > best_score)) {                                 // (a kill that is available comes before a pressure target)
            best = &e;
            best_score = score;
            best_hunt = false;
            best_vicinity = false;
            best_assault = false;
        }
    }
    if (best == nullptr) return;
    Fight f;
    f.target = best->id;
    f.anchor = best->tile;
    f.started = now;
    f.last_alarm = now;
    f.offence = true;
    f.hunt = best_hunt;
    f.vicinity = best_vicinity;
    f.assault = best_assault;
    f.force = static_cast<uint32_t>(assault_force);
    f.pull = pull;
    f.abort_percent = std::min<uint32_t>(plan.skirmish_abort_percent, (best_assault ? best_odds : assault_odds) * 8u / 10u);
    fights_.emplace(best->id, std::move(f));
    ++fights_started_;
    ++offence_started_;
    if (best_hunt) ++hunts_started_;
    if (best_assault) ++assaults_started_;
}

void FightTask::run_fight(TaskContext& c, Fight& f, bool& end, std::vector<Attack>& attacks) {
    const BotView& v = c.view;
    const uint64_t now = v.tick();
    const LevelPlan& plan = tactics_.plan;
    const uint32_t duel_spare = duel_spare_of(tactics_, v);
    const AntView* target = find_ant(v.others(), f.target);
    const HillInfo* defended = plan.r5_tactics ? &c.map.hill(c.seat) : nullptr;
    const bool raid = defended && f.intruder && target && hole_intruder(*defended, *target);
    const bool last_defender = v.mine().size() <= tactics_.reserve_of(v);
    const bool finish_home = defended && defended->present && target && target->hp <= 4 &&
        target->tile.chebyshev_dist(defended->origin) <= 14;
    const bool intercept = tactics_.incoming_raid_squad && target && target->type == sim::AntType::Thief &&
        !target->holding && target->tile.chebyshev_dist(c.map.hill(c.seat).raid) <= 14;
    if (!finish_home && !raid && last_defender && !f.self_defence && !(f.assault && tactics_.gone && plan.gone)) {
        end = true;                                                              // down to the last ants: they leave the fight
        return;
    }
    if (f.dead_end) {                                                            // the guard found no walk to the target: left alone like a target that refused an order
        shunned_[f.target] = now + kShunTicks;
        ++shunned_count_;
        end = true;
        return;
    }
    // (the defence batch: defence.hpp) a fight that answers a blow is sized by the enemy ants near its target and kept up while the force is at least plan.defend_keep_percent of theirs (plan.defend_by_strength)
    const bool defence = !f.offence && !f.fire && !f.thief && !f.intruder;
    const bool by_strength = defence && plan.defend_by_strength && target != nullptr;
    const std::map<uint32_t, uint64_t>* strikers_ptr = plan.score_discipline ? &tactics_.strikers : nullptr;
    const DefenceFrame frame = by_strength ? defence_frame(v, plan, target->tile, tactics_.guard_stance, strikers_ptr, now) : DefenceFrame{};
    if (target != nullptr) {
        if (target->hp < f.seen_hp) f.last_hurt = now;                           // (a blow of the own defenders, or of anything else, landed)
        f.seen_hp = target->hp;
    }
    const auto own_strength = [&]() {
        Strength s;
        for (const auto& d : f.defenders) {
            const AntView* a = find_ant(v.mine(), d.first);
            if (a != nullptr && (!plan.r5_tactics || !target || in_base(c.map.hill(c.seat), target->tile) ||
                                 a->tile.chebyshev_dist(target->tile) <= 6)) s.add(a->hp, blow_damage(a->type));
        }
        return s;
    };
    // (the stand batch) the hunt of the Fire Ant that fires the gate in: while it stands on a fire wall only an own Fire Ant's blow reaches it (plan.fire_duel); the others wait until it is thrown off
    const bool fire_like = f.fire || f.intruder;                                 // (an intruder is fought as a fire hunt is: the Fire Ants strike a target on a wall, the draft, the carriers of a shut ring)
    const bool reach_fire = (f.fire && plan.fire_duel) || f.intruder;
    const bool on_fire = reach_fire && target != nullptr && v.has_grid() && v.grid().has_fire_at(target->tile);
    const bool draft = fire_like && plan.fire_draft;
    size_t ring_lit = 0;
    if (fire_like && v.has_grid()) {
        const HillInfo& own = c.map.hill(c.seat);
        if (own.present) ring_lit = ring_walls_lit(v, own);
    }
    const bool shut = draft && ring_lit >= kShutRingWalls;
    // Is a kill in reach? (health-aware fights.) Only then the fight is kept up after a blow: the engine lets one blow land per hit clip and only a punch finishes an ant (kill_plan), so a duel
    // of workers that cannot end in a kill ends with the first blow, as it did (and costs the economy no more). The hunts are built on a kill plan; the skirmishes, the fire hunts and the thief
    // hunts have their own ends and wait out the clips; a fight that has just begun takes its defenders below
    std::vector<const AntView*> def_ptrs;
    for (const auto& d : f.defenders) {
        const AntView* a = find_ant(v.mine(), d.first);
        if (a != nullptr) def_ptrs.push_back(a);
    }
    const uint32_t w_blows = (plan.water_hunt && target != nullptr) ? water_push_blows(v, *target, def_ptrs) : 0u;
    const bool commit = [&] {
        if (!defended || !defended->present || tactics_.sealed_in || !target || !target->hp || target->hp > 5 ||
            target->state == sim::UnitState::EnteringBase || target->tile.chebyshev_dist(defended->origin) > 14) return false;
        if (target->team < sim::MAX_PLAYERS && in_base(c.map.hill(target->team), target->tile) &&
            enemy_strength(v, target->tile, 6, 0u, 2u, strikers_ptr, now).n >= 2u) return false;
        for (const auto* a : def_ptrs) {
            const int32_t gap = a->tile.chebyshev_dist(target->tile);
            if ((!finish_home && (gap > 6 || (gap > 5 && (!f.last_hurt || now > f.last_hurt + 100u)) || a->hp < 5)) ||
                (finish_home && a->hp <= 2 && target->hp > blow_damage(a->type)) || a->holding || a->carried_points || c.ledger.owner(a->id) != id()) continue;
            if (walk_reaches(c.map, c.seat, a->tile, target->tile) && !knock_landing(v, *target, *a).dangerous()) return true;
        }
        return false;
    }();
    const auto kill_now = [&]() {
        if (f.hunt || w_blows > 0) return true;
        size_t combats = 0;
        size_t others = 0;
        for (const AntView* a : def_ptrs) {
            if (a->type == sim::AntType::Combat) ++combats;
            else ++others;
        }
        const KillPlan kill = kill_plan(target->hp, combats, others);
        return target->hp < sim::AntUnit::MAX_HP && kill.possible && kill.blows <= plan.hunt_blows;
    };
    const bool waits_for_clip = plan.health_aware && target != nullptr && (commit || f.offence || fire_like || f.thief || f.defenders.empty() || kill_now() ||
                                                                           (by_strength && keep_defence(plan, own_strength(), frame.theirs, target->tile.chebyshev_dist(f.anchor), now - std::max(f.last_alarm, f.last_hurt))));
    // An enemy that was struck plays the hit clip for a second or so and cannot be attacked meanwhile: the fight waits for it while a kill is in reach (with the hit points on the view a wounded target
    // is finished, not given up at the first blow); every other reason that attackable() gives ends the fight
    bool in_hit_clip = false;
    if (target != nullptr && waits_for_clip && (target->state == sim::UnitState::Flinch || target->state == sim::UnitState::Knockback)) {
        AntView probe = *target;
        probe.state = sim::UnitState::Idle;
        in_hit_clip = attackable(v, probe, reach_fire);
        if (in_hit_clip) ++clip_waits_;
    }
    if (target == nullptr || (!in_hit_clip && !attackable(v, *target, reach_fire)) || shunned(f.target, now)) {
        if (target == nullptr && f.hunt) ++hunts_killed_;                        // (an ant that is not on the view any more is dead or drowned)
        end = true;                                                              // it died, left sight, stands on a power-up or went into a hill
        return;
    }
    // A survivor with one hit point walks home (the engine sends it) at the speed of its hunters: with a lead of two tiles it is not caught any more (measured: docs/BOT_TACTICS.md, "Hunting the kill"), so the
    // fight is over and the ant is left alone for a while
    const bool mobile = !commit && !intercept && plan.r5_tactics && !target->idle() && target->hp > 3 &&
        target->state != sim::UnitState::PlacingFire && target->state != sim::UnitState::ExtinguishingFire &&
        target->state != sim::UnitState::Infiltrating;
    if (mobile && tactics_.is_chase_shunned(target->id, now) &&
        std::none_of(def_ptrs.begin(), def_ptrs.end(), [&](const AntView* a) { return a->tile.chebyshev_dist(target->tile) <= 1; })) {
        end = true;
        return;
    }
    if (!commit && plan.health_aware && !f.thief && !f.defenders.empty() && target->hp == 1 && target->state == sim::UnitState::Walking && w_blows == 0) {
        int32_t nearest = 99;
        for (const auto& d : f.defenders) {
            const AntView* a = find_ant(v.mine(), d.first);
            if (a != nullptr) nearest = std::min(nearest, a->tile.chebyshev_dist(target->tile));
        }
        if (nearest >= 3) {
            shunned_[f.target] = now + 300u;
            ++escapes_;
            end = true;
            return;
        }
    }
    // a wounded target is finished: the fight lingers on and the leash is longer (requested: if they are attacking an ant and it is low on health, they continue and try to kill it)
    const bool wounded = waits_for_clip && ((target->hp > 0 && target->hp <= 4) || w_blows > 0);
    // (r3_tactics) Multi-ant chase leash: never let a pursuing pack be baited into an enemy hill's perimeter by a fleeing runner,
    // and count food-carrying base defenders inside their own base when checking breach odds.
    const auto deep_chase = [&]() -> bool {
        if (!plan.r3_tactics || f.intruder || f.thief || f.self_defence || target == nullptr || target->team >= sim::MAX_PLAYERS) return false;
        const HillInfo& fh = c.map.hill(target->team);
        if (!fh.present) return false;
        const int32_t d_hill = target->tile.chebyshev_dist(fh.entrance);
        const int32_t anchor_hill_d = f.anchor.chebyshev_dist(fh.entrance);
        const bool moved_toward_hill = d_hill < f.prev_target_hill_d || d_hill + 2 <= anchor_hill_d;
        const bool runner = target->state == sim::UnitState::Walking && moved_toward_hill;
        f.prev_target_hill_d = std::min(f.prev_target_hill_d, d_hill);
        const HillInfo& own_h = c.map.hill(c.seat);
        const bool wide_map = !own_h.present || own_h.entrance.chebyshev_dist(fh.entrance) >= 26;
        const bool deep_now = in_base(fh, target->tile) || (wide_map && moved_toward_hill && d_hill <= kBaseTiles + 3 && !in_base(fh, f.anchor));
        if (!deep_now) return false;
        uint32_t max_blow = 0u;
        bool adjacent = false;
        for (const AntView* a : def_ptrs) {
            max_blow = std::max(max_blow, blow_damage(a->type));
            if (a->tile.chebyshev_dist(target->tile) <= 1) adjacent = true;
        }
        const bool one_blow = w_blows == 1u || (max_blow > 0u && target->hp <= max_blow);
        if (one_blow && adjacent) return false;                                  // finish the adjacent 1-blow kill immediately
        if (!f.assault && (runner || (wide_map && moved_toward_hill && !in_base(fh, f.anchor)))) return true;  // never chase a fleeing runner into its own base
        const Strength own = own_strength();
        const Strength foes = base_guard_strength(v, c.map, target->team, in_base(fh, target->tile) ? fh.entrance : target->tile, kBaseTiles + 2, plan.skirmish_enemy_cap, strikers_ptr, now);
        const uint32_t need_odds = f.assault ? 110u : 150u;
        return own.n > 0 && own.value() * 100u < foes.value() * need_odds;
    };
    if (commit) {
        f.last_alarm = now;
    } else if (f.self_defence) {
        if (target->tile.chebyshev_dist(f.anchor) > 3 || now > f.last_alarm + 100u || (now > f.started && f.defenders.empty())) {
            end = true;
            return;
        }
    } else if (f.intruder) {
        // (requested: chase the intruder out of the base by attacking it, killing it or pursuing it, and stop once it has left) pursued, walking or not, while it is in the own base; the walls going
        // out are no end of it
        const sim::TileCoord post = intruder_post(v, c.map.hill(c.seat), *target);
        if (post.x >= 0) {
            f.anchor = post;
            f.last_alarm = now;
        }
        if ((!intercept && !in_base(c.map.hill(c.seat), target->tile)) || now > f.started + kIntruderBound) {
            end = true;
            return;
        }
        // (requested: at every look weigh the chance of a kill against the chance of being killed) once its force has gathered, the fight goes on while the force has at least
        // kIntruderOddsPercent of the strength of the intruder and the enemy ants round it (the square law's number, Strength); a target one or two blows from death is finished unless the others round
        // it outweigh the force by those odds. On the bench even odds called off one-on-one fights of a wounded defender and lost 49 points a match at Medium; half of theirs loses none
        const Strength own = own_strength();
        const Strength theirs = enemy_strength(v, target->tile, kIntruderNear, 0, plan.skirmish_enemy_cap, defended ? strikers_ptr : nullptr, now, defended);
        const Strength around = enemy_strength(v, target->tile, kIntruderNear, target->id, plan.skirmish_enemy_cap, defended ? strikers_ptr : nullptr, now, defended);
        const bool finish = target->hp <= kIntruderFinishHp && own.value() * 100u >= around.value() * kIntruderOddsPercent;
        const bool gathered = f.defenders.size() >= plan.defenders || now >= f.started + kIntruderGather;
        if (gathered && own.n > 0 && own.value() * 100u < theirs.value() * kIntruderOddsPercent && !finish) {
            shunned_[f.target] = now + kIntruderShun;
            ++intruder_aborts_;
            end = true;
            return;
        }
    } else if (f.thief) {
        const HillInfo& hill = c.map.hill(c.seat);
        if (target->holding || !hill.present || target->tile.chebyshev_dist(hill.raid) > kThiefRadius + 4 || now > f.last_alarm + plan.fight_linger_ticks) {
            end = true;                                                          // it has raided (it holds loot now), or it turned away
            return;
        }
    } else if (f.offence) {
        if (tactics_.guard_stance) {                                             // the last minute of a leader: no offence, the ants are free to guard and to bank
            end = true;
            return;
        }
        // a skirmish of the bot's own ends by its clock, by how far the target was followed and by the strength of the force: the odds that it was started with are not kept (a force that has
        // lost a third of its strength still fights) but one that has fallen below the enemy's is called off
        const Strength own = own_strength();
        const Strength theirs = enemy_strength(v, target->tile, plan.skirmish_near, target->id, plan.skirmish_enemy_cap, strikers_ptr, now);
        const uint32_t abort_percent = f.assault ? f.abort_percent : plan.skirmish_abort_percent;
        const bool weak = own.n > 0 && own.value() * 100u < theirs.value() * abort_percent;
        const bool deep_abort = deep_chase() || [&]() {
            if (!plan.score_discipline || !plan.idle_swap || target->team >= sim::MAX_PLAYERS || !c.map.hill(target->team).present || !in_base(c.map.hill(target->team), target->tile)) return false;
            uint32_t max_blow = 0u;
            for (const AntView* a : def_ptrs) max_blow = std::max(max_blow, blow_damage(a->type));
            if (w_blows == 1u || (max_blow > 0u && target->hp <= max_blow)) return false;
            const Strength all_foes = enemy_strength(v, target->tile, plan.skirmish_near, 0u, plan.skirmish_enemy_cap, strikers_ptr, now);
            return own.n > 0 && own.value() * 100u < all_foes.value() * 100u;
        }();
        if (deep_abort || now > f.started + (f.hunt ? plan.hunt_ticks : f.assault ? plan.assault_ticks : plan.skirmish_ticks) || target->tile.chebyshev_dist(f.anchor) > (f.assault ? plan.assault_chase : plan.skirmish_chase) + (wounded ? 4 : 0) || (weak && !wounded)) {
            if (weak || deep_abort) {
                ++offence_aborted_;
                offence_pause_until_ = now + plan.skirmish_pause_ticks;
            }
            if (deep_abort) shunned_[f.target] = now + 300u;
            if (plan.score_discipline && plan.idle_swap) f.recall = true;
            end = true;
            return;
        }
        f.last_alarm = now;
    } else if (f.fire) {
        // the hunt of the Fire Ant that fires the own gate in: it ends when the ant is far from the hill, after 1,200 ticks (a bound), when enemy reinforcements outmatch us, when a retreating
        // intruder has already been chased out of our base with no damage landed for 6 seconds, or when it is not a Fire Ant any more
        const bool kind_ok = target->type == sim::AntType::Fire || (f.raider && target->type == sim::AntType::Bomber);
        const Strength own = own_strength();
        const Strength theirs = enemy_strength(v, target->tile, plan.skirmish_near, plan.r5_tactics ? 0u : target->id, plan.skirmish_enemy_cap, strikers_ptr, now, defended);
        const bool weak = plan.score_discipline && target->type == sim::AntType::Fire && own.n > 0 && own.value() * 100u < theirs.value() * 60u;
        const HillInfo& own_hill = c.map.hill(c.seat);
        const bool driven_off = plan.score_discipline && !f.raider && own_hill.present && target->tile.chebyshev_dist(own_hill.entrance) >= 10 &&
                                target->state == sim::UnitState::Walking && now >= std::max(f.started, f.last_hurt) + 160u;
        const bool deep_fire = deep_chase() || (plan.score_discipline && plan.idle_swap && target->team < sim::MAX_PLAYERS && c.map.hill(target->team).present && in_base(c.map.hill(target->team), target->tile));
        const int32_t fire_leash = f.raid_intercept ? plan.fire_defence_radius + 6 : (f.raider ? plan.raider_radius : plan.fire_defence_radius) + 4;
        if (!kind_ok || deep_fire || target->tile.chebyshev_dist(f.anchor) > fire_leash || now > f.started + 1200u || (weak && !wounded) || driven_off) {
            if (driven_off) shunned_[f.target] = now + 120u;
            if (deep_fire) shunned_[f.target] = now + 300u;
            if (plan.score_discipline && plan.idle_swap) f.recall = true;
            end = true;
            return;
        }
        f.last_alarm = now;
    } else {
        const bool deep_def = deep_chase() || [&]() {
            if (!plan.score_discipline || !plan.idle_swap || target->team >= sim::MAX_PLAYERS || !c.map.hill(target->team).present || !in_base(c.map.hill(target->team), target->tile)) return false;
            uint32_t max_blow = 0u;
            for (const AntView* a : def_ptrs) max_blow = std::max(max_blow, blow_damage(a->type));
            if (w_blows == 1u || (max_blow > 0u && target->hp <= max_blow)) return false;
            const Strength own = own_strength();
            const Strength all_foes = enemy_strength(v, target->tile, plan.skirmish_near, 0u, plan.skirmish_enemy_cap, strikers_ptr, now);
            return f.defenders.size() <= 1u || (own.n > 0 && own.value() * 100u < all_foes.value() * 110u);
        }();
        const bool home_leashed = [&]() {
            if (!plan.r4_tactics || wounded || target->state != sim::UnitState::Walking || f.defenders.empty()) return false;
            const HillInfo& own_h = c.map.hill(c.seat);
            if (!own_h.present) return false;
            if (target->team < sim::MAX_PLAYERS && c.map.hill(target->team).present) {
                if (target->tile.chebyshev_dist(c.map.hill(target->team).entrance) >= target->tile.chebyshev_dist(own_h.entrance)) return false;
            }
            const int32_t h_leash = standard_detail::home_leash_of(v, c.map, c.seat);
            for (const AntView* a : def_ptrs) {
                if (a->tile.chebyshev_dist(own_h.entrance) <= h_leash) return false;
            }
            return true;
        }();
        if (deep_def || home_leashed || target->tile.chebyshev_dist(f.anchor) > plan.leash_tiles + (wounded ? 4 : 0) || (!by_strength && now > f.last_alarm + static_cast<uint64_t>(plan.fight_linger_ticks) * (wounded ? uint64_t{3} : uint64_t{1}))) {
            if (deep_def || home_leashed) shunned_[f.target] = now + 300u;
            if (plan.score_discipline && plan.idle_swap) f.recall = true;
            end = true;                                                          // it left the leash, chased into an enemy base, or the fight is over (by_strength: keep_defence says when)
            return;
        }
    }
    // the defenders that are still ours and fit
    // (with the hit points on the view an ant leaves when it would die before its target: one blow from the enemy's death it stays, against a Combat Ant it leaves sooner; another ant takes
    // over below)
    bool combat_near = false;
    for (const AntView& e : v.others()) {
        if (e.type == sim::AntType::Combat && e.tile.chebyshev_dist(target->tile) <= 3 && !(v.ally() < sim::MAX_PLAYERS && e.team == v.ally())) combat_near = true;
    }
    for (auto it = f.defenders.begin(); it != f.defenders.end();) {
        const AntView* a = find_ant(v.mine(), it->first);
        uint8_t keep = kKeepFightHp;
        if (plan.health_aware && a != nullptr) {
            if ((target->hp > 0 && target->hp <= blow_damage(a->type)) || w_blows == 1) keep = 1;       // one blow from death or water: finish it
            else if (commit && finish_home) keep = 3;
            else if (combat_near) keep = 4;                                                             // a punch takes 2: an ant with 3 would be dead in two
        }
        const bool carrying = a != nullptr && (a->holding || a->carried_points > 0) && !(shut && fire_like);              // (a carrier that cannot bank keeps striking)
        bool pull_from_enemy_base = false;
        if (!commit && plan.score_discipline && plan.idle_swap && defence && a != nullptr && a->type != sim::AntType::Thief && !carrying && target->team < sim::MAX_PLAYERS &&
            c.map.hill(target->team).present && in_base(c.map.hill(target->team), a->tile)) {
            if (a->hp <= 5u) {
                pull_from_enemy_base = true;
            } else {
                size_t mates = 0;
                for (const AntView& m : v.mine()) {
                    if (m.id != a->id && !m.holding && m.hp >= kMinFightHp && m.tile.chebyshev_dist(a->tile) <= 2) ++mates;
                }
                if (mates == 0) {
                    Strength solo;
                    solo.add(a->hp, blow_damage(a->type));
                    const Strength nearby_foes = enemy_strength(v, a->tile, 3, 0u, plan.skirmish_enemy_cap, strikers_ptr, now);
                    if (nearby_foes.value() > solo.value()) pull_from_enemy_base = true;
                }
            }
        }
        bool pull_water = plan.r3_tactics && f.self_defence && a != nullptr && !carrying && standard_detail::water_push_danger(v, *a, *target);
        sim::TileCoord water_threat = target->tile;
        if (!pull_water && plan.r4_tactics && a != nullptr && !carrying && a->type != sim::AntType::Swimmer) {
            const bool finishing = (target->hp <= blow_damage(a->type) && a->tile.chebyshev_dist(target->tile) <= 1 &&
                                    !standard_detail::push_risk(v, *a, target->id)) || (!plan.r5_tactics && w_blows == 1u);
            if (!finishing) {
                for (const AntView& e : v.others()) {
                    if ((v.ally() < sim::MAX_PLAYERS && e.team == v.ally()) || !standard_detail::threat_state(e.state)) continue;
                    const int32_t push_r = (e.type == sim::AntType::Combat ? 2 : 1) + (plan.r5_tactics ? 1 : 0);
                    if (e.tile.chebyshev_dist(a->tile) <= push_r && standard_detail::water_push_danger(v, *a, e)) {
                        pull_water = true;
                        water_threat = e.tile;
                        break;
                    }
                }
            }
        }
        if ((plan.r5_tactics && f.self_defence && a && a->hp <= 2 && v.hill_enterable() && home_distance(v, *a, c.map.hill(c.seat)) < kNoContact) ||
            a == nullptr || c.ledger.owner(it->first) != id() || a->hp < (f.self_defence ? uint8_t{2} : keep) || carrying || pull_from_enemy_base || pull_water) {
            if (a == nullptr) ++f.losses;
            if (a != nullptr) {
                c.ledger.release(it->first, id());
                if (pull_from_enemy_base || pull_water) {
                    tactics_.retreat_requests.push_back(it->first);
                    if (pull_water) tactics_.retreat_threats[it->first] = water_threat;
                }
            }
            it = f.defenders.erase(it);
        } else {
            ++it;
        }
    }
    if (plan.score_discipline && f.offence && !f.hunt && f.losses >= 2) {
        ++offence_aborted_;
        offence_pause_until_ = now + plan.skirmish_pause_ticks;
        end = true;
        return;
    }
    if (plan.score_discipline && f.offence && f.losses >= 1 && f.defenders.size() <= 1 && target != nullptr && target->team < sim::MAX_PLAYERS && in_base(c.map.hill(target->team), target->tile)) {
        uint32_t max_dmg = 0u;
        for (const auto& d : f.defenders) {
            const AntView* a = find_ant(v.mine(), d.first);
            if (a != nullptr) max_dmg = std::max(max_dmg, blow_damage(a->type));
        }
        if (max_dmg == 0u || target->hp > max_dmg) {
            ++offence_aborted_;
            offence_pause_until_ = now + plan.skirmish_pause_ticks;
            end = true;
            return;
        }
    }
    // an acknowledged attack that shows "can't go" soon after it left: no order reaches the target (it stands on something): leave it alone
    for (auto& d : f.defenders) {
        if (d.second.sent == kPending || now < d.second.sent + 2 ||
            (now > d.second.sent + kCantGoWindow && !(plan.r5_tactics && d.second.staging))) continue;
        const AntView* a = find_ant(v.mine(), d.first);
        if (a != nullptr && a->state == sim::UnitState::CantGo) {
            if (plan.r5_tactics && d.second.staging) {
                // Keep the failed stage until a direct attack replaces it.
                d.second.ordered = false;
                continue;
            }
            if (f.hunt && (w_blows > 0 || f.vicinity) && target->hp < d.second.target_hp) {
                d.second.ordered = false;
                d.second.sent = kPending;
                continue;
            }
            // (hits without pauses) the ants of one fight come faster and meet: an ant that arrives while the target plays the hit clip of another ant's blow is refused, and so is one whose order in the clip came
            // a little early. That is no fault of the way to the target: the ant is ordered again when it is free, and the target is not shunned
            if ((plan.hit_in_clip || plan.hit_follow_up) && (target->hp < d.second.target_hp || target->state == sim::UnitState::Flinch || target->state == sim::UnitState::Knockback)) {
                d.second.ordered = false;
                d.second.sent = kPending;
                continue;
            }
            shunned_[f.target] = now + kShunTicks;
            ++shunned_count_;
            end = true;
            return;
        }
    }
    // more defenders: Combat Ants first, then the nearest
    const size_t wanted = f.hunt ? plan.hunt_force : f.assault ? f.force : f.offence ? plan.skirmish_force : f.intruder ? plan.defenders : f.fire ? plan.defenders + (f.raider ? plan.raider_extra : plan.fire_defence_extra) : by_strength ? frame.wanted : plan.defenders + (tactics_.guard_stance ? 1u : 0u);
    const bool no_refill = plan.score_discipline && f.offence && f.losses >= 1;
    const bool eg_now = tactics_.gone && plan.gone;
    // Keep the current team during a finish. Re-drafting reapplies the defence timeout.
    if (!commit && f.self_defence) {
        for (const uint32_t vid : f.victims) {
            if (f.defenders.count(vid) != 0) continue;
            const AntView* a = find_ant(v.mine(), vid);
            if (a == nullptr || a->holding || a->carried_points > 0 || a->hp < 2u || v.powerup_at(a->tile) != nullptr) continue;
            const bool in_clip = a->state == sim::UnitState::Flinch || a->state == sim::UnitState::Knockback;
            if (!standard_detail::orderable_now(*a, true) && !in_clip) continue;
            if (c.ledger.take(a->id, id())) {
                f.defenders[a->id] = Defender{};
                f.had_defenders = true;
            }
        }
        f.victims.clear();
    } else if (!commit && defence && (plan.defend_all_types || plan.victim_answers || plan.defend_by_strength)) {
        if (!take_defenders(c, f, *target, wanted, frame.theirs)) {              // (defence.cpp: the struck ants first, then the ants near the target; false: the force is weaker than the enemy's)
            end = true;
            return;
        }
    } else if (!commit && !no_refill && f.defenders.size() < wanted) {
        // the keeper of the walls stays at the thief hole while a thief threatens it (duel_spare_of), unless the intruder works at the hole itself
        bool at_hole = false;
        for (const sim::TileCoord& t : east_tiles(c.map.hill(c.seat))) at_hole = at_hole || (f.intruder && f.anchor == t);
        const uint32_t spare = (at_hole || raid) ? 0u : duel_spare;
        std::vector<const AntView*> cands;
        for (const AntView& a : v.mine()) {
            // (the stand batch) a Fire Ant of the own side strikes the Fire Ant that fires the gate in; with the draft every ant that can strike does
            const bool fire_striker = ((f.fire && plan.fire_duel) || f.intruder) && a.id != spare && a.type == sim::AntType::Fire && draft_ant(v, a, tactics_.plan.r3_tactics || tactics_.plan.r5_tactics, shut);   // (an intruder at the hole: the keeper of the walls too)
            if (f.defenders.count(a.id) != 0 || !(can_fight(v, a, plan.r3_tactics || plan.r5_tactics) || fire_striker || (draft && draft_ant(v, a, tactics_.plan.r3_tactics || tactics_.plan.r5_tactics, shut))) || (plan.reach_fights && !fire_striker && !walk_reaches(c.map, c.seat, a.tile, target->tile))) continue;
            if (raid && ((on_fire && !fire_striker) || a.tile.chebyshev_dist(target->tile) > 8 ||
                         (last_defender && a.type != sim::AntType::Fire && a.type != sim::AntType::Combat))) continue;
            if (f.ally && a.tile.chebyshev_dist(target->tile) > plan.ally_help_radius) continue;
            if (f.offence && a.tile.chebyshev_dist(target->tile) > (f.hunt ? plan.hunt_reach : f.assault ? plan.assault_reach : plan.skirmish_reach)) continue;
            if (fire_like && a.tile.chebyshev_dist(target->tile) > (draft && a.type == sim::AntType::Combat ? plan.fire_draft_far : kFireHuntReach + (f.raid_intercept ? 4 : 0))) continue;
            if (f.assault && !assault_ant(a, f.pull, eg_now, plan.score_discipline)) continue;          // (an assault is made of the free ants, and of the Combat Ants of a bot that is behind)
            const TaskId owner = c.ledger.owner(a.id);
            if (owner == StandardBot::kIslands || owner == StandardBot::kExpedition) continue;
            if (owner != kNoTask && c.ledger.rank(owner) >= 3 && !(fire_striker && c.ledger.rank(owner) < c.ledger.rank(id()))) continue;         // the ants of a pick-up, a raid or a fight are not taken (the Fire Ant of the walls is, for the duel)
            cands.push_back(&a);
        }
        std::stable_sort(cands.begin(), cands.end(), [&](const AntView* x, const AntView* y) {
            const bool fx = on_fire && x->type == sim::AntType::Fire;             // (a target on a wall: only the Fire Ant's blow reaches it)
            const bool fy = on_fire && y->type == sim::AntType::Fire;
            if (fx != fy) return fx;
            const bool cx = x->type == sim::AntType::Combat;
            const bool cy = y->type == sim::AntType::Combat;
            if (cx != cy) return cx;
            return x->tile.chebyshev_dist(target->tile) < y->tile.chebyshev_dist(target->tile);
        });
        for (const AntView* a : cands) {
            if (f.defenders.size() >= wanted) break;
            if (!c.ledger.take(a->id, id())) continue;
            f.defenders[a->id] = Defender{};
            f.had_defenders = true;
        }
    }
    // Apply to every recruitment path, including self-defence and strength drafts.
    if (plan.r5_tactics) {
        const auto& own = c.map.hill(c.seat);
        for (auto it = f.defenders.begin(); it != f.defenders.end();) {
            const auto* ant = find_ant(v.mine(), it->first);
            if (ant && (standard_detail::protected_caster(v, tactics_, *ant) ||
                (tactics_.return_home_until.count(it->first) && !in_base(own, target->tile)) ||
                std::find(tactics_.retreat_requests.begin(), tactics_.retreat_requests.end(), it->first) != tactics_.retreat_requests.end())) {
                c.ledger.release(it->first, id());
                it = f.defenders.erase(it);
            } else ++it;
        }
    }
    if (mobile && tactics_.hole_anchor && target->tile.chebyshev_dist(defended->raid) > 5 &&
        f.defenders.erase(tactics_.hole_anchor)) {
        c.ledger.release(tactics_.hole_anchor, id());
    }
    if (!f.defenders.empty()) f.had_defenders = true;
    if (on_fire) {                                                               // (a target on a wall is struck by a Fire Ant alone: with none left in the hunt it is out of reach, as it was)
        bool fire_defender = false;
        for (const auto& d : f.defenders) {
            const AntView* a = find_ant(v.mine(), d.first);
            fire_defender = fire_defender || (a != nullptr && a->type == sim::AntType::Fire);
        }
        if (!fire_defender) {
            end = true;
            return;
        }
    }
    if (f.offence && f.defenders.empty() && now > f.started) {                  // nobody is left to hunt it (they were hurt, taken by a task of a higher rank or killed) and no free ant near it takes over: it is over, and the next one may begin
        if (plan.score_discipline && !f.hunt && (f.had_defenders || f.losses >= 1)) offence_pause_until_ = now + plan.skirmish_pause_ticks;
        end = true;
        return;
    }
    // who strikes next (health-aware fights): with a Combat Ant among the defenders only punches finish an ant (kill_plan), so an ant of an even number of hit points is struck by Combat Ants alone, one of
    // an odd number (3 or more) first by ONE other ant, the nearest, so that it is never left standing with one hit point; without a Combat Ant (or when pushing into water) everybody strikes
    uint32_t opener = 0;
    bool combat_only = false;
    if (plan.health_aware && !on_fire && target->hp >= 2 && w_blows == 0 && kill_now()) {
        bool any_combat = false;
        for (const auto& d : f.defenders) {
            const AntView* a = find_ant(v.mine(), d.first);
            any_combat = any_combat || (a != nullptr && a->type == sim::AntType::Combat);
        }
        if (any_combat && target->hp % 2 == 0) {
            combat_only = true;
        } else if (any_combat || f.vicinity) {
            int32_t best_d = 0;
            for (const auto& d : f.defenders) {
                const AntView* a = find_ant(v.mine(), d.first);
                if (a == nullptr || (any_combat && a->type == sim::AntType::Combat)) continue;
                const int32_t dist = a->tile.chebyshev_dist(target->tile);
                if (opener == 0 || dist < best_d) {
                    opener = a->id;
                    best_d = dist;
                }
            }
            combat_only = any_combat && opener == 0;
        }
    }
    // the orders: an ant that was never ordered, or is idle again after its blow, gets a new attack order (one order is one blow)
    if (plan.r5_tactics) {
        def_ptrs.clear();
        for (const auto& member : f.defenders) {
            const auto* ant = find_ant(v.mine(), member.first);
            if (ant) def_ptrs.push_back(ant);
        }
    }
    const AntView* lead = nullptr;
    // A flanked three-worker hunt has already staggered its first blows.
    // Let the waiting workers finish from their separate sides.
    const bool surrounded = f.vicinity && target->hp == 1 && flanked_by(target->tile, def_ptrs);
    if (plan.r5_tactics && def_ptrs.size() >= 2 && !opener && !surrounded) {
        const auto cost = [&](const AntView& ant) {
            const auto& order = f.defenders.at(ant.id);
            // Preserve the active opener until a hit, then prefer the staged partner.
            const bool active = order.ordered && !order.staging && !ant.idle();
            return ant.tile.chebyshev_dist(target->tile) * 4 - static_cast<int>(blow_damage(ant.type)) +
                   (active ? (in_hit_clip ? 100 : -100) : 0);
        };
        for (const auto* ant : def_ptrs) {
            if ((combat_only && ant->type != sim::AntType::Combat) || (on_fire && ant->type != sim::AntType::Fire)) continue;
            if (!lead || cost(*ant) < cost(*lead)) lead = ant;
        }
    }
    std::vector<sim::TileCoord> stands;
    std::vector<uint32_t> list;
    std::vector<uint32_t> follow;                                                // the ants that struck and are idle again: their click is a follow-up click (plan.hit_follow_up)
    for (auto& d : f.defenders) {
        const AntView* a = find_ant(v.mine(), d.first);
        if (a == nullptr) continue;
        if ((combat_only && a->type != sim::AntType::Combat) || (opener != 0 && a->id != opener)) continue;
        if (on_fire && a->type != sim::AntType::Fire) continue;                  // (the others wait where they stand until the blow has thrown the target off the wall)
        bool need = false;
        bool again = false;
        const bool stun_ready = (plan.r3_tactics || plan.r5_tactics) && a->state == sim::UnitState::Stunned;
        if (!d.second.ordered) need = a->takes_orders();
        else if (d.second.sent != kPending) need = again = (a->idle() || stun_ready) && now >= d.second.sent + kBlowTicks && !v.has_pending_path(d.first);
        else need = now > d.second.decided + 200;                                // an order that no fate was ever reported for
        if (commit && a->state == sim::UnitState::Walking && d.second.sent != kPending &&
            now >= d.second.sent + kBlowTicks && d.second.clicked != target->tile && !v.has_pending_path(d.first)) need = true;
        const auto dist = a->tile.chebyshev_dist(target->tile);
        const bool adjacent = plan.r5_tactics && dist <= 1 && a->takes_orders() && !in_hit_clip;
        if (adjacent && d.second.staging) need = true;
        const bool walking_only = !need;
        const auto approach = standard_detail::approach_tile_to(a->tile, target->tile);
        if (plan.r5_tactics) {
            if (v.has_pending_path(a->id)) continue;
            if (d.second.ordered && d.second.sent != kPending) {
                if (now < d.second.sent + 6u && !(adjacent && d.second.staging)) continue;
                if (d.second.staging && a->takes_orders() && (!lead || lead == a) && (dist <= 2 || in_hit_clip)) need = true;
            }
            if (a->state == sim::UnitState::Walking && dist >= 3 && (!lead || lead == a) &&
                d.second.sent != kPending && !standard_detail::push_risk(v, *a) && !in_hit_clip &&
                v.has_grid() && v.grid().terrain_class_at(a->tile) == sim::movement::kTerrainMud) need = true;
        }
        // (a target in its hit clip is not ordered at: the order would be refused and the ant would stand in the can't-go clip. With plan.hit_in_clip an ant that stands two tiles or more from it is: its walk to
        // the target's tile takes longer than the rest of the clip, as a person clicks during the clip)
        if (!need || (in_hit_clip && !(plan.r5_tactics && stun_ready) && !(plan.hit_in_clip && a->tile.chebyshev_dist(target->tile) >= kInClipDistance))) continue;
        // (r4_tactics) Water-edge approach guard: never walk onto a water-backed tile to trade blows; flank to a landward neighbor first.
        if (plan.r5_tactics) {
            const TradeEvaluator evaluator{v};
            const bool failed_stage = d.second.staging && !d.second.ordered;
            sim::TileCoord stage = (adjacent || failed_stage || raid || commit) ? sim::TileCoord{-1, -1} :
                evaluator.regroup_tile(*a, *target, def_ptrs, plan.skirmish_enemy_cap);
            if (stage.x >= 0 && (!v.has_grid() || !MapInfo::walkable(v.grid(), c.seat, stage, v.walk_context()) ||
                                v.grid().has_bomb_at(stage) || standard_detail::occupied(v, stage))) continue;
            // At the hole both adjacent defenders already have distinct
            // contact tiles. Neither needs to walk through the other.
            const bool partner = lead && lead != a && dist >= 2 && !failed_stage && v.has_grid() &&
                lead->tile.chebyshev_dist(target->tile) <= 2 && lead->state != sim::UnitState::Stunned;
            // Far from contact, close directly behind the opener. Reserve
            // a distinct landing square only when the first blow is near.
            if (lead && lead != a && !failed_stage && dist >= 3 && lead->tile.chebyshev_dist(target->tile) > 2 &&
                stage.x < 0 && v.has_grid() && v.grid().in_bounds(approach) && !standard_detail::occupied(v, approach) &&
                !v.grid().has_bomb_at(approach) && !v.powerup_at(approach) &&
                MapInfo::walkable(v.grid(), c.seat, approach, v.walk_context())) stage = approach;
            if (partner && stage.x < 0) {
                const auto landing = knock_landing(v, *lead, *target).tile;
                const auto first = standard_detail::approach_tile_to(lead->tile, target->tile);
                int best = 10000;
                for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
                    const sim::TileCoord t{target->tile.x + x, target->tile.y + y};
                    if (t == first || t == landing || t == lead->tile || standard_detail::occupied(v, t) ||
                        !v.grid().in_bounds(t) || v.grid().has_bomb_at(t) || v.powerup_at(t) ||
                        !MapInfo::walkable(v.grid(), c.seat, t, v.walk_context()) ||
                        std::find(stands.begin(), stands.end(), t) != stands.end()) continue;
                    AntView probe = *a;
                    probe.tile = t;
                    if (standard_detail::push_risk(v, probe) || evaluator.score(probe, *target) <= -1000) continue;
                    const int cost = t.chebyshev_dist(a->tile) + 2 * t.chebyshev_dist(landing);
                    if (cost < best) { best = cost; stage = t; }
                }
            }
            const bool local_fire = std::any_of(v.fire_walls().begin(), v.fire_walls().end(), [&](const auto& wall) {
                return wall.tile.chebyshev_dist(a->tile) <= 3 || wall.tile.chebyshev_dist(target->tile) <= 3;
            });
            if (!adjacent && !failed_stage && stage.x < 0 && dist <= 3 && v.has_grid() && local_fire) {
                const auto side = evaluator.fire_safe_approach_tile(*a, *target);
                if (side.x < 0) continue;
                AntView from = *a;
                from.tile = standard_detail::approach_tile_to(a->tile, target->tile);
                AntView flank = *a;
                flank.tile = side;
                if (side != a->tile && evaluator.score(flank, *target) > evaluator.score(from, *target)) stage = side;
            }
            AntView probe = *a;
            probe.tile = approach;
            const bool kill = dist <= 1 && target->hp <= blow_damage(a->type) && !standard_detail::push_risk(v, *a, target->id);
            if (!kill && stage.x < 0 && (standard_detail::push_risk(v, probe) || standard_detail::push_risk(v, *a))) {
                stage = standard_detail::landward_attack_tile(v, c.seat, a->tile, *target);
                if (stage.x < 0 || stage == a->tile) continue;
            }
            if (stage.x >= 0) {
                if (walking_only) continue;
                probe.tile = stage;
                if (standard_detail::push_risk(v, probe) || v.grid().has_bomb_at(stage)) continue;
                stands.push_back(stage);
                c.orders.move({a->id}, stage, Priority::Urgent);
                d.second = Defender{now, kPending, true, true, stage, target->hp};
                continue;
            }
            const size_t head = c.orders.intents().size();
            if (!failed_stage && dist >= 3 && !standard_detail::push_risk(v, *a) &&
                standard_detail::try_mud_hump_chain(c, *a, approach, tactics_)) {
                const auto& first = c.orders.intents()[head].command;
                d.second = Defender{now, kPending, true, true, {first.tile_x, first.tile_y}, target->hp};
                continue;
            }
            if (walking_only) continue;
        } else if (plan.r4_tactics && a->type != sim::AntType::Swimmer && w_blows == 0u &&
                   !(dist <= 1 && target->hp <= blow_damage(a->type)) && standard_detail::water_backed(v, approach, *target)) {
            const auto land = standard_detail::landward_attack_tile(v, c.seat, a->tile, *target);
            if (land.x < 0) continue;
            if (land != a->tile) {
                c.orders.move({a->id}, land, Priority::Urgent);
                d.second = Defender{now, now, true, true, land, target->hp};
                continue;
            }
        }
        d.second.staging = false;
        d.second.ordered = true;
        d.second.decided = now;
        d.second.sent = kPending;
        d.second.clicked = target->tile;
        d.second.target_hp = target->hp;
        (again && plan.hit_follow_up ? follow : list).push_back(d.first);
    }
    if (!list.empty()) attacks.push_back(Attack{target->tile, std::move(list), false});
    if (!follow.empty()) attacks.push_back(Attack{target->tile, std::move(follow), true});
}

void FightTask::step(TaskContext& c) {
    const uint64_t now = c.view.tick();
    for (auto it = shunned_.begin(); it != shunned_.end();) {
        if (it->second <= now) it = shunned_.erase(it);
        else ++it;
    }
    if (tactics_.base_fire_in) {
        const auto& home = c.map.hill(c.seat);
        for (auto& entry : fights_) {
            auto& chase = entry.second;
            const auto* decoy = find_ant(c.view.others(), chase.target);
            if (!chase.fire || !decoy || decoy->tile.chebyshev_dist(home.origin) <= 7) continue;
            for (const auto& foe : c.view.others()) {
                if (foe.id == decoy->id || foe.team == c.view.ally() || foe.type != sim::AntType::Fire ||
                    (foe.tile.chebyshev_dist(home.origin) > 6 && foe.state != sim::UnitState::PlacingFire)) continue;
                chase.dead_end = true;
                chase.recall = true;
                for (const auto& d : chase.defenders) c.ledger.release(d.first, id());
                break;
            }
        }
    }
    if (tactics_.plan.r5_tactics) {
        const auto& home = c.map.hill(c.seat);
        const AntView* anchor = nullptr;
        auto& returns = tactics_.return_home_until;
        for (auto it = returns.begin(); it != returns.end();) {
            const auto* ant = find_ant(c.view.mine(), it->first);
            if (!ant || it->second <= now || ant->tile.chebyshev_dist(home.origin) <= 5) it = returns.erase(it);
            else ++it;
        }
        bool guard = false;
        for (const auto& e : c.view.others()) {
            if (!home.present || e.team == c.view.ally() || e.type != sim::AntType::Thief || !e.hp || e.holding ||
                e.tile.chebyshev_dist(home.raid) > 8 || !c.view.has_grid() || east_state(c.view.grid(), home).shut()) continue;
            if (e.tile.chebyshev_dist(home.raid) > 4 && std::any_of(c.view.piles().begin(), c.view.piles().end(),
                [&](const auto& p) { return p.anchor.chebyshev_dist(e.tile) <= 1; })) continue;
            guard = true;
        }
        if (guard && tactics_.plan.defenders > 0u) {
            for (const auto& a : c.view.mine()) {
                if (a.hp < 5 || a.holding || a.carried_points || a.type == sim::AntType::Thief ||
                    a.tile.chebyshev_dist(home.raid) > 14 || !can_strike(c.view, a, true)) continue;
                if (!anchor || a.id == tactics_.wall_keeper || a.tile.chebyshev_dist(home.raid) < anchor->tile.chebyshev_dist(home.raid)) anchor = &a;
                if (a.id == tactics_.wall_keeper) break;
            }
        }
        if (tactics_.incoming_raid_squad && tactics_.plan.defenders) {
            anchor = nullptr;
            for (const auto& a : c.view.mine()) {
                if (a.id == tactics_.wall_keeper || a.hp < 5 || a.holding || a.carried_points ||
                    (a.type != sim::AntType::Combat && a.type != sim::AntType::Fire)) continue;
                if (!anchor || (a.type == sim::AntType::Combat && anchor->type != a.type) ||
                    (a.type == anchor->type && a.tile.chebyshev_dist(home.raid) < anchor->tile.chebyshev_dist(home.raid))) anchor = &a;
            }
        }
        tactics_.hole_anchor = anchor ? anchor->id : 0u;
    }
    start_fights(c);
    start_fire_defence(c);
    start_intruder_fights(c);
    start_offence(c);
    std::vector<Attack> attacks;
    std::vector<uint32_t> recall_stop;
    // Resolve reachable finishes first so a healthy decoy with a lower
    // unit id cannot draft the only adjacent Combat Ant.
    std::vector<uint32_t> sequence;
    for (const auto& entry : fights_) sequence.push_back(entry.first);
    if (tactics_.plan.r5_tactics && sequence.size() > 1) {
        const auto rank = [&](uint32_t enemy) {
            const auto* foe = find_ant(c.view.others(), enemy);
            if (!foe || foe->hp > 4) return 2;
            for (const auto& ant : c.view.mine()) {
                if (ant.hp >= 3 && !ant.holding && ant.tile.chebyshev_dist(foe->tile) <= 3)
                    return foe->hp <= 2 ? 0 : 1;
            }
            return 2;
        };
        std::stable_sort(sequence.begin(), sequence.end(), [&](uint32_t x, uint32_t y) { return rank(x) < rank(y); });
    }
    for (const auto enemy : sequence) {
        auto it = fights_.find(enemy);
        bool end = false;
        run_fight(c, it->second, end, attacks);
        if (!end && tactics_.base_fire_in && !it->second.defenders.empty()) {
            const auto* foe = find_ant(c.view.others(), it->first);
            if (foe && foe->type == sim::AntType::Fire && foe->tile.chebyshev_dist(c.map.hill(c.seat).origin) <= 10)
                tactics_.fire_def_active = true;
        }
        if (end) {
            const bool recall = it->second.recall || (tactics_.plan.r4_tactics && !it->second.offence);
            for (const auto& d : it->second.defenders) {
                if (recall && (!tactics_.plan.r5_tactics || c.ledger.owner(d.first) == id())) {
                    const AntView* a = find_ant(c.view.mine(), d.first);
                    if (a != nullptr) {
                        if (tactics_.plan.r5_tactics && !it->second.offence) tactics_.return_home_until[a->id] = now + 60u;
                        bool near_foe_base = false;
                        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
                            if (t != c.seat && !(c.view.ally() < sim::MAX_PLAYERS && t == c.view.ally()) && c.map.hill(t).present) {
                                const HillInfo& fh = c.map.hill(t);
                                if (in_base(fh, a->tile) || (tactics_.plan.r3_tactics && a->tile.chebyshev_dist(fh.entrance) <= kBaseTiles + 3)) {
                                    near_foe_base = true;
                                    break;
                                }
                            }
                        }
                        if (near_foe_base && a->type != sim::AntType::Thief && !a->holding && a->carried_points == 0) {
                            tactics_.retreat_requests.push_back(a->id);
                        } else if (a->state == sim::UnitState::Walking || a->state == sim::UnitState::Attacking || c.view.has_pending_path(a->id)) {
                            recall_stop.push_back(a->id);
                        }
                    }
                }
                c.ledger.release(d.first, id());
            }
            fights_.erase(it);
        }
    }
    if (tactics_.plan.r5_tactics) {
        recall_stop.erase(std::remove_if(recall_stop.begin(), recall_stop.end(), [&](uint32_t ant) {
            if (c.ledger.owner(ant) == id()) return true;
            for (const auto& in : c.orders.intents()) {
                const auto& ids = in.command.ants;
                if (std::find(ids.begin(), ids.end(), ant) != ids.end()) return true;
            }
            return false;
        }), recall_stop.end());
    }
    if (!recall_stop.empty()) {
        std::sort(recall_stop.begin(), recall_stop.end());
        recall_stop.erase(std::unique(recall_stop.begin(), recall_stop.end()), recall_stop.end());
        c.orders.stop(recall_stop, Priority::Urgent);
    }
    for (const Attack& a : attacks) {
        c.orders.attack(a.ants, a.tile, Priority::Urgent, a.follow_up);
        ++attacks_ordered_;
    }
}

// ---- RetreatTask ----------------------------------------------------------------------------------------------------------------------------------------

void RetreatTask::finish(AntLedger& ledger) {
    for (const auto& j : jobs_) ledger.release(j.first, id());
    jobs_.clear();
}

void RetreatTask::step(TaskContext& c) {
    const BotView& v = c.view;
    const LevelPlan& plan = tactics_.plan;
    const HillInfo& own_hill = c.map.hill(c.seat);
    std::vector<uint32_t> requests = std::move(tactics_.retreat_requests);
    tactics_.retreat_requests.clear();
    std::map<uint32_t, sim::TileCoord> threats = std::move(tactics_.retreat_threats);
    tactics_.retreat_threats.clear();
    if (!plan.score_discipline || !plan.idle_swap || !v.has_grid() || !own_hill.present) {
        finish(c.ledger);
        return;
    }
    const uint64_t now = v.tick();
    const sim::Grid& grid = v.grid();
    const auto foe_base_team = [&](sim::TileCoord tile) -> uint8_t {
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            if (t == c.seat || (v.ally() < sim::MAX_PLAYERS && t == v.ally())) continue;
            if (c.map.hill(t).present && in_base(c.map.hill(t), tile)) return t;
        }
        return sim::MAX_PLAYERS;
    };
    const auto far_from_enemy_base = [&](uint8_t enemy_team, sim::TileCoord tile) -> bool {
        if (enemy_team >= sim::MAX_PLAYERS || !c.map.hill(enemy_team).present) return true;
        const HillInfo& h = c.map.hill(enemy_team);
        const int32_t margin = kBaseTiles + 4;
        return tile.x < h.origin.x - margin || tile.x > h.origin.x + 3 + margin ||
               tile.y < h.origin.y - margin || tile.y > h.origin.y + 3 + margin;
    };
    const sim::TileCoord safe_home = own_hill.queue;
    std::vector<uint32_t> go_queue;
    std::vector<uint32_t> go_heal;

    const int32_t home_comp = c.map.hill_component(c.seat);
    const auto on_home_land = [&](sim::TileCoord t) -> bool {
        return home_comp < 0 || c.map.ant_component(c.seat, t) == home_comp;
    };

    const auto issue_escape = [&](const AntView& a, Job& j) {
        if ((plan.r3_tactics || plan.r5_tactics) && a.state == sim::UnitState::Stunned) ++stun_cancels_;
        const bool can_walk_home = on_home_land(a.tile);
        const bool heal_mode = can_walk_home && a.hp <= 5u && v.hill_enterable() && (!tactics_.sealed_in || (plan.r5_tactics && a.type == sim::AntType::Fire));
        sim::TileCoord dest = heal_mode ? own_hill.entrance : safe_home;
        if (plan.r3_tactics && !can_walk_home) {
            const sim::TileCoord threat = j.has_threat ? j.threat : a.tile;
            dest = standard_detail::safe_escape_tile(v, c.seat, a.tile, threat, a.tile);
        } else if (plan.r3_tactics && j.has_threat && !heal_mode) {
            const bool on_mud = grid.in_bounds(a.tile) && grid.terrain_class_at(a.tile) == sim::movement::kTerrainMud;
            const bool threat_near = a.tile.chebyshev_dist(j.threat) <= 3;
            if (on_mud || threat_near) {
                dest = standard_detail::safe_escape_tile(v, c.seat, a.tile, j.threat, safe_home);
            }
        }
        if (plan.r3_tactics && grid.in_bounds(a.tile) && grid.terrain_class_at(a.tile) == sim::movement::kTerrainMud &&
            standard_detail::try_mud_hump_chain(c, a, dest, tactics_)) {
            ++mud_humps_;
            j.chain_until = tactics_.mud_hump_until.at(a.id);
            j.last_order = now;
            ++j.orders;
            return;
        }
        if (can_walk_home && dest == own_hill.entrance) {
            go_heal.push_back(a.id);
        } else if (can_walk_home && dest == safe_home) {
            go_queue.push_back(a.id);
        } else if (dest != a.tile) {
            c.orders.move({a.id}, dest, Priority::Urgent);
        }
        j.last_order = now;
        ++j.orders;
    };

    // 1. Update active retreats
    for (auto it = jobs_.begin(); it != jobs_.end();) {
        const AntView* a = find_ant(v.mine(), it->first);
        const bool owned = a != nullptr && c.ledger.owner(it->first) == id();
        if (!owned || a->holding || a->carried_points > 0) {
            if (owned) c.ledger.release(it->first, id());
            it = jobs_.erase(it);
            continue;
        }
        Job& j = it->second;
        const auto th_it = threats.find(it->first);
        if (th_it != threats.end()) {
            j.has_threat = true;
            j.threat = th_it->second;
        } else if (plan.r4_tactics && j.has_threat) {
            int32_t best_d = 4;
            for (const AntView& e : v.others()) {
                if ((v.ally() < sim::MAX_PLAYERS && e.team == v.ally()) || !standard_detail::threat_state(e.state)) continue;
                const int32_t d = e.tile.chebyshev_dist(a->tile);
                if (d < best_d) { best_d = d; j.threat = e.tile; }
            }
        }
        if (a->state == sim::UnitState::CantGo) {
            if (!j.cant_go) ++j.refused;
            j.cant_go = true;
        } else {
            j.cant_go = false;
        }
        const bool heal_home = plan.r5_tactics && a->hp <= 5u && v.hill_enterable() &&
                               (a->type == sim::AntType::Fire || !tactics_.sealed_in);
        const bool arrived = (!heal_home && a->tile.chebyshev_dist(safe_home) <= 4) || a->state == sim::UnitState::EnteringBase;
        const bool safe_and_done = now >= j.claimed + (j.enemy_team >= sim::MAX_PLAYERS ? 120u : 240u) && far_from_enemy_base(j.enemy_team, a->tile) &&
                                   enemy_strength(v, a->tile, 3, 0u, 2u, &tactics_.strikers, now).n == 0;
        if (arrived || (!heal_home && (safe_and_done || j.refused >= 2u || now >= j.claimed + 500u))) {
            c.ledger.release(it->first, id());
            it = jobs_.erase(it);
            continue;
        }
        const bool can_order = standard_detail::orderable_now(*a, plan.r3_tactics || plan.r5_tactics);
        const bool stunned_now = (plan.r3_tactics || plan.r5_tactics) && a->state == sim::UnitState::Stunned;
        const bool in_chain = plan.r3_tactics && now < j.chain_until && !stunned_now && !a->idle() && a->state != sim::UnitState::CantGo;
        const bool mud_rechain = plan.r3_tactics && !in_chain && grid.in_bounds(a->tile) && grid.terrain_class_at(a->tile) == sim::movement::kTerrainMud &&
                                 now >= j.last_order + 40u;
        const bool due = j.orders == 0 || stunned_now || (a->idle() && now >= j.last_order + 20u) || mud_rechain;
        if (can_order && !in_chain && due && (heal_home || j.orders < 8u)) {
            issue_escape(*a, j);
        }
        ++it;
    }

    // 2. Claim requested hand-offs from FightTask
    for (const uint32_t aid : requests) {
        if (jobs_.count(aid) != 0) continue;
        const AntView* a = find_ant(v.mine(), aid);
        if (a == nullptr || a->type == sim::AntType::Thief || a->holding || a->carried_points > 0) continue;
        if (plan.r3_tactics && !on_home_land(a->tile)) continue;
        const TaskId owner = c.ledger.owner(aid);
        if (owner == StandardBot::kIslands || owner == StandardBot::kExpedition) continue;
        if (owner != kNoTask && owner != id() && c.ledger.rank(owner) >= c.ledger.rank(id())) continue;
        if (!c.ledger.take(aid, id())) continue;
        Job j;
        j.enemy_team = foe_base_team(a->tile);
        j.claimed = now;
        const auto th_it = threats.find(aid);
        if (th_it != threats.end()) {
            j.has_threat = true;
            j.threat = th_it->second;
        }
        if (standard_detail::orderable_now(*a, plan.r3_tactics || plan.r5_tactics)) {
            issue_escape(*a, j);
        }
        jobs_[aid] = j;
        ++started_;
    }

    // 3. Proactively disengage any non-Thief own ant stranded inside an enemy base (wounded or alone against stronger enemies)
    //    or (r3_tactics) stunned on mud with an adjacent attacker pushing toward water.
    for (const AntView& a : v.mine()) {
        if (jobs_.count(a.id) != 0 || a.type == sim::AntType::Thief || a.holding || a.carried_points > 0) continue;
        if (!standard_detail::orderable_now(a, plan.r3_tactics || plan.r5_tactics)) continue;
        if (plan.r3_tactics && !on_home_land(a.tile)) continue;
        const TaskId owner = c.ledger.owner(a.id);
        if (owner != kNoTask && c.ledger.rank(owner) > 2u) continue;
        const uint8_t foe_team = foe_base_team(a.tile);
        bool endangered = false;
        sim::TileCoord threat_tile{-1, -1};
        if (foe_team < sim::MAX_PLAYERS) {
            endangered = a.hp <= 5u;
            if (!endangered) {
                size_t mates = 0;
                for (const AntView& m : v.mine()) {
                    if (m.id != a.id && !m.holding && m.hp >= kMinFightHp && m.tile.chebyshev_dist(a.tile) <= 2) ++mates;
                }
                if (mates == 0) {
                    Strength solo;
                    solo.add(a.hp, blow_damage(a.type));
                    const Strength nearby = enemy_strength(v, a.tile, 3, 0u, plan.skirmish_enemy_cap, &tactics_.strikers, now);
                    if (nearby.value() > solo.value()) endangered = true;
                }
            }
        } else if ((plan.r3_tactics && a.state == sim::UnitState::Stunned && grid.in_bounds(a.tile) &&
                    grid.terrain_class_at(a.tile) == sim::movement::kTerrainMud) ||
                   (plan.r4_tactics && a.type != sim::AntType::Swimmer)) {
            for (const AntView& e : v.others()) {
                if ((v.ally() < sim::MAX_PLAYERS && e.team == v.ally()) || !standard_detail::threat_state(e.state)) continue;
                const int32_t rad = (plan.r4_tactics && a.state != sim::UnitState::Stunned) ? (e.type == sim::AntType::Combat ? 2 : 1) : 2;
                if (e.tile.chebyshev_dist(a.tile) <= rad && standard_detail::water_push_danger(v, a, e)) {
                    endangered = true;
                    threat_tile = e.tile;
                    break;
                }
            }
        }
        if (!endangered) continue;
        if (!c.ledger.take(a.id, id())) continue;
        Job j;
        j.enemy_team = foe_team;
        j.claimed = now;
        if (threat_tile.x >= 0) {
            j.has_threat = true;
            j.threat = threat_tile;
        }
        issue_escape(a, j);
        jobs_[a.id] = j;
        ++started_;
    }

    if (!go_queue.empty()) {
        std::sort(go_queue.begin(), go_queue.end());
        c.orders.move(go_queue, safe_home, Priority::Urgent);
    }
    if (!go_heal.empty()) {
        std::sort(go_heal.begin(), go_heal.end());
        c.orders.move(go_heal, own_hill.entrance, Priority::Urgent);
    }
}

}  // namespace ants::ai
