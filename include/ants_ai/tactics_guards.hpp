#pragma once

// Four guards of the Hard bot (plan.r5_tactics) against blunders seen in playtests (docs/BOT_GUARDS.md):
//
//   pockets (#455)   a Bomber never lays a mine that shuts an approach side of it into a closed pocket (a dead-end alcove such as the top of TREASURE), and a Bomber that finds itself
//                    boxed in by an own mine defuses that mine to get out (untrap_bomb)
//   solo charges (#456)  an attack order that sends an ant alone into an enemy group that outnumbers it (no friendly support near the target) is dropped (solo_charge)
//   the door (#457)  a critically hurt own ant that waits at the hill is let in first: the gate guiding holds its next entrance click (door_wanted)
//   hatches (#460)   a replacement ant costs 200 points: it is hatched only when it can earn them back (the food left and the time left) and never out of the lead (hatch_pays)
//
// Every function reads the BotView and the map's analysis only, and is deterministic (no randomness, no clocks, fixed iteration orders): replays stay the same.

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

#include "ants_ai/bot_view.hpp"
#include "ants_ai/map_info.hpp"
#include "ants_ai/tasks.hpp"

namespace ants::ai {

// ---- pockets (#455) -------------------------------------------------------------------------------------------------------------------------------------

/// The walkable region around a tile, searched no further than kPocketRadius tiles from `centre` and kPocketCap tiles in all
struct PocketRegion {
    size_t size{0};                      // the tiles found (kPocketCap at most)
    bool open{false};                    // the search got out: it reached the own hill's doorstep, a tile kPocketRadius from the centre, or kPocketCap tiles
};

/// A region that gets this far from the bomb is no pocket (TREASURE's top pocket is about five tiles deep)
inline constexpr int32_t kPocketRadius = 10;
/// ... nor one with this many tiles
inline constexpr size_t kPocketCap = 160;
/// A region within this many tiles of the own entrance reaches the hill's doorstep (the waiting ring is two tiles from it)
inline constexpr int32_t kPocketHomeTiles = 3;

/// The region an ant of `seat` at `start` can walk to, with `solid` treated as an obstacle and `opened` (a bomb) as ground ({-1,-1}: none). Every bomb and fire wall is solid as well.
PocketRegion pocket_region(const BotView& view, uint8_t seat, sim::TileCoord home_entrance, sim::TileCoord centre, sim::TileCoord start, sim::TileCoord solid,
                           sim::TileCoord opened = sim::TileCoord{-1, -1});

/// Whether a mine on `bomb` shuts an ant that stands on `stand` into a pocket: the region of `stand` with the mine is closed (no way to the hill's doorstep, nor far out) and the
/// mine cut it off from more ground, or the region has fewer than four tiles (the rule before #455)
bool seals_pocket(const BotView& view, uint8_t seat, sim::TileCoord home_entrance, sim::TileCoord bomb, sim::TileCoord stand);

/// The regions of a seat's ground on the whole map at one look (every bomb and fire wall solid, the same ground as pocket_region's), labelled once on first use. Reset it
/// at every look: the bombs and the fire walls change.
class PocketGround {
public:
    /// The tiles of the region of `t` (0: no ground)
    uint32_t region_size(const BotView& view, uint8_t seat, sim::TileCoord t);
    void reset() noexcept { built_ = false; }

private:
    bool built_{false};
    uint32_t width_{0};
    uint32_t height_{0};
    std::vector<uint32_t> region_;                                                               // by tile: 1 + the region's index (0: no ground)
    std::vector<uint32_t> sizes_;
};

/// Whether a mine on `bomb` shuts an ant on any of its eight sides into a pocket (seals_pocket for each side). The walks share what they found: a side in a region that an
/// earlier side already found open is not walked again, and every tile's ground is looked up once (a mine candidate costs about one walk, not eight). With `ground`, a mine
/// whose ground sides all touch each other round it (it splits nothing: every side keeps the region it has, less the mine's tile) in a region of more than kPocketCap + 1
/// tiles needs no walk at all: a closed region has fewer than kPocketCap tiles. The answer is the same with or without `ground`.
bool seals_any_side(const BotView& view, uint8_t seat, sim::TileCoord home_entrance, sim::TileCoord bomb, PocketGround* ground = nullptr);

/// The own mine that boxes in a Bomber standing on `at`: an own bomb beside the Bomber's closed region whose defuse opens the way out, the nearest one ({-1,-1}: the Bomber is not boxed in by one)
sim::TileCoord untrap_bomb(const BotView& view, uint8_t seat, sim::TileCoord home_entrance, sim::TileCoord at);

// ---- solo charges (#456) --------------------------------------------------------------------------------------------------------------------------------

/// Enemies this close to the target are the group the attacker walks into ...
inline constexpr int32_t kChargeFoeTiles = 3;
/// ... and friends this close to it are its support
inline constexpr int32_t kChargeFriendTiles = 4;
/// A fight this close to the own hill is the defence of the hill: never dropped
inline constexpr int32_t kChargeHomeTiles = 8;

/// Whether `attacker`, sent with the ants of `group` (the ids of one attack order) at the enemy on `target`, walks alone into a group that outnumbers it: two or more enemies
/// near the target, more of them than the attackers and the friends near it, and a fighting strength (hit points, a Combat Ant counts double) at least 1.25 times theirs.
/// An ant beside its target (already in the fight), a blow that kills the target (it is not counted), and a fight near the own hill are never a solo charge.
bool solo_charge(const BotView& view, const HillInfo& home, const AntView& attacker, sim::TileCoord target, const std::vector<uint32_t>& group);

/// Drops every attacker of a solo charge from the orders of this look (a Stop for one that is already walking near the target: it holds where its friends can join it).
/// The ants of the `exempt` tasks are left alone: the survival task's lethal finishes, and the tasks that weigh the odds near the target themselves against a number of
/// their plan (the hunts and the skirmish, the harassment squad, the strike): their numbers are tuned, and a plan may take worse odds on purpose. Returns the ants dropped.
size_t solo_charge_veto(TaskContext& context, std::initializer_list<TaskId> exempt);

// ---- the door (#457) ------------------------------------------------------------------------------------------------------------------------------------

/// An own ant at no more than this many hit points that waits near the hill is let in first ...
inline constexpr uint8_t kDoorHp = 3;
/// ... when it stands this close to the entrance
inline constexpr int32_t kDoorTiles = 4;

/// Whether a critically hurt own ant waits at the hill to get in (not a carrier of the gate guiding, not already in its enter clip): the gate guiding holds its next click onto the
/// entrance, because every click claims the entrance and the engine's waiting ring (ANTHILLQ) lets nobody in while an own ant heads for it
bool door_wanted(const BotView& view, const HillInfo& home);

// ---- hatches (#460) -------------------------------------------------------------------------------------------------------------------------------------

/// What a hatch is weighed on
struct HatchCase {
    int32_t own_score{0};                // the seat's own score (the box of the seat)
    int32_t best_rival{0};               // the best score of a team that is no ally
    size_t ants{0};                      // the seat's ants now
    size_t rival_ants{0};                // the ants of the other teams that eat the same food
    uint32_t ticks_left{0};
    int64_t food_left{0};                // points of food left in piles that the seat walks to
};

inline constexpr int32_t kHatchCost = 200;
/// About one point banked per this many ticks per ant (the worker baselines: 6 ants bank about 585 points in TREASURE's first two minutes)
inline constexpr uint32_t kTicksPerPoint = 40;
/// The newborn starts working this long after the click (the hatch takes 8 seconds) and walks to the food
inline constexpr uint32_t kHatchLeadTicks = 600;

/// The points a newborn can be expected to bank: the lesser of what the time left lets it carry and its share of the food left
int64_t hatch_return(const HatchCase& h) noexcept;
/// Whether a hatch pays: its expected return is more than its cost, and a seat in the lead keeps the lead (a leader with three ants or more does not hatch at all)
bool hatch_pays(const HatchCase& h) noexcept;
/// The case of the seat as the view shows it now
HatchCase hatch_case(const BotView& view, const MapInfo& map, uint8_t seat);

}  // namespace ants::ai
