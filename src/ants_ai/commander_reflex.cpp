// Contact reflexes: hits we took, retaliation, adjacent strikes, hat claims and the hunt.
#include "commander_state.hpp"

#include <algorithm>
#include <tuple>

#include "ants_ai/knock.hpp"
#include "commander_util.hpp"

namespace ants::ai {

using commander_util::centroid;
using commander_util::power;

void CommanderBot::State::observe_hits(const BotView& v) {
    for (auto it = struck.begin(); it != struck.end();) {
        if (it->second.until <= v.tick()) it = struck.erase(it);
        else ++it;
    }
    for (const auto& hit : tactics.memory.hits()) {
        const auto prev = previous_tiles.find(hit.ant);
        if (!hit.hp_now || prev == previous_tiles.end()) continue;
        const auto rank = [&](const AntView& e) {
            return std::make_tuple(e.state != sim::UnitState::Attacking, e.type != Type::Combat,
                blows_to_kill(e.hp, blow_damage(hit.type)), e.tile.chebyshev_dist(prev->second), e.id);
        };
        const AntView* best = nullptr;
        for (const AntView* e : enemies(v)) {
            if (e->tile.chebyshev_dist(prev->second) > 2) continue;
            if (!best || rank(*e) < rank(*best)) best = e;
        }
        if (best) struck[hit.ant] = {best->id, v.tick() + 40 + profile.reaction_delay};
    }
    previous_tiles.clear();
    for (const auto& a : v.mine()) previous_tiles.emplace(a.id, a.tile);
}

bool CommanderBot::State::attacking_squad(uint32_t enemy, const std::vector<const AntView*>& fighters) const {
    return std::any_of(fighters.begin(), fighters.end(), [&](const AntView* a) {
        const auto it = struck.find(a->id);
        return it != struck.end() && it->second.enemy == enemy;
    });
}

bool CommanderBot::State::retaliate(const BotView& v, Orders& out) {
    for (const auto& a : v.mine()) {
        const auto it = struck.find(a.id);
        if (it == struck.end() || a.holding || a.carried_points || pilot(a.id) || a.id == reset_ant ||
            !a.takes_orders() || members[a.id].recovering || members[a.id].action == Action::Heal) continue;
        for (const AntView* hostile : enemies(v)) {
            const auto& e = *hostile;
            if (e.id != it->second.enemy) continue;
            int odds = power(a);
            for (const auto& m : v.mine())
                if (m.id != a.id && !m.holding && !m.carried_points && m.tile.chebyshev_dist(e.tile) <= 1) odds += power(m);
            for (const auto& m : v.others()) {
                const int gap = m.tile.chebyshev_dist(e.tile);
                if (m.team != v.ally() && gap <= 2) odds -= power(m);
                if (m.team == v.ally() && !m.holding && !m.carried_points && gap <= 1) odds += power(m);
            }
            Orders reply;
            if (odds >= 0 && !on_mound(v.grid(), e.tile)) reply.attack({a.id}, e.tile, Priority::Urgent);
            else reply.move({a.id}, queue_of(v), Priority::Urgent);
            if (issue(v, out, reply.intents().front())) return true;
        }
    }
    return false;
}

bool CommanderBot::State::contact(const BotView& v, Orders& out) {
    // An escort formation owns the next strike while it can field a pair.
    if (v.tick() < next_contact || (can_escort && v.ally() >= sim::MAX_PLAYERS && !sealed)) return false;
    std::vector<const AntView*> targets;
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (!threat_ok(v, e, kTargetable)) continue;
        // Phase 20: an empty enemy Worker at a shared pile is not worth a harvester's time.
        if (!params.team_worker_fights && team_on(v) && e.type == Type::Worker && !e.holding) continue;
        targets.push_back(&e);
    }
    std::stable_sort(targets.begin(), targets.end(), [](const AntView* a, const AntView* b) {
        if ((a->type == Type::Thief) != (b->type == Type::Thief)) return a->type == Type::Thief;
        return a->hp < b->hp;
    });
    for (const auto* e : targets) {
        std::vector<uint32_t> ids;
        int odds = 0;
        for (const auto& a : v.mine()) {
            if (members[a.id].role != Role::Economy || a.tile.chebyshev_dist(e->tile) > 1 || a.holding || a.carried_points ||
                ledger.rank(ledger.owner(a.id)) > 1 || !a.idle() || v.has_pending_path(a.id)) continue;
            if (ids.size() >= profile.max_ants_per_command) break;
            ids.push_back(a.id);
            odds += power(a);
        }
        if (ids.empty()) continue;
        for (const auto& a : v.others()) {
            if (a.tile.chebyshev_dist(e->tile) > 2) continue;
            if (a.team != v.ally()) odds -= power(a);
            else if (!a.holding && !a.carried_points && a.tile.chebyshev_dist(e->tile) <= 1) odds += power(a);
        }
        if (odds < 0 || (odds == 0 && e->type != Type::Thief && v.ally() >= sim::MAX_PLAYERS)) continue;
        Orders hit;
        hit.attack(ids, e->tile, Priority::Urgent);
        if (issue(v, out, hit.intents().front())) {
            next_contact = v.tick() + 12;
            return true;
        }
    }
    return false;
}

bool CommanderBot::State::claim_adjacent(const BotView& v, Orders& out) {
    // With an active land supply team, leave recruitment to team_supplies.
    if (v.ally() < sim::MAX_PLAYERS && !sealed && !connected && !v.piles().empty()) return false;
    for (const auto& a : v.mine()) {
        if ((!a.idle() && a.state != sim::UnitState::Walking) || a.holding || a.carried_points ||
            ledger.rank(ledger.owner(a.id)) > 1 || v.has_pending_path(a.id) ||
            members[a.id].action != Action::Harvest || members[a.id].retry > v.tick()) continue;
        // Preserve walking harvest orders until an expedition needs a pilot.
        if (!sealed && !connected && !a.idle() && (ledger.owner(a.id) == harvest.id() ||
            !v.piles().empty())) continue;
        for (const auto& p : v.powerups()) {
            const auto tile = std::make_pair(p.tile.x, p.tile.y);
            if (p.standing_ant || a.tile.chebyshev_dist(p.tile) > 2 || p.kind == a.type ||
                claims[tile] > v.tick() || std::any_of(breakouts.begin(), breakouts.end(), [&](const Breakout& r) {
                    return p.tile == r.swimmer || p.tile == r.bomber;
                })) continue;
            if (v.ally() >= sim::MAX_PLAYERS && p.kind != Type::Swimmer && !v.piles().empty() &&
                (escort_opening || long_haul || minefield || ledger.owner(a.id) == harvest.id())) continue;
            const bool swim = p.kind == Type::Swimmer && water && (sealed || connected || crossing.active());
            if (a.type != Type::Worker && !(swim && a.type == Type::Bomber && !minefield)) continue;
            if (!swim && !(p.kind == Type::Combat && demand.fighters) &&
                !(p.kind == Type::Fire && demand.fire) && !(p.kind == Type::Bomber && demand.bombers) &&
                !(p.kind == Type::Thief && demand.thieves && raid.x >= 0)) continue;
            const auto count = std::count_if(v.mine().begin(), v.mine().end(),
                [&](const AntView& other) { return other.type == p.kind; });
            if (count >= (swim ? 4 : 1)) continue;
            Orders order;
            order.pick_up(a.id, p.tile);
            if (!issue(v, out, order.intents().front())) continue;
            claims[tile] = members[a.id].retry = v.tick() + 40;
            return true;
        }
    }
    return false;
}

bool CommanderBot::State::hunt(const BotView& v, Orders& out) {
    const auto& map = *v.map();
    const bool spare_workers = !params.team_worker_fights && team_on(v);
    // Phase 23 (combat_harvest): a Combat Ant may peel off its walk to food for a valuable enemy on its leash.
    const bool leash = leash_on(v);
    const int32_t combat_reach = leash ? std::max<int32_t>(4, static_cast<int32_t>(params.combat_leash)) : 4;
    const AntView* prey = nullptr;
    std::vector<uint32_t> pack;
    int best = 100000;
    for (const AntView* hostile : enemies(v)) {
        const auto& e = *hostile;
        if (!threat_ok(v, e, kTargetable)) continue;
        const auto side = map.ant_component(v.seat(), e.tile);
        const auto& enemy_home = map.hill(e.team);
        const bool stranded = side >= 0 && enemy_home.present && map.walking_cost(e.team, e.tile) < 0 &&
            side != map.hill_component(v.seat());
        int enemy = 0, friendly = 0;
        std::vector<const AntView*> ready;
        bool adjacent = false;
        for (const auto& a : v.mine()) {
            const auto d = a.tile.chebyshev_dist(e.tile);
            if (d > 1 && (minefield || ledger.rank(ledger.owner(a.id)) > 1 || flights.count(a.id))) continue;
            if (d > 1 && (side < 0 || map.ant_component(v.seat(), a.tile) != side ||
                d > (stranded ? 8 : a.type == Type::Combat ? combat_reach : 1))) continue;
            // Phase 20: in coordinated team play a Worker leaves an empty enemy Worker alone (team_worker_fights).
            if (spare_workers && a.type != Type::Combat && e.type == Type::Worker && !e.holding) continue;
            const bool intercept = a.type == Type::Combat && d <= 1 && e.type == Type::Thief;
            const bool peel = leash && a.type == Type::Combat && a.state == sim::UnitState::Walking &&
                members[a.id].action == Action::Harvest && v.tick() >= members[a.id].memory.peel_until &&
                (e.holding || e.carried_points || e.type != Type::Worker);
            if (a.holding || a.carried_points || (!a.idle() && !((intercept || peel) && a.takes_orders())) || v.has_pending_path(a.id) ||
                members[a.id].action == Action::Heal || ready.size() >= profile.max_ants_per_command) continue;
            ready.push_back(&a);
            friendly += power(a);
            adjacent |= d <= 1;
        }
        if (ready.empty()) continue;
        for (const AntView* other : enemies(v))
            if (other->tile.chebyshev_dist(e.tile) <= 3) enemy += power(*other);
        // Phase 20: allied fighters beside the prey join the odds, and their prey goes first.
        const bool joint = team_on(v) && ally_strength(v, e.tile, 1) > 0;
        if (team_on(v)) friendly += ally_strength(v, e.tile, static_cast<int32_t>(params.team_focus_radius));
        if (!adjacent && friendly < enemy) continue;
        const int cost = 10 * centroid(ready).chebyshev_dist(e.tile) + 30 * e.hp -
            (adjacent ? 500 : 0) - (stranded && e.type == Type::Thief ? 60 : 0) - (joint ? 40 : 0);
        if (cost >= best) continue;
        best = cost;
        prey = &e;
        pack.clear();
        for (auto* a : ready) pack.push_back(a->id);
    }
    if (!prey) return false;
    Orders order;
    order.attack(pack, prey->tile, Priority::Urgent, true);
    if (!issue(v, out, order.intents().front())) return false;
    target = prey->id;
    // A peeled Combat Ant walks at its prey now: no second peel click while it does.
    if (leash)
        for (const auto id : pack) members[id].memory.peel_until = v.tick() + 60;
    return true;
}

}  // namespace ants::ai
