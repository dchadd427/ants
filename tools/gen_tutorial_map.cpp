// gen_tutorial_map: deterministically generates assets/tutorial/TUTORIAL.LVL from
// include/ants_app/tutorial_map_layout.hpp and verifies round-trip + check_original_safe + check_map.
//
// Usage:
//   gen_tutorial_map [--out <path>]   (default: assets/tutorial/TUTORIAL.LVL)

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

#include "ants_app/tutorial_map_layout.hpp"
#include "ants_assets/lvl_checker.hpp"
#include "ants_assets/lvl_core.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_assets/lvl_writer.hpp"
#include "library_guard.hpp"

namespace {

namespace fs = std::filesystem;
namespace tmap = ants::tutorial_map;
using namespace ants::assets;

uint16_t classic_anchor(int32_t row, int32_t col) noexcept {
    return static_cast<uint16_t>((static_cast<uint32_t>(row) & 0xFFu) |
                                 ((static_cast<uint32_t>(col) & 0xFFu) << 8));
}

size_t cell_index(int32_t x, int32_t y) noexcept {
    return static_cast<size_t>(y) * tmap::kWidth + static_cast<size_t>(x);
}

void set_terrain(LevelData& lvl, int32_t x, int32_t y, uint16_t tile_id, uint16_t flags = 0) {
    MapCell& c1 = lvl.layer1_terrain[cell_index(x, y)];
    c1.tile_index = tile_id;
    c1.flags = flags;
    c1.properties = LVL_LAYER1_THIRD_WORD;
}

void fill_terrain(LevelData& lvl, tmap::TileRect rect, uint16_t tile_id, uint16_t flags = 0) {
    for (int32_t y = rect.y0; y <= rect.y1; ++y) {
        for (int32_t x = rect.x0; x <= rect.x1; ++x) {
            set_terrain(lvl, x, y, tile_id, flags);
        }
    }
}

void set_solid_l2_object(LevelData& lvl, tmap::TilePos pos, uint16_t tile_id) {
    lvl.layer1_terrain[cell_index(pos.x, pos.y)].flags |= 1u;
    MapCell& c2 = lvl.layer2_interactive[cell_index(pos.x, pos.y)];
    c2.tile_index = tile_id;
    c2.flags = 0;
    c2.properties = classic_anchor(pos.y, pos.x);
}

void place_hill(LevelData& lvl, tmap::TilePos origin, uint16_t hill_tile_id, bool set_l1_solid) {
    const int32_t ec = origin.x + 1;
    const int32_t er = origin.y + 1;
    const uint16_t anchor = classic_anchor(er, ec);
    for (int32_t dy = 0; dy < 4; ++dy) {
        for (int32_t dx = 0; dx < 4; ++dx) {
            const int32_t x = origin.x + dx;
            const int32_t y = origin.y + dy;
            const bool is_entrance = (dx == 1 && dy == 1);
            const bool is_ramp = (dx == 1 && dy == 0);
            if (set_l1_solid && !is_entrance && !is_ramp) {
                lvl.layer1_terrain[cell_index(x, y)].flags |= 1u;
            }
            MapCell& c2 = lvl.layer2_interactive[cell_index(x, y)];
            c2.tile_index = hill_tile_id;
            c2.flags = is_entrance ? uint16_t{1} : uint16_t{0};
            c2.properties = anchor;
        }
    }
}

void add_start_spawn(LevelData& lvl, uint16_t marker_tile_id, uint8_t team_id, tmap::TilePos pos) {
    AnthillSpawn sp{};
    sp.tile_id = marker_tile_id;
    sp.y = static_cast<uint16_t>(pos.y);
    sp.x = static_cast<uint16_t>(pos.x);
    sp.team_id = team_id;
    sp.ant_type = 0;
    lvl.anthill_spawns.push_back(sp);
}

LevelData build_tutorial_level(const std::vector<std::string>& tile_names) {
    LevelData lvl = blank_level(static_cast<uint16_t>(tmap::kHeight),
                                static_cast<uint16_t>(tmap::kWidth),
                                tile_names,
                                LevelLimits::for_new_maps());
    lvl.description = tmap::kMapDescription;
    lvl.default_minutes = tmap::kDefaultMinutes;
    lvl.boundary_param = tmap::kStartingEggs;
    lvl.ambient_tile_or_sound = LVL_EMPTY_TILE;

    // Row 0 is always solid in the original engine.
    for (uint32_t x = 0; x < tmap::kWidth; ++x) {
        lvl.layer1_terrain[x].flags = 1u;
    }

    // Zone 1: Green Anthill + Pretzel food pile (30 units x 50 pts = 1,500 pts)
    place_hill(lvl, tmap::kGreenHillOrigin, 248u, true);
    {
        FoodSchedule pretzel{};
        pretzel.x = static_cast<uint16_t>(tmap::kLesson2FoodAnchor.x);
        pretzel.y = static_cast<uint16_t>(tmap::kLesson2FoodAnchor.y);
        pretzel.initial_delay = tmap::kFoodUnits;
        pretzel.respawn_interval = tmap::kFoodPointsPerUnit;
        pretzel.variants = {
            FoodItemVariant{30u, tmap::kTileFoodPretzel1},
            FoodItemVariant{20u, tmap::kTileFoodPretzel2},
            FoodItemVariant{10u, tmap::kTileFoodPretzel3},
            FoodItemVariant{0u,  LVL_EMPTY_TILE},
        };
        lvl.food_schedules.push_back(std::move(pretzel));
    }

    // Zone 2: North Power-Up Causeway & Unreachable Island
    fill_terrain(lvl, tmap::kZone2PondRect, tmap::kTileWater, 0u);
    fill_terrain(lvl, tmap::kLesson3bLandingPeninsula, tmap::kTileGrass, 0u);
    fill_terrain(lvl, tmap::kLesson3cUnreachableIsland, tmap::kTileGrass, 0u);

    // 3a: Pickup power-up on open grass
    set_solid_l2_object(lvl, tmap::kLesson3aPowerupTile, tmap::kTilePuCombat);

    // 3b: Walk-Over causeway (Mud approach + 3 Mud power-up tiles leading to landing peninsula)
    set_terrain(lvl, tmap::kLesson3bApproachSpawn.x, tmap::kLesson3bApproachSpawn.y, tmap::kTileMud, 0u);
    for (size_t i = 0; i < tmap::kLesson3bCausewayTiles.size(); ++i) {
        const tmap::TilePos p = tmap::kLesson3bCausewayTiles[i];
        set_terrain(lvl, p.x, p.y, tmap::kTileMud, 0u);
        set_solid_l2_object(lvl, p, tmap::kLesson3bCausewayTileIds[i]);
    }

    // 3c: Stand-On pad (Mud approach + Mud Thief power-up facing unreachable island)
    set_terrain(lvl, tmap::kLesson3cApproachSpawn.x, tmap::kLesson3cApproachSpawn.y, tmap::kTileMud, 0u);
    set_terrain(lvl, tmap::kLesson3cPowerupTile.x, tmap::kLesson3cPowerupTile.y, tmap::kTileMud, 0u);
    set_solid_l2_object(lvl, tmap::kLesson3cPowerupTile, tmap::kTilePuThief);

    // Zone 3: NE Waterfront Combat Pier jutting East into deep-water lake
    fill_terrain(lvl, tmap::kZone3LakeRect, tmap::kTileWater, 0u);
    fill_terrain(lvl, tmap::kZone3PierRect, tmap::kTileGrass, 0u);

    // Zone 4: SW Demolition Yard — pre-placed Red enemy bomb (129, owner=1)
    {
        MapCell& c2 = lvl.layer2_interactive[cell_index(tmap::kLesson5DefuseTarget.x, tmap::kLesson5DefuseTarget.y)];
        c2.tile_index = tmap::kTileRedBomb;
        c2.flags = 0u;
        c2.properties = tmap::kEnemyTeam;
    }

    // Zone 5: South Ember Ridge — pre-lit Fire wall (134)
    set_solid_l2_object(lvl, tmap::kLesson6ExtinguishTarget, tmap::kTileFireWall);

    // Zone 6: SE Pond Island Rescue (8x8 pond with 3x3 surrounded island and 1-tile West bridge gap)
    fill_terrain(lvl, tmap::kZone6PondRect, tmap::kTileWater, 0u);
    fill_terrain(lvl, tmap::kZone6IslandRect, tmap::kTileGrass, 0u);

    // Zone 7: East Red Stronghold
    place_hill(lvl, tmap::kRedHillOrigin, 247u, true);

    // Advanced 3: Active Blue Anthill (9 rows South of Green) + mirrored Blue Block-2 Pretzel
    place_hill(lvl, tmap::kBlueHillOrigin, 246u, true);
    {
        FoodSchedule blue_pretzel{};
        blue_pretzel.x = static_cast<uint16_t>(tmap::kAdv3BlueFoodAnchor.x);
        blue_pretzel.y = static_cast<uint16_t>(tmap::kAdv3BlueFoodAnchor.y);
        blue_pretzel.initial_delay = tmap::kFoodUnits;
        blue_pretzel.respawn_interval = tmap::kFoodPointsPerUnit;
        blue_pretzel.variants = {
            FoodItemVariant{30u, tmap::kTileFoodPretzel1},
            FoodItemVariant{20u, tmap::kTileFoodPretzel2},
            FoodItemVariant{10u, tmap::kTileFoodPretzel3},
            FoodItemVariant{0u,  LVL_EMPTY_TILE},
        };
        lvl.food_schedules.push_back(std::move(blue_pretzel));
    }

    // Advanced 5: SW Islands Bomb-Jump Water Pond + 7x5 Food Island + Block-2 Pretzel
    fill_terrain(lvl, tmap::kAdv5WaterRect, tmap::kTileWater, 0u);
    fill_terrain(lvl, tmap::kAdv5IslandRect, tmap::kTileGrass, 0u);
    {
        FoodSchedule island_pretzel{};
        island_pretzel.x = static_cast<uint16_t>(tmap::kAdv5IslandFoodAnchor.x);
        island_pretzel.y = static_cast<uint16_t>(tmap::kAdv5IslandFoodAnchor.y);
        island_pretzel.initial_delay = tmap::kAdv5IslandFoodUnits;
        island_pretzel.respawn_interval = tmap::kFoodPointsPerUnit;
        island_pretzel.variants = {
            FoodItemVariant{20u, tmap::kTileFoodPretzel1},
            FoodItemVariant{12u, tmap::kTileFoodPretzel2},
            FoodItemVariant{6u,  tmap::kTileFoodPretzel3},
            FoodItemVariant{0u,  LVL_EMPTY_TILE},
        };
        lvl.food_schedules.push_back(std::move(island_pretzel));
    }

    // Advanced 6b: 2-tile-wide East-Bound Mud-Humping Chase Canal sealed West, North & South by water
    fill_terrain(lvl, tmap::kAdv6bNorthBorderRect, tmap::kTileWater, 0u);
    fill_terrain(lvl, tmap::kAdv6bSouthBorderRect, tmap::kTileWater, 0u);
    fill_terrain(lvl, tmap::kAdv6bWestCapRect, tmap::kTileWater, 0u);
    fill_terrain(lvl, tmap::kAdv6bMudLaneRect, tmap::kTileMud, 0u);

    // Walled Red & Blue anchor pens in NE corner (keep teams 1 & 2 alive permanently)
    for (int32_t y = tmap::kRedAnchorWallRect.y0; y <= tmap::kRedAnchorWallRect.y1; ++y) {
        for (int32_t x = tmap::kRedAnchorWallRect.x0; x <= tmap::kRedAnchorWallRect.x1; ++x) {
            if (x == tmap::kRedAnchorSpawn.x && y == tmap::kRedAnchorSpawn.y) continue;
            set_solid_l2_object(lvl, tmap::TilePos{x, y}, tmap::kTileRockSmall);
        }
    }
    for (int32_t y = tmap::kBlueAnchorWallRect.y0; y <= tmap::kBlueAnchorWallRect.y1; ++y) {
        for (int32_t x = tmap::kBlueAnchorWallRect.x0; x <= tmap::kBlueAnchorWallRect.x1; ++x) {
            if (x == tmap::kBlueAnchorSpawn.x && y == tmap::kBlueAnchorSpawn.y) continue;
            set_solid_l2_object(lvl, tmap::TilePos{x, y}, tmap::kTileRockSmall);
        }
    }

    // Inactive Black corner hill (L1 flags=0 so for_roster(0x07) leaves clean walkable grass)
    place_hill(lvl, tmap::kBlackHillOrigin, 245u, false);

    // Block 1 start markers (1 worker per team so check_map passes with zero warnings)
    add_start_spawn(lvl, 154u, 0u, tmap::kLesson1WorkerStart); // Green
    add_start_spawn(lvl, 155u, 1u, tmap::kRedAnchorSpawn);     // Red (walled anchor)
    add_start_spawn(lvl, 153u, 2u, tmap::kBlueAnchorSpawn);    // Blue (walled anchor)
    add_start_spawn(lvl, 152u, 3u, tmap::kBlackStartSpawn);    // Black (stripped by roster 0x07)

    // Rebuild canonical tile dictionary for every tile ID actually referenced.
    lvl.tile_dictionary = dictionary_of_used_tiles(lvl, tile_names);
    lvl.tile_type_count = static_cast<uint16_t>(lvl.tile_dictionary.size() - 1u);
    return lvl;
}

bool write_atomic(const fs::path& dest, const std::vector<uint8_t>& bytes, std::string& error) {
    std::error_code ec;
    if (dest.has_parent_path()) {
        fs::create_directories(dest.parent_path(), ec);
        if (ec) {
            error = "failed to create parent directory: " + ec.message();
            return false;
        }
    }
    const fs::path tmp = fs::path(dest.string() + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "failed to open temp file for writing: " + tmp.string();
            return false;
        }
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        out.flush();
        if (!out) {
            error = "failed writing bytes to temp file: " + tmp.string();
            return false;
        }
    }
    fs::rename(tmp, dest, ec);
    if (ec) {
        // Windows rename fails if destination already exists; replace cleanly.
        std::error_code rm_ec;
        fs::remove(dest, rm_ec);
        ec.clear();
        fs::rename(tmp, dest, ec);
        if (ec) {
            fs::remove(tmp, rm_ec);
            error = "failed to move temp file to destination: " + ec.message();
            return false;
        }
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::string out_path = tmap::kMapRelativePath;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--out" && i + 1 < argc) {
            out_path = argv[++i];
        } else if (arg == "--help" || arg == "-h") {
            std::cout << "usage: gen_tutorial_map [--out PATH]\n"
                      << "  Generates deterministic " << tmap::kMapRelativePath << " (" << tmap::kWidth << "x" << tmap::kHeight << " Classic v8).\n";
            return 0;
        } else {
            std::cerr << "gen_tutorial_map: unknown argument: " << arg << "\n";
            return 2;
        }
    }

    const std::string refusal = library_guard::write_refusal(out_path);
    if (!refusal.empty()) {
        std::cerr << "gen_tutorial_map: " << refusal << "\n";
        return 2;
    }

    const std::vector<std::string> tile_names = lvl_core::tile_names();
    if (tile_names.empty()) {
        std::cerr << "gen_tutorial_map: lvl_core::tile_names() is empty\n";
        return 1;
    }

    const LevelData built = build_tutorial_level(tile_names);
    const LevelWriteResult written = write_level(built, LevelLimits::for_new_maps());
    if (!written.ok) {
        std::cerr << "gen_tutorial_map: write_level refused level: " << written.error << "\n";
        return 1;
    }

    LevelData reloaded;
    LevelValidation read_val;
    if (!reloaded.load_from_memory(written.bytes.data(), written.bytes.size(), &read_val, LevelLimits::for_new_maps())) {
        std::cerr << "gen_tutorial_map: reload failed: " << read_val.describe() << "\n";
        return 1;
    }
    std::string diff;
    if (!same_level(built, reloaded, &diff)) {
        std::cerr << "gen_tutorial_map: round-trip mismatch: " << diff << "\n";
        return 1;
    }

    const OriginalSafeReport orig = check_original_safe(written.bytes.data(), written.bytes.size(), LevelLimits::for_new_maps());
    if (!orig.works_in_original_game() || !orig.fits_the_place() || !orig.issues.empty()) {
        std::cerr << "gen_tutorial_map: check_original_safe findings:\n" << orig.describe() << "\n";
        return 1;
    }

    const MapCheckReport ext = check_map(written.bytes.data(), written.bytes.size(), LevelLimits::for_extended_maps());
    if (!ext.works || !ext.fits_the_place || !ext.report.issues.empty()) {
        std::cerr << "gen_tutorial_map: check_map findings:\n" << ext.describe() << "\n";
        return 1;
    }

    std::string io_err;
    if (!write_atomic(fs::path(out_path), written.bytes, io_err)) {
        std::cerr << "gen_tutorial_map: " << io_err << "\n";
        return 2;
    }

    std::cout << "gen_tutorial_map: wrote " << written.bytes.size() << " bytes to " << out_path
              << " (" << tmap::kWidth << "x" << tmap::kHeight << ", v" << reloaded.version
              << ", " << ext.headline << ")\n";
    return 0;
}
