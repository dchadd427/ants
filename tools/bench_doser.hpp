#pragma once

// The DOSER of the bench (arena-only kind "doser"; a TEST-ONLY bot, never in the registry, like the aggressor and the turtle): it measures what the standard bot does about an enemy Fire
// Ant that puts out the walls in front of its thief hole (the intruder audit, docs/BOT_TACTICS.md, "Defence"):
//
//   it takes the Fire and Thief power-ups with its nearest idle workers (the victim's side first),
//   its Fire Ant puts out every fire wall on the three tiles in front of the victim's thief hole, and waits two tiles east of them for the next one to be lit,
//   its Thief raids the victim's hole whenever no wall or bomb shuts it,
//   it never harvests, never fights and never lights a wall of its own.
//
// The victim is the enemy team (not an ally) with the highest score box among those that have a wall at their hole; else the one with the highest score box. It is the opponent of the
// standard bot's defence, not a model of a good player.

#include <algorithm>
#include <cstdint>
#include <map>
#include <vector>

#include "ants_ai/bot.hpp"
#include "ants_ai/bot_view.hpp"
#include "ants_ai/map_info.hpp"
#include "ants_ai/tactics.hpp"

namespace ants::ai::bench {

class DoserBot final : public Bot {
public:
    const char* kind() const noexcept override { return "doser"; }
    void start(const BotContext& context) override {
        seat_ = context.seat;
        map_ = context.map;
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
        // the victim
        int victim = -1;
        bool victim_walled = false;
        int32_t best = -1;
        uint8_t present = 0;
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) present = static_cast<uint8_t>(present | (view.rows()[t].present ? 1u << t : 0u));
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            const TeamRow& row = view.rows()[t];
            if (t == seat_ || !row.present || row.dropped || row.ally == seat_ || !map->hill(t).present) continue;
            bool walled = false;
            for (const sim::TileCoord& e : east_tiles(map->hill(t))) walled = walled || (grid.in_bounds(e) && grid.has_fire_at(e));
            if ((walled && !victim_walled) || (walled == victim_walled && row.score > best)) {
                victim = t;
                victim_walled = walled;
                best = row.score;
            }
        }
        if (victim < 0) return;
        const HillInfo& hill = map->hill(static_cast<uint8_t>(victim));
        for (auto it = taking_.begin(); it != taking_.end();) {
            const AntView* a = find(view.mine(), it->first);
            if (a == nullptr || a->type != sim::AntType::Worker || now > it->second.since + 700) it = taking_.erase(it);
            else ++it;
        }
        // 1. the power-ups: one Fire, one Thief
        for (const sim::AntType kind : {sim::AntType::Fire, sim::AntType::Thief}) {
            bool have = false;
            for (const AntView& a : view.mine()) have = have || a.type == kind;
            for (const auto& t : taking_) have = have || t.second.kind == kind;
            if (have) continue;
            const PowerUpView* want = nullptr;
            const AntView* who = nullptr;
            int32_t want_d = 0;
            for (const PowerUpView& p : view.powerups()) {
                if (p.kind != kind || p.standing_ant != 0) continue;
                for (const AntView& a : view.mine()) {
                    if (a.type != sim::AntType::Worker || !a.idle() || a.holding || taking_.count(a.id) != 0 || !reaches(*map, a.tile, p.tile)) continue;
                    const int32_t d = a.tile.chebyshev_dist(p.tile) + (power_up_side(*map, p.tile, present) == victim ? 0 : 1000);
                    if (want == nullptr || d < want_d) {
                        want = &p;
                        who = &a;
                        want_d = d;
                    }
                }
            }
            if (want != nullptr) {
                orders.pick_up(who->id, want->tile);
                taking_[who->id] = Taking{kind, now};
            }
        }
        // 2. the Fire Ant puts out the walls of the victim's hole, and waits east of them
        const std::array<sim::TileCoord, 3> hole = east_tiles(hill);
        const sim::TileCoord post{hole[1].x + 2, hole[1].y};
        for (const AntView& a : view.mine()) {
            if (a.type != sim::AntType::Fire || !a.idle()) continue;
            bool sent = false;
            for (const sim::TileCoord& t : hole) {
                if (!grid.in_bounds(t) || !grid.has_fire_at(t)) continue;
                const auto last = ordered_.find(key_of(t));
                if (last != ordered_.end() && now < last->second + 60) continue;
                if (!special_ok(view, a.id, t)) continue;
                orders.special(a.id, t);
                ordered_[key_of(t)] = now;
                sent = true;
                break;
            }
            if (!sent && a.tile.chebyshev_dist(post) > 1 && now >= moved_ + 100 && grid.in_bounds(post) && reaches(*map, a.tile, post)) {
                orders.move({a.id}, post);
                moved_ = now;
            }
        }
        // 3. the Thief raids an open hole
        bool open = true;
        for (const sim::TileCoord& e : hole) open = open && grid.in_bounds(e) && !grid.has_fire_at(e) && !grid.has_bomb_at(e);
        for (const AntView& a : view.mine()) {
            if (a.type != sim::AntType::Thief || !a.idle() || a.holding || a.carried_points > 0 || !open || view.ticks_left() < 700) continue;
            const auto last = raided_.find(a.id);
            if (last != raided_.end() && now < last->second + 80) continue;
            orders.special(a.id, hill.entrance);
            raided_[a.id] = now;
        }
    }

private:
    struct Taking {
        sim::AntType kind{sim::AntType::Fire};
        uint64_t since{0};
    };
    static int64_t key_of(sim::TileCoord t) { return static_cast<int64_t>(t.y) * 4096 + t.x; }
    static const AntView* find(const std::vector<AntView>& ants, uint32_t id) {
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
    const MapInfo* map_{nullptr};
    uint64_t deny_after_{0};
    uint64_t moved_{0};
    std::map<uint32_t, Taking> taking_;
    std::map<int64_t, uint64_t> ordered_;
    std::map<uint32_t, uint64_t> raided_;
};

}  // namespace ants::ai::bench
