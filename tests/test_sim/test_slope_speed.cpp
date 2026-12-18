// Unit and integration tests for Issue #305: slope-based movement speed scaling and A* uphill weighting.
#include "ants_sim/movement_tables.hpp"
#include "ants_sim/sim_engine.hpp"
#include "../common/test_assert.hpp"

#include <cstdint>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>

using namespace ants::sim;

static int g_test_count = 0;
static int g_test_failures = 0;
static int g_assert_count = 0;

inline void run_test_case(const std::string& name, const std::function<void()>& fn) {
    ++g_test_count;
    std::cout << "  RUNNING: " << std::left << std::setw(84) << name << " ... " << std::flush;
    const int prev = g_test_failures;
    try {
        fn();
    } catch (const std::exception& e) {
        std::cout << "FAILED! Exception: " << e.what() << "\n";
        ++g_test_failures;
        return;
    }
    if (g_test_failures == prev) {
        std::cout << "PASSED\n";
    }
}

static uint32_t run_walk_race(SimulationEngine& eng, TileCoord start, TileCoord dest, uint32_t max_ticks = 400u) {
    const uint32_t aid = eng.spawn_unit(0, AntType::Worker, start);
    if (aid == 0u) return max_ticks + 1u;
    eng.issue_move_order(aid, dest);
    for (uint32_t t = 1u; t <= max_ticks; ++t) {
        eng.tick();
        const auto st = eng.get_world_state();
        for (const auto& ant : st.ants) {
            if (ant.id == aid && ant.tile_x == dest.x && ant.tile_y == dest.y && ant.state != UnitState::Walking) {
                return t;
            }
        }
    }
    return max_ticks + 1u;
}

int main() {
    std::cout << "Running test_slope_speed (Issue #305)...\n";

    run_test_case("SS1. Fixed-point slope speed curve (-25% uphill, 100% flat, +10% downhill)", [] {
        ASSERT_EQ(movement::slope_speed_permille(0, false), 1000u);
        ASSERT_EQ(movement::slope_speed_permille(0, true), 1000u);

        // Partial & full uphill
        ASSERT_EQ(movement::slope_speed_permille(50, false), 875u);
        ASSERT_EQ(movement::slope_speed_permille(100, false), 750u);
        ASSERT_EQ(movement::slope_speed_permille(2500, false), 750u); // clamped, never stalls

        // Partial & full downhill
        ASSERT_EQ(movement::slope_speed_permille(-50, false), 1050u);
        ASSERT_EQ(movement::slope_speed_permille(-100, false), 1100u);
        ASSERT_EQ(movement::slope_speed_permille(-2500, false), 1100u);

        // Diagonal normalization (10/14) makes same elevation rise gentler over longer diagonal distance
        ASSERT_TRUE(movement::slope_speed_permille(100, true) > movement::slope_speed_permille(100, false));
        ASSERT_EQ(movement::slope_speed_permille(100, true), 823u); // effective delta = 71 -> 1000 - (250*71)/100 = 823

        // Step duration scaling
        ASSERT_EQ(movement::slope_step_duration_ms(60u, 0, false), 60u);
        ASSERT_EQ(movement::slope_step_duration_ms(60u, 100, false), 80u);  // 60 * 1000 / 750 = 80 ms (-25% speed)
        ASSERT_EQ(movement::slope_step_duration_ms(60u, -100, false), 55u); // round(60000 / 1100) = 55 ms (+10% speed)
        ASSERT_EQ(movement::slope_step_duration_ms(1u, -100, false), 1u);   // never rounds to 0

        // A* edge cost: uphill penalized, flat & downhill preserve heuristic admissibility (>= base_cost)
        ASSERT_EQ(movement::slope_step_cost(20u, 0, false), 20u);
        ASSERT_EQ(movement::slope_step_cost(20u, -100, false), 20u);
        ASSERT_EQ(movement::slope_step_cost(20u, 100, false), 27u); // +33% cost on steep uphill
        ASSERT_EQ(movement::slope_step_cost(8000u, 100, false), 8000u);
        ASSERT_TRUE(movement::slope_step_cost(7500u, 100, false) < 8000u);
    });

    run_test_case("SS2. Live simulation race: uphill slower (~-25%), downhill faster (~+10%)", [] {
        SimulationEngine flat_eng;
        flat_eng.init_test_world(20, 12, 12345u, 600000u);
        const uint32_t flat_ticks = run_walk_race(flat_eng, TileCoord{3, 6}, TileCoord{11, 6});
        ASSERT_TRUE(flat_ticks > 10u && flat_ticks < 200u);

        SimulationEngine up_eng;
        up_eng.init_test_world(20, 12, 12345u, 600000u);
        for (int32_t x = 3; x <= 12; ++x) {
            for (int32_t y = 4; y <= 8; ++y) {
                up_eng.set_tile_elevation(x, y, static_cast<int16_t>((x - 3) * 100));
            }
        }
        const uint32_t up_ticks = run_walk_race(up_eng, TileCoord{3, 6}, TileCoord{11, 6});
        ASSERT_TRUE(up_ticks > flat_ticks);
        // Expected ratio ~ 1.333 (1 / 0.75), allow quantization headroom [1.18, 1.50]
        ASSERT_TRUE(up_ticks * 100u >= flat_ticks * 118u);
        ASSERT_TRUE(up_ticks * 100u <= flat_ticks * 150u);

        SimulationEngine down_eng;
        down_eng.init_test_world(20, 12, 12345u, 600000u);
        for (int32_t x = 3; x <= 12; ++x) {
            for (int32_t y = 4; y <= 8; ++y) {
                down_eng.set_tile_elevation(x, y, static_cast<int16_t>((12 - x) * 100));
            }
        }
        const uint32_t down_ticks = run_walk_race(down_eng, TileCoord{3, 6}, TileCoord{11, 6});
        ASSERT_TRUE(down_ticks < flat_ticks);
        ASSERT_TRUE(down_ticks * 100u <= flat_ticks * 96u);
    });

    run_test_case("SS3. A* pathfinding routes around steep hill ridge when a level flank exists", [] {
        // Build a 1-tile-tall steep ridge along row y=6 from x=6..9 that is cheaper to step around (y=5 or y=7)
        // when uphill climbs carry +33% cost, while a flat map cuts straight across y=6.
        auto walk_visits_ridge = [](bool with_hill) {
            SimulationEngine eng;
            eng.init_test_world(18, 14, 777u, 600000u);
            if (with_hill) {
                // Multi-step ascending terrace on row 6 (x=5..10): climbing 100 millitiles every single step!
                for (int32_t x = 5; x <= 10; ++x) {
                    eng.set_tile_elevation(x, 6, static_cast<int16_t>((x - 4) * 100));
                }
            }
            const uint32_t aid = eng.spawn_unit(0, AntType::Worker, TileCoord{3, 6});
            eng.issue_move_order(aid, TileCoord{12, 6});
            bool touched_ridge = false;
            for (uint32_t t = 0u; t < 240u; ++t) {
                eng.tick();
                const auto st = eng.get_world_state();
                for (const auto& ant : st.ants) {
                    if (ant.id == aid) {
                        if (ant.tile_y == 6 && ant.tile_x >= 6 && ant.tile_x <= 10) {
                            touched_ridge = true;
                        }
                        if (ant.tile_x == 12 && ant.tile_y == 6 && ant.state != UnitState::Walking) {
                            return touched_ridge;
                        }
                    }
                }
            }
            return touched_ridge;
        };

        ASSERT_TRUE(walk_visits_ridge(false));  // flat map walks straight down row 6
        ASSERT_FALSE(walk_visits_ridge(true));  // uphill penalty makes A* flank along level ground
    });

    run_test_case("SS4. Procedural elevation determinism, copy fidelity, and flat hash parity", [] {
        SimulationEngine eng1;
        eng1.init_test_world(24, 24, 99u, 600000u);
        const auto flat_hash = eng1.state_hash();
        ASSERT_FALSE(eng1.has_elevation());

        // Setting then clearing elevation must restore exact bit-identical flat grid hash
        eng1.set_tile_elevation(6, 6, 120);
        ASSERT_TRUE(eng1.has_elevation());
        ASSERT_EQ(eng1.tile_elevation(TileCoord{6, 6}), 120);
        ASSERT_NE(eng1.state_hash().grid, flat_hash.grid);

        eng1.clear_elevation();
        ASSERT_FALSE(eng1.has_elevation());
        ASSERT_EQ(eng1.state_hash().grid, flat_hash.grid);

        // Procedural generation is 100% deterministic across independent engines and copy construction
        eng1.set_terrain(10, 10, TERRAIN_WATER);
        eng1.generate_procedural_elevation();
        ASSERT_TRUE(eng1.has_elevation());
        ASSERT_TRUE(eng1.tile_elevation(TileCoord{10, 10}) < 0); // water basin depressed

        SimulationEngine eng2;
        eng2.init_test_world(24, 24, 99u, 600000u);
        eng2.set_terrain(10, 10, TERRAIN_WATER);
        eng2.generate_procedural_elevation();
        ASSERT_EQ(eng1.state_hash().grid, eng2.state_hash().grid);

        SimulationEngine copy_eng(eng1);
        ASSERT_TRUE(copy_eng.has_elevation());
        ASSERT_EQ(copy_eng.state_hash().grid, eng1.state_hash().grid);
    });

    std::cout << "\nSummary: " << g_test_count << " cases, " << g_assert_count << " assertions, "
              << g_test_failures << " failures.\n";
    return g_test_failures == 0 ? 0 : 1;
}
