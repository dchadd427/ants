#pragma once

// The BOMBSCREEN of the bench (arena-only kind "bombscreen"; TEST-ONLY, never in the registry): plants a dense
// front-yard minefield screen around the opponent's doorway and primary food corridors (Phase 26.2, Refs #724) to
// stall banking and stress detour routing, while spare Workers harvest and bank competitively.

#include <algorithm>
#include <cstdint>
#include <map>
#include <vector>

#include "ants_ai/bot.hpp"
#include "ants_ai/bot_view.hpp"
#include "ants_ai/gate_task.hpp"
#include "ants_ai/map_info.hpp"
#include "ants_ai/standard_bot.hpp"
#include "ants_ai/tactics.hpp"
#include "ants_ai/tasks.hpp"

namespace ants::ai::bench {

class BombscreenBot final : public Bot {
public:
    explicit BombscreenBot(Level level = Level::Hard)
        : harvest_(StandardBot::kHarvest, harvest_params_for(level)),
          gate_(StandardBot::kGuard, gate_params_for(level)) {}

    const char* kind() const noexcept override { return "bombscreen"; }

    void start(const BotContext& context) override {
        seat_ = context.seat;
        profile_ = context.profile;
        map_ = context.map;
        ledger_.set_rank(StandardBot::kHarvest, 1);
        ledger_.set_rank(StandardBot::kGuard, 2);
        ledger_.set_rank(kMine, 5);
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

        // Pick highest-scoring living enemy with a hill.
        int victim = -1;
        int32_t best_score = -1;
        uint8_t present = 0;
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            if (view.rows()[t].present) present = static_cast<uint8_t>(present | (1u << t));
        }
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            const TeamRow& row = view.rows()[t];
            if (t == seat_ || !row.present || row.dropped || row.ally == seat_ || !map->hill(t).present) continue;
            if (row.score > best_score) {
                best_score = row.score;
                victim = static_cast<int>(t);
            }
        }
        if (victim < 0) return;
        const HillInfo& vhill = map->hill(static_cast<uint8_t>(victim));
        const HillInfo& home = map->hill(seat_);

        for (auto it = taking_.begin(); it != taking_.end();) {
            const AntView* a = find_ant(view.mine(), it->first);
            if (a == nullptr || a->type != sim::AntType::Worker || now > it->second.since + 650) {
                ledger_.release(it->first, kMine);
                it = taking_.erase(it);
            } else {
                ++it;
            }
        }
        for (const AntView& a : view.mine()) {
            if (a.type == sim::AntType::Bomber) {
                ledger_.take(a.id, kMine);
            } else if (taking_.count(a.id) == 0 && ledger_.owner(a.id) == kMine) {
                ledger_.release(a.id, kMine);
            }
        }

        // 1. Recruit up to 2 Bombers (preferring hats on victim's side first).
        size_t bombers = 0;
        for (const AntView& a : view.mine()) bombers += a.type == sim::AntType::Bomber ? 1u : 0u;
        bombers += taking_.size();
        if (bombers < 2u) {
            const PowerUpView* best_p = nullptr;
            const AntView* who = nullptr;
            int32_t best_d = 0;
            for (const PowerUpView& p : view.powerups()) {
                if (p.kind != sim::AntType::Bomber || p.standing_ant != 0) continue;
                bool claimed = false;
                for (const auto& t : taking_) claimed = claimed || t.second.tile == p.tile;
                if (claimed) continue;
                for (const AntView& a : view.mine()) {
                    if (a.type != sim::AntType::Worker || !a.takes_orders() || a.holding || taking_.count(a.id) != 0) continue;
                    if (!reaches(*map, a.tile, p.tile)) continue;
                    const int32_t side_pen = power_up_side(*map, p.tile, present) == victim ? 0 : 14;
                    const int32_t d = a.tile.chebyshev_dist(p.tile) + side_pen;
                    if (best_p == nullptr || d < best_d) {
                        best_p = &p;
                        who = &a;
                        best_d = d;
                    }
                }
            }
            if (best_p != nullptr && ledger_.take(who->id, kMine)) {
                orders.pick_up(who->id, best_p->tile, Priority::Urgent);
                taking_[who->id] = Taking{now, best_p->tile};
            }
        }

        // 2. Build dense front-yard minefield screen around victim's doorway & top food corridors.
        const std::vector<sim::TileCoord> screen = screen_sites(view, grid, vhill);
        for (const AntView& a : view.mine()) {
            if (a.type != sim::AntType::Bomber || !a.takes_orders()) continue;
            if (a.hp <= 3 && home.present && view.hill_enterable()) {
                if (now >= heal_after_[a.id]) {
                    orders.move({a.id}, home.entrance, Priority::Urgent);
                    heal_after_[a.id] = now + 60;
                }
                continue;
            }
            if (!a.idle()) continue;
            const sim::TileCoord* target = nullptr;
            int32_t best_d = 1 << 20;
            for (const sim::TileCoord& t : screen) {
                if (!grid.in_bounds(t) || grid.has_bomb_at(t) || grid.has_fire_at(t) || view.powerup_at(t) != nullptr) continue;
                if (on_mound(grid, t) || occupied(view, t)) continue;
                // Maintain spacing >= 2 from existing mines so planting never self-chains.
                bool too_close = false;
                for (const BombView& b : view.bombs()) {
                    if (b.tile.chebyshev_dist(t) <= 1) {
                        too_close = true;
                        break;
                    }
                }
                if (too_close) continue;
                const auto last = ordered_.find(key_of(t));
                if (last != ordered_.end() && now < last->second + 140) continue;
                if (!special_ok(view, a.id, t)) continue;
                const int32_t d = a.tile.chebyshev_dist(t);
                if (d < best_d) {
                    best_d = d;
                    target = &t;
                }
            }
            if (target != nullptr) {
                orders.special(a.id, *target, Priority::Urgent);
                ordered_[key_of(*target)] = now;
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
    static constexpr TaskId kMine = 903;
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
    static std::vector<sim::TileCoord> screen_sites(const BotView& view, const sim::Grid& grid, const HillInfo& h) {
        std::vector<sim::TileCoord> sites;
        // Front-yard staggered screen around the doorway/queue (distance 2..5 north/west/east of the hill).
        const std::pair<int32_t, int32_t> arc[] = {
            {0, -3}, {2, -3}, {-2, -2}, {4, -2}, {-2, 0}, {4, 0},
            {-1, -5}, {1, -5}, {3, -5}, {-3, -3}, {5, -3}, {1, -2},
        };
        for (const auto& off : arc) {
            const sim::TileCoord t{h.origin.x + off.first, h.origin.y + off.second};
            if (grid.in_bounds(t)) sites.push_back(t);
        }
        // Corridor mines along the lines to the victim's 3 nearest food piles.
        std::vector<PileView> piles = view.piles();
        std::stable_sort(piles.begin(), piles.end(), [&](const PileView& x, const PileView& y) {
            return x.anchor.chebyshev_dist(h.queue) < y.anchor.chebyshev_dist(h.queue);
        });
        if (piles.size() > 3u) piles.resize(3u);
        for (const PileView& p : piles) {
            const int32_t dx = p.anchor.x - h.queue.x;
            const int32_t dy = p.anchor.y - h.queue.y;
            const int32_t span = std::max<int32_t>(1, std::abs(dx) + std::abs(dy));
            for (int32_t k = 3; k <= 11; k += 2) {
                const sim::TileCoord t{h.queue.x + dx * k / span, h.queue.y + dy * k / span};
                if (grid.in_bounds(t)) sites.push_back(t);
            }
        }
        return sites;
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
    static int64_t key_of(sim::TileCoord t) noexcept { return static_cast<int64_t>(t.y) * 4096 + t.x; }
    static const AntView* find_ant(const std::vector<AntView>& ants, uint32_t id) noexcept {
        const auto it = std::lower_bound(ants.begin(), ants.end(), id, [](const AntView& a, uint32_t want) { return a.id < want; });
        return it != ants.end() && it->id == id ? &*it : nullptr;
    }
    static bool special_ok(const BotView& view, uint32_t ant, sim::TileCoord t) {
        sim::Command probe;
        probe.type = sim::CommandType::GroupSpecial;
        probe.tile_x = static_cast<int16_t>(t.x);
        probe.tile_y = static_cast<int16_t>(t.y);
        probe.ants = {ant};
        return view.predict_ack(probe) != 0;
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
    std::map<int64_t, uint64_t> ordered_;
    std::map<uint32_t, uint64_t> heal_after_;
};

}  // namespace ants::ai::bench
