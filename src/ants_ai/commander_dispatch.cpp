// Task dispatch: the ledger's role of an ant, island orders, the doorway and Task proposals.
#include "commander_state.hpp"

#include <algorithm>

#include "ants_ai/bomb_detour.hpp"

namespace ants::ai {

std::vector<const AntView*> CommanderBot::State::drown_fighters(const BotView& v) {
    std::vector<const AntView*> fighters;
    for (const auto& a : v.mine()) {
        if ((members[a.id].role == Role::Assault || a.type == Type::Combat) && !members[a.id].recovering &&
            members[a.id].action != Action::Heal) fighters.push_back(&a);
    }
    return fighters;
}

CommanderBot::State::Role CommanderBot::State::assignment(uint32_t id) const {
    const auto owner = ledger.owner(id);
    if (owner == raiders.id()) return Role::Thief;
    if (owner == field_work.id() || owner == breach.id() || flights.count(id)) return Role::Vault;
    if (owner == miners.id() || owner == traps.id()) return Role::Bomber;
    if (owner == crew.id()) return Role::Expedition;
    if (owner == ferry.id()) return Role::Ferry;
    if (owner == link.id()) return Role::Link;
    if (owner == tokens.id() || owner == recruits.id()) return Role::Recruit;
    const auto it = members.find(id);
    return it == members.end() ? Role::Economy : it->second.role;
}

bool CommanderBot::State::island_orders(const BotView& v, GatedOrders& out) {
    Orders scratch;
    TaskContext context{v, scratch, ledger, profile, *v.map(), v.seat()};
    if (!crossing.probe(context)) {
        staffed = ferrying = false;
        return false;
    }
    staffed = std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& a) {
        return a.type == Type::Swimmer && a.hp;
    }) >= 2;
    ferrying = serving(v, -1);
    const bool across = std::any_of(v.piles().begin(), v.piles().end(), [&](const PileView& p) {
        const auto* info = v.map()->pile(p.index);
        return info && !info->approach[v.seat()].reachable();
    });
    tactics.wants[static_cast<size_t>(Type::Swimmer)] = across ? 3 : 2;
    if (!connected && dispatch_task(headon, v, out)) return true;
    if (!sealed && !connected) {
        if (dispatch_task(strip, v, out)) return true;
        // Contest the exposed land pile before committing to the lake.
        if (!ferrying && !staffed) {
            for (const auto& p : v.piles()) {
                const auto* pile = v.map()->pile(p.index);
                if (!pile || (limits.count(p.index) && !limits.at(p.index))) continue;
                const auto& path = pile->approach[v.seat()];
                if (!path.reachable()) continue;
                if (!enemy_near(v, p.anchor, 13)) continue;   // an enemy within 13 tiles threatens the pile
                std::vector<uint32_t> ids;
                for (const auto& a : v.mine()) if (a.idle() && !a.holding && !v.has_pending_path(a.id)) ids.push_back(a.id);
                if (ids.empty()) continue;
                Orders rush;
                rush.move(ids, path.click);
                if (issue(v, out, rush.intents().front())) return true;
            }
        }
        return dispatch_task(ferry, v, out);
    }
    tactics.island_play = true;
    if (connected) {
        if (params.island_survival) {
            const size_t swimmers = static_cast<size_t>(std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& a) {
                return a.type == Type::Swimmer && a.hp > 0;
            }));
            // Keep early flower staging uncapped until our Swimmer fleet is built, then cap surplus staging at 400 ticks.
            {
                auto sp = recruits.params();
                sp.max_stage_ticks = swimmers >= 6u ? 400u : 0u;
                recruits.set_params(sp);
            }
            const bool has_walkers = swimmers < v.mine().size();
            const uint8_t target_swimmers = static_cast<uint8_t>(std::min<size_t>(8u, v.mine().size()));
            tactics.wants[static_cast<size_t>(Type::Swimmer)] = has_walkers ? target_swimmers : 0u;
            const bool swimmers_staffed = swimmers >= std::min<size_t>(4u, v.mine().size());
            // Gate endraid on connected maps until Swimmers are staffed, while preserving Phase 25's proven task order.
            tactics.endraid = swimmers_staffed && v.tick() >= tactics.plan.endraid_from;
            tactics.wants[static_cast<size_t>(Type::Thief)] = tactics.endraid ? 2u : 0u;
            tactics.plan.bridge_loaded = has_walkers && staffed && ferrying;
            raiders.set_launching(true);
            if (dispatch_task(raiders, v, out) || dispatch_task(tokens, v, out) || dispatch_task(link, v, out)) return true;
            if (dispatch_task(crew, v, out) || dispatch_task(miners, v, out)) return true;
            if ((has_walkers || tactics.endraid) && dispatch_task(recruits, v, out)) return true;
            return dispatch_task(traps, v, out);
        }
        tactics.wants[static_cast<size_t>(Type::Swimmer)] = 4;
        tactics.endraid = v.tick() >= tactics.plan.endraid_from;
        tactics.wants[static_cast<size_t>(Type::Thief)] = tactics.endraid ? 2 : 0;
        tactics.plan.bridge_loaded = staffed && ferrying;
        raiders.set_launching(true);
        if (dispatch_task(raiders, v, out) || dispatch_task(tokens, v, out) || dispatch_task(link, v, out)) return true;
        return dispatch_task(crew, v, out) || dispatch_task(miners, v, out) ||
               dispatch_task(recruits, v, out) || dispatch_task(traps, v, out);
    }
    tactics.surplus = harvest.unplaced();
    if (params.island_survival) {
        const size_t swimmers = static_cast<size_t>(std::count_if(v.mine().begin(), v.mine().end(), [](const AntView& a) {
            return a.type == Type::Swimmer && a.hp > 0;
        }));
        // Keep base wants[Swimmer]=3 so Expedition 1 flies 3+2=5 ants and finishes cleanly, then rows_swimmers=8
        // and island_swarm_swimmers=8 convert the remaining colony via open corner rows and flower strips.
        tactics.wants[static_cast<size_t>(Type::Swimmer)] = 3u;
        {
            auto sp = recruits.params();
            sp.max_stage_ticks = 0u;
            recruits.set_params(sp);
        }
        tactics.plan.fire_hats = false;
        tactics.plan.bridge_loaded = false;
        raiders.set_launching(true);
        uint64_t food_points = 0;
        for (const PileView& p : v.piles()) {
            food_points += p.lunchbox ? 0u : static_cast<uint64_t>(p.remaining) * p.value;
        }
        tactics.late = scarce || food_points <= tactics.plan.endraid_food;
        const bool fleet_ready = swimmers >= std::min<size_t>(6u, v.mine().size()) ||
                                 (swimmers >= 4u && (v.tick() >= 5400u || tactics.late));
        tactics.endraid = raid.x >= 0 && v.ticks_left() > 2400u && fleet_ready &&
                          (tactics.late || v.tick() >= tactics.plan.endraid_from);
        tactics.wants[static_cast<size_t>(Type::Thief)] =
            tactics.endraid ? static_cast<uint8_t>(tactics.plan.endraid_thieves) : 0u;
    } else {
        tactics.plan.bridge_loaded = staffed && ferrying && std::any_of(v.mine().begin(), v.mine().end(),
            [](const AntView& a) { return a.holding && a.type != Type::Swimmer && a.idle(); });
        raiders.set_launching(true);
        tactics.endraid = raid.x >= 0 && (scarce || (staffed && ferrying));
        tactics.wants[static_cast<size_t>(Type::Thief)] = tactics.endraid ? 2 : 0;
    }
    if (staffed && defend_until > v.tick() && raid.x >= 0) {
        const auto site = choke(v);
        for (const auto& a : v.mine()) {
            if (a.type != Type::Bomber || a.holding || !a.idle() || v.has_pending_path(a.id) ||
                v.map()->ant_component(v.seat(), a.tile) != v.map()->hill_component(v.seat()) ||
                members[a.id].retry > v.tick() || ledger.owner(a.id) == crew.id()) continue;
            if (cast(v, out, a, members[a.id], site, Action::Plant)) return true;
        }
    }
    // Fly the initial crew to the token row. Spare ants can then
    // recruit at flower drops while Swimmers maintain links, grab endraid Thief hats, bank, and ferry.
    return dispatch_task(crew, v, out) || dispatch_task(strip, v, out) || dispatch_task(miners, v, out) ||
           dispatch_task(recruits, v, out) || dispatch_task(link, v, out) || dispatch_task(raiders, v, out) ||
           (params.island_survival && tactics.endraid && dispatch_task(tokens, v, out)) ||
           (params.island_survival && deposit(v, out)) ||
           (params.island_survival && haul(v, out)) || dispatch_task(ferry, v, out) || dispatch_task(traps, v, out);
}

bool CommanderBot::State::deposit(const BotView& v, GatedOrders& out) {
    if (!v.hill_enterable()) return false;
    if (guide) {
        if (v.tick() < next_focus) return false;
        if (crossing.active() && std::none_of(v.mine().begin(), v.mine().end(), [&](const AntView& a) {
            return a.holding && a.tile.chebyshev_dist(queue_of(v)) <= 8;
        })) return false;
        return dispatch_task(doorway, v, out);
    }
    for (const auto& a : v.mine()) {
        if (!a.holding || !ready_after_blast(a) || v.has_pending_path(a.id)) continue;
        Orders bank;
        bank.move({a.id}, v.map()->hill(v.seat()).entrance, Priority::Urgent);
        if (issue(v, out, bank.intents().front())) return true;
    }
    return false;
}

bool CommanderBot::State::dispatch_task(Task& task, const BotView& v, GatedOrders& out) {
    Orders candidates;
    TaskContext context{v, candidates, ledger, profile, *v.map(), v.seat()};
    task.step(context);
    if (&task == &team_brawl) {
        // One adjacent fighter outweighs a short approach. Answering
        // damage is worth two adjacent fighters. Stable ties preserve order.
        auto rank = [&](const Intent& in) {
            const auto& c = in.command;
            if (c.type != sim::CommandType::GroupAttack) return -1;
            const Tile t{c.tile_x, c.tile_y};
            int score = 0;
            for (const auto& a : v.mine()) {
                if (std::find(c.ants.begin(), c.ants.end(), a.id) == c.ants.end()) continue;
                const int d = a.tile.chebyshev_dist(t);
                score += d <= 1 ? 100 : d <= 3 ? 50 : 1;
                if (team_brawl.answering(a.id)) score += 200;
            }
            if (brawling && params.smart_clicks && !focus.empty() && !c.ants.empty()) {
                size_t ov = 0;
                for (const uint32_t id : c.ants) {
                    if (std::find(focus.begin(), focus.end(), id) != focus.end()) ++ov;
                }
                if (ov == c.ants.size() || ov >= 2u) score += 40;
            }
            return score;
        };
        auto& offers = candidates.edit();
        std::stable_sort(offers.begin(), offers.end(), [&](const Intent& a, const Intent& b) { return rank(a) > rank(b); });
        for (auto& in : offers) if (in.command.type == sim::CommandType::GroupAttack) in.follow_up = true;
    }
    // GateTask emits takeovers before entry. With one click, admit the
    // entrance first and let the task re-evaluate unissued slots.
    if (&task == &doorway) std::reverse(candidates.edit().begin(), candidates.edit().end());
    // Release unissued proposals without teaching the task that the
    // destination was bad. Only issue() can consume the current click.
    uint32_t accepted = 0;
    for (const auto& in : candidates.intents()) {
        if (in.chain && in.chain == accepted) continue;
        Intent prop = in;
        bool filtered_walk = false;
        // Phase 26: on connected island maps, filter non-Swimmer harvest intents by ant_component / live walk so
        // HarvestTask rotates cleanly instead of looping "no_walk" rejections.
        if (params.island_survival && connected && &task == &harvest && prop.command.type == sim::CommandType::GroupMove &&
            !prop.chain && !prop.pickup && !prop.command.ants.empty()) {
            const Tile target_tile{prop.command.tile_x, prop.command.tile_y};
            if (target_tile != v.map()->hill(v.seat()).entrance && !v.grid().has_bomb_at(target_tile)) {
                const int32_t target_comp = v.map()->ant_component(v.seat(), target_tile);
                std::vector<uint32_t> ok_ants;
                ok_ants.reserve(prop.command.ants.size());
                for (const uint32_t id : prop.command.ants) {
                    const auto it = std::find_if(v.mine().begin(), v.mine().end(), [id](const AntView& a) { return a.id == id; });
                    if (it == v.mine().end() || it->type == Type::Swimmer) {
                        ok_ants.push_back(id);
                        continue;
                    }
                    const int32_t ant_comp = v.map()->ant_component(v.seat(), it->tile);
                    if ((target_comp >= 0 && ant_comp == target_comp) ||
                        EngineWalks(v).click(*it, target_tile) != EngineWalks::Walk::None) {
                        ok_ants.push_back(id);
                    }
                }
                if (ok_ants.empty()) {
                    filtered_walk = true;
                } else {
                    prop.command.ants = std::move(ok_ants);
                }
            }
        }
        const bool answer = &task == &team_brawl && !prop.command.ants.empty() && team_brawl.answering(prop.command.ants.front());
        bool split = false;
        if (!answer && &task == &team_brawl && v.ally() >= sim::MAX_PLAYERS && v.others().size() == 1 &&
            v.mine().size() > 1 && prop.command.type == sim::CommandType::GroupAttack && prop.command.ants.size() == 1) {
            // Only wait to group up when a second living ally shares the same walkable component (prevents 187
            // starvation if a 2nd ant is stranded across water/walls while keeping same-component 2v1 packs intact).
            const uint32_t lone_id = prop.command.ants.front();
            const auto lit = std::find_if(v.mine().begin(), v.mine().end(), [lone_id](const AntView& a) { return a.id == lone_id; });
            if (lit != v.mine().end()) {
                const int32_t comp = v.map()->ant_component(v.seat(), lit->tile);
                split = std::any_of(v.mine().begin(), v.mine().end(), [&](const AntView& u) {
                    if (u.id == lone_id || !u.hp) return false;
                    return comp < 0 || v.map()->ant_component(v.seat(), u.tile) == comp;
                });
            }
        }
        if (!filtered_walk && !split && issue(v, out, prop, &candidates)) {
            accepted = prop.chain;
            if (answer) reflex = response = true;
        } else {
            task.on_command(in.command, (&task == &doorway || filtered_walk) ? Fate::Filtered : Fate::Expired, v.tick());
        }
    }
    return !out.intents().empty();
}

bool CommanderBot::State::dispatch_explore(const BotView& v, GatedOrders& out) {
    Orders candidates;
    TaskContext context{v, candidates, ledger, profile, *v.map(), v.seat()};
    explore.step(context);
    for (const auto& in : candidates.intents()) {
        if (!issue(v, out, in, &candidates)) {
            explore.on_command(in.command, Fate::Filtered, v.tick());
        }
    }
    return !out.intents().empty();
}

}  // namespace ants::ai
