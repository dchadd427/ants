#pragma once

#include <algorithm>
#include "ants_sim/sim_engine.hpp"

namespace ants::app {

// One generation per match start (including replay restarts). Only observations
// from the confirmed timeline persist. A predicted frame can never seed memory.
class VisualFogMemory {
    // Store only observed overlays and solid tiles. Empty ground on extended maps would
    // otherwise cost four extra full-sized grids even in unexplored areas.
    struct Observation {
        size_t index;
        sim::TileCell cell;
    };
    std::array<std::vector<Observation>, sim::MAX_PLAYERS> seen_;
    std::vector<uint32_t> defaults_;
    sim::WorldState picture_;

    static bool friendly(const sim::WorldState& w, uint8_t team, const sim::TileCell& c) {
        return (c.has_fire() || c.has_bomb()) && w.are_allies(team, c.interactive_owner);
    }

public:
    void reset(const sim::WorldState& initial) {
        defaults_.clear();
        for (auto& cells : seen_) cells.clear();
        for (uint32_t i = 0; i < initial.cells.size(); ++i) {
            if (initial.cells[i].has_powerup()) defaults_.push_back(i);
        }
        for (const auto& f : initial.flower_droppers) {
            if (f.drop_x >= 0 && f.drop_y >= 0 && static_cast<uint32_t>(f.drop_x) < initial.width &&
                static_cast<uint32_t>(f.drop_y) < initial.height) {
                defaults_.push_back(static_cast<uint32_t>(f.drop_y) * initial.width + static_cast<uint32_t>(f.drop_x));
            }
        }
    }

    void observe(const sim::WorldState& w, uint8_t team, const std::vector<uint8_t>& visibility) {
        if (team >= seen_.size() || visibility.size() != w.cells.size()) return;
        auto& cells = seen_[team];
        // Drop observations on re-scout, including tiles that are now empty.
        cells.erase(std::remove_if(cells.begin(), cells.end(), [&](const Observation& old) {
            return old.index >= visibility.size() || visibility[old.index] != 1 ||
                   friendly(w, team, old.cell) || friendly(w, team, w.cells[old.index]);
        }), cells.end());
        for (size_t i = 0; i < visibility.size(); ++i) {
            if (visibility[i] < 2 || (w.cells[i].is_empty_overlay() && !w.cells[i].static_solid)) continue;
            cells.push_back({i, w.cells[i]});
            cells.back().cell.occupant_ant_id = -1;
        }
    }

    void begin(const sim::SimulationEngine& engine) {
        reset(engine.get_world_state());
        record(engine);
    }

    void record(const sim::SimulationEngine& engine) {
        if (!engine.is_tactical_fog()) return;
        for (uint8_t team = 0; team < sim::MAX_PLAYERS; ++team) {
            const auto& vis = engine.team_visibility_grid(team);
            if (!vis.empty()) observe(engine.get_world_state(), team, vis);
        }
    }

    const sim::WorldState& project(const sim::WorldState& w, uint8_t team) {
        if (!w.fog_of_war_enabled) return w;
        picture_ = w;
        picture_.default_hat_spawns = defaults_;
        if (!w.fog_tactical) return picture_;
        picture_.visual_fog_memory = true;
        const auto visibility = [&](size_t i) {
            if (i < w.fog_visibility.size()) return w.fog_visibility[i];
            return w.tile_visibility(static_cast<int32_t>(i % w.width), static_cast<int32_t>(i / w.width));
        };
        for (size_t i = 0; i < w.cells.size(); ++i) {
            const auto vis = visibility(i);
            auto& c = picture_.cells[i];
            if (vis >= 2 || (vis && friendly(w, team, c))) continue;
            // Unobserved cells retain only immutable ground.
            c = {};
            c.terrain_id = w.cells[i].terrain_id;
            c.terrain_type = w.cells[i].terrain_type;
            c.surface_type = w.cells[i].surface_type;
            c.is_mud = w.cells[i].is_mud;
        }
        if (team < seen_.size()) {
            for (const auto& old : seen_[team]) {
                if (old.index < w.cells.size() && visibility(old.index) == 1 &&
                    !friendly(w, team, old.cell) && !friendly(w, team, w.cells[old.index]))
                    picture_.cells[old.index] = old.cell;
            }
        }
        return picture_;
    }
};

inline const assets::AnthillSpawn* hill_at(const sim::WorldState& world, int32_t tx, int32_t ty) {
    for (const auto& base : world.anthills) {
        if (tx >= base.x && tx < base.x + 4 && ty >= base.y && ty < base.y + 4) return &base;
    }
    return nullptr;
}

// Raw HUD callers without a projected snapshot must fail closed in shroud.
inline sim::TileCell fog_target_cell(const sim::WorldState& w, sim::TileCoord t, uint8_t team) {
    if (t.x < 0 || t.y < 0 || static_cast<uint32_t>(t.x) >= w.width || static_cast<uint32_t>(t.y) >= w.height) return {};
    const size_t i = static_cast<size_t>(t.y) * w.width + static_cast<size_t>(t.x);
    if (i >= w.cells.size() || !w.is_tile_revealed(t.x, t.y)) return {};
    const auto& c = w.cells[i];
    if (w.visual_fog_memory || w.is_tile_visible(t.x, t.y) ||
        ((c.has_fire() || c.has_bomb()) && w.are_allies(team, c.interactive_owner))) return c;
    return {};
}

inline bool fog_open_ground(const sim::TileCell& c) {
    return c.is_empty_overlay() && !c.static_solid && !c.is_obstacle() && c.terrain_type != sim::TERRAIN_WATER;
}

} // namespace ants::app
