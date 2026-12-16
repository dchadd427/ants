#pragma once

// A small 1v1 match made in code, for the tests of the clear-absent-hill-solid rules numbers
// (test_rules_clear_absent_hill_solid; docs/ORIGINAL_PROGRAM.md, docs/reverse_engineering/map_loader_fidelity.md):
// a 40 x 40 map with all 4 anthill 4x4 footprints baked with Layer-1 solid bits (flags = 1, matching shipped .LVL maps):
//   * seat 0 (Green, tile 248) at (2, 2)  — active in kRoster = 0x03
//   * seat 1 (Red,   tile 247) at (33, 33) — active in kRoster = 0x03
//   * seat 2 (Blue,  tile 246) at (20, 18) — absent in kRoster = 0x03
//   * seat 3 (Black, tile 245) at (20, 0)  — absent in kRoster = 0x03, touching row 0 (row 0 must stay solid)
// Seat 0 has a Worker at (19, 20) adjacent to Blue's absent 4x4 mound (20..23, 18..21) and another at (10, 10);
// seat 1 has a Worker at (30, 30) so the match runs to the 1-minute clock in both game modes.
// Turn 5 orders seat 0's Worker at (19, 20) to move onto (21, 20) (center of Blue's erased 4x4 mound).
// Under rules numbers 5 to 21 (clear_absent_hill_solid == false), Blue's 16 erased mound cells retain Layer-1
// static_solid == true, so the order fails and the Worker stays at (19, 20);
// under rules numbers 22 and 23 (kSimRulesClearAbsentHillSolidFirst = 22), Blue's 16 erased mound cells are
// non-solid plain ground, so the Worker walks cleanly onto (21, 20), while Black's row-0 cells stay solid.

#include "ants_assets/lvl_parser.hpp"
#include "ants_assets/lvl_writer.hpp"
#include "ants_sim/command.hpp"
#include "ants_sim/sim_engine.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace ants::clear_absent_hill_solid_scenario {

inline constexpr uint32_t kSeed = 29;
inline constexpr uint8_t kRoster = 0x03;  // Green (0) vs Red (1); Blue (2) and Black (3) absent
inline constexpr sim::TileCoord kBlueOrigin{20, 18};
inline constexpr sim::TileCoord kBlueCenter{21, 20};
inline constexpr sim::TileCoord kBlackRow0{21, 0};
inline constexpr sim::TileCoord kBlackRow1{21, 1};
inline constexpr sim::TileCoord kWorkerStart{19, 20};

inline assets::LevelData level() {
    assets::LevelData map = assets::blank_level(40, 40, std::vector<std::string>{});
    map.default_minutes = 1;
    map.boundary_param = 0;
    const auto cell = [&](int32_t x, int32_t y) { return static_cast<size_t>(y) * map.width + static_cast<size_t>(x); };

    // Paint all four 4x4 anthill footprints with Layer-2 hill IDs (248 - team) and Layer-1 solid bit (flags = 1)
    const auto paint_hill = [&](uint8_t team, int32_t ox, int32_t oy) {
        const uint16_t tid = static_cast<uint16_t>(248 - team);
        for (int32_t dy = 0; dy < 4; ++dy) {
            for (int32_t dx = 0; dx < 4; ++dx) {
                const size_t idx = cell(ox + dx, oy + dy);
                map.layer1_terrain[idx].flags = 1;
                auto& c2 = map.layer2_interactive[idx];
                c2.tile_index = tid;
                c2.flags = (dx == 1 && dy == 1) ? uint16_t{1} : uint16_t{0};
                c2.properties = static_cast<uint16_t>(((ox + 1) << 8) | (oy + 1));
            }
        }
    };
    paint_hill(0, 2, 2);
    paint_hill(1, 33, 33);
    paint_hill(2, kBlueOrigin.x, kBlueOrigin.y);
    paint_hill(3, 20, 0);

    const auto marker = [&](uint8_t team, uint16_t x, uint16_t y, uint8_t type) {
        assets::AnthillSpawn m{};
        m.tile_id = static_cast<uint16_t>(team == 0 ? 154 : team == 1 ? 155 : team == 2 ? 153 : 152);
        m.team_id = team;
        m.x = x;
        m.y = y;
        m.ant_type = type;
        map.anthill_spawns.push_back(m);
    };
    marker(0, static_cast<uint16_t>(kWorkerStart.x), static_cast<uint16_t>(kWorkerStart.y), static_cast<uint8_t>(sim::AntType::Worker));
    marker(0, 10, 10, static_cast<uint8_t>(sim::AntType::Worker));
    marker(1, 30, 30, static_cast<uint8_t>(sim::AntType::Worker));
    marker(2, 24, 20, static_cast<uint8_t>(sim::AntType::Worker));
    marker(3, 24, 2, static_cast<uint8_t>(sim::AntType::Worker));
    return map;
}

/// Turn 5: move seat 0's Worker at (19, 20) directly into Blue's absent 4x4 anthill footprint at (21, 20).
inline std::vector<sim::Command> orders(const sim::SimulationEngine& engine, uint32_t turn) {
    std::vector<sim::Command> out;
    if (turn != 5) return out;
    sim::Command c;
    c.issuer = 0;
    c.type = sim::CommandType::GroupMove;
    c.tile_x = static_cast<int16_t>(kBlueCenter.x);
    c.tile_y = static_cast<int16_t>(kBlueCenter.y);
    for (const sim::AntSnapshot& a : engine.get_world_state().ants) {
        if (a.hp != 0 && a.player_id == 0 && a.tile_y == 20) {
            c.ants.push_back(a.id);
            break;
        }
    }
    if (!c.ants.empty()) out.push_back(std::move(c));
    return out;
}

}  // namespace ants::clear_absent_hill_solid_scenario
