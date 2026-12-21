// The terrain of the renderer: Layer-1 ground tiles, Layer-2 structures/objects/runtime items, Fog of War dither,
// and client-side transient effects. All scene extraction & Fog-of-War gating happen in pure-C++ scene_list.cpp;
// this file renders strictly from SceneList.

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <utility>

#include "ants_app/renderer.hpp"

namespace ants::app {

// ============================================================================
// Map Layers Pass (used by render-parity tests and map layer captures)
// ============================================================================

void Renderer::render_map_layers(const ants::sim::Grid& grid, const ants::sim::WorldState* world) {
    if (!backend_) return;
    const float zoom_kept = camera_.zoom;
    const bool target = (zoomed() || force_world_target_) &&
                        begin_world_target(static_cast<int64_t>(grid.width()) * TILE_SIZE,
                                           static_cast<int64_t>(grid.height()) * TILE_SIZE);
    if (!target && zoomed()) camera_.zoom = zoom::kNormal;

    const LayoutRect view = world_view();
    SceneInputs inputs{};
    inputs.cam_x = static_cast<int32_t>(camera_.x);
    inputs.cam_y = static_cast<int32_t>(camera_.y);
    inputs.view_w = view.w;
    inputs.view_h = view.h;
    inputs.cull_enabled = true;
    inputs.viewer_team_id = hud_team_id_;
    inputs.sub_tick_ms = sub_tick_ms_;
    inputs.template_now_ms = template_now_ms_;
    inputs.overlay_now_ms = overlay_now_ms();
    inputs.archive = archive_;
    inputs.include_terrain = true;
    inputs.include_structures = true;
    inputs.include_entities = false;
    inputs.include_fog = false;
    inputs.include_overlays = false;

    static const ants::sim::WorldState kEmptyWorld{};
    scene_list::build(world != nullptr ? *world : kEmptyWorld, grid, scene_cache_, inputs, scene_list_);

    const LayoutRect covered = map_view_rect(grid.width(), grid.height());
    const SDL_Rect clip_rect = placed(covered.x, covered.y, covered.w, covered.h);
    backend_->set_clip_rect(&clip_rect);
    render_terrain_layer1(scene_list_);
    render_terrain_layer2_structures(scene_list_);
    restore_clip();
    if (target) {
        end_world_target();
        restore_clip();
    }
    camera_.zoom = zoom_kept;
}

// ============================================================================
// Terrain Layer 1 (from SceneList::terrain)
// ============================================================================

void Renderer::render_terrain_layer1(const SceneList& scene) {
    for (const SceneTerrainTile& tile : scene.terrain) {
        int32_t sx = 0;
        int32_t sy = 0;
        camera_.world_to_screen(tile.col * TILE_SIZE, tile.row * TILE_SIZE, sx, sy);

        if (scene.level_set && archive_ && texture_cache_ && !archive_->is_metadata_only()) {
            if (tile.anim_id >= 0) draw_template_screen(tile.anim_id, sx, sy);
            continue;
        }

        // Headless metadata-only or synthetic grids: procedural flat colors per terrain category (zero 2D CHD sprites)
        const SDL_Rect dst = placed(sx, sy, TILE_SIZE, TILE_SIZE);
        Color4u8 c4{135, 120, 110, 255}; // Tan Gravel Ground
        if (tile.terrain_type == ants::sim::TERRAIN_WATER) {
            c4 = Color4u8{23, 71, 151, 255}; // Navy Water
        } else if (tile.terrain_type == ants::sim::TERRAIN_OBSTACLE) {
            c4 = Color4u8{47, 51, 63, 255};  // Dark Rock
        } else if (tile.is_mud) {
            c4 = Color4u8{65, 65, 65, 255};  // Dark Mud
        }
        backend_->fill_rect(dst, c4, BlendMode::None);
    }
}

// ============================================================================
// Terrain Layer 2 (from SceneList::structures)
// ============================================================================

void Renderer::render_terrain_layer2_structures(const SceneList& scene) {
    for (const SceneStructure& st : scene.structures) {
        if (st.anim_id < 0) continue;
        draw_template_world(st.anim_id, st.anchor_col * TILE_SIZE, st.anchor_row * TILE_SIZE);
    }
}

// ============================================================================
// Fog of War Overlay (from SceneList::fog_tiles)
// ============================================================================

void Renderer::render_fog_of_war(const SceneList& scene) {
    if (!archive_ || !texture_cache_ || scene.fog_tiles.empty()) return;
    for (const SceneFogTile& ft : scene.fog_tiles) {
        int32_t sx = 0;
        int32_t sy = 0;
        camera_.world_to_screen(ft.col * TILE_SIZE, ft.row * TILE_SIZE, sx, sy);
        if (ft.sprite_id == 0u) {
            int32_t right = 0, bottom = 0;
            camera_.world_to_screen((ft.col + 1) * TILE_SIZE, (ft.row + 1) * TILE_SIZE, right, bottom);
            fill_rect(sx, sy, right - sx, bottom - sy, {15, 21, 35, 105});
        } else {
            draw_sprite(ft.sprite_id, sx, sy);
        }
    }
}

// ============================================================================
// Client-Side Transient Visual Effects ("xmarks" click marker)
// ============================================================================

void Renderer::spawn_transient_effect(const std::string& anim_name, int32_t px, int32_t py, bool is_screen_space) {
    if (anim_name == "xmarks") {
        // The click marker is a single object: a new click stops the previous marker (Ants.exe FUN_01010627)
        transient_effects_.erase(std::remove_if(transient_effects_.begin(), transient_effects_.end(),
                                                [](const TransientEffect& e) { return e.anim_name == "xmarks"; }),
                                 transient_effects_.end());
    }
    TransientEffect eff;
    eff.anim_name = anim_name;
    eff.px = px;
    eff.py = py;
    eff.elapsed_sec = 0.0f;
    eff.is_screen_space = is_screen_space;
    transient_effects_.push_back(std::move(eff));
}

void Renderer::update_transient_effects(float dt) {
    if (transient_effects_.empty() || !archive_) return;
    for (auto it = transient_effects_.begin(); it != transient_effects_.end();) {
        it->elapsed_sec += dt;
        const auto* anim = archive_->find_animation(it->anim_name);
        if (!anim && !it->anim_name.empty()) {
            std::string low = it->anim_name;
            for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            anim = archive_->find_animation(low);
        }
        if (!anim || anim->subitems.empty()) {
            it = transient_effects_.erase(it);
            continue;
        }
        float total_dur = 0.0f;
        for (const auto& sub : anim->subitems) {
            const float sub_dur = (sub.val3 > 0) ? (static_cast<float>(sub.val3) / 1000.0f) : 0.060f;
            total_dur += sub_dur;
        }
        if (total_dur <= 0.0f) total_dur = 0.420f;
        if (it->elapsed_sec >= total_dur) {
            it = transient_effects_.erase(it);
        } else {
            ++it;
        }
    }
}

}  // namespace ants::app
