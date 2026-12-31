// Phase 22 (#691) thief_guard and Phase 22.1's approach radar, from a human playtest on TREASURE that Phase 21
// lost 1,675 to 2,840:
//   - thief_guard: an enemy Thief within thief_guard_radius of our raid tile is swarmed on every map while we
//     have a bank to lose, before it steals: Combat Ants first, else up to thief_guard_workers empty Workers;
#include "commander_state.hpp"

#include <algorithm>
#include "commander_util.hpp"

namespace ants::ai {

using commander_util::power;

// Phase 22.1 approach radar: a human reads the minimap's moving dots, not a fixed ring around the hill. Each look
// records every visible enemy ant's distance to our raid tile; an ant whose last step took it nearer is closing.
// A sideways step (same distance, new tile) or kStillTicks without a step clears the flag: a kiting Thief hovers.
void CommanderBot::State::track_approach(const BotView& v, Tile raid_tile) {
    constexpr uint64_t kStillTicks = 32;
    std::map<uint32_t, Closing> next;
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (e.team == v.seat()) continue;
        Closing c;
        c.d = e.tile.chebyshev_dist(raid_tile);
        c.tile = e.tile;
        c.moved = v.tick();
        const auto it = radar.find(e.id);
        if (it != radar.end()) {
            if (it->second.tile == e.tile) {
                c.closing = it->second.closing && v.tick() <= it->second.moved + kStillTicks;
                c.moved = it->second.moved;
            } else {
                c.closing = c.d < it->second.d;
            }
        }
        next.emplace(e.id, c);
    }
    radar.swap(next);
}

// Phase 22: an enemy Thief closing on our hill is swarmed before it steals. Phase 21 only answered one on
// bridged maps, or after a theft; a human's Thief spam on TREASURE drained a bank whose Workers kept eating.
// Phase 22.1: the radar sees a Thief closing from 18 tiles and a pack of two or more closers closing from 20,
// so the guard stands before the front door is reached. A Thief hovering within the guard radius only gets
// Combat Ants (kiting it must not pull our Workers off food), and a gate shut by fire walls pulls no Worker
// for an empty-handed threat outside it.
bool CommanderBot::State::guard_hill(const BotView& v, Orders& out) {
    if (!params.thief_guard || v.game_mode() == sim::GameMode::Kills187) return false;
    const auto& home = v.map()->hill(v.seat());
    if (!home.present) return false;
    constexpr int32_t kThiefRadar = 18, kPackRadar = 20, kPackSpread = 8, kEmergency = 4;
    const auto radius = static_cast<int32_t>(params.thief_guard_radius);
    const auto closing = [&](const AntView& e) {
        const auto it = radar.find(e.id);
        return it != radar.end() && it->second.closing;
    };
    const AntView* thief = nullptr;
    bool incoming = false, pack = false;
    int32_t best = 1 << 20;
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (e.type != Type::Thief || !threat_ok(v, e, kSkipHats)) continue;
        // A Thief carrying loot drops it as a lunchbox when it dies: worth a few more tiles of chase.
        const bool loot = e.holding || e.carried_points;
        if (v.score() <= 0 && !loot) continue;
        const int32_t d = e.tile.chebyshev_dist(home.raid);
        const bool near_hill = d <= radius + (loot ? 4 : 0);
        const bool coming = (closing(e) && d <= kThiefRadar) || (near_hill && (loot || d <= kEmergency));
        if (!coming && !near_hill) continue;
        // An incoming Thief outranks a hovering one at any distance.
        const int32_t key = d + (coming ? 0 : 1 << 16);
        if (key < best) {
            best = key;
            thief = &e;
            incoming = coming;
        }
    }
    // A raid pack: two or more enemy ants closing on the hill within kPackSpread of each other. Its Thief is the
    // target, else its closest ant. In teams enemy Workers make no pack and only a bank threat (a Thief or loot in
    // the pack) pulls our Workers: on TINY 2v2 the walks of four enemy Workers to the food beside our hill read as
    // raids, and our Workers chased them off food (34 -> 10 of 40). Duels keep both (TREASURE seeds 1-60: 62 of
    // 120 so, 45 with the team rule, 57 without packs, 61 for Phase 22).
    const bool duel = v.ally() >= sim::MAX_PLAYERS;
    bool bank_threat = false;
    if (!incoming) {
        std::vector<std::pair<int32_t, const AntView*>> closers;
        for (const AntView* hostile : enemies(v)) {
            const auto& e = *hostile;
            if (e.team == v.seat() || (e.type == Type::Worker && !duel) || !closing(e) || !threat_ok(v, e, kSkipHats)) continue;
            const int32_t d = e.tile.chebyshev_dist(home.raid);
            if (d <= kPackRadar) closers.emplace_back(d, &e);
        }
        std::stable_sort(closers.begin(), closers.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
        bool pack_loot = false;
        for (const auto& lead : closers) {
            size_t members_near = 0;
            const AntView* pick = lead.second;
            for (const auto& r : closers) {
                if (r.second->tile.chebyshev_dist(lead.second->tile) > kPackSpread) continue;
                ++members_near;
                if (r.second->type == Type::Thief && pick->type != Type::Thief) pick = r.second;
                pack_loot = pack_loot || r.second->type == Type::Thief || r.second->holding || r.second->carried_points;
            }
            if (members_near < 2) {
                pack_loot = false;
                continue;
            }
            thief = pick;
            incoming = pack = true;
            bank_threat = duel || (pack_loot && v.score() > 0);
            break;
        }
    }
    // Guards whose Thief is gone go back to food (a lapsed HillGuard post may be renewed below).
    std::vector<uint32_t> lapsed;
    for (auto& [id, m] : members) {
        if (m.action != Action::Guard) continue;
        if (thief && v.tick() < m.retry) continue;
        if (thief) lapsed.push_back(id);
        m.action = Action::Harvest;
        m.retry = 0;
    }
    // A mound cannot be attacked. Wait one tile east of the open exit: standing on the exit itself would shut the
    // hole and pin the Thief, and its loot, on the mound for good.
    const auto exit_post = [&] {
        for (const auto t : east_tiles(home)) {
            const auto k = classify_tile(v.grid(), t);
            if (k != EastTile::Open && k != EastTile::Bare) continue;
            const Tile p{t.x + 1, t.y};
            const auto kp = classify_tile(v.grid(), p);
            return kp != EastTile::Open && kp != EastTile::Bare ? t : p;
        }
        return Tile{-1, -1};
    };
    // Stage 1C: a Combat Ant holding (or walking to) the post keeps it while the Thief stays on the mound, squad
    // member or not (a long walk has a pending path): the bounded HillGuard hold is renewed each look.
    if (thief && thief->tile == home.raid && on_mound(v.grid(), thief->tile)) {
        const Tile post = exit_post();
        for (const auto& a : v.mine()) {
            auto& m = members[a.id];
            const bool held = m.action == Action::Guard || std::count(lapsed.begin(), lapsed.end(), a.id) != 0;
            if (post.x < 0 || a.type != Type::Combat || !held) continue;
            if (a.tile.chebyshev_dist(post) > 2 && !(m.memory.walk_commit && m.memory.walk_goal == post)) continue;
            m.action = Action::Guard;
            m.retry = v.tick() + kGuardPostTicks;
        }
    }
    if (!thief || v.tick() < guard_after) return false;
    const bool loot = thief->holding || thief->carried_points;
    bool gate_closed = true;
    for (const auto t : east_tiles(home)) {
        const auto k = classify_tile(v.grid(), t);
        gate_closed = gate_closed && k != EastTile::Open && k != EastTile::Bare;
    }
    // Workers leave their food only for a real threat to the bank: a Thief coming in (or loot) through an open gate.
    // A pack of fighters alone gets our Combat Ants.
    const bool workers_ok = incoming && (loot || !gate_closed) && (!pack || bank_threat);
    const auto reach = static_cast<int32_t>(params.thief_guard_reach);
    const auto free_ant = [&](const AntView& a) {
        const auto& m = members[a.id];
        if (!a.takes_orders() || a.holding || a.carried_points || pilot(a.id) || a.id == reset_ant || m.recovering ||
            m.action == Action::Heal || m.playbook || (repairing && m.role == Role::Fire) || v.has_pending_path(a.id)) return false;
        if (params.peel_defense && v.tick() < m.memory.retreat_until) return false;
        if (leash_bars(v, a, *thief)) return false;   // Stage 1C: shun/leash as retaliate and hunt (doorstep excepted)
        const auto owner = assignment(a.id);
        return owner != Role::Vault && owner != Role::Expedition && owner != Role::Ferry && owner != Role::Link;
    };
    std::vector<std::pair<int32_t, const AntView*>> fighters, workers, specialists;
    const int32_t thief_d_raid = thief->tile.chebyshev_dist(home.raid);
    const int32_t my_bank = params.colony_hygiene ? v.individual_score() : v.score();
    // Only mobilize non-VIP specialists/carriers on open maps (never pull ISLANDS Swimmers off hauling/banking).
    const bool emergency_peel = params.peel_defense && !sealed && !connected && !island_token_map &&
        !gate_closed && workers_ok && (my_bank >= 50 || loot);
    for (const auto& a : v.mine()) {
        const int32_t d = a.tile.chebyshev_dist(thief->tile);
        if (d > reach || fire_tile_blocked(v, a, thief->tile) || !approach_safe(v, a, *thief)) continue;
        if (free_ant(a)) {
            if (a.type == Type::Combat) {
                if (a.hp >= 4) fighters.emplace_back(d, &a);
            } else if (a.type == Type::Worker && a.hp >= 3 &&
                       (members[a.id].action == Action::Harvest || members[a.id].action == Action::Guard)) {
                // Plain Workers back up the Thief guard first (P22.8).
                workers.emplace_back(d, &a);
            } else if (emergency_peel && a.hp >= 4 && !sole_fire_vip(v, a) &&
                       (members[a.id].action == Action::Harvest || members[a.id].action == Action::Guard)) {
                specialists.emplace_back(d, &a);
            }
        } else if (emergency_peel && thief_d_raid <= 4 && (a.holding || a.carried_points) &&
                   a.hp >= 4 && a.takes_orders() && !pilot(a.id) && a.id != reset_ant &&
                   !v.has_pending_path(a.id) && a.tile.chebyshev_dist(home.raid) <= 5 &&
                   !members[a.id].recovering && members[a.id].action != Action::Heal && !sole_fire_vip(v, a)) {
            specialists.emplace_back(d + 4, &a);
        }
    }
    const auto near = [](const auto& x, const auto& y) { return x.first < y.first; };
    std::stable_sort(fighters.begin(), fighters.end(), near);
    std::stable_sort(workers.begin(), workers.end(), near);
    std::stable_sort(specialists.begin(), specialists.end(), near);
    std::vector<const AntView*> squad;
    for (const auto& f : fighters)
        if (squad.size() < profile.max_ants_per_command) squad.push_back(f.second);
    // Combat Ants that cannot intercept quickly get help from the nearest empty Workers.
    const bool quick = !fighters.empty() && fighters.front().first <= 4;
    size_t pulled = 0;
    if (!quick && workers_ok) {
        for (const auto& w : workers) {
            if (pulled >= params.thief_guard_workers || squad.size() >= profile.max_ants_per_command) break;
            squad.push_back(w.second);
            ++pulled;
        }
        // Phase 26.3: when 0 Combat Ants and 0 plain Workers are free while a Thief threatens an open bank,
        // mobilize non-VIP specialists (and carriers right beside the raid tile) so the colony never watches passively.
        if (fighters.empty() && workers.empty() && emergency_peel) {
            for (const auto& sp : specialists) {
                if (squad.size() >= profile.max_ants_per_command) break;
                squad.push_back(sp.second);
            }
        }
    }
    if (squad.empty()) return false;
    // Workers never walk into an escort that outweighs them — except desperation doorstep peel at <=3 tiles from our raid tile.
    int32_t ours = 0;
    for (const auto* a : squad) ours += power(*a);
    const bool doorstep_desperation = emergency_peel && thief_d_raid <= 3;
    if (!doorstep_desperation && ours + ally_strength(v, thief->tile, 2) < enemy_strength(v, thief->tile, 2)) return false;
    // Stage 1C: each guard already settled (striking the Thief, standing at the post) or on a committed walk keeps
    // its order; only the rest are clicked, in squad order (the shared walk_held replaces the all-guards check).
    const bool mound = on_mound(v.grid(), thief->tile);
    Tile post{-1, -1};
    if (mound) {
        if (thief->tile != home.raid) return false;
        post = exit_post();
        if (post.x < 0) return false;
    }
    std::vector<uint32_t> ids;
    for (const auto* a : squad) {
        const bool settled = mound ? a->tile.chebyshev_dist(post) <= 2
                                   : a->state == sim::UnitState::Attacking && a->tile.chebyshev_dist(thief->tile) <= 1;
        if (!settled && !walk_held(v, *a, thief, mound ? post : Tile{-1, -1})) ids.push_back(a->id);
    }
    if (ids.empty()) return false;
    Orders order;
    if (mound) {
        order.move(ids, post, Priority::Urgent);
    } else {
        pending_attack_anchor = home.raid;
        pending_attack_leash = 12;
        order.attack(ids, thief->tile, Priority::Urgent, same_victim(v, ids, *thief));
    }
    if (!issue(v, out, order.intents().front())) return false;
    commit_walks(v, mound ? 0u : thief->id);
    for (const uint32_t id : last_issued_ants) {
        auto& m = members[id];
        const AntView* a = nullptr;
        for (const auto* s : squad) if (s->id == id) a = s;
        if (a == nullptr) continue;
        if (mound && a->type == Type::Combat && (m.action == Action::Harvest || m.action == Action::Guard)) {
            // Stage 1C: a bounded HillGuard post: combat()/pursue() leave it while the Thief stays at the door.
            m.action = Action::Guard;
            m.retry = v.tick() + kGuardPostTicks;
        } else if (a->type != Type::Combat && m.action == Action::Harvest) {
            // The harvest leaves a guard alone until the Thief is gone or the chase runs out.
            m.action = Action::Guard;
            m.retry = v.tick() + 200;
        }
    }
    guard_after = v.tick() + 40;
    ++(pack ? stats.raid_pack_guards : stats.thief_guards);
    stats.thief_guard_workers += pulled;
    return true;
}

}  // namespace ants::ai
