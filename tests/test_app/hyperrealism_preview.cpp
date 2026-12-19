// Issue #271. Run from the repository root with --out <directory>.
#include "ants_app/application.hpp"
#include "ants_app/gl_api.hpp"
#include "ants_app/png_encode.hpp"
#include "ants_app/render3d/renderer_3d.hpp"
#include "ants_app/renderer.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using ants::sim::AntType;
using ants::sim::SimulationEngine;
using ants::sim::TileCoord;
using ants::sim::WorldState;
using Clock = std::chrono::steady_clock;

void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

// Prefer a clearing alongside the hill, with room for three parallel attack lanes.
TileCoord clearing(const ants::sim::Grid& grid) {
    const auto* hill = grid.find_anthill(0u);
    require(hill != nullptr, "Green anthill missing");
    const int32_t hx = static_cast<int32_t>(hill->x) + 2;
    const int32_t hy = static_cast<int32_t>(hill->y) + 2;
    TileCoord best{};
    int best_cost = 100000;
    for (int dy = -3; dy <= 5; ++dy) {
        for (int dx = -8; dx <= 8; ++dx) {
            if (std::abs(dx) < 5) continue;
            const TileCoord p{hx + dx, hy + dy};
            if (!grid.in_bounds(p.x - 5, p.y - 4) || !grid.in_bounds(p.x + 5, p.y + 4)) continue;
            int cost = 5 * std::abs(std::abs(dx) - 5) + 3 * std::abs(dy - 1);
            for (int y = -2; y <= 2; ++y) {
                for (int x = -4; x <= 4; ++x) {
                    const auto& cell = grid.get_cell(TileCoord{p.x + x, p.y + y});
                    if (cell.base_owner_team != 255u || cell.terrain_type != ants::sim::TERRAIN_WALKABLE)
                        cost += 100;
                    else if (cell.static_solid || !cell.is_empty_overlay()) cost += 8;
                }
            }
            if (cost < best_cost) {
                best_cost = cost;
                best = p;
            }
        }
    }
    require(best_cost < 100000, "No usable camera position");
    return best;
}

void dress_scene(SimulationEngine& sim, ants::assets::LevelData& level, TileCoord p, bool add_phone) {
    auto& grid = sim.grid_mut();
    for (int dx = -2; dx <= 2; ++dx)
        grid.place_firewall(static_cast<uint32_t>(p.x + dx), static_cast<uint32_t>(p.y - 2), 1u);
    // Grid::place_powerup takes an ant type, not a CHD tile ID.
    using namespace ants::sim::movement;
    grid.place_powerup(p.x - 2, p.y - 3, kAntFire);
    grid.place_powerup(p.x + 3, p.y - 2, kAntCombat);
    grid.place_powerup(p.x + 4, p.y - 1, kAntBomber);
    grid.place_powerup(p.x + 4, p.y - 3, kAntThief);
    grid.place_powerup(p.x - 4, p.y - 3, kAntSwimmer);
    grid.place_bomb(static_cast<uint32_t>(p.x - 3), static_cast<uint32_t>(p.y - (add_phone ? 3 : 1)), 3u);

    // Copy real pile stages and register their anchors with the renderer's level cache.
    const auto piles = grid.food_objects();
    size_t next = 0;
    for (const int dx : {-3, 4}) {
        while (next < piles.size() && piles[next].stage_tile() == ants::sim::TILE_EMPTY) ++next;
        require(next < piles.size(), "No active food pile in TREASURE");
        auto pile = piles[next++];
        pile.col = static_cast<uint16_t>(p.x + dx);
        pile.row = static_cast<uint16_t>(p.y + 2);
        grid.add_food_object(pile);
        ants::assets::FoodSchedule anchor{};
        anchor.x = pile.col;
        anchor.y = pile.row;
        level.food_schedules.push_back(anchor);
    }
    if (add_phone) {
        // Place half-buried angled cracked smartphone + dirt berm (fdcola1, chd_id 276) on open upper-left dirt,
        // plus Astra's brand-new hyper_pizza_tube (pizzatube, chd_id 389) on open lower-right dirt at full hero scale!
        auto place_prop = [&](int dx, int dy, uint16_t chd_id, int fw, int fh) {
            ants::sim::FoodObject obj{};
            obj.col = static_cast<uint16_t>(p.x + dx);
            obj.row = static_cast<uint16_t>(p.y + dy);
            obj.units = 4u;
            obj.value = 10u;
            obj.remaining = 4u;
            obj.thresholds = {4u};
            obj.stage_tiles = {chd_id};
            // Avoid stamping the original soda footprint over the Swimmer pickup.
            grid.food_objects_mut().push_back(obj);
            // Reserve full multi-tile footprint so fit_obstacle preserves authentic 3D scale!
            for (int r = 0; r < fh; ++r) {
                for (int c = 0; c < fw; ++c) {
                    const int32_t tx = static_cast<int32_t>(obj.col) + c - fw / 2;
                    const int32_t ty = static_cast<int32_t>(obj.row) + r - fh / 2;
                    if (!grid.in_bounds(tx, ty)) continue;
                    auto& cell = grid.get_cell_mut({tx, ty});
                    cell.static_solid = cell.is_food = true;
                    cell.interactive_id = chd_id;
                    cell.anchor_x = static_cast<int16_t>(obj.col);
                    cell.anchor_y = static_cast<int16_t>(obj.row);
                }
            }
            ants::assets::FoodSchedule anchor{};
            anchor.x = obj.col;
            anchor.y = obj.row;
            level.food_schedules.push_back(anchor);
        };
        place_prop(-4, -1, 276u, 3, 3);  // Angled half-buried cracked smartphone sticking out of seamless dirt mound
        place_prop(4, 3, 389u, 3, 1);    // Astra hyper_pizza_tube.glb on lower-right sunny dirt (below Potted Meat!)
    }
    for (const TileCoord pos : {TileCoord{p.x - 2, p.y - 3}, TileCoord{p.x + 3, p.y - 2},
                                TileCoord{p.x + 4, p.y - 1}, TileCoord{p.x + 4, p.y - 3},
                                TileCoord{p.x - 4, p.y - 3}}) {
        require(grid.get_cell(pos).has_powerup(), "Preview prop covered a class pickup");
    }
    sim.mark_world_state_dirty();
}

WorldState showcase(const SimulationEngine& sim, TileCoord center, ants::sim::Grid& grid,
                    ants::assets::LevelData& level, bool phone) {
    WorldState world = sim.get_world_state();
    world.ants.clear();
    auto pose = [&](AntType type, uint8_t team, int dx, int dy, uint8_t facing) {
        ants::sim::AntSnapshot ant{};
        ant.id = 9000u + static_cast<uint32_t>(world.ants.size());
        ant.type = ant.raw_type = type;
        ant.player_id = team;
        ant.facing = facing;
        ant.tile_x = center.x + dx;
        ant.tile_y = center.y + dy;
        ant.px = ant.tile_x * 32 + 16;
        ant.py = ant.tile_y * 32 + 16;
        ant.is_holding = type == AntType::Thief;
        ant.carried_points = ant.is_holding ? 50 : 0;
        world.ants.push_back(ant);
    };
    pose(AntType::Worker, 0u, 0, 2, 4u);
    pose(AntType::Combat, 1u, -2, 1, 3u);
    pose(AntType::Swimmer, 2u, 2, 1, 5u);
    pose(AntType::Bomber, 3u, -2, -1, 3u);
    pose(AntType::Fire, 0u, 0, 0, 4u);
    pose(AntType::Thief, 1u, 2, -1, 5u);
    // The simulation's original food sprites span up to 4x4. Reserve the smaller
    // hero models only in the still snapshot so the live battle stays unchanged.
    auto food = [&](int dx, int dy, uint16_t id) {
        const int32_t x = center.x + dx, y = center.y + dy;
        require(grid.in_bounds(x - 1, y - 1) && grid.in_bounds(x, y), "Food outside TREASURE");
        for (int32_t row = y - 1; row <= y; ++row) {
            for (int32_t col = x - 1; col <= x; ++col) {
                auto& cell = grid.get_cell_mut({col, row});
                require(cell.terrain_type == ants::sim::TERRAIN_WALKABLE && !cell.is_mud &&
                        cell.surface_type == ants::sim::SurfaceType::Grass && cell.base_owner_team == 255u &&
                        !cell.static_solid && cell.is_empty_overlay(), "Food overlaps terrain or prop");
                for (const auto& ant : world.ants)
                    require(ant.tile_x != col || ant.tile_y != row, "Food overlaps showcase ant");
                cell.static_solid = cell.is_food = true;
                cell.interactive_id = id;
                cell.anchor_x = static_cast<int16_t>(x);
                cell.anchor_y = static_cast<int16_t>(y);
            }
        }
        ants::assets::FoodSchedule anchor{};
        anchor.x = static_cast<uint16_t>(x);
        anchor.y = static_cast<uint16_t>(y);
        level.food_schedules.push_back(anchor);
    };
    food(-5, phone ? -3 : -1, 253u);  // Burger
    food(-6, 3, 399u);                // Fried Chicken
    food(7, 3, 361u);                 // Corn Dog
    world.cells = grid.cells();
    return world;
}

struct Battle {
    std::array<std::array<uint32_t, 2>, 3> pairs{};

    void deploy(SimulationEngine& sim, TileCoord p) {
        // 3 cleanly-separated, distinct-class duels (zero overlapping duplicate Red Thieves!).
        const std::array<int, 3> rows = {p.y - 1, p.y + 1, p.y + 2};
        const std::array<int, 3> gaps = {2, 2, 3};
        const std::array<std::array<AntType, 2>, 3> types = {{
            {AntType::Fire,   AntType::Combat},
            {AntType::Combat, AntType::Thief},
            {AntType::Swimmer, AntType::Bomber},
        }};
        const std::array<std::array<uint8_t, 2>, 3> teams = {{
            {0u, 1u},
            {0u, 1u},
            {2u, 3u},
        }};
        for (size_t i = 0; i < pairs.size(); ++i) {
            const int y = rows[i];
            const int gap = gaps[i];
            for (int x = -gap; x <= gap; ++x) sim.clear_cell_interactive_silent({p.x + x, y});
            pairs[i][0] = sim.spawn_unit(teams[i][0], types[i][0], {p.x - gap, y});
            pairs[i][1] = sim.spawn_unit(teams[i][1], types[i][1], {p.x + gap, y});
        }
    }

    void advance(SimulationEngine& sim) const {
        if (sim.current_tick() % 16u == 0u) {
            for (const auto& pair : pairs) {
                for (size_t side = 0; side < 2u; ++side) {
                    ants::sim::AntOrder order{};
                    order.ant_id = pair[side];
                    order.type = ants::sim::OrderType::Attack;
                    order.target_entity_id = static_cast<int32_t>(pair[1u - side]);
                    sim.issue_order(order);
                }
            }
        }
        sim.tick();
    }
};

void save(ants::app::Renderer& renderer, const fs::path& path, int w, int h) {
    const SDL_Rect area{0, 0, w, h};
    const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<uint8_t> rgba(count * 4u), rgb(count * 3u);
    require(renderer.backend()->read_pixels_rgba(&area, rgba.data(), w * 4), "Readback failed");
    for (size_t i = 0; i < count; ++i)
        std::copy_n(rgba.data() + i * 4u, 3, rgb.data() + i * 3u);
    const auto png = ants::app::encode_png_rgb(rgb.data(), w, h);
    require(!png.empty(), "PNG encoding failed");
    std::ofstream file(path, std::ios::binary);
    file.write(png.data(), static_cast<std::streamsize>(png.size()));
    file.close();
    require(file.good(), "Cannot write " + path.string());
}

void save_ppm(ants::app::Renderer& renderer, const fs::path& path, int w, int h) {
    const SDL_Rect area{0, 0, w, h};
    const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
    std::vector<uint8_t> rgba(count * 4u), rgb(count * 3u);
    require(renderer.backend()->read_pixels_rgba(&area, rgba.data(), w * 4), "Readback failed");
    for (size_t i = 0; i < count; ++i)
        std::copy_n(rgba.data() + i * 4u, 3, rgb.data() + i * 3u);
    std::ofstream file(path, std::ios::binary);
    const std::string hdr = "P6\n" + std::to_string(w) + " " + std::to_string(h) + "\n255\n";
    file.write(hdr.data(), static_cast<std::streamsize>(hdr.size()));
    file.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
    file.close();
    require(file.good(), "Cannot write " + path.string());
}

void report(const std::string& label, double elapsed_ms, int frames) {
    const double ms = elapsed_ms / static_cast<double>(frames);
    std::cout << label << " (" << frames << " frames, GPU synchronized) "
              << std::fixed << std::setprecision(2) << ms << " ms/frame, " << 1000.0 / ms << " FPS\n";
}

struct Options {
    fs::path out;
    fs::path models_dir;
    fs::path photo_dir;
    std::string mode{"default"};  // "default", "everything", "v51_closeup", "v51_small"
    int width{1920};
    int height{1080};
    bool run_before{true};
    bool run_after{true};
    bool run_clip{true};
    bool add_phone{false};
};

// Phase 5.1 Grand "Everything in One Frame" diorama: ALL 4 team anthills, ALL 6 ant classes (across all 4 teams),
// and EVERY completed food & hero prop cleanly spaced in one sunlit arena with mud, pond water & fire!
void capture_everything(SDL_Window* window, const Options& opt) {
    const fs::path& out = opt.out;
    fs::create_directories(out);
    ants::assets::AssetArchive archive;
    require(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"),
            "Missing animation metadata");
    ants::assets::LevelData level;
    require(level.load_from_file(std::string(ANTS_SOURCE_DIR) + "/assets/maps/TREASURE.LVL"), "Cannot load TREASURE");
    SimulationEngine sim;
    sim.init(level, 42u);
    sim.set_fog_of_war_enabled(false);
    auto& grid = sim.grid_mut();

    // Use a spacious 24x24 sunny clearing near the center of TREASURE.LVL (with natural pond & mud nearby!)
    const int32_t cx = static_cast<int32_t>(grid.width()) / 2;
    const int32_t cy = static_cast<int32_t>(grid.height()) / 2;

    // Clear existing interactive obstacles inside the showcase plaza [cx-10..cx+10, cy-9..cy+9]
    for (int32_t y = cy - 9; y <= cy + 9; ++y) {
        for (int32_t x = cx - 10; x <= cx + 10; ++x) {
            if (!grid.in_bounds(x, y)) continue;
            sim.clear_cell_interactive_silent({x, y});
            auto& cell = grid.get_cell_mut({x, y});
            cell.static_solid = false;
            cell.interactive_id = 0u;
            cell.base_owner_team = 255u;
        }
    }
    // Remove pre-existing food schedules inside the plaza so nothing overlaps our curated diorama
    level.food_schedules.erase(
        std::remove_if(level.food_schedules.begin(), level.food_schedules.end(), [&](const auto& f) {
            return std::abs(static_cast<int32_t>(f.x) - cx) <= 11 && std::abs(static_cast<int32_t>(f.y) - cy) <= 10;
        }),
        level.food_schedules.end());
    level.anthill_spawns.erase(
        std::remove_if(level.anthill_spawns.begin(), level.anthill_spawns.end(), [&](const auto& s) {
            return std::abs(static_cast<int32_t>(s.x) - cx) <= 11 && std::abs(static_cast<int32_t>(s.y) - cy) <= 10;
        }),
        level.anthill_spawns.end());

    auto place_item = [&](int dx, int dy, uint16_t chd_id, int fw, int fh) {
        ants::sim::FoodObject obj{};
        obj.col = static_cast<uint16_t>(cx + dx);
        obj.row = static_cast<uint16_t>(cy + dy);
        obj.units = 4u;
        obj.value = 10u;
        obj.remaining = 4u;
        obj.thresholds = {4u};
        obj.stage_tiles = {chd_id};
        grid.add_food_object(obj);
        for (int r = 0; r < fh; ++r) {
            for (int c = 0; c < fw; ++c) {
                const int32_t tx = static_cast<int32_t>(obj.col) + c - fw / 2;
                const int32_t ty = static_cast<int32_t>(obj.row) + r - fh / 2;
                if (!grid.in_bounds(tx, ty)) continue;
                auto& cell = grid.get_cell_mut({tx, ty});
                cell.static_solid = true;
                cell.interactive_id = chd_id;
                cell.anchor_x = static_cast<int16_t>(obj.col);
                cell.anchor_y = static_cast<int16_t>(obj.row);
            }
        }
        ants::assets::FoodSchedule anchor{};
        anchor.x = obj.col;
        anchor.y = obj.row;
        level.food_schedules.push_back(anchor);
    };

    // ALL 4 Team Anthill Bases (Green 248, Red 247, Blue 246, Black 245) in the 4 quadrants!
    place_item(-8, -6, 248u, 4, 4);  // Green Anthill (NW)
    place_item(+7, -6, 247u, 4, 4);  // Red Anthill (NE)
    place_item(-8, +6, 246u, 4, 4);  // Blue Anthill (SW)
    place_item(+7, +6, 245u, 4, 4);  // Black Anthill (SE)

    // Hero Food & Props Row 1 (Upper): Cracked Phone, Fire Wall, Mossy Boulder, Tall Grass
    place_item(-3, -6, 276u, 3, 3);   // Half-buried Cracked Phone
    for (int dx = -1; dx <= 2; ++dx)
        grid.place_firewall(static_cast<uint32_t>(cx + dx), static_cast<uint32_t>(cy - 5), 1u);
    place_item(+3, -6, 290u, 3, 3);   // Mossy Boulder (bigrock2)
    place_item( 0, -8, 1325u, 3, 2);  // Tall Grass (grassbig1)

    // Hero Food Row 2 (Mid-Upper): Pizza, Potted Meat, Cracker & Cheese, Pretzel, Lollipop
    place_item(-6, -1, 390u, 2, 2);   // Wood-Fired Pizza (fdpizz1)
    place_item(-3, -1, 357u, 2, 2);   // Potted Meat Tin (fdpmeat1)
    place_item( 0, -1, 373u, 2, 2);   // Ritz Cracker & Cheese Whiz (fdcraks1)
    place_item(+3, -1, 264u, 2, 2);   // Pretzel (fdpretz1)
    place_item(+6, -1, 256u, 2, 2);   // Lollipop (fdsuckr1)

    // Hero Props Row 3 (Lower): Sour Rings, Bobber, Hot-Pink Pen Cap, Pizza Tube
    place_item(-5, +4, 280u, 2, 2);   // Sour Gummy Rings (fdfrl1)
    place_item(-2, +4, 237u, 2, 2);   // Fishing Bobber (bobber)
    place_item(+1, +4, 321u, 2, 1);   // Hot-Pink Pen Cap (pencal1)
    place_item(+4, +4, 389u, 3, 1);   // Pizza in a Tube (pizzatube)

    // Botanical Canopies (Bottom & Flanking): Clover Patch, Velvety Purple Lily, Dancing Flower Dropper
    place_item(-4, +7, 404u, 2, 2);   // Dewy Clover Patch (clover1)
    place_item( 0, +7, 414u, 2, 2);   // Velvety +30 deg Purple Lily (flower3a)
    place_item(+4, +7, 420u, 2, 2);   // Dancing Oxeye-Daisy Flower Dropper (dflower1)
    sim.mark_world_state_dirty();

    // ALL 6 Playable Ant Classes across ALL 4 Teams in the sunny center stage (facing S/SE/SW for Dynamic Head Tilt!)
    WorldState world = sim.get_world_state();
    world.ants.clear();
    auto pose = [&](AntType type, uint8_t team, int dx, int dy, uint8_t facing) {
        ants::sim::AntSnapshot ant{};
        ant.id = 9100u + static_cast<uint32_t>(world.ants.size());
        ant.type = ant.raw_type = type;
        ant.player_id = team;
        ant.facing = facing;
        ant.tile_x = cx + dx;
        ant.tile_y = cy + dy;
        ant.px = ant.tile_x * 32 + 16;
        ant.py = ant.tile_y * 32 + 16;
        world.ants.push_back(ant);
    };
    // Front Hero Lineup (all 6 classes across all 4 teams, facing South/SE/SW -> Dynamic Head Tilt #298!)
    pose(AntType::Worker,  0u, -5, +1, 3u);
    pose(AntType::Fire,    1u, -3, +1, 4u);
    pose(AntType::Combat,  2u, -1, +1, 4u);
    pose(AntType::Thief,   3u, +1, +1, 4u);
    pose(AntType::Swimmer, 0u, +3, +1, 5u);
    pose(AntType::Bomber,  1u, +5, +1, 5u);
    // Secondary team-color proof row (Blue Worker, Black Fire, Green Combat, Red Thief, Blue Swimmer, Black Bomber)
    pose(AntType::Worker,  2u, -4, -3, 4u);
    pose(AntType::Fire,    3u, -2, -3, 3u);
    pose(AntType::Combat,  0u,  0, -3, 4u);
    pose(AntType::Thief,   1u, +2, -3, 5u);
    pose(AntType::Swimmer, 2u, +4, -3, 4u);
    pose(AntType::Bomber,  3u, +6, -3, 5u);

    ants::app::Renderer renderer;
    require(renderer.init(window, archive, ants::app::BackendKind::Gl2d), "OpenGL initialization failed");
    SDL_GL_SetSwapInterval(0);
    int32_t width = 0, height = 0;
    require(renderer.get_output_size(width, height) && width > 0 && height > 0, "Unexpected drawable size");
    renderer.set_canvas_size(width, height);
    renderer.set_layout(ants::app::ScreenLayout::full_bleed_size(width, height));
    const auto models = opt.models_dir.empty()
        ? ants::app::render3d::discover_models_3d_dir({}, {})
        : opt.models_dir.string();
    require(!models.empty(), "Cannot find model pack");
    std::string error;
    if (!renderer.enable_view_3d(models, &error)) throw std::runtime_error(error);
    renderer.set_level(level);
    if (!opt.photo_dir.empty()) {
        require(renderer.load_hyper_photo_assets(opt.photo_dir.string()), "Failed to load photogrammetry assets");
    }
    renderer.set_lighting_preset_3d(ants::app::render3d::LightingPreset::Day);
    renderer.set_graphics_quality_3d(ants::app::render3d::GraphicsQuality::Ultra);
    renderer.set_shadows_3d(true);

    auto& cam = renderer.camera();
    cam.zoom = 1.72f;
    cam.center_on(cx * 32 + 16, cy * 32 + 16, sim.grid().width(), sim.grid().height());
    cam.clamp_to_bounds(sim.grid().width(), sim.grid().height());

    const bool hyper_on = opt.run_after && !opt.run_before;
    renderer.set_hyperrealism_preview(hyper_on);
    auto draw = [&](uint32_t clock_ms) {
        renderer.pin_animation_clock(clock_ms);
        const auto start = Clock::now();
        renderer.begin_frame();
        renderer.render_world(world, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
        renderer.backend()->flush_batch();
        ants::gl::finish();
        const double elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        require(ants::gl::get_error() == ants::gl::kNoError, "OpenGL frame failed");
        return elapsed;
    };
    draw(1400u);
    double total = 0.0;
    for (int i = 0; i < 15; ++i) total += draw(1400u);
    const std::string tag = hyper_on ? "everything_after" : "everything_before";
    report(tag, total, 15);
    save(renderer, out / (tag + ".png"), width, height);
}

// Phase 5.1 100% Hyperreal SMALL.LVL live gameplay still + 10.0s 1080p60 showcase video (600 frames)!
void capture_v51_small(SDL_Window* window, const Options& opt) {
    const fs::path& out = opt.out;
    fs::create_directories(out / "frames_v51");
    ants::assets::AssetArchive archive;
    require(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"),
            "Missing animation metadata");
    ants::assets::LevelData level;
    require(level.load_from_file(std::string(ANTS_SOURCE_DIR) + "/assets/maps/SMALL.LVL"), "Cannot load SMALL.LVL");
    SimulationEngine sim;
    sim.init(level, 77u);
    sim.set_fog_of_war_enabled(false);
    const int32_t cx = static_cast<int32_t>(sim.grid().width()) / 2;
    const int32_t cy = static_cast<int32_t>(sim.grid().height()) / 2;

    // Scan from the west bank toward the island. Require dry endpoints and three water cells.
    auto& grid = sim.grid_mut();
    bool crossing = false;
    for (int y : {cy + 1, cy, cy - 1}) {
        for (int x = cx - 7; x <= cx - 4 && !crossing; ++x) {
            if (grid.get_cell({x - 1, y}).terrain_type != ants::sim::TERRAIN_WALKABLE ||
                grid.get_cell({x + 3, y}).terrain_type != ants::sim::TERRAIN_WALKABLE) continue;
            bool water = true;
            for (int i = 0; i < 3; ++i) {
                const auto& c = grid.get_cell({x + i, y});
                water = water && c.terrain_type == ants::sim::TERRAIN_WATER && c.is_empty_overlay();
            }
            if (!water) continue;
            const uint16_t stages[] = {ants::sim::TILE_BRIDGE4, ants::sim::TILE_BRIDGE3, ants::sim::TILE_BRIDGE2};
            for (int i = 0; i < 3; ++i) {
                for (uint16_t stage = ants::sim::TILE_BRIDGE1; stage <= stages[i]; ++stage)
                    grid.advance_bridge(static_cast<uint32_t>(x + i), static_cast<uint32_t>(y), 0u);
                require(grid.get_cell({x + i, y}).interactive_id == stages[i], "Unexpected bridge stage");
            }
            crossing = true;
        }
    }
    require(crossing, "Missing west moat crossing");

    // Spawn a lively 4-team all-6-class skirmish right in the sunny center of SMALL.LVL!
    std::vector<uint32_t> team_a, team_b;
    const AntType classes[6] = {
        AntType::Combat, AntType::Fire, AntType::Bomber,
        AntType::Thief, AntType::Swimmer, AntType::Worker
    };
    for (int i = 0; i < 6; ++i) {
        const int dy = (i - 2);
        const uint32_t a = sim.spawn_unit(static_cast<uint8_t>(i % 2), classes[i], {cx - 3, cy + dy});
        const uint32_t b = sim.spawn_unit(static_cast<uint8_t>(2 + (i % 2)), classes[5 - i], {cx + 3, cy + dy});
        if (a != 0u) team_a.push_back(a);
        if (b != 0u) team_b.push_back(b);
    }
    auto step_skirmish = [&]() {
        if (sim.current_tick() % 14u == 0u) {
            const size_t n = std::min(team_a.size(), team_b.size());
            for (size_t i = 0; i < n; ++i) {
                ants::sim::AntOrder oa{}, ob{};
                oa.ant_id = team_a[i]; oa.type = ants::sim::OrderType::Attack; oa.target_entity_id = static_cast<int32_t>(team_b[i]);
                ob.ant_id = team_b[i]; ob.type = ants::sim::OrderType::Attack; ob.target_entity_id = static_cast<int32_t>(team_a[i]);
                sim.issue_order(oa);
                sim.issue_order(ob);
            }
        }
        sim.tick();
    };
    for (int i = 0; i < 45; ++i) step_skirmish();
    auto dry_tile = [&](int x, int y) {
        const auto& c = grid.get_cell({x, y});
        return c.terrain_type == ants::sim::TERRAIN_WALKABLE && !c.is_mud && !c.static_solid &&
               c.is_empty_overlay() && c.base_owner_team == 255u;
    };
    require(dry_tile(cx - 8, cy - 2) && dry_tile(cx + 8, cy - 2) && dry_tile(cx + 8, cy + 2),
            "Expected open ground around SMALL moat");
    grid.place_bomb(static_cast<uint32_t>(cx - 8), static_cast<uint32_t>(cy - 2), 3u);
    grid.place_powerup(cx + 8, cy - 2, ants::sim::movement::kAntFire);
    grid.place_powerup(cx + 8, cy + 2, ants::sim::movement::kAntCombat);
    sim.mark_world_state_dirty();

    ants::app::Renderer renderer;
    require(renderer.init(window, archive, ants::app::BackendKind::Gl2d), "OpenGL initialization failed");
    SDL_GL_SetSwapInterval(0);
    int32_t width = 0, height = 0;
    require(renderer.get_output_size(width, height) && width == 1920 && height == 1080, "Unexpected drawable size");
    renderer.set_canvas_size(width, height);
    renderer.set_layout(ants::app::ScreenLayout::full_bleed_size(width, height));
    const auto models = opt.models_dir.string();
    std::string error;
    if (!renderer.enable_view_3d(models, &error)) throw std::runtime_error(error);
    renderer.set_level(level);
    if (!opt.photo_dir.empty()) {
        require(renderer.load_hyper_photo_assets(opt.photo_dir.string()), "Failed to load photogrammetry assets");
    }
    renderer.set_lighting_preset_3d(ants::app::render3d::LightingPreset::Day);
    renderer.set_graphics_quality_3d(ants::app::render3d::GraphicsQuality::Ultra);
    renderer.set_shadows_3d(true);
    renderer.set_hyperrealism_preview(true);

    auto frame_cam = [&](float zoom, float dx_px, float dy_px) {
        auto& cam = renderer.camera();
        cam.zoom = zoom;
        cam.center_on(cx * 32 + 16 + static_cast<int32_t>(dx_px),
                      cy * 32 + 16 + static_cast<int32_t>(dy_px),
                      sim.grid().width(), sim.grid().height());
        cam.clamp_to_bounds(sim.grid().width(), sim.grid().height());
    };
    auto draw = [&](const WorldState& world, uint32_t clock_ms, uint32_t sub_ms) {
        renderer.pin_animation_clock(clock_ms);
        const auto start = Clock::now();
        renderer.begin_frame();
        renderer.render_world(world, sim.grid(), -1, {}, false, false, -1, -1, -1,
                              static_cast<float>(sub_ms) * 0.001f);
        renderer.backend()->flush_batch();
        ants::gl::finish();
        const double elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        require(ants::gl::get_error() == ants::gl::kNoError, "OpenGL frame failed");
        return elapsed;
    };

    // 1. Capture crisp 1920x1080 live gameplay hero still of 100% Hyperreal SMALL.LVL
    frame_cam(1.68f, 0.0f, 0.0f);
    draw(sim.get_world_state(), 2200u, 0u);
    double total = 0.0;
    for (int i = 0; i < 20; ++i) total += draw(sim.get_world_state(), 2200u, 0u);
    report("v51_small_gameplay", total, 20);
    save(renderer, out / "hyperrealism_v54_gameplay.png", width, height);

    if (!opt.run_clip) return;

    // 2. Capture 10.0s @ 60 FPS (600 frames) sweeping 1080p60 showcase footage of 100% Hyperreal SMALL.LVL!
    double clip_total = 0.0;
    uint32_t ticks = 0;
    constexpr uint32_t kClipFrames = 600u;
    for (uint32_t i = 0; i < kClipFrames; ++i) {
        SDL_PumpEvents();
        const uint32_t ms = (i * 1000u + 30u) / 60u;
        while (ticks < ms / ants::sim::TICK_MS) {
            step_skirmish();
            ++ticks;
        }
        const float t = static_cast<float>(i) / static_cast<float>(kClipFrames - 1u);
        // Smooth S-curve figure-8 pan + gentle macro zoom-in across SMALL.LVL's anthills, pretzels, lollipops & skirmish!
        const float ease = t * t * (3.0f - 2.0f * t);
        const float pan_x = std::sin(t * 6.2831853f) * 76.0f;
        const float pan_y = std::sin(t * 3.14159265f) * -36.0f + 16.0f;
        const float zoom = 1.65f + 0.58f * ease;
        frame_cam(zoom, pan_x, pan_y);
        clip_total += draw(sim.get_world_state(), 2200u + ms, ms % ants::sim::TICK_MS);
        std::ostringstream fn;
        fn << "frame_" << std::setw(4) << std::setfill('0') << i << ".ppm";
        // ANTS_BENCH_NOSAVE=1 skips the 600 frame dumps so the clip is a pure GPU/CPU render benchmark.
        if (std::getenv("ANTS_BENCH_NOSAVE") == nullptr) save_ppm(renderer, out / "frames_v51" / fn.str(), width, height);
    }
    report("v51_small_clip", clip_total, static_cast<int>(kClipFrames));
}

void capture_cliff361(SDL_Window* window, const Options& opt) {
    const fs::path& out = opt.out;
    fs::create_directories(out);
    ants::assets::AssetArchive archive;
    require(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"),
            "Missing animation metadata");
    ants::assets::LevelData level;
    const bool flail = opt.mode == "fall376";
    const bool volcano = opt.mode == "volcano418";
    const bool canyon = opt.mode == "zoom421" || flail || opt.mode == "canyon379" || volcano;
    require(level.load_from_file(std::string(ANTS_SOURCE_DIR) +
            (volcano ? "/assets/maps/VOLCANO.LVL" : canyon ? "/assets/maps/GRANDCANYON.LVL" : "/assets/maps/RAMPDEMO.LVL")),
            "Cannot load cliff level");
    SimulationEngine sim;
    sim.init(level, 361u);
    if (!canyon) sim.generate_ramp_demo_elevation();
    sim.set_fog_of_war_enabled(false);

    if (canyon) {
        for (const auto& p : sim.grid().platforms()) {
            // Five riders ring the 2x2 pizza of each 4x3 deck (#400).
            sim.spawn_unit(0u, AntType::Worker, {p.col(), p.row});
            sim.spawn_unit(1u, AntType::Worker, {p.col() + 3, p.row});
            sim.spawn_unit(0u, AntType::Worker, {p.col(), p.row + 2});
            sim.spawn_unit(1u, AntType::Combat, {p.col() + 3, p.row + 2});
            sim.spawn_unit(2u, AntType::Worker, {p.col() + 1, p.row + 2});
            sim.spawn_unit(2u, AntType::Combat, {15, p.row});
            sim.spawn_unit(3u, AntType::Worker, {28, p.row});
        }
    } else {
        // Stage ants on the sheer cliff summit, on the East ramp, in the valley canyon, and beside the flower dropper
        // so the 3.91-tile vertical scale and 4.0x macro detail read clearly in both proof shots.
        sim.spawn_unit(0u, AntType::Combat, TileCoord{17, 5});
        sim.spawn_unit(0u, AntType::Worker, TileCoord{13, 5});
        sim.spawn_unit(1u, AntType::Worker, TileCoord{17, 8});
        sim.spawn_unit(0u, AntType::Worker, TileCoord{23, 10});
    }
    for (int i = 0; i < 4; ++i) sim.tick();
    // #418: the west volley. The north-west pool is molten while the south-west vent is telegraphed and erupts.
    constexpr uint64_t kVolcanoOverviewTick = 300u;
    constexpr uint64_t kVolcanoCloseTick = 331u;
    if (volcano) {
        require(sim.grid().volcano() && sim.grid().hazards().vent_count() == 4u, "VOLCANO.LVL has no vents");
        const auto pool = ants::sim::MapHazardSystem::volcano_vents()[0].targets[0];
        const auto warn = ants::sim::MapHazardSystem::volcano_vents()[1].targets[0];
        // Bystanders at the edge of both patches and a crowd at the west dock.
        sim.spawn_unit(1u, AntType::Worker, {pool.x + 3, pool.y - 1});
        sim.spawn_unit(0u, AntType::Combat, {pool.x + 3, pool.y + 1});
        sim.spawn_unit(2u, AntType::Worker, {warn.x + 3, warn.y});
        sim.spawn_unit(3u, AntType::Worker, {warn.x - 2, warn.y + 2});
        sim.spawn_unit(2u, AntType::Combat, {12, 16});
        sim.spawn_unit(3u, AntType::Worker, {9, 18});
        while (sim.current_tick() + 14u < kVolcanoOverviewTick) sim.tick();
        // An ant that stays in the molten pool burns.
        sim.spawn_unit(1u, AntType::Worker, {pool.x, pool.y});
        while (sim.current_tick() < kVolcanoOverviewTick) sim.tick();
        require(sim.grid().hazards().lava_at(pool.x, pool.y) && sim.grid().hazards().warning_at(warn.x, warn.y),
                "Expected the west volley: molten pool and telegraph");
    }

    const int32_t cx = static_cast<int32_t>(sim.grid().width()) / 2;
    const int32_t cy = static_cast<int32_t>(sim.grid().height()) / 2;
    if (opt.mode == "center396") {
        auto& grid = sim.grid_mut();
        for (auto& cell : level.layer2_interactive) {
            if (cell.tile_index == 248u) cell = {};
        }
        auto& hill = level.layer2_interactive[static_cast<size_t>(cy + 1) * level.width +
                                              static_cast<size_t>(cx - 3)];
        hill.tile_index = 248u;
        hill.flags = 1u;
        level.anthill_spawns.push_back({420u, static_cast<uint16_t>(cy + 1),
                                       static_cast<uint16_t>(cx + 4), 255u, 0u});
        grid.place_firewall(static_cast<uint32_t>(cx + 1), static_cast<uint32_t>(cy + 2), 1u);
        sim.mark_world_state_dirty();
    }
    WorldState world = sim.get_world_state();
    const size_t staged = world.ants.size();
    if (opt.mode == "center396") {
        auto pose = [&](AntType type, uint8_t team, int dx, int dy, uint8_t facing) {
            ants::sim::AntSnapshot ant{};
            ant.id = 9100u + static_cast<uint32_t>(world.ants.size());
            ant.type = ant.raw_type = type;
            ant.player_id = team;
            ant.facing = facing;
            ant.tile_x = cx + dx;
            ant.tile_y = cy + dy;
            ant.px = ant.tile_x * 32 + 16;
            ant.py = ant.tile_y * 32 + 16;
            world.ants.push_back(ant);
        };
        using namespace ants::sim::movement;
        auto action = [&](ActionClip kind, uint8_t type, uint16_t percent) {
            auto& ant = world.ants.back();
            const auto clip = action_clip(kind, type, ant.facing, false);
            require(clip.valid(), "Missing center action clip");
            ant.loco_clip = clip.chd_index;
            ant.loco_frame = static_cast<uint16_t>(clip.count * percent / 100);
            ant.loco_left_ms = clip.duration(ant.loco_frame);
        };
        pose(AntType::Worker, 0u, -3, 1, 4u);
        action(ActionClip::Enter, 0u, 30u);
        world.ants.back().state = ants::sim::UnitState::EnteringBase;
        pose(AntType::Fire, 0u, 0, 2, 2u);
        action(ActionClip::Extinguish, kAntFire, 50u);
        world.ants.back().state = ants::sim::UnitState::ExtinguishingFire;
        pose(AntType::Combat, 1u, 3, -1, 4u);
        pose(AntType::Thief, 2u, -5, 3, 3u);
        pose(AntType::Bomber, 3u, 1, -1, 5u);
    }

    ants::app::Renderer renderer;
    require(renderer.init(window, archive, ants::app::BackendKind::Gl2d), "OpenGL initialization failed");
    SDL_GL_SetSwapInterval(0);
    int32_t width = 0, height = 0;
    require(renderer.get_output_size(width, height) && width == opt.width && height == opt.height, "Unexpected drawable size");
    renderer.set_canvas_size(width, height);
    renderer.set_layout(ants::app::ScreenLayout::full_bleed_size(width, height));
    const std::string models = !opt.models_dir.empty()
        ? opt.models_dir.string()
        : ants::app::render3d::discover_models_3d_dir({}, {});
    std::string error;
    if (!renderer.enable_view_3d(models, &error)) throw std::runtime_error(error);
    renderer.set_level(level);
    if (!opt.photo_dir.empty()) {
        require(renderer.load_hyper_photo_assets(opt.photo_dir.string()), "Failed to load photogrammetry assets");
    }
    renderer.set_lighting_preset_3d(ants::app::render3d::LightingPreset::Day);
    renderer.set_graphics_quality_3d(ants::app::render3d::GraphicsQuality::Ultra);
    renderer.set_shadows_3d(true);
    renderer.set_hyperrealism_preview(true);

    auto draw_once = [&](uint32_t clock_ms, bool sync = true) {
        renderer.pin_animation_clock(clock_ms);
        renderer.begin_frame();
        renderer.render_world(world, sim.grid(), -1, {}, false, false, -1, -1, -1, 0.0f);
        renderer.backend()->flush_batch();
        if (sync) ants::gl::finish();
        require(ants::gl::get_error() == ants::gl::kNoError, "OpenGL frame failed");
    };

    if (opt.mode == "zoom421") {
        auto& cam = renderer.camera();
        const auto w = sim.grid().width();
        const auto h = sim.grid().height();
        auto fit = ants::app::render3d::SmoothZoom::make_fit(ants::app::LayoutRect{0, 0, width, height}, w, h);
        fit.whole_map_3d = true;
        cam.set_zoom(ants::app::zoom::floor_zoom(fit), width / 2, height / 2, w, h);
        cam.center_on(cx * 32, cy * 32, w, h);
        for (int n = 0; n < 5; ++n) draw_once(1600u);
        save(renderer, out / "proof_421_wide_zoom_out.png", width, height);

        ants::sim::AntSnapshot hero{};
        hero.id = 602u;
        hero.type = hero.raw_type = AntType::Combat;
        hero.player_id = 1u;
        hero.facing = 3u;
        hero.tile_x = 10;
        hero.tile_y = 1;
        hero.px = hero.tile_x * 32 + 16;
        hero.py = hero.tile_y * 32 + 16;
        hero.hp = hero.max_hp = 10u;
        hero.loco_clip = 0x7ffeu;
        world.ants = {hero};
        cam.set_zoom(14.5f, width / 2, height / 2, w, h);
        cam.center_on(hero.px, hero.py - cam.elevation_lift_px(hero.px, hero.py)
                          - static_cast<int>(std::lround(18.0f * cam.pitch().lift)), w, h);
        for (int n = 0; n < 5; ++n) draw_once(1600u);
        save(renderer, out / "proof_421_ant_closeup_tilted.png", width, height);
        return;
    }

    if (flail) {
        auto& cam = renderer.camera();
        cam.zoom = 14.0f;
        cam.x = 19.5f * 32.0f - 960.0f / cam.zoom;
        cam.y = 17.1f * 32.0f - 540.0f / cam.zoom;
        ants::sim::AntSnapshot hero{};
        hero.id = 602u;
        hero.player_id = 1u;
        hero.facing = 3u;
        hero.tile_x = 16;
        hero.tile_y = 19;
        hero.px = 16 * 32 + 16;
        hero.py = 19 * 32 + 16;
        world.ants = {hero};
        for (int n = 0; n < 4; ++n) draw_once(1600u);
        require(cam.sample_elevation_tiles(16.5f, 19.5f) > 3.9f &&
                cam.sample_elevation_tiles(20.5f, 19.5f) == 0.0f, "Expected a sheer canyon drop");
        auto& ant = world.ants.front();
        ant.tile_x = 20;
        ant.px = 20 * 32 + 16;
        ant.state = ants::sim::UnitState::Knockback;
        ant.flight_drop_elev = 720;
        draw_once(1650u);
        draw_once(2450u);  // Descending, facing the camera, both arms raised.
        save(renderer, out / "proof_376_flailing_fall.png", width, height);
        return;
    }

    if (volcano) {
        auto aim = [&](float zoom, float tile_x, float tile_y) {
            auto& cam = renderer.camera();
            cam.zoom = zoom;
            cam.x = tile_x * 32.0f - 960.0f / zoom;
            cam.y = tile_y * 32.0f - 540.0f / zoom;
        };
        aim(1.08f, 21.0f, 16.6f);
        for (int n = 0; n < 6; ++n) draw_once(1600u);
        require(renderer.camera().sample_elevation_tiles(3.5f, 12.5f) > 3.9f &&
                renderer.camera().sample_elevation_tiles(21.5f, 12.5f) == 0.0f, "Expected basalt terraces over the caldera");
        save(renderer, out / "proof_418_volcano_overview.png", width, height);
        while (sim.current_tick() < kVolcanoCloseTick) sim.tick();
        require(sim.grid().hazards().vent(1).phase == ants::sim::HazardPhase::Erupting &&
                sim.grid().hazards().vent(0).phase == ants::sim::HazardPhase::ActiveLava, "Expected arcs over a molten pool");
        world = sim.get_world_state();
        aim(2.2f, 6.8f, 14.8f);
        for (int n = 0; n < 6; ++n) draw_once(1650u);
        save(renderer, out / "proof_418_volcano_lava_hazard.png", width, height);
        return;
    }

    if (canyon) {
        auto shot = [&](float zoom, const char* file) {
            auto& cam = renderer.camera();
            cam.zoom = zoom;
            cam.x = 22.0f * 32.0f - 960.0f / zoom;
            cam.y = 15.3f * 32.0f - 540.0f / zoom;
            for (int n = 0; n < 6; ++n) draw_once(1600u);
            const auto& deck = sim.grid().platforms()[1];
            const float x = static_cast<float>(deck.x256) / 256.0f;
            require(cam.sample_elevation_tiles(x + 1.5f, 17.5f) > 3.9f &&
                    cam.sample_elevation_tiles(x - .1f, 17.5f) == 0.0f &&
                    cam.sample_elevation_tiles(16.99f, 17.5f) > 3.9f,
                    "Canyon render/pick surfaces disagree");
            save(renderer, out / file, width, height);
        };
        shot(1.12f, "proof_379_grand_canyon_overview.png");
        shot(3.65f, "proof_379_grand_canyon_platform_closeup.png");
        return;
    }

    if (opt.mode == "edge401") {
        // Issue #401: north-edge close view and a zoomed-out north-west corner pan. Also times the apron.
        auto& cam = renderer.camera();
        const float mw = static_cast<float>(sim.grid().width());
        const float mh = static_cast<float>(sim.grid().height());
        auto aim = [&](float zoom, float tile_x, float tile_y, float sx, float sy) {
            cam.zoom = zoom;
            cam.x = tile_x * 32.0f - sx * static_cast<float>(width) / zoom;
            cam.y = tile_y * 32.0f - sy * static_cast<float>(height) / zoom;
        };
        aim(2.0f, mw * 0.35f, 1.0f, 0.5f, 0.28f);
        for (uint32_t i = 0; i < 300; ++i) draw_once(1000u + i * 10u);
        const auto start = Clock::now();
        for (uint32_t i = 0; i < 120; ++i) draw_once(1400u + i * 10u);
        report("RAMPDEMO north edge", std::chrono::duration<double, std::milli>(Clock::now() - start).count(), 120);
        save(renderer, out / "edge.png", width, height);
        aim(1.0f, 0.0f, 0.0f, 0.55f, 0.55f);
        for (uint32_t i = 0; i < 300; ++i) draw_once(2000u + i * 10u);
        const auto corner = Clock::now();
        for (uint32_t i = 0; i < 120; ++i) draw_once(2400u + i * 10u);
        report("RAMPDEMO NW corner", std::chrono::duration<double, std::milli>(Clock::now() - corner).count(), 120);
        save(renderer, out / "corner.png", width, height);
        (void)mh;
        return;
    }

    if (opt.mode == "center396") {
        auto& cam = renderer.camera();
        cam.zoom = 2.0f;
        cam.x = static_cast<float>(16.0 * sim.grid().width() - 0.5 * width / cam.zoom);
        cam.y = static_cast<float>(16.0 * sim.grid().height() - 0.5 * height / cam.zoom);
        for (uint32_t i = 0; i < 40; ++i) draw_once(1000u + i * 10u);
        const auto start = Clock::now();
        for (uint32_t i = 0; i < 180; ++i) draw_once(1400u + i * 10u);
        report("RAMPDEMO center", std::chrono::duration<double, std::milli>(Clock::now() - start).count(), 180);
        save(renderer, out / "center.png", width, height);
        const auto batch = Clock::now();
        int overlays = 0, rebuilds = 0;
        for (uint32_t i = 0; i < 360; ++i) {
            draw_once(3200u + i * 7u, false);
            const auto& stats = renderer.renderer_3d()->last_stats();
            if (stats.shadow_updated_this_frame) ++overlays;
            if (stats.shadow_static_rebuilt_this_frame) ++rebuilds;
        }
        ants::gl::finish();
        report("RAMPDEMO center, one fence per batch",
               std::chrono::duration<double, std::milli>(Clock::now() - batch).count(), 360);
        std::cout << "Shadow updates " << overlays << ", static rebuilds " << rebuilds << '\n';
        // Inspect a shallower approach separately, outside the timed interval.
        auto& entering = world.ants[staged];
        entering.loco_frame = static_cast<uint16_t>(entering.loco_frame * 2u / 3u);
        entering.loco_left_ms = ants::sim::movement::clip_by_chd(entering.loco_clip).duration(entering.loco_frame);
        draw_once(5720u);
        save(renderer, out / "entry.png", width, height);
        auto& pickup = world.ants[staged + 2u];
        pickup.state = ants::sim::UnitState::PoweringUp;
        pickup.loco_clip = ants::app::kGetPowClipId;
        const auto morph = ants::sim::movement::clip_by_chd(pickup.loco_clip);
        require(morph.valid(), "Missing pickup clip");
        pickup.loco_frame = static_cast<uint16_t>(morph.count * 56u / 100u);
        pickup.loco_left_ms = morph.duration(pickup.loco_frame);
        draw_once(5730u);
        save(renderer, out / "pickup.png", width, height);
        return;
    }

    // Shot 1: Big dramatic sheer cliff overlook + both E/W summit ramps + 2 cliff-edge pretzels +
    // Combat Ant power-up + upright 8-petal flower dropper at (24, 9).
    {
        auto& cam = renderer.camera();
        cam.zoom = 2.0f;
        const double vis_w = static_cast<double>(width) / static_cast<double>(cam.zoom);
        const double vis_h = static_cast<double>(height) / static_cast<double>(cam.zoom);
        // Aim center slightly north of (17.5, 6.0) so the +3.91-tile lifted cliff summit has crisp headroom.
        cam.x = static_cast<float>(17.5 * 32.0 - vis_w * 0.5);
        cam.y = static_cast<float>(5.4 * 32.0 - vis_h * 0.5);
        draw_once(1600u);
        draw_once(1600u);
        save(renderer, out / "proof_361_big_cliff.png", width, height);
    }

    // Shot 2: 4.0x 3D macro zoom directly on the upright +30 deg 8-petal flower dropper at (24, 9).
    {
        auto& cam = renderer.camera();
        cam.zoom = 4.0f;
        const double vis_w = static_cast<double>(width) / static_cast<double>(cam.zoom);
        const double vis_h = static_cast<double>(height) / static_cast<double>(cam.zoom);
        cam.x = static_cast<float>(24.0 * 32.0 - vis_w * 0.5);
        cam.y = static_cast<float>(9.0 * 32.0 - vis_h * 0.5);
        draw_once(1800u);
        draw_once(1800u);
        save(renderer, out / "proof_361_flower_upright_4x.png", width, height);
    }
}

void capture(SDL_Window* window, const Options& opt) {
    const fs::path& out = opt.out;
    fs::create_directories(out / "frames");
    ants::assets::AssetArchive archive;
    require(archive.load_metadata_file(std::string(ANTS_SOURCE_DIR) + "/assets/metadata/anim_meta.bin"),
            "Missing animation metadata");
    ants::assets::LevelData level;
    require(level.load_from_file(std::string(ORIGINAL_ASSETS_DIR) + "/Maps/TREASURE.LVL"), "Cannot load TREASURE");
    SimulationEngine sim;
    sim.init(level, 42u);
    sim.set_fog_of_war_enabled(false);
    const TileCoord p = clearing(sim.grid());
    dress_scene(sim, level, p, opt.add_phone);
    auto closeup_grid = sim.grid();
    const auto closeup = showcase(sim, p, closeup_grid, level, opt.add_phone);

    ants::app::Renderer renderer;
    require(renderer.init(window, archive, ants::app::BackendKind::Gl2d), "OpenGL initialization failed");
    SDL_GL_SetSwapInterval(0);
    int32_t width = 0, height = 0;
    require(renderer.get_output_size(width, height) && width == 1920 && height == 1080, "Unexpected drawable size");
    renderer.set_canvas_size(width, height);
    renderer.set_layout(ants::app::ScreenLayout::full_bleed_size(width, height));
    const auto models = opt.models_dir.empty()
        ? ants::app::render3d::discover_models_3d_dir({}, {})
        : opt.models_dir.string();
    require(!models.empty(), "Cannot find live model pack");
    std::string error;
    if (!renderer.enable_view_3d(models, &error)) throw std::runtime_error(error);
    renderer.set_level(level);
    if (!opt.photo_dir.empty()) {
        require(renderer.load_hyper_photo_assets(opt.photo_dir.string()), "Failed to load photogrammetry assets");
    }
    renderer.set_lighting_preset_3d(ants::app::render3d::LightingPreset::Day);
    renderer.set_graphics_quality_3d(ants::app::render3d::GraphicsQuality::Ultra);
    renderer.set_shadows_3d(true);

    const auto* hill = sim.grid().find_anthill(0u);
    require(hill != nullptr, "Missing hill");
    const int toward_hill = p.x > static_cast<int>(hill->x) + 2 ? -1 : 1;
    auto frame_camera = [&](float zoom, float pan) {
        auto& cam = renderer.camera();
        cam.zoom = zoom;
        cam.center_on(p.x * 32 + 16 + toward_hill * 40, p.y * 32 + 8,
                      sim.grid().width(), sim.grid().height());
        cam.x += pan;
        cam.clamp_to_bounds(sim.grid().width(), sim.grid().height());
    };
    auto draw = [&](const WorldState& world, const ants::sim::Grid& grid, uint32_t clock_ms, uint32_t sub_ms) {
        renderer.pin_animation_clock(clock_ms);
        const auto start = Clock::now();
        renderer.begin_frame();
        renderer.render_world(world, grid, -1, {}, false, false, -1, -1, -1,
                              static_cast<float>(sub_ms) * 0.001f);
        renderer.backend()->flush_batch();
        ants::gl::finish();
        const double elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        require(ants::gl::get_error() == ants::gl::kNoError, "OpenGL frame failed");
        const auto& stats = renderer.renderer_3d()->last_stats();
        require(stats.unit_draw_calls && stats.item_draw_calls && stats.terrain_draw_calls,
                "Missing world geometry");
        require(renderer.renderer_3d()->hyper_hdr_active() == renderer.hyperrealism_preview(),
                "HDR preview unavailable, refusing to save fallback");
        return elapsed;
    };
    auto compare = [&](const WorldState& world, const ants::sim::Grid& grid, const std::string& name, float zoom, uint32_t ms) {
        frame_camera(zoom, 0.0f);
        for (bool enabled : {false, true}) {
            if (!enabled && !opt.run_before) continue;
            if (enabled && !opt.run_after) continue;
            renderer.set_hyperrealism_preview(enabled);
            const std::string label = name + (enabled ? "_after" : "_before");
            draw(world, grid, ms, 0u);
            double total = 0.0;
            for (int i = 0; i < 20; ++i) total += draw(world, grid, ms, 0u);
            report(label, total, 20);
            const std::string filename = enabled && name == "closeup" ? "hyperrealism_v54_closeup.png" : label + ".png";
            save(renderer, out / filename, width, height);
        }
    };

    compare(closeup, closeup_grid, "closeup", 3.05f, 1200u);
    for (int i = 0; i < 80; ++i) sim.tick();
    Battle battle;
    battle.deploy(sim, p);
    for (int i = 0; i < 10; ++i) battle.advance(sim);
    require(sim.current_tick() == 90u, "Match stopped before tick 90");
    compare(sim.get_world_state(), sim.grid(), "gameplay", 1.75f, 4500u);

    if (!opt.run_clip) return;
    // Native 1920x1080 (Full 1080p) @ 60 FPS (240 frames = 4.0 s) for silky shimmer-free desktop playback.
    renderer.set_layout(ants::app::ScreenLayout::full_bleed_size(width, height));
    renderer.set_picture({0, 0, width, height});
    renderer.set_hyperrealism_preview(true);
    frame_camera(2.05f, -24.0f);
    draw(sim.get_world_state(), sim.grid(), 4500u, 0u);
    double total = 0.0;
    uint32_t ticks = 0;
    for (uint32_t i = 0; i < 240u; ++i) {
        SDL_PumpEvents();
        const uint32_t ms = (i * 1000u + 30u) / 60u;
        while (ticks < ms / ants::sim::TICK_MS) {
            battle.advance(sim);
            ++ticks;
        }
        const float t = static_cast<float>(i) / 239.0f;
        const float ease = t * t * (3.0f - 2.0f * t);
        frame_camera(2.05f + 0.35f * ease, 48.0f * ease - 24.0f);
        total += draw(sim.get_world_state(), sim.grid(), 4500u + ms, ms % ants::sim::TICK_MS);
        std::ostringstream filename;
        filename << "frame_" << std::setw(3) << std::setfill('0') << i << ".png";
        save(renderer, out / "frames" / filename.str(), width, height);
    }
    report("battle", total, 240);
}
} // namespace

int main(int argc, char* argv[]) {
    Options opt{};
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--out" && i + 1 < argc) {
            opt.out = argv[++i];
        } else if ((arg == "--models" || arg == "--models-dir") && i + 1 < argc) {
            opt.models_dir = argv[++i];
        } else if (arg == "--photo-dir" && i + 1 < argc) {
            opt.photo_dir = argv[++i];
        } else if (arg == "--mode" && i + 1 < argc) {
            opt.mode = argv[++i];
        } else if (arg == "--width" && i + 1 < argc) {
            opt.width = std::stoi(argv[++i]);
        } else if (arg == "--height" && i + 1 < argc) {
            opt.height = std::stoi(argv[++i]);
        } else if (arg == "--only-before") {
            opt.run_before = true;
            opt.run_after = false;
            opt.run_clip = false;
        } else if (arg == "--only-after") {
            opt.run_before = false;
            opt.run_after = true;
            opt.run_clip = true;
        } else if (arg == "--no-clip") {
            opt.run_clip = false;
        } else if (arg == "--phone") {
            opt.add_phone = true;
        } else {
            std::cerr << "Usage: hyperrealism_preview --out <dir> [--models <dir>] [--photo-dir <dir>] [--only-before|--only-after] [--no-clip] [--phone]\n";
            return 2;
        }
    }
    if (opt.out.empty()) {
        std::cerr << "Usage: hyperrealism_preview --out <dir> [--models <dir>] [--photo-dir <dir>] [--only-before|--only-after] [--no-clip] [--phone]\n";
        return 2;
    }
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::cerr << SDL_GetError() << '\n';
        return 1;
    }
    int result = 0;
    try {
        ants::app::Gl2dBackend::configure_gl_attributes();
        std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
            SDL_CreateWindow("Hyperrealism preview",
                             opt.width, opt.height, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN), SDL_DestroyWindow);
        if (!window) throw std::runtime_error(SDL_GetError());
        if (opt.mode == "everything") {
            capture_everything(window.get(), opt);
        } else if (opt.mode == "v51_small") {
            capture_v51_small(window.get(), opt);
        } else if (opt.mode == "cliff361" || opt.mode == "canyon379" || opt.mode == "fall376" || opt.mode == "center396" ||
                   opt.mode == "edge401" || opt.mode == "zoom421" || opt.mode == "volcano418") {
            capture_cliff361(window.get(), opt);
        } else {
            capture(window.get(), opt);
        }
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        result = 1;
    }
    SDL_Quit();
    return result;
}
