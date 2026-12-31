#include "ants_ai/brawl_task.hpp"

#include <algorithm>
#include <array>

#include "ants_ai/bomb_detour.hpp"
#include "ants_ai/hazard_safety.hpp"
#include "ants_ai/tactics.hpp"

namespace ants::ai {

namespace {

constexpr int32_t kNoTile = -1;
constexpr uint64_t kCantGoWindow = 24;     // an attack that shows "can't go" within this many ticks of leaving was refused by the path finder
constexpr uint64_t kShunTicks = 300;       // ... twice within kRefusalWindow ticks, and the pair is left alone this long
constexpr uint64_t kRefusalWindow = 160;
constexpr uint64_t kAttackTicks = 600;     // an ant on its way to a victim is given this long before it is sent to another
constexpr uint64_t kRepositionTicks = 120; // maximum time a hazard-edge step-back stays active before rejoining the brawl
constexpr uint64_t kRepositionCooldown = 40;
constexpr uint64_t kPostKillWindow = 60;   // remembers a kill across the attacker's finishing Attacking clip
constexpr uint64_t kBrawlTrappedIdle = 160;
constexpr int64_t kFar = 1 << 20;          // the walk between two hills that no walk joins

const AntView* find_ant(const std::vector<AntView>& ants, uint32_t id) noexcept {
    const auto it = std::lower_bound(ants.begin(), ants.end(), id, [](const AntView& a, uint32_t want) { return a.id < want; });
    return it != ants.end() && it->id == id ? &*it : nullptr;
}

bool ally_of(const BotView& v, uint8_t team) noexcept { return v.ally() < sim::MAX_PLAYERS && team == v.ally(); }

// An isolated ant may need to disengage on open ground where the usual
// hazard-edge search deliberately returns no destination.
sim::TileCoord retreat_tile(const BotView& v, const AntView& a, const AntView* nearest,
                            sim::TileCoord t, const ReservedTiles& reserved_safe) {
    auto safe = nearest ? nearest->tile : sim::TileCoord{-1, -1};
    if (v.has_grid() && (!nearest || safe.chebyshev_dist(t) <= 1 || is_hazard_tile(v.grid(), safe, a.type)))
        safe = find_safe_inland_tile(v, v.seat(), a, reserved_safe);
    if (safe.x < 0 && v.has_grid()) {
        EngineWalks walks(v);
        int best = a.tile.chebyshev_dist(t);
        for (int y = a.tile.y - 3; y <= a.tile.y + 3; ++y) {
            for (int x = a.tile.x - 3; x <= a.tile.x + 3; ++x) {
                const sim::TileCoord step{x, y};
                if (step.chebyshev_dist(t) <= best || !v.grid().in_bounds(step) ||
                    is_hazard_tile(v.grid(), step, a.type) || v.powerup_at(step) ||
                    walks.click(a, step) != EngineWalks::Walk::Clear) continue;
                best = step.chebyshev_dist(t);
                safe = step;
            }
        }
    }
    return safe;
}

// The next arrangement of tour[1..] in lexicographic order (the first seat stays where it is; the tour has at least three seats), false after the last one: what std::next_permutation does there. It is
// written with indices because GCC 14 reads std's reversal of a vector of bytes as a write before the vector's start (-Wstringop-overflow, an error under -DANTS_WERROR=ON).
bool next_arrangement(std::vector<uint8_t>& tour) noexcept {
    const size_t last = tour.size() - 1;
    size_t i = last;
    while (i > 1 && tour[i - 1] >= tour[i]) --i;                          // the tail from i on is the last arrangement of its places
    if (i <= 1) return false;
    size_t j = last;
    while (tour[j] <= tour[i - 1]) --j;
    std::swap(tour[i - 1], tour[j]);
    for (size_t lo = i, hi = last; lo < hi; ++lo, --hi) std::swap(tour[lo], tour[hi]);
    return true;
}

}  // namespace

bool BrawlTask::pending(const Job& job, const Profile& profile, uint64_t now) const noexcept {
    if (job.kind == Kind::None || job.sent != kPending) return false;
    const uint64_t longest = profile.reaction_delay + profile.reaction_delay * profile.jitter_percent / 100u + profile.intent_ttl;
    return now <= job.decided + longest + 2u;
}

bool BrawlTask::shunned(uint32_t ant, uint32_t target, uint64_t now) const noexcept {
    const auto it = shun_.find({ant, target});
    return it != shun_.end() && now < it->second;
}

std::vector<uint8_t> BrawlTask::ring_of(const BotView& v, const MapInfo& map) {
    std::vector<uint8_t> seats;
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        if (v.rows()[t].present && map.hill(t).present) seats.push_back(t);
    }
    if (seats.size() < 3) return {};                                       // two seats have nobody else to name
    const auto between = [&](uint8_t a, uint8_t b) -> int64_t {            // the walk from hill to hill, both ways, whichever way it is asked
        const int32_t ab = map.walking_cost(a, map.hill(b).tile42);
        const int32_t ba = map.walking_cost(b, map.hill(a).tile42);
        return ab < 0 || ba < 0 ? kFar : (static_cast<int64_t>(ab) + ba) / 2;
    };
    // the shortest way round all the seats (the same sum both ways round); of equal ways the first one in the order of the seat numbers
    std::vector<uint8_t> tour = seats;
    std::vector<uint8_t> best = seats;
    int64_t best_cost = -1;
    do {
        int64_t cost = 0;
        for (size_t i = 0; i < tour.size(); ++i) cost += between(tour[i], tour[(i + 1) % tour.size()]);
        if (best_cost < 0 || cost < best_cost) {
            best_cost = cost;
            best = tour;
        }
    } while (next_arrangement(tour));
    return best;
}

uint8_t BrawlTask::prey_of(const BotView& v) const {
    const auto me = std::find(ring_.begin(), ring_.end(), v.seat());
    if (me == ring_.end()) return 255;
    std::array<bool, sim::MAX_PLAYERS> alive{};
    for (const AntView& e : v.others()) alive[e.team] = true;
    const size_t at = static_cast<size_t>(me - ring_.begin());
    for (size_t step = 1; step < ring_.size(); ++step) {
        const uint8_t t = ring_[(at + step) % ring_.size()];
        const TeamRow& row = v.rows()[t];
        if (row.present && !row.dropped && alive[t] && !ally_of(v, t)) return t;
    }
    return 255;
}

void BrawlTask::on_command(const sim::Command& command, Bot::Fate fate, uint64_t tick) {
    for (const uint32_t ant : command.ants) {
        const auto it = jobs_.find(ant);
        if (it == jobs_.end() || it->second.kind == Kind::None) continue;
        Job& job = it->second;
        if (job.sent != kPending) continue;
        if (command.tile_x != job.tile.x || command.tile_y != job.tile.y) continue;       // not this job's order
        if (fate == Bot::Fate::Sent) {
            job.sent = tick;
            if (params_.retaliate_ticks && answering(ant)) {
                chases_[ant].locked_until = tick + params_.retaliate_ticks;
                ++tunnel_breaks_;
            }
        } else job.kind = Kind::None;                                                        // it never left: the ant is asked again at the next look
    }
}

void BrawlTask::step(TaskContext& c) {
    const BotView& v = c.view;
    const uint64_t now = v.tick();
    const HillInfo& home = c.map.hill(c.seat);
    // the analysis of the map is made for plain walkers: on a level whose ants swim or walk through fire it says nothing about who can meet whom
    const bool walkers = v.default_ant_type() != sim::AntType::Swimmer && v.default_ant_type() != sim::AntType::Fire;
    if (params_.ring_bonus != 0 && !ring_built_) {
        ring_ = ring_of(v, c.map);
        ring_built_ = true;
    }
    const uint8_t prey = params_.ring_bonus != 0 ? prey_of(v) : uint8_t{255};

    for (auto it = jobs_.begin(); it != jobs_.end();) {
        if (find_ant(v.mine(), it->first) == nullptr) {
            if (params_.retaliate_ticks || params_.chase_timeout_ticks) chases_.erase(it->first);
            it = jobs_.erase(it);
        }
        else ++it;
    }
    for (auto it = reposition_cooldown_.begin(); it != reposition_cooldown_.end();) {
        if (now >= it->second || find_ant(v.mine(), it->first) == nullptr) it = reposition_cooldown_.erase(it);
        else ++it;
    }
    for (auto it = post_kill_.begin(); it != post_kill_.end();) {
        if (now > it->second + kPostKillWindow || find_ant(v.mine(), it->first) == nullptr) it = post_kill_.erase(it);
        else ++it;
    }
    for (auto it = attacking_since_.begin(); it != attacking_since_.end();) {
        const AntView* a = find_ant(v.mine(), it->first);
        if (a == nullptr || a->state != sim::UnitState::Attacking) it = attacking_since_.erase(it);
        else ++it;
    }
    for (const AntView& a : v.mine()) {
        if (a.state == sim::UnitState::Attacking) attacking_since_.try_emplace(a.id, now);
    }

    // an attack that left and was followed by "can't go" within a few ticks was refused: either no walk joins the two ants, or the victim was in a blow of another ant (engaged, in its hit clip), which
    // passes. A pair that is refused twice in a short time is left alone for a while
    for (const AntView& a : v.mine()) {
        const auto it = jobs_.find(a.id);
        if (it == jobs_.end()) continue;
        Job& job = it->second;
        if (job.kind != Kind::Attack || job.sent == kPending || a.state != sim::UnitState::CantGo || now > job.sent + kCantGoWindow || job.refused) continue;
        job.refused = true;
        const AntView* t = find_ant(v.others(), job.target);
        if (t != nullptr && (t->state == sim::UnitState::Flinch || t->state == sim::UnitState::Knockback || t->state == sim::UnitState::Attacking)) continue;
        Refusal& r = refusals_[{a.id, job.target}];
        r.count = now > r.last + kRefusalWindow ? 1u : r.count + 1u;
        r.last = now;
        if (r.count >= 2) shun_[{a.id, job.target}] = now + kShunTicks;
    }
    for (auto it = shun_.begin(); it != shun_.end();) {
        if (now >= it->second) it = shun_.erase(it);
        else ++it;
    }
    for (auto it = refusals_.begin(); it != refusals_.end();) {
        if (now > it->second.last + kRefusalWindow) it = refusals_.erase(it);
        else ++it;
    }

    // ---- the enemy ants that a blow can reach (attackable() leaves out the ally's; one that was struck stands again after its hit clip)
    std::vector<const AntView*> foes;
    for (const AntView& e : v.others()) {
        AntView probe = e;
        if (e.state == sim::UnitState::Flinch || e.state == sim::UnitState::Knockback) probe.state = sim::UnitState::Idle;
        if (attackable(v, probe)) foes.push_back(&e);
    }
    const auto foe_by_id = [&](uint32_t id) -> const AntView* {
        const AntView* e = find_ant(v.others(), id);
        return e != nullptr && std::binary_search(foes.begin(), foes.end(), e, [](const AntView* x, const AntView* y) { return x->id < y->id; }) ? e : nullptr;
    };

    // ---- my ants: the wounded go home; those that strike a victim stay in its pack; the rest are ready
    std::map<uint32_t, std::vector<uint32_t>> pack;                        // victim -> the ants that strike it
    std::vector<const AntView*> ready;
    std::vector<const AntView*> post_kill_hazard;
    std::vector<uint32_t> going_home;
    if (params_.retaliate_ticks) answering_.clear();
    ReservedTiles reserved_safe;
    for (const AntView& a : v.mine()) {
        Job& job = jobs_[a.id];
        if (a.hp <= params_.retreat_hp && v.hill_enterable()) {       // (no hill to heal in: in 187 now an ant cannot enter it, so a hurt ant fights on like any other)
            if (!a.takes_orders()) continue;
            if (job.kind != Kind::Home || (!pending(job, c.profile, now) && a.idle() && a.tile.chebyshev_dist(home.entrance) > 1)) going_home.push_back(a.id);
            continue;
        }
        if (job.kind == Kind::Home && a.hp < params_.return_hp && !a.idle()) continue;
        if (job.kind == Kind::Reposition) {
            const bool arrived = a.tile == job.tile;
            const bool still_moving = a.state == sim::UnitState::Walking || pending(job, c.profile, now);
            if (!arrived && still_moving && now < job.decided + kRepositionTicks) {
                reserved_safe.insert({job.tile.x, job.tile.y});
                continue;
            }
            job.kind = Kind::None;
        }
        if (params_.retaliate_ticks || params_.chase_timeout_ticks) {
            auto& chase = chases_[a.id];
            const auto* victim = job.kind == Kind::Attack ? foe_by_id(job.target) : nullptr;
            const auto hit = attackers_.find(a.id);
            const auto* attacker = hit == attackers_.end() ? nullptr : find_ant(v.others(), hit->second);
            const bool finish = victim && victim->hp <= 2 && a.tile.chebyshev_dist(victim->tile) <= 1;
            if (params_.retaliate_ticks && attacker && attacker->hp && attacker->team != v.ally() &&
                victim != attacker && !finish && now >= chase.locked_until && a.takes_orders()) {
                int friends = 0, enemies = 0;
                const AntView* nearest = nullptr;
                for (const auto& mate : v.mine()) {
                    if (mate.tile.chebyshev_dist(a.tile) <= 3) ++friends;
                    if (mate.id != a.id && (!nearest || mate.tile.chebyshev_dist(a.tile) < nearest->tile.chebyshev_dist(a.tile)))
                        nearest = &mate;
                }
                for (const auto& e : v.others()) {
                    if (!e.hp || e.tile.chebyshev_dist(a.tile) > 3) continue;
                    if (e.team == v.ally()) ++friends;
                    else ++enemies;
                }
                const auto t = attacker->tile;
                const bool blocked = !foe_by_id(attacker->id) || shunned(a.id, attacker->id, now) ||
                    (v.has_grid() && (v.grid().get_cell(t).base_owner_team != 255 ||
                    (a.tile.chebyshev_dist(t) > 1 && EngineWalks(v).special(a, t) != EngineWalks::Walk::Clear)));
                if (blocked || (a.hp <= 4 && enemies > 2 * friends)) {
                    const auto safe = retreat_tile(v, a, nearest, t, reserved_safe);
                    if (safe.x >= 0 && safe != a.tile) {
                        job = Job{Kind::Reposition, 0, safe, now, kPending, false};
                        c.orders.move({a.id}, safe, Priority::Urgent);
                        answering_.insert(a.id);
                        continue;
                    }
                } else {
                    job = Job{Kind::Attack, attacker->id, t, now, kPending, false};
                    c.orders.attack({a.id}, t, Priority::Urgent, true);
                    answering_.insert(a.id);
                    continue;
                }
            }
            if (victim && params_.chase_timeout_ticks) {
                const int gap = a.tile.chebyshev_dist(victim->tile);
                if (chase.target != victim->id || gap < chase.gap || victim->hp < chase.hp)
                    chase = {victim->id, gap, victim->hp, now, chase.locked_until};
                else if (!finish && now >= chase.progress + params_.chase_timeout_ticks) {
                    shun_[{a.id, victim->id}] = now + params_.chase_timeout_ticks;
                    chase.target = 0;
                    ++tunnel_breaks_;
                }
            } else chase.target = 0;
        }
        if (job.kind == Kind::Attack) {
            if (foe_by_id(job.target) != nullptr && now < job.decided + kAttackTicks && !shunned(a.id, job.target, now)) {
                pack[job.target].push_back(a.id);
                continue;
            }
            const AntView* raw_target = find_ant(v.others(), job.target);
            const bool target_killed = raw_target == nullptr ||
                                       raw_target->hp == 0 ||
                                       raw_target->state == sim::UnitState::Dead ||
                                       raw_target->state == sim::UnitState::Drowning ||
                                       (v.has_grid() && raw_target->type != sim::AntType::Swimmer &&
                                        v.grid().terrain_class_at(raw_target->tile) == sim::movement::kTerrainWater);
            job.kind = Kind::None;
            if (target_killed && params_.hazard_reposition) post_kill_[a.id] = now;
        }
        if (!a.takes_orders()) continue;
        if (params_.hazard_reposition && v.has_grid() && post_kill_.count(a.id) != 0 && on_hazard_edge(v.grid(), a.tile, a.type)) {
            post_kill_.erase(a.id);
            post_kill_hazard.push_back(&a);
            continue;
        }
        if (job.kind == Kind::March && (pending(job, c.profile, now) || (a.state == sim::UnitState::Walking && foes.empty()))) continue;
        ready.push_back(&a);
    }
    if (!post_kill_hazard.empty()) {
        for (const AntView* a : post_kill_hazard) {
            const sim::TileCoord safe = find_safe_inland_tile(v, c.seat, *a, reserved_safe);
            if (safe.x >= 0) {
                jobs_[a->id] = Job{Kind::Reposition, 0, safe, now, kPending, false};
                reposition_cooldown_[a->id] = now + kRepositionCooldown;
                c.orders.move({a->id}, safe, Priority::Urgent);
                reserved_safe.insert({safe.x, safe.y});
                ++repositions_;
                ++post_kill_repositions_;
            } else {
                ready.push_back(a);
            }
        }
    }
    if (!going_home.empty() && home.present) {
        for (const uint32_t id : going_home) {
            Job& job = jobs_[id];
            job = Job{Kind::Home, 0, home.entrance, now, kPending, false};
        }
        c.orders.move(going_home, home.entrance, Priority::Urgent);
    }

    // ---- the victims, the wounded and the near first
    struct Foe {
        const AntView* ant;
        int64_t score;
    };
    std::vector<Foe> order;
    std::map<uint32_t, int32_t> comp_of;                                   // own ant -> its walker component
    if (walkers) {
        for (const AntView* a : ready) comp_of[a->id] = c.map.ant_component(c.seat, a->tile);
    }
    const auto meets = [&](const AntView& a, const AntView& f) {           // whether a walk can join the ant to a tile beside the victim (the components of the start: a hint, the engine decides)
        if (v.has_grid() && a.type != sim::AntType::Fire && v.grid().in_bounds(f.tile) && v.grid().has_fire_at(f.tile))
            return false;
        if (!walkers) return true;
        const int32_t mine = comp_of[a.id];
        if (mine < 0) return false;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                if (c.map.component(c.seat, sim::TileCoord{f.tile.x + dx, f.tile.y + dy}) == mine) return true;
            }
        }
        return false;
    };
    const int32_t reach = v.has_grid()
        ? std::max<int32_t>(params_.reach_tiles, static_cast<int32_t>(std::max(v.grid().width(), v.grid().height())))
        : params_.reach_tiles;
    for (const AntView* f : foes) {
        int32_t nearest = 1 << 20;
        for (const AntView* a : ready) {
            if (shunned(a->id, f->id, now) || !meets(*a, *f)) continue;
            nearest = std::min(nearest, a->tile.chebyshev_dist(f->tile));
        }
        if (pack.find(f->id) != pack.end()) nearest = 0;
        if (nearest > reach) continue;
        // an enemy on the move is not caught by an order that names the tile it stands on: it is only struck when it is about to pass an ant
        if (f->state == sim::UnitState::Walking && nearest > 2) continue;
        order.push_back(Foe{f, -static_cast<int64_t>(nearest) * 10 - static_cast<int64_t>(f->hp) * static_cast<int64_t>(params_.hp_weight) + (f->team == prey ? static_cast<int64_t>(params_.ring_bonus) : 0)});
    }
    std::stable_sort(order.begin(), order.end(), [](const Foe& x, const Foe& y) { return x.score != y.score ? x.score > y.score : x.ant->id < y.ant->id; });

    std::set<uint32_t> fresh;                                              // ants given a victim at this look (their pack is ordered at once)
    const auto assign = [&](const AntView& a, const AntView& f) {
        pack[f.id].push_back(a.id);
        jobs_[a.id] = Job{Kind::Attack, f.id, f.tile, now, kPending, false};
        fresh.insert(a.id);
    };
    const auto load_of = [&](uint32_t victim) {
        const auto p = pack.find(victim);
        return static_cast<uint32_t>(p == pack.end() ? 0u : p->second.size());
    };

    const uint32_t per_target = params_.solo_ants != 0 && v.mine().size() <= params_.solo_ants ? 1u : params_.per_target;   // (a side of a few ants: one at a victim)

    // the packs: the victims in order, each with the nearest ready ants up to its cap
    for (const Foe& fo : order) {
        while (load_of(fo.ant->id) < per_target) {
            const AntView* pick = nullptr;
            int32_t pick_d = 1 << 20;
            for (const AntView* a : ready) {
                if (fresh.count(a->id) != 0 || shunned(a->id, fo.ant->id, now) || !meets(*a, *fo.ant)) continue;
                const int32_t d = a->tile.chebyshev_dist(fo.ant->tile);
                if (d <= reach && d < pick_d) {
                    pick = a;
                    pick_d = d;
                }
            }
            if (pick == nullptr) break;
            assign(*pick, *fo.ant);
        }
    }
    // the ready ants that found no place support the nearest fight (another blow on the same victim finishes it, and the ants round it shut its way home)
    std::vector<uint32_t> idle_left;
    for (const AntView* a : ready) {
        if (fresh.count(a->id) != 0) continue;
        const Foe* near = nullptr;
        int32_t near_d = 1 << 20;
        for (const Foe& fo : order) {
            if (shunned(a->id, fo.ant->id, now) || !meets(*a, *fo.ant)) continue;
            const int32_t d = a->tile.chebyshev_dist(fo.ant->tile);
            if (d < near_d && load_of(fo.ant->id) < params_.crowd) {
                near_d = d;
                near = &fo;
            }
        }
        if (near != nullptr) assign(*a, *near->ant);
        else idle_left.push_back(a->id);
    }

    // ---- the packs are ordered onto their victims: at once when an ant joined, and again when the victim was thrown to another tile (the orders of the pack name the tile it stood on) or an ant of the
    // pack stands idle after its blow
    for (auto& entry : pack) {
        const AntView* f = foe_by_id(entry.first);
        if (f == nullptr) continue;
        Fight& fight = fights_[entry.first];
        bool joined = false;
        bool idle_member = false;
        bool close = false;                                                // an enemy on the move is only chased by ants within two tiles of it: with a lead it is not caught
        bool prequeue_ready = false;
        const bool victim_in_clip = f->state == sim::UnitState::Flinch || f->state == sim::UnitState::Knockback;
        const auto can_prequeue_ant = [&](const AntView* m) -> bool {
            if (!params_.prequeue_follow_up || c.profile.follow_up_reaction < 3u || !victim_in_clip || m == nullptr) return false;
            if (m->state != sim::UnitState::Attacking || fight.tile.x < 0 || f->tile == fight.tile) return false;
            const int32_t dist = m->tile.chebyshev_dist(f->tile);
            const int32_t min_d = f->state == sim::UnitState::Knockback ? 3 : 2;
            if (dist < min_d || dist > 5 || m->tile.chebyshev_dist(fight.tile) > 1) return false;
            const uint64_t min_atk = m->type == sim::AntType::Combat ? 8u : 4u;
            const auto atk_it = attacking_since_.find(m->id);
            return atk_it != attacking_since_.end() && now >= atk_it->second + min_atk && !pending(jobs_[m->id], c.profile, now);
        };
        for (const uint32_t id : entry.second) {
            joined = joined || fresh.count(id) != 0;
            const AntView* m = find_ant(v.mine(), id);
            if (m == nullptr) continue;
            const bool ready_to_reply = (params_.retaliate_ticks || params_.prequeue_follow_up) && m->state == sim::UnitState::Stunned;
            idle_member = idle_member || ((m->idle() || ready_to_reply) && !pending(jobs_[id], c.profile, now));
            close = close || m->tile.chebyshev_dist(f->tile) <= 2;
            if (can_prequeue_ant(m)) prequeue_ready = true;
        }
        if (fight.hp_tick == 0 || f->hp < fight.last_hp) {
            fight.last_hp = f->hp;
            fight.hp_tick = now;
            fight.reorders = 0;
        }
        const bool moved = f->tile != fight.tile;
        uint64_t regap = params_.regap_ticks;
        if (close && f->hp > 1 && fight.reorders >= 5u && now >= fight.hp_tick + 80u) {
            // Break symmetric 1v1 adjacent-tile tail-chasing orbits: alternate seats hold briefly
            // so one ant stays put long enough for a strike to connect and shatter phase-lock.
            if (((now / 80u + static_cast<uint64_t>(c.seat)) & 1u) != 0u) regap += 20u;
        }
        const bool due = now >= fight.ordered + regap;
        const bool settled = f->state != sim::UnitState::Walking || (f->hp <= 1 && close);
        const bool normal_order = joined || (due && settled && (moved || idle_member)) || (prequeue_ready && due);
        const bool orbit_break = !normal_order && params_.prequeue_follow_up && close &&
                                 f->state == sim::UnitState::Walking && now >= fight.hp_tick + 60u &&
                                 now >= fight.ordered + 20u &&
                                 (((now / 60u + static_cast<uint64_t>(c.seat)) & 1u) == 0u);
        if (!normal_order && !orbit_break) continue;
        std::vector<uint32_t> ants;
        const AntView* lead_mover = nullptr;
        for (const uint32_t id : entry.second) {
            const AntView* m = find_ant(v.mine(), id);
            if (m == nullptr) continue;
            if (orbit_break) {
                // Only redirect the close chasing ant(s) (never send Stop, which locks out auto-engage for 2000ms).
                if (m->takes_orders() && m->tile.chebyshev_dist(f->tile) <= 2) {
                    ants.push_back(id);
                    if (!lead_mover) lead_mover = m;
                }
            } else if ((m->takes_orders() && (params_.retaliate_ticks || params_.prequeue_follow_up || m->state != sim::UnitState::Stunned)) ||
                       can_prequeue_ant(m)) {
                ants.push_back(id);
            }
        }
        if (ants.empty()) continue;
        bool sent_chord = false;
        if (orbit_break && lead_mover && v.has_grid()) {
            // Cut across symmetric 1v1 tail-chasing triangles via a 1-tile chord intercept GroupMove without Stop.
            const int32_t dx = (f->tile.x > fight.tile.x) - (f->tile.x < fight.tile.x);
            const int32_t dy = (f->tile.y > fight.tile.y) - (f->tile.y < fight.tile.y);
            const sim::TileCoord cand{f->tile.x + dx, f->tile.y + dy};
            const auto& grid = v.grid();
            if ((dx || dy) && cand != lead_mover->tile && cand != f->tile && grid.in_bounds(cand) &&
                !grid.has_fire_at(cand) && !grid.has_bomb_at(cand) && !v.powerup_at(cand) &&
                MapInfo::walkable(grid, c.seat, cand, v.walk_context())) {
                for (const uint32_t id : ants) {
                    Job& job = jobs_[id];
                    const uint64_t decided = job.kind == Kind::Attack && job.target == entry.first ? job.decided : now;
                    job = Job{Kind::Attack, entry.first, cand, decided, kPending, false};
                }
                c.orders.move(ants, cand, Priority::Urgent);
                sent_chord = true;
            }
        }
        if (!sent_chord) {
            for (const uint32_t id : ants) {
                Job& job = jobs_[id];
                const uint64_t decided = job.kind == Kind::Attack && job.target == entry.first ? job.decided : now;
                job = Job{Kind::Attack, entry.first, f->tile, decided, kPending, false};
            }
            const bool mark_follow_up = (params_.follow_up && !joined && idle_member) || (params_.follow_up && !joined && prequeue_ready) || orbit_break;
            c.orders.attack(ants, f->tile, Priority::Urgent, mark_follow_up);      // (a pack that struck and is idle again is clicked on again: the controller's follow-up lane)
        }
        fight.ordered = now;
        fight.tile = f->tile;
        if (!joined) ++fight.reorders;
    }
    for (auto it = fights_.begin(); it != fights_.end();) {
        if (pack.find(it->first) == pack.end()) it = fights_.erase(it);
        else ++it;
    }

    // ---- nobody to strike: march to the nearest enemy hill that a walk reaches (sweeping other reachable enemy hills if already standing at an empty one)
    std::set<uint32_t> marched;
    if (!idle_left.empty() && foes.empty()) {
        std::vector<std::pair<int32_t, sim::TileCoord>> enemy_hills;
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            const TeamRow& row = v.rows()[t];
            if (t == c.seat || !row.present || row.dropped || ally_of(v, t)) continue;
            const HillInfo& h = c.map.hill(t);
            if (!h.present || !home.present || (walkers && c.map.hill_component(t) != c.map.hill_component(c.seat))) continue;     // (a hill that no walk joins to the own is no goal)
            const int32_t d = home.origin.chebyshev_dist(h.origin);
            enemy_hills.emplace_back(d, h.tile42);
        }
        std::stable_sort(enemy_hills.begin(), enemy_hills.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        if (!enemy_hills.empty()) {
            std::map<std::pair<int32_t, int32_t>, std::vector<uint32_t>> groups;
            const size_t sweep_start = (static_cast<size_t>(now / 400u) + static_cast<size_t>(c.seat)) % enemy_hills.size();
            for (const uint32_t id : idle_left) {
                if (c.ledger.owner(id) != kNoTask) continue;
                Job& job = jobs_[id];
                const AntView* a = find_ant(v.mine(), id);
                if (a == nullptr) continue;
                sim::TileCoord dest = enemy_hills.front().second;
                if (a->tile.chebyshev_dist(dest) <= 2) {
                    if (enemy_hills.size() <= 1u) continue;
                    sim::TileCoord alt{kNoTile, kNoTile};
                    for (size_t k = 0; k < enemy_hills.size(); ++k) {
                        const sim::TileCoord cand = enemy_hills[(sweep_start + k) % enemy_hills.size()].second;
                        if (a->tile.chebyshev_dist(cand) > 2) {
                            alt = cand;
                            break;
                        }
                    }
                    if (alt.x == kNoTile) continue;
                    dest = alt;
                }
                if (params_.hazard_reposition && v.has_grid() && a->tile.chebyshev_dist(dest) <= 5 &&
                    !on_hazard_edge(v.grid(), a->tile, a->type) && on_hazard_edge(v.grid(), dest, a->type)) {
                    continue;
                }
                if (job.kind == Kind::March && job.sent != kPending && now < job.sent + params_.march_gap_ticks) continue;
                job = Job{Kind::March, 0, dest, now, kPending, false};
                groups[{dest.x, dest.y}].push_back(id);
                marched.insert(id);
            }
            for (const auto& kv : groups) {
                c.orders.move(kv.second, sim::TileCoord{kv.first.first, kv.first.second}, Priority::Normal);
            }
        }
    }
    // ---- visible reachable foes exist, but none qualified for a direct attack order (e.g. all are currently walking > 2 tiles away):
    // actively close distance toward the nearest reachable foe so bots never stall passively on opposite sides of the map.
    if (!idle_left.empty() && !foes.empty() && order.empty()) {
        std::map<std::pair<int32_t, int32_t>, std::vector<uint32_t>> groups;
        for (const uint32_t id : idle_left) {
            if (c.ledger.owner(id) != kNoTask) continue;
            const AntView* a = find_ant(v.mine(), id);
            if (a == nullptr || !a->takes_orders()) continue;
            const AntView* best_foe = nullptr;
            int64_t best_score = 0;
            for (const AntView* f : foes) {
                if (shunned(a->id, f->id, now) || !meets(*a, *f)) continue;
                const int32_t d = a->tile.chebyshev_dist(f->tile);
                if (d <= 2) continue;
                const int64_t ring_pref = (prey < sim::MAX_PLAYERS && f->team == prey) ? static_cast<int64_t>(params_.ring_bonus) : int64_t{0};
                const int64_t sc = -static_cast<int64_t>(d) * 10 + ring_pref;
                if (best_foe == nullptr || sc > best_score) {
                    best_foe = f;
                    best_score = sc;
                }
            }
            if (best_foe == nullptr) continue;
            Job& job = jobs_[id];
            if (job.kind == Kind::March && a->state == sim::UnitState::Walking &&
                job.tile.chebyshev_dist(best_foe->tile) <= 4) {
                marched.insert(id);
                continue;
            }
            if (job.kind == Kind::March && job.sent != kPending && now < job.sent + 24u) {
                marched.insert(id);
                continue;
            }
            const sim::TileCoord dest = best_foe->tile;
            job = Job{Kind::March, 0, dest, now, kPending, false};
            groups[{dest.x, dest.y}].push_back(id);
            marched.insert(id);
        }
        for (const auto& kv : groups) {
            c.orders.move(kv.second, sim::TileCoord{kv.first.first, kv.first.second}, Priority::Normal);
        }
    }
    // ---- idle hazard-edge repositioning & trapped-behind-bomb self-sacrifice
    {
        std::map<uint32_t, std::pair<sim::TileCoord, uint64_t>> next_idle;
        for (const uint32_t id : idle_left) {
            if (marched.count(id) != 0) continue;
            const AntView* a = find_ant(v.mine(), id);
            if (a == nullptr || !a->idle()) continue;
            const auto was = idle_since_.find(id);
            next_idle[id] = (was != idle_since_.end() && was->second.first == a->tile) ? was->second : std::make_pair(a->tile, now);
        }
        idle_since_ = std::move(next_idle);
    }
    if (params_.hazard_reposition && v.has_grid() && !idle_left.empty()) {
        for (const uint32_t id : idle_left) {
            if (marched.count(id) != 0) continue;
            if (reposition_cooldown_.count(id) != 0 && now < reposition_cooldown_[id]) continue;
            const AntView* a = find_ant(v.mine(), id);
            if (a == nullptr || !a->idle() || !a->takes_orders() || v.has_pending_path(id)) continue;
            const auto idle_it = idle_since_.find(id);
            if (a->hp <= 4 && idle_it != idle_since_.end() && now >= idle_it->second.second + kBrawlTrappedIdle) {
                const sim::TileCoord bomb = find_trapped_bomb_sacrifice(v, c.seat, *a);
                if (bomb.x >= 0) {
                    jobs_[id] = Job{Kind::Reposition, 0, bomb, now, kPending, false};
                    reposition_cooldown_[id] = now + kRepositionCooldown;
                    c.orders.move({id}, bomb, Priority::Normal);
                    ++sacrifices_;
                    continue;
                }
            }
            if (!on_hazard_edge(v.grid(), a->tile, a->type)) continue;
            const sim::TileCoord safe = find_safe_inland_tile(v, c.seat, *a, reserved_safe);
            if (safe.x < 0) continue;
            jobs_[id] = Job{Kind::Reposition, 0, safe, now, kPending, false};
            reposition_cooldown_[id] = now + kRepositionCooldown;
            c.orders.move({id}, safe, Priority::Normal);
            reserved_safe.insert({safe.x, safe.y});
            ++repositions_;
        }
    }
}

}  // namespace ants::ai
