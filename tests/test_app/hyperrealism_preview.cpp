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
    grid.place_powerup(p.x - 3, p.y - 2, 0u);
    grid.place_powerup(p.x + 3, p.y - 2, 4u);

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
            grid.add_food_object(obj);
            // Reserve full multi-tile footprint so fit_obstacle preserves authentic 3D scale!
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
        place_prop(-4, -1, 276u, 3, 3);  // Angled half-buried cracked smartphone sticking out of seamless dirt mound
        place_prop(4, 3, 389u, 3, 1);    // Astra hyper_pizza_tube.glb on lower-right sunny dirt (below Potted Meat!)
    }
    sim.mark_world_state_dirty();
}

WorldState showcase(const SimulationEngine& sim, TileCoord center) {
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

void report(const std::string& label, double elapsed_ms, int frames) {
    const double ms = elapsed_ms / static_cast<double>(frames);
    std::cout << label << " (" << frames << " frames, GPU synchronized) "
              << std::fixed << std::setprecision(2) << ms << " ms/frame, " << 1000.0 / ms << " FPS\n";
}

struct Options {
    fs::path out;
    fs::path models_dir;
    fs::path photo_dir;
    bool run_before{true};
    bool run_after{true};
    bool run_clip{true};
    bool add_phone{false};
};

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
        const auto& stats = renderer.renderer_3d()->last_stats();
        require(stats.unit_draw_calls && stats.item_draw_calls && stats.terrain_draw_calls,
                "Missing world geometry");
        require(renderer.renderer_3d()->hyper_hdr_active() == renderer.hyperrealism_preview(),
                "HDR preview unavailable, refusing to save fallback");
        return elapsed;
    };
    auto compare = [&](const WorldState& world, const std::string& name, float zoom, uint32_t ms) {
        frame_camera(zoom, 0.0f);
        for (bool enabled : {false, true}) {
            if (!enabled && !opt.run_before) continue;
            if (enabled && !opt.run_after) continue;
            renderer.set_hyperrealism_preview(enabled);
            const std::string label = name + (enabled ? "_after" : "_before");
            draw(world, ms, 0u);
            double total = 0.0;
            for (int i = 0; i < 20; ++i) total += draw(world, ms, 0u);
            report(label, total, 20);
            save(renderer, out / (label + ".png"), width, height);
        }
    };

    compare(showcase(sim, p), "closeup", 3.60f, 1200u);
    for (int i = 0; i < 80; ++i) sim.tick();
    Battle battle;
    battle.deploy(sim, p);
    for (int i = 0; i < 10; ++i) battle.advance(sim);
    require(sim.current_tick() == 90u, "Match stopped before tick 90");
    compare(sim.get_world_state(), "gameplay", 1.75f, 4500u);

    if (!opt.run_clip) return;
    // Native 1920x1080 (Full 1080p) @ 60 FPS (240 frames = 4.0 s) for silky shimmer-free desktop playback.
    renderer.set_layout(ants::app::ScreenLayout::full_bleed_size(width, height));
    renderer.set_picture({0, 0, width, height});
    renderer.set_hyperrealism_preview(true);
    frame_camera(2.05f, -24.0f);
    draw(sim.get_world_state(), 4500u, 0u);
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
        total += draw(sim.get_world_state(), 4500u + ms, ms % ants::sim::TICK_MS);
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
        } else if (arg == "--models" && i + 1 < argc) {
            opt.models_dir = argv[++i];
        } else if (arg == "--photo-dir" && i + 1 < argc) {
            opt.photo_dir = argv[++i];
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
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::cerr << SDL_GetError() << '\n';
        return 1;
    }
    int result = 0;
    try {
        ants::app::Gl2dBackend::configure_gl_attributes();
        std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
            SDL_CreateWindow("Hyperrealism preview", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                             1920, 1080, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN), SDL_DestroyWindow);
        if (!window) throw std::runtime_error(SDL_GetError());
        capture(window.get(), opt);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        result = 1;
    }
    SDL_Quit();
    return result;
}
