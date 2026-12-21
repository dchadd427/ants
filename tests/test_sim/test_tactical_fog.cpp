#include "ants_assets/lvl_parser.hpp"
#include "ants_replay/player.hpp"
#include "ants_replay/replay.hpp"
#include "ants_sim/game_strings.hpp"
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

    SimulationEngine ordinary;
    ordinary.set_fog_of_war_enabled(true);
    ordinary.init(level, 4242u, 0x0Fu);
    ASSERT_TRUE(ordinary.initial_layout() == nullptr);
    SimulationEngine preview;
    preview.set_fog_of_war_enabled(true);
    preview.set_explored_start(true);
    preview.init(level, 4242u, 0x0Fu);
    for (uint8_t team = 0; team < MAX_PLAYERS; ++team) {
        const auto& blind = ordinary.team_visibility_grid(team);
        const auto& explored = preview.team_visibility_grid(team);
        ASSERT_FALSE(blind.empty());
        ASSERT_EQ(blind.size(), explored.size());
        for (size_t i = 0; i < blind.size(); ++i) {
            ASSERT_EQ(explored[i], blind[i] == 0 ? uint8_t{1} : blind[i]);
        }
    }

    auto run_match = [&](bool fog_on, FogMode mode, bool explored = false) -> std::vector<uint64_t> {
        SimulationEngine sim;
        sim.set_fog_mode(mode);
        sim.set_explored_start(explored);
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

    ASSERT_TRUE(h_tactical == run_match(true, FogMode::Tactical3State, true));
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
    rep.head.explored_start = true;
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
    ASSERT_TRUE(restored_tactical.initial_layout() != nullptr);

    // Legacy replay without fog_mode field (fog_mode == 0) restores Classic2State
    rep.head.explored_start = false;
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

void test_fow_thief_raid_unexplored_and_shroud_no_leak() {
    auto setup = [&](SimulationEngine& sim, bool shroud_first, bool place_fire, uint32_t& out_thief) {
        sim.init_test_world(60, 60, 77, 720000);
        sim.set_fog_mode(FogMode::Tactical3State);
        sim.set_fog_of_war_enabled(true);
        sim.set_viewing_player_id(0);
        sim.set_anthill(0, TileCoord{4, 20});
        sim.set_anthill(1, TileCoord{36, 20});
        sim.set_player_score(1, 200);
        out_thief = sim.spawn_unit(0, AntType::Thief, TileCoord{14, 22});
        sim.tick();

        if (shroud_first) {
            // Scout reveals Red's base and east approach, then teleports away so it decays to Shroud (1).
            const uint32_t scout = sim.spawn_unit(0, AntType::Worker, TileCoord{40, 22});
            sim.tick();
            ASSERT_EQ(sim.tile_visibility(0, 40, 22), static_cast<uint8_t>(TileVisibility::Visible));
            sim.kill_unit(scout);
            for (int t = 0; t < 40; ++t) sim.tick();
            ASSERT_EQ(sim.tile_visibility(0, 40, 22), static_cast<uint8_t>(TileVisibility::Shroud));
        } else {
            ASSERT_EQ(sim.tile_visibility(0, 40, 21), static_cast<uint8_t>(TileVisibility::Unexplored));
            ASSERT_EQ(sim.tile_visibility(0, 40, 22), static_cast<uint8_t>(TileVisibility::Unexplored));
            ASSERT_EQ(sim.tile_visibility(0, 40, 23), static_cast<uint8_t>(TileVisibility::Unexplored));
        }

        if (place_fire) {
            sim.grid_mut().place_firewall(40, 21, 1);
            sim.grid_mut().place_firewall(40, 22, 1);
            sim.grid_mut().place_firewall(40, 23, 1);
        }
        sim.clear_news_events();
    };

    for (const bool shroud_first : {false, true}) {
        SimulationEngine sim_fire;
        SimulationEngine sim_clear;
        uint32_t t_fire = 0;
        uint32_t t_clear = 0;
        setup(sim_fire, shroud_first, true, t_fire);
        setup(sim_clear, shroud_first, false, t_clear);
        ASSERT_NE(t_fire, 0u);
        ASSERT_NE(t_clear, 0u);

        Command cmd;
        cmd.type = shroud_first ? CommandType::GroupSpecial : CommandType::GroupMove;
        cmd.issuer = 0;
        cmd.tile_x = 37;
        cmd.tile_y = 21;
        cmd.ants = {t_fire};
        ASSERT_EQ(sim_fire.apply_command(cmd).ack_ant, t_fire);
        cmd.ants = {t_clear};
        ASSERT_EQ(sim_clear.apply_command(cmd).ack_ant, t_clear);

        // Zero-leak guarantee: before entering Active Vision of (40,21..23), Thief behavior is bit-identical!
        bool saw_fire_vision = false;
        int cant_go_tick = -1;
        for (int tick = 1; tick <= 260; ++tick) {
            sim_fire.tick();
            sim_clear.tick();
            const bool any_fire_visible =
                sim_fire.tile_visibility(0, 40, 21) == static_cast<uint8_t>(TileVisibility::Visible) ||
                sim_fire.tile_visibility(0, 40, 22) == static_cast<uint8_t>(TileVisibility::Visible) ||
                sim_fire.tile_visibility(0, 40, 23) == static_cast<uint8_t>(TileVisibility::Visible);
            if (!saw_fire_vision && !any_fire_visible) {
                ASSERT_FALSE(sim_fire.has_news_event(0, strings::kCantGoThere));
                ASSERT_EQ(sim_fire.get_unit(t_fire).pixel_x, sim_clear.get_unit(t_clear).pixel_x);
                ASSERT_EQ(sim_fire.get_unit(t_fire).pixel_y, sim_clear.get_unit(t_clear).pixel_y);
                ASSERT_EQ(sim_fire.get_unit(t_fire).loco_action, sim_clear.get_unit(t_clear).loco_action);
            } else {
                saw_fire_vision = true;
            }
            if (cant_go_tick < 0 && sim_fire.has_news_event(0, strings::kCantGoThere)) {
                cant_go_tick = tick;
                ASSERT_TRUE(saw_fire_vision);
            }
        }
        // Fire-walled world: Thief marched into vision, then stopped with "Can't go there." and zero fire damage.
        ASSERT_TRUE(saw_fire_vision);
        ASSERT_GT(cant_go_tick, 20);
        ASSERT_EQ(sim_fire.get_unit(t_fire).hp, AntUnit::MAX_HP);
        ASSERT_FALSE(sim_fire.get_unit(t_fire).is_holding());

        // Clear world: Thief steals cleanly under Shroud / Unexplored without obstruction.
        bool stole = sim_clear.has_news_event(0, strings::kFoodStolen) || sim_clear.get_unit(t_clear).is_holding();
        for (int tick = 0; tick < 160 && !stole; ++tick) {
            sim_clear.tick();
            stole = sim_clear.has_news_event(0, strings::kFoodStolen) || sim_clear.get_unit(t_clear).is_holding();
        }
        ASSERT_TRUE(stole);
    }
}

void test_fow_thief_raid_partial_visible_and_friendly_fire() {
    // 1. Partial hidden fire wall under Shroud: (40,22) and (40,23) on fire, (40,21) open -> detours on sight & steals!
    {
        SimulationEngine sim;
        sim.init_test_world(60, 60, 81, 720000);
        sim.set_fog_mode(FogMode::Tactical3State);
        sim.set_fog_of_war_enabled(true);
        sim.set_anthill(0, TileCoord{4, 20});
        sim.set_anthill(1, TileCoord{36, 20});
        sim.set_player_score(1, 200);
        const uint32_t thief = sim.spawn_unit(0, AntType::Thief, TileCoord{14, 22});
        sim.tick();
        sim.grid_mut().place_firewall(40, 22, 1);
        sim.grid_mut().place_firewall(40, 23, 1);
        sim.clear_news_events();

        Command cmd;
        cmd.type = CommandType::GroupSpecial;
        cmd.issuer = 0;
        cmd.tile_x = 37;
        cmd.tile_y = 21;
        cmd.ants = {thief};
        ASSERT_EQ(sim.apply_command(cmd).ack_ant, thief);

        bool stole = false;
        for (int tick = 0; tick < 360 && !stole; ++tick) {
            sim.tick();
            stole = sim.has_news_event(0, strings::kFoodStolen) || sim.get_unit(thief).is_holding();
        }
        ASSERT_TRUE(stole);
        ASSERT_EQ(sim.get_unit(thief).hp, AntUnit::MAX_HP);
    }

    // 2. Already-visible fire wall (scout has Active Vision of 40,21..23): immediate "Can't go there."
    {
        SimulationEngine sim;
        sim.init_test_world(60, 60, 82, 720000);
        sim.set_fog_mode(FogMode::Tactical3State);
        sim.set_fog_of_war_enabled(true);
        sim.set_anthill(0, TileCoord{4, 20});
        sim.set_anthill(1, TileCoord{36, 20});
        sim.set_player_score(1, 200);
        const uint32_t thief = sim.spawn_unit(0, AntType::Thief, TileCoord{14, 22});
        const uint32_t scout = sim.spawn_unit(0, AntType::Worker, TileCoord{42, 22});
        sim.grid_mut().place_firewall(40, 21, 1);
        sim.grid_mut().place_firewall(40, 22, 1);
        sim.grid_mut().place_firewall(40, 23, 1);
        sim.tick();
        ASSERT_EQ(sim.tile_visibility(0, 40, 22), static_cast<uint8_t>(TileVisibility::Visible));
        sim.clear_news_events();

        Command cmd;
        cmd.type = CommandType::GroupSpecial;
        cmd.issuer = 0;
        cmd.tile_x = 37;
        cmd.tile_y = 21;
        cmd.ants = {thief};
        ASSERT_EQ(sim.apply_command(cmd).ack_ant, thief);
        bool cant_go = false;
        for (int i = 0; i < 10 && !cant_go; ++i) {
            sim.tick();
            cant_go = sim.has_news_event(0, strings::kCantGoThere);
        }
        ASSERT_TRUE(cant_go);
        ASSERT_EQ(sim.get_unit(thief).pixel_x, 14 * 32 + 16);
        ASSERT_EQ(sim.get_unit(thief).pixel_y, 22 * 32 + 16);
        (void)scout;
    }

    // 3. Own/allied fire wall under Shroud: player always sees their own fires -> immediate "Can't go there."
    {
        SimulationEngine sim;
        sim.init_test_world(60, 60, 83, 720000);
        sim.set_fog_mode(FogMode::Tactical3State);
        sim.set_fog_of_war_enabled(true);
        sim.set_anthill(0, TileCoord{4, 20});
        sim.set_anthill(1, TileCoord{36, 20});
        sim.set_player_score(1, 200);
        const uint32_t thief = sim.spawn_unit(0, AntType::Thief, TileCoord{14, 22});
        sim.grid_mut().place_firewall(40, 21, 0);
        sim.grid_mut().place_firewall(40, 22, 0);
        sim.grid_mut().place_firewall(40, 23, 0);
        sim.tick();
        sim.clear_news_events();

        Command cmd;
        cmd.type = CommandType::GroupSpecial;
        cmd.issuer = 0;
        cmd.tile_x = 37;
        cmd.tile_y = 21;
        cmd.ants = {thief};
        ASSERT_EQ(sim.apply_command(cmd).ack_ant, thief);
        bool cant_go = false;
        for (int i = 0; i < 10 && !cant_go; ++i) {
            sim.tick();
            cant_go = sim.has_news_event(0, strings::kCantGoThere);
        }
        ASSERT_TRUE(cant_go);
        ASSERT_EQ(sim.get_unit(thief).pixel_x, 14 * 32 + 16);
        ASSERT_EQ(sim.get_unit(thief).pixel_y, 22 * 32 + 16);
    }
}

void test_fow_thief_raid_multi_classic_replay_and_legacy() {
    // 1. Multi-selected Thieves raiding a hidden fire-walled base under Tactical3State FoW: zero tick-1 leak.
    {
        SimulationEngine sim;
        sim.init_test_world(60, 60, 84, 720000);
        sim.set_fog_mode(FogMode::Tactical3State);
        sim.set_fog_of_war_enabled(true);
        sim.set_anthill(0, TileCoord{4, 20});
        sim.set_anthill(1, TileCoord{36, 20});
        sim.set_player_score(1, 200);
        const uint32_t t1 = sim.spawn_unit(0, AntType::Thief, TileCoord{14, 21});
        const uint32_t t2 = sim.spawn_unit(0, AntType::Thief, TileCoord{14, 22});
        const uint32_t t3 = sim.spawn_unit(0, AntType::Thief, TileCoord{14, 23});
        sim.grid_mut().place_firewall(40, 21, 1);
        sim.grid_mut().place_firewall(40, 22, 1);
        sim.grid_mut().place_firewall(40, 23, 1);
        sim.tick();
        sim.clear_news_events();

        Command cmd;
        cmd.type = CommandType::GroupMove;
        cmd.issuer = 0;
        cmd.tile_x = 37;
        cmd.tile_y = 21;
        cmd.ants = {t1, t2, t3};
        ASSERT_NE(sim.apply_command(cmd).ack_ant, 0u);
        for (int i = 0; i < 15; ++i) {
            sim.tick();
            ASSERT_FALSE(sim.has_news_event(0, strings::kCantGoThere));
        }
        bool stopped = false;
        for (int i = 0; i < 240; ++i) {
            sim.tick();
            if (sim.has_news_event(0, strings::kCantGoThere)) stopped = true;
        }
        ASSERT_TRUE(stopped);
        ASSERT_EQ(sim.get_unit(t1).hp, AntUnit::MAX_HP);
        ASSERT_EQ(sim.get_unit(t2).hp, AntUnit::MAX_HP);
        ASSERT_EQ(sim.get_unit(t3).hp, AntUnit::MAX_HP);
    }

    // 2. Classic 2-State FoW: Unexplored enemy fire walls do not leak on click, and trigger Can't Go once revealed.
    {
        SimulationEngine sim;
        sim.init_test_world(60, 60, 85, 720000);
        sim.set_fog_mode(FogMode::Classic2State);
        sim.set_fog_of_war_enabled(true);
        sim.set_anthill(0, TileCoord{4, 20});
        sim.set_anthill(1, TileCoord{36, 20});
        sim.set_player_score(1, 200);
        const uint32_t thief = sim.spawn_unit(0, AntType::Thief, TileCoord{14, 22});
        sim.grid_mut().place_firewall(40, 21, 1);
        sim.grid_mut().place_firewall(40, 22, 1);
        sim.grid_mut().place_firewall(40, 23, 1);
        sim.tick();
        sim.clear_news_events();

        Command cmd;
        cmd.type = CommandType::GroupMove;
        cmd.issuer = 0;
        cmd.tile_x = 37;
        cmd.tile_y = 21;
        cmd.ants = {thief};
        ASSERT_EQ(sim.apply_command(cmd).ack_ant, thief);
        for (int i = 0; i < 15; ++i) {
            sim.tick();
            ASSERT_FALSE(sim.has_news_event(0, strings::kCantGoThere));
        }
        bool stopped = false;
        for (int i = 0; i < 240 && !stopped; ++i) {
            sim.tick();
            stopped = sim.has_news_event(0, strings::kCantGoThere);
        }
        ASSERT_TRUE(stopped);
        ASSERT_EQ(sim.get_unit(thief).hp, AntUnit::MAX_HP);
    }

    // 3. Replay spectator bit-identity: match_fog_of_war(true) with visual fog_of_war_enabled(false) stays bit-identical!
    {
        SimulationEngine live;
        SimulationEngine spectator;
        for (SimulationEngine* s : {&live, &spectator}) {
            s->init_test_world(60, 60, 86, 720000);
            s->set_fog_mode(FogMode::Tactical3State);
        }
        live.set_fog_of_war_enabled(true);
        spectator.set_fog_of_war_enabled(false);
        spectator.set_match_fog_of_war(true);
        ASSERT_FALSE(spectator.is_fog_of_war_enabled());
        ASSERT_TRUE(spectator.match_fog_of_war());
        for (SimulationEngine* s : {&live, &spectator}) {
            s->set_anthill(0, TileCoord{4, 20});
            s->set_anthill(1, TileCoord{36, 20});
            s->set_player_score(1, 200);
            s->spawn_unit(0, AntType::Thief, TileCoord{14, 22});
            s->grid_mut().place_firewall(40, 21, 1);
            s->grid_mut().place_firewall(40, 22, 1);
            s->grid_mut().place_firewall(40, 23, 1);
            s->tick();
        }
        Command cmd;
        cmd.type = CommandType::GroupSpecial;
        cmd.issuer = 0;
        cmd.tile_x = 37;
        cmd.tile_y = 21;
        cmd.ants = {1};
        live.apply_command(cmd);
        spectator.apply_command(cmd);
        for (int i = 0; i < 240; ++i) {
            live.tick();
            spectator.tick();
            ASSERT_EQ(live.state_hash().total, spectator.state_hash().total);
        }
    }

    // 4. Legacy replay compatibility (rules <= 24): set_fow_raid_hides_unseen_fire(false) preserves omniscient tick-1 Can't Go.
    {
        SimulationEngine sim;
        sim.set_fow_raid_hides_unseen_fire(false);
        ASSERT_FALSE(sim.fow_raid_hides_unseen_fire());
        sim.init_test_world(60, 60, 87, 720000);
        sim.set_fog_mode(FogMode::Tactical3State);
        sim.set_fog_of_war_enabled(true);
        sim.set_anthill(0, TileCoord{4, 20});
        sim.set_anthill(1, TileCoord{36, 20});
        sim.set_player_score(1, 200);
        const uint32_t thief = sim.spawn_unit(0, AntType::Thief, TileCoord{14, 22});
        sim.grid_mut().place_firewall(40, 21, 1);
        sim.grid_mut().place_firewall(40, 22, 1);
        sim.grid_mut().place_firewall(40, 23, 1);
        sim.tick();
        sim.clear_news_events();

        SimulationEngine copy(sim);
        ASSERT_FALSE(copy.fow_raid_hides_unseen_fire());

        Command cmd;
        cmd.type = CommandType::GroupSpecial;
        cmd.issuer = 0;
        cmd.tile_x = 37;
        cmd.tile_y = 21;
        cmd.ants = {thief};
        ASSERT_EQ(copy.apply_command(cmd).ack_ant, thief);
        bool cant_go = false;
        for (int i = 0; i < 10 && !cant_go; ++i) {
            copy.tick();
            cant_go = copy.has_news_event(0, strings::kCantGoThere);
        }
        ASSERT_TRUE(cant_go);
        ASSERT_EQ(copy.get_unit(thief).pixel_x, 14 * 32 + 16);
        ASSERT_EQ(copy.get_unit(thief).pixel_y, 22 * 32 + 16);
    }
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
    run_test_case("TF1.8 FoW Thief Raid Unexplored & Shroud Fire-Walled Base Zero-Leak (Issue #228)", test_fow_thief_raid_unexplored_and_shroud_no_leak);
    run_test_case("TF1.9 FoW Thief Raid Partial Fire Wall Detour, Visible Fire Wall & Own Fire Wall", test_fow_thief_raid_partial_visible_and_friendly_fire);
    run_test_case("TF1.10 FoW Thief Raid Multi-Thief, Classic2State, Replay Spectator & Legacy Rules", test_fow_thief_raid_multi_classic_replay_and_legacy);

    std::cout << "\nTactical Fog tests: " << g_tests_run << " run, " << g_assert_count << " assertions, "
              << g_test_failures << " failures.\n";
    return g_test_failures == 0 ? 0 : 1;
}
