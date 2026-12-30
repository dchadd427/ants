#pragma once

// Deterministic group special command planning for multi-selected specialized ants (Issue #79):
//   - Multi-Thief simultaneous raid: sends all selected Thieves to raid an enemy anthill together.
//   - Fire / Bomber / Swimmer cooperative pattern & area placement: rasterizes painted tile paths
//     and rectangular areas, validates target tiles against simulation rules, and cooperatively assigns
//     distinct tiles to ready ants via standard lockstep-compatible CommandType::GroupSpecial commands.
//
// Zero changes to wire format (command.hpp), network protocol, or simulation tick/state-hash rules:
// every emitted command is a standard sim::Command applied through SimulationEngine::apply_command.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "ants_sim/command.hpp"
#include "ants_sim/sim_engine.hpp"

namespace ants::sim {

/// Concrete group special operation inferred from ant type and target tiles.
enum class GroupSpecialKind : uint8_t {
    None = 0,
    ThiefRaid,
    FireIgnite,
    FireExtinguish,
    BomberPlant,
    BomberDefuse,
    SwimmerBuild
};

/// Tile-painting geometry mode for cooperative placement.
enum class PaintShape : uint8_t {
    Path = 0,
    FilledRect = 1
};

/// Maximum distinct tiles accepted in a single painted stroke, area fill, or queued pattern.
inline constexpr size_t kMaxGroupSpecialTiles = 512u;

/// Maximum standard commands emitted by a single group special planning burst (matches HUD::kMaxCommandsPerClick).
inline constexpr size_t kMaxGroupSpecialCommands = 48u;

/// One ant-to-tile special assignment emitted by the cooperative planner.
struct SpecialAssignment {
    uint32_t ant_id{0};
    TileCoord tile{0, 0};
};

/// Output of plan_group_special_commands: standard lockstep commands plus any overflow tiles for follow-up waves.
struct GroupSpecialPlan {
    GroupSpecialKind kind{GroupSpecialKind::None};
    std::vector<SpecialAssignment> assignments;
    std::vector<TileCoord> remaining_tiles;
    std::vector<Command> commands;
    size_t ants_left_out{0};

    bool empty() const noexcept { return commands.empty(); }
};

/// True for the specialized ant types that support multi-selected group special commands.
inline bool supports_group_special(AntType type) noexcept {
    return type == AntType::Thief || type == AntType::Fire || type == AntType::Bomber || type == AntType::Swimmer;
}

/// True for tile-painting / cooperative area placement types (Fire Ant, Swimmer and Bomber).
inline bool supports_group_special_paint(AntType type) noexcept {
    return type == AntType::Fire || type == AntType::Bomber || type == AntType::Swimmer;
}

/// Returns the specialized AntType expected for `kind` (Worker when `kind == None`).
inline AntType ant_type_for_group_special(GroupSpecialKind kind) noexcept {
    switch (kind) {
        case GroupSpecialKind::ThiefRaid:
            return AntType::Thief;
        case GroupSpecialKind::FireIgnite:
        case GroupSpecialKind::FireExtinguish:
            return AntType::Fire;
        case GroupSpecialKind::BomberPlant:
        case GroupSpecialKind::BomberDefuse:
            return AntType::Bomber;
        case GroupSpecialKind::SwimmerBuild:
            return AntType::Swimmer;
        case GroupSpecialKind::None:
        default:
            return AntType::Worker;
    }
}

/// True when `selected_ant_ids` contains at least one alive issuer-owned ant and every such ant has
/// the same effective AntType (sim.ant_type(u)) which supports group special commands.
/// Mixed-type selections (e.g. Thief+Worker, Fire+Bomber) return false.
bool is_homogeneous_group_special(const SimulationEngine& sim,
                                  uint8_t issuer,
                                  const std::vector<uint32_t>& selected_ant_ids,
                                  AntType& out_type);

/// True when `tile` is currently a valid target for `kind` issued by `issuer` under `sim`.
/// - ThiefRaid: non-own, non-allied, non-dropped enemy anthill with hills open (not 187).
/// - FireIgnite: plantable ground without an existing fire wall or solid/stationary blocker.
/// - FireExtinguish: in-bounds tile currently holding a fire wall.
/// - BomberPlant: plantable ground without an existing bomb or solid/stationary blocker.
/// - BomberDefuse: in-bounds tile currently holding a bomb.
/// - SwimmerBuild: unoccupied water without an existing bridge.
bool is_group_special_tile_valid(const SimulationEngine& sim,
                                 uint8_t issuer,
                                 GroupSpecialKind kind,
                                 TileCoord tile);

/// True when `tile` already satisfies the completed post-condition of `kind`
/// (fire placed for FireIgnite, fire gone for FireExtinguish, bomb placed for BomberPlant, bomb gone for BomberDefuse).
bool is_group_special_tile_done(const SimulationEngine& sim,
                                GroupSpecialKind kind,
                                TileCoord tile);

/// True when `tile` cannot currently be placed due to a transient blocker (a living ant standing on it or a
/// reserved placement placeholder in progress) rather than permanent terrain/obstacle invalidity.
bool is_group_special_tile_transiently_blocked(const SimulationEngine& sim,
                                               GroupSpecialKind kind,
                                               TileCoord tile);

/// Infers the concrete GroupSpecialKind from `type` and the first valid tile in `candidate_tiles`.
GroupSpecialKind infer_group_special_kind(const SimulationEngine& sim,
                                          uint8_t issuer,
                                          AntType type,
                                          const std::vector<TileCoord>& candidate_tiles);

/// Deterministic integer Bresenham tile-line rasterizer appending unique tiles from `from` to `to`
/// into `tiles` (preserving existing order and capping at `max_tiles`).
void append_tile_segment(std::vector<TileCoord>& tiles,
                         TileCoord from,
                         TileCoord to,
                         size_t max_tiles = kMaxGroupSpecialTiles);

/// Serpentine filled rectangle tile rasterizer over [min(a,b)..max(a,b)] capped at `max_tiles`.
std::vector<TileCoord> rasterize_tile_rect(TileCoord a,
                                           TileCoord b,
                                           size_t max_tiles = kMaxGroupSpecialTiles);

bool can_take_group_special(const AntSnapshot& ant) noexcept;

/// Keep the original extent as pending tiles are consumed. Otherwise a pocket
/// inside the planted perimeter can appear to be outside the remaining paint.
struct BombFieldBounds {
    TileCoord lo{-1, -1};
    TileCoord hi{-1, -1};

    void include(const std::vector<TileCoord>& tiles);
    bool has_exit(const Grid& grid, TileCoord start, const std::vector<TileCoord>& pending) const;
};

/// Sweep open bomb boxes toward the squad. Peel other bomb fields toward one exit per component.
void order_special_tiles(const Grid& grid, GroupSpecialKind kind, std::vector<TileCoord>& tiles, TileCoord origin = {-1, -1});

/// Plans standard lockstep CommandType::GroupSpecial commands for a homogeneous group of Thieves,
/// Fire Ants, Swimmers, or Bombers over `candidate_tiles`.
///
/// - ThiefRaid: chunks all eligible Thieves (nearest-first, <= kMaxCommandAnts per command, up to
///   `max_commands`) into GroupSpecial commands targeting the enemy anthill tile.
/// - Painted specials: assigns distinct valid tiles to distinct
///   ready ants via deterministic minimum-cost cooperative matching (with deepest-first tile priority
///   for BomberPlant and shore-first priority for SwimmerBuild), emitting one
///   per-ant GroupSpecial command per assignment and returning overflow tiles in `remaining_tiles`.
GroupSpecialPlan plan_group_special_commands(const SimulationEngine& sim,
                                             uint8_t issuer,
                                             const std::vector<uint32_t>& selected_ant_ids,
                                             const std::vector<TileCoord>& candidate_tiles,
                                             GroupSpecialKind requested_kind = GroupSpecialKind::None,
                                             size_t max_commands = kMaxGroupSpecialCommands);

}  // namespace ants::sim
