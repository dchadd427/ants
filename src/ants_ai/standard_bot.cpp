#include "ants_ai/standard_bot.hpp"
#include "ants_ai/bot_trace.hpp"

#include "ants_ai/reach_guard.hpp"
#include "ants_ai/tactics_guards.hpp"
#include "ants_ai/team_up.hpp"
#include "ants_ai/trade_evaluator.hpp"
#include "standard_tasks_shared.hpp"

namespace ants::ai {

namespace {
constexpr uint8_t kRankHarvest = 1;
constexpr uint8_t kRankGuard = 2;
constexpr uint8_t kRankPowerUps = 3;
constexpr uint8_t kRankWalls = 4;
constexpr uint8_t kRankFight = 5;
constexpr uint8_t kRankCritical = 6;
constexpr uint8_t kRankGates = 7;                 // (a gate goal exists only while the food is walled off for the seat; a Sealed vault (HELLRAISER) is raided again and again, so the goal repeats while the vault has food: the Fire ant or Bomber is worth more to the bot than to the mines, the walls or a fight)
constexpr uint64_t kGoneMinTick = 3600;           // (the food-gone batch: work that banks nothing is only called lost after the first 3 minutes, which an expedition over water or a breach of a wall needs for its first food)
constexpr uint64_t kBreachTicks = 2400;           // (the opening of a gate map: the fire walls against a thief and the trips to the power-ups of the own side wait this long at most, 2 minutes)

bool at_east_hole(const HillInfo& home, sim::TileCoord tile) {
    return tile.chebyshev_dist(home.raid) <= 2 && tile.x >= home.origin.x + 4 && tile.y >= home.origin.y + 1;
}

// Deny one ignition by occupancy. Re-evaluate even a standing blocker every look:
// remaining walls alone never justify keeping an ant at the gate.
void block_ignition(TaskContext& c, const HillInfo& home, uint32_t previous) {
    constexpr TaskId task = StandardBot::kRingBlock;
    const auto& v = c.view;
    const bool lit = standard_detail::ring_walls_lit_count(v, home) > 0;
    const AntView* best = nullptr;
    sim::TileCoord post{};
    int32_t best_cost = 0;
    for (const auto& foe : v.others()) {
        if (foe.type != sim::AntType::Fire || foe.team == v.ally() || !foe.hp || at_east_hole(home, foe.tile)) continue;
        if (!lit && foe.state != sim::UnitState::PlacingFire && !v.grid().has_fire_at(foe.tile)) continue;
        for (const auto t : SabotageTask::ring_of(home)) {
            const auto gap = t.chebyshev_dist(foe.tile);
            if (gap > 2 ||
                classify_tile(v.grid(), t) != EastTile::Open || v.powerup_at(t) || !MapInfo::walkable(v.grid(), c.seat, t, v.walk_context())) continue;
            const bool taken = standard_detail::occupied(v, t);
            for (const auto& a : v.mine()) {
                const auto owner = c.ledger.owner(a.id);
                if (a.hp < 6 || a.holding || a.carried_points || !a.takes_orders() ||
                    (a.type != sim::AntType::Combat && a.type != sim::AntType::Worker) ||
                    (owner != task && owner != kNoTask && owner != StandardBot::kHarvest)) continue;
                const auto step = a.tile.chebyshev_dist(t);
                if (step > 1 || (taken && (step != 0 || !a.idle()))) continue;
                // Leave a direct adjacent strike to the fire hunt.
                if (step && a.tile.chebyshev_dist(foe.tile) <= 1 &&
                    !v.grid().has_fire_at(foe.tile)) continue;
                AntView projected = a;
                projected.tile = t;
                if (knock_landing(v, foe, projected).dangerous()) continue;
                if (!step && a.id == previous && c.ledger.take(a.id, task)) return;
                const int32_t cost = gap * 10 + step * 2 + (a.type == sim::AntType::Worker ? 3 : 0)
                                     - (foe.state == sim::UnitState::PlacingFire ? 50 : 0);
                if (best && cost >= best_cost) continue;
                best = &a;
                best_cost = cost;
                post = t;
            }
        }
    }
    if (best && c.ledger.take(best->id, task) && best->tile != post)
        c.orders.move({best->id}, post, Priority::Urgent);
}

// Whether the seat's ants walk to the pile: its analysis of the start says so; a lunchbox (a dead ant's: it is not in the analysis) lies in the component of the hill
bool pile_walks(const MapInfo& map, uint8_t seat, const PileView& p) {
    const PileInfo* info = map.pile(p.index);
    if (info != nullptr) return info->approach[seat].reachable();
    return map.ant_component(seat, p.anchor) >= 0 && map.ant_component(seat, p.anchor) == map.hill_component(seat);
}
}  // namespace

void StandardBot::start(const BotContext& context) {
    seat_ = context.seat;
    profile_ = context.profile;
    map_ = context.map;
    trace_ = context.trace;
    trace_prev_owner_.clear();
    if (styled_) {                                              // the style (the pinned one, or one drawn from the seat's own generator) and the bot's own variations
        BotRng rng(mix64(context.rng_seed ^ 0x57A1E57A1Eull));
        style_ = requested_style_ != Style::Random ? requested_style_ : draw_style(level_, rng);
        tactics_.plan = plan_for(level_, style_, rng);
        if (tune_) tune_(tactics_.plan);
        harvest_.set_params(harvest_params(tactics_.plan));
        gate_.set_params(gate_params(tactics_.plan));
        island_.set_params(island_params(tactics_.plan));
        expedition_.set_params(expedition_params(tactics_.plan));
        ferry_.set_params(ferry_params(tactics_.plan));
        gate_goals_.set_params(gate_goal_params(tactics_.plan));
        brawl_.set_params(brawl_params(tactics_.plan));
    }
    ledger_.set_rank(kHarvest, kRankHarvest);
    ledger_.set_rank(kFight, kRankFight);
    ledger_.set_rank(kRetreat, kRankFight);                       // (same rank as a fight: an ant disengaging from an enemy base is not re-recruited into another fight/opportunity/contact)
    ledger_.set_rank(kRush, kRankFight);                          // (the same rank as a fight: the defenders of a fight at home stay, and the rush takes the walls', the mines' and the economy's ants)
    ledger_.set_rank(kWalls, kRankWalls);
    ledger_.set_rank(kPowerUps, kRankPowerUps);
    ledger_.set_rank(kRaids, kRankPowerUps);
    ledger_.set_rank(kBombs, kRankWalls);
    ledger_.set_rank(kMines, kRankWalls);
    ledger_.set_rank(kGuard, kRankGuard);
    ledger_.set_rank(kStrike, kRankWalls);
    ledger_.set_rank(kHarass, kRankWalls);
    ledger_.set_rank(kSabotage, kRankPowerUps);                   // (below the walls of the own thief hole: the Fire Ant is theirs first)
    ledger_.set_rank(kIslands, kRankPowerUps);                    // (the Swimmers that dig, and the ants that fetch one: nobody else uses them)
    ledger_.set_rank(kExpedition, kRankPowerUps);                 // (the crew that is flown to the Swimmers and the Bombers that fly it)
    ledger_.set_rank(kGateGoals, kRankGates);                     // (the Fire ant and the Bomber of a gate goal)
    ledger_.set_rank(kField, kRankGates);                         // (the ant of the field breach)
    ledger_.set_rank(kOpportunity, kRankFight);                   // (the kill that one blow gives: an ant is taken from the chores and the economy, never from a pick-up, a raid or a fight)
    ledger_.set_rank(kMinerFlight, kRankPowerUps);                // (a free Bomber on its way to the island of the ring pile)
    ledger_.set_rank(kSurvival, kRankCritical);
    ledger_.set_rank(kRingBlock, kRankFight);
    ledger_.set_rank(kHeal, kRankFight);                          // (the same rank as a fight: it takes the ants of the ranks below, never one that a fight, a rush or a gate goal holds, and a fight never takes an ant that it holds)
    ledger_.set_rank(kSwarm, kRankPowerUps);                      // (the spare ants that wait at a flower strip for its Swimmer: taken from the economy)
    ledger_.set_rank(kFlowerLink, kRankPowerUps);                 // (the Swimmer that digs the tiles to a flower strip: taken from the ferry, which has the lower rank)
    ledger_.set_rank(kThiefGuard, kRankFight);                    // (the fighters that meet an enemy Thief: taken from the economy, the guard and the ferry, never from a pick-up, a raid, a wall or a fight)
    ledger_.set_rank(kPlugs, kRankPowerUps);                      // (the ant that takes a power-up that plugs the way of the seat: the stranded ants first, else an ant the economy can spare)
    ledger_.set_rank(kIdleJobs, kRankGuard);                      // (the ants that walk home to heal or hold a post at the own thief hole: a task of a higher rank takes them; the economy, of a lower one, does not, so the task ends its holds itself when the food is no longer gone)
    ledger_.set_rank(kHazardSafety, kRankGuard);                  // (post-kill and idle non-Swimmer ants stepping off hazard edges onto safe inland ground)
    ledger_.set_rank(kContact, kRankFight);                       // (the ant that strikes the enemy beside it: taken from the economy, the guard and the ferry, like a fight's)
    ledger_.set_rank(kHeadOn, kRankFight);                        // (the ant that gives way on a bridge: taken from every task below a fight, never from a fight, a heal or a goal)
    ledger_.set_rank(kStrip, kRankFight);                         // (the posts at a flower strip that strike or leave: taken from the swarm, the watcher and the economy, never from a fight)
    ledger_.set_rank(kFightPlan, kRankFight);                     // (the ants that strike with an edge or are pulled back: taken from the economy, the guard, the walls and the like, never from a fight)
    ledger_.set_rank(kPowerStand, kRankGates);                    // (the ant that stands on a power-up: taken from the economy, the pick-up trips and the fights; nothing takes it back, a stander is immune and not for work)
    ledger_.set_rank(kFerry, kRankGuard);                         // (the Swimmers that carry food: the island task takes one when a bridge is wanted)
    ledger_.set_rank(kExplore, kRankGuard);                       // (Fog of War scouting: takes idle/spare ants from economy; fights/walls/power-ups preempt it)
}

void StandardBot::update_hill_orders(const BotView& view, const MapInfo& map, Orders& orders) {
    const auto now = view.tick();
    const HillInfo& hill = map.hill(seat_);
    if (!view.rally_rules() || !hill.present || !view.has_grid()) return;
    const bool check_queue = view.hill_enterable() && now >= next_queue_check_;
    const bool check_rally = now >= next_rally_check_;
    if (!check_queue && !check_rally) return;

    const auto& grid = view.grid();
    const auto& points = view.hill_orders();
    const auto field = map.field_now(grid, seat_, view.walk_context(), view.walkable_mask(seat_));
    if (!field.valid()) return;
    const auto dangerous = [&](sim::TileCoord tile) {
        if (grid.has_fire_at(tile) || grid.has_bomb_at(tile)) return true;
        for (const auto& ant : view.others()) {
            if (ant.team != view.ally() && tile.chebyshev_dist(ant.tile) <= 2) return true;
        }
        return false;
    };

    if (check_queue) {
        next_queue_check_ = now + 20;
        const auto safe = [&](sim::TileCoord tile) {
            if (!grid.in_bounds(tile) || tile == points.rally || dangerous(tile)) return false;
            const auto index = static_cast<size_t>(tile.y) * grid.width() + static_cast<size_t>(tile.x);
            return field.cost[index] >= 0 && !grid.is_solid_object(tile);
        };
        if (!safe(points.queue)) {
            // Search the same four-tile margin around the 4x4 hill as SetQueuePoint.
            // Prefer a short walk to the door, breaking ties in reading order.
            sim::TileCoord best{-1, -1};
            int32_t distance = INT32_MAX;
            for (int32_t y = hill.origin.y - 4; y <= hill.origin.y + 7; ++y) {
                for (int32_t x = hill.origin.x - 4; x <= hill.origin.x + 7; ++x) {
                    const sim::TileCoord tile{x, y};
                    const auto d = tile.chebyshev_dist(hill.queue);
                    if (d > 0 && d < distance && safe(tile)) {
                        best = tile;
                        distance = d;
                    }
                }
            }
            if (best.x >= 0) {
                orders.rally_point(best, true);
                next_queue_check_ = now + 100; // allow for reaction, command budget and delivery
            }
        }
    }

    if (!check_rally) return;
    next_rally_check_ = now + 120;
    // Follow the busiest active harvest route. Pile index breaks ties.
    std::map<uint32_t, size_t> workers;
    for (const auto& ant : view.mine()) {
        uint32_t pile;
        if (harvest_.assigned_pile(ant.id, pile)) ++workers[pile];
    }
    size_t most = 0;
    sim::TileCoord target{-1, -1};
    for (const auto& pile : view.piles()) {
        const auto it = workers.find(pile.index);
        if (it == workers.end() || it->second <= most) continue;
        const auto route = map.approach_now(grid, pile.index, field);
        if (!route.reachable() || route.click == points.queue || dangerous(route.click)) continue;
        target = route.click;
        most = it->second;
    }
    // Clicking the hill clears a stale rally when the last route closes.
    if (target != points.rally) orders.rally_point(most ? target : hill.origin, false);
}

void StandardBot::think(const BotView& view, Orders& orders) {
    const uint64_t now = view.tick();

    // 1. An invitation to team up waits for an answer for ever: answer it once (see WorkerBot::think), by the accept rule
    if (view.invite_from() < sim::MAX_PLAYERS && now >= deny_after_) {
        if (accepts_invitation(view, view.invite_from())) {
            orders.accept(view.invite_from());
            ++accepts_;
        } else {
            orders.deny(view.invite_from());
            ++denials_;
        }
        const uint64_t longest = profile_.reaction_delay + profile_.reaction_delay * profile_.jitter_percent / 100u + profile_.intent_ttl;
        deny_after_ = now + longest + 2u;
    }

    if (now < tactics_.plan.bench_idle_ticks) return;            // (the tournaments' handicap: asleep)
    const MapInfo* map = view.map() != nullptr ? view.map() : map_;
    if (map == nullptr) return;                                  // without the analysis of the map there is nothing to plan with (the controller always hands it over)
    ledger_.forget_missing(view.mine());
    refusals_.look(view);                                        // (the orders that left are judged: an ant that stands where it stood did not obey)
    TaskContext context{view, orders, ledger_, profile_, *map, seat_};

    // 0. the game type 187 has no food: the whole fight is the brawl's (docs/BOT_PLAY.md, "187: the brawl")
    if (tactics_.plan.brawl187 && view.game_mode() == sim::GameMode::Kills187) {
        if (view.fog_of_war()) explore_.step(context);
        brawl_.step(context);
        mud_hump_.apply(view, tactics_.plan, profile_, ledger_, orders, false);
        if (trace_ != nullptr) emit_trace_look(view, orders, true, false, false, false);
        return;
    }
    const HillInfo& home = map->hill(seat_);
    if (tactics_.plan.r5_tactics) {
        tactics_.memory.update(view, *map, true);
        tactics_.fire_def_active = false;
        tactics_.sealed_in = standard_detail::own_hill_sealed_by_fire(view, *map, seat_);
        tactics_.base_fire_in = home.present && (tactics_.sealed_in || standard_detail::ring_walls_lit_count(view, home) > 0);
        for (const AntView& foe : view.others()) {
            if (!home.present || foe.type != sim::AntType::Fire || foe.team == view.ally() || foe.hp == 0) continue;
            const int32_t gap = foe.tile.chebyshev_dist(home.origin);
            if (gap <= 8 && foe.state == sim::UnitState::PlacingFire) tactics_.base_fire_in = true;
            if (at_east_hole(home, foe.tile)) continue;
            for (const auto tile : SabotageTask::ring_of(home)) {
                if (foe.tile.chebyshev_dist(tile) <= 3) tactics_.base_fire_in = true;
            }
        }
        if (!view.mine().empty() && home.present) survival_.step(context, tactics_);
    }
    if (!tactics_.plan.r5_tactics) tactics_.memory.update(view, *map);

    // 1a. the gate play (Tactics::gate_map): decided once, from the analysis of the start
    if (!gate_decided_) decide_gate_map(context);

    // 1b. the stall detector: the score is the only progress; a stall sends the bot to the plain economy for a while
    update_progress(view);
    tactics_.last_progress_tick = progress_tick_;
    note_refused_carriers(view);
    if (fallback_until_ != 0 && now >= fallback_until_) end_fallback();
    if (fallback_until_ == 0 && detect_stall(view)) begin_fallback(now);
    const bool fallback = fallback_until_ != 0;

    // 2. what the bot wants at this look: the fire walls (and a Fire Ant for them) when a thief threatens, the Combat Ants and the Thief of the level's plan once an enemy plays
    const LevelPlan& plan = tactics_.plan;
    tactics_.wants.fill(0);
    tactics_.surplus = harvest_.unplaced();
    tactics_.standing = standing_of(plan, view, *map);
    tactics_.guard_stance = tactics_.standing.guard;
    const Standing& st = tactics_.standing;
    if (last_look_ != 0 && now > last_look_) war_ticks_[st.war] += static_cast<uint32_t>(std::min<uint64_t>(now - last_look_, 1000u));    // (the ticks the bot spent at every war tier, for the arena's report)
    last_look_ = now;
    const bool escalating = plan.catchup && st.tier >= 1;                                    // behind the leader enough to escalate (the tiers: tactics.hpp, Standing)
    // In the opening of a gate map, while the bot reaches no food and has banked nothing, the fire walls against a thief and the trips to the power-ups of its side only take ants from the gate goal
    bool any_reachable_pile = false;
    for (const PileView& p : view.piles()) {
        const PileInfo* info = map->pile(p.index);
        if (info == nullptr || info->approach[seat_].reachable()) any_reachable_pile = true;
    }
    tactics_.far_work = (plan.islands && island_.active()) || tactics_.gate_map || tactics_.field_map;                            // (food beyond water, a gate or a field is work for the Swimmers and the goals: the ants do not go hunting, and the last ants do not go for a kill)
    tactics_.island_play = plan.islands && island_.active();                                   // (far_work without the gate and field maps: the island rules of docs/BOT_IDLE.md are for the island maps only)
    tactics_.no_work = !any_reachable_pile && !tactics_.far_work;
    // The food-gone batch (LevelPlan::gone, docs/BOT_TACTICS.md "When the food is gone"): no food to walk to, no island, gate or field work for the ants, for plan.gone_wait ticks and with time left on the clock
    {
        // nothing to do: every pile is eaten, or what is left is out of the hill's reach (a lunchbox that no walk joins to the hill is no pile) and the island, gate or field work has banked nothing for plan.gone_stall ticks
        bool walkable_food = false;
        for (const PileView& p : view.piles()) walkable_food = walkable_food || pile_walks(*map, seat_, p);
        const bool nothing_to_do = !walkable_food && (view.piles().empty() || !tactics_.far_work || (now >= progress_tick_ + plan.gone_stall && now >= kGoneMinTick));
        if (!nothing_to_do) no_work_since_ = 0;
        else if (no_work_since_ == 0) no_work_since_ = std::max<uint64_t>(now, 1u);
    }
    tactics_.gone = plan.gone && view.game_mode() == sim::GameMode::HighestScore && no_work_since_ != 0 && !fallback && now >= no_work_since_ + plan.gone_wait && view.ticks_left() > 300;       // (the game type 187 has no food by its rules: its brawl is its own)
    // The Thief of the island play (LevelPlan::island_endraid, docs/BOT_IDLE.md): once the food is nearly gone, or from plan.endraid_from, an own Thief is wanted for the steals (the first Thief that falls at a strip is the bot's)
    tactics_.endraid = false;
    tactics_.late = false;
    if (plan.islands && plan.island_flower_link && island_.active()) {
        uint64_t points = 0;                                                                    // (what the piles still hold: the food is nearly gone when it is at most plan.endraid_food)
        for (const PileView& p : view.piles()) points += p.lunchbox ? 0u : static_cast<uint64_t>(p.remaining) * p.value;
        tactics_.late = tactics_.gone || points <= plan.endraid_food;
        tactics_.endraid = plan.island_endraid && view.game_mode() == sim::GameMode::HighestScore && !fallback && view.ticks_left() > 2400 && (tactics_.late || now >= plan.endraid_from);
    }
    if (tactics_.endraid) tactics_.wants[static_cast<size_t>(sim::AntType::Thief)] = std::max<uint8_t>(tactics_.wants[static_cast<size_t>(sim::AntType::Thief)], static_cast<uint8_t>(plan.endraid_thieves));
    const bool gate_breaching = tactics_.gate_map && !tactics_.gate_beside && !fallback && !gate_goals_.exhausted() && !any_reachable_pile && now < kBreachTicks && (view.score() == 0 || gate_goals_.phase() != GateGoalTask::Phase::Idle);
    if (plan.rescue_thief) note_shut_in_thieves(tactics_, view, *map);                       // (the Thieves that are walled in, for the Fire Ant's wish and its walls)
    tactics_.wall_demand = !gate_breaching && wall_demand(tactics_, view, *map);
    if (!plan.r5_tactics) tactics_.sealed_in = plan.r3_tactics && !gate_breaching && standard_detail::own_hill_sealed_by_fire(view, *map, seat_);
    if (plan.r4_tactics && !gate_breaching) {
        const uint32_t steals = tactics_.memory.steals_within(3600u);
        const bool squad_recent = tactics_.memory.raid_squad_last_seen() != 0 && now <= tactics_.memory.raid_squad_last_seen() + 1800u;
        const uint32_t raw_pressure = steals + (squad_recent && (plan.r5_tactics || steals > 0u) ? 1u : 0u);
        tactics_.raid_pressure = static_cast<uint8_t>(std::min<uint32_t>(raw_pressure, 3u));
    } else {
        tactics_.raid_pressure = 0u;
    }
    if (tactics_.wall_demand || (plan.rescue_thief && !gate_breaching && !tactics_.shut_in.empty())) tactics_.wants[static_cast<size_t>(sim::AntType::Fire)] = 1;       // (a Fire Ant puts out the walls that shut in an own Thief)
    if (plan.score_discipline && !gate_breaching && view.has_grid() && map->hill(seat_).present) {
        const HillInfo& own_hill = map->hill(seat_);
        if (standard_detail::has_fire_near_hill(view, own_hill)) {
            tactics_.wants[static_cast<size_t>(sim::AntType::Fire)] = std::max<uint8_t>(tactics_.wants[static_cast<size_t>(sim::AntType::Fire)], 1);
        }
    }
    uint8_t present = 0;
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) present = static_cast<uint8_t>(present | (view.rows()[t].present ? 1u << t : 0u));
    if (plan.secure_side && !gate_breaching) {                    // the power-ups of the own side are taken early: an enemy that steals the Fire can wall the piles in, the Bomber can mine the base, the Thief can raid twice
        for (const PowerUpView& p : view.powerups()) {
            if (((plan.secure_kinds >> static_cast<unsigned>(p.kind)) & 1u) != 0 && power_up_side(*map, p.tile, present) == seat_) tactics_.wants[static_cast<size_t>(p.kind)] = 1;
        }
    }
    if (plan.flower_sides || plan.flower_fire) {  // the drops of the flowers (docs/BOT_TACTICS.md, "The flowers"): a landed drop has a side like a power-up of the start, and a bot without a Fire Ant wants the Fire that lands
        for (const PowerUpView& p : view.powerups()) {
            const FlowerInfo* flower = map->flower_at(p.tile);
            if (flower == nullptr) continue;
            uint8_t& want = tactics_.wants[static_cast<size_t>(p.kind)];
            if (plan.flower_sides && plan.secure_side && ((plan.secure_kinds >> static_cast<unsigned>(p.kind)) & 1u) != 0 && drop_side(*map, p.tile, present) == seat_) want = std::max<uint8_t>(want, 1);
            if (plan.flower_fire && p.kind == sim::AntType::Fire && flower->approach[seat_].reachable()) want = std::max<uint8_t>(want, 1);
        }
    }
    for (const AntView& a : view.mine()) {                      // the kinds that the team has (the dropped power-ups)
        if (a.type != view.default_ant_type() && static_cast<size_t>(a.type) < kind_seen_.size()) kind_seen_[static_cast<size_t>(a.type)] = now;
    }
    if ((plan.drop_retake || plan.drop_contest) && !gate_breaching) {   // a power-up that lies loose (a dead ant's: not one of the start and not a flower's): the kind the team lost, and for Hard the secured kinds it has none of
        for (const PowerUpView& p : view.powerups()) {
            if (map->flower_at(p.tile) != nullptr) continue;
            bool at_start = false;
            for (const PowerUpInfo& s : map->powerups()) at_start = at_start || (s.tile == p.tile && s.type == p.kind);
            if (at_start) continue;
            const size_t k = static_cast<size_t>(p.kind);
            const bool lost = plan.drop_retake && ((plan.drop_retake_kinds >> static_cast<unsigned>(p.kind)) & 1u) != 0 && k < kind_seen_.size() && kind_seen_[k] != 0 && now <= kind_seen_[k] + plan.drop_memory_ticks && kind_seen_[k] != now;
            const bool secured = plan.drop_contest && ((plan.secure_kinds >> static_cast<unsigned>(p.kind)) & 1u) != 0;
            if (lost || secured) tactics_.wants[k] = std::max<uint8_t>(tactics_.wants[k], 1);
        }
    }
    tactics_.gone_thief = false;
    if (tactics_.gone && plan.gone_thief && view.ticks_left() > 1200) {              // a Thief for the steals: while an enemy box shows enough to take, the team wants one (the trip is the ordinary one, longer)
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            const TeamRow& row = view.rows()[t];
            if (t != seat_ && row.present && !row.dropped && !(view.ally() < sim::MAX_PLAYERS && t == view.ally()) && row.score >= static_cast<int32_t>(plan.gone_raid_min) && map->hill(t).present &&
                map->hill_component(seat_) >= 0 && map->ant_component(seat_, map->hill(t).raid) == map->hill_component(seat_)) {       // (a hill that the own hill's ants walk to: a Thief that no walk leads to a hill is no use)
                tactics_.wants[static_cast<size_t>(sim::AntType::Thief)] = std::max<uint8_t>(tactics_.wants[static_cast<size_t>(sim::AntType::Thief)], 1);
                tactics_.gone_thief = true;
            }
        }
    }
    bool enemy_plays = false;
    for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
        const TeamRow& row = view.rows()[t];
        if (t != seat_ && row.present && !row.dropped && !(view.ally() < sim::MAX_PLAYERS && t == view.ally()) && tactics_.memory.plays(t)) enemy_plays = true;
    }
    if (enemy_plays && view.ticks_left() > 2400) {
        // the war batch: Bomber Ants for the mines, Fire Ants for the fire-in (the power-ups that the flowers let fall and those on the map; the pick-up trips are the ordinary ones)
        const Memory& mem_war = tactics_.memory;
        const bool has_ally = view.ally() < sim::MAX_PLAYERS && view.rows()[view.ally()].present && !view.rows()[view.ally()].dropped;
        const bool ally_struck = plan.score_discipline && has_ally && !mem_war.ally_hits().empty();
        const bool war_now = !plan.war_free_only || tactics_.surplus > 0 || (plan.behind_war && st.war >= 1 && st.war >= plan.behind_free_tier) || ally_struck;
        const bool mine_now = war_now || (plan.behind_war && st.war >= 1 && st.war >= plan.behind_mine_tier)        // (the stand batch: a loser wants its Bomber from an earlier tier ...
                              || (plan.mine_home > 0 && now >= plan.mine_home_after)                               // ... and every bot for the mines round its hill)
                              || (plan.r4_tactics && tactics_.raid_pressure >= 1u);
        if (mine_now && (plan.mine_per_pile > 0 || plan.mine_gate > 0 || (plan.r4_tactics && tactics_.raid_pressure >= 1u))) {
            tactics_.wants[static_cast<size_t>(sim::AntType::Bomber)] = static_cast<uint8_t>(std::max<uint32_t>(tactics_.wants[static_cast<size_t>(sim::AntType::Bomber)], std::max<uint32_t>(plan.war_bombers, 1u)));
        }
        if (plan.war_fires > 0) tactics_.wants[static_cast<size_t>(sim::AntType::Fire)] = static_cast<uint8_t>(std::max<uint32_t>(tactics_.wants[static_cast<size_t>(sim::AntType::Fire)], plan.war_fires + (tactics_.wall_demand ? 1u : 0u)));
        if (plan.sabotage && plan.fire_extra > 0) tactics_.wants[static_cast<size_t>(sim::AntType::Fire)] = static_cast<uint8_t>(std::max<size_t>(tactics_.wants[static_cast<size_t>(sim::AntType::Fire)], 1u + plan.fire_extra));
        if (plan.takes_thief) tactics_.wants[static_cast<size_t>(sim::AntType::Thief)] = static_cast<uint8_t>(plan.max_thief);
        // Combat Ants pay when the enemy fights (an own ant was hit lately, an enemy Combat Ant or Thief has been seen): against a passive economy they are an ant that does not harvest
        const Memory& m = tactics_.memory;
        // (or when the economy has workers that stand idle with nothing to harvest: they cost nothing)
        const bool fists = plan.fists_strict ? (m.last_attacked() != 0 && now <= m.last_attacked() + 2400u)
                                             : (m.last_hit() != 0 && now <= m.last_hit() + 2400u) || m.combat_last_seen() != 0 || m.thief_last_seen() != 0 || (plan.strikes && st.behind) || escalating;
        const bool free_ants = plan.combat_when_idle && tactics_.surplus > 0;
        const bool attacked = m.last_attacked() != 0 && now <= m.last_attacked() + 2400u;
        if (plan.takes_combat && (fists || free_ants || !plan.combat_when_attacked)) {
            tactics_.wants[static_cast<size_t>(sim::AntType::Combat)] = static_cast<uint8_t>(plan.max_combat + (attacked ? plan.combat_extra : 0u));
        }
        // behind the leader, a strike needs its Combat Ants: as many as the force is (from the lift tier on a level that does not take them otherwise takes them too, and a Thief for the raids)
        if ((plan.takes_combat || st.tier >= plan.catchup_lift_tier) && ((plan.strikes && !plan.strike_workers && st.behind) || (escalating && plan.catchup_wants))) {
            tactics_.wants[static_cast<size_t>(sim::AntType::Combat)] = static_cast<uint8_t>(std::max<uint32_t>(std::max<uint32_t>(plan.max_combat, plan.strike_force), tactics_.wants[static_cast<size_t>(sim::AntType::Combat)]));
        }
        if (!plan.takes_thief && st.tier >= plan.catchup_lift_tier && plan.catchup_wants) tactics_.wants[static_cast<size_t>(sim::AntType::Thief)] = 1;
    }

    // 3. the tasks, the one that takes ants from the others first
    if (plan.islands) island_.step(context);                                                // (idle where nothing lies beyond water; it wants a Swimmer, so it comes before the power-up task)
    if (plan.islands && plan.island_expedition) expedition_.step(context);                  // (idle while a Swimmer lies within a walk, or the bot has the Swimmers it wants)
    if (plan.islands && plan.island_fly_miner) miner_flight_.step(context);                 // (after the expedition: a free Bomber flies to the island of the ring pile)
    if (plan.islands && plan.island_flower_link) swarm_.step(context);                            // (the spare ants wait at the flower strips: before the link, whose Swimmer digs for the ants that wait on the ring half and find no walk)
    if (plan.islands && plan.island_flower_link) flower_link_.step(context);                // (before the ferry: it takes a Swimmer of the ferry for the dig, and the tiles it finds are read by the power-up task)
    if ((plan.islands && plan.island_ferry && island_.active()) || tactics_.gate_map) ferry_.step(context);  // (only where food lies beyond water; idle without a Swimmer that the island task does not hold)
    if (tactics_.gate_map && !fallback) gate_goals_.step(context);                          // (Medium and Hard on a walled map: the right ant for a wall of fire or bombs, wanted before the power-up task chooses its trips)
    if (tactics_.field_map && !fallback) field_.step(context);                              // (a pile behind a field: one ant opens it)
    tactics_.gate_goals_live = tactics_.gate_map && !fallback && (!gate_goals_.exhausted() || (tactics_.field_map && field_.live()));    // (the counters spare the map's own bombs only while the goals are there to deal with them)
    // A previous block must yield even to equal-rank intercepts.
    uint32_t previous_blocker = 0;
    if (plan.r5_tactics) {
        for (const auto id : ledger_.ants_of(kRingBlock)) previous_blocker = id;
        ledger_.release_all(kRingBlock);
    }
    opportunity_.step(context);                                                              // (before the fights and every chore: an enemy that one blow kills is struck at once; nothing when the plan has none)
    fight_.step(context);
    heal_.step(context);                                                                      // (after the fights, which give back the defenders that are too hurt; nothing when the plan has no heal: it gives back what it held)
    retreat_.step(context);                                                                   // (right after fights/heal: holds retreating ants at fight rank so contact/fight_plan/next-tick fight/opportunity cannot re-recruit them)
    thief_guard_.step(context);                                                               // (after the fights and the heals: an enemy Thief that comes for the own hole is met by the nearest free fighters; nothing when the plan has none)
    if (plan.r5_tactics && tactics_.base_fire_in && view.has_grid()) block_ignition(context, home, previous_blocker);
    head_on_.step(context);                                                                   // (two ants face to face on a bridge: one steps back to land; nothing when the plan has none)
    contact_.step(context);                                                                   // (a free ant beside an enemy that stands still strikes it; nothing when the plan has none)
    strip_.step(context);                                                                     // (the contest at a flower strip: strike the enemy ants that wait there with an edge, leave without one; nothing when the plan has none)
    fight_plan_.step(context);                                                                // (a fight with a plan: strike with an edge, pull the hurt back; nothing when the plan has none: it gives back what it held)
    power_stand_.step(context);                                                               // (a hurt ant steps onto a power-up and stands there, immune; nothing when the plan has none: it gives back what it held)
    idle_jobs_.step(context);                                                                 // (the ants that nothing holds: a hurt one walks home, with the food gone some of them hold the tiles in front of the thief hole; nothing when the plan has none)
    if (plan.rush || rush_.active()) rush_.step(context);                                   // (when the plan has no rush the task only gives back what it held)
    if (!gate_breaching) walls_.step(context);
    if (plan.free_thief) free_thief_.step(context);                                         // (a Thief that shows the can't-go loop is clicked again and again, a volley; a free one with loot is sent home when a walk exists)
    if (plan.plugs && !fallback) plugs_.step(context);                                      // (before the trips: its tile is not theirs, and the ants of the far part are free for it)
    powerups_.step(context);
    bombs_.step(context);
    if (plan.mine_per_pile > 0 || plan.mine_gate > 0 || plan.mine_home > 0 || (plan.r3_tactics && tactics_.sealed_in) || (plan.r4_tactics && tactics_.raid_pressure >= 1u) || mines_.jobs() != 0 || mines_.untrapping() != 0) mines_.step(context);       // (when the plan has no mines the task only gives back what it held)
    const bool raiding = plan.raids || (plan.catchup && st.tier >= plan.catchup_lift_tier) || tactics_.gone || tactics_.endraid;
    raids_.set_launching(raiding);
    if (raiding || ledger_.count(kRaids) != 0) raids_.step(context);                       // (when the pressure falls the raid under way is seen out: the thief is not kept for ever)
    if (plan.guards) guard_.step(context);
    if (plan.strikes || plan.wipe_focus || plan.catchup) strike_.step(context);
    if (plan.harass) harass_.step(context);
    if (plan.sabotage) sabotage_.step(context);
    if (plan.r5_tactics || plan.hatches || (plan.score_discipline && plan.idle_swap)) hatch_.step(context);
    if (plan.gate && !fallback) gate_.step(context);
    if (plan.gate && !fallback) {                                                      // (review experiment) the economy's rescue is only off while the gate really guides
        HarvestTask::Params hp = harvest_.params();
        hp.rescue = !gate_.usable();
        harvest_.set_params(hp);
    }
    if (!plan.gate || !gate_.usable() || fallback) aid_.step(context);                                              // (the gate task owns every carrier, a hit one included)
    if (plan.islands) {
        harvest_.set_closed_piles(island_.closed_piles());                                  // the piles over a bridge that will not last a round trip
        harvest_.set_pile_limits(island_.pile_limits());                                    // and one ant at a time on a bridge
        if (island_.take_reask()) harvest_.reask_soon();                                    // a bridge was finished: the economy asks the map again now
    }
    bool hold_fire = plan.r5_tactics && tactics_.base_fire_in;
    if (plan.r5_tactics && home.present) {
        for (const auto& e : view.others()) {
            if (e.type == sim::AntType::Fire && e.team != view.ally() && e.tile.chebyshev_dist(home.origin) <= 12) hold_fire = true;
        }
    }
    if (view.fog_of_war()) explore_.step(context);
    harvest_.step(context, hold_fire);
    hazard_safety_.step(context);                                                            // (post-kill and idle unclaimed non-Swimmer ants step off water, bomb, or fire edges onto safe inland ground)
    pursuit_.step(context, fight_);
    // (cg=0 is the bot as it was: no guard either. On a walled map (the gate play, the field breach) the tasks order ants to places behind the walls that they are about to open with fire and bombs:
    // there the orders are theirs to judge, as before)
    if (plan.reach_guard && plan.cantgo_aware && !tactics_.gate_map && !tactics_.field_map) {
        for (const sim::Command& refused : ReachGuard::filter(view, seat_, orders)) {
            if (trace_ != nullptr) emit_bot_trace_suppress(*trace_, now, seat_, "reach_guard", refused);
            on_command(refused, Fate::Filtered, now);                                       // the tasks are told, as for a click that the controller refuses
            fight_.unreachable(refused);                                                    // and a fight that sent ants where no walk goes is over
        }
    }
    if (plan.refusal_memory) {
        for (const sim::Command& refused : refusals_.filter(view, orders)) {
            if (trace_ != nullptr) emit_bot_trace_suppress(*trace_, now, seat_, "refusal_memory", refused);
            on_command(refused, Fate::Filtered, now);                                       // (the click that was refused before: the tasks are told, as for one that the controller refuses)
        }
    }
    if (!tactics_.gate_map && !tactics_.field_map) detour_.apply(view, plan, profile_, orders);        // the last look: the walk round a bomb of another team (BombDetour)
    if (plan.score_discipline) {
        std::vector<Intent>& intents = orders.edit();
        std::vector<Intent> kept;
        kept.reserve(intents.size());
        for (Intent& in : intents) {
            const sim::TileCoord tile{in.command.tile_x, in.command.tile_y};
            const char* drop_reason = nullptr;
            if (!in.pickup && in.chain == 0 && (in.command.type == sim::CommandType::GroupMove || in.command.type == sim::CommandType::GroupAttack) && view.powerup_at(tile) != nullptr) {
                drop_reason = "score_discipline_powerup";
            }
            if (drop_reason == nullptr && in.chain == 0 && in.command.type == sim::CommandType::GroupSpecial) {
                for (const AntView& a : view.mine()) {
                    if (a.tile == tile) {
                        drop_reason = "score_discipline_occupied_special";
                        break;
                    }
                }
                if (drop_reason == nullptr) {
                    for (const AntView& e : view.others()) {
                        if (e.tile == tile) {
                            drop_reason = "score_discipline_occupied_special";
                            break;
                        }
                    }
                }
                if (drop_reason == nullptr && view.dying_at(tile)) drop_reason = "score_discipline_occupied_special";
            }
            if (drop_reason != nullptr) {
                if (trace_ != nullptr) emit_bot_trace_suppress(*trace_, now, seat_, drop_reason, in.command);
                on_command(in.command, Fate::Filtered, now);
                continue;
            }
            kept.push_back(std::move(in));
        }
        intents.swap(kept);
    }
    mud_hump_.apply(view, plan, profile_, ledger_, orders, plan.gate && gate_.usable() && !fallback);
    if (plan.r5_tactics) survival_.veto(context);
    if (plan.r5_tactics) solo_charges_dropped_ += static_cast<uint32_t>(solo_charge_veto(context, {kSurvival, kFight, kHarass, kStrike}));     // (#456) no ant charges alone into an enemy group (the tasks that weigh the odds themselves are left to their numbers)
    update_hill_orders(view, *map, orders);
    if (trace_ != nullptr) emit_trace_look(view, orders, false, fallback, gate_breaching, raiding);
}

// The gate play is on where the start analysis (GateInfo) finds every pile walled off from the seat's hill, also with the power-ups taken, and the island play (water, bridges, flights over channels)
// does not own the map. Medium and Hard play it; Easy never does. The decision is made once: a map that is open at the start stays open for the bot when its free piles are eaten, so an open map is
// played exactly as it was. A bot that is created in the middle of a match (a server that restores a match after a restart, room.cpp) takes this decision at its first look on the grid of that moment,
// not of the start: fire walls and bombs that exist then are the map it sees (low impact; not redesigned, docs/BOT_PLAY.md "Walled maps"). With the decision goes Tactics::gate_beside: an own worker that
// stands in a component next to a pile at that look (Ghetto: the start workers stand at the central pile). The plain economy has food to harvest there, so the opening is not held back.
void StandardBot::decide_gate_map(TaskContext& context) {
    if (!context.view.has_grid()) return;                                                   // (no grid, no analysis: asked again at the next look)
    gate_decided_ = true;
    tactics_.gate_map = false;
    tactics_.gate_beside = false;
    tactics_.field_map = false;
    tactics_.field_piles.clear();
    if (level_ == Level::Easy) return;
    const GateInfo gates = GateInfo::analyse(context.map, context.view.grid(), seat_);
    if (!gates.walled()) return;
    {   // a wall of power-ups (Running Ants: the pile lies in a ring of them) is cleared by the plain economy, which takes them: the map must be walled without them
        sim::Grid bare = context.view.grid();
        for (uint32_t y = 0; y < bare.height(); ++y) {
            for (uint32_t x = 0; x < bare.width(); ++x) {
                if (bare.has_powerup_at(sim::TileCoord{static_cast<int32_t>(x), static_cast<int32_t>(y)})) bare.clear_powerup(static_cast<int32_t>(x), static_cast<int32_t>(y));
            }
        }
        if (!GateInfo::analyse(context.map, bare, seat_).walled()) return;
    }
    if (tactics_.plan.islands && island_.probe(context)) return;                           // the island play owns the water maps (ISLANDS)
    tactics_.gate_map = true;
    if (tactics_.plan.gate_field) {
        FieldHints first;
        first.rules = FieldRules{tactics_.plan.field_pick, tactics_.plan.field_walk, tactics_.plan.field_set_off, tactics_.plan.field_serve, tactics_.plan.field_replan};
        const FieldPlan field = plan_field(context.view, context.map, seat_, first);
        tactics_.field_map = field.feasible() && field_startable(field, context.view, context.map, seat_, first);
        FerryTask::Params ferry = ferry_.params();
        ferry.reorder_ended = tactics_.field_map;
        ferry_.set_params(ferry);
        for (const GateTarget& pile : gates.piles()) {
            if (tactics_.field_map && (pile.gate == GateKind::Sealed || pile.gate == GateKind::Mixed)) tactics_.field_piles.push_back(pile.index);
        }
    }
    for (const AntView& a : context.view.mine()) {
        if (a.type != context.view.default_ant_type()) continue;
        const int32_t comp = gates.component(a.tile);
        if (comp < 0) continue;
        for (const GateTarget& pile : gates.piles()) {
            for (const int32_t pile_comp : pile.comps) tactics_.gate_beside = tactics_.gate_beside || pile_comp == comp;
        }
    }
}

bool StandardBot::accepts_invitation(const BotView& view, uint8_t from) {
    return team_up_answer(view, from) == TeamUpAnswer::Accept;                       // the one rule (team_up.hpp): the application tells the player the reason of a refusal from the same function
}

// ---- the stall detector ------------------------------------------------------------------------------------------------------------------------------

// An order that left (Fate::Sent): the same type, tile and first ant again and again with nothing banked is an order that the world does not carry out. Attacks are left out: an attack order
// is one blow by design, and a fight repeats it for the same ant and tile.
void StandardBot::note_repeat(const sim::Command& command, uint64_t tick) {
    const LevelPlan& plan = tactics_.plan;
    if (plan.repeat_limit == 0 || command.ants.empty() || command.type == sim::CommandType::GroupAttack || fallback_until_ != 0) return;
    Repeat& r = repeats_[std::make_tuple(static_cast<uint8_t>(command.type), command.tile_x, command.tile_y, command.ants[0])];
    std::deque<uint64_t>& q = r.counted;
    while (!q.empty() && q.front() + plan.repeat_window < tick) q.pop_front();
    const bool volley = !q.empty() && tick <= r.sent + kVolleyGapTicks && tick < q.back() + kRepeatBurstTicks;
    r.sent = tick;
    if (volley) return;                                                          // a person's quick clicks on an ant that does not move are one order
    if (!q.empty() && refused_carriers_.count(command.ants[0]) != 0) return;     // a walled-in carrier is clicked again until a walk opens: all its clicks within the window are one
    q.push_back(tick);
}

// The carriers whose walk the engine refused (they show the can't-go clip): the memory lasts kRefusedMemoryTicks after the clip was last seen, because between two clips the ant stands idle
void StandardBot::note_refused_carriers(const BotView& view) {
    for (const AntView& a : view.mine()) {
        if (!a.holding && a.carried_points <= 0) refused_carriers_.erase(a.id);
        else if (a.state == sim::UnitState::CantGo) refused_carriers_[a.id] = view.tick();
    }
    for (auto it = refused_carriers_.begin(); it != refused_carriers_.end();) {
        it = view.tick() > it->second + kRefusedMemoryTicks ? refused_carriers_.erase(it) : std::next(it);
    }
}

// Whether some order was sent repeat_limit times within the last repeat_window ticks
bool StandardBot::hammered(uint64_t now) {
    const LevelPlan& plan = tactics_.plan;
    if (plan.repeat_limit == 0) return false;
    for (auto& e : repeats_) {
        std::deque<uint64_t>& q = e.second.counted;
        while (!q.empty() && q.front() + plan.repeat_window < now) q.pop_front();
        if (q.size() >= plan.repeat_limit) return true;
    }
    return false;
}

void StandardBot::update_progress(const BotView& view) {
    const uint64_t now = view.tick();
    const int32_t score = view.score();
    if (!progress_known_) {
        progress_known_ = true;
        progress_tick_ = now;
    } else if (score > last_score_) {
        progress_tick_ = now;                                                    // something was banked: whatever was repeated worked
    }
    last_score_ = score;
    if (now >= next_prune_) {                                                    // keep the memory small: a key that has not been sent within the window is forgotten
        next_prune_ = now + std::max<uint32_t>(tactics_.plan.repeat_window, 200u);
        for (auto it = repeats_.begin(); it != repeats_.end();) {
            if (it->second.counted.empty() || it->second.counted.back() + tactics_.plan.repeat_window < now) it = repeats_.erase(it);
            else ++it;
        }
    }
}

bool StandardBot::detect_stall(const BotView& view) {
    const LevelPlan& plan = tactics_.plan;
    // an order hammered repeat_limit times within the last window while nothing was banked for that whole window (a jam of a few seconds that clears by itself is no stall: a fallback costs the gate for minutes)
    if (view.tick() >= progress_tick_ + plan.repeat_window && hammered(view.tick())) return true;
    if (plan.stall_ticks == 0 || view.tick() < progress_tick_ + plan.stall_ticks || view.mine().empty()) return false;
    // food that the own hill can reach lies on the map (a map whose last reachable pile is gone leaves nothing to bank, and nothing to stall at)
    const MapInfo* map = view.map() != nullptr ? view.map() : map_;
    for (const PileView& p : view.piles()) {
        if (map == nullptr || !plan.stall_walkable) {                           // (no analysis, or the bot as it was: a pile the analysis does not know, a lunchbox, counts)
            const PileInfo* info = map != nullptr ? map->pile(p.index) : nullptr;
            if (info == nullptr || info->approach[seat_].reachable()) return true;
        } else if (pile_walks(*map, seat_, p)) {
            return true;
        }
    }
    return false;
}

void StandardBot::begin_fallback(uint64_t now) {
    const LevelPlan& plan = tactics_.plan;
    const uint64_t base = std::max<uint32_t>(plan.fallback_ticks, 1u);
    const uint64_t span = std::min<uint64_t>(base << std::min<uint32_t>(stalls_, 16u), std::max<uint64_t>(base, kMaxFallbackTicks));
    ++stalls_;
    fallback_until_ = now + span;
    progress_tick_ = now;                                                        // the clock of the next stall starts here
    gate_goals_.cancel(ledger_);                                                 // so does the Fire ant or Bomber of a gate goal (its timers would run out unseen while the task sleeps)
    field_.cancel(ledger_);                                                      // and the ant of the field breach
    HarvestTask::Params plain;                                                   // the worker's harvest: no contested piles, the rescue on
    const HarvestTask::Params usual = harvest_params(plan);
    plain.extra_types = usual.extra_types;                                       // (the typed ants keep their work, and a waiting carrier is still banked at once: no ant is left with no job)
    plain.bank_quiet = usual.bank_quiet;
    plain.quiet_skip = usual.quiet_skip;
    plain.cantgo_aware = plan.cantgo_aware;                                      // (and still no carrier sent into a hill that no walk joins: the fixes of "The can't-go loop" stay on)
    harvest_.set_params(plain);
}

void StandardBot::end_fallback() {
    fallback_until_ = 0;
    harvest_.set_params(harvest_params(tactics_.plan));
}

void StandardBot::on_command(const sim::Command& command, Fate fate, uint64_t tick) {
    // a waypoint of the walk round a bomb or a mud-hump snap click is no task's order: the tasks hear about the order they proposed
    for (const sim::Command& unwrapped : mud_hump_.handle_command(command, fate, tick)) {
        detour_.note(unwrapped, fate, tick);
        for (const sim::Command& proposed : detour_.proposed(unwrapped)) on_proposed(proposed, fate, tick);
    }
}

void StandardBot::on_proposed(const sim::Command& command, Fate fate, uint64_t tick) {
    if (command.type == sim::CommandType::AllianceDeny || command.type == sim::CommandType::AllianceAccept) {
        deny_after_ = fate == Fate::Sent ? tick + 12u : 0u;
        return;
    }
    if (fate == Fate::Sent) {
        note_repeat(command, tick);
        refusals_.sent(command, tick);
    }
    fight_.on_command(command, fate, tick);
    walls_.on_command(command, fate, tick);
    free_thief_.on_command(command, fate, tick);
    powerups_.on_command(command, fate, tick);
    bombs_.on_command(command, fate, tick);
    mines_.on_command(command, fate, tick);
    raids_.on_command(command, fate, tick);
    guard_.on_command(command, fate, tick);
    strike_.on_command(command, fate, tick);
    rush_.on_command(command, fate, tick);
    harass_.on_command(command, fate, tick);
    sabotage_.on_command(command, fate, tick);
    island_.on_command(command, fate, tick);
    expedition_.on_command(command, fate, tick);
    ferry_.on_command(command, fate, tick);
    flower_link_.on_command(command, fate, tick);
    swarm_.on_command(command, fate, tick);
    gate_goals_.on_command(command, fate, tick);
    field_.on_command(command, fate, tick);
    brawl_.on_command(command, fate, tick);
    opportunity_.on_command(command, fate, tick);
    thief_guard_.on_command(command, fate, tick);
    power_stand_.on_command(command, fate, tick);
    gate_.on_command(command, fate, tick);
    aid_.on_command(command, fate, tick);
    explore_.on_command(command, fate, tick);
    harvest_.on_command(command, fate, tick);
    hazard_safety_.on_command(command, fate, tick);
    pursuit_.on_command(command, fate, tick);
}

void StandardBot::emit_trace_look(const BotView& view, const Orders& orders, bool brawl_mode, bool fallback, bool gate_breaching, bool raiding) {
    BotTraceLook look;
    look.tick = view.tick();
    look.seat = seat_;
    look.kind = kind();
    look.level = level_name(level_);
    look.style = style_name(style_);
    look.game_mode = view.game_mode();
    look.score = view.score();
    look.eggs = view.eggs();
    look.ticks_left = view.ticks_left();
    look.surplus = static_cast<uint32_t>(tactics_.surplus);

    if (brawl_mode) {
        look.phases.push_back("brawl187");
    } else {
        if (fallback) look.phases.push_back("fallback");
        if (tactics_.guard_stance) look.phases.push_back("protect_lead");
        if (raiding || tactics_.endraid || tactics_.gone_thief) look.phases.push_back("raid_pressure");
        if (ledger_.count(kThiefGuard) != 0) look.phases.push_back("thief_guard");
        if (tactics_.wall_demand) look.phases.push_back("wall_demand");
        if (tactics_.plan.catchup && tactics_.standing.tier >= 1) look.phases.push_back("catchup");
        if (tactics_.standing.war == 1) look.phases.push_back("war_t1");
        else if (tactics_.standing.war == 2) look.phases.push_back("war_t2");
        else if (tactics_.standing.war >= 3) look.phases.push_back("war_t3");
        if (tactics_.strike_active) look.phases.push_back("strike");
        if (tactics_.harass_active) look.phases.push_back("harass");
        if (rush_.active()) look.phases.push_back("rush");
        if (tactics_.gone) look.phases.push_back("food_gone");
        if (tactics_.gate_map) look.phases.push_back("gate_map");
        if (gate_breaching) look.phases.push_back("gate_breaching");
        if (tactics_.field_map) look.phases.push_back("field_map");
        if (tactics_.island_play) look.phases.push_back("island_play");
    }

    const Standing& st = tactics_.standing;
    look.standing.leader = st.leader;
    look.standing.leader_score = st.leader_score;
    look.standing.behind = st.behind;
    look.standing.ahead = st.ahead;
    look.standing.deficit = st.deficit;
    look.standing.pressure = st.pressure;
    look.standing.tier = st.tier;
    look.standing.war = st.war;
    look.standing.guard = st.guard;
    look.wants = tactics_.wants;

    look.candidates.wall_keeper = tactics_.wall_keeper;
    look.candidates.raids_launching = raiding;
    look.candidates.active_raids = static_cast<uint32_t>(ledger_.count(kRaids));
    look.candidates.active_fights = static_cast<uint32_t>(ledger_.count(kFight));
    look.candidates.active_heals = static_cast<uint32_t>(ledger_.count(kHeal));
    look.candidates.active_thief_guards = static_cast<uint32_t>(ledger_.count(kThiefGuard));
    look.candidates.active_opportunities = static_cast<uint32_t>(ledger_.count(kOpportunity));
    look.candidates.fight_plan_engagements = fight_plan_.engagements();
    look.candidates.fight_plan_skipped = fight_plan_.skipped();
    look.candidates.fight_plan_pulls = fight_plan_.pulls();

    std::map<uint32_t, TaskId> next_owners;
    look.ants.reserve(view.mine().size());
    for (const AntView& a : view.mine()) {
        const TaskId owner = ledger_.owner(a.id);
        next_owners[a.id] = owner;
        const auto prev_it = trace_prev_owner_.find(a.id);
        const TaskId prev = prev_it != trace_prev_owner_.end() ? prev_it->second : kNoTask;
        const bool retreating = owner == kHeal || owner == kPowerStand || owner == kRetreat || owner == kSurvival || (owner == kIdleJobs && a.hp <= tactics_.plan.idle_heal_hp);
        if (a.hp <= 4u) ++look.candidates.low_hp_ants;
        if (retreating) ++look.candidates.retreating_ants;

        BotTraceAnt ta;
        ta.id = a.id;
        ta.type = a.type;
        ta.x = a.tile.x;
        ta.y = a.tile.y;
        ta.hp = static_cast<uint8_t>(std::min<uint32_t>(a.hp, 255u));
        ta.holding = a.holding;
        ta.task_id = owner;
        ta.task_name = bot_trace_task_name(owner);
        ta.prev_task_name = bot_trace_task_name(prev);
        ta.retreat = retreating;
        look.ants.push_back(ta);

        if (prev != owner) {
            BotTraceTransition tr;
            tr.ant_id = a.id;
            tr.from_task = bot_trace_task_name(prev);
            tr.to_task = bot_trace_task_name(owner);
            tr.hp = ta.hp;
            tr.x = a.tile.x;
            tr.y = a.tile.y;
            look.transitions.push_back(tr);
        }
    }
    trace_prev_owner_.swap(next_owners);

    look.proposed.reserve(orders.intents().size());
    for (const Intent& in : orders.intents()) {
        BotTraceIntent ti;
        ti.type = in.command.type;
        ti.priority = static_cast<uint8_t>(in.priority);
        ti.ants = in.command.ants;
        ti.x = in.command.tile_x;
        ti.y = in.command.tile_y;
        ti.pickup = in.pickup;
        ti.follow_up = in.follow_up;
        ti.volley = in.volley;
        ti.chain = in.chain;
        ti.owner_task = !in.command.ants.empty() ? bot_trace_task_name(ledger_.owner(in.command.ants.front())) : "none";
        look.proposed.push_back(std::move(ti));
    }

    emit_bot_trace_look(*trace_, look);
}

}  // namespace ants::ai
