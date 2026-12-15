#pragma once

// A small match made in code, for the tests of the all-terrain orphaned Block-4 rules numbers (test_rules_orphan_block4_all; docs/ORIGINAL_PROGRAM.md, docs/GAME_REVERSE_ENGINEERING.md 4.5 / 5.37):
// a 40 x 40 map with:
//   * an orphaned Block-4 record on mud at (20, 20) (tile 440, kTerrainMud, empty L2 0x7FFE, no Block-1 plant),
//   * an orphaned Block-4 record on grass at (21, 20) (grass, empty L2 0x7FFE, no Block-1 plant), and
//   * a real land-plant Block-4 record at (22, 20) WITH a matching Block-1 plant (id 410, flower1).
// Seat 0 has a Worker at (19, 20) and a Worker at (10, 10); seat 1 has a Worker at (30, 30) (the match runs to the 1-minute clock in both game modes).
// Turn 5 orders seat 0's Worker at (19, 20) to move onto (20, 20) (mud); turn 200 orders it to move onto (21, 20) (grass).
// Under rules numbers 5 to 19 (1998 Ants.exe FUN_01006f0e on non-water terrain), (20, 20) and (21, 20) are static_solid == true, so both orders fail and the Worker stays at (19, 20);
// under rules numbers 20 and 21 (kSimRulesOrphanBlock4AllFirst = 20), both (20, 20) and (21, 20) are non-solid, so the Worker walks onto (20, 20) and then onto (21, 20),
// while (22, 20) with its Block-1 plant stays solid under both rules.

#include "ants_assets/lvl_parser.hpp"
#include "ants_assets/lvl_writer.hpp"
#include "ants_sim/command.hpp"
#include "ants_sim/sim_engine.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace ants::orphan_block4_all_scenario {

inline constexpr uint32_t kSeed = 23;
inline constexpr uint8_t kRoster = 0x03;
inline constexpr sim::TileCoord kOrphanMud{20, 20};
inline constexpr sim::TileCoord kOrphanGrass{21, 20};
inline constexpr sim::TileCoord kPlantedLand{22, 20};
inline constexpr sim::TileCoord kWorkerStart{19, 20};

inline assets::LevelData level() {
    assets::LevelData map = assets::blank_level(40, 40, std::vector<std::string>{});
    map.default_minutes = 1;
    map.boundary_param = 0;
    const auto cell = [&](int32_t x, int32_t y) { return static_cast<size_t>(y) * map.width + static_cast<size_t>(x); };
    // Mud tile at (20, 20) (tile 440, kTerrainMud)
    {
        auto& l1 = map.layer1_terrain[cell(kOrphanMud.x, kOrphanMud.y)];
        l1.tile_index = 440;
        l1.flags = 0;
        l1.properties = 0;
    }
    // Orphaned Block-4 record on mud at (20, 20) (no Block-1 plant, L2 empty 0x7FFE)
    {
        assets::Waypoint wp{};
        wp.x = static_cast<uint16_t>(kOrphanMud.x);
        wp.y = static_cast<uint16_t>(kOrphanMud.y);
        wp.flag = 1;
        wp.param = 30;
        wp.probabilities = {0.2, 0.2, 0.2, 0.2, 0.2};
        map.waypoints.push_back(wp);
    }
    // Orphaned Block-4 record on grass at (21, 20) (no Block-1 plant, L2 empty 0x7FFE)
    {
        assets::Waypoint wp{};
        wp.x = static_cast<uint16_t>(kOrphanGrass.x);
        wp.y = static_cast<uint16_t>(kOrphanGrass.y);
        wp.flag = 0;
        map.waypoints.push_back(wp);
    }
    // Real Block-4 land record WITH a matching Block-1 flower plant at (22, 20)
    {
        assets::Waypoint wp{};
        wp.x = static_cast<uint16_t>(kPlantedLand.x);
        wp.y = static_cast<uint16_t>(kPlantedLand.y);
        wp.flag = 0;
        map.waypoints.push_back(wp);
        assets::AnthillSpawn sp{};
        sp.tile_id = 410;
        sp.x = static_cast<uint16_t>(kPlantedLand.x);
        sp.y = static_cast<uint16_t>(kPlantedLand.y);
        sp.team_id = 255;
        sp.ant_type = 0;
        map.anthill_spawns.push_back(sp);
    }
    // Hills in opposite corners
    const auto hill = [&](uint8_t team, int32_t x, int32_t y) {
        auto& c = map.layer2_interactive[cell(x, y)];
        c.tile_index = static_cast<uint16_t>(248 - team);
        c.flags = 0;
        c.properties = static_cast<uint16_t>((x << 8) | y);
    };
    hill(0, 2, 2);
    hill(1, 33, 33);
    const auto marker = [&](uint8_t team, uint16_t x, uint16_t y, uint8_t type) {
        assets::AnthillSpawn m{};
        m.tile_id = static_cast<uint16_t>(152 + team);
        m.team_id = team;
        m.x = x;
        m.y = y;
        m.ant_type = type;
        map.anthill_spawns.push_back(m);
    };
    marker(0, static_cast<uint16_t>(kWorkerStart.x), static_cast<uint16_t>(kWorkerStart.y), static_cast<uint8_t>(sim::AntType::Worker));
    marker(0, 10, 10, static_cast<uint8_t>(sim::AntType::Worker));
    marker(1, 30, 30, static_cast<uint8_t>(sim::AntType::Worker));
    return map;
}

/// Turn 5: move seat 0's first Worker onto kOrphanMud; turn 200: move it onto kOrphanGrass
inline std::vector<sim::Command> orders(const sim::SimulationEngine& engine, uint32_t turn) {
    std::vector<sim::Command> out;
    if (turn != 5 && turn != 200) return out;
    sim::Command c;
    c.issuer = 0;
    c.type = sim::CommandType::GroupMove;
    const sim::TileCoord dest = (turn == 5) ? kOrphanMud : kOrphanGrass;
    c.tile_x = static_cast<int16_t>(dest.x);
    c.tile_y = static_cast<int16_t>(dest.y);
    for (const sim::AntSnapshot& a : engine.get_world_state().ants) {
        if (a.hp != 0 && a.player_id == 0 && a.tile_y == 20) {
            c.ants.push_back(a.id);
            break;
        }
    }
    if (!c.ants.empty()) out.push_back(std::move(c));
    return out;
}

}  // namespace ants::orphan_block4_all_scenario
