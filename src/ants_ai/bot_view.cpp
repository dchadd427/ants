#include "ants_ai/bot_view.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>

#include "ants_ai/fog_memory.hpp"
#include "ants_sim/movement_tables.hpp"

namespace ants::ai {

namespace {

// The ants.chd clips that MOVE an ant across the ground: the walk clips of every ant type on every terrain (carrying a crumb or not) and the swimmer's swim, dive and climb clips.
// The renderer draws an ant from the clip the simulation plays on it (loco_clip, Renderer::draw_single_ant), so these are the clips of an ant that is seen walking. (Mirrored clips
// share the index of the stored one.)
const std::array<bool, sim::movement::kTileIdCount>& walking_clips() {
    static const std::array<bool, sim::movement::kTileIdCount> table = [] {
        std::array<bool, sim::movement::kTileIdCount> t{};
        const auto add = [&t](const sim::movement::MotionClip& c) {
            if (c.valid() && c.chd_index < t.size()) t[c.chd_index] = true;
        };
        for (uint8_t dir = 0; dir < sim::movement::kDirectionCount; ++dir) {
            for (uint8_t type = 0; type < sim::movement::kAntTypeCount; ++type) {
                for (uint8_t terrain : {sim::movement::kTerrainGrass, sim::movement::kTerrainSand, sim::movement::kTerrainMud, sim::movement::kTerrainDirt}) {
                    add(sim::movement::walk_clip(type, terrain, dir, false));
                    add(sim::movement::walk_clip(type, terrain, dir, true));
                }
            }
            add(sim::movement::swim_clip(dir));
            add(sim::movement::dive_clip(dir));
            add(sim::movement::climb_clip(dir));
        }
        return t;
    }();
    return table;
}

bool walking_label(sim::UnitState s) noexcept {
    return s == sim::UnitState::Walking || s == sim::UnitState::DivingInWater || s == sim::UnitState::ExitingWater;
}

// What an observer reads off another team's ant. The engine labels an ant "walking" the moment it is ordered (go_to sets the label before the path manager has answered, and the
// label stays while the ant waits behind a blocker), but the sprite keeps its idle clip until the path is delivered and the first step starts: the screen shows a standing ant, so the
// view says it stands. Idle is the idle label of the engine (Combat Ant: guard, swimmer on water: swimming).
sim::UnitState seen_state(const sim::AntSnapshot& a, const sim::Grid& grid) {
    if (!walking_label(a.state)) return a.state;
    if (a.loco_clip < sim::movement::kTileIdCount && walking_clips()[a.loco_clip]) return a.state;
    if (a.type == sim::AntType::Combat) return sim::UnitState::GuardIdle;
    if (a.type == sim::AntType::Swimmer && grid.terrain_class_at(sim::TileCoord{a.tile_x, a.tile_y}) == sim::movement::kTerrainWater) return sim::UnitState::Swimming;
    return sim::UnitState::Idle;
}

// The kind of ant that a flower dropper's droplet makes: the engine numbers the draws 0 Bomber, 1 Combat, 2 Thief, 3 Swimmer, 4 Fire (FlowerDropperSnapshot::powerup_type)
sim::AntType droplet_kind(uint8_t draw) noexcept {
    switch (draw) {
        case 0: return sim::AntType::Bomber;
        case 1: return sim::AntType::Combat;
        case 2: return sim::AntType::Thief;
        case 3: return sim::AntType::Swimmer;
        default: return sim::AntType::Fire;
    }
}

}  // namespace

BotView::BotView(const BotView& other)
    : sim_(nullptr),
      grid_(nullptr),
      map_(other.map_),
      tick_(other.tick_),
      ticks_left_(other.ticks_left_),
      seat_(other.seat_),
      score_(other.score_),
      ally_(other.ally_),
      invite_from_(other.invite_from_),
      eggs_(other.eggs_),
      hatching_(other.hatching_),
      default_ant_type_(other.default_ant_type_),
      game_mode_(other.game_mode_),
      hill_enterable_(other.hill_enterable_),
      rally_rules_(other.rally_rules_),
      hill_orders_(other.hill_orders_),
      rows_(other.rows_),
      mine_(other.mine_),
      others_(other.others_),
      piles_(other.piles_),
      powerups_(other.powerups_),
      flowers_(other.flowers_),
      bombs_(other.bombs_),
      fire_walls_(other.fire_walls_),
      dying_(other.dying_),
      fog_of_war_(other.fog_of_war_),
      fog_w_(other.fog_w_),
      fog_h_(other.fog_h_),
      vis_(other.vis_),
      owned_fog_grid_(nullptr) {}

BotView& BotView::operator=(const BotView& other) {
    if (this != &other) {
        BotView copy(other);
        *this = std::move(copy);
    }
    return *this;
}

const sim::Grid& BotView::grid() const noexcept {
    static const sim::Grid empty;
    return grid_ != nullptr ? *grid_ : empty;
}

uint8_t BotView::tile_visibility(sim::TileCoord t) const noexcept {
    if (!fog_of_war_) return static_cast<uint8_t>(sim::TileVisibility::Visible);
    if (t.x < 0 || t.y < 0 || t.x >= fog_w_ || t.y >= fog_h_) return 0u;
    const size_t idx = static_cast<size_t>(t.y) * static_cast<size_t>(fog_w_) + static_cast<size_t>(t.x);
    return idx < vis_.size() ? vis_[idx] : 0u;
}

uint32_t BotView::predict_ack(const sim::Command& command, uint32_t* needed) const {
    if (needed != nullptr) *needed = 0;
    if (sim_ == nullptr) return 0;
    sim::Command c = command;
    c.issuer = seat_;                                           // the seat's own ants only: the engine ignores the ants of other teams in a command
    const sim::TileCoord target{c.tile_x, c.tile_y};
    if (!fog_of_war_ || is_tile_visible(target)) {
        return sim_->predict_order_ack(c, needed);
    }
    // Under Fog of War onto an Unexplored or Shroud tile, evaluate solely from own ants and the
    // fog-sanitized grid so predict_ack can never leak hidden enemy hills, units, bombs, or fires.
    if (!sim::is_group_order(c.type) || c.ants.empty() || c.ants.size() > sim::kMaxCommandAnts ||
        grid_ == nullptr || !grid_->in_bounds(target)) {
        return 0;
    }
    int hill_team = -1;
    for (const assets::AnthillSpawn& ah : grid_->anthills()) {
        if (target.x >= static_cast<int32_t>(ah.x) && target.x <= static_cast<int32_t>(ah.x) + 3 &&
            target.y >= static_cast<int32_t>(ah.y) && target.y <= static_cast<int32_t>(ah.y) + 3) {
            hill_team = static_cast<int>(ah.team_id);
            break;
        }
    }
    const AntView* best = nullptr;
    uint32_t best_d = 0u;
    std::vector<uint32_t> seen;
    for (uint32_t id : c.ants) {
        if (std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
        seen.push_back(id);
        const auto it = std::lower_bound(mine_.begin(), mine_.end(), id,
                                         [](const AntView& a, uint32_t k) { return a.id < k; });
        if (it == mine_.end() || it->id != id || !it->takes_orders()) continue;
        if (needed != nullptr) ++*needed;
        const int32_t dr = std::abs(it->tile.y - target.y);
        const int32_t dc = std::abs(it->tile.x - target.x);
        const uint32_t d = static_cast<uint32_t>(std::max(dr, dc)) << 4;
        if (best == nullptr || d < best_d) {
            best = &*it;
            best_d = d;
        }
    }
    if (best == nullptr) return 0;
    if (hill_team >= 0 && hill_team != static_cast<int>(seat_) && best->type != sim::AntType::Thief) return 0;
    if (hill_team >= 0 && !hill_enterable_) return 0;
    if (c.type == sim::CommandType::GroupSpecial) return 0;
    return best->id;
}

WalkContext BotView::walk_context() const noexcept {
    WalkContext ctx;
    ctx.ally = ally_;
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        if (rows_[t].dropped) ctx.dropped_mask = static_cast<uint8_t>(ctx.dropped_mask | (1u << t));
    }
    return ctx;
}

const std::vector<uint8_t>& BotView::walkable_mask(uint8_t team) const {
    static const std::vector<uint8_t> none;
    if (grid_ == nullptr || team >= sim::MAX_PLAYERS) return none;
    if ((walkable_made_ & (1u << team)) == 0) {
        walkable_[team] = MapInfo::walkable_mask(*grid_, team, walk_context());
        walkable_made_ = static_cast<uint8_t>(walkable_made_ | (1u << team));
    }
    return walkable_[team];
}

bool BotView::has_pending_path(uint32_t ant) const {
    if (sim_ == nullptr) return false;
    const auto it = std::lower_bound(mine_.begin(), mine_.end(), ant, [](const AntView& a, uint32_t id) { return a.id < id; });
    if (it == mine_.end() || it->id != ant) return false;       // not an ant of the seat (or gone): a player does not know what other teams' ants were told
    return sim_->has_pending_path(ant);
}

bool BotView::dying_at(sim::TileCoord tile) const noexcept {
    return std::find(dying_.begin(), dying_.end(), tile) != dying_.end();
}

const PowerUpView* BotView::powerup_at(sim::TileCoord tile) const noexcept {
    const auto it = std::lower_bound(powerups_.begin(), powerups_.end(), tile, [](const PowerUpView& p, sim::TileCoord t) { return p.tile.y != t.y ? p.tile.y < t.y : p.tile.x < t.x; });
    return it != powerups_.end() && it->tile == tile ? &*it : nullptr;
}

const FlowerView* BotView::flower_at(sim::TileCoord tile) const noexcept {
    for (const FlowerView& f : flowers_) {
        if (f.drop == tile) return &f;
    }
    return nullptr;
}

bool BotView::standing(const AntView& ant) const noexcept {
    if (powerups_.empty() || powerup_at(ant.tile) == nullptr) return false;
    return ant.state == sim::UnitState::Idle || ant.state == sim::UnitState::GuardIdle || ant.state == sim::UnitState::CantGo;
}

BotView BotView::build(const sim::SimulationEngine& sim, uint8_t seat, const MapInfo* map, const FogMemory* fog) {
    BotView v;
    v.sim_ = &sim;
    v.map_ = map;
    v.seat_ = seat < sim::MAX_PLAYERS ? seat : uint8_t{0};
    const bool fog_on = sim.is_fog_of_war_enabled();
    v.fog_of_war_ = fog_on;
    if (fog_on) {
        v.fog_w_ = static_cast<int32_t>(sim.grid().width());
        v.fog_h_ = static_cast<int32_t>(sim.grid().height());
        if (fog != nullptr && fog->initialized()) {
            v.grid_ = &fog->grid();
            v.vis_ = fog->visibility();
        } else {
            // Standalone BotView::build() with Fog ON and no FogMemory: build a one-shot fog-sanitized grid
            // strictly from Active Vision / Shroud so raw sim.grid() is never leaked.
            FogMemory snapshot(v.seat_);
            snapshot.sync(sim);
            v.vis_ = snapshot.visibility();
            v.owned_fog_grid_ = std::make_unique<sim::Grid>(snapshot.grid());
            v.grid_ = v.owned_fog_grid_.get();
        }
    } else {
        v.grid_ = &sim.grid();
    }
    const sim::Grid& view_grid = *v.grid_;
    const sim::WorldState& ws = sim.get_world_state();
    v.tick_ = sim.current_tick();
    v.default_ant_type_ = static_cast<sim::AntType>(sim.grid().default_ant_type());     // the level's block 3: every ant shows it until it takes a power-up
    v.game_mode_ = sim.game_mode();
    v.hill_enterable_ = sim.own_hill_enterable();
    v.rally_rules_ = sim.rally_rules();
    v.hill_orders_.queue = sim.base_queue_tile(v.seat_);
    v.hill_orders_.rally = ws.hill_orders[v.seat_].rally;
    v.ticks_left_ = ws.match_time_remaining_ms / sim::TICK_MS;
    // The scores are what the score boxes show (FUN_01021e36): the team's score plus its ally's, and a box draws 0 for a negative number. Not the individual score:
    // a person cannot see how the sum is made up.
    const auto shown = [&](uint8_t team) { return std::max<int32_t>(0, ws.player_scores[team]); };
    const auto shown_individual = [&](uint8_t team) {
        return std::max<int32_t>(0, ws.has_individual_scores ? ws.player_individual_scores[team] : ws.player_scores[team]);
    };
    v.ally_ = ws.player_alliances[v.seat_];
    v.invite_from_ = ws.pending_invite_from[v.seat_];
    // The own egg stock and incubator only: the hatch pedestal of a person's HUD shows its own team's (hud.cpp), nobody else's is on any screen
    v.eggs_ = sim.get_player_eggs(v.seat_);
    v.hatching_ = sim.get_pending_hatch_count(v.seat_) != 0;
    const uint8_t roster = sim.roster_mask();
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        TeamRow& row = v.rows_[t];
        row.present = ((roster >> t) & 1u) != 0;
        row.dropped = ((ws.dropped_mask >> t) & 1u) != 0;
        row.score = row.present && !row.dropped ? shown(t) : 0;               // the box of a team that is not in the match or has dropped out is covered: no number
        row.individual_score = row.present && !row.dropped ? shown_individual(t) : 0;
        row.ally = ws.player_alliances[t];
    }
    v.score_ = v.rows_[v.seat_].score;
    const auto friendly_team = [&](uint8_t team) noexcept -> bool {
        return team == v.seat_ || (v.ally_ < sim::MAX_PLAYERS && team == v.ally_);
    };
    for (const sim::AntSnapshot& a : ws.ants) {
        const sim::TileCoord atile{a.tile_x, a.tile_y};
        if (fog_on && !friendly_team(a.player_id) && !v.is_tile_visible(atile)) {
            continue;                                                          // Fog of War: enemies outside Active Vision are completely hidden
        }
        if (a.hp == 0 || a.state == sim::UnitState::Dead || a.state == sim::UnitState::Drowning) {             // gone as an ant (not listed), but its clip is still drawn and still under the pointer
            v.dying_.push_back(atile);
            continue;
        }
        AntView av;
        av.id = a.id;
        av.team = a.player_id;
        av.type = a.type;
        av.tile = atile;
        av.holding = a.is_holding;
        av.hp = static_cast<uint8_t>(a.hp > 255u ? 255u : a.hp);                // the decision on what players know: every ant's health, as a number (1 .. 10; a dead ant is not listed)
        if (a.player_id == v.seat_) {
            av.state = a.state;                                                // an own ant: the engine's label
            av.carried_points = a.carried_points;
            v.mine_.push_back(av);
        } else {
            av.state = seen_state(a, view_grid);                               // another team's ant: what is drawn
            v.others_.push_back(av);
        }
    }
    const auto by_id = [](const AntView& x, const AntView& y) { return x.id < y.id; };
    if (!std::is_sorted(v.mine_.begin(), v.mine_.end(), by_id)) std::sort(v.mine_.begin(), v.mine_.end(), by_id);        // ids are unique: any sort gives one order
    if (!std::is_sorted(v.others_.begin(), v.others_.end(), by_id)) std::sort(v.others_.begin(), v.others_.end(), by_id);
    // the power-ups, bombs, and fire walls read strictly from the fog-sanitized view_grid (when Fog is ON, hidden/shrouded
    // power-ups and enemy bombs/fire walls are already stripped, and own/allied bombs/fires remain on Shroud)
    {
        const std::vector<sim::TileCell>& cells = view_grid.cells();
        const size_t w = view_grid.width();
        for (size_t i = 0; i < cells.size(); ++i) {
            const sim::TileCell& c = cells[i];
            if (c.interactive_id == sim::TILE_EMPTY) continue;                                                   // nothing on layer 2 (the common case: one comparison per tile)
            const sim::TileCoord tile{static_cast<int32_t>(i % w), static_cast<int32_t>(i / w)};
            if (c.has_bomb()) {
                if (!fog_on || friendly_team(c.interactive_owner) || v.is_tile_visible(tile)) {
                    v.bombs_.push_back(BombView{tile, c.interactive_owner});
                }
            } else if (c.has_fire()) {
                if (!fog_on || friendly_team(c.interactive_owner) || v.is_tile_visible(tile)) {
                    v.fire_walls_.push_back(FireWallView{tile});
                }
            } else if (c.is_powerup && c.powerup_type >= 1 && c.powerup_type <= 5 && !c.is_empty_overlay()) {    // TileCell::has_powerup(), and a kind that makes an ant
                if (!fog_on || sim.initial_layout() || v.is_tile_visible(tile)) {
                    PowerUpView p;
                    p.tile = tile;
                    p.kind = static_cast<sim::AntType>(c.powerup_type);                                          // 1 Bomber, 2 Fire, 3 Thief, 4 Combat, 5 Swimmer: the AntType numbers
                    v.powerups_.push_back(p);
                }
            }
        }
        if (!v.powerups_.empty()) {
            for (const std::vector<AntView>* list : {&v.mine_, &v.others_}) {
                for (const AntView& a : *list) {
                    if (!v.standing(a)) continue;
                    for (PowerUpView& p : v.powerups_) {
                        if (p.tile != a.tile) continue;
                        if (p.standing_ant == 0) {                                                               // (two ants cannot stand on one tile: the first by id wins)
                            p.standing_team = a.team;
                            p.standing_ant = a.id;
                        }
                        break;
                    }
                }
            }
        }
    }
    // the flower droppers: where they stand and the droplet that falls (what the screen draws; the dropper's clock is not on it).
    // Under Fog of War, only flowers discovered in Active Vision / Shroud are listed, and live droplets require Active Vision on drop tile.
    for (const sim::FlowerDropperSnapshot& d : ws.flower_droppers) {
        const sim::TileCoord plant{d.x, d.y};
        const sim::TileCoord drop{d.drop_x, d.drop_y};
        if (fog_on && !v.is_tile_revealed(plant) && !v.is_tile_revealed(drop)) continue;
        FlowerView f;
        f.plant = plant;
        f.drop = drop;
        const bool can_see_drop = !fog_on || v.is_tile_visible(drop);
        f.falling = can_see_drop && d.is_dropping;
        if (f.falling) {
            f.kind = droplet_kind(d.powerup_type);
            f.age = d.drop_elapsed_ms / sim::TICK_MS;
        }
        v.flowers_.push_back(f);
    }
    // Food piles: read from view_grid.food_objects() (which in Fog of War contains ONLY observed piles with last-seen remaining/value).
    const std::vector<sim::FoodObject>& objects = view_grid.food_objects();
    for (size_t i = 0; i < objects.size(); ++i) {
        const sim::FoodObject& o = objects[i];
        if (o.remaining == 0) continue;
        PileView p;
        p.index = static_cast<uint32_t>(i);
        p.anchor = sim::TileCoord{o.col, o.row};
        p.remaining = o.remaining;
        p.lunchbox = view_grid.has_lunchbox_at(p.anchor);
        p.value = p.lunchbox ? kLunchboxNominalValue : o.value;                 // a lunchbox holds what the dead ant carried, which the picture does not tell
        v.piles_.push_back(p);
    }
    return v;
}

}  // namespace ants::ai
