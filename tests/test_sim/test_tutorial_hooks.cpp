#include "ants_app/tutorial_map_layout.hpp"
#include "ants_assets/lvl_checker.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/command.hpp"
#include "ants_sim/game_strings.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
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

#include "tests/common/test_assert.hpp"

namespace {

namespace tmap = ants::tutorial_map;
using namespace ants::sim;
using namespace ants::assets;

TileCoord tc(tmap::TilePos p) noexcept { return TileCoord{p.x, p.y}; }

Command make_group_cmd(CommandType type, uint8_t issuer, const std::vector<uint32_t>& ants, TileCoord target) {
    Command cmd{};
    cmd.type = type;
    cmd.issuer = issuer;
    cmd.tile_x = static_cast<int16_t>(target.x);
    cmd.tile_y = static_cast<int16_t>(target.y);
    cmd.ants = ants;
    return cmd;
}

Command make_stop_cmd(uint8_t issuer, const std::vector<uint32_t>& ants) {
    Command cmd{};
    cmd.type = CommandType::Stop;
    cmd.issuer = issuer;
    cmd.ants = ants;
    return cmd;
}

Command make_hatch_cmd(uint8_t issuer) {
    Command cmd{};
    cmd.type = CommandType::Hatch;
    cmd.issuer = issuer;
    return cmd;
}

std::string tutorial_map_path() {
    return (std::filesystem::path(ANTS_SOURCE_DIR) / tmap::kMapRelativePath).string();
}

bool load_tutorial_level(LevelData& out) {
    LevelValidation val;
    return out.load_from_file(tutorial_map_path(), &val, LevelLimits::for_new_maps()) && val.clean();
}

void init_tutorial_engine(SimulationEngine& engine, const LevelData& level, uint32_t seed = 42u) {
    engine.init(level, seed, tmap::kRosterMask);
    engine.set_player_eggs(tmap::kEnemyTeam, 0u);
    engine.set_player_eggs(tmap::kBlueTeam, 0u);
    engine.set_player_eggs(tmap::kPlayerTeam, tmap::kStartingEggs);
    engine.clear_news_events();
    engine.clear_audio_events();
}

uint32_t find_first_ant_of_team(const SimulationEngine& engine, uint8_t team) {
    const WorldState& ws = engine.get_world_state();
    for (const auto& a : ws.ants) {
        if (a.player_id == team) return a.id;
    }
    return 0u;
}

void tick_until(SimulationEngine& engine, int max_ticks, const std::function<bool()>& done) {
    for (int i = 0; i < max_ticks; ++i) {
        if (done()) return;
        engine.tick();
    }
}

void test_remove_unit_silent() {
    SimulationEngine engine;
    engine.init_test_world(20, 20, 7u);
    engine.set_anthill(0, TileCoord{2, 2});
    engine.set_anthill(1, TileCoord{14, 14});
    engine.set_player_eggs(0, 3u);
    engine.set_player_eggs(1, 3u);

    const uint32_t id = engine.spawn_unit(0, AntType::Combat, TileCoord{8, 8});
    engine.get_unit(id).pick_up_food(1, 50);
    engine.tick();
    engine.clear_news_events();
    engine.clear_audio_events();

    ASSERT_TRUE(engine.remove_unit_silent(id));
    ASSERT_FALSE(engine.remove_unit_silent(id));   // second call is a safe no-op
    ASSERT_FALSE(engine.remove_unit_silent(9999u));

    // No news, no scorecard casualty, no dropped power-up or lunchbox, no CheckNoAnts hatch.
    ASSERT_TRUE(engine.poll_news_events().empty());
    ASSERT_EQ(engine.stats_manager().get_player_stats(0).friendly_lost, 0u);
    ASSERT_FALSE(engine.grid().has_lunchbox_at(TileCoord{8, 8}));
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            ASSERT_FALSE(engine.grid().has_powerup_at(TileCoord{8 + dx, 8 + dy}));
        }
    }
    ASSERT_EQ(engine.get_player_eggs(0), 3u);

    // Tick under shadow build to prove occupancy, claim lists, and event heap stay verified.
    for (int i = 0; i < 10; ++i) engine.tick();
    ASSERT_EQ(engine.get_player_eggs(0), 3u);
    ASSERT_TRUE(engine.get_world_state().ants.empty());
}

void test_reset_unit_for_scenario() {
    SimulationEngine engine;
    engine.init_test_world(24, 24, 11u);
    engine.set_anthill(0, TileCoord{2, 2});
    engine.set_anthill(1, TileCoord{18, 18});

    const uint32_t id = engine.spawn_unit(0, AntType::Bomber, TileCoord{6, 10});
    engine.tick();

    // Order the bomber to walk and start planting a bomb, then reset mid-action.
    const Command plant = make_group_cmd(CommandType::GroupSpecial, 0, {id}, TileCoord{10, 10});
    ASSERT_TRUE(engine.apply_command(plant).accepted());
    for (int i = 0; i < 20; ++i) engine.tick();

    engine.get_unit(id).hp = 3;
    engine.get_unit(id).pick_up_food(1, 25);

    ASSERT_TRUE(engine.reset_unit_for_scenario(id, AntType::Swimmer, TileCoord{12, 6}));
    ASSERT_FALSE(engine.reset_unit_for_scenario(id, AntType::Worker, TileCoord{-1, 0}));
    ASSERT_FALSE(engine.reset_unit_for_scenario(9999u, AntType::Worker, TileCoord{5, 5}));

    const AntUnit& a = engine.get_unit(id);
    ASSERT_EQ(a.type, AntType::Swimmer);
    ASSERT_EQ(a.pos, (TileCoord{12, 6}));
    ASSERT_EQ(a.hp, a.max_hp);
    ASSERT_FALSE(a.is_holding());
    ASSERT_EQ(a.orig_order, AntUnit::kOrderNone);
    ASSERT_FALSE(engine.has_pending_path(id));
    ASSERT_FALSE(engine.grid().get_cell(TileCoord{10, 10}).has_reserved());

    // Subsequent ticks under shadow lookups must stay clean and accept new orders.
    for (int i = 0; i < 10; ++i) engine.tick();
    const Command move = make_group_cmd(CommandType::GroupMove, 0, {id}, TileCoord{14, 6});
    ASSERT_TRUE(engine.apply_command(move).accepted());
    tick_until(engine, 60, [&]() { return engine.get_unit(id).pos == TileCoord{14, 6}; });
    ASSERT_EQ(engine.get_unit(id).pos, (TileCoord{14, 6}));
}

void test_clear_cell_interactive_silent() {
    SimulationEngine engine;
    engine.init_test_world(20, 20, 13u);
    engine.set_anthill(0, TileCoord{4, 4});

    const TileCoord p_pu{10, 10};
    const TileCoord p_fire{11, 10};
    const TileCoord p_bomb{12, 10};
    const TileCoord p_lb{13, 10};

    engine.grid_mut().place_powerup(p_pu.x, p_pu.y, tmap::kPuTypeCombat);
    engine.grid_mut().place_firewall(static_cast<uint32_t>(p_fire.x), static_cast<uint32_t>(p_fire.y), 0);
    engine.grid_mut().place_bomb(static_cast<uint32_t>(p_bomb.x), static_cast<uint32_t>(p_bomb.y), 1);
    engine.grid_mut().drop_lunchbox(static_cast<uint32_t>(p_lb.x), static_cast<uint32_t>(p_lb.y), 50);
    engine.mark_world_state_dirty();

    ASSERT_TRUE(engine.grid().has_powerup_at(p_pu));
    ASSERT_TRUE(engine.grid().has_fire_at(p_fire));
    ASSERT_TRUE(engine.grid().has_bomb_at(p_bomb));
    ASSERT_TRUE(engine.grid().has_lunchbox_at(p_lb));

    engine.clear_cell_interactive_silent(p_pu);
    engine.clear_cell_interactive_silent(p_fire);
    engine.clear_cell_interactive_silent(p_bomb);
    engine.clear_cell_interactive_silent(p_lb);

    ASSERT_FALSE(engine.grid().has_powerup_at(p_pu));
    ASSERT_FALSE(engine.grid().get_cell(p_pu).static_solid);
    ASSERT_FALSE(engine.grid().has_fire_at(p_fire));
    ASSERT_FALSE(engine.grid().get_cell(p_fire).static_solid);
    ASSERT_FALSE(engine.grid().has_bomb_at(p_bomb));
    ASSERT_FALSE(engine.grid().has_lunchbox_at(p_lb));
    ASSERT_EQ(engine.get_lunchbox_points(p_lb), 0u);

    // Must not damage anthill mound cells or clear row 0's solid invariant.
    engine.clear_cell_interactive_silent(TileCoord{5, 5});
    ASSERT_TRUE(engine.grid().get_cell(TileCoord{5, 5}).is_base_hole);
    engine.grid_mut().get_cell_mut(6, 0).static_solid = true;
    engine.clear_cell_interactive_silent(TileCoord{6, 0});
    ASSERT_TRUE(engine.grid().get_cell(TileCoord{6, 0}).static_solid);
}

void test_scenario_hp_holding_lunchbox_move_hooks() {
    SimulationEngine engine;
    engine.init_test_world(24, 24, 17u);
    engine.set_anthill(0, TileCoord{4, 4});
    engine.set_anthill(1, TileCoord{16, 16});
    engine.set_terrain(10, 10, TERRAIN_WATER);

    const uint32_t w = engine.spawn_unit(0, AntType::Worker, TileCoord{8, 12});
    engine.tick();

    // set_unit_hp_for_scenario clamps cleanly to [1, max_hp] and rejects missing/dead IDs.
    ASSERT_TRUE(engine.set_unit_hp_for_scenario(w, 2));
    ASSERT_EQ(engine.get_unit(w).hp, 2u);
    ASSERT_TRUE(engine.set_unit_hp_for_scenario(w, 0));
    ASSERT_EQ(engine.get_unit(w).hp, 1u);
    ASSERT_TRUE(engine.set_unit_hp_for_scenario(w, 99));
    ASSERT_EQ(engine.get_unit(w).hp, AntUnit::MAX_HP);
    ASSERT_FALSE(engine.set_unit_hp_for_scenario(9999u, 5));

    // set_unit_holding_for_scenario sets and clears carried points cleanly under shadow.
    ASSERT_TRUE(engine.set_unit_holding_for_scenario(w, 50));
    ASSERT_TRUE(engine.get_unit(w).is_holding());
    ASSERT_EQ(engine.get_unit(w).carried_points, 50u);
    engine.tick();
    ASSERT_TRUE(engine.set_unit_holding_for_scenario(w, 0));
    ASSERT_FALSE(engine.get_unit(w).is_holding());
    ASSERT_EQ(engine.get_unit(w).carried_points, 0u);
    engine.tick();

    // drop_lunchbox_for_scenario rejects water, anthill, row 0, and <=0 points; accepts & replaces on dry ground.
    ASSERT_FALSE(engine.drop_lunchbox_for_scenario(TileCoord{10, 10}, 50)); // water
    ASSERT_FALSE(engine.drop_lunchbox_for_scenario(TileCoord{5, 5}, 50));   // Green anthill hole
    ASSERT_FALSE(engine.drop_lunchbox_for_scenario(TileCoord{6, 0}, 50));   // solid row 0
    ASSERT_FALSE(engine.drop_lunchbox_for_scenario(TileCoord{12, 12}, 0));  // zero points
    ASSERT_TRUE(engine.drop_lunchbox_for_scenario(TileCoord{12, 12}, 50));
    ASSERT_TRUE(engine.grid().has_lunchbox_at(TileCoord{12, 12}));
    ASSERT_EQ(engine.get_lunchbox_points(TileCoord{12, 12}), 50u);
    ASSERT_TRUE(engine.drop_lunchbox_for_scenario(TileCoord{12, 12}, 75));
    ASSERT_EQ(engine.get_lunchbox_points(TileCoord{12, 12}), 75u);

    // issue_scenario_move moves an ant cleanly to a reachable target under shadow.
    ASSERT_TRUE(engine.issue_scenario_move(w, TileCoord{11, 12}));
    tick_until(engine, 80, [&]() { return engine.get_unit(w).pos == TileCoord{11, 12}; });
    ASSERT_EQ(engine.get_unit(w).pos, (TileCoord{11, 12}));
    ASSERT_FALSE(engine.issue_scenario_move(9999u, TileCoord{11, 12}));
}

void test_tutorial_map_valid_and_roster_filtered() {
    const std::string path = tutorial_map_path();
    std::ifstream in(path, std::ios::binary);
    ASSERT_TRUE(in.good());
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    ASSERT_GT(bytes.size(), 0u);

    const OriginalSafeReport orig = check_original_safe(bytes.data(), bytes.size(), LevelLimits::for_new_maps());
    ASSERT_TRUE(orig.works_in_original_game());
    ASSERT_TRUE(orig.fits_the_place());
    ASSERT_TRUE(orig.issues.empty());

    const MapCheckReport map_rep = check_map(bytes.data(), bytes.size(), LevelLimits::for_extended_maps());
    ASSERT_TRUE(map_rep.works);
    ASSERT_TRUE(map_rep.fits_the_place);
    ASSERT_TRUE(map_rep.report.issues.empty());

    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    ASSERT_EQ(level.width, tmap::kWidth);
    ASSERT_EQ(level.height, tmap::kHeight);

    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    // Roster 0x07 keeps Green (0), Red (1), and Blue (2) hills, strips Black (3).
    ASSERT_NE(engine.grid().find_anthill(0), nullptr);
    ASSERT_NE(engine.grid().find_anthill(1), nullptr);
    ASSERT_NE(engine.grid().find_anthill(2), nullptr);
    ASSERT_EQ(engine.grid().find_anthill(3), nullptr);

    // Stripped Black hill tiles must be clean walkable grass.
    ASSERT_FALSE(engine.grid().get_cell(tc(tmap::kBlackHillOrigin)).static_solid);

    // Initial spawns: Green starter + walled Red anchor + walled Blue anchor.
    const WorldState& ws = engine.get_world_state();
    ASSERT_EQ(ws.ants.size(), 3u);
    const uint32_t g_id = find_first_ant_of_team(engine, tmap::kPlayerTeam);
    const uint32_t r_id = find_first_ant_of_team(engine, tmap::kEnemyTeam);
    const uint32_t b_id = find_first_ant_of_team(engine, tmap::kBlueTeam);
    ASSERT_NE(g_id, 0u);
    ASSERT_NE(r_id, 0u);
    ASSERT_NE(b_id, 0u);
    ASSERT_EQ(engine.get_unit(g_id).pos, tc(tmap::kLesson1WorkerStart));
    ASSERT_EQ(engine.get_unit(r_id).pos, tc(tmap::kRedAnchorSpawn));
    ASSERT_EQ(engine.get_unit(b_id).pos, tc(tmap::kBlueAnchorSpawn));
}

void test_lesson1_move_and_multiselect() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    const uint32_t w1 = find_first_ant_of_team(engine, tmap::kPlayerTeam);
    ASSERT_NE(w1, 0u);
    engine.tick();

    // 1a: Move single worker to waypoint
    const TileCoord wp = tc(tmap::kLesson1MoveWaypoint);
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {w1}, wp)).accepted());
    tick_until(engine, 120, [&]() { return engine.get_unit(w1).pos.chebyshev_dist(wp) <= tmap::kLesson1WaypointRadius; });
    ASSERT_LE(engine.get_unit(w1).pos.chebyshev_dist(wp), tmap::kLesson1WaypointRadius);

    // 1b: Spawn 3-worker squad and group-move to rally beacon
    std::vector<uint32_t> squad;
    for (const tmap::TilePos p : tmap::kLesson1SquadSpawns) {
        squad.push_back(engine.spawn_unit(tmap::kPlayerTeam, AntType::Worker, tc(p)));
    }
    engine.tick();
    const TileCoord rally = tc(tmap::kLesson1SquadRally);
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, squad, rally)).accepted());
    tick_until(engine, 160, [&]() {
        for (uint32_t id : squad) {
            if (engine.get_unit(id).pos.chebyshev_dist(rally) > tmap::kLesson1RallyRadius) return false;
        }
        return true;
    });
    for (uint32_t id : squad) {
        ASSERT_LE(engine.get_unit(id).pos.chebyshev_dist(rally), tmap::kLesson1RallyRadius);
    }
}

void test_lesson2_harvest_haul_and_hatch() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    const uint32_t worker = find_first_ant_of_team(engine, tmap::kPlayerTeam);
    ASSERT_NE(worker, 0u);
    engine.tick();

    const TileCoord food = tc(tmap::kLesson2FoodAnchor);
    const TileCoord hill = tc(tmap::kGreenHillEntrance);

    for (int trip = 0; trip < 4; ++trip) {
        ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {worker}, food)).accepted());
        tick_until(engine, 200, [&]() { return engine.get_unit(worker).is_holding(); });
        ASSERT_TRUE(engine.get_unit(worker).is_holding());

        ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {worker}, hill)).accepted());
        tick_until(engine, 240, [&]() { return !engine.get_unit(worker).is_holding() && engine.get_player_score(0) >= (trip + 1) * 50; });
        ASSERT_GE(engine.get_player_score(0), (trip + 1) * 50);
    }

    ASSERT_GE(engine.get_player_score(0), tmap::kLesson2TargetScore);
    const CommandResult hatch = engine.apply_command(make_hatch_cmd(tmap::kPlayerTeam));
    ASSERT_TRUE(hatch.accepted());
    ASSERT_EQ(hatch.hatch_result, static_cast<uint8_t>(SimulationEngine::HatchResult::Started));

    tick_until(engine, 220, [&]() { return engine.get_player_hatched(0) >= 1u; });
    ASSERT_GE(engine.get_player_hatched(0), 1u);
    ASSERT_EQ(engine.get_player_eggs(0), static_cast<uint32_t>(tmap::kStartingEggs - 1u));
}

void test_lesson3a_powerup_pickup() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    const uint32_t worker = engine.spawn_unit(tmap::kPlayerTeam, AntType::Worker, tc(tmap::kLesson3aWorkerSpawn));
    engine.tick();

    const TileCoord pu = tc(tmap::kLesson3aPowerupTile);
    ASSERT_TRUE(engine.grid().has_powerup_at(pu));
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {worker}, pu)).accepted());
    tick_until(engine, 120, [&]() { return engine.get_unit(worker).type == AntType::Combat && !engine.grid().has_powerup_at(pu); });
    ASSERT_EQ(engine.get_unit(worker).type, AntType::Combat);
    ASSERT_FALSE(engine.grid().has_powerup_at(pu));
}

void test_lesson3b_walk_over_powerups_and_cheat_proof_pond() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    const uint32_t combat = engine.spawn_unit(tmap::kPlayerTeam, AntType::Combat, tc(tmap::kLesson3bApproachSpawn));
    engine.tick();
    engine.clear_news_events();

    const TileCoord far_side = tc(tmap::kLesson3bFarSideBeacon);

    // Direct click across the pond without chaining over the causeway must fail ("Can't go there.")
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {combat}, far_side)).accepted());
    tick_until(engine, 40, [&]() { return engine.has_news_event(tmap::kPlayerTeam, strings::kCantGoThere); });
    ASSERT_TRUE(engine.has_news_event(tmap::kPlayerTeam, strings::kCantGoThere));
    tick_until(engine, 40, [&]() { return engine.get_unit(combat).state == UnitState::GuardIdle; });
    ASSERT_EQ(engine.get_unit(combat).pos, tc(tmap::kLesson3bApproachSpawn));

    // Chained mid-step clicks over PU1 -> PU2 -> PU3 -> FarSide without morphing!
    for (size_t i = 0; i < tmap::kLesson3bCausewayTiles.size(); ++i) {
        const TileCoord pu = tc(tmap::kLesson3bCausewayTiles[i]);
        ASSERT_TRUE(engine.grid().has_powerup_at(pu));
        ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {combat}, pu)).accepted());
        tick_until(engine, 40, [&]() { return engine.get_unit(combat).pos == pu; });
        ASSERT_EQ(engine.get_unit(combat).pos, pu);
        ASSERT_EQ(engine.get_unit(combat).type, AntType::Combat);
        ASSERT_TRUE(engine.grid().has_powerup_at(pu));
    }

    // Final chain click onto Far Side landing peninsula
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {combat}, far_side)).accepted());
    tick_until(engine, 100, [&]() {
        const AntUnit& a = engine.get_unit(combat);
        return a.pos == far_side && a.state == UnitState::GuardIdle;
    });
    ASSERT_EQ(engine.get_unit(combat).pos, far_side);
    ASSERT_EQ(engine.get_unit(combat).type, AntType::Combat);
    for (const tmap::TilePos p : tmap::kLesson3bCausewayTiles) {
        ASSERT_TRUE(engine.grid().has_powerup_at(tc(p)));
    }
}

void test_lesson3c_stand_on_powerup_and_ctrl_s() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    const uint32_t combat = engine.spawn_unit(tmap::kPlayerTeam, AntType::Combat, tc(tmap::kLesson3cApproachSpawn));
    engine.tick();

    const TileCoord approach = tc(tmap::kLesson3cApproachSpawn);
    const TileCoord pu = tc(tmap::kLesson3cPowerupTile);
    const TileCoord island = tc(tmap::kLesson3cIslandTarget);
    ASSERT_TRUE(engine.grid().has_powerup_at(pu));

    // Part A: Mid-step Ctrl+S (Stop) while walking onto the PU pushes the ant OFF onto an adjacent free tile.
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {combat}, pu)).accepted());
    tick_until(engine, 40, [&]() { return engine.get_unit(combat).pos == pu; });
    ASSERT_EQ(engine.get_unit(combat).pos, pu);
    ASSERT_TRUE(engine.apply_command(make_stop_cmd(tmap::kPlayerTeam, {combat})).accepted());
    tick_until(engine, 60, [&]() {
        const AntUnit& a = engine.get_unit(combat);
        return a.pos != pu && (a.state == UnitState::GuardIdle || a.state == UnitState::Idle);
    });
    ASSERT_NE(engine.get_unit(combat).pos, pu);
    ASSERT_EQ(engine.get_unit(combat).type, AntType::Combat);
    ASSERT_TRUE(engine.grid().has_powerup_at(pu));

    // Part B: Reset to approach tile; click PU then mid-step click Unreachable Island -> "Can't go there."
    // Ant stays permanently standing ON the unconsumed power-up without morphing!
    ASSERT_TRUE(engine.reset_unit_for_scenario(combat, AntType::Combat, approach));
    engine.tick();
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {combat}, pu)).accepted());
    tick_until(engine, 40, [&]() { return engine.get_unit(combat).pos == pu; });
    ASSERT_EQ(engine.get_unit(combat).pos, pu);

    engine.clear_news_events();
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {combat}, island)).accepted());
    tick_until(engine, 40, [&]() { return engine.has_news_event(tmap::kPlayerTeam, strings::kCantGoThere); });
    ASSERT_TRUE(engine.has_news_event(tmap::kPlayerTeam, strings::kCantGoThere));

    // Wait for CantGo clip to finish -> ant rests permanently Idle on unconsumed PU!
    tick_until(engine, 50, [&]() {
        const UnitState st = engine.get_unit(combat).state;
        return st == UnitState::GuardIdle || st == UnitState::Idle;
    });
    for (int i = 0; i < 40; ++i) engine.tick();

    ASSERT_EQ(engine.get_unit(combat).pos, pu);
    ASSERT_EQ(engine.get_unit(combat).type, AntType::Combat);
    ASSERT_TRUE(engine.grid().has_powerup_at(pu));

    // Part C: Clicking a normal ground tile walks the ant back off without consuming the PU.
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {combat}, approach)).accepted());
    tick_until(engine, 60, [&]() { return engine.get_unit(combat).pos == approach; });
    ASSERT_EQ(engine.get_unit(combat).pos, approach);
    ASSERT_EQ(engine.get_unit(combat).type, AntType::Combat);
    ASSERT_TRUE(engine.grid().has_powerup_at(pu));
}

void test_lesson4_combat_pier_knockback_drown_ko() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    const uint32_t combat = engine.spawn_unit(tmap::kPlayerTeam, AntType::Combat, tc(tmap::kLesson4CombatSpawn));
    const uint32_t dummy  = engine.spawn_unit(tmap::kEnemyTeam, AntType::Worker, tc(tmap::kLesson4EnemySpawn));
    engine.tick();
    engine.clear_news_events();

    // Distance 4 West: no premature auto-engage while idle.
    for (int i = 0; i < 15; ++i) engine.tick();
    ASSERT_EQ(engine.get_unit(combat).pos, tc(tmap::kLesson4CombatSpawn));
    ASSERT_EQ(engine.get_unit(dummy).hp, 10u);

    // 1 punch: Red at (36,7) flies +4 East right over 3 dry pier tiles (37,7)..(39,7) straight into water (40,7) -> instant drown KO!
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupAttack, 0, {combat}, tc(tmap::kLesson4EnemySpawn))).accepted());
    tick_until(engine, 180, [&]() { return engine.get_unit(dummy).removed; });

    ASSERT_TRUE(engine.get_unit(dummy).removed);
    ASSERT_EQ(engine.get_unit(dummy).death_status, DeathStatus::Drowned);
    ASSERT_EQ(engine.get_unit(dummy).pos, tc(tmap::kLesson4WaterSplashTile));
    ASSERT_TRUE(engine.has_news_event(255, strings::kAntDrowned));

    // Walled Red anchor worker keeps Red alive -> match must NEVER end prematurely!
    for (int i = 0; i < 20; ++i) engine.tick();
    ASSERT_FALSE(engine.is_match_over());
}

void test_lesson4b_kill_and_retrieve_dropped_lunchbox() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);
    engine.set_player_score(tmap::kPlayerTeam, 0);

    const uint32_t combat = engine.spawn_unit(tmap::kPlayerTeam, AntType::Combat, tc(tmap::kLesson4bCombatSpawn));
    const uint32_t carrier = engine.spawn_unit(tmap::kEnemyTeam, AntType::Worker, tc(tmap::kLesson4bEnemyCarrierSpawn));
    ASSERT_TRUE(engine.set_unit_hp_for_scenario(carrier, tmap::kLesson4bEnemyHp));
    ASSERT_TRUE(engine.set_unit_holding_for_scenario(carrier, tmap::kLesson4bLunchboxPoints));
    engine.tick();

    // Verify no premature auto-engage at distance 4.
    for (int i = 0; i < 15; ++i) engine.tick();
    ASSERT_EQ(engine.get_unit(combat).pos, tc(tmap::kLesson4bCombatSpawn));
    ASSERT_EQ(engine.get_unit(carrier).hp, static_cast<uint16_t>(tmap::kLesson4bEnemyHp));

    // 1 punch kills 2-HP Red carrier -> knocks 4 tiles East onto dry grass -> drops 50-pt TILE_LUNCHBOX!
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupAttack, 0, {combat}, tc(tmap::kLesson4bEnemyCarrierSpawn))).accepted());
    tick_until(engine, 180, [&]() { return engine.get_unit(carrier).removed; });
    ASSERT_TRUE(engine.get_unit(carrier).removed);

    TileCoord dropped{-1, -1};
    for (int32_t y = tmap::kLesson4bArenaRect.y0; y <= tmap::kLesson4bArenaRect.y1; ++y) {
        for (int32_t x = tmap::kLesson4bArenaRect.x0; x <= tmap::kLesson4bArenaRect.x1; ++x) {
            if (engine.grid().has_lunchbox_at(TileCoord{x, y})) {
                dropped = TileCoord{x, y};
            }
        }
    }
    ASSERT_GE(dropped.x, 0);
    ASSERT_EQ(engine.get_lunchbox_points(dropped), static_cast<uint32_t>(tmap::kLesson4bLunchboxPoints));

    // Green Combat retrieves dropped lunchbox and returns it to Green Anthill for +50 pts.
    tick_until(engine, 40, [&]() {
        const UnitState st = engine.get_unit(combat).state;
        return st == UnitState::GuardIdle || st == UnitState::Idle;
    });
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {combat}, dropped)).accepted());
    tick_until(engine, 500, [&]() {
        return engine.get_player_score(tmap::kPlayerTeam) >= tmap::kLesson4bLunchboxPoints && !engine.get_unit(combat).is_holding();
    });
    ASSERT_EQ(engine.get_player_score(tmap::kPlayerTeam), tmap::kLesson4bLunchboxPoints);
    ASSERT_FALSE(engine.grid().has_lunchbox_at(dropped));
}

void test_lesson5_bomber_plant_and_defuse() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    const uint32_t bomber = engine.spawn_unit(tmap::kPlayerTeam, AntType::Bomber, tc(tmap::kLesson5BomberSpawn));
    engine.tick();

    const TileCoord plant_tile = tc(tmap::kLesson5PlantTarget);
    const TileCoord defuse_tile = tc(tmap::kLesson5DefuseTarget);
    ASSERT_FALSE(engine.grid().has_bomb_at(plant_tile));
    ASSERT_TRUE(engine.grid().has_bomb_at(defuse_tile));

    // 5a: Plant Green bomb
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupSpecial, 0, {bomber}, plant_tile)).accepted());
    tick_until(engine, 160, [&]() { return engine.grid().has_bomb_at(plant_tile); });
    ASSERT_TRUE(engine.grid().has_bomb_at(plant_tile));

    // 5b: Defuse Red enemy bomb
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupSpecial, 0, {bomber}, defuse_tile)).accepted());
    tick_until(engine, 180, [&]() { return !engine.grid().has_bomb_at(defuse_tile); });
    ASSERT_FALSE(engine.grid().has_bomb_at(defuse_tile));

    // 5c: Shift-Drag self-bomb (GroupMove onto own Green bomb -> kOrderBomb -> BombDetonate, 2 HP damage)
    const TileCoord self_tile = tc(tmap::kLesson5SelfBombTarget);
    ASSERT_TRUE(engine.grid().has_bomb_at(self_tile));
    ASSERT_TRUE(engine.reset_unit_for_scenario(bomber, AntType::Bomber, tc(tmap::kLesson5SelfBombSpawn)));
    engine.tick();
    engine.clear_audio_events();

    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {bomber}, self_tile)).accepted());
    bool saw_blast = false;
    tick_until(engine, 140, [&]() {
        if (engine.get_unit(bomber).loco_action == AntUnit::kActionBlast) saw_blast = true;
        return !engine.grid().has_bomb_at(self_tile) && saw_blast;
    });
    ASSERT_FALSE(engine.grid().has_bomb_at(self_tile));
    ASSERT_TRUE(saw_blast);
    ASSERT_TRUE(engine.has_audio_event(SoundID::BombDetonate));
    ASSERT_FALSE(engine.get_unit(bomber).removed);
    ASSERT_EQ(engine.get_unit(bomber).hp, 8u);
}

void test_lesson6_fire_ignite_and_extinguish() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    const uint32_t fire_ant = engine.spawn_unit(tmap::kPlayerTeam, AntType::Fire, tc(tmap::kLesson6FireSpawn));
    engine.tick();

    const TileCoord ignite_tile = tc(tmap::kLesson6IgniteTarget);
    const TileCoord ext_tile = tc(tmap::kLesson6ExtinguishTarget);
    ASSERT_FALSE(engine.grid().has_fire_at(ignite_tile));
    ASSERT_TRUE(engine.grid().has_fire_at(ext_tile));

    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupSpecial, 0, {fire_ant}, ignite_tile)).accepted());
    tick_until(engine, 160, [&]() { return engine.grid().has_fire_at(ignite_tile); });
    ASSERT_TRUE(engine.grid().has_fire_at(ignite_tile));

    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupSpecial, 0, {fire_ant}, ext_tile)).accepted());
    tick_until(engine, 180, [&]() { return !engine.grid().has_fire_at(ext_tile); });
    ASSERT_FALSE(engine.grid().has_fire_at(ext_tile));
}

void test_lesson7_swimmer_swim_build_and_demolish_bridge() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    const uint32_t swimmer = engine.spawn_unit(tmap::kPlayerTeam, AntType::Swimmer, tc(tmap::kLesson7SwimmerSpawn));
    std::vector<uint32_t> stranded;
    for (const tmap::TilePos p : tmap::kLesson7StrandedSpawns) {
        stranded.push_back(engine.spawn_unit(tmap::kPlayerTeam, AntType::Worker, tc(p)));
    }
    engine.tick();
    engine.clear_news_events();

    const TileCoord swim_dest = tc(tmap::kLesson7SwimTarget);
    const TileCoord bridge_tile = tc(tmap::kLesson7BridgeTarget);
    const TileCoord rescue_dest = tc(tmap::kLesson7RescueBeacon);

    // Before bridge is built, stranded workers on the 3x3 island CANNOT reach West mainland ("Can't go there.")
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, stranded, rescue_dest)).accepted());
    tick_until(engine, 40, [&]() { return engine.has_news_event(tmap::kPlayerTeam, strings::kCantGoThere); });
    ASSERT_TRUE(engine.has_news_event(tmap::kPlayerTeam, strings::kCantGoThere));
    for (uint32_t wid : stranded) {
        const TileCoord p = engine.get_unit(wid).pos;
        ASSERT_TRUE(tmap::kZone6IslandRect.contains(tmap::TilePos{p.x, p.y}));
    }

    // 7a: Swimmer swims across pond from East bank to the island
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {swimmer}, swim_dest)).accepted());
    tick_until(engine, 240, [&]() { return engine.get_unit(swimmer).pos.chebyshev_dist(swim_dest) <= tmap::kLesson7SwimRadius; });
    ASSERT_LE(engine.get_unit(swimmer).pos.chebyshev_dist(swim_dest), tmap::kLesson7SwimRadius);

    // 7b: Swimmer builds rescue bridge across the 1-tile West water gap
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupSpecial, 0, {swimmer}, bridge_tile)).accepted());
    tick_until(engine, 240, [&]() { return engine.grid().get_cell(bridge_tile).has_completed_bridge(); });
    ASSERT_TRUE(engine.grid().get_cell(bridge_tile).has_completed_bridge());

    // 7c: Both stranded workers walk across the bridge onto West mainland even while Swimmer stays at shore!
    tick_until(engine, 40, [&]() {
        for (uint32_t wid : stranded) {
            if (engine.get_unit(wid).state != UnitState::Idle) return false;
        }
        return true;
    });
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, stranded, rescue_dest)).accepted());
    tick_until(engine, 260, [&]() {
        for (uint32_t wid : stranded) {
            const TileCoord p = engine.get_unit(wid).pos;
            if (p.x > 33 || p.chebyshev_dist(rescue_dest) > tmap::kLesson7RescueRadius) return false;
        }
        return true;
    });
    for (uint32_t wid : stranded) {
        const TileCoord p = engine.get_unit(wid).pos;
        ASSERT_LE(p.x, 33);
        ASSERT_LE(p.chebyshev_dist(rescue_dest), tmap::kLesson7RescueRadius);
    }

    // 7d: Swimmer demolishes the bridge cleanly behind them
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupSpecial, 0, {swimmer}, bridge_tile)).accepted());
    tick_until(engine, 240, [&]() { return !engine.grid().has_bridge_at(bridge_tile); });
    ASSERT_FALSE(engine.grid().has_bridge_at(bridge_tile));
}

void test_lesson8_thief_raid_and_return_heist() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);
    engine.set_player_score(tmap::kEnemyTeam, tmap::kLesson8EnemyScore);
    engine.set_player_score(tmap::kPlayerTeam, 0);

    const uint32_t thief = engine.spawn_unit(tmap::kPlayerTeam, AntType::Thief, tc(tmap::kLesson8ThiefSpawn));
    engine.tick();

    // Raid Red Anthill bottlecap
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupSpecial, 0, {thief}, tc(tmap::kLesson8RaidTarget))).accepted());
    tick_until(engine, 240, [&]() { return engine.get_unit(thief).is_holding(); });
    ASSERT_TRUE(engine.get_unit(thief).is_holding());
    ASSERT_EQ(engine.get_unit(thief).carried_points, static_cast<uint16_t>(tmap::kLesson8StealAmount));
    ASSERT_EQ(engine.get_player_score(tmap::kEnemyTeam), tmap::kLesson8EnemyScore - tmap::kLesson8StealAmount);

    // Return loot across central corridor to Green Anthill
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {thief}, tc(tmap::kLesson8ReturnTarget))).accepted());
    tick_until(engine, 600, [&]() { return engine.get_player_score(tmap::kPlayerTeam) >= tmap::kLesson8StealAmount && !engine.get_unit(thief).is_holding(); });
    ASSERT_EQ(engine.get_player_score(tmap::kPlayerTeam), tmap::kLesson8StealAmount);
    ASSERT_FALSE(engine.get_unit(thief).is_holding());
}

void test_adv3_guiding_ants_to_eat_faster() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));

    auto setup_race = [&](SimulationEngine& engine, std::vector<uint32_t>& green_ants, std::vector<uint32_t>& blue_ants) {
        init_tutorial_engine(engine, level);
        engine.set_player_score(tmap::kPlayerTeam, 0);
        engine.set_player_score(tmap::kBlueTeam, 0);
        if (const uint32_t starter = find_first_ant_of_team(engine, tmap::kPlayerTeam); starter != 0u) {
            ASSERT_TRUE(engine.remove_unit_silent(starter));
        }
        for (const tmap::TilePos p : tmap::kAdv3GreenSpawns) {
            green_ants.push_back(engine.spawn_unit(tmap::kPlayerTeam, AntType::Worker, tc(p)));
        }
        for (const tmap::TilePos p : tmap::kAdv3BlueSpawns) {
            blue_ants.push_back(engine.spawn_unit(tmap::kBlueTeam, AntType::Worker, tc(p)));
        }
        engine.tick();
    };

    // Part A: Autopilot Green vs Autopilot Blue (10-tick Blue head-start) -> Blue reaches 250 first (autopilot loses!).
    {
        SimulationEngine engine;
        std::vector<uint32_t> green_ants;
        std::vector<uint32_t> blue_ants;
        setup_race(engine, green_ants, blue_ants);

        ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, tmap::kBlueTeam, blue_ants, tc(tmap::kAdv3BlueFoodAnchor))).accepted());
        for (int t = 0; t < tmap::kAdv3BlueHeadStartTicks; ++t) engine.tick();
        ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, tmap::kPlayerTeam, green_ants, tc(tmap::kLesson2FoodAnchor))).accepted());

        tick_until(engine, 1200, [&]() {
            return engine.get_player_score(tmap::kBlueTeam) >= tmap::kAdv3RaceTargetScore ||
                   engine.get_player_score(tmap::kPlayerTeam) >= tmap::kAdv3RaceTargetScore;
        });
        ASSERT_GE(engine.get_player_score(tmap::kBlueTeam), tmap::kAdv3RaceTargetScore);
        ASSERT_LT(engine.get_player_score(tmap::kPlayerTeam), tmap::kAdv3RaceTargetScore);
    }

    // Part B: Doorstep-Guided Green vs Autopilot Blue (same 10-tick Blue head-start) -> Green wins decisively!
    {
        SimulationEngine engine;
        std::vector<uint32_t> green_ants;
        std::vector<uint32_t> blue_ants;
        setup_race(engine, green_ants, blue_ants);

        ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, tmap::kBlueTeam, blue_ants, tc(tmap::kAdv3BlueFoodAnchor))).accepted());
        for (int t = 0; t < tmap::kAdv3BlueHeadStartTicks; ++t) engine.tick();
        ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, tmap::kPlayerTeam, green_ants, tc(tmap::kLesson2FoodAnchor))).accepted());

        const TileCoord hill_ent = tc(tmap::kGreenHillEntrance);
        const TileCoord hill_ramp{hill_ent.x, hill_ent.y - 1};
        const std::array<TileCoord, 3> stage_slots {{
            tc(tmap::kAdv3DoorstepTiles[0]),
            tc(tmap::kAdv3DoorstepTiles[1]),
            tc(tmap::kAdv3DoorstepTiles[2])
        }};
        uint32_t active_entrant = 0u;
        std::array<uint32_t, 3> slot_owner{{0u, 0u, 0u}};

        for (int tick = 0; tick < 1200; ++tick) {
            engine.tick();
            if (engine.get_player_score(tmap::kPlayerTeam) >= tmap::kAdv3RaceTargetScore ||
                engine.get_player_score(tmap::kBlueTeam) >= tmap::kAdv3RaceTargetScore) {
                break;
            }
            for (uint32_t gid : green_ants) {
                const AntUnit& a = engine.get_unit(gid);
                if (!a.is_holding() && a.state == UnitState::Idle &&
                    a.loco_action == AntUnit::kActionIdle && !engine.has_pending_path(gid)) {
                    engine.apply_command(make_group_cmd(CommandType::GroupMove, tmap::kPlayerTeam, {gid}, tc(tmap::kLesson2FoodAnchor)));
                }
            }
            if (active_entrant != 0u) {
                const AntUnit& a = engine.get_unit(active_entrant);
                if (!a.is_holding() && engine.get_active_depositing_ant(tmap::kPlayerTeam) == 0u &&
                    !engine.has_living_ant_at(hill_ent) && !engine.has_living_ant_at(hill_ramp)) {
                    active_entrant = 0u;
                }
            }
            for (uint32_t& owner : slot_owner) {
                if (owner != 0u && (!engine.get_unit(owner).is_holding() || owner == active_entrant)) {
                    owner = 0u;
                }
            }
            if (active_entrant == 0u && engine.get_active_depositing_ant(tmap::kPlayerTeam) == 0u &&
                !engine.has_living_ant_at(hill_ent) && !engine.has_living_ant_at(hill_ramp)) {
                uint32_t best = 0u;
                int32_t best_dist = 9999;
                for (uint32_t gid : green_ants) {
                    const AntUnit& a = engine.get_unit(gid);
                    if (!a.is_holding() || a.home_state == 2u) continue;
                    const int32_t d = a.pos.chebyshev_dist(hill_ent);
                    if (d < best_dist) {
                        best_dist = d;
                        best = gid;
                    }
                }
                if (best != 0u) {
                    active_entrant = best;
                    for (uint32_t& owner : slot_owner) {
                        if (owner == best) owner = 0u;
                    }
                    engine.apply_command(make_group_cmd(CommandType::GroupMove, tmap::kPlayerTeam, {best}, hill_ent));
                }
            }
            for (uint32_t gid : green_ants) {
                if (gid == active_entrant) continue;
                const AntUnit& a = engine.get_unit(gid);
                if (!a.is_holding()) continue;
                bool has_slot = false;
                for (uint32_t owner : slot_owner) {
                    if (owner == gid) { has_slot = true; break; }
                }
                if (has_slot) continue;
                for (size_t s = 0; s < slot_owner.size(); ++s) {
                    if (slot_owner[s] == 0u) {
                        slot_owner[s] = gid;
                        engine.apply_command(make_group_cmd(CommandType::GroupMove, tmap::kPlayerTeam, {gid}, stage_slots[s]));
                        break;
                    }
                }
            }
        }

        ASSERT_GE(engine.get_player_score(tmap::kPlayerTeam), tmap::kAdv3RaceTargetScore);
        ASSERT_LT(engine.get_player_score(tmap::kBlueTeam), tmap::kAdv3RaceTargetScore);
    }
}

void test_adv4_lunchbox_duplication() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    const TileCoord lb = tc(tmap::kAdv4LunchboxTile);
    ASSERT_TRUE(engine.drop_lunchbox_for_scenario(lb, tmap::kAdv4LunchboxPoints));
    ASSERT_TRUE(engine.grid().has_lunchbox_at(lb));
    ASSERT_EQ(engine.get_lunchbox_points(lb), static_cast<uint32_t>(tmap::kAdv4LunchboxPoints));

    for (const tmap::TilePos p : tmap::kAdv4WorkerSpawns) {
        const auto& cell = engine.grid().get_cell(tc(p));
        ASSERT_FALSE(cell.static_solid);
        ASSERT_NE(cell.terrain_type, TERRAIN_WATER);
        ASSERT_FALSE(cell.is_food);
        ASSERT_FALSE(cell.is_base_hole);
    }
    std::vector<uint32_t> workers;
    for (const tmap::TilePos p : tmap::kAdv4StagingTiles) {
        const auto& cell = engine.grid().get_cell(tc(p));
        ASSERT_FALSE(cell.static_solid);
        ASSERT_NE(cell.terrain_type, TERRAIN_WATER);
        ASSERT_FALSE(cell.is_food);
        ASSERT_FALSE(cell.is_base_hole);
        workers.push_back(engine.spawn_unit(tmap::kPlayerTeam, AntType::Worker, tc(p)));
    }
    engine.tick();

    // One simultaneous GroupMove onto the single 50-pt lunchbox duplicates it across all 4 staged Workers!
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, workers, lb)).accepted());
    tick_until(engine, 80, [&]() {
        int holding = 0;
        for (uint32_t wid : workers) {
            if (engine.get_unit(wid).is_holding()) ++holding;
        }
        return holding == static_cast<int>(workers.size());
    });

    int holding_count = 0;
    int total_carried = 0;
    for (uint32_t wid : workers) {
        if (engine.get_unit(wid).is_holding()) {
            ++holding_count;
            total_carried += static_cast<int>(engine.get_unit(wid).carried_points);
        }
    }
    ASSERT_GE(holding_count, tmap::kAdv4MinDuplicates);
    ASSERT_EQ(holding_count, 4);
    ASSERT_EQ(total_carried, 4 * tmap::kAdv4LunchboxPoints);
    ASSERT_FALSE(engine.grid().has_lunchbox_at(lb));
}

void test_adv5_islands_bomb_jump_food_round_trip() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level, 77u);
    engine.set_player_score(tmap::kPlayerTeam, 0);

    // Verify exact 2-tile water channel and isolated island food pile.
    ASSERT_EQ(engine.grid().get_cell(TileCoord{11, 36}).terrain_type, TERRAIN_WATER);
    ASSERT_EQ(engine.grid().get_cell(TileCoord{12, 36}).terrain_type, TERRAIN_WATER);
    ASSERT_TRUE(engine.grid().get_cell(tc(tmap::kAdv5IslandFoodAnchor)).is_food);

    const uint32_t bomber = engine.spawn_unit(tmap::kPlayerTeam, AntType::Bomber, tc(tmap::kAdv5BomberSpawn));
    engine.tick();

    auto wait_bomber_ready = [&]() {
        tick_until(engine, 160, [&]() {
            const AntUnit& b = engine.get_unit(bomber);
            return b.is_alive() && !b.frozen && b.state == UnitState::Idle && b.loco_action == AntUnit::kActionIdle;
        });
    };

    // 5a: Outbound bomb jump (+4 East over 2 water tiles onto Food Island, retrying cleanly if 20% dud rolls).
    const TileCoord out_bomb = tc(tmap::kAdv5OutBombTile);
    const TileCoord out_shore = tc(tmap::kAdv5OutLaunchShore);
    const TileCoord island_shore = tc(tmap::kAdv5IslandLandingTile);
    bool reached_island = false;
    for (int attempt = 0; attempt < 12; ++attempt) {
        if (engine.get_unit(bomber).hp <= 4u) {
            ASSERT_TRUE(engine.set_unit_hp_for_scenario(bomber, AntUnit::MAX_HP));
        }
        if (engine.get_unit(bomber).pos != out_shore) {
            ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {bomber}, out_shore)).accepted());
            tick_until(engine, 100, [&]() {
                const AntUnit& b = engine.get_unit(bomber);
                return b.pos == out_shore && b.state == UnitState::Idle;
            });
        }
        if (!engine.grid().has_bomb_at(out_bomb)) {
            ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupSpecial, 0, {bomber}, out_bomb)).accepted());
            tick_until(engine, 120, [&]() {
                return engine.grid().has_bomb_at(out_bomb) && engine.get_unit(bomber).state == UnitState::Idle;
            });
        }
        ASSERT_TRUE(engine.grid().has_bomb_at(out_bomb));
        ASSERT_EQ(engine.get_unit(bomber).pos, out_shore);

        // Shift-Drag self-bomb (GroupMove onto own bomb -> kOrderBomb -> walk West onto (9,36) -> blast +4 East to (13,36)).
        ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {bomber}, out_bomb)).accepted());
        tick_until(engine, 140, [&]() {
            const AntUnit& b = engine.get_unit(bomber);
            return !engine.grid().has_bomb_at(out_bomb) && !b.frozen && b.state == UnitState::Idle && b.loco_action == AntUnit::kActionIdle;
        });
        const TileCoord landed = engine.get_unit(bomber).pos;
        if (tmap::kAdv5IslandRect.contains(tmap::TilePos{landed.x, landed.y})) {
            reached_island = true;
            break;
        }
    }
    ASSERT_TRUE(reached_island);
    ASSERT_EQ(engine.get_unit(bomber).pos, island_shore);

    // 5b: Harvest island Pretzel -> brief CantGo auto-return clip -> idle on island holding 50-pt lunchbox.
    engine.clear_news_events();
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {bomber}, tc(tmap::kAdv5IslandFoodAnchor))).accepted());
    tick_until(engine, 200, [&]() {
        const AntUnit& b = engine.get_unit(bomber);
        return b.is_holding() && b.state == UnitState::Idle && b.loco_action == AntUnit::kActionIdle;
    });
    ASSERT_TRUE(engine.get_unit(bomber).is_holding());
    ASSERT_EQ(engine.get_unit(bomber).carried_points, static_cast<uint16_t>(tmap::kFoodPointsPerUnit));

    // 5c: Plant return bomb on (14,36) from (13,36), bomb-jump -4 West back over water STILL carrying food!
    const TileCoord ret_bomb = tc(tmap::kAdv5ReturnBombTile);
    bool returned_to_mainland = false;
    for (int attempt = 0; attempt < 12; ++attempt) {
        if (engine.get_unit(bomber).hp <= 4u) {
            ASSERT_TRUE(engine.set_unit_hp_for_scenario(bomber, 8));
        }
        if (engine.get_unit(bomber).pos != island_shore) {
            ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {bomber}, island_shore)).accepted());
            tick_until(engine, 120, [&]() {
                const AntUnit& b = engine.get_unit(bomber);
                return b.pos == island_shore && b.state == UnitState::Idle;
            });
        }
        if (!engine.grid().has_bomb_at(ret_bomb)) {
            ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupSpecial, 0, {bomber}, ret_bomb)).accepted());
            tick_until(engine, 120, [&]() {
                return engine.grid().has_bomb_at(ret_bomb) && engine.get_unit(bomber).state == UnitState::Idle;
            });
        }
        ASSERT_TRUE(engine.grid().has_bomb_at(ret_bomb));
        ASSERT_EQ(engine.get_unit(bomber).pos, island_shore);

        ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {bomber}, ret_bomb)).accepted());
        tick_until(engine, 140, [&]() {
            const AntUnit& b = engine.get_unit(bomber);
            return !engine.grid().has_bomb_at(ret_bomb) && !b.frozen && b.state == UnitState::Idle && b.loco_action == AntUnit::kActionIdle;
        });
        const TileCoord landed = engine.get_unit(bomber).pos;
        if (tmap::kAdv5MainlandRect.contains(tmap::TilePos{landed.x, landed.y})) {
            returned_to_mainland = true;
            break;
        }
    }
    ASSERT_TRUE(returned_to_mainland);
    ASSERT_EQ(engine.get_unit(bomber).pos, out_shore);
    ASSERT_TRUE(engine.get_unit(bomber).is_holding());
    ASSERT_LT(engine.get_unit(bomber).hp, AntUnit::MAX_HP);
    wait_bomber_ready();

    // Walk North across open mainland to Green Anthill -> deposits +50 pts and heals back to 10 HP!
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {bomber}, tc(tmap::kGreenHillEntrance))).accepted());
    tick_until(engine, 600, [&]() {
        const AntUnit& b = engine.get_unit(bomber);
        return engine.get_player_score(tmap::kPlayerTeam) >= static_cast<int32_t>(tmap::kFoodPointsPerUnit) &&
               !b.is_holding() && b.hp == AntUnit::MAX_HP;
    });
    ASSERT_EQ(engine.get_player_score(tmap::kPlayerTeam), static_cast<int32_t>(tmap::kFoodPointsPerUnit));
    ASSERT_FALSE(engine.get_unit(bomber).is_holding());
    ASSERT_EQ(engine.get_unit(bomber).hp, AntUnit::MAX_HP);
}

void test_adv6a_combat_ping_pong_volley() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    const uint32_t worker_a = engine.spawn_unit(tmap::kPlayerTeam, AntType::Worker, tc(tmap::kAdv6aWorkerASpawn));
    const uint32_t worker_b = engine.spawn_unit(tmap::kPlayerTeam, AntType::Worker, tc(tmap::kAdv6aWorkerBSpawn));
    const uint32_t red      = engine.spawn_unit(tmap::kEnemyTeam, AntType::Worker, tc(tmap::kAdv6aRedSpawn));
    engine.tick();

    // Regular Workers have zero auto-engage even when directly adjacent!
    for (int i = 0; i < 15; ++i) engine.tick();
    ASSERT_EQ(engine.get_unit(red).hp, 10u);
    ASSERT_EQ(engine.get_unit(red).pos, tc(tmap::kAdv6aRedSpawn));

    // Hit 1: Worker A at (30,34) hits Red (31,34) for 1 HP + 1-tile East bounce -> (32,34) adj Worker B (33,34)!
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupAttack, 0, {worker_a}, tc(tmap::kAdv6aRedSpawn))).accepted());
    bool saw_east_bounce = false;
    bool saw_west_bounce = false;
    uint16_t last_hp = 10u;
    int hits = 0;
    int hit9_flight_ticks = 0;
    bool hit10_queued = false;
    TileCoord last_chase_tile{-1, -1};

    for (int tick = 0; tick < 600 && !engine.get_unit(red).removed; ++tick) {
        engine.tick();
        const AntUnit& r = engine.get_unit(red);
        if (r.hp < last_hp) {
            ++hits;
            last_hp = r.hp;
        }
        if (r.removed) break;
        // On Hit #9 (Red drops to 1 HP flying onto (32,34)), pre-time Worker B's finishing strike right as aggh901 lands
        // (before Red's low_hp_check flee escapes NE at equal speed!).
        if (r.hp == 1u && r.loco_action == AntUnit::kActionHit && r.pos == tc(tmap::kAdv6aRedBounceEastTile)) {
            ++hit9_flight_ticks;
            if (!hit10_queued && hit9_flight_ticks >= 9) {
                hit10_queued = true;
                engine.apply_command(make_group_cmd(CommandType::GroupAttack, 0, {worker_b}, r.pos));
            }
            continue;
        }
        const bool red_attackable = !r.engaged && r.loco_action != AntUnit::kActionHit && r.loco_action != AntUnit::kActionDeath;
        if (!red_attackable) continue;

        if (r.pos == tc(tmap::kAdv6aRedBounceEastTile)) {
            saw_east_bounce = true;
            const AntUnit& b = engine.get_unit(worker_b);
            if (b.loco_action == AntUnit::kActionIdle && b.waypoints.empty() && !engine.has_pending_path(worker_b)) {
                engine.apply_command(make_group_cmd(CommandType::GroupAttack, 0, {worker_b}, r.pos));
            }
        } else if (saw_east_bounce && r.pos == tc(tmap::kAdv6aRedSpawn)) {
            saw_west_bounce = true;
            const AntUnit& a = engine.get_unit(worker_a);
            if (a.loco_action == AntUnit::kActionIdle && a.waypoints.empty() && !engine.has_pending_path(worker_a)) {
                engine.apply_command(make_group_cmd(CommandType::GroupAttack, 0, {worker_a}, r.pos));
            }
        } else if (r.hp == 1u && r.pos != last_chase_tile) {
            last_chase_tile = r.pos;
            engine.apply_command(make_group_cmd(CommandType::GroupAttack, 0, {worker_b}, r.pos));
        }
    }

    ASSERT_TRUE(saw_east_bounce);
    ASSERT_TRUE(saw_west_bounce);
    ASSERT_EQ(hits, 10);
    ASSERT_TRUE(engine.get_unit(red).removed);
    ASSERT_EQ(engine.get_unit(red).death_status, DeathStatus::CombatKilled);
}

void test_adv6b_mud_humping_chase() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    const TileCoord finish = tc(tmap::kAdv6bFinishTile);
    const TileCoord alt_click = tc(tmap::kAdv6bAltClickTile);

    // Part A: Continuous walk with Thief (zero auto-engage) in the sealed Mud canal stays behind fleeing Red -> Red escapes unharmed!
    {
        SimulationEngine engine;
        init_tutorial_engine(engine, level);
        const uint32_t green = engine.spawn_unit(tmap::kPlayerTeam, AntType::Thief, tc(tmap::kAdv6bChaserSpawn));
        const uint32_t red   = engine.spawn_unit(tmap::kEnemyTeam, AntType::Worker, tc(tmap::kAdv6bRedFleeSpawn));

        ASSERT_TRUE(engine.issue_scenario_move(red, finish));
        ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {green}, finish)).accepted());

        tick_until(engine, 500, [&]() {
            const AntUnit& r = engine.get_unit(red);
            return r.removed || r.hp < 10u || r.pos == finish;
        });
        ASSERT_FALSE(engine.get_unit(red).removed);
        ASSERT_EQ(engine.get_unit(red).hp, 10u);
        ASSERT_EQ(engine.get_unit(red).pos, finish);
        ASSERT_LT(engine.get_unit(green).pos.x, finish.x);
    }

    // Part B: Thief Mud-humping East (100 ms idle frame-0 -> 14.0 ticks/tile, +37% faster) catches & tags fleeing Red well before (48,39)!
    {
        SimulationEngine engine;
        init_tutorial_engine(engine, level);
        const uint32_t green = engine.spawn_unit(tmap::kPlayerTeam, AntType::Thief, tc(tmap::kAdv6bChaserSpawn));
        const uint32_t red   = engine.spawn_unit(tmap::kEnemyTeam, AntType::Worker, tc(tmap::kAdv6bRedFleeSpawn));

        ASSERT_TRUE(engine.issue_scenario_move(red, finish));
        ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {green}, finish)).accepted());

        int32_t last_green_x = tmap::kAdv6bChaserSpawn.x;
        TileCoord last_attack_tile{-1, -1};
        int32_t red_x_at_hit = -1;
        bool use_alt = true;

        for (int tick = 0; tick < 500; ++tick) {
            engine.tick();
            const AntUnit& g = engine.get_unit(green);
            const AntUnit& r = engine.get_unit(red);
            if (r.hp < 10u || r.removed) {
                red_x_at_hit = r.pos.x;
                break;
            }
            if (r.pos.x >= finish.x) break;

            if (g.pos.chebyshev_dist(r.pos) <= 1 && r.pos != last_attack_tile) {
                last_attack_tile = r.pos;
                last_green_x = g.pos.x;
                engine.apply_command(make_group_cmd(CommandType::GroupAttack, 0, {green}, r.pos));
            } else if (g.pos.x > last_green_x) {
                last_green_x = g.pos.x;
                if (g.pos.chebyshev_dist(r.pos) <= 1) {
                    last_attack_tile = r.pos;
                    engine.apply_command(make_group_cmd(CommandType::GroupAttack, 0, {green}, r.pos));
                } else {
                    const TileCoord click = use_alt ? alt_click : finish;
                    use_alt = !use_alt;
                    engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {green}, click));
                }
            }
        }

        ASSERT_GE(red_x_at_hit, tmap::kAdv6bMudLaneRect.x0);
        ASSERT_LT(red_x_at_hit, finish.x);
        ASSERT_LT(engine.get_unit(red).hp, 10u);
    }
}

void test_basic_2c_healing_and_1hp_auto_retreat() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    const uint32_t starter = find_first_ant_of_team(engine, tmap::kPlayerTeam);
    if (starter != 0u) ASSERT_TRUE(engine.remove_unit_silent(starter));

    const uint32_t green = engine.spawn_unit(tmap::kPlayerTeam, AntType::Worker, tc(tmap::kBasicHealAntSpawn));
    const uint32_t red   = engine.spawn_unit(tmap::kEnemyTeam, AntType::Worker, TileCoord{tmap::kBasicHealAntSpawn.x + 1, tmap::kBasicHealAntSpawn.y});
    ASSERT_TRUE(engine.set_unit_hp_for_scenario(green, 2));
    engine.tick();

    // Red Worker deals a 1-HP melee hit -> Green drops to 1 HP -> low_hp_check auto-retreats to Green Anthill (5,5) with zero player orders!
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupAttack, tmap::kEnemyTeam, {red}, tc(tmap::kBasicHealAntSpawn))).accepted());
    tick_until(engine, 80, [&]() {
        return engine.get_unit(green).hp == 1u && engine.get_unit(red).state == UnitState::Idle;
    });
    ASSERT_EQ(engine.get_unit(green).hp, 1u);
    ASSERT_TRUE(engine.remove_unit_silent(red));

    // Wait for Green to auto-walk into Green Anthill (5,5) and heal back to full 10 HP via cleanup_enter.
    tick_until(engine, 280, [&]() { return engine.get_unit(green).hp == AntUnit::MAX_HP; });
    ASSERT_EQ(engine.get_unit(green).hp, AntUnit::MAX_HP);

    // Authentic 1998 rule: picking up a power-up does NOT heal a wounded ant.
    ASSERT_TRUE(engine.reset_unit_for_scenario(green, AntType::Worker, tc(tmap::kLesson3aWorkerSpawn)));
    ASSERT_TRUE(engine.set_unit_hp_for_scenario(green, 5));
    engine.tick();
    ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupMove, 0, {green}, tc(tmap::kLesson3aPowerupTile))).accepted());
    tick_until(engine, 120, [&]() {
        const AntUnit& g = engine.get_unit(green);
        return g.type == AntType::Combat && (g.state == UnitState::GuardIdle || g.state == UnitState::Idle);
    });
    ASSERT_EQ(engine.get_unit(green).type, AntType::Combat);
    ASSERT_EQ(engine.get_unit(green).hp, 5u);
}

void test_adv7_fire_enemy_base_8_tile_seal() {
    LevelData level;
    ASSERT_TRUE(load_tutorial_level(level));
    SimulationEngine engine;
    init_tutorial_engine(engine, level);

    const uint32_t fire_ant = engine.spawn_unit(tmap::kPlayerTeam, AntType::Fire, tc(tmap::kAdv7FireAntSpawn));
    const uint32_t trapped  = engine.spawn_unit(tmap::kEnemyTeam, AntType::Worker, tc(tmap::kAdv7TrappedEnemySpawn));
    for (const tmap::TilePos p : tmap::kAdv7PreLitFireTiles) {
        engine.grid_mut().place_firewall(static_cast<uint32_t>(p.x), static_cast<uint32_t>(p.y), tmap::kPlayerTeam);
    }
    engine.mark_world_state_dirty();
    engine.tick();

    // Queue row (39,15) and 4x4 mound (39,16) must refuse fire walls (valid_ground / is_special_base_tile).
    ASSERT_FALSE(engine.is_special_target_valid(AntType::Fire, TileCoord{39, 15}, false, tmap::kPlayerTeam));
    ASSERT_FALSE(engine.is_special_target_valid(AntType::Fire, TileCoord{39, 16}, false, tmap::kPlayerTeam));

    // Player Fire Ant ignites the 3 remaining ring tiles: (39,14), (41,15), and mandatory SW diagonal (37,16).
    for (const tmap::TilePos target : tmap::kAdv7TargetFireTiles) {
        const TileCoord t = tc(target);
        ASSERT_FALSE(engine.grid().has_fire_at(t));
        ASSERT_TRUE(engine.apply_command(make_group_cmd(CommandType::GroupSpecial, 0, {fire_ant}, t)).accepted());
        tick_until(engine, 200, [&]() { return engine.grid().has_fire_at(t) && engine.get_unit(fire_ant).state == UnitState::Idle; });
        ASSERT_TRUE(engine.grid().has_fire_at(t));
    }

    // All 8 ring tiles must now be burning.
    for (const tmap::TilePos p : tmap::kAdv7AllRingFireTiles) {
        ASSERT_TRUE(engine.grid().has_fire_at(tc(p)));
    }

    // Trapped Red Worker on Q1 (38,15) cannot escape outside the 8-tile ring -> "Can't go there."
    engine.clear_news_events();
    ASSERT_TRUE(engine.issue_scenario_move(trapped, TileCoord{33, 18}));
    tick_until(engine, 40, [&]() { return engine.has_news_event(tmap::kEnemyTeam, strings::kCantGoThere); });
    ASSERT_TRUE(engine.has_news_event(tmap::kEnemyTeam, strings::kCantGoThere));
    ASSERT_EQ(engine.get_unit(trapped).pos.y, 15);

    // Outside Red Worker also cannot enter Red Anthill (39,17) while the 8-tile ring burns -> "Can't go there."
    const uint32_t outsider = engine.spawn_unit(tmap::kEnemyTeam, AntType::Worker, TileCoord{33, 18});
    engine.tick();
    engine.clear_news_events();
    ASSERT_TRUE(engine.issue_scenario_move(outsider, tc(tmap::kRedHillEntrance)));
    tick_until(engine, 40, [&]() { return engine.has_news_event(tmap::kEnemyTeam, strings::kCantGoThere); });
    ASSERT_TRUE(engine.has_news_event(tmap::kEnemyTeam, strings::kCantGoThere));
}

} // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    TEST_CASE("remove_unit_silent leaves no news, drops, stats, or free hatch") {
        test_remove_unit_silent();
    } TEST_END()

    TEST_CASE("reset_unit_for_scenario retypes, repositions, and clears state under shadow") {
        test_reset_unit_for_scenario();
    } TEST_END()

    TEST_CASE("clear_cell_interactive_silent clears overlays and preserves hills/row0") {
        test_clear_cell_interactive_silent();
    } TEST_END()

    TEST_CASE("Part E scenario hooks (hp, holding, drop_lunchbox, scenario_move) stay shadow-clean") {
        test_scenario_hp_holding_lunchbox_move_hooks();
    } TEST_END()

    TEST_CASE("TUTORIAL.LVL loads, passes checkers, and filters roster cleanly") {
        test_tutorial_map_valid_and_roster_filtered();
    } TEST_END()

    TEST_CASE("Lesson 1: select/move waypoint and multi-select squad rally") {
        test_lesson1_move_and_multiselect();
    } TEST_END()

    TEST_CASE("Lesson 2: food harvest, haul, and 200-pt egg hatch") {
        test_lesson2_harvest_haul_and_hatch();
    } TEST_END()

    TEST_CASE("Lesson 2c: 1-HP auto-retreat heals to 10 HP at anthill; power-ups do not heal") {
        test_basic_2c_healing_and_1hp_auto_retreat();
    } TEST_END()

    TEST_CASE("Lesson 3a: power-up pickup morphs Worker to Combat") {
        test_lesson3a_powerup_pickup();
    } TEST_END()

    TEST_CASE("Lesson 3b: walk over power-ups without morphing + cheat-proof pond") {
        test_lesson3b_walk_over_powerups_and_cheat_proof_pond();
    } TEST_END()

    TEST_CASE("Lesson 3c: stand on power-up via CantGo + Ctrl+S walk-off") {
        test_lesson3c_stand_on_powerup_and_ctrl_s();
    } TEST_END()

    TEST_CASE("Lesson 4a: Combat pier 1-punch 4-tile knockback -> instant drown KO, no GameOver") {
        test_lesson4_combat_pier_knockback_drown_ko();
    } TEST_END()

    TEST_CASE("Lesson 4b: Combat kills 2-HP carrier -> drops lunchbox -> retrieves & banks +50") {
        test_lesson4b_kill_and_retrieve_dropped_lunchbox();
    } TEST_END()

    TEST_CASE("Lesson 5: Bomber plant, defuse, and Shift-Drag self-bomb") {
        test_lesson5_bomber_plant_and_defuse();
    } TEST_END()

    TEST_CASE("Lesson 6: Fire Ant ignite firewall and extinguish flame") {
        test_lesson6_fire_ignite_and_extinguish();
    } TEST_END()

    TEST_CASE("Lesson 7: Swimmer island rescue (swim, build bridge, cross 2 workers, demolish)") {
        test_lesson7_swimmer_swim_build_and_demolish_bridge();
    } TEST_END()

    TEST_CASE("Lesson 8: Thief raid enemy hill and return stolen loot") {
        test_lesson8_thief_raid_and_return_heist();
    } TEST_END()

    TEST_CASE("Advanced 3: Side-by-side guiding race vs autopilot Blue (autopilot loses, guided wins)") {
        test_adv3_guiding_ants_to_eat_faster();
    } TEST_END()

    TEST_CASE("Advanced 4: Lunchbox duplication lets 4 cardinal Workers grab 4x50 pts") {
        test_adv4_lunchbox_duplication();
    } TEST_END()

    TEST_CASE("Advanced 5: Islands bomb-jump round-trip carrying food + deposit & heal") {
        test_adv5_islands_bomb_jump_food_round_trip();
    } TEST_END()

    TEST_CASE("Advanced 6a: 2v1 Regular Worker Ping-Pong alternating 10-hit KO") {
        test_adv6a_combat_ping_pong_volley();
    } TEST_END()

    TEST_CASE("Advanced 6b: Thief Mud-humping East catches fleeing Red Worker where continuous walk fails") {
        test_adv6b_mud_humping_chase();
    } TEST_END()

    TEST_CASE("Advanced 7: Firing in enemy base (8-tile gate ring + SW diagonal) seals Red hill") {
        test_adv7_fire_enemy_base_8_tile_seal();
    } TEST_END()

    std::cout << "\nRan " << g_tests_run << " tests (" << g_assert_count << " assertions), "
              << g_test_failures << " failures.\n";
    return g_test_failures == 0 ? 0 : 1;
}
