#include "deck_projection.hpp"
// The pointer model of the match screen (Ants.exe INPUT task): the cursor decision table (FUN_01026aa3), the ant under the pointer
// (FUN_01026904 / FUN_01026a39), the release of the left button with its rubber band (FUN_01027530), the click by cursor mode
// (FUN_010277f4), the right button (FUN_01027b51), the group order dispatch (FUN_010287b5) and the command pedestals (FUN_010274be /
// FUN_01028d30 / FUN_01028ee0). docs/GAME_REVERSE_ENGINEERING.md 5.44.
#include "ants_app/hud.hpp"

#include <algorithm>
#include <string>

#include "ants_app/group_order_sort.hpp"
#include "ants_app/health_changes.hpp"
#include "ants_net/sequencer.hpp"
#include "ants_sim/game_strings.hpp"
#include "ants_sim/group_special.hpp"

namespace ants::app {

namespace {

// (The pedestal slot rectangles, FUN_01028d30, half-open, are the three pedestal buttons' rectangles that the layout places: HUD::in_slot, hud.cpp)

const assets::AnthillSpawn* hill_at(const sim::WorldState& world, int32_t tx, int32_t ty) {
    for (const auto& base : world.anthills) {
        if (tx >= base.x && tx < base.x + 4 && ty >= base.y && ty < base.y + 4) return &base;
    }
    return nullptr;
}

sim::TileCoord nudge_outside_hill(const sim::Grid& grid, const assets::AnthillSpawn& hill, sim::TileCoord tile) {
    const int32_t bx = static_cast<int32_t>(hill.x);
    const int32_t by = static_cast<int32_t>(hill.y);
    sim::TileCoord best = tile;
    int32_t best_dist = 0x7fffffff;
    for (int32_t y = by - 1; y <= by + 4; ++y) {
        for (int32_t x = bx - 1; x <= bx + 4; ++x) {
            if (x >= bx && x <= bx + 3 && y >= by && y <= by + 3) continue;
            const sim::TileCoord c{x, y};
            if (!grid.in_bounds(c)) continue;
            const int32_t dx = x - tile.x;
            const int32_t dy = y - tile.y;
            const int32_t d2 = dx * dx + dy * dy;
            if (d2 < best_dist) {
                best_dist = d2;
                best = c;
            }
        }
    }
    return best;
}

}  // namespace

// ------------------------------------------------------------------------------------------------
// Panel mode and the selection's type
// ------------------------------------------------------------------------------------------------

HUD::PanelMode HUD::panel_mode(const sim::WorldState& world) const {
    if (selected_base_team_id_ >= 0) return PanelMode::Base;
    size_t own = 0;
    for (uint32_t id : selected_ant_ids_) {
        for (const auto& a : world.ants) {
            if (a.id == id && a.player_id == local_player_id_) { ++own; break; }
        }
    }
    // [54ec] is stored, not counted: a shift add or a shift drag sets panel 4 even when the ant it adds is the one that was already selected, and only
    // the next selection operation changes it (FUN_01027f07 is called with the mode, never with a count). Panel 4 beats the ant count of 1.
    if (own == 1) return is_multi_select_mode_ ? PanelMode::Ants : PanelMode::OneAnt;
    if (own > 1) return PanelMode::Ants;
    if (selected_ant_id_ != 0) {                       // an ant of another player under inspection
        for (const auto& a : world.ants) {
            if (a.id == selected_ant_id_) return a.player_id == local_player_id_ ? PanelMode::OneAnt : PanelMode::Other;
        }
    }
    return PanelMode::None;
}

size_t HUD::selected_own_count(const sim::WorldState& world) const {
    size_t own = 0u;
    for (uint32_t id : selected_ant_ids_) {
        for (const auto& a : world.ants) {
            if (a.id == id && a.player_id == local_player_id_) {
                ++own;
                break;
            }
        }
    }
    if (own == 0u && selected_ant_id_ != 0u && selected_base_team_id_ < 0) {
        for (const auto& a : world.ants) {
            if (a.id == selected_ant_id_ && a.player_id == local_player_id_) {
                return 1u;
            }
        }
    }
    return own;
}

bool HUD::homogeneous_type(const sim::WorldState& world, sim::AntType& type, bool for_orders) const {
    bool any = false;
    for (uint32_t id : selected_ant_ids_) {
        for (const auto& a : world.ants) {
            if (a.id != id || a.player_id != local_player_id_) continue;
            sim::AntType t = a.type;
            // FUN_0100f9cb with flag 1 (0x100f9d5 - 0x100fa27): for an OWN type of Bomber, Fire or Swimmer (+0x54 = 1, 2, 5) the answer is 0 unless the action (+0xe4) is 0, 1 or 3
            // (and unless the clock of +0x4c, the dead cooldown of 0 ms, differs: not modelled, the same millisecond of the original's wall clock); every other ant, a default-type
            // worker included (its own type is 0), takes the flag 0 path
            if (for_orders && (a.raw_type == sim::AntType::Bomber || a.raw_type == sim::AntType::Fire || a.raw_type == sim::AntType::Swimmer) &&
                !(a.action == 0 || a.action == 1 || a.action == 3)) {
                t = sim::AntType::Worker;
            }
            if (!any) { type = t; any = true; }
            else if (t != type) return false;
            break;
        }
    }
    return any;
}

// ------------------------------------------------------------------------------------------------
// The ant under the pointer
// ------------------------------------------------------------------------------------------------

const sim::AntSnapshot* HUD::pick_ant_at(const sim::WorldState& world, int32_t world_x, int32_t world_y,
                                         const ViewportCamera* camera) const {
    const sim::AntSnapshot* hit = nullptr;
    int64_t best_d2 = 0;
    const bool has_elev = (camera != nullptr && camera->has_elevation());
    const int32_t max_dy = camera && camera->overscroll_px > 0
        ? 1 + (camera->ant_top_offset(true) + (has_elev ? static_cast<int32_t>(144.0f * camera->pitch().lift) : 0)) / 32
        : (has_elev ? 5 : 1);
    const int32_t base_tx = world_x / 32;
    const int32_t base_ty = world_y / 32;
    for (int32_t dy = -1; dy <= max_dy; ++dy) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            for (const auto& ant : world.ants) {
                if (ant.tile_x != base_tx + dx || ant.tile_y != base_ty + dy) continue;     // the occupant registered on the scanned tile
                if (world.fog_of_war_enabled && world.fog_tactical &&
                    !health::ant_drawn(world, local_player_id_, ant)) {
                    continue;
                }
                const int32_t vis_px = has_elev ? deck_pixel_x(*camera, ant.px, ant.py) : ant.px;
                const int32_t lift = has_elev ? camera->elevation_lift_px(vis_px, ant.py) : 0;
                const int32_t vis_py = ant.py - lift;
                const bool combat = (ant.raw_type == sim::AntType::Combat);          // the ant's own type field (cmp word ptr [ecx + 0x54], 4 at 0x1026a3d), not the getter
                const int32_t left = vis_px - (combat ? 24 : 20);
                const int32_t right = vis_px + (combat ? 24 : 20);
                const int32_t top = vis_py - (camera ? camera->ant_top_offset(combat) : (combat ? 38 : 32));
                const int32_t bottom = vis_py + 16;
                if (world_x >= left && world_x < right && world_y >= top && world_y < bottom) {
                    const int32_t center_y = (top + bottom) / 2;
                    const int64_t ox = static_cast<int64_t>(world_x) - static_cast<int64_t>(vis_px);
                    const int64_t oy = static_cast<int64_t>(world_y) - static_cast<int64_t>(center_y);
                    const int64_t d2 = ox * ox + oy * oy;
                    if (hit == nullptr || d2 <= best_d2) {
                        best_d2 = d2;
                        hit = &ant;
                    }
                }
            }
        }
    }
    return hit;
}

const sim::AntSnapshot* HUD::pick_attackable_enemy_at(const sim::WorldState& world, int32_t world_x, int32_t world_y,
                                                      const ViewportCamera* camera) const {
    const uint8_t ally = local_player_id_ < world.player_alliances.size() ? world.player_alliances[local_player_id_] : uint8_t{255};
    const sim::AntSnapshot* hit = nullptr;
    int64_t best_d2 = 0;
    const bool has_elev = (camera != nullptr && camera->has_elevation());
    const int32_t max_dy = camera && camera->overscroll_px > 0
        ? 1 + (camera->ant_top_offset(true) + (has_elev ? static_cast<int32_t>(144.0f * camera->pitch().lift) : 0)) / 32
        : (has_elev ? 5 : 1);
    const int32_t base_tx = world_x / 32;
    const int32_t base_ty = world_y / 32;
    for (int32_t dy = -1; dy <= max_dy; ++dy) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            for (const auto& ant : world.ants) {
                if (ant.tile_x != base_tx + dx || ant.tile_y != base_ty + dy) continue;
                if (ant.player_id == local_player_id_) continue;
                if (ally < sim::MAX_PLAYERS && ant.player_id == ally) continue;
                if (hill_at(world, ant.tile_x, ant.tile_y) != nullptr) continue;
                if (world.fog_of_war_enabled && world.fog_tactical &&
                    !health::ant_drawn(world, local_player_id_, ant)) {
                    continue;
                }
                const int32_t vis_px = has_elev ? deck_pixel_x(*camera, ant.px, ant.py) : ant.px;
                const int32_t lift = has_elev ? camera->elevation_lift_px(vis_px, ant.py) : 0;
                const int32_t vis_py = ant.py - lift;
                const bool combat = (ant.raw_type == sim::AntType::Combat);
                const int32_t left = vis_px - (combat ? 24 : 20);
                const int32_t right = vis_px + (combat ? 24 : 20);
                const int32_t top = vis_py - (camera ? camera->ant_top_offset(combat) : (combat ? 38 : 32));
                const int32_t bottom = vis_py + 16;
                if (world_x >= left && world_x < right && world_y >= top && world_y < bottom) {
                    const int32_t center_y = (top + bottom) / 2;
                    const int64_t ox = static_cast<int64_t>(world_x) - static_cast<int64_t>(vis_px);
                    const int64_t oy = static_cast<int64_t>(world_y) - static_cast<int64_t>(center_y);
                    const int64_t d2 = ox * ox + oy * oy;
                    if (hit == nullptr || d2 <= best_d2) {
                        best_d2 = d2;
                        hit = &ant;
                    }
                }
            }
        }
    }
    return hit;
}

const sim::AntSnapshot* HUD::pick_ant_for_action(const sim::WorldState& world, int32_t world_x, int32_t world_y,
                                                 PanelMode panel, bool allow_attack_priority,
                                                 const ViewportCamera* camera) const {
    const sim::AntSnapshot* ant = pick_ant_at(world, world_x, world_y, camera);
    if (!allow_attack_priority || ant == nullptr) return ant;
    if (panel != PanelMode::OneAnt && panel != PanelMode::Ants) return ant;
    const bool elevated = (camera != nullptr && camera->has_elevation());
    const int32_t check_tx = elevated ? ant->tile_x : (world_x / 32);
    const int32_t check_ty = elevated ? ant->tile_y : (world_y / 32);
    const uint8_t ally = local_player_id_ < world.player_alliances.size() ? world.player_alliances[local_player_id_] : uint8_t{255};
    const assets::AnthillSpawn* click_hill = hill_at(world, check_tx, check_ty);
    bool can_upgrade = false;
    if (ant->player_id == local_player_id_) {
        const bool already_selected = (ant->id == selected_ant_id_) ||
            std::find(selected_ant_ids_.begin(), selected_ant_ids_.end(), ant->id) != selected_ant_ids_.end();
        // On an own-hill edge pixel (e.g. an enemy's upper/right click box overhanging own hill row by+3 or col bx),
        // evaluate_cursor_with_shift turns any own ant into own-hill Move rather than Select anyway, so prefer an
        // overlapping attackable off-hill enemy rather than accidentally sending selected ants home (Issue #226).
        const bool on_own_hill_click = (click_hill != nullptr && click_hill->team_id == local_player_id_);
        can_upgrade = already_selected || on_own_hill_click;
    } else if (ally < sim::MAX_PLAYERS && ant->player_id == ally) {
        can_upgrade = true;
    } else if (hill_at(world, ant->tile_x, ant->tile_y) != nullptr) {
        can_upgrade = true;
    }
    if (!can_upgrade) return ant;
    if (const sim::AntSnapshot* enemy = pick_attackable_enemy_at(world, world_x, world_y, camera)) {
        return enemy;
    }
    return ant;
}

// ------------------------------------------------------------------------------------------------
// The rubber band and the cursor (FUN_0102653f / FUN_01026aa3)
// ------------------------------------------------------------------------------------------------

HUD::BandRect HUD::band_rect() const noexcept {
    // p0 is the press point, p1 the pointer kept 1 px inside the view (16, 21) - (458, 461) of the original: x in [17, 457], y in [22, 460]
    const LayoutRect view = layout_.view();
    const int32_t px = std::clamp(drag_curr_x_, view.x + 1, view.right() - 1);
    const int32_t py = std::clamp(drag_curr_y_, view.y + 1, view.bottom() - 1);
    BandRect b{std::min(drag_start_x_, px), std::min(drag_start_y_, py), std::max(drag_start_x_, px), std::max(drag_start_y_, py)};
    if (b.right == b.left) { --b.left; ++b.right; }           // InflateRect(1, 0) / (0, 1): a stationary press is a 2 x 2 dot
    if (b.bottom == b.top) { --b.top; ++b.bottom; }
    return b;
}

bool HUD::special_target(const sim::SimulationEngine* query, const sim::WorldState& world, sim::TileCoord tile, PanelMode panel) const {
    // ([54fc] == 2 && FUN_01026f91(tile, 0)) || (panel == 3 && FUN_01026f91(tile, 1)); the type is the selection's common type with flag 1 (FUN_010282e0(1) at 0x1026f9d, the first
    // thing FUN_01026f91 does): a Bomber, Fire or Swimmer ant that is busy counts as a worker, which has no special target
    sim::AntType type = sim::AntType::Worker;
    if (query == nullptr || !homogeneous_type(world, type, true)) return false;
    const uint8_t ally = local_player_id_ < world.player_alliances.size() ? world.player_alliances[local_player_id_] : uint8_t{255};
    if (type == sim::AntType::Thief && ally < sim::MAX_PLAYERS) {
        if (const assets::AnthillSpawn* hill = hill_at(world, tile.x, tile.y); hill != nullptr && hill->team_id == ally) return false;
    }
    if (world.fog_of_war_enabled && world.fog_tactical && !world.is_tile_visible(tile.x, tile.y) &&
        query->grid().in_bounds(tile)) {
        const auto& cell = query->grid().get_cell(tile);
        const bool allied_owner = cell.interactive_owner < sim::MAX_PLAYERS &&
                                  world.are_allies(local_player_id_, cell.interactive_owner);
        // Never leak hidden enemy bombs under Shroud: match plain-ground cursor (Move when unlatched, Target when latched).
        if (cell.has_bomb() && !allied_owner && (type == sim::AntType::Bomber || type == sim::AntType::Fire)) {
            return slot_latched_[1];
        }
    }
    if (slot_latched_[1] && query->is_special_target_valid(type, tile, false, local_player_id_)) return true;
    if (panel == PanelMode::Ants && type == sim::AntType::Thief && selected_own_count(world) >= 2u &&
        query->is_special_target_valid(type, tile, true, local_player_id_)) {
        return true;
    }
    return panel == PanelMode::OneAnt && query->is_special_target_valid(type, tile, true, local_player_id_);
}

// The point is in the view and on the map: a map that is smaller than the view on an axis is centred in it (the camera's origin is negative there) and the view shows black around it
bool HUD::over_ground(int32_t x, int32_t y, const ViewportCamera& camera, const sim::Grid& grid,
                      const sim::WorldState* projected_units) const noexcept {
    if (!over_map(x, y)) return false;
    int32_t world_x = 0;
    int32_t world_y = 0;
    camera.pick_ground_at_offset(x - layout_.view().x, y - layout_.view().y, world_x, world_y);
    if (world_x >= 0 && world_y >= 0 && world_x < static_cast<int32_t>(grid.width()) * 32 &&
        world_y < static_cast<int32_t>(grid.height()) * 32) return true;
    // The head of a unit on a cliff can be silhouetted against the sky.
    if (!projected_units || camera.overscroll_px == 0) return false;
    const auto* ant = pick_ant_at(*projected_units, camera.world_x_at(x - camera.view_x),
                                  camera.world_y_at(y - camera.view_y), &camera);
    return ant && (!projected_units->fog_of_war_enabled || projected_units->is_tile_revealed(ant->tile_x, ant->tile_y));
}

CursorType HUD::evaluate_cursor(int32_t screen_x, int32_t screen_y, const sim::WorldState& world, const sim::Grid& grid,
                                const ViewportCamera& camera) const {
    return evaluate_cursor_with_shift(screen_x, screen_y, world, grid, camera, false);
}

CursorType HUD::evaluate_cursor_with_shift(int32_t screen_x, int32_t screen_y, const sim::WorldState& world, const sim::Grid& grid,
                                           const ViewportCamera& camera, bool shift) const {
    // 1. A dialog is open: the cursor code does not run (FUN_0102653f hands the pointer to the dialog), and every dialog window set cursor mode 1, the normal arrow, when it
    // was attached (the thunk 0x101279a = FUN_01027e65(1, 0) in slot +0x20 of all 15 window vtables, called by AddChild 0x102f977), and nothing that runs while it is open
    // writes another mode: the pointer over a dialog is always the arrow, whatever it was before (a scroll arrow, the attack crosshair); the next input run after the
    // dialog closed decides again
    if (is_modal_open() && !countdown_takes_camera()) {
        current_cursor_ = CursorType::Normal;
        return current_cursor_;
    }

    // 2. The eight edge strips (mode 6): the scroll arrows (edge_scroll.hpp); not while edge scroll is disabled, a button is captured, or hovering an interactive 3D HUD panel
    if (!edge_scroll_disabled_ && !is_input_captured() && !(modern_3d_hud_ && hud_3d_.shields_edge_scroll(screen_x, screen_y))) {
        const EdgeScroll strip = edge_step(camera, screen_x, screen_y, 0, static_cast<int32_t>(grid.width()), static_cast<int32_t>(grid.height()));
        if (strip.dir >= 0) {
            static const CursorType kArrows[8] = {CursorType::ScrollN, CursorType::ScrollNE, CursorType::ScrollE, CursorType::ScrollSE,
                                                  CursorType::ScrollS, CursorType::ScrollSW, CursorType::ScrollW, CursorType::ScrollNW};
            current_cursor_ = kArrows[strip.dir];
            return current_cursor_;
        }
    }
    if (modern_3d_hud_ && hud_3d_.shields_point(screen_x, screen_y)) {
        current_cursor_ = CursorType::Normal;
        return current_cursor_;
    }

    if (countdown_takes_camera()) {                                                           // the countdown card: the picture is not a place to click, the pointer over it is the plain arrow
        current_cursor_ = CursorType::Normal;
        return current_cursor_;
    }

    if (view_only_) {                                                                         // replay / live spectate: hovering a revealed anthill shows Select to inspect remaining eggs; everything else is Normal
        if (over_ground(screen_x, screen_y, camera, grid)) {
            int32_t wx = 0;
            int32_t wy = 0;
            camera.pick_ground_at_offset(screen_x - layout_.view().x, screen_y - layout_.view().y, wx, wy);
            const int32_t tx = wx / 32;
            const int32_t ty = wy / 32;
            const bool fogged = world.fog_of_war_enabled && !world.is_tile_revealed(tx, ty);
            if (!fogged && hill_at(world, tx, ty) != nullptr) {
                current_cursor_ = CursorType::Select;
                return current_cursor_;
            }
        }
        current_cursor_ = CursorType::Normal;
        return current_cursor_;
    }

    // 3. Outside the map rectangle (16, 21) - (458, 461) of the original: the plain pointer. So it is over the black around a map that is smaller than the view (a 16 x 16 map in the
    //    16:9 view is centred in it): there is no ground under the pointer there
    if (!over_ground(screen_x, screen_y, camera, grid, &world)) {
        current_cursor_ = CursorType::Normal;
        return current_cursor_;
    }

    // 4. A rubber band of more than 4 px (it only exists while no pedestal is latched): the plain pointer (0x1026d98)
    if (is_dragging_ && !slot_latched_[0] && !slot_latched_[1]) {
        const BandRect b = band_rect();
        if (b.right - b.left > 4 || b.bottom - b.top > 4) {
            current_cursor_ = CursorType::Normal;
            return current_cursor_;
        }
    }
    if (special_paint_.active()) {
        current_cursor_ = CursorType::Target;
        return current_cursor_;
    }

    // 5. By panel mode
    const int32_t off_x = screen_x - layout_.view().x;
    const int32_t off_y = screen_y - layout_.view().y;
    const int32_t raw_x = camera.world_x_at(off_x);
    const int32_t raw_y = camera.world_y_at(off_y);
    int32_t world_x = raw_x;
    int32_t world_y = raw_y;
    camera.pick_ground_at_offset(off_x, off_y, world_x, world_y);
    const PanelMode panel = panel_mode(world);
    const auto* ant = pick_ant_for_action(world, raw_x, raw_y, panel, !shift, &camera);
    const bool projected = ant && camera.overscroll_px > 0 && camera.pitch().scale < 1.0f;
    const int32_t tx = projected ? ant->tile_x : world_x / 32;
    const int32_t ty = projected ? ant->tile_y : world_y / 32;
    const bool fogged = world.fog_of_war_enabled && !world.is_tile_revealed(tx, ty);
    if (fogged) ant = nullptr;
    const assets::AnthillSpawn* hill = hill_at(world, tx, ty);

    if (panel != PanelMode::OneAnt && panel != PanelMode::Ants) {                            // panels 1, 2, 5
        if (fogged) current_cursor_ = CursorType::Normal;
        else if (ant != nullptr || hill != nullptr) current_cursor_ = CursorType::Select;
        else current_cursor_ = CursorType::Normal;
        return current_cursor_;
    }

    // panels 3 and 4 (own ants selected)
    if (fogged) {
        current_cursor_ = CursorType::Move;
        return current_cursor_;
    }
    if (grid.food_object_at_cell(sim::TileCoord{tx, ty}) >= 0) {                              // the object flag: food, lunchbox included
        current_cursor_ = CursorType::Food;
        return current_cursor_;
    }
    const uint8_t ally = local_player_id_ < world.player_alliances.size() ? world.player_alliances[local_player_id_] : uint8_t{255};
    const bool foe_off_hill = ant != nullptr && ant->player_id != local_player_id_ &&
                              !(ally < sim::MAX_PLAYERS && ant->player_id == ally) &&
                              hill_at(world, ant->tile_x, ant->tile_y) == nullptr;
    if (hill != nullptr && hill->team_id == local_player_id_ && !foe_off_hill) {              // an own hill beats an ant on the tile (and own/allied ants overlapping its edge)
        current_cursor_ = CursorType::Move;
        return current_cursor_;
    }
    if (ant != nullptr) {
        if (ant->player_id == local_player_id_) current_cursor_ = CursorType::Select;
        else if (ally < sim::MAX_PLAYERS && ant->player_id == ally) current_cursor_ = CursorType::Move;
        else if (hill_at(world, ant->tile_x, ant->tile_y) != nullptr) current_cursor_ = CursorType::Move;  // an enemy ant standing on a hill tile: move
        else current_cursor_ = CursorType::Attack;
        return current_cursor_;
    }
    // no ant: a valid special target shows the target cursor
    if (special_target(sim_query_, world, sim::TileCoord{tx, ty}, panel)) {
        current_cursor_ = CursorType::Target;
        return current_cursor_;
    }
    current_cursor_ = (hill != nullptr) ? CursorType::Select : CursorType::Move;              // another player's hill: select, else move
    return current_cursor_;
}

// ------------------------------------------------------------------------------------------------
// Orders (FUN_010287b5)
// ------------------------------------------------------------------------------------------------

void HUD::flash_pedestal(int slot) noexcept {
    if (slot < 0 || slot > 2) return;
    const uint32_t now = ticks_fn_ ? ticks_fn_() : ants::app::sdl::ticks_ms();
    btnpush_until_ms_[slot] = now + 125;                      // BTNPUSH (FUN_01028ffe): pressed for 125 ms
}

// After an accepted order (0x1027883 / 0x1027a31 / 0x1027a82): a latched pedestal of the order's kind pops up, otherwise the pedestal of the
// kind flashes. Move: slot 1 (kind 1). Special: slot 2 (its kind). Attack: slot 1 when latched; slot 2 when latched and it is the attack
// pedestal (a combat ant), any other latched slot 2 stays and the move pedestal flashes; unlatched: the attack pedestal of a combat ant, else move.
void HUD::order_feedback(bool special, bool attack) {
    // A flash is BTNPUSH: the pedestal shows its pressed clip (butXXX2d), whose first frame carries the click (89); a latched pedestal that pops up
    // is replaced by the up picture and stays silent (LI NEW-3). The click follows the voice of the order (the group order speaks first).
    const auto flash_with_click = [this](int slot) {
        play_sfx(sim::SoundID::NavButtonClick);
        flash_pedestal(slot);
    };
    if (!attack && special) {
        if (slot_latched_[1]) slot_latched_[1] = false; else flash_with_click(1);
        return;
    }
    if (!attack) {
        if (slot_latched_[0]) slot_latched_[0] = false; else flash_with_click(0);
        return;
    }
    const bool slot2_is_attack = slot2_attack_kind_;
    if (slot_latched_[0]) slot_latched_[0] = false;
    else if (slot_latched_[1]) {
        if (slot2_is_attack) slot_latched_[1] = false; else flash_with_click(0);
    } else {
        flash_with_click(slot2_is_attack ? 1 : 0);
    }
}

uint32_t HUD::order_selected(sim::SimulationEngine& sim, sim::TileCoord tile, bool special, bool attack) {
    const auto& world = sim.get_world_state();                      // (the engine that the order meets: never the picture's own world)
    std::vector<uint32_t> raw = selected_ant_ids_;
    if (raw.empty() && selected_ant_id_ != 0) raw.push_back(selected_ant_id_);
    std::vector<uint32_t> targets;
    for (uint32_t aid : raw) {
        for (const auto& a : world.ants) {
            if (a.id == aid && a.player_id == local_player_id_ && a.hp > 0 && !a.is_drowning) {
                targets.push_back(aid);
                break;
            }
        }
    }
    if (targets.empty()) return 0;

    // The kind of the second pedestal decides part of the feedback: a combat ant's ability pedestal is the attack pedestal (kind 3)
    sim::AntType common = sim::AntType::Worker;
    slot2_attack_kind_ = panel_mode(world) == PanelMode::OneAnt && homogeneous_type(world, common) && common == sim::AntType::Combat;     // panel 4 has no slot 2

    // Teams are locked for the whole match: never break an alliance or attack/raid a teammate.
    // Ordering onto an allied ant or allied anthill is treated as a plain walk command (ants_sim
    // automatically routes to the next available tile around an occupied ally tile; for an allied
    // anthill we nudge the target just outside the 4x4 hill footprint so ants walk next to it).
    const uint8_t ally = local_player_id_ < world.player_alliances.size() ? world.player_alliances[local_player_id_] : uint8_t{255};
    if (ally < sim::MAX_PLAYERS) {
        const assets::AnthillSpawn* allied_hill = hill_at(world, tile.x, tile.y);
        if (allied_hill != nullptr && allied_hill->team_id == ally) {
            attack = false;
            special = false;
            tile = nudge_outside_hill(sim.grid(), *allied_hill, tile);
        } else if (attack) {
            bool at_ally = false;
            for (const auto& a : world.ants) at_ally = at_ally || (a.player_id == ally && a.tile_x == tile.x && a.tile_y == tile.y);
            const sim::WorldState& drawn = world_of(sim);
            if (&drawn != &world) {
                for (const auto& a : drawn.ants) at_ally = at_ally || (a.player_id == ally && a.tile_x == tile.x && a.tile_y == tile.y);
            }
            if (at_ally) {
                attack = false;
                special = false;
            }
        }
    }
    special_queue_.release_ants(targets);
    return issue_group_order(sim, tile, special, attack, targets);
}

// The ants of a MOVE, a group ATTACK or a STOP go out as commands of at most kMaxCommandAnts each (a command names no more: the engine, the recording and the wire refuse a longer
// list), (a move or an attack: nearest the clicked tile first, see nearest_first; Stop: the selection order), all in this call: they reach the same turn (the sequencer keeps a player's commands in the order they came) and run one after the other. A selection of
// at most kMaxCommandAnts is one command, exactly the one that was always sent. The engine decides what each ant does with its order (an ant that finds no free tile stops).
HUD::ChunkedResult HUD::submit_in_chunks(sim::SimulationEngine& sim, sim::Command proto, const std::vector<uint32_t>& ants) {
    static_assert(kMaxCommandsPerClick < net::Sequencer::Config{}.max_commands_per_turn, "a click must leave room in the turn for the player's other commands");
    ChunkedResult out;
    const size_t sendable = std::min(ants.size(), kMaxAntsPerClick);
    out.left_out = ants.size() - sendable;
    for (size_t from = 0; from < sendable; from += sim::kMaxCommandAnts) {
        const auto first = ants.begin() + static_cast<std::ptrdiff_t>(from);
        proto.ants.assign(first, first + static_cast<std::ptrdiff_t>(std::min(sendable - from, sim::kMaxCommandAnts)));
        const sim::CommandResult result = submit_command(sim, proto);
        out.needing_order += result.needing_order;
        if (!out.voiced && result.needing_order > 0) {           // the voice is the first command that had an ant to order (the first command, when it has one)
            out.voiced = true;
            out.ack_ant = result.ack_ant;
        }
    }
    return out;
}

void HUD::post_click_limit(size_t ordered) {
    post_status_id(sim::strings::kClickLimit, std::to_string(ordered));
}

// The group order of the original (FUN_010287b5) as the player's command: the engine keeps only the issuer's own ants, checks the tile and answers with
// the ant that acknowledges
uint32_t HUD::issue_group_order(sim::SimulationEngine& sim, sim::TileCoord tile, bool special, bool attack, const std::vector<uint32_t>& targets) {
    sim::Command cmd;
    cmd.type = attack ? sim::CommandType::GroupAttack : special ? sim::CommandType::GroupSpecial : sim::CommandType::GroupMove;
    cmd.issuer = local_player_id_;
    cmd.tile_x = static_cast<int16_t>(tile.x);
    cmd.tile_y = static_cast<int16_t>(tile.y);
    // A move and a group attack name every selected ant (in chunks, up to the click's budget): the engine does what the original does with each (a move's goal search gives a tile to the ants
    // that find a free one and stops the others; a move onto an enemy hill is a raid for thieves and a stop for the rest). A SPECIAL order (steal, bomb, fire, bridge) is not chunked: it names
    // at most one command's ants, as it always did, and the player gives it ant by ant.
    ChunkedResult result;
    if (special) {
        cmd.ants.assign(targets.begin(), targets.begin() + static_cast<std::ptrdiff_t>(std::min(targets.size(), sim::kMaxCommandAnts)));
        const sim::CommandResult one = submit_command(sim, cmd);
        result.needing_order = one.needing_order;
        result.ack_ant = one.ack_ant;
    } else {
        // The engine orders the ants of one command nearest first, so the whole selection is sorted nearest first before it is cut into commands (and before the budget cuts it: the ants
        // left out are the farthest ones). Stable: ants at the same distance keep the selection order. At most 32 ants: untouched.
        result = submit_in_chunks(sim, cmd, nearest_first(targets, sim.get_world_state().ants, tile));
    }
    const uint32_t ack = result.ack_ant;
    // FUN_010287b5 (0x1028929 .. 0x1028a07): nothing happens when every ant already carries out this click; otherwise the closest ant's GoTo decides the voice (a refusal is
    // silent, the others' answers do not count), a special order speaks only when exactly one ant needed it (none for more, not even the go voice), and the function returns 1
    // whatever the GoTos answered, which is what the pedestal feedback follows. A selection of several commands is one click: its ants that needed an order are counted together
    // and the first command that had any gives the voice.
    if (result.needing_order == 0) {
        if (result.left_out != 0) post_click_limit(targets.size() - result.left_out);
        return 0;
    }
    if (ack != 0) {
        const sim::AntType voice_type = sim.ant_type(sim.get_unit(ack));          // the voices ask the getter (0x101b680, 0x101b715, 0x101b78e)
        if (attack) voice_attack(voice_type);
        else if (special) voice_special(voice_type, result.needing_order);
        else voice_go(voice_type);
    }
    order_feedback(special, attack);
    if (result.left_out != 0) post_click_limit(targets.size() - result.left_out);       // (after the voice's text: the line says what the click did not do)
    return ack;
}

// The tile that an attack order on the picked ant names: the one where the ant is (as the picture draws it) unless the aim moves it (set_aim_tile: the confirmed engine's ant is drawn a few ticks behind
// the engine that the order meets)
sim::TileCoord HUD::attack_tile(const sim::AntSnapshot& picked) const {
    sim::TileCoord tile{picked.tile_x, picked.tile_y};
    if (aim_tile_) aim_tile_(picked, tile);
    return tile;
}

void HUD::dispatch_move_order(int32_t target_tile_x, int32_t target_tile_y, sim::SimulationEngine& sim) {
    order_selected(sim, sim::TileCoord{target_tile_x, target_tile_y}, false, false);
}

void HUD::dispatch_attack_order(uint32_t target_enemy_id, sim::SimulationEngine& sim) {
    const auto& world = sim.get_world_state();
    for (const auto& a : world.ants) {
        if (a.id == target_enemy_id) {
            order_selected(sim, sim::TileCoord{a.tile_x, a.tile_y}, false, true);
            return;
        }
    }
}

void HUD::stop_selected(sim::SimulationEngine& sim) {
    sim::Command cmd;                                                            // FUN_01028a60 for the selected ants
    cmd.type = sim::CommandType::Stop;
    cmd.issuer = local_player_id_;
    std::vector<uint32_t> ids = selected_ant_ids_;
    if (ids.empty() && selected_ant_id_ != 0) ids.push_back(selected_ant_id_);
    std::vector<uint32_t> own;
    for (uint32_t aid : ids) {
        if (sim.get_unit(aid).player_id == local_player_id_) own.push_back(aid);
    }
    const ChunkedResult result = submit_in_chunks(sim, cmd, own);
    post_status_id(sim::strings::kStopping);                                     // always posted (0x1028b43)
    if (result.left_out != 0) post_click_limit(own.size() - result.left_out);
    special_queue_.release_ants(own);
}

bool HUD::emote_selected(sim::SimulationEngine& sim, sim::EmoteKind kind) {
    if (view_only_ || kind == sim::EmoteKind::None) return false;
    const uint32_t now = clock_ms();
    if (emote_sent_once_ && now - last_emote_ms_ < kEmoteThrottleMs) return false;
    std::vector<uint32_t> ids = selected_ant_ids_;
    if (ids.empty() && selected_ant_id_ != 0) ids.push_back(selected_ant_id_);
    const auto& world = sim.get_world_state();
    std::vector<uint32_t> idle_ants;
    for (uint32_t aid : ids) {                                                    // only the idle own ants: an emote never queues behind an order
        for (const auto& a : world.ants) {
            if (a.id != aid) continue;
            if (a.player_id == local_player_id_ && a.hp > 0 && (a.state == sim::UnitState::Idle || a.state == sim::UnitState::GuardIdle || a.state == sim::UnitState::Swimming)) idle_ants.push_back(aid);
            break;
        }
    }
    if (idle_ants.empty()) return false;
    sim::Command cmd;
    cmd.type = sim::CommandType::Emote;
    cmd.issuer = local_player_id_;
    cmd.other_player = static_cast<uint8_t>(kind);
    (void)submit_in_chunks(sim, cmd, idle_ants);
    last_emote_ms_ = now;
    emote_sent_once_ = true;
    return true;
}

uint32_t HUD::issue_multi_thief_raid(sim::SimulationEngine& sim, sim::TileCoord tile) {
    const auto& world = sim.get_world_state();
    std::vector<uint32_t> raw = selected_ant_ids_;
    if (raw.empty() && selected_ant_id_ != 0u) raw.push_back(selected_ant_id_);
    std::vector<uint32_t> targets;
    targets.reserve(raw.size());
    for (uint32_t aid : raw) {
        for (const auto& a : world.ants) {
            if (a.id == aid && a.player_id == local_player_id_ && a.hp > 0 && !a.is_drowning) {
                targets.push_back(aid);
                break;
            }
        }
    }
    if (targets.empty()) return 0u;

    const uint8_t ally = local_player_id_ < world.player_alliances.size() ? world.player_alliances[local_player_id_] : uint8_t{255};
    if (ally < sim::MAX_PLAYERS) {
        if (const assets::AnthillSpawn* allied_hill = hill_at(world, tile.x, tile.y);
            allied_hill != nullptr && allied_hill->team_id == ally) {
            return order_selected(sim, tile, false, false);
        }
    }

    const sim::GroupSpecialPlan plan = sim::plan_group_special_commands(
        sim, local_player_id_, targets, {tile}, sim::GroupSpecialKind::ThiefRaid, kMaxCommandsPerClick);
    if (plan.empty()) return 0u;

    special_queue_.release_ants(targets);
    slot2_attack_kind_ = false;
    uint32_t total_needing = 0u;
    uint32_t first_ack = 0u;
    bool voiced = false;
    for (const sim::Command& cmd : plan.commands) {
        const sim::CommandResult res = submit_command(sim, cmd);
        total_needing += res.needing_order;
        if (!voiced && res.needing_order > 0u) {
            voiced = true;
            first_ack = res.ack_ant;
        }
    }
    if (total_needing == 0u) {
        if (plan.ants_left_out != 0u) post_click_limit(targets.size() - plan.ants_left_out);
        return 0u;
    }
    if (first_ack != 0u) {
        const uint32_t sound = sim::get_ability_voice_sound(sim::AntType::Thief);
        if (sound != sim::NoVoice) play_sfx(sound);
        post_status_id(sim::strings::kMyPleasure);
    }
    order_feedback(true, false);
    if (plan.ants_left_out != 0u) post_click_limit(targets.size() - plan.ants_left_out);
    return first_ack;
}

sim::GroupSpecialKind HUD::infer_visible_special_kind(const sim::SimulationEngine& sim,
                                                      const sim::WorldState& world,
                                                      sim::AntType type,
                                                      const std::vector<sim::TileCoord>& tiles) const {
    if (!sim::supports_group_special_paint(type)) return sim::GroupSpecialKind::None;
    for (const sim::TileCoord& tile : tiles) {
        if (!sim.grid().in_bounds(tile)) continue;
        if (world.fog_of_war_enabled && !world.is_tile_revealed(tile.x, tile.y)) continue;
        const bool shrouded = world.fog_of_war_enabled && world.fog_tactical && !world.is_tile_visible(tile.x, tile.y);
        const auto& cell = sim.grid().get_cell(tile);
        const bool allied_owner = cell.interactive_owner < sim::MAX_PLAYERS &&
                                  world.are_allies(local_player_id_, cell.interactive_owner);
        if (type == sim::AntType::Fire) {
            if (cell.has_fire() && (!shrouded || allied_owner)) {
                return sim::GroupSpecialKind::FireExtinguish;
            }
            if (shrouded && cell.has_fire() && !allied_owner) {
                return sim::GroupSpecialKind::FireIgnite;
            }
            if (sim::is_group_special_tile_valid(sim, local_player_id_, sim::GroupSpecialKind::FireIgnite, tile) ||
                sim::is_group_special_tile_transiently_blocked(sim, sim::GroupSpecialKind::FireIgnite, tile)) {
                return sim::GroupSpecialKind::FireIgnite;
            }
        } else if (type == sim::AntType::Bomber) {
            if (cell.has_bomb() && (!shrouded || allied_owner)) {
                return sim::GroupSpecialKind::BomberDefuse;
            }
            if (shrouded && cell.has_bomb() && !allied_owner) {
                return sim::GroupSpecialKind::BomberPlant;
            }
            if (sim::is_group_special_tile_valid(sim, local_player_id_, sim::GroupSpecialKind::BomberPlant, tile) ||
                sim::is_group_special_tile_transiently_blocked(sim, sim::GroupSpecialKind::BomberPlant, tile)) {
                return sim::GroupSpecialKind::BomberPlant;
            }
        }
    }
    return sim::GroupSpecialKind::None;
}

std::vector<sim::TileCoord> HUD::filter_visible_special_tiles(const sim::SimulationEngine& sim,
                                                              const sim::WorldState& world,
                                                              sim::GroupSpecialKind kind,
                                                              const std::vector<sim::TileCoord>& tiles) const {
    std::vector<sim::TileCoord> out;
    out.reserve(tiles.size());
    for (const sim::TileCoord& tile : tiles) {
        if (!sim.grid().in_bounds(tile)) continue;
        if (world.fog_of_war_enabled && !world.is_tile_revealed(tile.x, tile.y)) continue;
        if (world.fog_of_war_enabled && world.fog_tactical && !world.is_tile_visible(tile.x, tile.y)) {
            const auto& cell = sim.grid().get_cell(tile);
            const bool allied_owner = cell.interactive_owner < sim::MAX_PLAYERS &&
                                      world.are_allies(local_player_id_, cell.interactive_owner);
            if (kind == sim::GroupSpecialKind::BomberDefuse && (!cell.has_bomb() || !allied_owner)) continue;
            if (kind == sim::GroupSpecialKind::FireExtinguish && (!cell.has_fire() || !allied_owner)) continue;
        }
        out.push_back(tile);
    }
    return out;
}

GroupSpecialDispatchResult HUD::commit_group_special_tiles(sim::SimulationEngine& sim,
                                                           const std::vector<sim::TileCoord>& tiles,
                                                           bool append) {
    GroupSpecialDispatchResult empty_res;
    if (tiles.empty() || view_only_) return empty_res;
    const auto& sim_world = sim.get_world_state();
    std::vector<uint32_t> raw = selected_ant_ids_;
    if (raw.empty() && selected_ant_id_ != 0u) raw.push_back(selected_ant_id_);
    std::vector<uint32_t> targets;
    targets.reserve(raw.size());
    for (uint32_t aid : raw) {
        for (const auto& a : sim_world.ants) {
            if (a.id == aid && a.player_id == local_player_id_ && a.hp > 0 && !a.is_drowning) {
                targets.push_back(aid);
                break;
            }
        }
    }
    if (targets.empty()) return empty_res;

    sim::AntType common_type = sim::AntType::Worker;
    if (!sim::is_homogeneous_group_special(sim, local_player_id_, targets, common_type) ||
        !sim::supports_group_special_paint(common_type)) {
        return empty_res;
    }

    const sim::WorldState& drawn = world_of(sim);
    const sim::GroupSpecialKind kind = infer_visible_special_kind(sim, drawn, common_type, tiles);
    if (kind == sim::GroupSpecialKind::None) return empty_res;

    const std::vector<sim::TileCoord> visible_tiles = filter_visible_special_tiles(sim, drawn, kind, tiles);
    if (visible_tiles.empty()) return empty_res;

    const auto submit_fn = [this, &sim](const sim::Command& cmd) {
        return submit_command(sim, cmd);
    };
    const GroupSpecialDispatchResult res = special_queue_.submit_tiles(
        sim, local_player_id_, targets, visible_tiles, append, submit_fn, kind);

    if (res.commands_sent > 0u) {
        slot2_attack_kind_ = false;
        if (!res.dispatched_tiles.empty()) {
            const sim::TileCoord& marker_tile = res.dispatched_tiles.front();
            spawn_click_marker(marker_tile.x * TILE_SIZE + TILE_SIZE / 2,
                               marker_tile.y * TILE_SIZE + TILE_SIZE / 2);
        }
        if (res.ack_ant != 0u) {
            const uint32_t sound = sim::get_ability_voice_sound(common_type);
            if (sound != sim::NoVoice) play_sfx(sound);
            if (common_type == sim::AntType::Fire) post_status_id(sim::strings::kBurn);
        }
        order_feedback(true, false);
    } else if (res.queued_tiles > 0u) {
        const sim::TileCoord& marker_tile = visible_tiles.front();
        spawn_click_marker(marker_tile.x * TILE_SIZE + TILE_SIZE / 2,
                           marker_tile.y * TILE_SIZE + TILE_SIZE / 2);
    }
    return res;
}

size_t HUD::tick_special_queue(sim::SimulationEngine& sim) {
    if (view_only_ || special_queue_.empty()) return 0u;
    const auto submit_fn = [this, &sim](const sim::Command& cmd) {
        return submit_command(sim, cmd);
    };
    return special_queue_.tick(sim, submit_fn);
}

// ------------------------------------------------------------------------------------------------
// Clicks
// ------------------------------------------------------------------------------------------------

// FUN_010277f4: the click at the release point, by the cursor mode found there
void HUD::pointer_click(sim::SimulationEngine& sim, ViewportCamera& camera, int32_t x, int32_t y, bool shift) {
    const auto& world = world_of(sim);
    if (!over_ground(x, y, camera, sim.grid(), &world)) return;     // the black around a small map is no ground: a click there does nothing at all (no deselect, no order, no marker)
    if (view_only_) {                                       // replay / live spectate: read-only anthill inspection (never selects ants, never issues orders or markers)
        int32_t world_x = 0;
        int32_t world_y = 0;
        camera.pick_ground_at_offset(x - layout_.view().x, y - layout_.view().y, world_x, world_y);
        const int32_t tx = world_x / 32;
        const int32_t ty = world_y / 32;
        const bool fogged = world.fog_of_war_enabled && !world.is_tile_revealed(tx, ty);
        const assets::AnthillSpawn* hill = fogged ? nullptr : hill_at(world, tx, ty);
        if (hill != nullptr) {
            select_base(static_cast<int32_t>(hill->team_id));
        } else {
            clear_selection();
        }
        unlatch_pedestals();
        return;
    }
    sim_query_ = &sim;                                      // (the special-target question is asked of the engine whose world the click picks from: the one the screen shows)
    const CursorType mode = evaluate_cursor_with_shift(x, y, world, sim.grid(), camera, shift);
    const int32_t off_x = x - layout_.view().x;
    const int32_t off_y = y - layout_.view().y;
    const int32_t raw_x = camera.world_x_at(off_x);
    const int32_t raw_y = camera.world_y_at(off_y);
    int32_t world_x = raw_x;
    int32_t world_y = raw_y;
    camera.pick_ground_at_offset(off_x, off_y, world_x, world_y);
    const sim::TileCoord tile{world_x / 32, world_y / 32};
    switch (mode) {
        case CursorType::Normal:                               // mode 1: deselect all, no marker
            clear_selection();
            unlatch_pedestals();
            return;
        case CursorType::Select: {                             // mode 2
            const PanelMode panel = panel_mode(world);
            const sim::AntSnapshot* ant = pick_ant_for_action(world, raw_x, raw_y, panel, !shift, &camera);
            if (ant != nullptr) {
                if (ant->player_id == local_player_id_) {
                    if (shift && (panel == PanelMode::OneAnt || panel == PanelMode::Ants)) {
                        // shift toggles an own ant in a selection of own ants: it leaves it (FUN_01027aae) or joins it (0x1027940), and the panel is rebuilt with its
                        // text: several ants give string 12, one remaining ant the text of its type, none clears the line (the last argument of FUN_01027f07 is 0)
                        // leaving recounts (several left: panel 4, one left: panel 3, from panel 3 nothing is left: panel 1); joining always sets panel 4
                        auto it = std::find(selected_ant_ids_.begin(), selected_ant_ids_.end(), ant->id);
                        if (it != selected_ant_ids_.end()) {
                            selected_ant_ids_.erase(it);
                            is_multi_select_mode_ = selected_ant_ids_.size() > 1;
                        } else {
                            selected_ant_ids_.push_back(ant->id);
                            is_multi_select_mode_ = true;
                        }
                        selected_ant_id_ = selected_ant_ids_.empty() ? 0 : selected_ant_ids_.front();
                        selection_status_pending_ = true;
                    } else {
                        select_ant(ant->id, false);
                        voice_ready(ant->type);
                    }
                } else {
                    select_ant(ant->id, false);                // another player's ant: the inspect panel
                }
                unlatch_pedestals();
                return;
            }
            if (const assets::AnthillSpawn* hill = hill_at(world, tile.x, tile.y)) {
                select_base(static_cast<int32_t>(hill->team_id));
                unlatch_pedestals();
                return;
            }
            clear_selection();
            unlatch_pedestals();
            return;
        }
        case CursorType::Move:                                 // modes 3 and 7: the group order, special 0
        case CursorType::Food:
            spawn_click_marker(world_x, world_y);
            order_selected(sim, tile, false, false);
            return;
        case CursorType::Target: {                             // mode 4: special 1
            spawn_click_marker(world_x, world_y);
            sim::AntType common = sim::AntType::Worker;
            if (panel_mode(world) == PanelMode::Ants && homogeneous_type(world, common, true) &&
                common == sim::AntType::Thief && selected_own_count(world) >= 2u) {
                issue_multi_thief_raid(sim, tile);
            } else {
                order_selected(sim, tile, true, false);
            }
            return;
        }
        case CursorType::Attack: {                             // mode 5: the order targets the tile of the ant under the pointer (FUN_01026904)
            spawn_click_marker(world_x, world_y);
            const PanelMode panel = panel_mode(world);
            if (const sim::AntSnapshot* ant = pick_ant_for_action(world, raw_x, raw_y, panel, !shift, &camera)) {
                order_selected(sim, attack_tile(*ant), false, true);
            }
            return;
        }
        default:                                               // scroll arrows: mouse buttons are ignored
            return;
    }
}

// FUN_01027530: the release of the left button. The band that was displayed (the button was held on the map and no pedestal is latched) is the
// rectangle; without a band a release with the pointer on the map is a 1 x 1 rectangle at the pointer, anywhere else nothing happens. A rectangle
// of at most 4 px in both directions is a click at the release point, a bigger one selects the local team's ants whose hit box overlaps it.
void HUD::pointer_release(sim::SimulationEngine& sim, ViewportCamera& camera, int32_t x, int32_t y, bool shift) {
    const bool latched = slot_latched_[0] || slot_latched_[1];
    BandRect rect{};
    if (is_dragging_ && !latched) rect = band_rect();
    else if (over_map(x, y)) rect = BandRect{x, y, x + 1, y + 1};
    else return;
    if (rect.right - rect.left <= 4 && rect.bottom - rect.top <= 4) {
        pointer_click(sim, camera, x, y, shift);
        return;
    }
    // the band is in screen pixels; its corners are the world pixels under the centres of its corner pixels, by the rule of a click, at both edges
    const LayoutRect view = layout_.view();
    select_ants_in_rect(camera.world_x_at(rect.left - view.x), camera.world_y_at(rect.top - view.y), camera.world_x_at(rect.right - view.x), camera.world_y_at(rect.bottom - view.y),
                        world_of(sim), shift, &camera);
}

// FUN_01027b51: the right button executes at its release with the tile of the press point
void HUD::pointer_right_click(sim::SimulationEngine& sim, ViewportCamera& camera, int capture, int32_t press_x, int32_t press_y,
                              int32_t x, int32_t y) {
    const auto& world = world_of(sim);
    const PanelMode panel = panel_mode(world);
    if (capture == 2) {                                        // pressed on the minimap: own ants only; the press point is a point of the map
        if (panel != PanelMode::OneAnt && panel != PanelMode::Ants) return;
        int32_t wx = 0;
        int32_t wy = 0;
        const int32_t mw = static_cast<int32_t>(sim.grid().width());
        const int32_t mh = static_cast<int32_t>(sim.grid().height());
        minimap_point_px(press_x, press_y, mw * 32, mh * 32, wx, wy, minimap_rect_for_map(mw, mh));
        const sim::TileCoord tile{wx / 32, wy / 32};
        sim::AntType common = sim::AntType::Worker;
        if (panel == PanelMode::Ants && homogeneous_type(world, common, true) &&
            common == sim::AntType::Thief && selected_own_count(world) >= 2u &&
            special_target(&sim, world, tile, panel)) {
            spawn_click_marker(wx, wy);
            issue_multi_thief_raid(sim, tile);
            return;
        }
        const bool special = panel == PanelMode::OneAnt && special_target(&sim, world, tile, panel);
        spawn_click_marker(wx, wy);
        order_selected(sim, tile, special, false);
        return;
    }
    if (capture != 1) return;
    if (!over_ground(press_x, press_y, camera, sim.grid(), &world)) return;     // pressed on the black around a small map: no ground, no order, no marker
    sim_query_ = &sim;
    const CursorType mode = evaluate_cursor(x, y, world, sim.grid(), camera);
    if (mode == CursorType::Attack) {                           // mode 5: the ant under the pointer at the release (FUN_01026904)
        const LayoutRect view = layout_.view();
        int32_t press_wx = 0;
        int32_t press_wy = 0;
        camera.pick_ground_at_offset(press_x - view.x, press_y - view.y, press_wx, press_wy);
        spawn_click_marker(press_wx, press_wy);
        if (const sim::AntSnapshot* ant = pick_ant_for_action(world, camera.world_x_at(x - view.x), camera.world_y_at(y - view.y), panel, true, &camera)) {
            order_selected(sim, attack_tile(*ant), false, true);
        }
        return;
    }
    if (mode != CursorType::Move && mode != CursorType::Food && mode != CursorType::Target) return;    // modes 1, 2 and 6 do nothing
    const LayoutRect view = layout_.view();
    int32_t world_x = 0;
    int32_t world_y = 0;
    camera.pick_ground_at_offset(press_x - view.x, press_y - view.y, world_x, world_y);
    const sim::TileCoord tile{world_x / 32, world_y / 32};
    spawn_click_marker(world_x, world_y);                       // the marker is always spawned
    // modes 3, 4 and 7: a move for several ants and for a worker / combat ant (or a mixed group), otherwise the ability of the ant's type; the type is the one of flag 1
    // (0x1027da6, 0x1027db3): a busy bomber, fire ant or swimmer is asked as a worker and gets the plain move.
    // Right-clicking an allied ant always issues a plain move (never a special ability on top of the ally).
    const uint8_t ally = local_player_id_ < world.player_alliances.size() ? world.player_alliances[local_player_id_] : uint8_t{255};
    const sim::AntSnapshot* pressed_ant = pick_ant_at(world, camera.world_x_at(press_x - view.x), camera.world_y_at(press_y - view.y), &camera);
    const bool on_ally_ant = pressed_ant != nullptr && ally < sim::MAX_PLAYERS && pressed_ant->player_id == ally;
    sim::AntType type = sim::AntType::Worker;
    const bool homogeneous = homogeneous_type(world, type, true);
    if (!on_ally_ant && mode == CursorType::Target && panel == PanelMode::Ants &&
        homogeneous && type == sim::AntType::Thief && selected_own_count(world) >= 2u) {
        issue_multi_thief_raid(sim, tile);
        return;
    }
    const bool move = on_ally_ant || panel == PanelMode::Ants || !homogeneous || type == sim::AntType::Worker || type == sim::AntType::Combat;
    order_selected(sim, tile, !move, false);
}

// ------------------------------------------------------------------------------------------------
// Pedestals (FUN_010274be -> FUN_01028d30 -> FUN_01028ee0), fired on the press outside the map rectangle
// ------------------------------------------------------------------------------------------------

bool HUD::pedestal_press(sim::SimulationEngine& sim, int32_t x, int32_t y) {
    if (view_only_) return false;                           // replay / live spectate: read-only, never fires Hatch/Ally/Stop/Move/Ability pedestals
    if (modern_3d_hud_) return false;
    if (over_map(x, y)) return false;
    const auto& world = world_of(sim);
    const PanelMode panel = panel_mode(world);

    if (panel == PanelMode::Base) {
        const uint32_t eggs = local_player_id_ < world.player_eggs.size() ? world.player_eggs[local_player_id_] : 0;
        if (selected_base_team_id_ == local_player_id_) {
            if (in_slot(0, x, y) && eggs > 0) {                                  // hatch: exists only while eggs remain
                hatch_button_.is_pressed = true;
                play_sfx(sim::SoundID::NavButtonClick);
                flash_pedestal(0);
                sim::Command hatch;                                              // FUN_01010aca answers a refusal with its text
                hatch.type = sim::CommandType::Hatch;
                hatch.issuer = local_player_id_;
                submit_command(sim, hatch);
                return true;
            }
            if (in_slot(2, x, y)) {                                              // Stop on a hill: flash, lock 250 ms, deselect
                stop_button_.is_pressed = true;
                play_sfx(sim::SoundID::AntStop);
                flash_pedestal(2);
                input_lock_ticks_ = 5;
                pending_deselect_ = true;
                return true;
            }
            return false;
        }
        const bool allied = local_player_id_ < world.player_alliances.size() &&
                            world.player_alliances[local_player_id_] == selected_base_team_id_;
        if (in_slot(0, x, y) && ally_pedestal_possible(world) && !allied) {       // the ally pedestal: more than two live players, not allied
            team_up_button_.is_pressed = true;
            play_sfx(sim::SoundID::NavButtonClick);
            flash_pedestal(0);
            request_team_up(sim, static_cast<uint8_t>(selected_base_team_id_));      // FUN_0100c7ac
            return true;
        }
        return false;
    }

    if (panel != PanelMode::OneAnt && panel != PanelMode::Ants) return false;

    if (in_slot(0, x, y)) {                                                      // Move: acts only when raised; latches and raises slot 2
        if (!slot_latched_[0]) {
            move_pedestal_button_.is_pressed = true;
            play_sfx(sim::SoundID::NavButtonClick);
            slot_latched_[0] = true;
            slot_latched_[1] = false;
        }
        return true;
    }
    sim::AntType type = sim::AntType::Worker;
    // the ability pedestal exists in panel 3 only: SetPanelMode gives slot 2 the kind of the ant's type there (table 0x1004ef0) and kind 9 (hidden) in panel 4
    const bool has_ability = panel == PanelMode::OneAnt && homogeneous_type(world, type) && type != sim::AntType::Worker;
    if (in_slot(1, x, y) && has_ability) {                                       // ability: acts only when raised
        if (!slot_latched_[1]) {
            ability_pedestal_button_.is_pressed = true;
            play_sfx(sim::SoundID::NavButtonClick);
            slot_latched_[1] = true;
            slot_latched_[0] = false;
        }
        return true;
    }
    if (in_slot(2, x, y)) {                                                      // Stop: both pedestals up, the stop order, a 250 ms lock, then deselect
        stop_button_.is_pressed = true;
        unlatch_pedestals();
        play_sfx(sim::SoundID::AntStop);
        flash_pedestal(2);
        stop_selected(sim);
        input_lock_ticks_ = 5;
        pending_deselect_ = true;
        return true;
    }
    return false;
}

}  // namespace ants::app
