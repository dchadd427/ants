// Phase 21 (#689): the Bomber and Fire Ant meta of CommanderBot (src/ants_ai/commander_meta.cpp).
#include <algorithm>
#include <cstdio>
#include <set>

#include "ai_test.hpp"
#include "b41_helpers.hpp"
#include "ants_ai/commander_bot.hpp"

using namespace ai_test;
using namespace ants;
using namespace ants::ai;
using namespace b41;

namespace {

std::unique_ptr<CommanderBot> meta_commander(std::initializer_list<std::pair<const char*, int64_t>> knobs) {
    auto p = CommanderParams::for_level(Level::Hard);
    std::string err;
    for (const auto& k : knobs) {
        if (!set_commander_param(p, k.first, k.second, err)) std::fprintf(stderr, "bad knob %s\n", err.c_str());
    }
    return std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Balanced, p);
}

// Every special order the rig proposed for `ant`.
std::vector<TileCoord> specials_of(const Rig& rig, uint32_t ant) {
    std::vector<TileCoord> out;
    for (const auto& e : rig.proposed) {
        const auto& c = e.second;
        if (c.type == CommandType::GroupSpecial && c.ants == std::vector<uint32_t>{ant}) out.push_back({c.tile_x, c.tile_y});
    }
    return out;
}

}  // namespace

void run_commander_meta_tests() {
    TEST_CASE("Commander P21.1 Bomber and Fire Ant meta knobs have defaults and are set by name") {
        const auto p = CommanderParams::for_level(Level::Hard);
        ASSERT_TRUE(p.bomber_meta == 1 && p.bomb_hat_reach == 24 && p.bomb_duel_hat_reach == 10 && p.bomb_perimeter == 3 && p.bomb_ring == 6);
        ASSERT_TRUE(p.bomb_lane_gap == 2 && p.bomb_fight_reach == 6 && p.bomb_defuse_radius == 10);
        ASSERT_TRUE(p.torch_lock == 1 && p.torch_far == 20 && p.torch_window_ticks == 4200 && p.torch_hunt_reach == 6);
        size_t count = 0;
        const CommanderKnob* knobs = commander_knobs(count);
        std::set<std::string> names;
        for (size_t i = 0; i < count; ++i) names.insert(knobs[i].name);
        ASSERT_TRUE(names.size() == count);
        for (const char* name : {"bomber_meta", "bomb_hat_reach", "bomb_duel_hat_reach", "bomb_perimeter", "bomb_ring", "bomb_lane_gap", "bomb_fight_reach",
                                 "bomb_defuse_radius", "torch_lock", "torch_far", "torch_window_ticks", "torch_hunt_reach"})
            ASSERT_TRUE(names.count(name) == 1);
        auto q = p;
        std::string err;
        ASSERT_TRUE(set_commander_param(q, "bomber_meta", 0, err) && q.bomber_meta == 0);
        ASSERT_TRUE(!set_commander_param(q, "torch_lock", 2, err));
        ASSERT_TRUE(!set_commander_param(q, "bomb_perimeter", 9, err));
    } TEST_END();

    TEST_CASE("Commander P21.2 A near Bomber hat is taken on open ground while we have no Bomber") {
        struct Scene { int64_t meta; int32_t x; bool team; bool taken; };
        // 7 tiles out: a duel takes it. Off: Phase 20 left it. 14 tiles out: beyond the duel reach, within the team reach.
        for (const Scene s : {Scene{1, 12, false, true}, Scene{0, 12, false, false}, Scene{1, 19, false, false}, Scene{1, 19, true, true}}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            if (s.team) sim.form_alliance(0, 2);
            add_pile(sim, 30, 30, 200, 10);
            sim.grid_mut().place_powerup(s.x, 9, 1);     // a Bomber hat east of our hill (4,4)
            for (int x : {6, 7, 8}) sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 10});
            Rig rig(sim, 0, Level::Hard, meta_commander({{"bomber_meta", s.meta}, {"torch_lock", 0}}), 1, 1);
            bool sent = false;
            for (int i = 0; i < 80 && !sent; ++i) {
                rig.tick();
                for (const auto& e : rig.proposed)
                    sent = sent || (e.second.type == CommandType::GroupMove && e.second.tile_x == s.x && e.second.tile_y == 9);
            }
            ASSERT_TRUE(sent == s.taken);
            ASSERT_TRUE((rig.as<CommanderBot>().stats().bomber_hats > 0) == s.taken);
        }
    } TEST_END();

    TEST_CASE("Commander P21.3 The base perimeter faces the enemy and never mines our own harvest lane") {
        for (const int64_t ring : {int64_t{3}, int64_t{0}}) {
            sim::SimulationEngine sim;
            empty_field(sim, 1, 6000);
            // The pile lies east, toward the enemy hill (50,4): its lane and the enemy's walk share a direction.
            add_pile(sim, 22, 6, 400, 10);
            const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {8, 9});
            std::vector<uint32_t> workers;
            for (int x : {6, 7}) workers.push_back(sim.spawn_unit(0, sim::AntType::Worker, {x, 10}));
            sim.spawn_unit(1, sim::AntType::Worker, {50, 10});
            const MapInfo before(sim);
            const int32_t trip = before.pile(0)->approach[0].cost;
            Rig rig(sim, 0, Level::Hard, meta_commander({{"bomb_perimeter", ring}, {"bomb_fight_reach", 0}, {"torch_lock", 0}}), 1, 1);
            rig.run(1500);
            std::vector<TileCoord> own;
            for (int y = 0; y < 60; ++y)
                for (int x = 0; x < 60; ++x)
                    if (sim.grid().has_bomb_at({x, y})) own.push_back({x, y});
            const auto& stats = rig.as<CommanderBot>().stats();
            if (!ring) {
                ASSERT_TRUE(own.empty() && stats.perimeter_bombs == 0);
                continue;
            }
            ASSERT_TRUE(!own.empty() && stats.perimeter_bombs >= own.size());
            const auto& home = rig.map().hill(0);
            for (const TileCoord t : own) {
                const int32_t d = t.chebyshev_dist(home.entrance);
                ASSERT_TRUE(d >= 6 && d <= 7);
                // Enemy-facing: nearer the enemy hill than our entrance is.
                ASSERT_TRUE(t.chebyshev_dist(rig.map().hill(1).entrance) < home.entrance.chebyshev_dist(rig.map().hill(1).entrance));
            }
            // The lane stays clear: the walk to the pile is no longer, and no Worker of ours set a bomb off.
            const MapInfo after(sim);
            ASSERT_TRUE(int64_t{after.pile(0)->approach[0].cost} * 100 <= int64_t{trip} * 105);
            for (const auto w : workers) {
                const auto* s = snapshot_of(sim, w);
                ASSERT_TRUE(s != nullptr && s->hp == 10);
            }
            ASSERT_TRUE(sim.get_player_score(0) > 0);
            (void)bomber;
        }
    } TEST_END();

    TEST_CASE("Commander P21.4 A Bomber near a melee plants beside the enemy fighter, never beside our own") {
        for (const int64_t reach : {int64_t{6}, int64_t{0}}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 10, 40, 200, 10);
            const auto ours = sim.spawn_unit(0, sim::AntType::Combat, {24, 24});
            const auto theirs = sim.spawn_unit(1, sim::AntType::Combat, {26, 24});
            const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {24, 28});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            Rig rig(sim, 0, Level::Hard, meta_commander({{"bomb_fight_reach", reach}, {"bomb_perimeter", 0}, {"torch_lock", 0}}), 1, 1);
            bool planted = false;
            for (int i = 0; i < 60 && !planted; ++i) {
                rig.tick();
                const auto* e = snapshot_of(sim, theirs);
                const auto* o = snapshot_of(sim, ours);
                if (!e || !o) break;
                for (const TileCoord t : specials_of(rig, bomber)) {
                    const TileCoord enemy{e->tile_x, e->tile_y};
                    if (t.chebyshev_dist(enemy) > 2) continue;
                    planted = true;
                    ASSERT_TRUE(!(t == TileCoord{o->tile_x, o->tile_y}));
                }
            }
            ASSERT_TRUE(planted == (reach != 0));
            ASSERT_TRUE((rig.as<CommanderBot>().stats().fight_bombs > 0) == (reach != 0));
        }
    } TEST_END();

    TEST_CASE("Commander P21.5 Our Bomber defuses an enemy bomb at our hill") {
        for (const int64_t radius : {int64_t{10}, int64_t{0}}) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 6, 30, 200, 10);               // south: the bomb below lies off the lane
            sim.grid_mut().place_bomb(12, 4, 1);         // an enemy bomb 7 tiles east of our hill (4,4)
            const auto bomber = sim.spawn_unit(0, sim::AntType::Bomber, {15, 9});
            for (int x : {6, 7}) sim.spawn_unit(0, sim::AntType::Worker, {x, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 10});
            Rig rig(sim, 0, Level::Hard, meta_commander({{"bomb_defuse_radius", radius}, {"bomb_perimeter", 0}, {"torch_lock", 0}}), 1, 1);
            bool defused = false;
            for (int i = 0; i < 60 && !defused; ++i) {
                rig.tick();
                for (const TileCoord t : specials_of(rig, bomber)) defused = defused || t == TileCoord{12, 4};
            }
            ASSERT_TRUE(defused == (radius != 0));
            ASSERT_TRUE((rig.as<CommanderBot>().stats().defusals > 0) == (radius != 0));
        }
    } TEST_END();

    TEST_CASE("Commander P21.6 A Fire Ant locks an enemy hill only while it has no Fire Ant near it") {
        // 0: lock on, no enemy Fire Ant. 1: lock on, an enemy Fire Ant guards its hill. 2: lock off.
        // 3: lock on, but 12 minutes remain: a lock that early only delays the enemy's banking.
        for (int scene = 0; scene < 4; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 10, 30, 200, 10);
            const auto torch = sim.spawn_unit(0, sim::AntType::Fire, {40, 12});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
            if (scene == 1) sim.spawn_unit(1, sim::AntType::Fire, {46, 14});
            Rig rig(sim, 0, Level::Hard, meta_commander({{"torch_lock", scene == 2 ? 0 : 1}, {"torch_window_ticks", scene == 3 ? 4200 : 0}, {"bomber_meta", 0}}), 1, 1);
            const auto& their = rig.map().hill(1);
            const auto at_exit = [&](TileCoord t) {
                return std::any_of(their.starts.begin(), their.starts.end(), [t](TileCoord s) { return s.chebyshev_dist(t) <= 1; });
            };
            bool locked = false;
            for (int i = 0; i < 120 && !locked; ++i) {
                rig.tick();
                for (const TileCoord t : specials_of(rig, torch)) locked = locked || at_exit(t);
            }
            ASSERT_TRUE(locked == (scene == 0));
            ASSERT_TRUE((rig.as<CommanderBot>().stats().torch_locks > 0) == (scene == 0));
        }
    } TEST_END();

    TEST_CASE("Commander P21.7 Free Combat Ants strike an enemy Fire Ant they outmatch; a duel spares one at its own hill") {
        // 0: on our half (hunt on). 1: the same with the hunt off. 2: beside its own hill (50,4) keeping its wall: no clean
        // shot in a duel. 3: the same in a team, where the deep hunt pays.
        for (int scene = 0; scene < 4; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            if (scene == 3) sim.form_alliance(0, 2);
            add_pile(sim, 10, 30, 200, 10);
            const int32_t x = scene >= 2 ? 40 : 15;
            const auto a = sim.spawn_unit(0, sim::AntType::Combat, {x, 15});
            const auto b = sim.spawn_unit(0, sim::AntType::Combat, {x + 1, 15});
            const auto torch = sim.spawn_unit(1, sim::AntType::Fire, {x + 4, scene >= 2 ? 10 : 16});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            Rig rig(sim, 0, Level::Hard, meta_commander({{"torch_hunt_reach", scene == 1 ? 0 : 6}, {"bomber_meta", 0}}), 1, 1);
            bool struck = false;
            for (int i = 0; i < 30 && !struck; ++i) {
                rig.tick();
                const auto* e = snapshot_of(sim, torch);
                for (const auto& sent : rig.proposed) {
                    const auto& c = sent.second;
                    struck = struck || (e && c.type == CommandType::GroupAttack && c.tile_x == e->tile_x && c.tile_y == e->tile_y &&
                                        (std::find(c.ants.begin(), c.ants.end(), a) != c.ants.end() ||
                                         std::find(c.ants.begin(), c.ants.end(), b) != c.ants.end()));
                }
            }
            const bool hunts = scene == 0 || scene == 3;
            ASSERT_TRUE((rig.as<CommanderBot>().stats().torch_hunts > 0) == hunts);
            if (hunts) ASSERT_TRUE(struck);
        }
    } TEST_END();
}
