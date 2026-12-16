#pragma once

#include "bench_human.hpp"
#include "ants_ai/contact_eta.hpp"
#include "ants_ai/trade_evaluator.hpp"

namespace ants::ai::bench {

// Reuse the human economy, wall renewal, pickup, raid and triage routines. Replace
// individual clicks before they go to the same controller as every other bot.
class PredatorBot final : public Bot {
public:
    explicit PredatorBot(Level level) : human_(level, HumanStyleBot::Style::RaiderPress) {}
    const char* kind() const noexcept override { return "predator"; }
    void start(const BotContext& context) override {
        map_ = context.map;
        human_.start(context);
    }
    void on_command(const sim::Command& command, Fate fate, uint64_t tick) override {
        human_.on_command(command, fate, tick);
    }

    void think(const BotView& v, Orders& orders) override {
        human_.think(v, orders);
        const MapInfo* map = v.map() ? v.map() : map_;
        if (!map || !v.has_grid()) return;
        const auto& home = map->hill(v.seat());
        if (!home.present) return;
        const HillInfo* victim = nullptr;
        int32_t score = -1;
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            const auto& row = v.rows()[t];
            if (t == v.seat() || t == v.ally() || !row.present || row.dropped || !map->hill(t).present || row.score <= score) continue;
            victim = &map->hill(t);
            score = row.score;
        }
        std::vector<const AntView*> fires;
        bool complete = true;
        for (const auto& t : east_tiles(home)) if (classify_tile(v.grid(), t) == EastTile::Open) complete = false;
        for (const auto& a : v.mine()) {
            if (a.type == sim::AntType::Fire && a.hp >= 6 && !a.holding) fires.push_back(&a);
        }
        const bool siege = complete && fires.size() >= 2 && victim;
        const AntView* focus = nullptr;
        int32_t best = 10000;
        for (const auto& e : v.others()) {
            if (!e.hp || e.team == v.ally() || !attackable(v, e, true)) continue;
            for (const auto& a : v.mine()) {
                const int32_t gap = a.tile.chebyshev_dist(e.tile);
                if (gap > 6 || a.hp <= 4 || a.holding || !attackable(v, e, a.type == sim::AntType::Fire)) continue;
                const auto landing = knock_landing(v, a, e);
                const int32_t value = static_cast<int32_t>(e.hp) * 10 + gap -
                    (landing.hazard == Hazard::Water ? 120 : landing.hazard == Hazard::EnemyFire ? 12 : 0);
                if (value < best) {
                    focus = &e;
                    best = value;
                }
            }
        }
        for (const auto& a : v.mine()) {
            if (!a.takes_orders() || a.holding || a.carried_points || v.powerup_at(a.tile)) continue;
            if (a.hp <= 4 && v.hill_enterable()) {
                if (a.idle() || a.state == sim::UnitState::Stunned || v.tick() >= next_[a.id]) {
                    replace(orders, a.id);
                    orders.move({a.id}, home.entrance, Priority::Urgent);
                    next_[a.id] = v.tick() + 80u;
                }
                continue;
            }
            if (siege && (&a == fires[0] || &a == fires[1])) {
                replace(orders, a.id);
                if (v.tick() < next_[a.id] && a.state != sim::UnitState::Stunned) continue;
                next_[a.id] = v.tick() + 40u;
                if (&a == fires[0]) {
                    bool chased = false;
                    for (const auto& e : v.others()) {
                        if (e.team != v.ally() && a.tile.chebyshev_dist(e.tile) <= 4) chased = true;
                    }
                    const int32_t sign = home.origin.x < victim->origin.x ? -1 : 1;
                    const sim::TileCoord lure{victim->origin.x + sign * (chased ? 13 : 5), victim->queue.y};
                    if (MapInfo::walkable(v.grid(), v.seat(), lure, v.walk_context()) && lure != a.tile)
                        orders.move({a.id}, lure, Priority::Urgent);
                } else {
                    for (const auto& t : SabotageTask::ring_of(*victim)) {
                        if (classify_tile(v.grid(), t) != EastTile::Open || v.powerup_at(t) || occupied(v, t)) continue;
                        if (cast_threatened(v, a, t) && a.tile.chebyshev_dist(t) <= 5) continue;
                        orders.special(a.id, t);
                        break;
                    }
                }
                continue;
            }
            if (a.type == sim::AntType::Thief && victim && score >= 50 && a.hp >= 5 && a.idle()) {
                bool open = false;
                for (const auto& t : east_tiles(*victim)) {
                    const auto k = classify_tile(v.grid(), t);
                    if (k == EastTile::Open || k == EastTile::Bare) open = true;
                }
                if (open && !occupied(v, victim->entrance)) {
                    replace(orders, a.id);
                    if (v.tick() >= relay_ && v.tick() >= next_[a.id]) {
                        orders.special(a.id, victim->entrance, Priority::Urgent);
                        next_[a.id] = v.tick() + 100u;
                        relay_ = v.tick() + 32u;
                    }
                    continue;
                }
            }
            if (!focus || a.hp <= 4 || a.tile.chebyshev_dist(focus->tile) > 6 ||
                !attackable(v, *focus, a.type == sim::AntType::Fire) || (a.type == sim::AntType::Fire && !complete)) continue;
            replace(orders, a.id);
            if (v.tick() < next_[a.id] && a.state != sim::UnitState::Stunned) continue;
            orders.attack({a.id}, focus->tile, Priority::Urgent);
            next_[a.id] = v.tick() + 20u;
        }
    }

private:
    static bool occupied(const BotView& v, sim::TileCoord t) {
        for (const auto& a : v.mine()) if (a.tile == t) return true;
        for (const auto& a : v.others()) if (a.tile == t) return true;
        return v.dying_at(t);
    }
    static void replace(Orders& orders, uint32_t id) {
        auto& list = orders.edit();
        list.erase(std::remove_if(list.begin(), list.end(), [&](Intent& intent) {
            auto& ants = intent.command.ants;
            if (ants.empty()) return false;
            ants.erase(std::remove(ants.begin(), ants.end(), id), ants.end());
            return ants.empty();
        }), list.end());
    }
    HumanStyleBot human_;
    const MapInfo* map_{nullptr};
    std::map<uint32_t, uint64_t> next_;
    uint64_t relay_{0};
};

}  // namespace ants::ai::bench
