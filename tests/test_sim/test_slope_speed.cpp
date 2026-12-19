// Unit and integration tests for Issue #305 (slope speed) and Issue #361 (sheer cliffs, knock-off falls, RAMPDEMO).
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/movement_tables.hpp"
#include "ants_sim/sim_engine.hpp"
#include "../common/test_assert.hpp"

#include <cstdint>
#include <filesystem>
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

    run_test_case("SS5. Sheer cliff blocking (|delta| >= 220) forces A* down ramp instead of cliff wall", [] {
        // Pure cost table contract: sheer cliff steps blocked both up and down; ramp steps passable.
        ASSERT_EQ(movement::slope_step_cost(20u, 220, false), 8000u);
        ASSERT_EQ(movement::slope_step_cost(20u, -220, false), 8000u);
        ASSERT_EQ(movement::slope_step_cost(20u, 815, false), 8000u);
        ASSERT_EQ(movement::slope_step_cost(20u, -815, false), 8000u);
        ASSERT_TRUE(movement::slope_step_cost(20u, 165, false) < 8000u);
        ASSERT_EQ(movement::slope_step_cost(20u, -165, false), 20u);

        // Build a sheer plateau x=4..9, y=2..5 (elev 720) with an east ramp x=10..14, y=3..4 down to -95.
        SimulationEngine eng;
        eng.init_test_world(20, 14, 361u, 600000u);
        for (int32_t y = 0; y < 14; ++y) {
            for (int32_t x = 0; x < 20; ++x) {
                eng.set_tile_elevation(x, y, -95);
            }
        }
        for (int32_t y = 2; y <= 5; ++y) {
            for (int32_t x = 4; x <= 9; ++x) {
                eng.set_tile_elevation(x, y, 720);
            }
        }
        for (int32_t y = 3; y <= 4; ++y) {
            for (int32_t x = 10; x <= 14; ++x) {
                const int32_t step = 720 - ((x - 9) * (720 + 95)) / 5;
                eng.set_tile_elevation(x, y, static_cast<int16_t>(step));
            }
        }

        const uint32_t aid = eng.spawn_unit(0, AntType::Worker, TileCoord{6, 5});
        eng.issue_move_order(aid, TileCoord{6, 7});
        bool crossed_sheer_wall = false;
        bool reached_valley = false;
        int32_t prev_x = 6, prev_y = 5;
        for (uint32_t t = 0u; t < 450u; ++t) {
            eng.tick();
            for (const auto& ant : eng.get_ant_snapshots()) {
                if (ant.id != aid) continue;
                if (ant.tile_x != prev_x || ant.tile_y != prev_y) {
                    const int32_t de = std::abs(static_cast<int32_t>(eng.tile_elevation(TileCoord{ant.tile_x, ant.tile_y})) -
                                                static_cast<int32_t>(eng.tile_elevation(TileCoord{prev_x, prev_y})));
                    if (de >= movement::kCliffStepBlockDeltaMillitiles) {
                        crossed_sheer_wall = true;
                    }
                    prev_x = ant.tile_x;
                    prev_y = ant.tile_y;
                }
                if (ant.tile_x == 6 && ant.tile_y == 7 && ant.state != UnitState::Walking) {
                    reached_valley = true;
                }
            }
            if (reached_valley) break;
        }
        ASSERT_FALSE(crossed_sheer_wall);
        ASSERT_TRUE(reached_valley);
    });

    run_test_case("SS6. Knockback over sheer cliff stretches flight, deals fall damage, blocks uphill knock", [] {
        auto run_knock_case = [](int16_t top_elev, int16_t low_elev, AntType attacker_type, int32_t victim_hp,
                                 uint32_t& air_ticks_out, int16_t& max_drop_out, int32_t& end_y_out,
                                 int32_t& end_hp_out, bool& victim_died_out) {
            SimulationEngine eng;
            eng.init_test_world(20, 16, 42u, 600000u);
            if (top_elev != low_elev) {
                for (int32_t y = 0; y < 16; ++y) {
                    for (int32_t x = 0; x < 20; ++x) {
                        eng.set_tile_elevation(x, y, (y <= 5) ? top_elev : low_elev);
                    }
                }
            }
            const uint32_t atk = eng.spawn_unit(0, attacker_type, TileCoord{8, 4});
            const uint32_t vic = eng.spawn_unit(1, AntType::Combat, TileCoord{8, 5});
            eng.set_unit_hp_for_scenario(vic, victim_hp);
            eng.execute_melee_attack(atk, vic);

            air_ticks_out = 0u;
            max_drop_out = 0;
            end_y_out = 5;
            end_hp_out = victim_hp;
            victim_died_out = false;
            for (uint32_t t = 0u; t < 160u; ++t) {
                eng.tick();
                bool found = false;
                for (const auto& a : eng.get_ant_snapshots()) {
                    if (a.id != vic) continue;
                    found = true;
                    if (a.flight_drop_elev > max_drop_out) max_drop_out = a.flight_drop_elev;
                    if (a.state == UnitState::Knockback || a.state == UnitState::Flinch) {
                        ++air_ticks_out;
                    }
                    end_y_out = a.tile_y;
                    end_hp_out = static_cast<int32_t>(a.hp);
                    if (a.state == UnitState::Dead) victim_died_out = true;
                }
                if (!found) {
                    victim_died_out = true;
                    end_hp_out = 0;
                    break;
                }
            }
        };

        // 1. Flat knockback baseline vs massive 4-tile cliff knock-off (delta = 815 >= 450 -> +2 extra fall HP dmg)
        uint32_t flat_air = 0u, cliff_air = 0u, mid_air = 0u;
        int16_t flat_drop = 0, cliff_drop = 0, mid_drop = 0;
        int32_t flat_y = 0, cliff_y = 0, mid_y = 0;
        int32_t flat_hp = 0, cliff_hp = 0, mid_hp = 0;
        bool flat_dead = false, cliff_dead = false, mid_dead = false;

        run_knock_case(0, 0, AntType::Worker, 6, flat_air, flat_drop, flat_y, flat_hp, flat_dead);
        run_knock_case(720, -95, AntType::Worker, 6, cliff_air, cliff_drop, cliff_y, cliff_hp, cliff_dead);
        run_knock_case(300, 0, AntType::Worker, 6, mid_air, mid_drop, mid_y, mid_hp, mid_dead);

        ASSERT_EQ(flat_drop, 0);
        ASSERT_EQ(flat_hp, 5);            // 1 melee dmg, 0 fall dmg
        ASSERT_GE(cliff_drop, 450);       // recorded sheer drop elevation
        ASSERT_GT(cliff_air, flat_air);   // stretched midair cliff plummet
        ASSERT_GE(cliff_y, 7);            // nudged cleanly past cliff toe onto open valley floor
        ASSERT_EQ(cliff_hp, 3);           // 1 melee dmg + 2 massive cliff fall dmg = 3 HP lost!
        ASSERT_GE(mid_drop, 200);
        ASSERT_EQ(mid_hp, 4);             // 1 melee dmg + 1 medium cliff fall dmg = 2 HP lost!

        // 2. Lethal cliff fall: 3-HP victim punched by Worker (1 melee + 2 fall = 3) dies on impact!
        uint32_t lethal_air = 0u;
        int16_t lethal_drop = 0;
        int32_t lethal_y = 0, lethal_hp = 0;
        bool lethal_dead = false;
        run_knock_case(720, -95, AntType::Worker, 3, lethal_air, lethal_drop, lethal_y, lethal_hp, lethal_dead);
        ASSERT_TRUE(lethal_dead);

        // 3. Uphill sheer-cliff knockback is blocked (cannot punch a victim UP a sheer cliff wall)
        SimulationEngine up_eng;
        up_eng.init_test_world(20, 16, 42u, 600000u);
        for (int32_t y = 0; y < 16; ++y) {
            for (int32_t x = 0; x < 20; ++x) {
                up_eng.set_tile_elevation(x, y, static_cast<int16_t>((y <= 5) ? 720 : -95));
            }
        }
        const uint32_t up_atk = up_eng.spawn_unit(0, AntType::Combat, TileCoord{8, 7});
        const uint32_t up_vic = up_eng.spawn_unit(1, AntType::Combat, TileCoord{8, 6});
        up_eng.execute_melee_attack(up_atk, up_vic);
        for (uint32_t t = 0u; t < 60u; ++t) up_eng.tick();
        for (const auto& a : up_eng.get_ant_snapshots()) {
            if (a.id == up_vic) {
                ASSERT_GE(a.tile_y, 6);  // NEVER launched up onto sheer cliff y <= 5!
            }
        }
    });

    run_test_case("SS7. RAMPDEMO.LVL sheer cliff summit, walkable E/W ramps, 8 edible foods & Combat power-up", [] {
        std::string map_path;
        for (const char* cand : {
                 "assets/maps/RAMPDEMO.LVL",
                 "../assets/maps/RAMPDEMO.LVL",
                 "../../assets/maps/RAMPDEMO.LVL",
                 "../../../assets/maps/RAMPDEMO.LVL"}) {
            if (std::filesystem::exists(cand)) {
                map_path = cand;
                break;
            }
        }
        ASSERT_FALSE(map_path.empty());

        ants::assets::LevelData lvl;
        ASSERT_TRUE(lvl.load_from_file(map_path));
        ASSERT_EQ(lvl.food_schedules().size(), 8u);

        SimulationEngine eng;
        eng.init(lvl, 361u);
        eng.generate_ramp_demo_elevation();
        ASSERT_TRUE(eng.has_elevation());

        // Big sheer cliff summit at x=12..21, y=2..6 (720) dropping to valley floor (-95) at y=7..9
        ASSERT_EQ(eng.tile_elevation(TileCoord{15, 5}), 720);
        ASSERT_EQ(eng.tile_elevation(TileCoord{19, 5}), 720);
        ASSERT_EQ(eng.tile_elevation(TileCoord{15, 6}), 720);
        ASSERT_EQ(eng.tile_elevation(TileCoord{15, 7}), -95);
        ASSERT_EQ(eng.tile_elevation(TileCoord{15, 8}), -95);
        ASSERT_GE(static_cast<int32_t>(eng.tile_elevation(TileCoord{15, 6})) -
                  static_cast<int32_t>(eng.tile_elevation(TileCoord{15, 7})),
                  movement::kCliffStepBlockDeltaMillitiles);

        // Both East (21..26) and West (7..12) summit ramps are smoothly walkable (every step |delta| < 220)
        for (int32_t x = 21; x < 26; ++x) {
            const int32_t d = std::abs(static_cast<int32_t>(eng.tile_elevation(TileCoord{x + 1, 4})) -
                                       static_cast<int32_t>(eng.tile_elevation(TileCoord{x, 4})));
            ASSERT_LT(d, movement::kCliffStepBlockDeltaMillitiles);
        }
        for (int32_t x = 7; x < 12; ++x) {
            const int32_t d = std::abs(static_cast<int32_t>(eng.tile_elevation(TileCoord{x + 1, 4})) -
                                       static_cast<int32_t>(eng.tile_elevation(TileCoord{x, 4})));
            ASSERT_LT(d, movement::kCliffStepBlockDeltaMillitiles);
        }

        // Verify all 8 edible foods exist in sim grid, including both cliff-edge pretzels at (15,5) and (19,5)
        const auto& foods = eng.grid().food_objects();
        ASSERT_EQ(foods.size(), 8u);
        bool has_west_pretzel = false;
        bool has_east_pretzel = false;
        for (const auto& f : foods) {
            if (f.col == 15u && f.row == 5u && f.remaining > 0u) has_west_pretzel = true;
            if (f.col == 19u && f.row == 5u && f.remaining > 0u) has_east_pretzel = true;
        }
        ASSERT_TRUE(has_west_pretzel);
        ASSERT_TRUE(has_east_pretzel);

        // Verify Combat Ant power-up placed near Green's East ramp exit at (27, 6)
        const auto& pu_cell = eng.grid().get_cell(27u, 6u);
        ASSERT_TRUE(pu_cell.has_powerup());
        ASSERT_EQ(pu_cell.powerup_type, static_cast<uint8_t>(AntType::Combat));
    });

    run_test_case("SS8. RAMPDEMO.LVL pond + creek with a 1-tile walkable muddy beach (Issue #370)", [] {
        std::string map_path;
        for (const char* cand : {
                 "assets/maps/RAMPDEMO.LVL",
                 "../assets/maps/RAMPDEMO.LVL",
                 "../../assets/maps/RAMPDEMO.LVL",
                 "../../../assets/maps/RAMPDEMO.LVL"}) {
            if (std::filesystem::exists(cand)) {
                map_path = cand;
                break;
            }
        }
        ASSERT_FALSE(map_path.empty());
        ants::assets::LevelData lvl;
        ASSERT_TRUE(lvl.load_from_file(map_path));

        SimulationEngine eng;
        eng.init(lvl, 370u);
        eng.generate_ramp_demo_elevation();
        const auto& grid = eng.grid();

        // Pond core + creek are lethal water; the shore ring is walkable mud.
        ASSERT_EQ(grid.get_cell(33u, 25u).terrain_type, ants::sim::TERRAIN_WATER);
        ASSERT_EQ(grid.get_cell(36u, 23u).terrain_type, ants::sim::TERRAIN_WATER);
        ASSERT_EQ(grid.get_cell(36u, 22u).terrain_type, ants::sim::TERRAIN_WATER);
        ASSERT_EQ(eng.tile_elevation(TileCoord{33, 25}), -120);
        ASSERT_EQ(grid.get_cell(28u, 25u).terrain_type, ants::sim::TERRAIN_WALKABLE);
        ASSERT_TRUE(grid.get_cell(28u, 25u).is_mud);
        ASSERT_TRUE(grid.get_cell(37u, 25u).is_mud);

        // Every water tile is ringed by water or walkable mud only (a clean 1-tile beach, never bare grass or a wall),
        // and the pond stays clear of the Big Cliff Overlook, the ramps and the four anthills.
        uint32_t water_tiles = 0u;
        for (int32_t y = 0; y < static_cast<int32_t>(grid.height()); ++y) {
            for (int32_t x = 0; x < static_cast<int32_t>(grid.width()); ++x) {
                const auto& c = grid.get_cell(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
                if (c.terrain_type != ants::sim::TERRAIN_WATER) continue;
                ++water_tiles;
                ASSERT_GE(x, 27);
                ASSERT_GE(y, 21);
                ASSERT_LE(y, 28);
                ASSERT_FALSE(c.static_solid);
                for (int32_t dy = -1; dy <= 1; ++dy) {
                    for (int32_t dx = -1; dx <= 1; ++dx) {
                        const auto& n = grid.get_cell(static_cast<uint32_t>(x + dx), static_cast<uint32_t>(y + dy));
                        ASSERT_TRUE(n.terrain_type == ants::sim::TERRAIN_WATER ||
                                    (n.terrain_type == ants::sim::TERRAIN_WALKABLE && n.is_mud));
                    }
                }
            }
        }
        ASSERT_GE(water_tiles, 40u);
        // The north cliff, ramps and food are untouched.
        ASSERT_EQ(eng.tile_elevation(TileCoord{15, 5}), 720);
        ASSERT_EQ(lvl.food_schedules().size(), 8u);
    });

    run_test_case("SS9. Classic maps (ISLANDS.LVL, SMALL.LVL) load 100% flat while RAMPDEMO.LVL & GRANDCANYON.LVL auto-scope elevation (#405)", [] {
        auto find_map = [](const char* rel) -> std::string {
            for (const char* prefix : {"", "../", "../../", "../../../"}) {
                std::string p = std::string(prefix) + rel;
                if (std::filesystem::exists(p)) return p;
            }
            return {};
        };

        const std::string islands_path = find_map("Original-Ants/Maps/ISLANDS.LVL");
        const std::string small_path = find_map("Original-Ants/Maps/SMALL.LVL");
        const std::string ramp_path = find_map("assets/maps/RAMPDEMO.LVL");
        const std::string canyon_path = find_map("assets/maps/GRANDCANYON.LVL");
        ASSERT_FALSE(islands_path.empty());
        ASSERT_FALSE(small_path.empty());
        ASSERT_FALSE(ramp_path.empty());
        ASSERT_FALSE(canyon_path.empty());

        ants::assets::LevelData islands_lvl, small_lvl, ramp_lvl, canyon_lvl;
        ASSERT_TRUE(islands_lvl.load_from_file(islands_path));
        ASSERT_TRUE(small_lvl.load_from_file(small_path));
        ASSERT_TRUE(ramp_lvl.load_from_file(ramp_path));
        ASSERT_TRUE(canyon_lvl.load_from_file(canyon_path));

        SimulationEngine eng;

        // 1. Fresh ISLANDS.LVL is 100% flat.
        eng.init(islands_lvl, 405u);
        ASSERT_FALSE(eng.has_elevation());
        ASSERT_FALSE(eng.grid().has_elevation());
        ASSERT_FALSE(eng.grid().canyon());

        // 2. Loading RAMPDEMO.LVL auto-activates its custom ramp/cliff elevation from level metadata alone.
        eng.init(ramp_lvl, 405u);
        ASSERT_TRUE(eng.has_elevation());
        ASSERT_TRUE(eng.grid().has_elevation());
        ASSERT_FALSE(eng.grid().canyon());
        ASSERT_EQ(eng.tile_elevation(TileCoord{15, 5}), 720);

        // 3. Returning from RAMPDEMO.LVL to ISLANDS.LVL resets 100% flat (zero leftover cliffs/elevation).
        eng.init(islands_lvl, 405u);
        ASSERT_FALSE(eng.has_elevation());
        ASSERT_FALSE(eng.grid().has_elevation());
        ASSERT_FALSE(eng.grid().canyon());
        for (uint32_t y = 0; y < eng.grid().height(); ++y) {
            for (uint32_t x = 0; x < eng.grid().width(); ++x) {
                ASSERT_EQ(eng.grid().get_cell(x, y).elevation, 0);
            }
        }

        // 4. Loading GRANDCANYON.LVL auto-activates its canyon cliffs + 3 moving platforms.
        eng.init(canyon_lvl, 405u);
        ASSERT_TRUE(eng.has_elevation());
        ASSERT_TRUE(eng.grid().canyon());
        ASSERT_GT(eng.grid().platforms()[0].row, 0);

        // 5. Returning from GRANDCANYON.LVL to SMALL.LVL / ISLANDS.LVL resets 100% flat and clears platforms.
        ants::assets::LevelData treasure;
        ASSERT_TRUE(treasure.load_from_file(find_map("Original-Ants/Maps/TREASURE.LVL")));
        eng.init(treasure, 405u);
        ASSERT_FALSE(eng.has_elevation());
        ASSERT_FALSE(eng.grid().has_elevation());
        ASSERT_FALSE(eng.grid().canyon());

        eng.init(small_lvl, 405u);
        ASSERT_FALSE(eng.has_elevation());
        ASSERT_FALSE(eng.grid().canyon());
        ASSERT_EQ(eng.grid().platforms()[0].row, 0);
    });

    std::cout << "\nSummary: " << g_test_count << " cases, " << g_assert_count << " assertions, "
              << g_test_failures << " failures.\n";
    return g_test_failures == 0 ? 0 : 1;
}
