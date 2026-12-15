#include "ants_assets/lvl_parser.hpp"
#include "ants_replay/player.hpp"
#include "ants_replay/replay.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"

#include <cstdint>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_assert_count = 0;
int g_test_failures = 0;
int g_tests_run = 0;

void run_test_case(const char* name, const std::function<void()>& fn) {
    ++g_tests_run;
    const int before = g_test_failures;
    std::cout << "[RUN ] " << name << " ... ";
    fn();
    if (g_test_failures == before) {
        std::cout << "PASS\n";
    }
}

} // namespace

#include "test_assert.hpp"

namespace {

using namespace ants::sim;

void test_three_state_lifecycle() {
    SimulationEngine sim;
    sim.init_test_world(60, 60, 1);
    sim.set_fog_of_war_enabled(true);
    ASSERT_TRUE(sim.is_tactical_fog());
    sim.set_viewing_player_id(0);

    const uint32_t ant_id = sim.spawn_unit(0, AntType::Worker, TileCoord{15, 15});
    ASSERT_GT(ant_id, 0u);
    sim.tick();

    {
        const WorldState& w = sim.get_world_state();
        ASSERT_TRUE(w.fog_of_war_enabled);
        ASSERT_TRUE(w.fog_tactical);
        ASSERT_EQ(w.tile_visibility(15, 15), static_cast<uint8_t>(TileVisibility::Visible));
        ASSERT_EQ(w.tile_visibility(15 + SimulationEngine::kBaseAntSightRadius, 15), static_cast<uint8_t>(TileVisibility::Visible));
        ASSERT_EQ(w.tile_visibility(15 + SimulationEngine::kBaseAntSightRadius + 1, 15), static_cast<uint8_t>(TileVisibility::Unexplored));
        ASSERT_EQ(w.tile_visibility(50, 50), static_cast<uint8_t>(TileVisibility::Unexplored));
        ASSERT_TRUE(w.is_tile_revealed(15, 15));
        ASSERT_TRUE(w.is_tile_visible(15, 15));
        ASSERT_FALSE(w.is_tile_revealed(50, 50));
        ASSERT_FALSE(w.is_tile_visible(50, 50));
    }

    // Move ant far away to (35, 15): origin (15, 15) must decay 2 -> 1 (Explored Shroud), destination -> 2 (Active Vision)
    sim.issue_move_order(ant_id, TileCoord{35, 15});
    for (int i = 0; i < 240; ++i) sim.tick();

    {
        const WorldState& w = sim.get_world_state();
        ASSERT_EQ(sim.get_unit(ant_id).pos.x, 35);
        ASSERT_EQ(sim.get_unit(ant_id).pos.y, 15);
        ASSERT_EQ(w.tile_visibility(15, 15), static_cast<uint8_t>(TileVisibility::Shroud));
        ASSERT_TRUE(w.is_tile_revealed(15, 15));
        ASSERT_FALSE(w.is_tile_visible(15, 15));
        ASSERT_EQ(w.tile_visibility(35, 15), static_cast<uint8_t>(TileVisibility::Visible));
        ASSERT_TRUE(w.is_tile_visible(35, 15));
        ASSERT_EQ(w.tile_visibility(55, 55), static_cast<uint8_t>(TileVisibility::Unexplored));
    }

    // Walk back to (15, 15): (15, 15) transitions 1 -> 2 (Visible) again, while (35, 15) decays 2 -> 1 (Shroud)
    sim.issue_move_order(ant_id, TileCoord{15, 15});
    for (int i = 0; i < 240; ++i) sim.tick();

    {
        const WorldState& w = sim.get_world_state();
        ASSERT_EQ(sim.get_unit(ant_id).pos.x, 15);
        ASSERT_EQ(w.tile_visibility(15, 15), static_cast<uint8_t>(TileVisibility::Visible));
        ASSERT_EQ(w.tile_visibility(35, 15), static_cast<uint8_t>(TileVisibility::Shroud));
    }
}

void test_per_team_visibility_and_ally_sharing() {
    SimulationEngine sim;
    sim.init_test_world(60, 60, 7);
    sim.grid_mut().set_anthill(0, TileCoord{8, 8});
    sim.grid_mut().set_anthill(1, TileCoord{46, 8});
    sim.grid_mut().set_anthill(2, TileCoord{8, 46});
    sim.set_fog_of_war_enabled(true);
    sim.set_viewing_player_id(0);

    const uint32_t a0 = sim.spawn_unit(0, AntType::Worker, TileCoord{22, 12});
    const uint32_t a1 = sim.spawn_unit(1, AntType::Worker, TileCoord{48, 48});
    const uint32_t a2 = sim.spawn_unit(2, AntType::Worker, TileCoord{24, 48});
    ASSERT_GT(a0, 0u);
    ASSERT_GT(a1, 0u);
    ASSERT_GT(a2, 0u);
    sim.tick();

    // Independent deterministic per-team visibility (home hill + ants) regardless of viewing_player_id
    ASSERT_EQ(sim.tile_visibility(0, 9, 9), static_cast<uint8_t>(TileVisibility::Visible));   // Team 0 own hill
    ASSERT_EQ(sim.tile_visibility(0, 22, 12), static_cast<uint8_t>(TileVisibility::Visible)); // Team 0 own ant
    ASSERT_EQ(sim.tile_visibility(0, 24, 48), static_cast<uint8_t>(TileVisibility::Unexplored));
    ASSERT_EQ(sim.tile_visibility(0, 48, 48), static_cast<uint8_t>(TileVisibility::Unexplored));

    ASSERT_EQ(sim.tile_visibility(1, 47, 9), static_cast<uint8_t>(TileVisibility::Visible));  // Team 1 own hill
    ASSERT_EQ(sim.tile_visibility(1, 48, 48), static_cast<uint8_t>(TileVisibility::Visible)); // Team 1 own ant
    ASSERT_EQ(sim.tile_visibility(1, 22, 12), static_cast<uint8_t>(TileVisibility::Unexplored));

    ASSERT_EQ(sim.tile_visibility(2, 9, 47), static_cast<uint8_t>(TileVisibility::Visible));  // Team 2 own hill
    ASSERT_EQ(sim.tile_visibility(2, 24, 48), static_cast<uint8_t>(TileVisibility::Visible)); // Team 2 own ant
    ASSERT_EQ(sim.tile_visibility(2, 22, 12), static_cast<uint8_t>(TileVisibility::Unexplored));

    // Form alliance 0 <-> 2: vision is immediately shared both ways; Team 1 remains blind to both
    sim.form_alliance(0, 2);
    ASSERT_EQ(sim.tile_visibility(0, 24, 48), static_cast<uint8_t>(TileVisibility::Visible));
    ASSERT_EQ(sim.tile_visibility(0, 9, 47), static_cast<uint8_t>(TileVisibility::Visible));
    ASSERT_EQ(sim.tile_visibility(2, 22, 12), static_cast<uint8_t>(TileVisibility::Visible));
    ASSERT_EQ(sim.tile_visibility(2, 9, 9), static_cast<uint8_t>(TileVisibility::Visible));
    ASSERT_EQ(sim.tile_visibility(1, 22, 12), static_cast<uint8_t>(TileVisibility::Unexplored));
    ASSERT_EQ(sim.tile_visibility(1, 24, 48), static_cast<uint8_t>(TileVisibility::Unexplored));

    // Switching viewer to seat 2 reflects Team 2's exact grid without erasing Team 0's history
    sim.set_viewing_player_id(2);
    ASSERT_EQ(sim.get_world_state().tile_visibility(24, 48), static_cast<uint8_t>(TileVisibility::Visible));
    ASSERT_EQ(sim.get_world_state().tile_visibility(48, 48), static_cast<uint8_t>(TileVisibility::Unexplored));

    // Break alliance 0 <-> 2: previously shared tiles decay to Shroud (1), not erased to Unexplored (0)
    sim.break_alliance(0, 2);
    ASSERT_EQ(sim.tile_visibility(0, 24, 48), static_cast<uint8_t>(TileVisibility::Shroud));
    ASSERT_EQ(sim.tile_visibility(2, 22, 12), static_cast<uint8_t>(TileVisibility::Shroud));
    ASSERT_EQ(sim.tile_visibility(0, 22, 12), static_cast<uint8_t>(TileVisibility::Visible));

    // Out-of-bounds and invalid team queries return Unexplored (0)
    ASSERT_EQ(sim.tile_visibility(0, -1, 0), static_cast<uint8_t>(TileVisibility::Unexplored));
    ASSERT_EQ(sim.tile_visibility(0, 60, 0), static_cast<uint8_t>(TileVisibility::Unexplored));
    ASSERT_EQ(sim.tile_visibility(9, 10, 10), static_cast<uint8_t>(TileVisibility::Unexplored));
}

void test_swimmer_water_sight_bonus() {
    SimulationEngine sim;
    sim.init_test_world(60, 60, 11);
    sim.set_fog_of_war_enabled(true);
    sim.set_viewing_player_id(0);

    // Dry land Swimmer at (15, 15): normal base radius 6
    const uint32_t land_swimmer = sim.spawn_unit(0, AntType::Swimmer, TileCoord{15, 15});
    ASSERT_GT(land_swimmer, 0u);

    // Water Swimmer at (40, 40): enhanced water sight radius 6 + 1 = 7
    for (int32_t y = 38; y <= 42; ++y) {
        for (int32_t x = 38; x <= 42; ++x) {
            sim.set_terrain(x, y, TERRAIN_WATER);
        }
    }
    const uint32_t water_swimmer = sim.spawn_unit(0, AntType::Swimmer, TileCoord{40, 40});
    ASSERT_GT(water_swimmer, 0u);

    // Bridged water Swimmer at (40, 15): standing on a bridge uses normal land radius 6
    sim.set_terrain(40, 15, TERRAIN_WATER);
    sim.set_bridge_at(TileCoord{40, 15}, 4, 0);
    const uint32_t bridge_swimmer = sim.spawn_unit(0, AntType::Swimmer, TileCoord{40, 15});
    ASSERT_GT(bridge_swimmer, 0u);

    sim.tick();

    const int32_t base_r = SimulationEngine::kBaseAntSightRadius;
    const int32_t water_r = base_r + SimulationEngine::kSwimWaterSightBonus;

    ASSERT_EQ(sim.tile_visibility(0, 15 + base_r, 15), static_cast<uint8_t>(TileVisibility::Visible));
    ASSERT_EQ(sim.tile_visibility(0, 15 + base_r + 1, 15), static_cast<uint8_t>(TileVisibility::Unexplored));

    ASSERT_EQ(sim.tile_visibility(0, 40 + water_r, 40), static_cast<uint8_t>(TileVisibility::Visible));
    ASSERT_EQ(sim.tile_visibility(0, 40 + water_r + 1, 40), static_cast<uint8_t>(TileVisibility::Unexplored));

    ASSERT_EQ(sim.tile_visibility(0, 40 + base_r, 15), static_cast<uint8_t>(TileVisibility::Visible));
    ASSERT_EQ(sim.tile_visibility(0, 40 + base_r + 1, 15), static_cast<uint8_t>(TileVisibility::Unexplored));
}

void test_stolen_food_narrowed_vision() {
    SimulationEngine sim;
    sim.init_test_world(60, 60, 19);
    sim.set_fog_of_war_enabled(true);
    sim.set_viewing_player_id(0);

    // Thief carrying stolen enemy food at (30, 30)
    const uint32_t thief_id = sim.spawn_unit(0, AntType::Thief, TileCoord{30, 30});
    ASSERT_GT(thief_id, 0u);
    sim.tick();

    const int32_t base_r = SimulationEngine::kBaseAntSightRadius;
    const int32_t stolen_r = base_r - SimulationEngine::kStolenFoodSightPenalty;

    // Before stealing: full radius 6
    ASSERT_EQ(sim.tile_visibility(0, 30 + base_r, 30), static_cast<uint8_t>(TileVisibility::Visible));

    // Thief now carries stolen enemy food (is_holding && is_thief_steal)
    AntUnit& thief = sim.get_unit(thief_id);
    thief.steal_points(50);
    thief.is_thief_steal = true;
    sim.tick();

    // Inner narrowed radius stays Visible (2); outer ring (30 + stolen_r + 1 .. 30 + base_r) decays to Shroud (1)!
    ASSERT_EQ(sim.tile_visibility(0, 30 + stolen_r, 30), static_cast<uint8_t>(TileVisibility::Visible));
    ASSERT_EQ(sim.tile_visibility(0, 30 + stolen_r + 1, 30), static_cast<uint8_t>(TileVisibility::Shroud));
    ASSERT_EQ(sim.tile_visibility(0, 30 + base_r, 30), static_cast<uint8_t>(TileVisibility::Shroud));

    // Regular harvested food (is_thief_steal == false) keeps full sight radius 6
    const uint32_t worker_id = sim.spawn_unit(1, AntType::Worker, TileCoord{15, 45});
    AntUnit& worker = sim.get_unit(worker_id);
    worker.pick_up_food(1, 25);
    worker.is_thief_steal = false;
    sim.tick();

    ASSERT_EQ(sim.tile_visibility(1, 15 + base_r, 45), static_cast<uint8_t>(TileVisibility::Visible));
    ASSERT_EQ(sim.tile_visibility(1, 15 + base_r + 1, 45), static_cast<uint8_t>(TileVisibility::Unexplored));
}

void test_death_decays_active_vision_to_shroud() {
    SimulationEngine sim;
    sim.init_test_world(60, 60, 23);
    sim.set_fog_of_war_enabled(true);
    sim.set_viewing_player_id(0);

    const uint32_t scout = sim.spawn_unit(0, AntType::Worker, TileCoord{30, 30});
    sim.tick();
    ASSERT_EQ(sim.tile_visibility(0, 30, 30), static_cast<uint8_t>(TileVisibility::Visible));

    sim.kill_unit(scout);
    sim.tick();
    ASSERT_EQ(sim.tile_visibility(0, 30, 30), static_cast<uint8_t>(TileVisibility::Shroud));
    ASSERT_TRUE(sim.get_world_state().is_tile_revealed(30, 30));
    ASSERT_FALSE(sim.get_world_state().is_tile_visible(30, 30));
}

void test_replay_determinism_and_legacy_fog_mode() {
    const std::string map_path = std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL";
    ants::assets::LevelData level;
    ASSERT_TRUE(level.load_from_file(map_path));

    auto run_match = [&](bool fog_on, FogMode mode) -> std::vector<uint64_t> {
        SimulationEngine sim;
        sim.set_fog_mode(mode);
        sim.set_fog_of_war_enabled(fog_on);
        sim.set_viewing_player_id(0);
        sim.init(level, 4242u, 0x0Fu);
        std::vector<uint64_t> hashes;
        hashes.reserve(101);
        hashes.push_back(sim.state_hash().total);
        const auto& ants = sim.get_ant_snapshots();
        if (!ants.empty()) {
            sim.issue_move_order(ants[0].id, TileCoord{ants[0].tile_x + 4, ants[0].tile_y});
        }
        for (int t = 0; t < 100; ++t) {
            sim.tick();
            hashes.push_back(sim.state_hash().total);
        }
        return hashes;
    };

    const auto h_off = run_match(false, FogMode::Classic2State);
    const auto h_classic = run_match(true, FogMode::Classic2State);
    const auto h_tactical = run_match(true, FogMode::Tactical3State);

    ASSERT_EQ(h_off.size(), h_classic.size());
    ASSERT_EQ(h_off.size(), h_tactical.size());
    for (size_t i = 0; i < h_off.size(); ++i) {
        ASSERT_EQ(h_off[i], h_classic[i]);
        ASSERT_EQ(h_off[i], h_tactical[i]);
    }

    // Verify replay header field 22 round-trip and legacy default (fog_mode == 0 -> Classic2State)
    ants::replay::Replay rep{};
    rep.head.map_name = "TREASURE.LVL";
    rep.head.map_hash = 0x123456789ABCDEF0ull;
    rep.head.seed = 4242u;
    rep.head.roster = 0x0Fu;
    rep.head.fog = true;
    rep.head.fog_mode = static_cast<uint8_t>(FogMode::Tactical3State);
    rep.complete = true;
    rep.total_turns = 0;
    rep.final_hash = h_tactical.front();

    std::string err;
    const auto bytes_tactical = ants::replay::encode(rep, err);
    ASSERT_TRUE(err.empty());
    ASSERT_FALSE(bytes_tactical.empty());

    ants::replay::Replay decoded{};
    ASSERT_TRUE(ants::replay::decode(bytes_tactical.data(), bytes_tactical.size(), decoded, err));
    ASSERT_TRUE(decoded.head.fog);
    ASSERT_EQ(decoded.head.fog_mode, static_cast<uint8_t>(FogMode::Tactical3State));

    SimulationEngine restored_tactical;
    ants::replay::begin_match(restored_tactical, decoded, level, decoded.head.fog);
    ASSERT_TRUE(restored_tactical.is_fog_of_war_enabled());
    ASSERT_TRUE(restored_tactical.is_tactical_fog());

    // Legacy replay without fog_mode field (fog_mode == 0) restores Classic2State
    rep.head.fog_mode = 0;
    const auto bytes_legacy = ants::replay::encode(rep, err);
    ASSERT_TRUE(err.empty());
    ants::replay::Replay decoded_legacy{};
    ASSERT_TRUE(ants::replay::decode(bytes_legacy.data(), bytes_legacy.size(), decoded_legacy, err));
    ASSERT_EQ(decoded_legacy.head.fog_mode, uint8_t{0});

    SimulationEngine restored_legacy;
    ants::replay::begin_match(restored_legacy, decoded_legacy, level, decoded_legacy.head.fog);
    ASSERT_TRUE(restored_legacy.is_fog_of_war_enabled());
    ASSERT_EQ(restored_legacy.fog_mode(), FogMode::Classic2State);
}

void test_copy_and_adopt_explored_ground() {
    SimulationEngine confirmed;
    confirmed.init_test_world(40, 40, 5);
    confirmed.set_fog_of_war_enabled(true);
    confirmed.set_viewing_player_id(0);
    const uint32_t aid = confirmed.spawn_unit(0, AntType::Worker, TileCoord{10, 10});
    confirmed.tick();

    SimulationEngine predicted(confirmed);
    ASSERT_TRUE(predicted.is_tactical_fog());
    ASSERT_EQ(predicted.tile_visibility(0, 10, 10), static_cast<uint8_t>(TileVisibility::Visible));

    // Move predicted ant far away so predicted explores (25, 10) while confirmed hasn't
    predicted.issue_move_order(aid, TileCoord{25, 10});
    for (int i = 0; i < 200; ++i) predicted.tick();
    ASSERT_EQ(predicted.tile_visibility(0, 25, 10), static_cast<uint8_t>(TileVisibility::Visible));
    ASSERT_EQ(confirmed.tile_visibility(0, 25, 10), static_cast<uint8_t>(TileVisibility::Unexplored));

    // Adopting confirmed's fog resets predicted's visibility grid back to confirmed's truth
    predicted.adopt_explored_ground_of(confirmed);
    ASSERT_EQ(predicted.tile_visibility(0, 25, 10), static_cast<uint8_t>(TileVisibility::Unexplored));
    ASSERT_EQ(predicted.tile_visibility(0, 10, 10), static_cast<uint8_t>(TileVisibility::Visible));
}

} // namespace

int main() {
    run_test_case("TF1.1 3-State Lifecycle (0 -> 2 -> 1 -> 2)", test_three_state_lifecycle);
    run_test_case("TF1.2 Per-Team Deterministic Visibility Grid & Ally Vision Sharing", test_per_team_visibility_and_ally_sharing);
    run_test_case("TF1.3 SwimAnt Water Sight Bonus (+1 Tile On Water, Not Land/Bridge)", test_swimmer_water_sight_bonus);
    run_test_case("TF1.4 Carried Stolen Enemy Food Narrowed Vision (Regular Harvest Unchanged)", test_stolen_food_narrowed_vision);
    run_test_case("TF1.5 Ant Death Decays Active Vision To Explored Shroud", test_death_decays_active_vision_to_shroud);
    run_test_case("TF1.6 Replay State Hash Bit-Identity & Legacy Fog Mode Preservation", test_replay_determinism_and_legacy_fog_mode);
    run_test_case("TF1.7 Deep Copy & adopt_explored_ground_of Preserve 3-State Grids", test_copy_and_adopt_explored_ground);

    std::cout << "\nTactical Fog tests: " << g_tests_run << " run, " << g_assert_count << " assertions, "
              << g_test_failures << " failures.\n";
    return g_test_failures == 0 ? 0 : 1;
}
