#pragma once

// The SHOVER of the bench (arena-only kind "shover"; TEST-ONLY, never in the registry): shoreline knockback specialist
// (Phase 26.2, Refs #724). Grabs up to 2 Combat hats, positions behind non-Swimmer opponents near water using exact
// 4-tile knock_flight() / kill_shot() physics to execute instant shoreline drownings, and harvests with spare Workers.

#include <algorithm>
#include <cstdint>
#include <map>
#include <vector>

#include "ants_ai/bot.hpp"
#include "ants_ai/bot_view.hpp"
#include "ants_ai/gate_task.hpp"
#include "ants_ai/knock.hpp"
#include "ants_ai/map_info.hpp"
#include "ants_ai/standard_bot.hpp"
#include "ants_ai/tactics.hpp"
#include "ants_ai/tasks.hpp"

namespace ants::ai::bench {

class ShoverBot final : public Bot {
public:
    explicit ShoverBot(Level level = Level::Hard)
        : harvest_(StandardBot::kHarvest, harvest_params_for(level)),
          gate_(StandardBot::kGuard, gate_params_for(level)) {}

    const char* kind() const noexcept override { return "shover"; }

    void start(const BotContext& context) override {
        seat_ = context.seat;
        profile_ = context.profile;
        map_ = context.map;
        ledger_.set_rank(StandardBot::kHarvest, 1);
        ledger_.set_rank(StandardBot::kGuard, 2);
        ledger_.set_rank(kShove, 5);
    }

    void think(const BotView& view, Orders& orders) override {
        const MapInfo* map = view.map() != nullptr ? view.map() : map_;
        if (map == nullptr || !view.has_grid()) return;
        const sim::Grid& grid = view.grid();
        const uint64_t now = view.tick();
        if (view.invite_from() < sim::MAX_PLAYERS && now >= deny_after_) {
            orders.deny(view.invite_from());
            deny_after_ = now + 100;
        }
        ledger_.forget_missing(view.mine());
        const HillInfo& home = map->hill(seat_);

        for (auto it = taking_.begin(); it != taking_.end();) {
            const AntView* a = find_ant(view.mine(), it->first);
            if (a == nullptr || a->type != sim::AntType::Worker || now > it->second.since + 650) {
                ledger_.release(it->first, kShove);
                it = taking_.erase(it);
            } else {
                ++it;
            }
        }
        for (const AntView& a : view.mine()) {
            if (a.type == sim::AntType::Combat) {
                ledger_.take(a.id, kShove);
            } else if (taking_.count(a.id) == 0 && ledger_.owner(a.id) == kShove) {
                ledger_.release(a.id, kShove);
            }
        }

        // 1. Recruit up to 2 Combat Ants.
        size_t combats = 0;
        for (const AntView& a : view.mine()) combats += a.type == sim::AntType::Combat ? 1u : 0u;
        combats += taking_.size();
        if (combats < 2u) {
            const PowerUpView* best_p = nullptr;
            const AntView* who = nullptr;
            int32_t best_d = 0;
            for (const PowerUpView& p : view.powerups()) {
                if (p.kind != sim::AntType::Combat || p.standing_ant != 0) continue;
                bool claimed = false;
                for (const auto& t : taking_) claimed = claimed || t.second.tile == p.tile;
                if (claimed) continue;
                for (const AntView& a : view.mine()) {
                    if (a.type != sim::AntType::Worker || !a.takes_orders() || a.holding || taking_.count(a.id) != 0) continue;
                    if (!reaches(*map, a.tile, p.tile)) continue;
                    const int32_t d = a.tile.chebyshev_dist(p.tile);
                    if (best_p == nullptr || d < best_d) {
                        best_p = &p;
                        who = &a;
                        best_d = d;
                    }
                }
            }
            if (best_p != nullptr && ledger_.take(who->id, kShove)) {
                orders.pick_up(who->id, best_p->tile, Priority::Urgent);
                taking_[who->id] = Taking{now, best_p->tile};
            }
        }

        // 2. Combat Ants execute 4-tile shoreline drownings or drive enemies toward water.
        const WalkContext wctx = view.walk_context();
        for (const AntView& a : view.mine()) {
            if (a.type != sim::AntType::Combat || !a.takes_orders()) continue;
            if (a.hp <= 3 && home.present && view.hill_enterable()) {
                if (now >= order_after_[a.id]) {
                    orders.move({a.id}, home.entrance, Priority::Urgent);
                    order_after_[a.id] = now + 50;
                }
                continue;
            }
            if (now < order_after_[a.id]) continue;

            // Phase A: Look for an immediate or setup 1-hit 4-tile water drowning blow.
            const AntView* drown_foe = nullptr;
            sim::TileCoord drown_stand{-1, -1};
            int32_t best_setup = 1 << 20;
            for (const AntView& e : view.others()) {
                if (e.team == view.ally() || e.type == sim::AntType::Swimmer || !attackable(view, e)) continue;
                if (on_mound(grid, e.tile) || grid.terrain_class_at(e.tile) == sim::movement::kTerrainWater) continue;
                if (a.tile.chebyshev_dist(e.tile) > 12) continue;
                for (int32_t dy = -1; dy <= 1; ++dy) {
                    for (int32_t dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        const sim::TileCoord stand{e.tile.x + dx, e.tile.y + dy};
                        if (!grid.in_bounds(stand) || !MapInfo::walkable(grid, seat_, stand, wctx)) continue;
                        if (view.powerup_at(stand) != nullptr || grid.has_bomb_at(stand) || grid.has_fire_at(stand)) continue;
                        if (stand != a.tile && occupied(view, stand)) continue;
                        const KillShot shot = kill_shot(grid, e.tile, e.hp, e.type, stand, sim::AntType::Combat);
                        if (shot.kind != KillKind::Water) continue;
                        const int32_t step = a.tile.chebyshev_dist(stand);
                        if (step > 8) continue;
                        if (step < best_setup) {
                            best_setup = step;
                            drown_foe = &e;
                            drown_stand = stand;
                        }
                    }
                }
            }
            if (drown_foe != nullptr) {
                if (a.tile == drown_stand) {
                    orders.attack({a.id}, drown_foe->tile, Priority::Urgent, true);
                    order_after_[a.id] = now + 18;
                } else {
                    orders.move({a.id}, drown_stand, Priority::Urgent);
                    order_after_[a.id] = now + 18;
                }
                continue;
            }

            // Phase B: Push shoreline-adjacent non-Swimmers closer to water or brawl nearest reachable non-Swimmer.
            const AntView* shore_foe = nullptr;
            int32_t best_shore = 1 << 20;
            for (const AntView& e : view.others()) {
                if (e.team == view.ally() || !attackable(view, e)) continue;
                if (on_mound(grid, e.tile) || grid.terrain_class_at(e.tile) == sim::movement::kTerrainWater) continue;
                const int32_t d = a.tile.chebyshev_dist(e.tile);
                if (d > 18) continue;
                const int32_t wd = water_dist(grid, e.tile, 6);
                const int32_t score = d * 6 + wd * 15 + (e.type == sim::AntType::Swimmer ? 80 : 0);
                if (score < best_shore) {
                    best_shore = score;
                    shore_foe = &e;
                }
            }
            if (shore_foe != nullptr) {
                orders.attack({a.id}, shore_foe->tile, Priority::Urgent);
                order_after_[a.id] = now + 24;
            }
        }

        // 3. Spare Workers harvest and bank cleanly.
        TaskContext ctx{view, orders, ledger_, profile_, *map, seat_};
        gate_.step(ctx);
        harvest_.step(ctx, false);
    }

    void on_command(const sim::Command& command, Fate fate, uint64_t tick) override {
        harvest_.on_command(command, fate, tick);
        gate_.on_command(command, fate, tick);
    }

private:
    static constexpr TaskId kShove = 902;
    struct Taking {
        uint64_t since{0};
        sim::TileCoord tile{};
    };

    static HarvestTask::Params harvest_params_for(Level level) {
        HarvestTask::Params p;
        p.rescue = level != Level::Hard;
        return p;
    }
    static GateTask::Params gate_params_for(Level) {
        GateTask::Params p;
        p.door_yield = true;
        p.honor_queue = true;
        return p;
    }
    static bool on_mound(const sim::Grid& grid, sim::TileCoord t) noexcept {
        for (const auto& h : grid.anthills()) {
            const int32_t dx = t.x - static_cast<int32_t>(h.x);
            const int32_t dy = t.y - static_cast<int32_t>(h.y);
            if (dx >= 0 && dx < 4 && dy >= 0 && dy < 4) return true;
        }
        return false;
    }
    static bool occupied(const BotView& v, sim::TileCoord t) noexcept {
        for (const AntView& a : v.mine()) if (a.tile == t) return true;
        for (const AntView& a : v.others()) if (a.tile == t) return true;
        return false;
    }
    static int32_t water_dist(const sim::Grid& grid, sim::TileCoord c, int32_t max_r) noexcept {
        int32_t best = max_r + 1;
        for (int32_t dy = -max_r; dy <= max_r; ++dy) {
            for (int32_t dx = -max_r; dx <= max_r; ++dx) {
                const int32_t d = std::max(std::abs(dx), std::abs(dy));
                if (d >= best) continue;
                const sim::TileCoord t{c.x + dx, c.y + dy};
                if (grid.in_bounds(t) && grid.terrain_class_at(t) == sim::movement::kTerrainWater &&
                    !grid.get_cell(t).has_completed_bridge()) {
                    best = d;
                }
            }
        }
        return best;
    }
    static const AntView* find_ant(const std::vector<AntView>& ants, uint32_t id) noexcept {
        const auto it = std::lower_bound(ants.begin(), ants.end(), id, [](const AntView& a, uint32_t want) { return a.id < want; });
        return it != ants.end() && it->id == id ? &*it : nullptr;
    }
    bool reaches(const MapInfo& map, sim::TileCoord from, sim::TileCoord to) const {
        const int32_t mine = map.ant_component(seat_, from);
        if (mine < 0) return false;
        for (int32_t dy = -1; dy <= 1; ++dy) {
            for (int32_t dx = -1; dx <= 1; ++dx) {
                if (map.component(seat_, sim::TileCoord{to.x + dx, to.y + dy}) == mine) return true;
            }
        }
        return false;
    }

    uint8_t seat_{0};
    Profile profile_{};
    const MapInfo* map_{nullptr};
    AntLedger ledger_;
    HarvestTask harvest_;
    GateTask gate_;
    uint64_t deny_after_{0};
    std::map<uint32_t, Taking> taking_;
    std::map<uint32_t, uint64_t> order_after_;
};

}  // namespace ants::ai::bench
