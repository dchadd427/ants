#pragma once

// The CAGER of the bench (arena-only kind "cager"; TEST-ONLY, never in the registry): models a human fire-cage rush
// opponent (Phase 26.2, Refs #724). It steals/grabs a Fire hat, surrounds the opponent's hill entrance and starts with
// a tight 9-tile fire cage, hunts any exposed enemy Fire Ant to deny breach, raids with a Thief whenever the east hole
// opens, and harvests with spare Workers so a caged opponent loses decisively on score.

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

class CagerBot final : public Bot {
public:
    explicit CagerBot(Level level = Level::Hard)
        : harvest_(StandardBot::kHarvest, harvest_params_for(level)),
          gate_(StandardBot::kGuard, gate_params_for(level)) {}

    const char* kind() const noexcept override { return "cager"; }

    void start(const BotContext& context) override {
        seat_ = context.seat;
        profile_ = context.profile;
        map_ = context.map;
        ledger_.set_rank(StandardBot::kHarvest, 1);
        ledger_.set_rank(StandardBot::kGuard, 2);
        ledger_.set_rank(kSpecial, 5);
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

        // Identify target victim (highest-scoring living enemy with a hill).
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

        // Release stale special reservations & pickup tracking.
        for (auto it = taking_.begin(); it != taking_.end();) {
            const AntView* a = find_ant(view.mine(), it->first);
            if (a == nullptr || a->type != sim::AntType::Worker || now > it->second.since + 650) {
                ledger_.release(it->first, kSpecial);
                it = taking_.erase(it);
            } else {
                ++it;
            }
        }
        for (const AntView& a : view.mine()) {
            if (a.type == sim::AntType::Fire || a.type == sim::AntType::Thief || a.type == sim::AntType::Combat) {
                ledger_.take(a.id, kSpecial);
            } else if (taking_.count(a.id) == 0 && ledger_.owner(a.id) == kSpecial) {
                ledger_.release(a.id, kSpecial);
            }
        }

        // 1. Recruit specialists: Fire (victim's side first), then Thief, then Combat (to hunt enemy Fire).
        const auto count_kind = [&](sim::AntType k) {
            size_t n = 0;
            for (const AntView& a : view.mine()) n += a.type == k ? 1u : 0u;
            for (const auto& t : taking_) n += t.second.kind == k ? 1u : 0u;
            return n;
        };
        const auto take_hat = [&](sim::AntType k, bool prefer_victim_side) {
            const PowerUpView* best_p = nullptr;
            const AntView* who = nullptr;
            int32_t best_d = 0;
            for (const PowerUpView& p : view.powerups()) {
                if (p.kind != k || p.standing_ant != 0) continue;
                bool claimed = false;
                for (const auto& t : taking_) claimed = claimed || t.second.tile == p.tile;
                if (claimed) continue;
                for (const AntView& a : view.mine()) {
                    if (a.type != sim::AntType::Worker || !a.takes_orders() || a.holding || taking_.count(a.id) != 0) continue;
                    if (!reaches(*map, a.tile, p.tile)) continue;
                    const int32_t side_pen = (prefer_victim_side && power_up_side(*map, p.tile, present) != victim) ? 16 : 0;
                    const int32_t d = a.tile.chebyshev_dist(p.tile) + side_pen;
                    if (best_p == nullptr || d < best_d) {
                        best_p = &p;
                        who = &a;
                        best_d = d;
                    }
                }
            }
            if (best_p != nullptr && ledger_.take(who->id, kSpecial)) {
                orders.pick_up(who->id, best_p->tile, Priority::Urgent);
                taking_[who->id] = Taking{k, now, best_p->tile};
            }
        };
        if (count_kind(sim::AntType::Fire) < 1u) take_hat(sim::AntType::Fire, true);
        if (count_kind(sim::AntType::Thief) < 1u) take_hat(sim::AntType::Thief, false);
        if (count_kind(sim::AntType::Combat) < 1u && view.mine().size() >= 4u) take_hat(sim::AntType::Combat, false);

        // 2. Fire Ant: surround victim's hill with a tight 9-tile fire cage (and renew any gap).
        const std::vector<sim::TileCoord> cage = cage_tiles(vhill);
        const std::array<sim::TileCoord, 3> hole = east_tiles(vhill);
        for (const AntView& a : view.mine()) {
            if (a.type != sim::AntType::Fire || !a.takes_orders()) continue;
            if (a.hp <= 3 && home.present && view.hill_enterable()) {
                if (now >= heal_after_[a.id]) {
                    orders.move({a.id}, home.entrance, Priority::Urgent);
                    heal_after_[a.id] = now + 60;
                }
                continue;
            }
            if (!a.idle()) continue;
            // Count how many cage walls are already lit.
            size_t lit = 0;
            for (const sim::TileCoord& t : cage) {
                if (grid.in_bounds(t) && grid.has_fire_at(t)) ++lit;
            }
            bool sent = false;
            // Light missing cage tiles (nearest first so the cage seals fast).
            const sim::TileCoord* next_tile = nullptr;
            int32_t next_d = 0;
            for (const sim::TileCoord& t : cage) {
                if (!grid.in_bounds(t) || grid.has_fire_at(t) || grid.has_bomb_at(t) || view.powerup_at(t) != nullptr) continue;
                const auto last = ordered_.find(key_of(t));
                if (last != ordered_.end() && now < last->second + 70) continue;
                if (!special_ok(view, a.id, t)) continue;
                const int32_t d = a.tile.chebyshev_dist(t);
                if (next_tile == nullptr || d < next_d) {
                    next_tile = &t;
                    next_d = d;
                }
            }
            if (next_tile != nullptr) {
                orders.special(a.id, *next_tile, Priority::Urgent);
                ordered_[key_of(*next_tile)] = now;
                sent = true;
            }
            // Once the cage is substantially up (>= 6 walls), dose any east-hole wall so our Thief can raid.
            if (!sent && lit >= 6u && count_kind(sim::AntType::Thief) >= 1u) {
                for (const sim::TileCoord& e : hole) {
                    if (!grid.in_bounds(e) || !grid.has_fire_at(e)) continue;
                    const auto last = ordered_.find(key_of(e));
                    if (last != ordered_.end() && now < last->second + 70) continue;
                    if (!special_ok(view, a.id, e)) continue;
                    orders.special(a.id, e, Priority::Urgent);
                    ordered_[key_of(e)] = now;
                    sent = true;
                    break;
                }
            }
            // Hover safely near the cage to re-light gaps immediately.
            if (!sent && now >= hover_after_) {
                const sim::TileCoord watch{vhill.origin.x + 1, vhill.origin.y - 4};
                if (grid.in_bounds(watch) && a.tile.chebyshev_dist(watch) > 2 && reaches(*map, a.tile, watch)) {
                    orders.move({a.id}, watch);
                    hover_after_ = now + 90;
                }
            }
        }

        // 3. Combat Ant: hunt the victim's Fire Ant (denying cage breach), else harass near the victim's hill.
        for (const AntView& a : view.mine()) {
            if (a.type != sim::AntType::Combat || !a.takes_orders()) continue;
            if (a.hp <= 3 && home.present && view.hill_enterable()) {
                if (now >= heal_after_[a.id]) {
                    orders.move({a.id}, home.entrance, Priority::Urgent);
                    heal_after_[a.id] = now + 60;
                }
                continue;
            }
            if (now < attack_after_[a.id]) continue;
            const AntView* prey = nullptr;
            int32_t best_p = 1 << 20;
            for (const AntView& e : view.others()) {
                if (e.team != static_cast<uint8_t>(victim) || !attackable(view, e)) continue;
                if (on_mound(grid, e.tile) || grid.terrain_class_at(e.tile) == sim::movement::kTerrainWater) continue;
                const int32_t d = a.tile.chebyshev_dist(e.tile);
                const int32_t prio = (e.type == sim::AntType::Fire ? -500 : 0) + d * 8 + static_cast<int32_t>(e.hp) * 10;
                if (prio < best_p) {
                    best_p = prio;
                    prey = &e;
                }
            }
            if (prey != nullptr) {
                orders.attack({a.id}, prey->tile, Priority::Urgent);
                attack_after_[a.id] = now + 24;
            }
        }

        // 4. Thief: raid victim's hill whenever east hole is open and score >= 20.
        const bool hole_open = !east_state(grid, vhill).shut();
        for (const AntView& a : view.mine()) {
            if (a.type != sim::AntType::Thief || !a.idle() || a.holding || a.carried_points > 0) continue;
            if (!hole_open || view.rows()[static_cast<size_t>(victim)].score < 20 || view.ticks_left() < 600) continue;
            if (now < raided_[a.id] + 80) continue;
            orders.special(a.id, vhill.entrance, Priority::Urgent);
            raided_[a.id] = now;
        }

        // 5. Spare Workers harvest and bank cleanly.
        TaskContext ctx{view, orders, ledger_, profile_, *map, seat_};
        gate_.step(ctx);
        harvest_.step(ctx, false);
    }

    void on_command(const sim::Command& command, Fate fate, uint64_t tick) override {
        harvest_.on_command(command, fate, tick);
        gate_.on_command(command, fate, tick);
    }

private:
    static constexpr TaskId kSpecial = 900;
    struct Taking {
        sim::AntType kind{sim::AntType::Fire};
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
    static std::vector<sim::TileCoord> cage_tiles(const HillInfo& h) {
        std::vector<sim::TileCoord> tiles;
        // Tight 9-tile perimeter sealing the hill's north/west/east-north exit ring around entrance & starts.
        for (int32_t dx = -1; dx <= 3; ++dx) tiles.push_back(sim::TileCoord{h.origin.x + dx, h.origin.y - 2});
        tiles.push_back(sim::TileCoord{h.origin.x - 1, h.origin.y - 1});
        tiles.push_back(sim::TileCoord{h.origin.x + 3, h.origin.y - 1});
        tiles.push_back(sim::TileCoord{h.origin.x - 1, h.origin.y});
        tiles.push_back(sim::TileCoord{h.origin.x + 3, h.origin.y});
        return tiles;
    }
    static bool on_mound(const sim::Grid& grid, sim::TileCoord t) noexcept {
        for (const auto& h : grid.anthills()) {
            const int32_t dx = t.x - static_cast<int32_t>(h.x);
            const int32_t dy = t.y - static_cast<int32_t>(h.y);
            if (dx >= 0 && dx < 4 && dy >= 0 && dy < 4) return true;
        }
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
    uint64_t hover_after_{0};
    std::map<uint32_t, Taking> taking_;
    std::map<int64_t, uint64_t> ordered_;
    std::map<uint32_t, uint64_t> raided_;
    std::map<uint32_t, uint64_t> attack_after_;
    std::map<uint32_t, uint64_t> heal_after_;
};

}  // namespace ants::ai::bench
