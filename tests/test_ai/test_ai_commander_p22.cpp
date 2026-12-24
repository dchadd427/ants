// Phase 22 (#691): CommanderBot's human-playtest fixes (src/ants_ai/commander_meta.cpp, commander_bot.cpp).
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

std::unique_ptr<CommanderBot> p22_commander(std::initializer_list<std::pair<const char*, int64_t>> knobs) {
    auto p = CommanderParams::for_level(Level::Hard);
    std::string err;
    for (const auto& k : knobs) {
        if (!set_commander_param(p, k.first, k.second, err)) std::fprintf(stderr, "bad knob %s\n", err.c_str());
    }
    return std::make_unique<CommanderBot>(Level::Hard, CommanderStyle::Balanced, p);
}

bool has(const std::vector<uint32_t>& ids, uint32_t id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); }

}  // namespace

void run_commander_p22_tests() {
    TEST_CASE("Commander P22.1 Human-playtest knobs have defaults, are set by name, and each has an off value") {
        const auto p = CommanderParams::for_level(Level::Hard);
        ASSERT_TRUE(p.thief_guard == 1 && p.thief_guard_radius == 8 && p.thief_guard_reach == 9 && p.thief_guard_workers == 2);
        ASSERT_TRUE(p.torch_opportunist == 1 && p.torch_open_tick == 3600 && p.torch_hat_radius == 8);
        ASSERT_TRUE(p.bomb_duel_near == 8 && p.bomb_duel_far == 24 && p.bomb_duel_after == 600);
        ASSERT_TRUE(p.team_supply_flow == 1 && p.team_hatch_cap == 4);
        ASSERT_TRUE(p.team_control == 0 && p.team_assist == 0 && p.team_rally == 0);
        size_t count = 0;
        const CommanderKnob* knobs = commander_knobs(count);
        std::set<std::string> names;
        for (size_t i = 0; i < count; ++i) names.insert(knobs[i].name);
        ASSERT_TRUE(names.size() == count);
        for (const char* name : {"thief_guard", "thief_guard_radius", "thief_guard_reach", "thief_guard_workers", "torch_opportunist",
                                 "torch_open_tick", "torch_hat_radius", "bomb_duel_near", "bomb_duel_far", "bomb_duel_after",
                                 "team_supply_flow", "team_hatch_cap", "team_control", "team_assist", "team_rally"})
            ASSERT_TRUE(names.count(name) == 1);
        auto q = p;
        std::string err;
        ASSERT_TRUE(set_commander_param(q, "thief_guard", 0, err) && q.thief_guard == 0);
        ASSERT_TRUE(set_commander_param(q, "team_hatch_cap", 3, err) && q.team_hatch_cap == 3);
        ASSERT_TRUE(set_commander_param(q, "torch_opportunist", 2, err) && !set_commander_param(q, "torch_opportunist", 3, err));
        ASSERT_TRUE(!set_commander_param(q, "thief_guard_workers", 6, err));
    } TEST_END();

    TEST_CASE("Commander P22.2 On open ground an approaching enemy Thief is swarmed before it steals: Combat first, else Workers") {
        // 0: guard on, Workers only. 1: guard off (Phase 21 waited for a theft). 2: guard on with a Combat Ant beside the
        // Thief: it answers alone. 3: guard on but our bank is empty: nothing to steal.
        for (int scene = 0; scene < 4; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            sim.set_player_score(0, scene == 3 ? 0 : 300);
            add_pile(sim, 24, 30, 200, 10);
            std::vector<uint32_t> workers;
            for (int x : {10, 11, 12}) workers.push_back(sim.spawn_unit(0, sim::AntType::Worker, {x, 10}));
            const auto combat = scene == 2 ? sim.spawn_unit(0, sim::AntType::Combat, {13, 8}) : 0u;
            const auto thief = sim.spawn_unit(1, sim::AntType::Thief, {14, 6});
            Rig rig(sim, 0, Level::Hard, p22_commander({{"thief_guard", scene == 1 ? 0 : 1}, {"bomber_meta", 0}, {"torch_lock", 0}}), 1, 1);
            bool struck = false, pulled = false;
            for (int i = 0; i < 40 && !struck; ++i) {
                rig.tick();
                const auto* e = snapshot_of(sim, thief);
                for (const auto& sent : rig.proposed) {
                    const auto& c = sent.second;
                    if (!e || c.type != CommandType::GroupAttack || c.tile_x != e->tile_x || c.tile_y != e->tile_y) continue;
                    struck = true;
                    for (const auto w : workers) pulled = pulled || has(c.ants, w);
                    if (scene == 2) ASSERT_TRUE(has(c.ants, combat));
                }
            }
            const auto& stats = rig.as<CommanderBot>().stats();
            // The swarm came before any theft: the bank is untouched.
            ASSERT_TRUE(sim.get_player_score(0) == (scene == 3 ? 0 : 300));
            // The guard itself only pulls Workers when no Combat Ant is near: in scene 2 the Combat Ant strikes (the older hunt may
            // be first) and no Worker leaves its food.
            ASSERT_TRUE((stats.thief_guards > 0) == (scene == 0));
            if (scene == 0) ASSERT_TRUE(struck && pulled && stats.thief_guard_workers >= 1 && stats.thief_guard_workers <= 2);
            if (scene == 1 || scene == 3) ASSERT_TRUE(!pulled);
            if (scene == 2) ASSERT_TRUE(struck && !pulled && stats.thief_guard_workers == 0);
        }
    } TEST_END();

    TEST_CASE("Commander P22.3 Once the enemy loses its Fire Ant, our Fire Ant locks its hill mid-game") {
        // 12 minutes remain: Phase 21 locked only in the last 3.5. 0: their Fire Ant dies, the lock goes in. 1: the same
        // with torch_opportunist off. 2: their Fire Ant dies but a Fire hat lies beside their hill. 3: it never dies.
        // 4: scene 0 in a 2v2 at torch_opportunist 1 (duels only: it cost MEDIUM's Thief raids). 5: the same at 2.
        for (int scene = 0; scene < 6; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            if (scene >= 4) sim.form_alliance(0, 2);
            add_pile(sim, 10, 30, 200, 10);
            const auto torch = sim.spawn_unit(0, sim::AntType::Fire, {40, 12});
            sim.spawn_unit(0, sim::AntType::Worker, {6, 10});
            sim.spawn_unit(1, sim::AntType::Worker, {50, 30});
            const auto theirs = sim.spawn_unit(1, sim::AntType::Fire, {30, 40});
            if (scene == 2) sim.grid_mut().place_powerup(46, 12, 2);     // a Fire hat beside their hill (50,4)
            Rig rig(sim, 0, Level::Hard, p22_commander({{"torch_opportunist", scene == 1 ? 0 : scene == 5 ? 2 : 1}, {"bomber_meta", 0},
                                                        {"torch_hunt_reach", 0}}), 1, 1);
            const auto& their = rig.map().hill(1);
            const auto at_exit = [&](TileCoord t) {
                return std::any_of(their.starts.begin(), their.starts.end(), [t](TileCoord s) { return s.chebyshev_dist(t) <= 1; });
            };
            rig.run(20);
            if (scene != 3) sim.kill_unit(theirs);
            bool locked = false;
            for (int i = 0; i < 200 && !locked; ++i) {
                rig.tick();
                for (const auto& sent : rig.proposed) {
                    const auto& c = sent.second;
                    locked = locked || (c.type == CommandType::GroupSpecial && c.ants == std::vector<uint32_t>{torch} && at_exit({c.tile_x, c.tile_y}));
                }
            }
            const auto& stats = rig.as<CommanderBot>().stats();
            const bool locks = scene == 0 || scene == 5;
            ASSERT_TRUE(locked == locks);
            ASSERT_TRUE((stats.torch_opportunist_plans > 0) == locks);
            if (scene != 1) ASSERT_TRUE((stats.torch_kills_seen > 0) == (scene != 3));
        }
    } TEST_END();

    TEST_CASE("Commander P22.4 A duel Worker near a Bomber hat beyond Phase 21's 10 tiles takes it") {
        // The hat lies 16 tiles from our hill (the TREASURE blind spot). 0: a Worker works 6 tiles from it. 1: bomb_duel_near
        // off (Phase 21). 2: every Worker is 12 tiles away. 3: the same 12 tiles under an enemy Thief's pressure.
        for (int scene = 0; scene < 4; ++scene) {
            sim::SimulationEngine sim;
            empty_field(sim);
            add_pile(sim, 30, 30, 200, 10);
            sim.grid_mut().place_powerup(24, 9, 1);       // a Bomber hat east of our hill (4,4)
            const int32_t x = scene >= 2 ? 12 : 18;
            for (int dx : {0, 1, 2}) sim.spawn_unit(0, sim::AntType::Worker, {x - dx, 10 + dx});
            sim.spawn_unit(1, scene == 3 ? sim::AntType::Thief : sim::AntType::Worker, {50, 10});
            Rig rig(sim, 0, Level::Hard, p22_commander({{"bomb_duel_near", scene == 1 ? 0 : 8}, {"bomb_duel_after", 0}, {"torch_lock", 0},
                                                        {"thief_guard", 0}}), 1, 1);
            const MapInfo map(sim);
            const TileCoord hat{24, 9};
            ASSERT_TRUE(hat.chebyshev_dist(map.hill(0).entrance) > 10);
            bool sent = false;
            for (int i = 0; i < 40 && !sent; ++i) {
                rig.tick();
                for (const auto& e : rig.proposed)
                    sent = sent || (e.second.type == CommandType::GroupMove && e.second.tile_x == 24 && e.second.tile_y == 9);
            }
            const bool taken = scene == 0 || scene == 3;
            ASSERT_TRUE(sent == taken);
            ASSERT_TRUE((rig.as<CommanderBot>().stats().duel_bomber_grabs > 0) == taken);
        }
    } TEST_END();

    TEST_CASE("Commander P22.5 SMALL 2v2: the Fire Ant hunt goes before the water-lane supplies' harvest click") {
        // An enemy Fire Ant on our half beside two of our Combat Ants. With team_supply_flow 0 the opening's harvest clicks
        // ended the look in team_supplies, before hunt_torch; with 1 the hunt strikes at the first look.
        uint64_t hunts[2]{};
        for (const int64_t flow : {int64_t{0}, int64_t{1}}) {
            sim::SimulationEngine sim;
            start_match(sim, "SMALL", 1, 0x0F);
            sim.form_alliance(0, 3);
            sim.form_alliance(1, 2);
            const MapInfo map(sim);
            const TileCoord home = map.hill(0).entrance;
            const TileCoord near{home.x + 3, home.y + 4};
            sim.spawn_unit(0, sim::AntType::Combat, near);
            sim.spawn_unit(0, sim::AntType::Combat, {near.x + 1, near.y});
            sim.spawn_unit(1, sim::AntType::Fire, {near.x + 3, near.y + 1});
            Rig rig(sim, 0, Level::Hard, p22_commander({{"team_supply_flow", flow}, {"bomber_meta", 0}}), 1, 1);
            for (int i = 0; i < 60 && !hunts[flow]; ++i) {
                rig.tick();
                if (rig.as<CommanderBot>().stats().torch_hunts) hunts[flow] = sim.current_tick();
            }
        }
        ASSERT_TRUE(hunts[1] > 0);
        ASSERT_TRUE(hunts[0] == 0 || hunts[0] > hunts[1]);
    } TEST_END();
}
