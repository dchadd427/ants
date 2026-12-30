#pragma once

// The RUSHER6 of the bench (arena-only kind "rusher6"; TEST-ONLY, never in the registry): models a 6-Worker opening
// rush (Phase 26.2, Refs #724). It ignores food during the opening, marches its entire starting Worker pack straight to
// the opponent's hill and nearest food piles, focus-fires enemy harvesters and specialists with tight grouped clicks,
// pulls critically hurt rushers home to heal, and transitions to harvesting once the opponent is crippled.

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <vector>

#include "ants_ai/bot.hpp"
#include "ants_ai/bot_view.hpp"
#include "ants_ai/gate_task.hpp"
#include "ants_ai/map_info.hpp"
#include "ants_ai/standard_bot.hpp"
#include "ants_ai/tactics.hpp"
#include "ants_ai/tasks.hpp"

namespace ants::ai::bench {

class Rusher6Bot final : public Bot {
public:
    explicit Rusher6Bot(Level level = Level::Hard)
        : harvest_(StandardBot::kHarvest, harvest_params_for(level)),
          gate_(StandardBot::kGuard, gate_params_for(level)) {}

    const char* kind() const noexcept override { return "rusher6"; }

    void start(const BotContext& context) override {
        seat_ = context.seat;
        profile_ = context.profile;
        map_ = context.map;
        ledger_.set_rank(StandardBot::kHarvest, 1);
        ledger_.set_rank(StandardBot::kGuard, 2);
        ledger_.set_rank(kRush, 5);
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

        // Pick nearest living enemy hill.
        const HillInfo& home = map->hill(seat_);
        int victim = -1;
        int32_t best_d = 1 << 20;
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            const TeamRow& row = view.rows()[t];
            if (t == seat_ || !row.present || row.dropped || row.ally == seat_ || !map->hill(t).present) continue;
            const int32_t d = home.present ? home.entrance.chebyshev_dist(map->hill(t).entrance) : static_cast<int32_t>(t);
            if (d < best_d) {
                best_d = d;
                victim = static_cast<int>(t);
            }
        }
        if (victim < 0) return;
        const HillInfo& vhill = map->hill(static_cast<uint8_t>(victim));

        // Update healing set: retreat at <= 2 HP, rejoin at >= 7 HP.
        for (auto it = healing_.begin(); it != healing_.end();) {
            const AntView* a = find_ant(view.mine(), *it);
            if (a == nullptr || a->hp >= 7) it = healing_.erase(it);
            else ++it;
        }
        for (const AntView& a : view.mine()) {
            if (a.hp <= 2 && home.present && view.hill_enterable()) healing_.insert(a.id);
        }

        // Count living enemies and decide whether we are in full all-in rush or post-wipe harvest + pressure.
        size_t enemy_count = 0;
        for (const AntView& e : view.others()) {
            if (e.team == static_cast<uint8_t>(victim) && e.hp > 0) ++enemy_count;
        }
        const bool all_in_rush = now < 3600 && (enemy_count >= 3u || now < 1800);
        const size_t rush_quota = all_in_rush ? view.mine().size() : std::min<size_t>(2u, view.mine().size());

        // 1. Heal critically wounded rushers.
        for (const uint32_t id : healing_) {
            const AntView* a = find_ant(view.mine(), id);
            if (a == nullptr || !a->takes_orders() || !home.present || !view.hill_enterable()) continue;
            ledger_.take(id, kRush);
            if (now >= heal_after_[id]) {
                orders.move({id}, home.entrance, Priority::Urgent);
                heal_after_[id] = now + 50;
            }
        }

        // 2. Select rush pack (all healthy non-carrying ants during all-in rush; 2 closest hunters afterwards).
        std::vector<const AntView*> candidates;
        for (const AntView& a : view.mine()) {
            if (healing_.count(a.id) != 0 || a.holding || a.carried_points > 0) continue;
            candidates.push_back(&a);
        }
        std::stable_sort(candidates.begin(), candidates.end(), [&](const AntView* x, const AntView* y) {
            const bool xc = x->type == sim::AntType::Combat;
            const bool yc = y->type == sim::AntType::Combat;
            if (xc != yc) return xc;
            return x->tile.chebyshev_dist(vhill.entrance) < y->tile.chebyshev_dist(vhill.entrance);
        });
        std::set<uint32_t> rush_ids;
        for (const AntView* a : candidates) {
            if (rush_ids.size() >= rush_quota) break;
            if (ledger_.take(a->id, kRush)) rush_ids.insert(a->id);
        }
        for (const AntView& a : view.mine()) {
            if (healing_.count(a.id) == 0 && rush_ids.count(a.id) == 0 && ledger_.owner(a.id) == kRush) {
                ledger_.release(a.id, kRush);
            }
        }

        // 3. Pick primary focus-fire target near victim hill (Fire/Combat/low-HP/carrier first; skip mound/hats/water).
        const AntView* focus = nullptr;
        int32_t best_cost = 1 << 20;
        sim::TileCoord pack_center = vhill.queue;
        if (!rush_ids.empty()) {
            int64_t sx = 0;
            int64_t sy = 0;
            for (const uint32_t id : rush_ids) {
                const AntView* a = find_ant(view.mine(), id);
                if (a != nullptr) {
                    sx += a->tile.x;
                    sy += a->tile.y;
                }
            }
            pack_center = sim::TileCoord{static_cast<int32_t>(sx / static_cast<int64_t>(rush_ids.size())),
                                         static_cast<int32_t>(sy / static_cast<int64_t>(rush_ids.size()))};
        }
        for (const AntView& e : view.others()) {
            if (e.team != static_cast<uint8_t>(victim) || !attackable(view, e)) continue;
            if (on_mound(grid, e.tile) || grid.terrain_class_at(e.tile) == sim::movement::kTerrainWater) continue;
            const int32_t dp = e.tile.chebyshev_dist(pack_center);
            const int32_t dh = e.tile.chebyshev_dist(vhill.entrance);
            if (!all_in_rush && dp > 16 && dh > 14) continue;
            const int32_t bonus = (e.type == sim::AntType::Fire ? 200 : e.type == sim::AntType::Combat ? 120 : e.holding ? 80 : 0);
            const int32_t cost = dp * 12 + static_cast<int32_t>(e.hp) * 18 - bonus;
            if (cost < best_cost) {
                best_cost = cost;
                focus = &e;
            }
        }

        // 4. Issue tight grouped focus-fire attack or march pack directly onto victim's yard.
        if (!rush_ids.empty() && now >= pack_after_) {
            std::vector<uint32_t> ready;
            for (const uint32_t id : rush_ids) {
                const AntView* a = find_ant(view.mine(), id);
                if (a == nullptr || !a->takes_orders()) continue;
                if (ready.size() >= profile_.max_ants_per_command) break;
                ready.push_back(id);
            }
            if (!ready.empty()) {
                if (focus != nullptr) {
                    orders.attack(ready, focus->tile, Priority::Urgent, true);
                    pack_after_ = now + 22;
                } else {
                    const sim::TileCoord camp = camp_tile(grid, vhill);
                    orders.move(ready, camp, Priority::Urgent);
                    pack_after_ = now + 40;
                }
            }
        }

        // 5. Any non-rushing ants harvest and bank cleanly.
        if (!all_in_rush) {
            TaskContext ctx{view, orders, ledger_, profile_, *map, seat_};
            gate_.step(ctx);
            harvest_.step(ctx, false);
        }
    }

    void on_command(const sim::Command& command, Fate fate, uint64_t tick) override {
        harvest_.on_command(command, fate, tick);
        gate_.on_command(command, fate, tick);
    }

private:
    static constexpr TaskId kRush = 901;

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
    static sim::TileCoord camp_tile(const sim::Grid& grid, const HillInfo& h) noexcept {
        const sim::TileCoord c{h.origin.x + 1, h.origin.y - 3};
        return grid.in_bounds(c) ? c : h.queue;
    }
    static const AntView* find_ant(const std::vector<AntView>& ants, uint32_t id) noexcept {
        const auto it = std::lower_bound(ants.begin(), ants.end(), id, [](const AntView& a, uint32_t want) { return a.id < want; });
        return it != ants.end() && it->id == id ? &*it : nullptr;
    }

    uint8_t seat_{0};
    Profile profile_{};
    const MapInfo* map_{nullptr};
    AntLedger ledger_;
    HarvestTask harvest_;
    GateTask gate_;
    uint64_t deny_after_{0};
    uint64_t pack_after_{0};
    std::set<uint32_t> healing_;
    std::map<uint32_t, uint64_t> heal_after_;
};

}  // namespace ants::ai::bench
