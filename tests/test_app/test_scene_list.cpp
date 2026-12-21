// Pure-C++ unit & integration tests for SceneLevelCache and SceneList (ZERO SDL / GL includes).
// Verifies:
//   1. Single-source-of-truth Fog-of-War gating for every fog-gated entity class (ants, burn overlays, bombs,
//      fire walls, lunchboxes, power-ups, food anchors/bodies, flower droppers, fog-gated VisualEffects,
//      selection markers, health marks) plus always-visible classes (own/allied ants, bridges, non-fog effects).
//   2. OthersView compatibility (predicted own ants + confirmed enemy/ally ants + confirmed fog, zero view_glide).
//   3. All 540-map quirks (dotted-dictionary forced tiles resolved strictly by numeric ID, 477 anchor mismatches,
//      Block-1 junk filter via is_plant_object_tile, Block-2 non-food fallback, Layer-1 non-ground IDs 302/410).
//   4. Small 20x20 maps and synthetic Extended (version 9) 512x512, 1024x256, and 2048x2048 maps with int16_t
//      relative anchors beyond 255 under fog.
//   5. UnitState::PoweringUp / getpow CHD 55 emission and continuous sub-tick clip timing (with and without archive).

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "ants_app/others_view.hpp"
#include "ants_app/visual_fog_memory.hpp"
#include "ants_app/hat_markers.hpp"
#include "ants_app/scene_list.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/grid.hpp"
#include "ants_sim/movement_tables.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"

using namespace ants;
using namespace ants::app;

namespace {

int g_checks = 0;
int g_failures = 0;
const char* g_group = "";

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "  FAIL [%s]: %s\n", g_group, what.c_str());
    }
}

void group(const char* name, const char* desc) {
    g_group = name;
    std::printf("[%s] %s\n", name, desc);
}

uint16_t pack_v8_anchor(uint32_t row, uint32_t col) noexcept {
    return static_cast<uint16_t>((row & 0xFFu) | ((col & 0xFFu) << 8));
}

uint16_t pack_v9_rel_anchor(int32_t drow, int32_t dcol) noexcept {
    const uint8_t lo = static_cast<uint8_t>(static_cast<int8_t>(drow));
    const uint8_t hi = static_cast<uint8_t>(static_cast<int8_t>(dcol));
    return static_cast<uint16_t>(lo | (static_cast<uint16_t>(hi) << 8));
}

assets::LevelData make_blank_level(uint32_t w, uint32_t h, bool extended = false) {
    assets::LevelData lvl;
    lvl.version = extended ? assets::LVL_EXTENDED_VERSION : assets::LVL_EXPECTED_VERSION;
    lvl.rules = extended ? assets::LVL_RULES_LONG_ORDERS : assets::LVL_RULES_ORIGINAL;
    lvl.game_mode = assets::LVL_GAME_MODE_STANDARD;
    lvl.default_minutes = 6;
    lvl.description = extended ? "Extended test map" : "Classic test map";
    lvl.tile_type_count = 500;
    lvl.tile_dictionary.assign(500, ".");
    lvl.tile_dictionary[1] = "grass1";
    lvl.tile_dictionary[302] = "smlrock1";
    lvl.tile_dictionary[356] = "lunchbox";
    lvl.tile_dictionary[404] = "clover1";
    lvl.tile_dictionary[410] = "flower1a";
    lvl.tile_dictionary[421] = "flower1";
    lvl.width.val = w;
    lvl.height.val = h;
    lvl.layer1_terrain.assign(static_cast<size_t>(w) * static_cast<size_t>(h), assets::MapCell{1u, 0u, 0u});
    lvl.layer2_interactive.assign(static_cast<size_t>(w) * static_cast<size_t>(h),
                                  assets::MapCell{assets::LVL_EMPTY_TILE, 0u, 0u});
    lvl.boundary_param = 5;
    return lvl;
}

void place_hill(assets::LevelData& lvl, uint32_t bx, uint32_t by, uint16_t hill_tile_id, uint16_t start_id,
                uint8_t team_id) {
    for (uint32_t dy = 0; dy < 4; ++dy) {
        for (uint32_t dx = 0; dx < 4; ++dx) {
            const uint32_t x = bx + dx;
            const uint32_t y = by + dy;
            auto& c2 = lvl.layer2_interactive[static_cast<size_t>(y) * lvl.width + x];
            c2.tile_index = hill_tile_id;
            c2.flags = (dx == 1 && dy == 1) ? 1u : 0u;
            c2.properties = lvl.is_extended()
                ? pack_v9_rel_anchor(static_cast<int32_t>(by + 1) - static_cast<int32_t>(y),
                                     static_cast<int32_t>(bx + 1) - static_cast<int32_t>(x))
                : pack_v8_anchor(by + 1, bx + 1);
        }
    }
    lvl.anthill_spawns.push_back(assets::AnthillSpawn{start_id, static_cast<uint16_t>(by + 2),
                                                      static_cast<uint16_t>(bx + 2), team_id, 0u});
}

void reveal_cell(sim::WorldState& world, int32_t x, int32_t y, uint8_t value = 1u) {
    if (x < 0 || y < 0 || static_cast<uint32_t>(x) >= world.width || static_cast<uint32_t>(y) >= world.height) return;
    world.fog_revealed[static_cast<size_t>(y) * world.width + static_cast<size_t>(x)] = value;
}

bool has_ant(const SceneList& sc, uint32_t id) {
    return std::any_of(sc.ants.begin(), sc.ants.end(), [&](const SceneAnt& a) { return a.id == id; });
}

bool has_burn(const SceneList& sc, uint32_t ant_id) {
    return std::any_of(sc.burn_overlays.begin(), sc.burn_overlays.end(),
                       [&](const SceneBurnOverlay& b) { return b.ant_id == ant_id; });
}

bool has_selection_marker(const SceneList& sc, uint32_t ant_id) {
    return std::any_of(sc.selection_markers.begin(), sc.selection_markers.end(),
                       [&](const SceneSelectionMarker& m) { return m.ant_id == ant_id; });
}

bool has_health_mark(const SceneList& sc, uint32_t ant_id) {
    return std::any_of(sc.health_marks.begin(), sc.health_marks.end(),
                       [&](const SceneHealthMark& h) { return h.ant_id == ant_id; });
}

bool has_structure_at(const SceneList& sc, SceneStructureKind kind, int32_t col, int32_t row) {
    return std::any_of(sc.structures.begin(), sc.structures.end(), [&](const SceneStructure& st) {
        return st.kind == kind && st.anchor_col == col && st.anchor_row == row;
    });
}

// ============================================================================
// 1. Complete Fog-of-War gating (single source of truth)
// ============================================================================
void test_fog_gating() {
    group("fog-gating", "every fog-gated entity class is excluded when unexplored and emitted once revealed");

    assets::LevelData lvl = make_blank_level(32, 32, false);
    // Multi-cell food object anchored at (14, 14) with body cell at (15, 14)
    constexpr uint16_t kFoodTile = 266; // cake / food tile with kTileFlagFood
    lvl.tile_dictionary[kFoodTile] = "cake1";
    lvl.food_schedules.push_back(assets::FoodSchedule{14u, 14u, 4u, 10u, {{4u, kFoodTile}}});

    sim::Grid grid;
    check(grid.init_from_level(lvl), "grid init for fog test");
    // Ensure food body cell at (15, 14) points to anchor (14, 14)
    {
        auto& anchor = grid.get_cell_mut(14, 14);
        anchor.interactive_id = kFoodTile;
        anchor.is_food = true;
        anchor.anchor_x = 14;
        anchor.anchor_y = 14;
        auto& body = grid.get_cell_mut(15, 14);
        body.interactive_id = kFoodTile;
        body.is_food = true;
        body.anchor_x = 14;
        body.anchor_y = 14;
    }

    // Place all 4 team bombs, fire wall, lunchbox, all 5 power-ups, and a bridge
    const uint16_t bomb_ids[4] = {sim::BOMB_GREEN, sim::BOMB_RED, sim::BOMB_BLUE, sim::BOMB_BLACK};
    for (int i = 0; i < 4; ++i) {
        grid.get_cell_mut(static_cast<uint32_t>(4 + i), 4u).interactive_id = bomb_ids[i];
    }
    grid.get_cell_mut(10, 4).interactive_id = sim::TILE_FIREWALL;
    grid.get_cell_mut(11, 4).interactive_id = sim::TILE_LUNCHBOX;
    for (uint8_t pu = 1; pu <= 5; ++pu) {
        auto& c = grid.get_cell_mut(static_cast<uint32_t>(3 + pu), 6u);
        c.interactive_id = static_cast<uint16_t>(61u + pu);
        c.is_powerup = true;
        c.powerup_type = pu;
    }
    grid.get_cell_mut(12, 4).interactive_id = sim::TILE_BRIDGE1;

    const SceneLevelCache cache = SceneLevelCache::build(lvl, nullptr);

    sim::WorldState world;
    world.width = 32;
    world.height = 32;
    world.fog_of_war_enabled = true;
    world.fog_revealed.assign(32u * 32u, 0u);
    world.player_alliances.fill(255);
    world.player_alliances[0] = 2; // viewer 0 allied with player 2
    world.player_alliances[2] = 0;

    auto make_ant = [](uint32_t id, uint8_t player, int32_t tx, int32_t ty, int32_t burn_ms = -1) {
        sim::AntSnapshot a;
        a.id = id;
        a.player_id = player;
        a.type = sim::AntType::Worker;
        a.raw_type = sim::AntType::Worker;
        a.tile_x = tx;
        a.tile_y = ty;
        a.px = tx * 32 + 16;
        a.py = ty * 32 + 16;
        a.hp = 6; // hurt, so health mark triggers if visible
        a.max_hp = 10;
        a.burn_elapsed_ms = burn_ms;
        return a;
    };

    // Ants on unexplored tiles:
    //   101: own ant (player 0) -> ALWAYS visible
    //   102: allied ant (player 2) -> ALWAYS visible
    //   103: enemy ant (player 1) -> HIDDEN in fog
    //   104: burning enemy ant (player 3, burn_elapsed_ms=80) -> BOTH ant and burn overlay HIDDEN in fog
    world.ants = {
        make_ant(101, 0, 2, 2, -1),
        make_ant(102, 2, 3, 2, -1),
        make_ant(103, 1, 20, 20, -1),
        make_ant(104, 3, 21, 20, 80),
    };

    // Flower droppers (0..4) at unexplored tiles (4..8, 10)
    for (uint8_t k = 0; k < 5; ++k) {
        sim::FlowerDropperSnapshot fd;
        fd.x = 4 + k;
        fd.y = 9;
        fd.drop_x = 4 + k;
        fd.drop_y = 10;
        fd.powerup_type = k;
        fd.is_dropping = true;
        fd.drop_elapsed_ms = 100;
        world.flower_droppers.push_back(fd);
    }

    // Two visual effects on unexplored tile (22, 22): one fog-gated, one not
    sim::VisualEffect eff_gated;
    eff_gated.anim_name = "bombex";
    eff_gated.px = 22 * 32 + 16;
    eff_gated.py = 22 * 32 + 16;
    eff_gated.duration_ms = 500;
    eff_gated.fog_gated = true;
    world.effects.push_back(eff_gated);

    sim::VisualEffect eff_global = eff_gated;
    eff_global.anim_name = "poof";
    eff_global.fog_gated = false;
    world.effects.push_back(eff_global);

    std::vector<uint32_t> selected = {101, 102, 103, 104};
    SceneSelectionClocks clocks;
    SceneInputs in;
    in.cull_enabled = false;
    in.viewer_team_id = 0;
    in.overlay_now_ms = 1000;
    in.selected_unit_ids = &selected;
    in.selection_clocks = &clocks;
    in.health_setting = health::Setting{health::When::All, health::Style::Bar};

    SceneList sc;
    scene_list::build(world, grid, cache, in, sc);

    // Ants & derived overlays/health marks
    check(has_ant(sc, 101), "own ant drawn on unexplored tile");
    check(has_ant(sc, 102), "allied ant drawn on unexplored tile");
    check(!has_ant(sc, 103), "enemy ant excluded under fog");
    check(!has_ant(sc, 104), "burning enemy ant excluded under fog");
    check(!has_burn(sc, 104), "burn overlay excluded under fog");
    check(has_selection_marker(sc, 101) && has_selection_marker(sc, 102), "own/ally selection markers emitted");
    check(!has_selection_marker(sc, 103) && !has_selection_marker(sc, 104), "enemy selection markers excluded under fog");
    check(has_health_mark(sc, 101) && has_health_mark(sc, 102), "own/ally health marks emitted");
    check(!has_health_mark(sc, 103) && !has_health_mark(sc, 104), "enemy health marks excluded under fog");

    // Structures: bombs, fire, lunchbox, power-ups, food hidden; bridge visible
    for (int i = 0; i < 4; ++i) {
        check(!has_structure_at(sc, SceneStructureKind::Bomb, 4 + i, 4), "bomb hidden under fog");
    }
    check(!has_structure_at(sc, SceneStructureKind::FireWall, 10, 4), "fire wall hidden under fog");
    check(!has_structure_at(sc, SceneStructureKind::Lunchbox, 11, 4), "lunchbox hidden under fog");
    for (int pu = 1; pu <= 5; ++pu) {
        check(!has_structure_at(sc, SceneStructureKind::PowerUp, 3 + pu, 6), "power-up hidden under fog");
    }
    check(!has_structure_at(sc, SceneStructureKind::Food, 14, 14), "food hidden when anchor and body unexplored");
    check(has_structure_at(sc, SceneStructureKind::Bridge, 12, 4), "bridge stays visible under fog");

    // Flower droppers & fog-gated effects
    check(sc.flower_droppers.empty(), "all 5 flower droppers excluded under fog");
    check(sc.effects.size() == 1u && sc.effects[0].anim_name == "poof",
          "fog-gated effect excluded while non-fog-gated effect stays visible");

    // Fog dither check: all tiles fogged -> interior tile (5, 5) has sprite_id 352 (dither0.bmp)
    check(sc.fog_tiles.size() == 32u * 32u, "all 1024 tiles fogged");
    auto it_fog = std::find_if(sc.fog_tiles.begin(), sc.fog_tiles.end(),
                               [](const SceneFogTile& f) { return f.col == 5 && f.row == 5; });
    check(it_fog != sc.fog_tiles.end() && it_fog->sprite_id == 352u && it_fog->neighbor_fog_mask == 0x0Fu,
          "interior fog tile gets authentic dither0.bmp (352)");

    // Reveal ONLY food body cell (15, 14) while anchor (14, 14) remains unexplored
    reveal_cell(world, 15, 14);
    scene_list::build(world, grid, cache, in, sc);
    auto it_food = std::find_if(sc.structures.begin(), sc.structures.end(), [](const SceneStructure& s) {
        return s.kind == SceneStructureKind::Food && s.anchor_col == 14 && s.anchor_row == 14;
    });
    check(it_food != sc.structures.end() && it_food->from_body_cell,
          "food emitted via explored body cell when anchor is unexplored");

    // Reveal all tiles -> every gated class now appears
    std::fill(world.fog_revealed.begin(), world.fog_revealed.end(), uint8_t{1});
    // Leave one isolated fog tile at (29, 29) to verify dither13.bmp (365)
    reveal_cell(world, 29, 29, 0u);
    scene_list::build(world, grid, cache, in, sc);

    check(has_ant(sc, 103) && has_ant(sc, 104), "enemy ants emitted once revealed");
    check(has_burn(sc, 104), "burn overlay emitted once revealed");
    check(has_selection_marker(sc, 103) && has_selection_marker(sc, 104), "enemy selection markers emitted once revealed");
    check(has_health_mark(sc, 103) && has_health_mark(sc, 104), "enemy health marks emitted once revealed");
    for (int i = 0; i < 4; ++i) {
        check(has_structure_at(sc, SceneStructureKind::Bomb, 4 + i, 4), "bomb emitted once revealed");
    }
    check(has_structure_at(sc, SceneStructureKind::FireWall, 10, 4), "fire wall emitted once revealed");
    check(has_structure_at(sc, SceneStructureKind::Lunchbox, 11, 4), "lunchbox emitted once revealed");
    for (int pu = 1; pu <= 5; ++pu) {
        check(has_structure_at(sc, SceneStructureKind::PowerUp, 3 + pu, 6), "power-up emitted once revealed");
    }
    check(has_structure_at(sc, SceneStructureKind::Food, 14, 14), "food emitted from anchor once revealed");
    check(sc.flower_droppers.size() == 5u, "all 5 flower droppers emitted once revealed");
    check(sc.effects.size() == 2u, "both fog-gated and non-fog-gated effects emitted once revealed");
    check(sc.fog_tiles.size() == 1u && sc.fog_tiles[0].sprite_id == 365u && sc.fog_tiles[0].neighbor_fog_mask == 0u,
          "isolated fog tile gets authentic dither13.bmp (365)");
}

// ============================================================================
// 2. OthersView compatibility (const world state, zero view_glide)
// ============================================================================
void test_others_view_compatibility() {
    group("others-view", "scene_list::build consumes OthersView directly with zero mutation and confirmed fog");

    assets::LevelData lvl = make_blank_level(16, 16, false);
    sim::Grid grid;
    check(grid.init_from_level(lvl), "grid init");
    const SceneLevelCache cache = SceneLevelCache::build(lvl, nullptr);

    auto ant = [](uint32_t id, uint8_t team, int32_t px, int32_t py) {
        sim::AntSnapshot a;
        a.id = id;
        a.player_id = team;
        a.px = px;
        a.py = py;
        a.tile_x = px / 32;
        a.tile_y = py / 32;
        return a;
    };

    sim::WorldState shown, confirmed;
    for (sim::WorldState* w : {&shown, &confirmed}) {
        w->width = 16;
        w->height = 16;
        w->player_alliances.fill(255);
        w->fog_of_war_enabled = true;
        w->fog_revealed.assign(256u, 0u);
    }
    // Shown reveals tile (8, 8) early, confirmed does NOT; confirmed reveals (5, 5)
    reveal_cell(shown, 8, 8, 1u);
    reveal_cell(confirmed, 5, 5, 1u);

    shown.ants = {ant(1, 0, 120, 120), ant(2, 1, 5 * 32 + 24, 5 * 32 + 16), ant(3, 1, 8 * 32 + 16, 8 * 32 + 16)};
    confirmed.ants = {ant(1, 0, 96, 120), ant(2, 1, 5 * 32 + 12, 5 * 32 + 16), ant(3, 1, 8 * 32 + 16, 8 * 32 + 16)};

    OthersView ov;
    const sim::WorldState& composed = ov.compose(shown, confirmed, 0u, OthersView::Stamp{10, 8, 0, 0, 1});

    SceneInputs in;
    in.cull_enabled = false;
    in.viewer_team_id = 0;
    SceneList sc;
    scene_list::build(composed, grid, cache, in, sc);

    check(sc.ants.size() == 2u, "own ant + confirmed revealed enemy emitted; unconfirmed enemy gated by confirmed fog");
    auto find_sa = [&](uint32_t id) -> const SceneAnt* {
        for (const auto& sa : sc.ants) {
            if (sa.id == id) return &sa;
        }
        return nullptr;
    };
    const SceneAnt* own = find_sa(1);
    const SceneAnt* enemy_vis = find_sa(2);
    const SceneAnt* enemy_hid = find_sa(3);
    check(own != nullptr && own->px == 120, "own ant takes predicted shown position");
    check(enemy_vis != nullptr && enemy_vis->px == 5 * 32 + 12, "enemy ant takes confirmed position");
    check(enemy_hid == nullptr, "enemy ant hidden when unrevealed in confirmed fog");
}

// ============================================================================
// 3. All 540-map quirks
// ============================================================================
void test_edge_culling() {
    group("edge-culling", "Issue #244: preserve Classic bounds and retain offscreen 3D casters");
    auto lvl = make_blank_level(80, 80);
    lvl.tile_type_count = 1325;
    lvl.tile_dictionary.resize(1325u, ".");
    lvl.tile_dictionary[1324] = "grassmed1";
    lvl.layer2_interactive[24u * lvl.width + 24u] = assets::MapCell{1324u, 1u, pack_v8_anchor(24u, 24u)};
    lvl.layer2_interactive[24u * lvl.width + 9u] = assets::MapCell{1324u, 1u, pack_v8_anchor(24u, 9u)};
    lvl.anthill_spawns.push_back(assets::AnthillSpawn{404u, 22u, 22u, 255u, 0u});
    sim::Grid grid;
    check(grid.init_from_level(lvl), "edge fixture grid");
    sim::WorldState world;
    world.width = world.height = 80u;
    world.fog_of_war_enabled = false;
    auto cache = SceneLevelCache::build(lvl, nullptr);
    check(cache.object_list_sprites.size() == 1u, "one clover in cache");
    if (cache.object_list_sprites.empty()) return;
    // Exercise the archive-backed rectangle path, avoiding the five-tile fallback.
    assets::AssetArchive archive;
    cache.object_list_sprites.front().bounds = AnimBounds{true, -16, -16, 16, 16};
    SceneInputs in;
    in.archive = &archive;
    in.include_overlays = false;
    SceneList sc;
    constexpr int32_t tile = kSceneTileSize;
    const auto verify = [&](int32_t x, int32_t y, int32_t w, int32_t h, bool expected) {
        in.cam_x = x;
        in.cam_y = y;
        in.view_w = w * tile;
        in.view_h = h * tile;
        scene_list::build(world, grid, cache, in, sc);
        check(has_structure_at(sc, SceneStructureKind::StaticObject, 24, 24) == expected, "hedge at viewport edge");
        check((!sc.plants.empty()) == expected, "clover at viewport edge");
    };
    check(in.cull_margin_tiles == 0, "Classic uses original bounds");
    verify(0, 0, 19, 32, false);
    verify(0, 0, 23, 32, true);
    in.cull_margin_tiles = kScene3DCullMarginTiles;
    verify(0, 0, 19, 32, true);
    verify(-tile - 1, -7, 18, 48, true);  // Portrait, east edge
    verify(-7, -tile - 1, 64, 18, true);  // Zoomed out, south edge
    verify(28 * tile, 28 * tile, 48, 48, true);  // Northwest corner
    verify(0, 0, 14, 32, false);
    verify(-tile - 1, 0, 1, 32, false);
    check(!has_structure_at(sc, SceneStructureKind::StaticObject, 9, 24), "right edge at -1px floors to tile -1");
}

void test_540_map_quirks() {
    group("quirks-540", "dotted forced tiles, 477 anchor mismatches, Block-1 junk, Block-2 non-food fallback, Layer-1 302/410");

    assets::LevelData lvl = make_blank_level(32, 32, false);
    // Deliberately dot or mislabel ALL forced tile IDs in tile_dictionary
    lvl.tile_dictionary[34] = ".";
    lvl.tile_dictionary[62] = ".";
    lvl.tile_dictionary[64] = ".";
    lvl.tile_dictionary[129] = "not_a_bomb";
    lvl.tile_dictionary[134] = ".";
    lvl.tile_dictionary[154] = "fake_start";
    lvl.tile_dictionary[245] = ".";
    lvl.tile_dictionary[246] = ".";
    lvl.tile_dictionary[247] = ".";
    lvl.tile_dictionary[248] = "bogus_hill";
    lvl.tile_dictionary[356] = ".";
    lvl.tile_dictionary[404] = ".";
    lvl.tile_dictionary[410] = ".";
    lvl.tile_dictionary[421] = ".";

    // Layer-1 non-ground IDs: 302 (smlrock1, named) at (2, 2) and 410 (flower1a, dotted) at (3, 2)
    lvl.layer1_terrain[2u * lvl.width + 2u].tile_index = 302u;
    lvl.layer1_terrain[2u * lvl.width + 3u].tile_index = 410u;

    // Dotted hills resolved strictly by numeric ID
    place_hill(lvl, 2, 20, 248u, 154u, 0u);  // green hill
    place_hill(lvl, 22, 20, 245u, 152u, 3u); // black hill

    // Anchor mismatch guard (the 477 map anchor mismatches):
    // Static object A anchored at (10, 10) with flags=1, but its properties falsely name (14, 10) (object B).
    lvl.layer2_interactive[10u * lvl.width + 10u] = assets::MapCell{302u, 1u, pack_v8_anchor(10u, 14u)};
    lvl.layer2_interactive[10u * lvl.width + 14u] = assets::MapCell{302u, 1u, pack_v8_anchor(10u, 14u)};

    // Block-1 junk records (team_id=255) mixed with valid plants (404 clover1, 410 flower1a, 421 flower1)
    const uint16_t junk_ids[] = {0u, 63u, 66u, 148u, 151u, 296u};
    for (size_t i = 0; i < sizeof(junk_ids) / sizeof(junk_ids[0]); ++i) {
        lvl.anthill_spawns.push_back(assets::AnthillSpawn{junk_ids[i], 5u, static_cast<uint16_t>(5u + i), 255u, 0u});
    }
    lvl.anthill_spawns.push_back(assets::AnthillSpawn{404u, 6u, 6u, 255u, 0u});
    lvl.anthill_spawns.push_back(assets::AnthillSpawn{410u, 7u, 6u, 255u, 0u});
    lvl.anthill_spawns.push_back(assets::AnthillSpawn{421u, 8u, 6u, 255u, 0u});

    // Block-2 non-food fallback:
    //   (18, 10): Block-2 schedule whose stage tile is rock 302 (not kTileFlagFood)
    //   (20, 10): Block-2 schedule whose stage tile is power-up 62 (kTileFlagPowerUp, not kTileFlagFood)
    lvl.food_schedules.push_back(assets::FoodSchedule{10u, 18u, 1u, 0u, {{1u, 302u}}});
    lvl.food_schedules.push_back(assets::FoodSchedule{10u, 20u, 1u, 0u, {{1u, 62u}}});

    // Dotted runtime tiles on Layer 2: bomb 129, firewall 134, bridge 34, lunchbox 356, powerup 64
    lvl.layer2_interactive[12u * lvl.width + 4u] = assets::MapCell{129u, 1u, 1u};
    lvl.layer2_interactive[12u * lvl.width + 5u] = assets::MapCell{134u, 1u, pack_v8_anchor(12u, 5u)};
    lvl.layer2_interactive[12u * lvl.width + 6u] = assets::MapCell{34u, 1u, pack_v8_anchor(12u, 6u)};
    lvl.layer2_interactive[12u * lvl.width + 7u] = assets::MapCell{356u, 1u, pack_v8_anchor(12u, 7u)};
    lvl.layer2_interactive[12u * lvl.width + 8u] = assets::MapCell{64u, 1u, pack_v8_anchor(12u, 8u)};

    const SceneLevelCache cache = SceneLevelCache::build(lvl, nullptr);
    check(cache.valid, "SceneLevelCache valid");
    check(cache.has_anthill_bases, "dotted hills detected strictly by numeric ID");
    check(cache.hill_anchor_cell[0] == SceneCellCoord{3, 21}, "green hill anchor (3, 21)");
    check(cache.hill_anchor_cell[3] == SceneCellCoord{23, 21}, "black hill anchor (23, 21)");
    check(cache.layer1_anim_id(302u) == 302, "Layer-1 non-ground ID 302 resolves");
    check(cache.layer1_anim_id(410u) == 410, "Layer-1 dotted forced ID 410 resolves strictly by ID");
    check(cache.tile_anim_id[154] == -1, "start marker 154 excluded from tile_anim_id");
    check(cache.object_list_sprites.size() == 3u, "Block-1 junk records dropped; 3 valid plants kept");

    sim::Grid grid;
    check(grid.init_from_level(lvl), "grid init for 540-map quirks");
    // Verify Grid treated Block-2 rock 302 at (18, 10) as non-food (is_food == false)
    check(!grid.get_cell(18, 10).has_food() && grid.get_cell(18, 10).interactive_id == 302u,
          "Block-2 rock 302 has is_food=false and interactive_id=302");

    sim::WorldState world;
    world.width = 32;
    world.height = 32;
    world.fog_of_war_enabled = true;
    world.fog_revealed.assign(32u * 32u, 0u);
    world.player_alliances.fill(255);
    // Reveal (10, 10) (the mismatched anchor) while leaving (14, 10) (object B) unexplored
    reveal_cell(world, 10, 10, 1u);
    // Reveal runtime tiles at row 12 and Block-2 rock at (18, 10), keep Block-2 powerup (20, 10) unexplored
    for (int32_t c = 4; c <= 8; ++c) reveal_cell(world, c, 12, 1u);
    reveal_cell(world, 18, 10, 1u);

    SceneInputs in;
    in.cull_enabled = false;
    SceneList sc;
    scene_list::build(world, grid, cache, in, sc);

    // Check Layer-1 terrain entries for (2, 2) and (3, 2)
    auto find_terrain = [&](int32_t c, int32_t r) -> const SceneTerrainTile* {
        for (const auto& t : sc.terrain) {
            if (t.col == c && t.row == r) return &t;
        }
        return nullptr;
    };
    const SceneTerrainTile* t302 = find_terrain(2, 2);
    const SceneTerrainTile* t410 = find_terrain(3, 2);
    check(t302 != nullptr && t302->anim_id == 302, "Layer-1 tile 302 emitted with anim_id 302");
    check(t410 != nullptr && t410->anim_id == 410, "Layer-1 dotted tile 410 emitted with anim_id 410");

    // Anchor mismatch: object B at (14, 10) must NOT be spuriously emitted via from_body_cell from (10, 10)
    bool bogus_from_body = std::any_of(sc.structures.begin(), sc.structures.end(), [](const SceneStructure& s) {
        return s.anchor_col == 14 && s.anchor_row == 10 && s.from_body_cell;
    });
    check(!bogus_from_body, "477 anchor mismatch guard prevents anchor cell from triggering body-cell redraw");

    // Dotted runtime items resolved strictly by numeric ID
    check(has_structure_at(sc, SceneStructureKind::Bomb, 4, 12), "dotted bomb 129 emitted");
    check(has_structure_at(sc, SceneStructureKind::FireWall, 5, 12), "dotted firewall 134 emitted");
    check(has_structure_at(sc, SceneStructureKind::Bridge, 6, 12), "dotted bridge 34 emitted");
    check(has_structure_at(sc, SceneStructureKind::Lunchbox, 7, 12), "dotted lunchbox 356 emitted");
    check(has_structure_at(sc, SceneStructureKind::PowerUp, 8, 12), "dotted powerup 64 emitted");

    // Block-2 non-food fallback
    auto it_b2_rock = std::find_if(sc.structures.begin(), sc.structures.end(), [](const SceneStructure& s) {
        return s.anchor_col == 18 && s.anchor_row == 10 && s.kind == SceneStructureKind::StaticObject && s.anim_id == 302;
    });
    check(it_b2_rock != sc.structures.end(), "Block-2 non-food rock 302 emitted via fallback");
    check(!has_structure_at(sc, SceneStructureKind::PowerUp, 20, 10),
          "Block-2 powerup fallback tile 62 gated by fog when unexplored");

    // Reveal (20, 10) -> Block-2 powerup tile 62 now emitted
    reveal_cell(world, 20, 10, 1u);
    scene_list::build(world, grid, cache, in, sc);
    check(has_structure_at(sc, SceneStructureKind::PowerUp, 20, 10),
          "Block-2 powerup fallback tile 62 emitted once revealed");

    // Clear Block-2 rock at (18, 10) -> gone
    grid.get_cell_mut(18, 10).interactive_id = sim::TILE_EMPTY;
    scene_list::build(world, grid, cache, in, sc);
    check(!has_structure_at(sc, SceneStructureKind::StaticObject, 18, 10), "cleared Block-2 object no longer emitted");
}

// ============================================================================
// 4. Small 20x20 map & Extended 512x512, 1024x256, 2048x2048 maps
// ============================================================================
void test_small_and_extended_maps() {
    group("small-and-extended", "20x20 small map and synthetic 512x512, 1024x256, 2048x2048 Extended maps with int16_t anchors");

    // 4a. Small 20x20 map
    {
        assets::LevelData lvl = make_blank_level(20, 20, false);
        place_hill(lvl, 2, 2, 248u, 154u, 0u);
        place_hill(lvl, 14, 14, 247u, 155u, 1u);
        sim::Grid grid;
        check(grid.init_from_level(lvl), "20x20 grid init");
        const SceneLevelCache cache = SceneLevelCache::build(lvl, nullptr);
        sim::WorldState world;
        world.width = 20;
        world.height = 20;
        world.player_alliances.fill(255);
        SceneInputs in;
        in.cull_enabled = false;
        SceneList sc;
        scene_list::build(world, grid, cache, in, sc);
        check(sc.terrain.size() == 400u, "20x20 emits all 400 terrain tiles");
        check(has_structure_at(sc, SceneStructureKind::Anthill, 3, 3), "20x20 green hill anchor emitted");
        check(has_structure_at(sc, SceneStructureKind::Anthill, 15, 15), "20x20 red hill anchor emitted");
    }

    // 4b. Synthetic Extended maps (512x512, 1024x256, and 2048x2048 ceiling) with anchors > 255
    struct ExtCase {
        const char* label;
        uint32_t w;
        uint32_t h;
        uint32_t ax;
        uint32_t ay;
    };
    const ExtCase cases[] = {
        {"512x512", 512u, 512u, 500u, 498u},
        {"1024x256", 1024u, 256u, 1018u, 250u},
        {"2048x2048", 2048u, 2048u, 2040u, 2040u},
    };

    for (const auto& tc : cases) {
        assets::LevelData lvl = make_blank_level(tc.w, tc.h, true);
        // Place a 2x1 static rock object anchored at (ax, ay) with body cell at (ax + 1, ay) using v9 relative anchor (-1 col, 0 row)
        lvl.layer2_interactive[static_cast<size_t>(tc.ay) * tc.w + tc.ax] =
            assets::MapCell{302u, 1u, pack_v9_rel_anchor(0, 0)};
        lvl.layer2_interactive[static_cast<size_t>(tc.ay) * tc.w + (tc.ax + 1u)] =
            assets::MapCell{302u, 0u, pack_v9_rel_anchor(0, -1)};

        sim::Grid grid;
        check(grid.init_from_level(lvl), std::string(tc.label) + " grid init");
        const auto& body_cell = grid.get_cell(tc.ax + 1u, tc.ay);
        check(body_cell.anchor_x == static_cast<int16_t>(tc.ax) && body_cell.anchor_y == static_cast<int16_t>(tc.ay),
              std::string(tc.label) + " decodes int16_t relative anchor > 255 without 8-bit truncation");

        const SceneLevelCache cache = SceneLevelCache::build(lvl, nullptr);
        check(cache.is_extended && cache.width == tc.w && cache.height == tc.h,
              std::string(tc.label) + " SceneLevelCache preserves extended dimensions");

        sim::WorldState world;
        world.width = tc.w;
        world.height = tc.h;
        world.fog_of_war_enabled = true;
        world.fog_revealed.assign(static_cast<size_t>(tc.w) * static_cast<size_t>(tc.h), 0u);
        world.player_alliances.fill(255);
        // Reveal ONLY the body cell (ax + 1, ay) while anchor (ax, ay) is hidden
        reveal_cell(world, static_cast<int32_t>(tc.ax + 1u), static_cast<int32_t>(tc.ay), 1u);

        SceneInputs in;
        in.cull_enabled = true;
        in.cam_x = static_cast<int32_t>(tc.ax) * 32 - 128;
        in.cam_y = static_cast<int32_t>(tc.ay) * 32 - 128;
        in.view_w = 442;
        in.view_h = 440;
        SceneList sc;
        scene_list::build(world, grid, cache, in, sc);

        auto it_ext = std::find_if(sc.structures.begin(), sc.structures.end(), [&](const SceneStructure& s) {
            return s.kind == SceneStructureKind::StaticObject && s.anchor_col == static_cast<int32_t>(tc.ax) &&
                   s.anchor_row == static_cast<int32_t>(tc.ay) && s.from_body_cell;
        });
        check(it_ext != sc.structures.end(),
              std::string(tc.label) + " emits extended static object from explored body cell at >255 anchor");
    }
}

// ============================================================================
// 5. UnitState::PoweringUp / getpow CHD 55 & continuous sub-tick clip timing
// ============================================================================
void test_getpow_and_subtick_timing() {
    group("ant-clips-getpow", "getpow CHD 55 emission via real sim pickup, continuous sub-tick timing, and ant flags");

    assets::AssetArchive archive;
    const bool has_archive = archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin");
    check(has_archive, "load Original-Ants/ants.chd");
    if (has_archive) {
        check(archive.get_animation(kGetPowClipId).name == "getpow", "CHD 55 is getpow");
    }

    // Real simulation pickup -> enters UnitState::PoweringUp with loco_clip == 55
    sim::SimulationEngine sim;
    sim.init_test_world(32, 32, 7, 600000);
    sim.grid_mut().get_cell_mut(12, 10).interactive_id = sim::PU_BOMBER;
    sim.grid_mut().get_cell_mut(12, 10).is_powerup = true;
    sim.grid_mut().get_cell_mut(12, 10).powerup_type = 1; // Bomber
    const uint32_t ant_id = sim.spawn_unit(0, sim::AntType::Worker, sim::TileCoord{10, 10});
    sim.tick();

    sim::Command cmd;
    cmd.type = sim::CommandType::GroupMove;
    cmd.issuer = 0;
    cmd.tile_x = 12;
    cmd.tile_y = 10;
    cmd.ants = {ant_id};
    sim.apply_command(cmd);

    bool saw_powering_up = false;
    bool saw_walking = false;
    for (int step = 0; step < 120; ++step) {
        sim.tick();
        const auto& ws = sim.get_world_state();
        const sim::AntSnapshot* snap = nullptr;
        for (const auto& a : ws.ants) {
            if (a.id == ant_id) snap = &a;
        }
        if (snap == nullptr) break;

        if (!saw_walking && snap->state == sim::UnitState::Walking) {
            saw_walking = true;
            // Verify archive vs table-only sub-tick prediction parity across 0..49 ms
            uint32_t prev_clip_ms = 0;
            for (uint32_t sub = 0; sub < 50; sub += 7) {
                const AntClipPrediction p_tbl = scene_list::predict_ant_clip(*snap, nullptr, sub);
                check(p_tbl.clip_elapsed_ms >= prev_clip_ms, "walking clip_elapsed_ms monotonic over sub_tick_ms");
                prev_clip_ms = p_tbl.clip_elapsed_ms;
                if (has_archive) {
                    const AntClipPrediction p_arc = scene_list::predict_ant_clip(*snap, &archive, sub);
                    check(p_arc.frame == p_tbl.frame && p_arc.dx == p_tbl.dx && p_arc.dy == p_tbl.dy &&
                              p_arc.sub_frame_ms == p_tbl.sub_frame_ms &&
                              p_arc.clip_elapsed_ms == p_tbl.clip_elapsed_ms,
                          "walking sub-tick clip prediction identical with and without AssetArchive");
                }
            }
        }

        if (snap->state == sim::UnitState::PoweringUp) {
            saw_powering_up = true;
            SceneLevelCache empty_cache{};
            SceneInputs in;
            in.cull_enabled = false;
            in.viewer_team_id = 0;
            in.sub_tick_ms = 23;
            in.archive = has_archive ? &archive : nullptr;
            SceneList sc;
            scene_list::build(ws, sim.grid(), empty_cache, in, sc);

            auto it = std::find_if(sc.ants.begin(), sc.ants.end(),
                                   [&](const SceneAnt& sa) { return sa.id == ant_id; });
            check(it != sc.ants.end(), "powering-up ant emitted in SceneList");
            if (it != sc.ants.end()) {
                check(it->state == sim::UnitState::PoweringUp, "SceneAnt carries UnitState::PoweringUp");
                check(it->loco_clip == kGetPowClipId, "SceneAnt carries getpow CHD 55");
                check(it->is_powering_up(), "SceneAnt::is_powering_up() is true");
                check(it->frame_dur_ms > 0u, "getpow carries positive frame duration");
                check(it->sub_frame_ms <= it->frame_dur_ms, "getpow sub_frame_ms within frame duration");

                // Also verify archive == nullptr produces identical clip timing for getpow
                in.archive = nullptr;
                SceneList sc_no_arc;
                scene_list::build(ws, sim.grid(), empty_cache, in, sc_no_arc);
                auto it2 = std::find_if(sc_no_arc.ants.begin(), sc_no_arc.ants.end(),
                                        [&](const SceneAnt& sa) { return sa.id == ant_id; });
                check(it2 != sc_no_arc.ants.end() && it2->loco_clip == kGetPowClipId &&
                          it2->loco_frame == it->loco_frame && it2->sub_frame_ms == it->sub_frame_ms &&
                          it2->clip_elapsed_ms == it->clip_elapsed_ms,
                      "getpow CHD 55 clip prediction matches with and without archive");
            }
            break;
        }
    }
    check(saw_walking, "worker walked toward power-up");
    check(saw_powering_up, "worker entered UnitState::PoweringUp (getpow CHD 55)");

    // Verify all SceneAnt state flags + y-sort + overlay timestamp sort
    sim::WorldState w;
    w.width = 16;
    w.height = 16;
    w.player_alliances.fill(255);
    sim::AntSnapshot a1;
    a1.id = 50;
    a1.player_id = 0;
    a1.px = 200;
    a1.py = 300;
    a1.tile_x = 6;
    a1.tile_y = 9;
    a1.is_holding = true;
    a1.carried_points = 25;
    a1.is_swimming = true;
    a1.is_drowning = true;
    a1.is_on_mud = true;
    a1.frozen = true;
    a1.burn_elapsed_ms = 140;
    sim::AntSnapshot a2 = a1;
    a2.id = 51;
    a2.py = 120;
    a2.burn_elapsed_ms = 40;
    w.ants = {a1, a2};

    sim::ScoreBubble sb;
    sb.amount = 25;
    sb.x = 200;
    sb.y = 200;
    sb.elapsed_ms = 80;
    w.score_bubbles.push_back(sb);

    SceneLevelCache cache{};
    SceneInputs in;
    in.cull_enabled = false;
    in.overlay_now_ms = 5000;
    SceneList sc;
    scene_list::build(w, sim.grid(), cache, in, sc);

    check(sc.ants.size() == 2u, "both flag-test ants emitted");
    const SceneAnt& f = sc.ants[0];
    check(f.is_holding && f.carried_points == 25 && f.is_swimming && f.is_drowning && f.is_on_mud && f.frozen &&
              f.burn_elapsed_ms == 140,
          "all SceneAnt status flags preserved");
    check(sc.sorted_entities.size() == 2u && sc.sorted_entities[0].sort_y <= sc.sorted_entities[1].sort_y,
          "sorted_entities ordered by ascending sort_y");
    check(sc.sorted_overlays.size() == 3u, "2 burn overlays + 1 score bubble emitted");
    bool overlays_sorted = true;
    for (size_t i = 1; i < sc.sorted_overlays.size(); ++i) {
        if (sc.sorted_overlays[i - 1].created_ms > sc.sorted_overlays[i].created_ms) overlays_sorted = false;
    }
    check(overlays_sorted, "sorted_overlays ordered by ascending created_ms (newest on top)");
}

// ============================================================================
// 6. 3-State Tactical Fog of War (Unexplored / Shroud / Active Vision)
// ============================================================================
void test_tactical_3state_shroud_gating() {
    group("tactical-fog-3state",
          "Shroud (1) hides live enemies, enemy bombs/fires, powerups & fog-gated VFX while keeping remembered landmarks");

    assets::LevelData lvl = make_blank_level(32, 32, false);
    place_hill(lvl, 2, 2, 248u, 154u, 0u);    // own hill (team 0)
    place_hill(lvl, 20, 20, 247u, 155u, 1u);  // enemy hill (team 1)
    constexpr uint16_t kFoodTile = 266;
    lvl.tile_dictionary[kFoodTile] = "cake1";
    lvl.food_schedules.push_back(assets::FoodSchedule{14u, 14u, 4u, 10u, {{4u, kFoodTile}}});

    sim::Grid grid;
    check(grid.init_from_level(lvl), "tactical fog grid init");
    {
        auto& anchor = grid.get_cell_mut(14, 14);
        anchor.interactive_id = kFoodTile;
        anchor.is_food = true;
        anchor.anchor_x = 14;
        anchor.anchor_y = 14;
    }
    grid.place_bomb(8, 8, 0u);   // own bomb
    grid.place_bomb(16, 8, 1u);  // enemy bomb
    grid.place_firewall(9, 8, 0u);   // own fire wall
    grid.place_firewall(17, 8, 1u);  // enemy fire wall
    {
        auto& pu = grid.get_cell_mut(18, 8);
        pu.interactive_id = sim::PU_BOMBER;
        pu.is_powerup = true;
        pu.powerup_type = 1u;
    }
    grid.get_cell_mut(15, 8).interactive_id = sim::TILE_LUNCHBOX;
    grid.get_cell_mut(12, 8).interactive_id = sim::TILE_BRIDGE1;

    const SceneLevelCache cache = SceneLevelCache::build(lvl, nullptr);

    sim::WorldState world;
    world.width = 32;
    world.height = 32;
    world.fog_of_war_enabled = true;
    world.fog_tactical = true;
    world.fog_revealed.assign(32u * 32u, 1u);
    world.fog_visibility.assign(32u * 32u, static_cast<uint8_t>(sim::TileVisibility::Shroud));
    world.player_alliances.fill(255);
    world.player_alliances[0] = 2;
    world.player_alliances[2] = 0;

    auto set_vis = [&](int32_t x, int32_t y, sim::TileVisibility v) {
        const size_t idx = static_cast<size_t>(y) * world.width + static_cast<size_t>(x);
        world.fog_visibility[idx] = static_cast<uint8_t>(v);
        world.fog_revealed[idx] = (v != sim::TileVisibility::Unexplored) ? 1u : 0u;
    };

    auto make_ant = [](uint32_t id, uint8_t player, int32_t tx, int32_t ty, int32_t burn_ms = -1) {
        sim::AntSnapshot a;
        a.id = id;
        a.player_id = player;
        a.type = sim::AntType::Worker;
        a.raw_type = sim::AntType::Worker;
        a.tile_x = tx;
        a.tile_y = ty;
        a.px = tx * 32 + 16;
        a.py = ty * 32 + 16;
        a.hp = 6;
        a.max_hp = 10;
        a.burn_elapsed_ms = burn_ms;
        return a;
    };

    world.ants = {
        make_ant(201, 0, 5, 5, -1),    // own ant
        make_ant(202, 2, 6, 5, -1),    // allied ant
        make_ant(203, 1, 16, 16, -1),  // enemy ant in shroud
        make_ant(204, 3, 17, 16, 90),  // burning enemy ant in shroud
    };

    sim::FlowerDropperSnapshot fd;
    fd.x = 18;
    fd.y = 11;
    fd.drop_x = 18;
    fd.drop_y = 12;
    fd.powerup_type = 1;
    fd.is_dropping = true;
    fd.drop_elapsed_ms = 100;
    world.flower_droppers.push_back(fd);

    sim::VisualEffect eff_gated;
    eff_gated.anim_name = "bombex";
    eff_gated.px = 19 * 32 + 16;
    eff_gated.py = 16 * 32 + 16;
    eff_gated.duration_ms = 500;
    eff_gated.fog_gated = true;
    world.effects.push_back(eff_gated);

    SceneInputs in;
    in.cull_enabled = false;
    in.viewer_team_id = 0;
    in.overlay_now_ms = 1000;

    SceneList sc;
    scene_list::build(world, grid, cache, in, sc);

    // Own/allied ants and remembered static landmarks stay visible in Shroud (1).
    check(has_ant(sc, 201), "own ant visible in Shroud");
    check(has_ant(sc, 202), "allied ant visible in Shroud");
    check(has_structure_at(sc, SceneStructureKind::Anthill, 21, 21), "remembered enemy hill visible in Shroud");
    check(has_structure_at(sc, SceneStructureKind::Food, 14, 14), "remembered food visible in Shroud");
    check(has_structure_at(sc, SceneStructureKind::Lunchbox, 15, 8), "remembered lunchbox visible in Shroud");
    check(has_structure_at(sc, SceneStructureKind::Bridge, 12, 8), "remembered bridge visible in Shroud");
    check(has_structure_at(sc, SceneStructureKind::Bomb, 8, 8), "own bomb visible in Shroud");
    check(has_structure_at(sc, SceneStructureKind::FireWall, 9, 8), "own fire wall visible in Shroud");

    // Live enemy units, enemy bombs/fires, power-ups, flower droppers, and fog-gated VFX are hidden in Shroud (1).
    check(!has_ant(sc, 203), "enemy ant hidden in Shroud");
    check(!has_ant(sc, 204), "burning enemy ant hidden in Shroud");
    check(!has_burn(sc, 204), "burning enemy burn overlay hidden in Shroud");
    check(!has_structure_at(sc, SceneStructureKind::Bomb, 16, 8), "enemy bomb hidden in Shroud");
    check(!has_structure_at(sc, SceneStructureKind::FireWall, 17, 8), "enemy fire wall hidden in Shroud");
    check(!has_structure_at(sc, SceneStructureKind::PowerUp, 18, 8), "power-up hidden in Shroud");
    check(sc.flower_droppers.empty(), "flower dropper hidden in Shroud");
    check(sc.effects.empty(), "fog-gated VFX hidden in Shroud");

    grid.place_firewall(10u, 8u, 2u);
    grid.place_firewall(11u, 8u, 255u);
    grid.place_bomb(13u, 8u, 0u);
    grid.get_cell_mut(13u, 8u).interactive_owner = 255u;
    const auto fire_from = [&](int32_t col, uint8_t owner) {
        for (const auto& item : sc.structures) {
            if (item.kind == SceneStructureKind::FireWall && item.anchor_col == col &&
                item.anchor_row == 8 && item.team_or_kind == owner) return true;
        }
        return false;
    };
    scene_list::build(world, grid, cache, in, sc);
    check(fire_from(9, 0u), "own shrouded fire retains Green owner");
    check(fire_from(10, 2u), "allied shrouded fire retains Blue owner");
    check(!has_structure_at(sc, SceneStructureKind::FireWall, 11, 8), "neutral fire hidden in Shroud");

    check(!has_structure_at(sc, SceneStructureKind::Bomb, 13, 8), "neutral Green bomb hidden in Shroud");
    in.viewer_team_id = 1u;
    scene_list::build(world, grid, cache, in, sc);
    check(!has_structure_at(sc, SceneStructureKind::FireWall, 9, 8), "Red cannot see Green fire in Shroud");
    check(fire_from(17, 1u), "own shrouded fire retains Red owner");
    in.viewer_team_id = 0u;

    // An unseen pickup was collected and a new one dropped elsewhere.
    world.explored_start = true;
    world.cells = grid.cells();
    world.cells[8 * 32 + 19] = world.cells[8 * 32 + 18];
    world.cells[8 * 32 + 18] = {};
    scene_list::build(world, grid, cache, in, sc);
    check(!sc.fog_tiles.empty() && sc.fog_tiles.front().sprite_id == 0u, "explored terrain is dimmed in 2D");
    check(has_structure_at(sc, SceneStructureKind::PowerUp, 19, 8), "starting pickup remembered under shroud");
    check(!has_structure_at(sc, SceneStructureKind::PowerUp, 18, 8), "live drop hidden under shroud");
    check(!has_ant(sc, 203) && sc.effects.empty(), "explored layout grants no active sight");
    world.explored_start = false;

    // Promote tiles to Active Vision (2) -> live enemy units/items/VFX appear.
    set_vis(11, 8, sim::TileVisibility::Visible);
    set_vis(13, 8, sim::TileVisibility::Visible);
    set_vis(16, 16, sim::TileVisibility::Visible);
    set_vis(17, 16, sim::TileVisibility::Visible);
    set_vis(16, 8, sim::TileVisibility::Visible);
    set_vis(17, 8, sim::TileVisibility::Visible);
    set_vis(18, 8, sim::TileVisibility::Visible);
    set_vis(18, 12, sim::TileVisibility::Visible);
    set_vis(19, 16, sim::TileVisibility::Visible);

    scene_list::build(world, grid, cache, in, sc);
    bool neutral_bomb = false;
    for (const auto& item : sc.structures) {
        if (item.kind == SceneStructureKind::Bomb && item.anchor_col == 13 && item.anchor_row == 8) {
            neutral_bomb = item.team_or_kind == 255u && item.tile_id == sim::BOMB_BLACK;
        }
    }
    check(neutral_bomb, "neutral bomb owner is independent of its visual team");
    check(fire_from(11, 255u), "neutral fire retains sentinel in Active Vision");
    check(has_ant(sc, 203), "enemy ant visible in Active Vision");
    check(has_ant(sc, 204), "burning enemy ant visible in Active Vision");
    check(has_burn(sc, 204), "burning enemy burn overlay visible in Active Vision");
    check(has_structure_at(sc, SceneStructureKind::Bomb, 16, 8), "enemy bomb visible in Active Vision");
    check(has_structure_at(sc, SceneStructureKind::FireWall, 17, 8), "enemy fire wall visible in Active Vision");
    check(has_structure_at(sc, SceneStructureKind::PowerUp, 18, 8), "power-up visible in Active Vision");
    check(sc.flower_droppers.size() == 1u, "flower dropper visible in Active Vision");
    check(sc.effects.size() == 1u, "fog-gated VFX visible in Active Vision");

    VisualFogMemory memory;
    world.cells = grid.cells();
    world.flower_droppers.front().drop_x = 24;
    world.flower_droppers.front().drop_y = 24;
    memory.reset(world);
    const auto marker = [](const sim::WorldState& w, int col, int row) {
        int result = -1;
        for_each_hat_pixel(w, 160, 160, [&](int x, int y, uint8_t v, bool outline) {
            if (!outline && x == col * 5 + 2 && y == row * 5 + 2) result = v;
        });
        return result;
    };
    world.fog_visibility.assign(1024, 0);
    const auto& black = memory.project(world, 0);
    check(marker(black, 18, 8) == 0 && marker(black, 24, 24) == 0, "default pickup and flower markers");
    scene_list::build(black, grid, cache, in, sc);
    check(!has_structure_at(sc, SceneStructureKind::PowerUp, 18, 8), "no default hat on main map");

    world.fog_visibility.assign(1024, 2);
    memory.observe(world, 0, world.fog_visibility);
    check(marker(memory.project(world, 0), 24, 24) == -1, "scouted empty flower clears");
    world.fog_visibility.assign(1024, 1);
    for (uint32_t x : {8u, 10u, 12u, 15u, 16u, 17u, 18u}) grid.get_cell_mut(x, 8) = {};
    grid.get_cell_mut(14, 14).interactive_id = 267;
    grid.place_firewall(19, 8, 1u);
    grid.place_bomb(20, 8, 1u);
    world.cells = grid.cells();
    memory.observe(world, 0, world.fog_visibility);
    const auto& past = memory.project(world, 0);
    scene_list::build(past, grid, cache, in, sc);
    check(has_structure_at(sc, SceneStructureKind::Bomb, 16, 8) && fire_from(17, 1u), "remember enemy hazards");
    check(!has_structure_at(sc, SceneStructureKind::Bomb, 8, 8) && !fire_from(10, 2u), "allied hazard removals live");
    check(fog_open_ground(fog_target_cell(past, {19, 8}, 0)), "hidden fire cannot change preview validity");
    check(!fire_from(19, 1u) && !has_ant(sc, 203), "no newly lit fire or enemy movement");
    check(fog_target_cell(past, {16, 8}, 0).has_bomb() && !fog_target_cell(past, {20, 8}, 0).has_bomb(),
          "cursor sees remembered bomb only");
    check(has_structure_at(sc, SceneStructureKind::Bridge, 12, 8) &&
          has_structure_at(sc, SceneStructureKind::Lunchbox, 15, 8), "bridge and lunchbox frozen");
    check(fog_target_cell(past, {14, 14}, 0).interactive_id == kFoodTile, "bite stage frozen");
    check(marker(past, 18, 8) == 1 && has_structure_at(sc, SceneStructureKind::PowerUp, 18, 8), "stolen hat frozen");
    check(marker(memory.project(world, 3), 18, 8) == -1, "isolated POV");
    world.fog_visibility.assign(1024, 2);
    memory.observe(world, 0, world.fog_visibility);
    world.fog_visibility.assign(1024, 1);
    const auto& updated = memory.project(world, 0);
    check(marker(updated, 18, 8) == -1 && fog_target_cell(updated, {14, 14}, 0).interactive_id == 267,
          "re-scout replaces old stage and removes hat");
    check(fog_target_cell(updated, {20, 8}, 0).has_bomb(), "re-scout reveals new bomb");
    world.cells[8 * 32 + 18].interactive_id = sim::PU_BOMBER;
    world.cells[8 * 32 + 18].is_powerup = true;
    check(marker(memory.project(world, 0), 18, 8) == -1, "hidden re-drop stays hidden");
    set_vis(18, 8, sim::TileVisibility::Visible);
    check(marker(memory.project(world, 0), 18, 8) == 2, "re-scout shows re-drop");
    memory.reset(world);
    check(!fog_target_cell(memory.project(world, 0), {20, 8}, 0).has_bomb(), "match restart clears memory");
}

}  // namespace

int main(int argc, char* argv[]) {
    (void)argc;
    (void)argv;
    test_fog_gating();
    test_others_view_compatibility();
    test_edge_culling();
    test_540_map_quirks();
    test_small_and_extended_maps();
    test_getpow_and_subtick_timing();
    test_tactical_3state_shroud_gating();

    std::printf("\n=======================================================\n");
    std::printf("test_scene_list: %d checks, %d failures\n", g_checks, g_failures);
    std::printf("=======================================================\n");
    return g_failures == 0 ? 0 : 1;
}
