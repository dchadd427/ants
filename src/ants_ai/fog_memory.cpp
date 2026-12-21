#include "ants_ai/fog_memory.hpp"

#include <algorithm>

#include "ants_ai/bot_view.hpp"

namespace ants::ai {

namespace {

bool cell_map_changed(const sim::TileCell& a, const sim::TileCell& b) noexcept {
    return a.terrain_type != b.terrain_type ||
           a.surface_type != b.surface_type ||
           a.is_mud != b.is_mud ||
           a.static_solid != b.static_solid ||
           a.is_obstacle_overlay != b.is_obstacle_overlay ||
           a.is_food != b.is_food ||
           a.is_powerup != b.is_powerup ||
           a.powerup_type != b.powerup_type ||
           a.interactive_id != b.interactive_id ||
           a.interactive_owner != b.interactive_owner ||
           a.anchor_x != b.anchor_x ||
           a.anchor_y != b.anchor_y ||
           a.is_base_hole != b.is_base_hole ||
           a.is_thief_only != b.is_thief_only ||
           a.base_owner_team != b.base_owner_team;
}

void clear_ephemeral_overlay(sim::TileCell& c) noexcept {
    c.interactive_id = sim::TILE_EMPTY;
    c.interactive_owner = 255;
    c.timer_ticks = 0;
    c.is_powerup = false;
    c.powerup_type = 0;
    c.static_solid = false;
}

}  // namespace

uint8_t FogMemory::tile_visibility(sim::TileCoord t) const noexcept {
    const int32_t w = width();
    const int32_t h = height();
    if (t.x < 0 || t.y < 0 || t.x >= w || t.y >= h) return 0u;
    const size_t idx = static_cast<size_t>(t.y) * static_cast<size_t>(w) + static_cast<size_t>(t.x);
    return idx < vis_.size() ? vis_[idx] : 0u;
}

void FogMemory::sync(const sim::SimulationEngine& sim) {
    const sim::Grid& src_grid = sim.grid();
    const uint32_t w = src_grid.width();
    const uint32_t h = src_grid.height();
    if (w == 0u || h == 0u) return;

    bool map_dirty = false;
    if (!initialized_ || grid_.width() != w || grid_.height() != h) {
        grid_.init_empty(w, h, src_grid.rules());
        grid_.set_exact_solid_bits(src_grid.exact_solid_bits());
        grid_.set_default_ant_tile(src_grid.default_ant_tile());
        vis_.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);
        ever_visible_.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0u);
        sim_to_fog_food_.clear();
        known_flowers_.clear();
        explored_tiles_ = 0u;
        known_hills_mask_ = 0u;
        // Even a bot attached later receives only the immutable starting layout.
        if (const auto* layout = sim.initial_layout()) {
            grid_ = *layout;
            for (const auto& hill : grid_.anthills()) {
                if (hill.team_id < sim::MAX_PLAYERS) known_hills_mask_ |= static_cast<uint8_t>(1u << hill.team_id);
            }
            for (uint32_t i = 0; i < grid_.food_objects().size(); ++i) sim_to_fog_food_.emplace(i, i);
        }
        initialized_ = true;
        map_dirty = true;
    }

    const uint8_t ally = sim.get_ally_id(seat_);
    const size_t total = static_cast<size_t>(w) * static_cast<size_t>(h);
    const std::vector<uint8_t>& team_vis = sim.team_visibility_grid(seat_);
    if (team_vis.size() == total) {
        vis_ = team_vis;
    } else {
        vis_.resize(total);
        for (uint32_t y = 0u; y < h; ++y) {
            for (uint32_t x = 0u; x < w; ++x) {
                vis_[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] =
                    sim.tile_visibility(seat_, static_cast<int32_t>(x), static_cast<int32_t>(y));
            }
        }
    }

    const auto is_vis = [&](int32_t x, int32_t y) noexcept -> bool {
        if (x < 0 || y < 0 || static_cast<uint32_t>(x) >= w || static_cast<uint32_t>(y) >= h) return false;
        return vis_[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] >=
               static_cast<uint8_t>(sim::TileVisibility::Visible);
    };

    const auto is_anchor_observed = [&](int32_t ax, int32_t ay) noexcept -> bool {
        if (ax < 0 || ay < 0 || static_cast<uint32_t>(ax) >= w || static_cast<uint32_t>(ay) >= h) return false;
        const size_t aidx = static_cast<size_t>(ay) * static_cast<size_t>(w) + static_cast<size_t>(ax);
        return vis_[aidx] >= static_cast<uint8_t>(sim::TileVisibility::Visible) || ever_visible_[aidx] != 0u;
    };

    // 1. Update cells strictly according to tile visibility (0 = Unexplored, 1 = Shroud, 2 = Active Vision).
    explored_tiles_ = 0u;
    for (uint32_t y = 0u; y < h; ++y) {
        for (uint32_t x = 0u; x < w; ++x) {
            const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x);
            const uint8_t v = vis_[idx];
            if (v >= static_cast<uint8_t>(sim::TileVisibility::Shroud)) {
                ++explored_tiles_;
            }
            if (v == static_cast<uint8_t>(sim::TileVisibility::Unexplored)) {
                // Never read sim.grid() on unexplored tiles: leave neutral walkable grass intact.
                continue;
            }
            sim::TileCell& dst = grid_.get_cell_mut(x, y);
            if (v >= static_cast<uint8_t>(sim::TileVisibility::Visible)) {
                if (ever_visible_[idx] == 0u) {
                    ever_visible_[idx] = 1u;
                    map_dirty = true;
                }
                sim::TileCell live = src_grid.get_cell(x, y);
                live.occupant_ant_id = -1;  // never leak unit IDs through the grid
                if (live.is_food) {
                    const int32_t ax = live.anchor_x >= 0 ? static_cast<int32_t>(live.anchor_x) : static_cast<int32_t>(x);
                    const int32_t ay = live.anchor_y >= 0 ? static_cast<int32_t>(live.anchor_y) : static_cast<int32_t>(y);
                    if (!is_anchor_observed(ax, ay)) {
                        // Edge tile of an unobserved food pile: treat as visible solid tile without leaking its unseen anchor/units.
                        live.is_food = false;
                        live.interactive_id = sim::TILE_EMPTY;
                        live.anchor_x = -1;
                        live.anchor_y = -1;
                        live.static_solid = true;
                    }
                }
                if (cell_map_changed(dst, live)) {
                    dst = live;
                    map_dirty = true;
                } else {
                    dst.timer_ticks = live.timer_ticks;
                    dst.flags = live.flags;
                }
            } else {
                // Explored Shroud (1): retain remembered static terrain/bridges/anthills/food from the last
                // Active Vision tick. Clear ephemeral live-only overlays (power-ups, enemy/neutral bombs & fires)
                // and sync ONLY own/allied bombs & fires. NEVER read hidden enemy state from src_grid!
                const sim::TileCell before = dst;
                if (dst.has_powerup() && ever_visible_[idx] != 0u) {
                    clear_ephemeral_overlay(dst);
                } else if (dst.has_bomb() && !is_friendly_owner(dst.interactive_owner, ally)) {
                    clear_ephemeral_overlay(dst);
                } else if (dst.has_fire() && !is_friendly_owner(dst.interactive_owner, ally)) {
                    clear_ephemeral_overlay(dst);
                }

                // Sync own/allied bombs and fire walls on Shroud (player always sees their own/allied structures).
                const sim::TileCell& src = src_grid.get_cell(x, y);
                const bool src_friendly_bomb = src.has_bomb() && is_friendly_owner(src.interactive_owner, ally);
                const bool src_friendly_fire = src.has_fire() && is_friendly_owner(src.interactive_owner, ally);
                const bool dst_friendly_bomb = dst.has_bomb() && is_friendly_owner(dst.interactive_owner, ally);
                const bool dst_friendly_fire = dst.has_fire() && is_friendly_owner(dst.interactive_owner, ally);
                if (src_friendly_bomb) {
                    dst.interactive_id = src.interactive_id;
                    dst.interactive_owner = src.interactive_owner;
                    dst.timer_ticks = src.timer_ticks;
                } else if (src_friendly_fire) {
                    dst.interactive_id = src.interactive_id;
                    dst.interactive_owner = src.interactive_owner;
                    dst.timer_ticks = src.timer_ticks;
                    dst.static_solid = true;
                } else if (dst_friendly_bomb || dst_friendly_fire) {
                    clear_ephemeral_overlay(dst);
                }

                if (cell_map_changed(before, dst)) {
                    map_dirty = true;
                }
            }
        }
    }

    // 2. Discover anthills strictly when at least one tile of the 4x4 mound is in Active Vision (2).
    for (const assets::AnthillSpawn& ah : src_grid.anthills()) {
        if (ah.team_id >= sim::MAX_PLAYERS) continue;
        const uint8_t bit = static_cast<uint8_t>(1u << ah.team_id);
        if ((known_hills_mask_ & bit) != 0u) continue;
        bool seen = false;
        const int32_t bx = static_cast<int32_t>(ah.x);
        const int32_t by = static_cast<int32_t>(ah.y);
        for (int32_t dy = 0; dy <= 3 && !seen; ++dy) {
            for (int32_t dx = 0; dx <= 3 && !seen; ++dx) {
                if (is_vis(bx + dx, by + dy)) seen = true;
            }
        }
        if (seen) {
            known_hills_mask_ = static_cast<uint8_t>(known_hills_mask_ | bit);
            grid_.anthills_mut().push_back(ah);
            map_dirty = true;
        }
    }

    // 3. Update observed food objects strictly when their anchor tile is in Active Vision (2).
    //    Objects whose anchor is Unexplored (0) or Shroud (1) are NEVER added or mutated here.
    const std::vector<sim::FoodObject>& sim_foods = src_grid.food_objects();
    std::vector<sim::FoodObject>& fog_foods = grid_.food_objects_mut();
    for (size_t i = 0; i < sim_foods.size(); ++i) {
        const sim::FoodObject& sf = sim_foods[i];
        const int32_t ax = static_cast<int32_t>(sf.col);
        const int32_t ay = static_cast<int32_t>(sf.row);
        if (!is_vis(ax, ay)) continue;

        const uint32_t sim_idx = static_cast<uint32_t>(i);
        const auto it = sim_to_fog_food_.find(sim_idx);
        const bool is_lunchbox = src_grid.has_lunchbox_at(sim::TileCoord{ax, ay});
        const uint16_t shown_val = is_lunchbox ? kLunchboxNominalValue : sf.value;
        if (it == sim_to_fog_food_.end()) {
            if (sf.remaining == 0u) continue;
            sim::FoodObject copy = sf;
            copy.value = shown_val;
            const uint32_t fog_idx = static_cast<uint32_t>(fog_foods.size());
            fog_foods.push_back(std::move(copy));
            sim_to_fog_food_.emplace(sim_idx, fog_idx);
            map_dirty = true;
        } else {
            sim::FoodObject& ff = fog_foods[it->second];
            const bool emptied_or_refilled = (ff.remaining == 0u) != (sf.remaining == 0u);
            if (ff.remaining != sf.remaining || ff.value != shown_val) {
                ff.remaining = sf.remaining;
                ff.value = shown_val;
                if (emptied_or_refilled) map_dirty = true;
            }
        }
    }

    // 4. Discover static flower droppers strictly when their plant or drop tile is in Active Vision (2).
    const sim::WorldState& ws = sim.get_world_state();
    for (const sim::FlowerDropperSnapshot& fd : ws.flower_droppers) {
        if (!sim.initial_layout() && !is_vis(fd.x, fd.y) && !is_vis(fd.drop_x, fd.drop_y)) continue;
        const bool already = std::any_of(known_flowers_.begin(), known_flowers_.end(), [&](const sim::FlowerDropperSnapshot& k) {
            return k.x == fd.x && k.y == fd.y && k.drop_x == fd.drop_x && k.drop_y == fd.drop_y;
        });
        if (!already) {
            sim::FlowerDropperSnapshot sanitized{};
            sanitized.x = fd.x;
            sanitized.y = fd.y;
            sanitized.drop_x = fd.drop_x;
            sanitized.drop_y = fd.drop_y;
            sanitized.is_dropping = false;
            sanitized.powerup_type = 0u;
            sanitized.drop_elapsed_ms = 0u;
            known_flowers_.push_back(sanitized);
            map_dirty = true;
        }
    }

    if (map_dirty) {
        map_ = MapInfo(grid_, known_flowers_);
    }
}

}  // namespace ants::ai
