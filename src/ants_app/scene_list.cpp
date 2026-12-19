#include "ants_app/scene_list.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>
#include <utility>

#include "ants_sim/movement_tables.hpp"

namespace ants::app {

namespace {

std::string to_lower(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

bool is_bridge_tile_or_4b(uint16_t tile_id) noexcept {
    return (tile_id >= ants::sim::TILE_BRIDGE1 && tile_id <= ants::sim::TILE_BRIDGE4) ||
           tile_id == ants::sim::TILE_BRIDGE4B;
}

uint16_t hill_tile_id_for_team(uint8_t team) noexcept {
    static constexpr uint16_t kHillTiles[4] = {248u, 247u, 246u, 245u}; // 0 green, 1 red, 2 blue, 3 black
    return kHillTiles[team & 3u];
}

uint16_t powerup_tile_id_for_type(uint8_t powerup_type) noexcept {
    static constexpr uint16_t kPowerUpTiles[6] = {
        ants::sim::TILE_EMPTY, ants::sim::PU_BOMBER, ants::sim::PU_FIRE,
        ants::sim::PU_THIEF,   ants::sim::PU_COMBAT, ants::sim::PU_SWIMMER,
    };
    return (powerup_type < 6u) ? kPowerUpTiles[powerup_type] : ants::sim::TILE_EMPTY;
}

int32_t resolve_named_anim(const ants::assets::AssetArchive* archive, const char* name, int32_t fallback_id) {
    if (archive == nullptr) return fallback_id;
    const int32_t id = archive->find_animation_id(name);
    return (id >= 0) ? id : -1;
}

const ants::assets::AnimationSequence* find_anim_case_insensitive(const ants::assets::AssetArchive* archive,
                                                                  const std::string& name,
                                                                  int32_t& out_id) {
    out_id = -1;
    if (archive == nullptr || name.empty()) return nullptr;
    int32_t id = archive->find_animation_id(name);
    if (id < 0) id = archive->find_animation_id(to_lower(name));
    if (id < 0) return nullptr;
    out_id = id;
    return &archive->get_animation(static_cast<uint32_t>(id));
}

AnimBounds compute_anim_bounds(const ants::assets::AssetArchive* archive, int32_t anim_id) {
    AnimBounds b{};
    if (archive == nullptr || anim_id < 0 || static_cast<size_t>(anim_id) >= archive->animation_count()) return b;
    const auto& seq = archive->get_animation(static_cast<uint32_t>(anim_id));
    bool any = false;
    for (const auto& sub : seq.subitems) {
        for (const auto& f : sub.frames) {
            if (f.sprite_index >= archive->sprite_count()) continue;
            const auto& sp = archive->get_sprite(f.sprite_index);
            const int32_t x0 = f.dx, y0 = f.dy;
            const int32_t x1 = f.dx + static_cast<int32_t>(sp.width);
            const int32_t y1 = f.dy + static_cast<int32_t>(sp.height);
            if (!any) {
                b = AnimBounds{true, x0, y0, x1, y1};
                any = true;
            } else {
                b.x0 = std::min(b.x0, x0);
                b.y0 = std::min(b.y0, y0);
                b.x1 = std::max(b.x1, x1);
                b.y1 = std::max(b.y1, y1);
            }
        }
    }
    return b;
}

// Authentic 1998 Ants.exe fog dither lookup table (VA 0x1001a7a & 0x10087c0..0x10087da).
// idx = ((c0 * 2 + c1) * 2 + 2 + c2) * 2 + c3 where c0=N, c1=E, c2=S, c3=W (1 = fog, 0 = revealed).
inline constexpr uint16_t kFogDitherSpriteLut[20] = {
    0,   0,   0,   0,   365, 363, 362, 359, 364, 367,
    358, 353, 361, 360, 366, 354, 357, 356, 355, 352,
};

inline constexpr const char* kBombNames[4] = {"greenbomb", "redbomb", "bluebomb", "blackbomb"};
inline constexpr int32_t kBombFallbacks[4] = {130, 129, 132, 131};

inline constexpr const char* kPowerUpNames[6] = {"", "pu_bomb", "pu_mason", "pu_thief", "pu_comb", "pu_swim"};
inline constexpr int32_t kPowerUpFallbacks[6] = {-1, 64, 66, 63, 62, 65};

inline constexpr const char* kHillNames[4] = {"GREENHILL", "REDHILL", "BLUEHILL", "BLACKHILL"};
inline constexpr int32_t kHillFallbacks[4] = {248, 247, 246, 245};

inline constexpr const char* kDropperNames[5] = {"FD_BOMB", "FD_COMB", "FD_THIEF", "FD_SWIM", "FD_FIRE"};
inline constexpr int32_t kDropperFallbacks[5] = {426, 422, 424, 423, 425};

inline constexpr const char* kBurnNames[6] = {"agbu301", "abbu301", "afbu301", "atbu301", "acbu301", "asbu301"};
inline constexpr int32_t kBurnFallbacks[6] = {885, 788, 710, 1129, 936, 985};

void emit_static_object(const StaticMapObject& obj,
                        const ants::sim::Grid& grid,
                        const ants::sim::WorldState& world,
                        const SceneLevelCache& cache,
                        bool fog,
                        std::vector<SceneStructure>& out) {
    int32_t anim_id = obj.anim_id;
    uint16_t tile_id = obj.tile_id;
    SceneStructureKind kind = SceneStructureKind::StaticObject;

    if (obj.is_food) {
        const int32_t ax = static_cast<int32_t>(obj.anchor_x);
        const int32_t ay = static_cast<int32_t>(obj.anchor_y);
        if (!grid.in_bounds(ax, ay)) return;
        const auto& anchor = grid.get_cell(obj.anchor_x, obj.anchor_y);
        if (anchor.has_food()) {
            // Fog: food is hidden while its anchor is unexplored; explored body cells draw it on their own turn.
            if (fog && !world.is_tile_revealed(ax, ay)) return;
            const int32_t stage = cache.food_stage_anim_id(anchor.interactive_id);
            if (stage >= 0) anim_id = stage;
            tile_id = anchor.interactive_id;
            kind = SceneStructureKind::Food;
        } else if (obj.from_block2 && !anchor.is_empty_overlay() && !anchor.has_fire() && !anchor.has_bomb() &&
                   !anchor.has_lunchbox() && !anchor.has_powerup() && !anchor.has_reserved() &&
                   !is_bridge_tile_or_4b(anchor.interactive_id) &&
                   ants::assets::hill_team_of_id(anchor.interactive_id) < 0) {
            // Block-2 non-food stage fallback (11 community maps place grass/rocks/power-ups via Block-2 stages).
            const bool is_pu_flag =
                (ants::sim::movement::tile_flags_of(anchor.interactive_id) & ants::sim::movement::kTileFlagPowerUp) != 0;
            if (is_pu_flag && fog && !world.is_tile_revealed(ax, ay)) return;
            anim_id = cache.food_stage_anim_id(anchor.interactive_id);
            tile_id = anchor.interactive_id;
            kind = is_pu_flag ? SceneStructureKind::PowerUp : SceneStructureKind::StaticObject;
        } else {
            return; // Food gathered or replaced by a runtime item (drawn on step 3).
        }
    }

    if (anim_id < 0) return;
    out.push_back(SceneStructure{kind, anim_id, tile_id, static_cast<int32_t>(obj.anchor_x),
                                 static_cast<int32_t>(obj.anchor_y), 0u, false});
}

void emit_object_from_body_cell(const ants::sim::Grid& grid,
                                const ants::sim::WorldState& world,
                                const SceneLevelCache& cache,
                                int32_t col,
                                int32_t row,
                                std::vector<SceneStructure>& out) {
    const auto& cell = grid.get_cell(static_cast<uint32_t>(col), static_cast<uint32_t>(row));
    if (cell.is_empty_overlay()) return;
    const int32_t ax = static_cast<int32_t>(cell.anchor_x);
    const int32_t ay = static_cast<int32_t>(cell.anchor_y);
    if (ax < 0 || ay < 0 || !grid.in_bounds(ax, ay) || (ax == col && ay == row)) return;

    // Guard all 477 anchor mismatches: a static object anchor whose property bytes do not name itself.
    const size_t index = static_cast<size_t>(row) * cache.width + static_cast<size_t>(col);
    if (index < cache.object_index_by_cell.size() && cache.object_index_by_cell[index] >= 0) return;

    if (!world.is_tile_revealed(col, row) || world.is_tile_revealed(ax, ay)) return;

    const size_t anchor_index = static_cast<size_t>(ay) * cache.width + static_cast<size_t>(ax);
    if (anchor_index < cache.object_index_by_cell.size() && cache.object_index_by_cell[anchor_index] >= 0) {
        const StaticMapObject& obj =
            cache.static_decor_objects[static_cast<size_t>(cache.object_index_by_cell[anchor_index])];
        int32_t anim_id = obj.anim_id;
        uint16_t tile_id = obj.tile_id;
        if (obj.is_food) {
            const int32_t stage = cache.food_stage_anim_id(cell.interactive_id);
            if (stage >= 0) anim_id = stage;
            tile_id = cell.interactive_id;
        }
        if (anim_id >= 0) {
            out.push_back(SceneStructure{obj.is_food ? SceneStructureKind::Food : SceneStructureKind::StaticObject,
                                         anim_id, tile_id, ax, ay, 0u, true});
        }
        return;
    }

    if (cache.has_anthill_bases) {
        for (size_t t = 0; t < 4; ++t) {
            if (cache.hill_anchor_cell[t].x == ax && cache.hill_anchor_cell[t].y == ay) {
                out.push_back(SceneStructure{SceneStructureKind::Anthill, cache.anim_id_hill[t],
                                             hill_tile_id_for_team(static_cast<uint8_t>(t)), ax, ay,
                                             static_cast<uint8_t>(t), true});
                return;
            }
        }
    }
}

struct CullBounds {
    int32_t c0{0}, c1{0}, r0{0}, r1{0};
};

CullBounds tile_cull_bounds(uint32_t w, uint32_t h, const SceneInputs& inputs, int32_t margin) noexcept {
    CullBounds b{0, static_cast<int32_t>(w) - 1, 0, static_cast<int32_t>(h) - 1};
    if (inputs.cull_enabled) {
        // Overscroll can put either end of the viewport at a negative pixel coordinate.
        const auto floor_tile = [](int32_t px) noexcept {
            return px / kSceneTileSize - (px % kSceneTileSize < 0 ? 1 : 0);
        };
        const int32_t pad = (margin == 0) ? kSceneTileSize - 1 : 0;
        b.c0 = std::max(0, floor_tile(inputs.cam_x) - margin);
        b.c1 = std::min(b.c1, floor_tile(inputs.cam_x + inputs.view_w + pad) + margin);
        b.r0 = std::max(0, floor_tile(inputs.cam_y) - margin);
        b.r1 = std::min(b.r1, floor_tile(inputs.cam_y + inputs.view_h + pad) + margin);
    }
    return b;
}

bool archive_frame_for_id(const ants::assets::AssetArchive* archive, int32_t anim_id, uint32_t elapsed_ms, bool loop,
                          size_t& out_frame) {
    out_frame = 0;
    if (archive == nullptr) return true;
    if (anim_id < 0 || static_cast<size_t>(anim_id) >= archive->animation_count()) return false;
    const auto& seq = archive->get_animation(static_cast<uint32_t>(anim_id));
    if (seq.subitems.empty()) return false;
    if (loop) {
        out_frame = scene_list::looping_frame_at(seq, elapsed_ms);
    } else {
        const int32_t f = scene_list::effect_frame_at(seq, elapsed_ms);
        out_frame = (f < 0) ? seq.subitems.size() - 1 : static_cast<size_t>(f);
    }
    return true;
}

void build_terrain_layer(const ants::sim::Grid& grid,
                         const SceneLevelCache& cache,
                         const SceneInputs& inputs,
                         SceneList& out) {
    if (grid.width() == 0 || grid.height() == 0) return;
    const CullBounds b = tile_cull_bounds(grid.width(), grid.height(), inputs, 0);
    for (int32_t r = b.r0; r <= b.r1; ++r) {
        for (int32_t c = b.c0; c <= b.c1; ++c) {
            const auto& cell = grid.get_cell(static_cast<uint32_t>(c), static_cast<uint32_t>(r));
            out.terrain.push_back(SceneTerrainTile{
                c, r, cell.terrain_id, cache.valid ? cache.layer1_anim_id(cell.terrain_id) : -1,
                cell.terrain_type, cell.is_mud});
        }
    }
}

void build_structure_layer(const ants::sim::WorldState& world,
                           const ants::sim::Grid& grid,
                           const SceneLevelCache& cache,
                           const SceneInputs& inputs,
                           SceneList& out) {
    if (grid.width() == 0 || grid.height() == 0) return;
    const int32_t margin = 3 + std::max<int32_t>(0, inputs.cull_margin_tiles);
    const CullBounds b = tile_cull_bounds(grid.width(), grid.height(), inputs, margin);

    const bool fog = world.fog_of_war_enabled;
    auto explored = [&](int32_t c, int32_t r) { return !fog || world.is_tile_revealed(c, r); };
    auto visible = [&](int32_t c, int32_t r) { return !fog || world.is_tile_visible(c, r); };
    auto allied_owner = [&](uint8_t owner) {
        return owner < ants::sim::MAX_PLAYERS && world.are_allies(inputs.viewer_team_id, owner);
    };

    const int32_t anim_fire = cache.valid ? cache.anim_id_fire : resolve_named_anim(inputs.archive, "wallup04", 134);
    const int32_t anim_lunchbox =
        cache.valid ? cache.anim_id_lunchbox : resolve_named_anim(inputs.archive, "lunchbox", 356);
    std::array<int32_t, 4> anim_bomb{}, anim_hill{};
    for (size_t i = 0; i < 4; ++i) {
        anim_bomb[i] = cache.valid ? cache.anim_id_bomb[i] : resolve_named_anim(inputs.archive, kBombNames[i], kBombFallbacks[i]);
        anim_hill[i] = cache.valid ? cache.anim_id_hill[i] : resolve_named_anim(inputs.archive, kHillNames[i], kHillFallbacks[i]);
    }
    std::array<int32_t, 6> anim_powerup{-1, -1, -1, -1, -1, -1};
    for (size_t i = 1; i < 6; ++i) {
        anim_powerup[i] =
            cache.valid ? cache.anim_id_powerup[i] : resolve_named_anim(inputs.archive, kPowerUpNames[i], kPowerUpFallbacks[i]);
    }

    auto has_block2_object = [&](int32_t c, int32_t r) {
        const size_t idx = static_cast<size_t>(r) * cache.width + static_cast<size_t>(c);
        return idx < cache.object_index_by_cell.size() && cache.object_index_by_cell[idx] >= 0;
    };
    for (int32_t r = b.r0; r <= b.r1; ++r) {
        for (int32_t c = b.c0; c <= b.c1; ++c) {
            // 1. Static object anchored on this cell
            if (cache.valid && !cache.object_index_by_cell.empty()) {
                const size_t idx = static_cast<size_t>(r) * cache.width + static_cast<size_t>(c);
                if (idx < cache.object_index_by_cell.size() && cache.object_index_by_cell[idx] >= 0) {
                    emit_static_object(cache.static_decor_objects[static_cast<size_t>(cache.object_index_by_cell[idx])],
                                       grid, world, cache, fog, out.structures);
                }
            }

            // 2. Anthills anchored on this cell
            if (cache.has_anthill_bases) {
                for (size_t t = 0; t < 4; ++t) {
                    if (cache.hill_anchor_cell[t].x == c && cache.hill_anchor_cell[t].y == r) {
                        out.structures.push_back(SceneStructure{SceneStructureKind::Anthill, anim_hill[t],
                                                                hill_tile_id_for_team(static_cast<uint8_t>(t)), c, r,
                                                                static_cast<uint8_t>(t), false});
                    }
                }
            }

            // 2b. Explored body cell whose object anchor is unexplored (FUN_01008089 second path)
            if (fog && cache.valid) {
                emit_object_from_body_cell(grid, world, cache, c, r, out.structures);
            }

            // 3. Runtime item on this cell (fog-gated except bridges)
            const auto& cell = grid.get_cell(static_cast<uint32_t>(c), static_cast<uint32_t>(r));
            if (cell.is_empty_overlay()) continue;

            if (is_bridge_tile_or_4b(cell.interactive_id)) {
                out.structures.push_back(
                    SceneStructure{SceneStructureKind::Bridge, static_cast<int32_t>(cell.interactive_id), cell.interactive_id, c, r, 0u, false});
            } else if (cell.has_fire() && (visible(c, r) || (allied_owner(cell.interactive_owner) && explored(c, r)))) {
                out.structures.push_back(
                    SceneStructure{SceneStructureKind::FireWall, anim_fire, ants::sim::TILE_FIREWALL, c, r, cell.interactive_owner, false});
            } else if (cell.has_bomb() && (visible(c, r) || (allied_owner(cell.interactive_owner) && explored(c, r)))) {
                const uint8_t team = static_cast<uint8_t>((cell.interactive_id - ants::sim::BOMB_BLACK) % 4u);
                out.structures.push_back(
                    SceneStructure{SceneStructureKind::Bomb, anim_bomb[team], cell.interactive_id, c, r, cell.interactive_owner, false});
            } else if (cell.has_lunchbox() && explored(c, r)) {
                out.structures.push_back(
                    SceneStructure{SceneStructureKind::Lunchbox, anim_lunchbox, ants::sim::TILE_LUNCHBOX, c, r, 0u, false});
            } else if (grid.canyon() && cache.valid && cell.has_food() && cell.anchor_x == c && cell.anchor_y == r &&
                       explored(c, r) &&
                       !has_block2_object(c, r)) {
                // The runtime centerpiece pizza of a Grand Canyon deck (#400) has no Block 2 object behind it.
                const int32_t stage = cache.food_stage_anim_id(cell.interactive_id);
                if (stage >= 0)
                    out.structures.push_back(
                        SceneStructure{SceneStructureKind::Food, stage, cell.interactive_id, c, r, 0u, false});
            } else if (cell.has_powerup() && visible(c, r) && cell.powerup_type >= 1 && cell.powerup_type <= 5) {
                out.structures.push_back(SceneStructure{SceneStructureKind::PowerUp, anim_powerup[cell.powerup_type],
                                                        powerup_tile_id_for_type(cell.powerup_type), c, r, cell.powerup_type, false});
            }
        }
    }

    if (!cache.has_anthill_bases) {
        for (const auto& a : grid.anthills()) {
            if (fog && a.team_id != inputs.viewer_team_id &&
                !world.is_tile_revealed(static_cast<int32_t>(a.x), static_cast<int32_t>(a.y))) continue;
            const uint8_t team = static_cast<uint8_t>(a.team_id % 4u);
            out.structures.push_back(SceneStructure{SceneStructureKind::Anthill, anim_hill[team], hill_tile_id_for_team(team),
                                                    static_cast<int32_t>(a.x), static_cast<int32_t>(a.y), team, false});
        }
    }
}

void build_entities(const ants::sim::WorldState& world,
                    const SceneLevelCache& cache,
                    const SceneInputs& inputs,
                    SceneList& out) {
    // 1. Block-1 object-list plants (clovers, flowers)
    const int32_t pad_px = std::max<int32_t>(0, inputs.cull_margin_tiles) * kSceneTileSize;
    for (const auto& spr : cache.object_list_sprites) {
        if (inputs.cull_enabled) {
            const int32_t x0 = (inputs.archive != nullptr) ? spr.bounds.x0 : -160;
            const int32_t y0 = (inputs.archive != nullptr) ? spr.bounds.y0 : -160;
            const int32_t x1 = (inputs.archive != nullptr) ? spr.bounds.x1 : 160;
            const int32_t y1 = (inputs.archive != nullptr) ? spr.bounds.y1 : 160;
            if ((inputs.archive != nullptr && !spr.bounds.valid) ||
                spr.px + x1 <= inputs.cam_x - pad_px || spr.px + x0 >= inputs.cam_x + inputs.view_w + pad_px ||
                spr.py + y1 <= inputs.cam_y - pad_px || spr.py + y0 >= inputs.cam_y + inputs.view_h + pad_px) {
                continue;
            }
        }
        const uint32_t idx = static_cast<uint32_t>(out.plants.size());
        out.plants.push_back(ScenePlant{spr.anim_id, spr.tile_id, spr.col, spr.row, spr.px, spr.py, spr.py});
        out.sorted_entities.push_back(SceneSortEntry{spr.py, SceneSortKind::Plant, idx});
    }

    // 2. Ants (single source of truth for Fog of War via health::ant_drawn)
    for (const auto& a : world.ants) {
        if (!health::ant_drawn(world, inputs.viewer_team_id, a)) continue;
        const AntClipPrediction pred = scene_list::predict_ant_clip(a, inputs.archive, inputs.sub_tick_ms);
        const int32_t draw_x = a.px + pred.dx;
        const int32_t draw_y = a.py + pred.dy;
        const uint32_t idx = static_cast<uint32_t>(out.ants.size());
        out.ants.push_back(SceneAnt{
            a.id, a.player_id, a.type, a.raw_type, a.state, a.facing, a.action,
            a.px, a.py, pred.dx, pred.dy, draw_x, draw_y, a.tile_x, a.tile_y, draw_y,
            a.hp, a.max_hp, a.anim_state, a.loco_clip, static_cast<uint16_t>(pred.frame),
            a.loco_mirrored, a.loco_left_ms, pred.sub_frame_ms, pred.frame_dur_ms, pred.clip_elapsed_ms,
            a.is_holding, a.carried_points, a.is_stunned, a.is_swimming, a.is_drowning, a.is_on_mud,
            a.frozen, a.burn_elapsed_ms, a.flight_drop_elev, a.emote_kind, a.emote_elapsed_ticks});
        out.sorted_entities.push_back(SceneSortEntry{draw_y, SceneSortKind::Ant, idx});

        if (inputs.health_setting.style == health::Style::Bar &&
            health::shown(inputs.health_setting.when, a.hp, a.max_hp, a.frozen)) {
            out.health_marks.push_back(
                SceneHealthMark{a.id, draw_x, draw_y, static_cast<int32_t>(a.hp), static_cast<int32_t>(a.max_hp)});
        }
    }

    // 3. Visual effects (fog-gated when eff.fog_gated is true; hidden in shroud & unexplored)
    for (const auto& eff : world.effects) {
        if (eff.fog_gated && world.fog_of_war_enabled &&
            !world.is_tile_visible(eff.px / kSceneTileSize, eff.py / kSceneTileSize)) {
            continue;
        }
        int32_t anim_id = -1;
        const ants::assets::AnimationSequence* anim = nullptr;
        if (inputs.archive != nullptr) {
            anim = find_anim_case_insensitive(inputs.archive, eff.anim_name, anim_id);
            if (!anim || anim->subitems.empty()) continue;
        }

        const uint32_t elapsed_ms = eff.elapsed_ms + inputs.sub_tick_ms;
        uint32_t duration_ms = eff.duration_ms;
        size_t sub_idx = 0;
        if (eff.looping) {
            if (anim != nullptr) {
                uint32_t total = 0;
                for (const auto& sub : anim->subitems) total += sub.val3;
                if (duration_ms == 0u) duration_ms = total;
                const int32_t f = scene_list::effect_frame_at(*anim, (total > 0) ? (elapsed_ms % total) : 0u);
                sub_idx = (f < 0) ? anim->subitems.size() - 1 : static_cast<size_t>(f);
            }
        } else {
            const uint32_t lifetime_ms =
                (eff.duration_ms > 0) ? eff.duration_ms : static_cast<uint32_t>(eff.total_frames) * 50u;
            duration_ms = lifetime_ms;
            if (elapsed_ms >= lifetime_ms) continue;
            if (anim != nullptr) {
                const int32_t f = scene_list::effect_frame_at(*anim, elapsed_ms);
                sub_idx = (f < 0) ? anim->subitems.size() - 1 : static_cast<size_t>(f);
            }
        }

        const int32_t sort_y = (eff.y_key != 0) ? eff.y_key : eff.py;
        const uint32_t idx = static_cast<uint32_t>(out.effects.size());
        out.effects.push_back(SceneEffect{eff.anim_name, anim_id, eff.px, eff.py, sort_y, sub_idx, elapsed_ms, duration_ms, eff.looping});
        out.sorted_entities.push_back(SceneSortEntry{sort_y, SceneSortKind::Effect, idx});
    }

    // 4. Falling flower dropper droplets (fog-gated at drop tile; Active Vision only)
    for (const auto& fd : world.flower_droppers) {
        if (!fd.is_dropping || (world.fog_of_war_enabled && !world.is_tile_visible(fd.drop_x, fd.drop_y))) continue;
        const size_t kind_idx = (fd.powerup_type <= 4u) ? static_cast<size_t>(fd.powerup_type) : 1u;
        const int32_t anim_id = cache.valid
            ? cache.anim_id_dropper[kind_idx]
            : resolve_named_anim(inputs.archive, kDropperNames[kind_idx], kDropperFallbacks[kind_idx]);
        const uint32_t elapsed_ms = fd.drop_elapsed_ms + inputs.sub_tick_ms;
        size_t frame = 0;
        if (!archive_frame_for_id(inputs.archive, anim_id, elapsed_ms, false, frame)) continue;
        const int32_t px = fd.drop_x * kSceneTileSize, py = fd.drop_y * kSceneTileSize;
        const uint32_t idx = static_cast<uint32_t>(out.flower_droppers.size());
        out.flower_droppers.push_back(
            SceneFlowerDropper{anim_id, fd.powerup_type, fd.drop_x, fd.drop_y, px, py, py, frame, elapsed_ms});
        out.sorted_entities.push_back(SceneSortEntry{py, SceneSortKind::FlowerDropper, idx});
    }

    std::stable_sort(out.sorted_entities.begin(), out.sorted_entities.end(),
                     [](const SceneSortEntry& a, const SceneSortEntry& b) { return a.sort_y < b.sort_y; });
}

void build_fog_layer(const ants::sim::WorldState& world, const SceneInputs& inputs, SceneList& out) {
    if (!world.fog_of_war_enabled || world.fog_revealed.empty() || world.width == 0 || world.height == 0) return;
    const CullBounds b = tile_cull_bounds(world.width, world.height, inputs, 0);
    auto is_fog = [&](int32_t x, int32_t y) -> int32_t {
        if (x < 0 || x >= static_cast<int32_t>(world.width) || y < 0 || y >= static_cast<int32_t>(world.height)) return 1;
        return world.is_tile_revealed(x, y) ? 0 : 1;
    };
    for (int32_t r = b.r0; r <= b.r1; ++r) {
        for (int32_t c = b.c0; c <= b.c1; ++c) {
            if (world.is_tile_revealed(c, r)) continue;
            const int32_t c0 = is_fog(c, r - 1), c1 = is_fog(c + 1, r), c2 = is_fog(c, r + 1), c3 = is_fog(c - 1, r);
            const int32_t idx = ((c0 * 2 + c1) * 2 + 2 + c2) * 2 + c3;
            if (idx < 4 || idx > 19) continue;
            const uint8_t mask = static_cast<uint8_t>((c0 << 0) | (c1 << 1) | (c2 << 2) | (c3 << 3));
            out.fog_tiles.push_back(SceneFogTile{c, r, kFogDitherSpriteLut[idx], mask});
        }
    }
}

void build_overlays(const ants::sim::WorldState& world,
                    const ants::sim::Grid& grid,
                    const SceneLevelCache& cache,
                    const SceneInputs& inputs,
                    SceneList& out) {
    // 1. Dud-bomb burn overlays (a?bu301, fog-gated to Active Vision for enemy ants)
    for (const auto& a : world.ants) {
        if (a.burn_elapsed_ms < 0 || (world.fog_of_war_enabled && !health::ant_drawn(world, inputs.viewer_team_id, a))) continue;
        const size_t type_idx = static_cast<size_t>(a.type) % 6u;
        const int32_t anim_id = cache.valid
            ? cache.anim_id_burn[type_idx]
            : resolve_named_anim(inputs.archive, kBurnNames[type_idx], kBurnFallbacks[type_idx]);
        const uint32_t elapsed = static_cast<uint32_t>(a.burn_elapsed_ms) + inputs.sub_tick_ms;
        size_t frame = 0;
        if (!archive_frame_for_id(inputs.archive, anim_id, elapsed, true, frame)) continue;
        const int64_t created_ms = inputs.overlay_now_ms - static_cast<int64_t>(a.burn_elapsed_ms);
        const uint32_t idx = static_cast<uint32_t>(out.burn_overlays.size());
        out.burn_overlays.push_back(
            SceneBurnOverlay{a.id, a.player_id, a.type, anim_id, a.px, a.py, elapsed, frame, created_ms});
        out.sorted_overlays.push_back(SceneOverlayEntry{created_ms, SceneOverlayKind::Burn, idx});
    }

    // 2. Selection markers (ears): fog-gated (only for visible ants emitted in out.ants)
    std::vector<uint32_t> selected;
    if (inputs.selected_unit_ids != nullptr && !inputs.selected_unit_ids->empty()) selected = *inputs.selected_unit_ids;
    else if (inputs.selected_unit_id > 0) selected.push_back(static_cast<uint32_t>(inputs.selected_unit_id));
    if (inputs.selection_clocks != nullptr) {
        auto& ears = inputs.selection_clocks->ears;
        for (auto it = ears.begin(); it != ears.end();) {
            it = (std::find(selected.begin(), selected.end(), it->first) == selected.end()) ? ears.erase(it) : std::next(it);
        }
    }
    for (uint32_t id : selected) {
        const SceneAnt* ant = nullptr;
        for (const auto& sa : out.ants) { if (sa.id == id) { ant = &sa; break; } }
        if (ant == nullptr || ant->anim_state == static_cast<uint16_t>(ants::sim::UnitState::Infiltrating)) continue;

        int64_t start_ms = std::max<int64_t>(1, inputs.overlay_now_ms);
        if (inputs.selection_clocks != nullptr) {
            auto& st = inputs.selection_clocks->ears[id];
            if (st.start_ms == 0 || st.hp != ant->hp) {
                st.hp = ant->hp;
                st.start_ms = std::max<int64_t>(1, inputs.overlay_now_ms);
            }
            start_ms = st.start_ms;
        }
        const uint32_t ears_id = (ant->hp >= health::kGreenFrom) ? 58u : (ant->hp <= health::kRedUpTo) ? 61u : 60u;
        const uint32_t elapsed = static_cast<uint32_t>(std::max<int64_t>(0, inputs.overlay_now_ms - start_ms));
        size_t frame = 0;
        if (!archive_frame_for_id(inputs.archive, static_cast<int32_t>(ears_id), elapsed, true, frame)) continue;
        const uint32_t idx = static_cast<uint32_t>(out.selection_markers.size());
        out.selection_markers.push_back(
            SceneSelectionMarker{id, ears_id, ant->draw_x, ant->draw_y, start_ms, elapsed, frame, start_ms});
        out.sorted_overlays.push_back(SceneOverlayEntry{start_ms, SceneOverlayKind::SelectionMarker, idx});
    }

    // 3. Anthill selection brackets ("hillears")
    if (inputs.selected_base_team_id < 0) {
        if (inputs.selection_clocks != nullptr) inputs.selection_clocks->hill_marker_team = -1;
    } else {
        int32_t ax = -1, ay = -1;
        if (cache.has_anthill_bases && inputs.selected_base_team_id < 4 &&
            cache.anthill_bases[static_cast<size_t>(inputs.selected_base_team_id)].x >= 0) {
            const auto& base = cache.anthill_bases[static_cast<size_t>(inputs.selected_base_team_id)];
            ax = base.x * kSceneTileSize + 2 * kSceneTileSize;
            ay = base.y * kSceneTileSize + 2 * kSceneTileSize;
        } else {
            for (const auto& a : grid.anthills()) {
                if (static_cast<int32_t>(a.team_id) == inputs.selected_base_team_id) {
                    ax = static_cast<int32_t>(a.x) * kSceneTileSize + kSceneTileSize;
                    ay = static_cast<int32_t>(a.y) * kSceneTileSize + kSceneTileSize;
                    break;
                }
            }
        }
        if (ax >= 0) {
            int64_t start_ms = inputs.overlay_now_ms;
            if (inputs.selection_clocks != nullptr) {
                if (inputs.selection_clocks->hill_marker_team != inputs.selected_base_team_id) {
                    inputs.selection_clocks->hill_marker_team = inputs.selected_base_team_id;
                    inputs.selection_clocks->hill_marker_start_ms = inputs.overlay_now_ms;
                }
                start_ms = inputs.selection_clocks->hill_marker_start_ms;
            }
            const uint32_t elapsed = static_cast<uint32_t>(std::max<int64_t>(0, inputs.overlay_now_ms - start_ms));
            out.has_hill_brackets = true;
            out.hill_brackets = SceneHillBrackets{inputs.selected_base_team_id, ax, ay, start_ms, elapsed, start_ms};
            out.sorted_overlays.push_back(SceneOverlayEntry{start_ms, SceneOverlayKind::HillBrackets, 0u});
        }
    }

    // 4. World-space transient sprites (click markers such as "xmarks")
    if (inputs.transient_effects != nullptr) {
        for (const auto& eff : *inputs.transient_effects) {
            if (eff.is_screen_space) continue;
            int32_t anim_id = -1;
            const ants::assets::AnimationSequence* anim = nullptr;
            if (inputs.archive != nullptr) {
                anim = find_anim_case_insensitive(inputs.archive, eff.anim_name, anim_id);
                if (!anim || anim->subitems.empty()) continue;
            }
            const uint32_t elapsed_ms = static_cast<uint32_t>(eff.elapsed_sec * 1000.0f);
            size_t sub_idx = 0;
            if (anim != nullptr) {
                const int32_t f = scene_list::effect_frame_at(*anim, elapsed_ms);
                sub_idx = (f < 0) ? anim->subitems.size() - 1 : static_cast<size_t>(f);
            }
            const int64_t created_ms = inputs.overlay_now_ms - static_cast<int64_t>(elapsed_ms);
            const uint32_t idx = static_cast<uint32_t>(out.transient_sprites.size());
            out.transient_sprites.push_back(
                SceneTransientSprite{eff.anim_name, anim_id, eff.px, eff.py, sub_idx, elapsed_ms, created_ms});
            out.sorted_overlays.push_back(SceneOverlayEntry{created_ms, SceneOverlayKind::Transient, idx});
        }
    }

    // 5. Score bubbles
    for (const auto& b : world.score_bubbles) {
        const uint32_t t = b.elapsed_ms + inputs.sub_tick_ms;
        if (t >= 400u || b.amount == 0) continue;
        const int32_t steps = static_cast<int32_t>(std::min<uint32_t>(20u, t / 20u + 1u));
        const int32_t y = b.y + (b.amount > 0 ? -5 : 5) * steps;
        const int64_t created_ms = inputs.overlay_now_ms - static_cast<int64_t>(t);
        const uint32_t idx = static_cast<uint32_t>(out.score_bubbles.size());
        out.score_bubbles.push_back(SceneScoreBubble{b.amount, b.x, y, created_ms});
        out.sorted_overlays.push_back(SceneOverlayEntry{created_ms, SceneOverlayKind::ScoreBubble, idx});
    }

    // Stable sort by creation timestamp (newest on top).
    std::stable_sort(out.sorted_overlays.begin(), out.sorted_overlays.end(),
                     [](const SceneOverlayEntry& a, const SceneOverlayEntry& b) { return a.created_ms < b.created_ms; });
}

}  // namespace

// ============================================================================
// SceneLevelCache
// ============================================================================

SceneLevelCache SceneLevelCache::build(const ants::assets::LevelData& level,
                                       const ants::assets::AssetArchive* archive) {
    SceneLevelCache cache{};
    cache.width = level.width;
    cache.height = level.height;
    cache.is_extended = level.is_extended();
    const size_t anim_count =
        (archive != nullptr) ? archive->animation_count() : static_cast<size_t>(ants::sim::movement::kTileIdCount);
    cache.archive_anim_count = anim_count;

    // Positional dictionary -> Table-4 animation ID.
    cache.tile_anim_id.assign(level.tile_dictionary.size(), -1);
    for (size_t i = 0; i < level.tile_dictionary.size(); ++i) {
        const std::string& name = level.tile_dictionary[i];
        if (name.empty() || name == "." || ants::assets::start_marker_team_of_id(static_cast<uint16_t>(i)) >= 0) continue;
        const std::string low = to_lower(name);
        int32_t id = -1;
        if (archive != nullptr) {
            if (i < anim_count && to_lower(archive->get_animation(static_cast<uint32_t>(i)).name) == low) {
                id = static_cast<int32_t>(i);
            } else {
                id = archive->find_animation_id(name);
                if (id < 0) id = archive->find_animation_id(low);
            }
        } else if (i < anim_count) {
            id = static_cast<int32_t>(i);
        }
        cache.tile_anim_id[i] = id;
    }

    // Built-in animations (archive lookup when available, authentic CHD numeric IDs otherwise).
    cache.anim_id_plus = resolve_named_anim(archive, "plus", 1169);
    cache.anim_id_minus = resolve_named_anim(archive, "minus", 1170);
    for (int d = 0; d < 10; ++d) {
        const std::string dname = "dig" + std::to_string(d);
        cache.anim_id_digit[static_cast<size_t>(d)] = resolve_named_anim(archive, dname.c_str(), 1306 + d);
    }
    cache.anim_id_fire = resolve_named_anim(archive, "wallup04", 134);
    cache.anim_id_lunchbox = resolve_named_anim(archive, "lunchbox", 356);
    for (size_t i = 0; i < 4; ++i) {
        cache.anim_id_bomb[i] = resolve_named_anim(archive, kBombNames[i], kBombFallbacks[i]);
        cache.anim_id_hill[i] = resolve_named_anim(archive, kHillNames[i], kHillFallbacks[i]);
    }
    cache.anim_id_powerup[0] = -1;
    for (size_t i = 1; i < 6; ++i) cache.anim_id_powerup[i] = resolve_named_anim(archive, kPowerUpNames[i], kPowerUpFallbacks[i]);
    for (size_t i = 0; i < 5; ++i) cache.anim_id_dropper[i] = resolve_named_anim(archive, kDropperNames[i], kDropperFallbacks[i]);
    for (size_t i = 0; i < 6; ++i) cache.anim_id_burn[i] = resolve_named_anim(archive, kBurnNames[i], kBurnFallbacks[i]);

    // 4x4 anthill footprints and layer-2 anchor cells (strictly by numeric ID 245..248).
    cache.anthill_bases.fill(SceneCellCoord{-1, -1});
    cache.hill_anchor_cell.fill(SceneCellCoord{-1, -1});
    cache.has_anthill_bases = false;
    for (uint32_t y = 0; y < level.height; ++y) {
        for (uint32_t x = 0; x < level.width; ++x) {
            const auto& c2 = level.get_cell_layer2(x, y);
            const int team = ants::assets::hill_team_of_id(c2.tile_index);
            if (team < 0) continue;
            const size_t st = static_cast<size_t>(team);
            if (cache.anthill_bases[st].x < 0 || static_cast<int32_t>(x) < cache.anthill_bases[st].x)
                cache.anthill_bases[st].x = static_cast<int32_t>(x);
            if (cache.anthill_bases[st].y < 0 || static_cast<int32_t>(y) < cache.anthill_bases[st].y)
                cache.anthill_bases[st].y = static_cast<int32_t>(y);
            cache.has_anthill_bases = true;
            if ((c2.flags & 1u) != 0) cache.hill_anchor_cell[st] = SceneCellCoord{static_cast<int32_t>(x), static_cast<int32_t>(y)};
        }
    }
    for (size_t t = 0; t < 4; ++t) {
        if (cache.anthill_bases[t].x >= 0 && cache.hill_anchor_cell[t].x < 0)
            cache.hill_anchor_cell[t] = SceneCellCoord{cache.anthill_bases[t].x + 1, cache.anthill_bases[t].y + 1};
    }

    // Layer-2 static objects via anchor flag ((flags & 1) != 0); supports up to 2048x2048 Extended maps.
    cache.object_index_by_cell.assign(static_cast<size_t>(level.width) * static_cast<size_t>(level.height), -1);
    for (uint32_t y = 0; y < level.height; ++y) {
        for (uint32_t x = 0; x < level.width; ++x) {
            const auto& c2 = level.get_cell_layer2(x, y);
            if (c2.is_empty() || c2.tile_index == 0xFFFFu || c2.tile_index == 0x7FFEu) continue;
            if (ants::sim::movement::is_powerup_tile(c2.tile_index) ||
                ants::sim::is_original_bomb_tile(c2.tile_index) || c2.tile_index == ants::sim::TILE_FIREWALL ||
                is_bridge_tile_or_4b(c2.tile_index) || ants::assets::hill_team_of_id(c2.tile_index) >= 0 ||
                ants::assets::start_marker_team_of_id(c2.tile_index) >= 0) {
                continue;
            }
            if (c2.tile_index >= level.tile_dictionary.size()) continue;
            const std::string& tname = level.tile_dictionary[c2.tile_index];
            if (tname.empty() || tname == ".") continue;
            const std::string low = to_lower(tname);
            if (low.rfind("pu_", 0) == 0 || low.rfind("pu", 0) == 0 || (c2.flags & 1u) == 0) continue;

            const int32_t anim_id = cache.tile_anim_id[c2.tile_index];
            if (anim_id < 0) continue;
            const bool is_food =
                (ants::sim::movement::tile_flags_of(c2.tile_index) & ants::sim::movement::kTileFlagFood) != 0;
            cache.object_index_by_cell[static_cast<size_t>(y) * level.width + x] =
                static_cast<int32_t>(cache.static_decor_objects.size());
            cache.static_decor_objects.push_back(
                StaticMapObject{anim_id, c2.tile_index, static_cast<uint16_t>(x), static_cast<uint16_t>(y), is_food, false});
        }
    }

    // Block-2 food objects override whatever Layer 2 of the file held at their anchor (SetTile clears it).
    for (const auto& fs : level.food_schedules) {
        if (fs.x >= level.width || fs.y >= level.height) continue;
        int32_t& slot = cache.object_index_by_cell[static_cast<size_t>(fs.y) * level.width + fs.x];
        if (slot < 0) {
            slot = static_cast<int32_t>(cache.static_decor_objects.size());
            cache.static_decor_objects.emplace_back();
        }
        cache.static_decor_objects[static_cast<size_t>(slot)] = StaticMapObject{-1, 0x7FFEu, fs.x, fs.y, true, true};
    }

    // Block-1 object-list sprites: strictly filter by is_plant_object_tile (drops junk records) and resolve by numeric ID.
    for (const auto& sp_item : level.anthill_spawns) {
        if (sp_item.team_id != 255) continue;
        if (!ants::sim::movement::is_plant_object_tile(sp_item.tile_id) || sp_item.tile_id >= anim_count) continue;
        const int32_t aid = static_cast<int32_t>(sp_item.tile_id);
        const int32_t px = static_cast<int32_t>(sp_item.x) * kSceneTileSize + kSceneTileSize / 2;
        const int32_t py = static_cast<int32_t>(sp_item.y) * kSceneTileSize + kSceneTileSize / 2;
        cache.object_list_sprites.push_back(
            ObjectListSprite{aid, sp_item.tile_id, sp_item.x, sp_item.y, px, py, compute_anim_bounds(archive, aid)});
    }
    std::stable_sort(cache.object_list_sprites.begin(), cache.object_list_sprites.end(),
                     [](const ObjectListSprite& a, const ObjectListSprite& b) { return a.py < b.py; });

    cache.valid = true;
    return cache;
}

int32_t SceneLevelCache::layer1_anim_id(uint16_t terrain_id) const noexcept {
    if (terrain_id < tile_anim_id.size() && tile_anim_id[terrain_id] >= 0) return tile_anim_id[terrain_id];
    // Forced always-loaded tiles (such as flower1a id 410) resolve strictly by numeric ID even when dotted.
    if (ants::assets::tile_always_loaded(terrain_id) && ants::assets::start_marker_team_of_id(terrain_id) < 0 &&
        terrain_id < archive_anim_count) {
        return static_cast<int32_t>(terrain_id);
    }
    return -1;
}

int32_t SceneLevelCache::food_stage_anim_id(uint16_t tile_id) const noexcept {
    if (tile_id < tile_anim_id.size() && tile_anim_id[tile_id] >= 0) return tile_anim_id[tile_id];
    return (tile_id < archive_anim_count) ? static_cast<int32_t>(tile_id) : -1;
}

// ============================================================================
// SceneList & scene_list functions
// ============================================================================

void SceneList::clear() noexcept {
    level_set = false;
    fog_enabled = false;
    map_width = map_height = 0;
    terrain.clear(); structures.clear(); plants.clear(); ants.clear();
    effects.clear(); flower_droppers.clear(); sorted_entities.clear(); fog_tiles.clear();
    burn_overlays.clear(); selection_markers.clear();
    has_hill_brackets = false; hill_brackets = SceneHillBrackets{};
    transient_sprites.clear(); score_bubbles.clear(); sorted_overlays.clear(); health_marks.clear();
}

namespace scene_list {

size_t looping_frame_at(const ants::assets::AnimationSequence& seq, uint32_t now_ms) noexcept {
    if (seq.subitems.empty()) return 0;
    uint32_t total_ms = 0;
    for (const auto& sub : seq.subitems) total_ms += (sub.val3 > 0 ? sub.val3 : 100u);
    if (total_ms == 0) return 0;
    const uint32_t t = now_ms % total_ms;
    uint32_t accum = 0;
    for (size_t i = 0; i < seq.subitems.size(); ++i) {
        accum += (seq.subitems[i].val3 > 0 ? seq.subitems[i].val3 : 100u);
        if (t < accum) return i;
    }
    return 0;
}

int32_t effect_frame_at(const ants::assets::AnimationSequence& seq, uint32_t elapsed_ms) noexcept {
    uint32_t end = 0;
    for (size_t i = 0; i < seq.subitems.size(); ++i) {
        end += seq.subitems[i].val3;
        if (elapsed_ms < end) return static_cast<int32_t>(i);
    }
    return -1;
}

const ants::assets::AnimationSequence* ant_loco_sequence(const ants::assets::AssetArchive* archive,
                                                         const ants::sim::AntSnapshot& ant) {
    if (archive == nullptr || ant.loco_clip == 0x7FFEu || ant.loco_clip >= archive->animation_count()) return nullptr;
    const auto& stored = archive->get_animation(ant.loco_clip);
    if (!ant.loco_mirrored) return &stored;
    if (stored.name.size() > 3) {
        const char digit = stored.name[stored.name.size() - 3];
        const int mirrored_dir = (digit == '2') ? 5 : (digit == '9') ? 6 : (digit == '8') ? 7 : -1;
        if (mirrored_dir >= 0) {
            return archive->get_directional_animation(stored.name.substr(0, stored.name.size() - 3),
                                                      static_cast<ants::assets::Direction>(mirrored_dir));
        }
    }
    return nullptr;
}

AntClipPrediction predict_ant_clip(const ants::sim::AntSnapshot& ant,
                                   const ants::assets::AssetArchive* archive,
                                   uint32_t sub_tick_ms) {
    AntClipPrediction p{};
    const ants::assets::AnimationSequence* seq = ant_loco_sequence(archive, ant);
    const ants::sim::movement::MotionClip tbl =
        (seq == nullptr) ? ants::sim::movement::clip_by_chd(ant.loco_clip, ant.loco_mirrored)
                         : ants::sim::movement::MotionClip{};

    const size_t count = (seq != nullptr) ? seq->subitems.size() : static_cast<size_t>(tbl.count);
    if (count == 0) {
        p.frame = ant.loco_frame;
        return p;
    }

    auto frame_dx = [&](size_t i) -> int32_t {
        return (seq != nullptr) ? seq->subitems[i].val1 : static_cast<int32_t>(tbl.dx(static_cast<uint16_t>(i)));
    };
    auto frame_dy = [&](size_t i) -> int32_t {
        return (seq != nullptr) ? seq->subitems[i].val2 : static_cast<int32_t>(tbl.dy(static_cast<uint16_t>(i)));
    };
    auto frame_dur = [&](size_t i) -> uint32_t {
        return (seq != nullptr) ? seq->subitems[i].val3 : static_cast<uint32_t>(tbl.duration(static_cast<uint16_t>(i)));
    };

    p.frame = std::min<size_t>(ant.loco_frame, count - 1);
    const int32_t start_dur = std::max<int32_t>(1, static_cast<int32_t>(frame_dur(p.frame)));
    using S = ants::sim::UnitState;
    if (ant.state != S::Burn) {
        const bool loops = (ant.state == S::Idle || ant.state == S::GuardIdle);
        int32_t left = static_cast<int32_t>(ant.loco_left_ms);
        int32_t t = static_cast<int32_t>(sub_tick_ms);
        bool advanced = false;
        for (int guard = 0; guard < 64 && t >= left; ++guard) {
            if (p.frame + 1 < count) {
                t -= left;
                p.dx += frame_dx(p.frame);
                p.dy += frame_dy(p.frame);
                ++p.frame;
                advanced = true;
            } else if (loops) {
                t -= left;
                p.frame = 0;
                advanced = true;
            } else {
                break;
            }
            left = std::max<int32_t>(1, static_cast<int32_t>(frame_dur(p.frame)));
        }
        const int32_t cur_dur = std::max<int32_t>(1, static_cast<int32_t>(frame_dur(p.frame)));
        p.frame_dur_ms = static_cast<uint32_t>(cur_dur);
        p.sub_frame_ms = advanced
            ? static_cast<uint32_t>(std::clamp<int32_t>(t, 0, cur_dur))
            : static_cast<uint32_t>(std::clamp<int32_t>(start_dur - std::max<int32_t>(0, left - t), 0, start_dur));
    } else {
        p.frame_dur_ms = static_cast<uint32_t>(start_dur);
        const int32_t rem = std::max<int32_t>(0, static_cast<int32_t>(ant.loco_left_ms));
        p.sub_frame_ms = static_cast<uint32_t>(std::clamp<int32_t>(start_dur - rem, 0, start_dur));
    }
    uint32_t prior = 0;
    for (size_t i = 0; i < p.frame; ++i) prior += frame_dur(i);
    p.clip_elapsed_ms = prior + p.sub_frame_ms;
    return p;
}

void build(const ants::sim::WorldState& world,
           const ants::sim::Grid& grid,
           const SceneLevelCache& cache,
           const SceneInputs& inputs,
           SceneList& out) {
    out.clear();
    out.level_set = cache.valid;
    out.fog_enabled = world.fog_of_war_enabled;
    out.map_width = grid.width();
    out.map_height = grid.height();

    if (inputs.include_terrain) build_terrain_layer(grid, cache, inputs, out);
    if (inputs.include_structures) build_structure_layer(world, grid, cache, inputs, out);
    if (inputs.include_entities) build_entities(world, cache, inputs, out);
    if (inputs.include_fog) build_fog_layer(world, inputs, out);
    if (inputs.include_overlays) build_overlays(world, grid, cache, inputs, out);
}

}  // namespace scene_list
}  // namespace ants::app
