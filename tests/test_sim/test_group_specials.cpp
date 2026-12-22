// Comprehensive unit tests for deterministic group special command planning (Issue #79):
// multi-Thief simultaneous raids, cooperative multi-Fire ignite/extinguish, cooperative
// multi-Bomber plant/defuse, tile rasterization, mixed-type rejection, edge cases, and
// lockstep determinism via standard sim::CommandType::GroupSpecial commands.
#include "ants_sim/group_special.hpp"
#include "ants_sim/sim_engine.hpp"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <iomanip>
#include <iostream>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../common/test_assert.hpp"

using namespace ants::sim;

static int g_test_count = 0;
static int g_test_failures = 0;
static int g_assert_count = 0;

inline void run_test_case(const std::string& name, const std::function<void()>& fn) {
    ++g_test_count;
    std::cout << "  RUNNING: " << std::left << std::setw(88) << name << " ... " << std::flush;
    const int prev = g_test_failures;
    try {
        fn();
    } catch (const std::exception& e) {
        std::cout << "FAILED! Exception: " << e.what() << "\n";
        ++g_test_failures;
        return;
    }
    if (g_test_failures == prev) std::cout << "PASS\n";
}

namespace {

void make_world(SimulationEngine& sim, uint32_t seed = 42u) {
    sim.init_test_world(60, 60, seed, 720000);
    sim.set_anthill(0, TileCoord{4, 4});
    sim.set_anthill(1, TileCoord{48, 48});
    sim.set_player_score(0, 200);
    sim.set_player_score(1, 500);
}

void tick_until(SimulationEngine& sim, int max_ticks, const std::function<bool()>& pred) {
    for (int t = 0; t < max_ticks; ++t) {
        if (pred()) return;
        sim.tick();
    }
}

void make_mud(SimulationEngine& sim, int32_t x, int32_t y) {
    auto& c = sim.grid_mut().get_cell_mut(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
    c.is_mud = true;
    c.surface_type = SurfaceType::Mud;
}

void make_water(SimulationEngine& sim, int32_t x, int32_t y) {
    auto& c = sim.grid_mut().get_cell_mut(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
    c.terrain_type = TERRAIN_WATER;
    c.surface_type = SurfaceType::Water;
}

}  // namespace

int main() {
    std::cout << "=======================================================\n"
              << " Group special commands (Issue #79): sim planner tests\n"
              << "=======================================================\n";

    TEST_CASE("1.1 Homogeneous type check accepts Thieves, Fire Ants, Bombers and rejects mixed/unsupported") {
        SimulationEngine sim;
        make_world(sim);
        const uint32_t t1 = sim.spawn_unit(0, AntType::Thief, TileCoord{10, 10});
        const uint32_t t2 = sim.spawn_unit(0, AntType::Thief, TileCoord{11, 10});
        const uint32_t f1 = sim.spawn_unit(0, AntType::Fire, TileCoord{12, 10});
        const uint32_t f2 = sim.spawn_unit(0, AntType::Fire, TileCoord{13, 10});
        const uint32_t b1 = sim.spawn_unit(0, AntType::Bomber, TileCoord{14, 10});
        const uint32_t b2 = sim.spawn_unit(0, AntType::Bomber, TileCoord{15, 10});
        const uint32_t w1 = sim.spawn_unit(0, AntType::Worker, TileCoord{16, 10});
        const uint32_t c1 = sim.spawn_unit(0, AntType::Combat, TileCoord{17, 10});
        const uint32_t s1 = sim.spawn_unit(0, AntType::Swimmer, TileCoord{18, 10});
        const uint32_t enemy_t = sim.spawn_unit(1, AntType::Thief, TileCoord{40, 40});

        AntType out = AntType::Worker;
        ASSERT_TRUE(is_homogeneous_group_special(sim, 0, {t1, t2}, out));
        ASSERT_EQ(out, AntType::Thief);
        ASSERT_TRUE(is_homogeneous_group_special(sim, 0, {f1, f2, f1}, out));
        ASSERT_EQ(out, AntType::Fire);
        ASSERT_TRUE(is_homogeneous_group_special(sim, 0, {b1, b2}, out));
        ASSERT_EQ(out, AntType::Bomber);

        // Mixed-type selections are strictly rejected.
        ASSERT_FALSE(is_homogeneous_group_special(sim, 0, {t1, w1}, out));
        ASSERT_FALSE(is_homogeneous_group_special(sim, 0, {f1, b1}, out));
        ASSERT_FALSE(is_homogeneous_group_special(sim, 0, {f1, c1}, out));
        ASSERT_FALSE(is_homogeneous_group_special(sim, 0, {b1, t1}, out));

        // Unsupported types and empty / foreign selections are rejected.
        ASSERT_FALSE(is_homogeneous_group_special(sim, 0, {w1}, out));
        ASSERT_FALSE(is_homogeneous_group_special(sim, 0, {c1}, out));
        ASSERT_TRUE(is_homogeneous_group_special(sim, 0, {s1}, out));
        ASSERT_FALSE(is_homogeneous_group_special(sim, 0, {}, out));
        ASSERT_FALSE(is_homogeneous_group_special(sim, 0, {enemy_t}, out));

        // Foreign / dead IDs mixed into a valid own selection are ignored safely.
        ASSERT_TRUE(is_homogeneous_group_special(sim, 0, {t1, enemy_t, t2}, out));
        ASSERT_EQ(out, AntType::Thief);
    } TEST_END();

    TEST_CASE("1.2 Tile rasterization: Bresenham segments, filled rectangles, deduplication, and caps") {
        std::vector<TileCoord> path;
        append_tile_segment(path, TileCoord{5, 5}, TileCoord{9, 5});
        ASSERT_EQ(path.size(), 5u);
        ASSERT_EQ(path[0], (TileCoord{5, 5}));
        ASSERT_EQ(path[4], (TileCoord{9, 5}));

        // Appending from the last tile deduplicates the shared corner.
        append_tile_segment(path, TileCoord{9, 5}, TileCoord{9, 8});
        ASSERT_EQ(path.size(), 8u);
        ASSERT_EQ(path.back(), (TileCoord{9, 8}));

        // Diagonal segment covers every step from (10,10) to (13,13).
        std::vector<TileCoord> diag;
        append_tile_segment(diag, TileCoord{10, 10}, TileCoord{13, 13});
        ASSERT_EQ(diag.size(), 4u);
        ASSERT_EQ(diag[1], (TileCoord{11, 11}));
        ASSERT_EQ(diag[2], (TileCoord{12, 12}));

        // Filled rectangle handles reversed corners cleanly.
        const std::vector<TileCoord> rect = rasterize_tile_rect(TileCoord{12, 11}, TileCoord{10, 10});
        ASSERT_EQ(rect.size(), 6u);
        ASSERT_EQ(rect.front(), (TileCoord{10, 10}));
        ASSERT_EQ(rect.back(), (TileCoord{10, 11}));
        ASSERT_EQ(rect[3], (TileCoord{12, 11}));
        ASSERT_EQ(rasterize_tile_rect({0, 0}, {31, 31}).size(), 512u);

        // Cap enforcement.
        const std::vector<TileCoord> capped = rasterize_tile_rect(TileCoord{0, 0}, TileCoord{20, 20}, 10u);
        ASSERT_EQ(capped.size(), 10u);
    } TEST_END();

    TEST_CASE("2.1 Multi-Thief simultaneous raid: 3 Thieves raid enemy anthill together and steal 150 total") {
        SimulationEngine sim;
        make_world(sim);
        const uint32_t t1 = sim.spawn_unit(0, AntType::Thief, TileCoord{40, 48});
        const uint32_t t2 = sim.spawn_unit(0, AntType::Thief, TileCoord{40, 49});
        const uint32_t t3 = sim.spawn_unit(0, AntType::Thief, TileCoord{40, 50});
        sim.tick();

        const GroupSpecialPlan plan = plan_group_special_commands(
            sim, 0, {t1, t2, t3}, {TileCoord{49, 49}});
        ASSERT_EQ(plan.kind, GroupSpecialKind::ThiefRaid);
        ASSERT_EQ(plan.commands.size(), 1u);
        ASSERT_EQ(plan.commands[0].type, CommandType::GroupSpecial);
        ASSERT_EQ(plan.commands[0].ants.size(), 3u);
        ASSERT_EQ(plan.ants_left_out, 0u);

        const CommandResult res = sim.apply_command(plan.commands[0]);
        ASSERT_TRUE(res.accepted());
        ASSERT_EQ(res.needing_order, 3u);

        // Run until all 3 Thieves finish raiding enemy base and return stolen food to home hill.
        tick_until(sim, 2200, [&]() {
            return sim.get_player_score(1) <= 350 && sim.get_player_score(0) >= 350;
        });
        ASSERT_EQ(sim.get_player_score(1), 350);
        ASSERT_EQ(sim.get_player_score(0), 350);
    } TEST_END();

    TEST_CASE("2.2 Multi-Thief raid chunking (>32 Thieves nearest-first) and guardrails (allied/own/187/dropped/mixed)") {
        SimulationEngine sim;
        make_world(sim);
        std::vector<uint32_t> thieves;
        for (int i = 0; i < 40; ++i) {
            const int32_t x = 10 + (i % 10);
            const int32_t y = 10 + (i / 10);
            thieves.push_back(sim.spawn_unit(0, AntType::Thief, TileCoord{x, y}));
        }
        sim.tick();

        const GroupSpecialPlan chunked = plan_group_special_commands(
            sim, 0, thieves, {TileCoord{49, 49}});
        ASSERT_EQ(chunked.kind, GroupSpecialKind::ThiefRaid);
        ASSERT_EQ(chunked.commands.size(), 2u);
        ASSERT_EQ(chunked.commands[0].ants.size(), kMaxCommandAnts);
        ASSERT_EQ(chunked.commands[1].ants.size(), 8u);
        ASSERT_EQ(chunked.ants_left_out, 0u);
        // Nearest thief (19,13, Chebyshev 37 to raid tile 51,50) is in chunk 0; farthest thief (10,10, Chebyshev 41) is in chunk 1.
        ASSERT_TRUE(std::find(chunked.commands[0].ants.begin(), chunked.commands[0].ants.end(), thieves.back()) !=
                    chunked.commands[0].ants.end());
        ASSERT_TRUE(std::find(chunked.commands[1].ants.begin(), chunked.commands[1].ants.end(), thieves.front()) !=
                    chunked.commands[1].ants.end());

        // Budget cap of 1 command leaves 8 ants out.
        const GroupSpecialPlan capped = plan_group_special_commands(
            sim, 0, thieves, {TileCoord{49, 49}}, GroupSpecialKind::ThiefRaid, 1u);
        ASSERT_EQ(capped.commands.size(), 1u);
        ASSERT_EQ(capped.ants_left_out, 8u);

        // Own anthill and plain ground refused.
        ASSERT_TRUE(plan_group_special_commands(sim, 0, {thieves[0], thieves[1]}, {TileCoord{5, 5}}).empty());
        ASSERT_TRUE(plan_group_special_commands(sim, 0, {thieves[0], thieves[1]}, {TileCoord{25, 25}}).empty());

        // Mixed Thief + Worker refused.
        const uint32_t worker = sim.spawn_unit(0, AntType::Worker, TileCoord{20, 20});
        ASSERT_TRUE(plan_group_special_commands(sim, 0, {thieves[0], worker}, {TileCoord{49, 49}}).empty());

        // Allied enemy anthill refused.
        sim.form_alliance(0, 1);
        ASSERT_TRUE(plan_group_special_commands(sim, 0, {thieves[0], thieves[1]}, {TileCoord{49, 49}}).empty());
        sim.break_alliance(0, 1);

        // Dropped enemy anthill refused.
        sim.drop_player(1);
        ASSERT_TRUE(plan_group_special_commands(sim, 0, {thieves[0], thieves[1]}, {TileCoord{49, 49}}).empty());

        // 187 closed-hill mode refused.
        SimulationEngine sim187;
        sim187.set_game_mode(GameMode::Kills187);
        make_world(sim187);
        const uint32_t a1 = sim187.spawn_unit(0, AntType::Thief, TileCoord{30, 30});
        const uint32_t a2 = sim187.spawn_unit(0, AntType::Thief, TileCoord{31, 30});
        ASSERT_TRUE(plan_group_special_commands(sim187, 0, {a1, a2}, {TileCoord{49, 49}}).empty());
    } TEST_END();

    TEST_CASE("3.1 Multi-Fire cooperative ignite and extinguish with invalid terrain filtering") {
        SimulationEngine sim;
        make_world(sim);
        make_mud(sim, 21, 20);
        make_water(sim, 23, 20);

        const uint32_t f1 = sim.spawn_unit(0, AntType::Fire, TileCoord{18, 22});
        const uint32_t f2 = sim.spawn_unit(0, AntType::Fire, TileCoord{20, 22});
        const uint32_t f3 = sim.spawn_unit(0, AntType::Fire, TileCoord{24, 22});
        sim.tick();

        // Stroke crosses mud (21,20) and water (23,20) -> 3 valid tiles (20,20), (22,20), (24,20) plus 1 overflow (25,20).
        const std::vector<TileCoord> stroke = {
            {20, 20}, {21, 20}, {22, 20}, {23, 20}, {24, 20}, {25, 20}
        };
        const GroupSpecialPlan ignite = plan_group_special_commands(sim, 0, {f1, f2, f3}, stroke);
        ASSERT_EQ(ignite.kind, GroupSpecialKind::FireIgnite);
        ASSERT_EQ(ignite.commands.size(), 3u);
        ASSERT_EQ(ignite.remaining_tiles.size(), 1u);
        ASSERT_EQ(ignite.remaining_tiles[0], (TileCoord{25, 20}));

        // All 3 assignments use distinct ants and distinct valid tiles.
        std::set<uint32_t> used_ants;
        std::set<std::pair<int32_t, int32_t>> used_tiles;
        for (const SpecialAssignment& a : ignite.assignments) {
            used_ants.insert(a.ant_id);
            used_tiles.insert({a.tile.x, a.tile.y});
        }
        ASSERT_EQ(used_ants.size(), 3u);
        ASSERT_EQ(used_tiles.size(), 3u);
        ASSERT_EQ(used_tiles.count({21, 20}), 0u);
        ASSERT_EQ(used_tiles.count({23, 20}), 0u);

        for (const Command& cmd : ignite.commands) {
            ASSERT_EQ(cmd.type, CommandType::GroupSpecial);
            ASSERT_EQ(cmd.ants.size(), 1u);
            ASSERT_TRUE(sim.apply_command(cmd).accepted());
        }

        tick_until(sim, 300, [&]() {
            return sim.has_fire_at(TileCoord{20, 20}) &&
                   sim.has_fire_at(TileCoord{22, 20}) &&
                   sim.has_fire_at(TileCoord{24, 20});
        });
        ASSERT_TRUE(sim.has_fire_at(TileCoord{20, 20}));
        ASSERT_TRUE(sim.has_fire_at(TileCoord{22, 20}));
        ASSERT_TRUE(sim.has_fire_at(TileCoord{24, 20}));

        // Wait for ants to return to idle, then cooperatively extinguish all 3 fire walls.
        tick_until(sim, 100, [&]() {
            return sim.get_unit(f1).loco_action == AntUnit::kActionIdle &&
                   sim.get_unit(f2).loco_action == AntUnit::kActionIdle &&
                   sim.get_unit(f3).loco_action == AntUnit::kActionIdle;
        });

        const GroupSpecialPlan ext = plan_group_special_commands(
            sim, 0, {f1, f2, f3}, {TileCoord{20, 20}, TileCoord{22, 20}, TileCoord{24, 20}});
        ASSERT_EQ(ext.kind, GroupSpecialKind::FireExtinguish);
        ASSERT_EQ(ext.commands.size(), 3u);
        for (const Command& cmd : ext.commands) {
            ASSERT_TRUE(sim.apply_command(cmd).accepted());
        }
        tick_until(sim, 300, [&]() {
            return !sim.has_fire_at(TileCoord{20, 20}) &&
                   !sim.has_fire_at(TileCoord{22, 20}) &&
                   !sim.has_fire_at(TileCoord{24, 20});
        });
        ASSERT_FALSE(sim.has_fire_at(TileCoord{20, 20}));
        ASSERT_FALSE(sim.has_fire_at(TileCoord{22, 20}));
        ASSERT_FALSE(sim.has_fire_at(TileCoord{24, 20}));
    } TEST_END();

    TEST_CASE("Bomber peels disconnected L strokes independently toward the squad") {
        SimulationEngine sim;
        make_world(sim);
        std::vector<TileCoord> tiles{{20, 20}, {26, 20}, {20, 21}, {26, 21}, {21, 20}, {25, 20}};
        order_special_tiles(sim.grid(), GroupSpecialKind::BomberPlant, tiles, {23, 20});
        ASSERT_EQ(tiles, (std::vector<TileCoord>{{20, 21}, {20, 20}, {21, 20},
                                                 {26, 21}, {26, 20}, {25, 20}}));
    } TEST_END();

    TEST_CASE("3.2 Multi-Bomber deepest-first area planting, cooperative defuse, and lockstep determinism") {
        SimulationEngine sim_a;
        SimulationEngine sim_b;
        make_world(sim_a, 777u);
        make_world(sim_b, 777u);

        auto spawn_squad = [](SimulationEngine& s) {
            std::vector<uint32_t> ids;
            // Enclose three sides so the only exits are west of the box.
            for (int i = 20; i <= 22; ++i) {
                s.set_terrain(i, 19, TERRAIN_OBSTACLE);
                s.set_terrain(i, 23, TERRAIN_OBSTACLE);
                s.set_terrain(23, i, TERRAIN_OBSTACLE);
            }
            // Lead from the center so the single retreat exit is (19,21).
            ids.push_back(s.spawn_unit(0, AntType::Bomber, TileCoord{14, 21}));
            ids.push_back(s.spawn_unit(0, AntType::Bomber, TileCoord{14, 20}));
            ids.push_back(s.spawn_unit(0, AntType::Bomber, TileCoord{14, 22}));
            s.tick();
            return ids;
        };
        const std::vector<uint32_t> squad_a = spawn_squad(sim_a);
        const std::vector<uint32_t> squad_b = spawn_squad(sim_b);
        ASSERT_EQ(squad_a, squad_b);

        // 3x3 rectangle east of the squad (x=20..22, y=20..22): farthest column (x=22) is prioritized on wave 1.
        const std::vector<TileCoord> area = rasterize_tile_rect(TileCoord{20, 20}, TileCoord{22, 22});
        ASSERT_EQ(area.size(), 9u);

        const GroupSpecialPlan plan_a = plan_group_special_commands(sim_a, 0, squad_a, area);
        const GroupSpecialPlan plan_b = plan_group_special_commands(sim_b, 0, squad_b, area);
        ASSERT_EQ(plan_a.kind, GroupSpecialKind::BomberPlant);
        ASSERT_EQ(plan_a.commands.size(), 3u);
        ASSERT_EQ(plan_a.remaining_tiles.size(), 6u);
        ASSERT_EQ(plan_a.commands.size(), plan_b.commands.size());

        // Every wave-1 target must be in the farthest column x=22 so Bombers retreat backward without trapping themselves.
        for (const SpecialAssignment& a : plan_a.assignments) {
            ASSERT_EQ(a.tile.x, 22);
        }

        for (size_t i = 0; i < plan_a.commands.size(); ++i) {
            ASSERT_TRUE(sim_a.apply_command(plan_a.commands[i]).accepted());
            ASSERT_TRUE(sim_b.apply_command(plan_b.commands[i]).accepted());
        }

        // Verify lockstep determinism across 300 ticks.
        for (int t = 0; t < 300; ++t) {
            sim_a.tick();
            sim_b.tick();
            ASSERT_EQ(sim_a.state_hash().total, sim_b.state_hash().total);
        }

        ASSERT_TRUE(sim_a.has_bomb_at(TileCoord{22, 20}));
        ASSERT_TRUE(sim_a.has_bomb_at(TileCoord{22, 21}));
        ASSERT_TRUE(sim_a.has_bomb_at(TileCoord{22, 22}));

        // Cooperatively defuse all 3 planted bombs without any detonation.
        tick_until(sim_a, 100, [&]() {
            return sim_a.get_unit(squad_a[0]).loco_action == AntUnit::kActionIdle &&
                   sim_a.get_unit(squad_a[1]).loco_action == AntUnit::kActionIdle &&
                   sim_a.get_unit(squad_a[2]).loco_action == AntUnit::kActionIdle;
        });

        const GroupSpecialPlan defuse = plan_group_special_commands(
            sim_a, 0, squad_a, {TileCoord{22, 20}, TileCoord{22, 21}, TileCoord{22, 22}});
        ASSERT_EQ(defuse.kind, GroupSpecialKind::BomberDefuse);
        ASSERT_EQ(defuse.commands.size(), 3u);
        for (const Command& cmd : defuse.commands) {
            ASSERT_TRUE(sim_a.apply_command(cmd).accepted());
        }
        tick_until(sim_a, 300, [&]() {
            return !sim_a.has_bomb_at(TileCoord{22, 20}) &&
                   !sim_a.has_bomb_at(TileCoord{22, 21}) &&
                   !sim_a.has_bomb_at(TileCoord{22, 22});
        });
        ASSERT_FALSE(sim_a.has_bomb_at(TileCoord{22, 20}));
        ASSERT_FALSE(sim_a.has_bomb_at(TileCoord{22, 21}));
        ASSERT_FALSE(sim_a.has_bomb_at(TileCoord{22, 22}));
        ASSERT_EQ(sim_a.get_player_stats(0).bombs_defused, 3u);
    } TEST_END();

    std::cout << "\nSummary: " << (g_test_count - g_test_failures) << "/" << g_test_count
              << " passed (" << g_assert_count << " assertions)\n";
    return g_test_failures == 0 ? 0 : 1;
}
