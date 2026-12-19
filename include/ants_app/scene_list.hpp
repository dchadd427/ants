#pragma once

// Pure-C++ render-agnostic SceneList and immutable SceneLevelCache (zero SDL / GL dependencies).
//
// Extracts all renderable world state for one frame from const sim::WorldState + const sim::Grid + immutable
// SceneLevelCache (built at set_level()). Acts as the single source of truth for:
//   - All 540-map & Extended-map quirks (anchor mismatches, dotted-dictionary forced tiles resolved strictly by
//     numeric ID, Block-1 junk filtering via is_plant_object_tile, Block-2 non-food fallback, Layer-1 non-ground
//     tile IDs such as 302 / 410, and Extended-map int16_t relative anchors up to 2048x2048).
//   - Fog-of-War gating across ants, burn overlays, food, bombs, fire walls, lunchboxes, power-ups, flower
//     droppers, selection markers, health marks, and fog-gated VisualEffects (hidden entities are never emitted).
//   - Continuous sub-tick ant clip timing (predict_ant_clip) and y-sorted / creation-sorted ordering for 0-pixel
//     2D parity and shared 3D consumption.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "ants_app/health_changes.hpp"
#include "ants_app/health_marks.hpp"
#include "ants_app/screen_layout.hpp"
#include "ants_assets/asset_archive.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_sim/grid.hpp"
#include "ants_sim/sim_engine.hpp"

namespace ants::app {

inline constexpr int32_t kSceneTileSize = ants::sim::TILE_PIXELS;
inline constexpr int32_t kScene3DCullMarginTiles = 6;
inline constexpr uint16_t kGetPowClipId = 55u;

/// Client-side transient visual effect (e.g. xmarks ground click indicator).
struct TransientEffect {
    std::string anim_name;
    int32_t px{0};
    int32_t py{0};
    float elapsed_sec{0.0f};
    bool is_screen_space{false};
};

/// Plain integer 2D grid coordinate (pure C++, no SDL_Point).
struct SceneCellCoord {
    int32_t x{-1};
    int32_t y{-1};

    constexpr bool operator==(const SceneCellCoord& o) const noexcept { return x == o.x && y == o.y; }
    constexpr bool operator!=(const SceneCellCoord& o) const noexcept { return !(*this == o); }
};

/// Union of the sprite part rectangles of every frame of one animation, relative to its anchor (for culling).
struct AnimBounds {
    bool valid{false};
    int32_t x0{0};
    int32_t y0{0};
    int32_t x1{0};
    int32_t y1{0};
};

/// Layer-2 object instance (rocks, grass, toys, food ...) anchored at one cell.
struct StaticMapObject {
    int32_t anim_id{-1};        // Table-4 animation ID of the tile placed by the map (-1 for Block-2 food)
    uint16_t tile_id{0x7FFEu};  // Original LVL tile_index (for numeric ID / 3D item lookup)
    uint16_t anchor_x{0};       // Anchor cell column (supports up to 2048+ Extended maps)
    uint16_t anchor_y{0};       // Anchor cell row
    bool is_food{false};        // Food pile: stage & footprint read from live grid cells
    bool from_block2{false};    // Registered/overridden from Block-2 food_schedules
};

/// Object-list sprite (Block-1 entries with team 255 passing is_plant_object_tile: clovers, flowers, etc.).
struct ObjectListSprite {
    int32_t anim_id{-1};        // Resolved strictly by numeric tile_id
    uint16_t tile_id{0};        // Original Block-1 tile_id
    uint16_t col{0};
    uint16_t row{0};
    int32_t px{0};              // Cell center world X (col * 32 + 16)
    int32_t py{0};              // Cell center world Y (row * 32 + 16)
    AnimBounds bounds{};        // Precomputed animation bounds (immutable after set_level)
};

/// Immutable per-level cache populated once at set_level().
struct SceneLevelCache {
    uint32_t width{0};
    uint32_t height{0};
    bool valid{false};
    bool is_extended{false};
    size_t archive_anim_count{0};

    // Positional dictionary index -> Table-4 animation ID (-1 when empty, ".", or start marker).
    std::vector<int32_t> tile_anim_id;

    // Built-in animation IDs (resolved from archive when provided, else authentic numeric CHD IDs).
    int32_t anim_id_plus{-1};
    int32_t anim_id_minus{-1};
    std::array<int32_t, 10> anim_id_digit{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    int32_t anim_id_fire{-1};
    int32_t anim_id_lunchbox{-1};
    std::array<int32_t, 4> anim_id_bomb{-1, -1, -1, -1};         // green, red, blue, black (player IDs 0..3)
    std::array<int32_t, 6> anim_id_powerup{-1, -1, -1, -1, -1, -1}; // indexed by powerup_type 1..5
    std::array<int32_t, 4> anim_id_hill{-1, -1, -1, -1};         // GREENHILL, REDHILL, BLUEHILL, BLACKHILL
    std::array<int32_t, 5> anim_id_dropper{-1, -1, -1, -1, -1};  // 0:BOMB, 1:COMB, 2:THIEF, 3:SWIM, 4:FIRE
    std::array<int32_t, 6> anim_id_burn{-1, -1, -1, -1, -1, -1}; // indexed by AntType 0..5

    std::array<SceneCellCoord, 4> hill_anchor_cell{};
    std::array<SceneCellCoord, 4> anthill_bases{};
    bool has_anthill_bases{false};

    std::vector<StaticMapObject> static_decor_objects;
    std::vector<int32_t> object_index_by_cell; // anchor cell (row * width + col) -> index in static_decor_objects (-1)
    std::vector<ObjectListSprite> object_list_sprites;

    /// Build an immutable cache from parsed LevelData and optional AssetArchive.
    static SceneLevelCache build(const ants::assets::LevelData& level,
                                 const ants::assets::AssetArchive* archive = nullptr);

    /// Resolve a Layer-1 tile ID to its Table-4 animation ID, handling forced always-loaded IDs even when dotted.
    int32_t layer1_anim_id(uint16_t terrain_id) const noexcept;

    /// Resolve a live food (or Block-2 fallback) stage tile ID to its Table-4 animation ID.
    int32_t food_stage_anim_id(uint16_t tile_id) const noexcept;
};

/// Sub-tick prediction for one ant's locomotion or action clip.
struct AntClipPrediction {
    size_t frame{0};
    int32_t dx{0};
    int32_t dy{0};
    uint32_t sub_frame_ms{0};     // Continuous elapsed ms inside predicted frame
    uint32_t frame_dur_ms{0};     // Total duration of predicted frame in ms
    uint32_t clip_elapsed_ms{0};  // Continuous elapsed ms from start of clip
};

/// Layer-1 ground tile entry.
struct SceneTerrainTile {
    int32_t col{0};
    int32_t row{0};
    uint16_t terrain_id{0};
    int32_t anim_id{-1};
    uint8_t terrain_type{0};
    bool is_mud{false};
};

enum class SceneStructureKind : uint8_t {
    StaticObject = 0,
    Food,
    Anthill,
    Bridge,
    FireWall,
    Bomb,
    Lunchbox,
    PowerUp,
};

/// Layer-2 structure / interactive item entry (emitted in exact row-major draw order; fog-gated).
struct SceneStructure {
    SceneStructureKind kind{SceneStructureKind::StaticObject};
    int32_t anim_id{-1};
    uint16_t tile_id{0x7FFEu};
    int32_t anchor_col{0};
    int32_t anchor_row{0};
    uint8_t team_or_kind{0};     // Anthill team or Bomb/FireWall owner (255 for neutral); powerup_type 1..5 for PowerUp; 0 otherwise
    bool from_body_cell{false};  // True when emitted by explored body cell of unexplored anchor under fog
};

/// Y-sorted plant entry (Block-1 plant/flower/clover).
struct ScenePlant {
    int32_t anim_id{-1};
    uint16_t tile_id{0};
    uint16_t col{0};
    uint16_t row{0};
    int32_t px{0};
    int32_t py{0};
    int32_t sort_y{0};
};

/// Visible ant entry (fog-gated via health::ant_drawn; never contains concealed enemy ants).
struct SceneAnt {
    uint32_t id{0};
    uint8_t player_id{0};
    ants::sim::AntType type{ants::sim::AntType::Worker};
    ants::sim::AntType raw_type{ants::sim::AntType::Worker};
    ants::sim::UnitState state{ants::sim::UnitState::Idle};
    uint8_t facing{0};
    uint8_t action{0};

    int32_t px{0};                // Tick world pixel X
    int32_t py{0};                // Tick world pixel Y
    int32_t pred_dx{0};           // Sub-tick displacement X
    int32_t pred_dy{0};           // Sub-tick displacement Y
    int32_t draw_x{0};            // px + pred_dx
    int32_t draw_y{0};            // py + pred_dy
    int32_t tile_x{0};
    int32_t tile_y{0};
    int32_t sort_y{0};            // draw_y

    uint16_t hp{10};
    uint16_t max_hp{10};
    uint16_t anim_state{7};

    uint16_t loco_clip{0x7FFEu};  // CHD Table-4 animation ID (55 for getpow)
    uint16_t loco_frame{0};       // Predicted subitem frame index
    bool loco_mirrored{false};
    uint16_t loco_left_ms{0};
    uint32_t sub_frame_ms{0};     // Continuous elapsed ms inside predicted frame
    uint32_t frame_dur_ms{0};     // Duration of predicted frame in ms
    uint32_t clip_elapsed_ms{0};  // Continuous elapsed ms from start of clip

    bool is_holding{false};
    int32_t carried_points{0};
    bool is_stunned{false};
    bool is_swimming{false};
    bool is_drowning{false};
    bool is_on_mud{false};
    bool frozen{false};
    int32_t burn_elapsed_ms{-1};
    int16_t flight_drop_elev{0};
    uint8_t emote_kind{0};              // Ctrl+1..4 emote (Issue #422): EmoteKind, 0 = none
    uint16_t emote_elapsed_ticks{0};    // 50 ms ticks it has played so far

    bool is_powering_up() const noexcept {
        return state == ants::sim::UnitState::PoweringUp || loco_clip == kGetPowClipId;
    }
};

/// Active visible visual effect (fog-gated when eff.fog_gated is set).
struct SceneEffect {
    std::string anim_name;
    int32_t anim_id{-1};
    int32_t px{0};
    int32_t py{0};
    int32_t sort_y{0};
    size_t frame{0};
    uint32_t elapsed_ms{0};
    uint32_t duration_ms{0};
    bool looping{false};
};

/// Active visible falling power-up droplet from a flower dropper (fog-gated at drop tile).
struct SceneFlowerDropper {
    int32_t anim_id{-1};
    uint8_t powerup_type{0};      // 0:BOMB, 1:COMB, 2:THIEF, 3:SWIM, 4:FIRE
    int32_t drop_col{0};
    int32_t drop_row{0};
    int32_t px{0};                // drop_col * 32
    int32_t py{0};                // drop_row * 32
    int32_t sort_y{0};            // py
    size_t frame{0};
    uint32_t elapsed_ms{0};
};

enum class SceneSortKind : uint8_t {
    Plant = 0,
    Ant,
    Effect,
    FlowerDropper,
};

struct SceneSortEntry {
    int32_t sort_y{0};
    SceneSortKind kind{SceneSortKind::Plant};
    uint32_t index{0};
};

/// Fog-of-War dither tile entry.
struct SceneFogTile {
    int32_t col{0};
    int32_t row{0};
    uint32_t sprite_id{0};        // dither0.bmp (352) .. dither15.bmp (367)
    uint8_t neighbor_fog_mask{0}; // bit0=N, bit1=E, bit2=S, bit3=W (1 = fog)
};

/// Dud-bomb burn overlay child (a?bu301, fog-gated at ant tile).
struct SceneBurnOverlay {
    uint32_t ant_id{0};
    uint8_t player_id{0};
    ants::sim::AntType type{ants::sim::AntType::Worker};
    int32_t anim_id{-1};
    int32_t px{0};
    int32_t py{0};
    uint32_t elapsed_ms{0};
    size_t frame{0};
    int64_t created_ms{0};
};

/// Selection marker ("dogears" / "yelears" / "redears") child.
struct SceneSelectionMarker {
    uint32_t ant_id{0};
    uint32_t ears_anim_id{58u};
    int32_t px{0};                // Ant predicted world X
    int32_t py{0};                // Ant predicted world Y
    int64_t start_ms{0};
    uint32_t elapsed_ms{0};
    size_t frame{0};
    int64_t created_ms{0};
};

/// Anthill selection brackets ("hillears") child.
struct SceneHillBrackets {
    int32_t team_id{-1};
    int32_t px{0};
    int32_t py{0};
    int64_t start_ms{0};
    uint32_t elapsed_ms{0};
    int64_t created_ms{0};
};

/// World-space transient click marker ("xmarks", etc.) child.
struct SceneTransientSprite {
    std::string anim_name;
    int32_t anim_id{-1};
    int32_t px{0};
    int32_t py{0};
    size_t frame{0};
    uint32_t elapsed_ms{0};
    int64_t created_ms{0};
};

/// Floating score bubble ("+N" / "-N") child.
struct SceneScoreBubble {
    int32_t amount{0};
    int32_t x{0};
    int32_t y{0};
    int64_t created_ms{0};
};

enum class SceneOverlayKind : uint8_t {
    Burn = 0,
    SelectionMarker,
    HillBrackets,
    Transient,
    ScoreBubble,
};

struct SceneOverlayEntry {
    int64_t created_ms{0};
    SceneOverlayKind kind{SceneOverlayKind::Burn};
    uint32_t index{0};
};

/// Health bar mark for a visible ant (fog-gated: derived strictly from SceneList::ants).
struct SceneHealthMark {
    uint32_t ant_id{0};
    int32_t x{0};
    int32_t y{0};
    int32_t hp{0};
    int32_t max_hp{0};
};

/// Per-frame mutable UI presentation clocks for selection markers (pure presentation, never sim state).
struct SceneSelectionClocks {
    struct EarsClock {
        uint16_t hp{0};
        int64_t start_ms{0};
    };
    std::unordered_map<uint32_t, EarsClock> ears;
    int32_t hill_marker_team{-1};
    int64_t hill_marker_start_ms{0};
};

/// Inputs to scene_list::build().
struct SceneInputs {
    int32_t cam_x{0};
    int32_t cam_y{0};
    int32_t view_w{0};
    int32_t view_h{0};
    bool cull_enabled{true};

    uint8_t viewer_team_id{0};
    uint32_t sub_tick_ms{0};
    uint32_t template_now_ms{0};
    int64_t overlay_now_ms{0};

    int32_t selected_unit_id{-1};
    const std::vector<uint32_t>* selected_unit_ids{nullptr};
    int32_t selected_base_team_id{-1};

    health::Setting health_setting{health::When::Off, health::Style::Bar};
    const std::vector<TransientEffect>* transient_effects{nullptr};
    const ants::assets::AssetArchive* archive{nullptr};
    SceneSelectionClocks* selection_clocks{nullptr};

    bool include_terrain{true};
    bool include_structures{true};
    bool include_entities{true};
    bool include_fog{true};
    bool include_overlays{true};
    int32_t cull_margin_tiles{0};  // Extra structure and plant coverage for oblique meshes and cached shadows.
};

/// Complete render-agnostic per-frame scene output.
struct SceneList {
    bool level_set{false};
    bool fog_enabled{false};
    uint32_t map_width{0};
    uint32_t map_height{0};

    std::vector<SceneTerrainTile> terrain;
    std::vector<SceneStructure> structures;

    std::vector<ScenePlant> plants;
    std::vector<SceneAnt> ants;
    std::vector<SceneEffect> effects;
    std::vector<SceneFlowerDropper> flower_droppers;
    std::vector<SceneSortEntry> sorted_entities;

    std::vector<SceneFogTile> fog_tiles;

    std::vector<SceneBurnOverlay> burn_overlays;
    std::vector<SceneSelectionMarker> selection_markers;
    bool has_hill_brackets{false};
    SceneHillBrackets hill_brackets{};
    std::vector<SceneTransientSprite> transient_sprites;
    std::vector<SceneScoreBubble> score_bubbles;
    std::vector<SceneOverlayEntry> sorted_overlays;

    std::vector<SceneHealthMark> health_marks;

    void clear() noexcept;
};

namespace scene_list {

/// Looping frame index of an animation sequence at `now_ms`.
size_t looping_frame_at(const ants::assets::AnimationSequence& seq, uint32_t now_ms) noexcept;

/// Non-looping frame index at `elapsed_ms` (-1 once past the end of the last frame).
int32_t effect_frame_at(const ants::assets::AnimationSequence& seq, uint32_t elapsed_ms) noexcept;

/// Stored (or pre-mirrored) Table-4 sequence for an ant's locomotion/action clip.
const ants::assets::AnimationSequence* ant_loco_sequence(const ants::assets::AssetArchive* archive,
                                                         const ants::sim::AntSnapshot& ant);

/// Continuous sub-tick clip prediction for an ant (falls back to movement_tables when archive is null).
AntClipPrediction predict_ant_clip(const ants::sim::AntSnapshot& ant,
                                   const ants::assets::AssetArchive* archive,
                                   uint32_t sub_tick_ms);

/// Build the complete fog-gated SceneList for one frame from const world + grid + immutable level cache.
void build(const ants::sim::WorldState& world,
           const ants::sim::Grid& grid,
           const SceneLevelCache& cache,
           const SceneInputs& inputs,
           SceneList& out);

}  // namespace scene_list
}  // namespace ants::app
