#pragma once

// The HUMAN-STYLE DEFENSIVE / UNPREDICTABLE bench bot (arena-only kind "human"; a TEST-ONLY bot, never in the registry): modeled quantitatively on real human match history from
// play.playants.org (Issue #65). Unlike predictable bot-vs-bot opponents or pure scripts that ignore economy, this opponent harvests competitively, immediately seals its own base, punishes
// lone/greedy attackers with grouped counter-attacks, preserves wounded units by healing, and applies seed-varied unpredictable fire-harass, bomber mining/breaching, and opportunistic
// thief-steal pressure:
//
//   1. Economy & Banking      StandardBot's HarvestTask + GateTask + PowerUpTask (carriers always bank immediately; idle special ants harvest between jobs).
//   2. Home-Hole Walling      Secures a Fire Ant early and seals all 3 east tiles of its own thief hole, renewing proactively and clearing hostile gate-ring fires only when safe.
//   3. Home Pack Counter      Any enemy ant intruding near the own hill or hole (Thief, Fire, Combat, Bomber) is focus-fired by 2-4 healthy ants (including Combatant / keeper) with
//                             tight 16-24 tick grouped re-orders, breaking off cleanly at the base leash (never trickle-feeding deep into enemy territory).
//   4. Unit Preservation      Wounded ants (<= heal_hp in danger, or <= 2 HP calmly) retreat to own hill to heal to >= 8 HP.
//   5. Fire-Harass & Bait     During deterministic seed-varied waves, sends a healthy Fire Ant to extinguish enemy thief-hole walls and/or light enemy gate-ring fires; immediately kites
//                             back toward home if outnumbered or hurt (baiting chasers and preserving the Fire Ant).
//   6. Disciplined Raids      Thieves raid open, unguarded enemy holes (score >= 25) and recheck en route, aborting immediately if the hole closes or a Fire keeper/guard arrives.
//   7. Bomber Play            Plants seed-varied defensive approach/home mines, defuses hostile bombs on own ground, and breaches bombed enemy holes when a Thief is ready.
//   8. Pack Skirmish          Outside enemy bases, 2+ healthy free ants opportunistically focus-fire overextended/wounded enemies with local strength advantage (>= 115%).
//
// Deterministic for a given seed (BotRng), non-uniform across seeds (archetype, opening order, harass windows, raid cooldown, mine budget, attack cadence, heal threshold). Every order
// passes through the real BotView, Orders, and BotController fairness limits.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <vector>

#include "ants_ai/bot.hpp"
#include "ants_ai/bot_view.hpp"
#include "ants_ai/defence.hpp"
#include "ants_ai/map_info.hpp"
#include "ants_ai/rng.hpp"
#include "ants_ai/standard_bot.hpp"
#include "ants_ai/standard_tasks.hpp"
#include "ants_ai/tactics.hpp"
#include "ants_ai/tasks.hpp"

namespace ants::ai::bench {

class HumanStyleBot final : public Bot {
public:
    enum class Style : uint8_t {
        FireHarass = 0,   // Aggressive fire-dosing & enemy gate ring fire-in + thief raids while keeping own hole sealed
        WallCounter = 1,  // Tight home defense, approach mines, pack counter-attacks, opportunistic steals
        RaiderPress = 2   // Double-thief + bomber breach/mines + wave fire-harass with strict raid abort discipline
    };
    static constexpr uint8_t kStyles = 3;

    struct Params {
        Style style{Style::FireHarass};
        uint64_t harass_start{900};
        uint64_t harass_on{700};
        uint64_t harass_off{380};
        uint64_t raid_cooldown{90};
        uint64_t attack_cadence{20};
        uint64_t renew_lead{180};
        uint8_t heal_hp{4};
        uint32_t home_mines{6};
        bool ring_first{false};
        bool opening_thief_first{false};
    };

    explicit HumanStyleBot(Level level = Level::Hard)
        : tactics_(make_tactics(level)),
          harvest_(StandardBot::kHarvest, harvest_params(level)),
          gate_(StandardBot::kGuard, gate_params(level)),
          powerups_(StandardBot::kPowerUps, tactics_) {}

    HumanStyleBot(Level level, Style forced_style)
        : forced_(true),
          forced_style_(forced_style),
          tactics_(make_tactics(level)),
          harvest_(StandardBot::kHarvest, harvest_params(level)),
          gate_(StandardBot::kGuard, gate_params(level)),
          powerups_(StandardBot::kPowerUps, tactics_) {}

    ~HumanStyleBot() override {
        if (std::getenv("BOT_DIAG") != nullptr) {
            std::fprintf(stderr,
                         "HUMAN seat=%u style=%s walls=%u harass_fire=%u raids=%u raid_aborts=%u counters=%u heals=%u mines=%u\n",
                         static_cast<unsigned>(seat_), style_name(params_.style), walls_ordered_, harass_fire_orders_, raids_ordered_,
                         raid_aborts_, counter_orders_, heals_ordered_, mines_ordered_);
        }
    }

    const char* kind() const noexcept override { return "human"; }

    static const char* style_name(Style s) noexcept {
        switch (s) {
            case Style::FireHarass: return "fire_harass";
            case Style::WallCounter: return "wall_counter";
            case Style::RaiderPress: return "raider_press";
        }
        return "fire_harass";
    }

    void start(const BotContext& context) override {
        seat_ = context.seat;
        profile_ = context.profile;
        map_ = context.map;
        rng_ = BotRng(mix64(context.rng_seed ^ 0x48554D414E5F4245ull ^ (static_cast<uint64_t>(seat_) * 0x9E3779B97F4A7C15ull)));
        init_params();
        configure_opening();

        ledger_.set_rank(StandardBot::kHarvest, 1);
        ledger_.set_rank(StandardBot::kGuard, 2);
        ledger_.set_rank(kMine, 3);
        ledger_.set_rank(kRaid, 3);
        ledger_.set_rank(kFireHarass, 4);
        ledger_.set_rank(kSkirmish, 4);
        ledger_.set_rank(kHomeWall, 5);
        ledger_.set_rank(StandardBot::kPowerUps, 5);
        ledger_.set_rank(kCounter, 6);
        ledger_.set_rank(kHeal, 7);
    }

    void on_command(const sim::Command& command, Fate fate, uint64_t tick) override {
        harvest_.on_command(command, fate, tick);
        gate_.on_command(command, fate, tick);
        powerups_.on_command(command, fate, tick);
        if (fate == Fate::Filtered && command.type == sim::CommandType::GroupSpecial && !command.ants.empty()) {
            const int64_t k = tile_key(sim::TileCoord{command.tile_x, command.tile_y});
            tile_black_[k] = tick + 240u;
        }
    }

    void think(const BotView& view, Orders& orders) override {
        const MapInfo* map = view.map() != nullptr ? view.map() : map_;
        if (map == nullptr || !view.has_grid()) return;
        now_ = view.tick();

        if (view.invite_from() < sim::MAX_PLAYERS && now_ >= deny_after_) {
            orders.deny(view.invite_from());
            deny_after_ = now_ + 100u;
        }

        ledger_.forget_missing(view.mine());
        tactics_.memory.update(view, *map);
        update_wall_memory(view, *map);
        prune_tables();

        TaskContext context{view, orders, ledger_, profile_, *map, seat_};
        victim_ = pick_victim(view, *map);

        step_heal(view, *map, orders);
        step_home_counter(view, *map, orders);
        step_home_walls(view, *map, orders);

        set_wants(view, *map);
        powerups_.step(context);

        step_raids(view, *map, orders);
        step_fire_harass(view, *map, orders);
        step_bomber(view, *map, orders);
        step_skirmish(view, *map, orders);

        gate_.step(context);
        harvest_.step(context);
    }

    // Telemetry getters for unit & benchmark tests
    Style style() const noexcept { return params_.style; }
    const Params& params() const noexcept { return params_; }
    uint32_t walls_ordered() const noexcept { return walls_ordered_; }
    uint32_t harass_fire_orders() const noexcept { return harass_fire_orders_; }
    uint32_t raids_ordered() const noexcept { return raids_ordered_; }
    uint32_t raid_aborts() const noexcept { return raid_aborts_; }
    uint32_t counter_orders() const noexcept { return counter_orders_; }
    uint32_t heals_ordered() const noexcept { return heals_ordered_; }
    uint32_t mines_ordered() const noexcept { return mines_ordered_; }
    uint32_t skirmish_orders() const noexcept { return skirmish_orders_; }

    static constexpr TaskId kMine = 40;
    static constexpr TaskId kRaid = 41;
    static constexpr TaskId kFireHarass = 42;
    static constexpr TaskId kSkirmish = 43;
    static constexpr TaskId kHomeWall = 44;
    static constexpr TaskId kCounter = 45;
    static constexpr TaskId kHeal = 46;

private:
    static constexpr int32_t kHomeCounterRadius = 9;
    static constexpr int32_t kHomeCounterLeash = 12;
    static constexpr uint8_t kRejoinHp = 8;
    static constexpr uint64_t kHealMaxTicks = 1200;

    static Tactics make_tactics(Level level) {
        Tactics t;
        t.plan = plan_for(level);
        t.plan.steals = true;
        t.plan.secure_side = true;
        t.plan.flower_sides = true;
        t.plan.flower_fire = true;
        t.plan.flower_recover = true;
        t.plan.flower_recall = true;
        t.plan.drop_retake = true;
        t.plan.drop_contest = true;
        t.plan.gate = true;
        t.plan.denial_order = true;
        t.plan.skip_hopeless = true;
        t.plan.bomb_detour = 2;
        return t;
    }

    static HarvestTask::Params harvest_params(Level level) {
        const StandardBot probe(plan_for(level));
        HarvestTask::Params p = probe.harvest().params();
        p.extra_types = static_cast<uint8_t>((1u << static_cast<unsigned>(sim::AntType::Fire)) |
                                             (1u << static_cast<unsigned>(sim::AntType::Bomber)) |
                                             (1u << static_cast<unsigned>(sim::AntType::Thief)) |
                                             (1u << static_cast<unsigned>(sim::AntType::Combat)));
        p.rescue = true;
        return p;
    }

    static GateTask::Params gate_params(Level level) {
        const LevelPlan plan = plan_for(level);
        GateTask::Params p;
        p.latency_ticks = plan.gate_latency;
        p.max_staged = plan.gate_max_staged;
        p.predictive = plan.gate_predictive;
        p.leaver_wait_ticks = plan.gate_leaver_ticks;
        p.unjam_ticks = plan.ramp_unjam ? plan.ramp_unjam_ticks : 0u;
        return p;
    }

    void init_params() {
        params_.style = forced_ ? forced_style_ : static_cast<Style>(rng_.below(kStyles));
        params_.harass_start = 650u + rng_.below(651u);             // 32.5s - 65s
        params_.harass_on = 650u + rng_.below(401u);                // 32.5s - 52.5s active wave
        params_.harass_off = 220u + rng_.below(261u);               // 11s - 24s lull/bait window
        params_.raid_cooldown = 60u + rng_.below(60u);              // 3.0s - 6.0s
        params_.attack_cadence = 20u + rng_.below(10u);             // 20-29t (human cadence without exhausting budget)
        params_.renew_lead = 140u + rng_.below(100u);               // 7s - 12s proactive renewal
        params_.heal_hp = static_cast<uint8_t>(4u + rng_.below(2u));  // 4 or 5 HP retreat threshold
        params_.ring_first = rng_.below(2u) == 0u;
        params_.opening_thief_first = rng_.below(2u) == 0u;

        switch (params_.style) {
            case Style::FireHarass:
                params_.harass_start = 550u + rng_.below(401u);
                params_.home_mines = 2u + rng_.below(4u);
                break;
            case Style::WallCounter:
                params_.harass_start = 950u + rng_.below(551u);
                params_.home_mines = 5u + rng_.below(7u);
                params_.opening_thief_first = false;
                break;
            case Style::RaiderPress:
                params_.harass_start = 700u + rng_.below(451u);
                params_.home_mines = 3u + rng_.below(5u);
                params_.opening_thief_first = true;
                break;
        }
    }

    void configure_opening() {
        if (params_.opening_thief_first) {
            tactics_.plan.opening_order = {sim::AntType::Thief, sim::AntType::Fire, sim::AntType::Bomber, sim::AntType::Combat, sim::AntType::Swimmer};
        } else {
            tactics_.plan.opening_order = {sim::AntType::Fire, sim::AntType::Bomber, sim::AntType::Thief, sim::AntType::Combat, sim::AntType::Swimmer};
        }
    }

    static int64_t tile_key(sim::TileCoord t) noexcept { return static_cast<int64_t>(t.y) * 4096 + t.x; }

    static const AntView* find_ant(const std::vector<AntView>& ants, uint32_t id) noexcept {
        const auto it = std::lower_bound(ants.begin(), ants.end(), id, [](const AntView& a, uint32_t want) { return a.id < want; });
        return it != ants.end() && it->id == id ? &*it : nullptr;
    }

    static bool carries(const AntView& a) noexcept { return a.holding || a.carried_points > 0; }

    bool is_enemy(const BotView& v, const AntView& e) const noexcept {
        return e.team != seat_ && !(v.ally() < sim::MAX_PLAYERS && e.team == v.ally());
    }

    static bool tile_occupied(const BotView& v, sim::TileCoord t) noexcept {
        for (const AntView& a : v.mine()) {
            if (a.tile == t) return true;
        }
        for (const AntView& a : v.others()) {
            if (a.tile == t) return true;
        }
        return v.dying_at(t);
    }

    static bool special_ok(const BotView& v, uint32_t ant, sim::TileCoord t) {
        sim::Command probe;
        probe.type = sim::CommandType::GroupSpecial;
        probe.tile_x = static_cast<int16_t>(t.x);
        probe.tile_y = static_cast<int16_t>(t.y);
        probe.ants = {ant};
        return v.predict_ack(probe) != 0;
    }

    bool reaches(const MapInfo& map, sim::TileCoord from, sim::TileCoord to) const noexcept {
        const int32_t mine = map.ant_component(seat_, from);
        if (mine < 0) return false;
        for (int32_t dy = -1; dy <= 1; ++dy) {
            for (int32_t dx = -1; dx <= 1; ++dx) {
                if (map.component(seat_, sim::TileCoord{to.x + dx, to.y + dy}) == mine) return true;
            }
        }
        return false;
    }

    bool free_tile_near(const BotView& view, sim::TileCoord want, int32_t reach, sim::TileCoord& out) const {
        const sim::Grid& grid = view.grid();
        int32_t best = 1 << 20;
        for (int32_t dy = -reach; dy <= reach; ++dy) {
            for (int32_t dx = -reach; dx <= reach; ++dx) {
                const sim::TileCoord t{want.x + dx, want.y + dy};
                if (!grid.in_bounds(t) || !MapInfo::walkable(grid, seat_, t, view.walk_context())) continue;
                if (grid.has_bomb_at(t) || grid.has_fire_at(t) || view.powerup_at(t) != nullptr || tile_occupied(view, t)) continue;
                const int32_t d = std::max(std::abs(dx), std::abs(dy));
                if (d < best) {
                    best = d;
                    out = t;
                }
            }
        }
        return best < (1 << 20);
    }

    bool in_harass_wave() const noexcept {
        if (now_ < params_.harass_start) return false;
        const uint64_t cycle = params_.harass_on + params_.harass_off;
        if (cycle == 0) return true;
        return ((now_ - params_.harass_start) % cycle) < params_.harass_on;
    }

    int pick_victim(const BotView& view, const MapInfo& map) const noexcept {
        int victim = -1;
        int32_t best = -1;
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            const TeamRow& row = view.rows()[t];
            if (t == seat_ || !row.present || row.dropped || row.ally == seat_ || !map.hill(t).present) continue;
            if (row.score > best) {
                best = row.score;
                victim = static_cast<int>(t);
            }
        }
        return victim;
    }

    void update_wall_memory(const BotView& view, const MapInfo& map) {
        const HillInfo& own = map.hill(seat_);
        if (!own.present) return;
        const sim::Grid& grid = view.grid();
        for (const sim::TileCoord& t : east_tiles(own)) {
            const int64_t k = tile_key(t);
            if (grid.in_bounds(t) && grid.has_fire_at(t)) {
                if (wall_lit_at_.count(k) == 0) wall_lit_at_[k] = now_;
            } else {
                wall_lit_at_.erase(k);
            }
        }
    }

    void prune_tables() {
        for (auto it = tile_black_.begin(); it != tile_black_.end();) {
            it = it->second <= now_ ? tile_black_.erase(it) : std::next(it);
        }
        for (auto it = hill_raid_black_.begin(); it != hill_raid_black_.end();) {
            it = it->second <= now_ ? hill_raid_black_.erase(it) : std::next(it);
        }
    }

    // ---- Power-up wants (empirical human mix: Fire + Bomber + Thief + Combat) ----
    void set_wants(const BotView& view, const MapInfo& map) {
        tactics_.wants.fill(0);
        const size_t i_fire = static_cast<size_t>(sim::AntType::Fire);
        const size_t i_bomber = static_cast<size_t>(sim::AntType::Bomber);
        const size_t i_thief = static_cast<size_t>(sim::AntType::Thief);
        const size_t i_combat = static_cast<size_t>(sim::AntType::Combat);

        bool thief_exists = false;
        for (const PowerUpView& p : view.powerups()) {
            if (p.kind == sim::AntType::Thief) thief_exists = true;
        }
        for (const AntView& e : view.others()) {
            if (is_enemy(view, e) && e.type == sim::AntType::Thief) thief_exists = true;
        }
        for (const AntView& a : view.mine()) {
            if (a.type == sim::AntType::Thief) thief_exists = true;
        }

        const bool want_two_fires = (params_.style == Style::FireHarass) || (now_ >= params_.harass_start);
        tactics_.wants[i_fire] = want_two_fires ? 2u : 1u;
        tactics_.wants[i_bomber] = 1u;
        if (thief_exists) {
            tactics_.wants[i_thief] = (params_.style == Style::RaiderPress) ? 2u : 1u;
        }
        // Take Combatant if available on the map (1 normally, 2 if attacked or in midgame)
        tactics_.wants[i_combat] = (now_ >= 1200u || had_combat_) ? 2u : 1u;
        (void)map;
    }

    // ---- 1. Unit Preservation / Heal ----
    void step_heal(const BotView& view, const MapInfo& map, Orders& orders) {
        const HillInfo& own = map.hill(seat_);
        if (!own.present || !view.hill_enterable()) {
            for (const auto& h : healing_) ledger_.release(h.first, kHeal);
            healing_.clear();
            return;
        }
        // Track hits to know who took damage recently
        for (const Hit& h : tactics_.memory.hits()) {
            if (h.hp_now > 0) recent_hit_[h.ant] = now_;
        }
        // Check ants already healing
        for (auto it = healing_.begin(); it != healing_.end();) {
            const AntView* a = find_ant(view.mine(), it->first);
            if (a == nullptr || a->hp >= kRejoinHp || now_ >= it->second + kHealMaxTicks) {
                if (a != nullptr) ledger_.release(a->id, kHeal);
                it = healing_.erase(it);
                continue;
            }
            if (a->idle() && a->takes_orders() && a->tile.chebyshev_dist(own.entrance) > 1 &&
                now_ >= heal_ordered_[a->id] + 50u && reaches(map, a->tile, own.queue)) {
                orders.move({a->id}, own.entrance, Priority::Urgent);
                heal_ordered_[a->id] = now_;
                ++heals_ordered_;
            }
            ++it;
        }
        // Pull newly wounded ants back home
        for (const AntView& a : view.mine()) {
            if (healing_.count(a.id) != 0 || carries(a) || !a.takes_orders() || a.state == sim::UnitState::Stunned) continue;
            if (a.hp >= sim::AntUnit::MAX_HP || a.tile.chebyshev_dist(own.entrance) <= 1) continue;
            if (a.type == sim::AntType::Thief && a.state == sim::UnitState::Infiltrating) continue;
            bool danger = false;
            for (const AntView& e : view.others()) {
                if (is_enemy(view, e) && !carries(e) && e.tile.chebyshev_dist(a.tile) <= 7) {
                    danger = true;
                    break;
                }
            }
            const auto rh = recent_hit_.find(a.id);
            const bool struck_recently = rh != recent_hit_.end() && now_ <= rh->second + 160u;
            const bool calm_topup = a.hp <= 3u && a.tile.chebyshev_dist(own.entrance) <= 14;
            const bool want_heal = ((a.hp <= params_.heal_hp) && (danger || struck_recently)) || calm_topup;
            if (!want_heal || !reaches(map, a.tile, own.queue)) continue;
            if (!ledger_.take(a.id, kHeal)) continue;
            healing_[a.id] = now_;
            orders.move({a.id}, own.entrance, Priority::Urgent);
            heal_ordered_[a.id] = now_;
            ++heals_ordered_;
        }
    }

    // ---- 2. Home-Defense Pack Counter (grouped multi-ant focus-fire on intruders) ----
    void step_home_counter(const BotView& view, const MapInfo& map, Orders& orders) {
        const HillInfo& own = map.hill(seat_);
        if (!own.present || view.mine().size() <= 2u) {
            release_task(kCounter);
            counter_target_ = 0;
            return;
        }
        const sim::TileCoord hole_mid = east_tiles(own)[1];
        const sim::Grid& grid = view.grid();

        // Check if current target is still valid and inside base leash
        const AntView* target = counter_target_ != 0 ? find_ant(view.others(), counter_target_) : nullptr;
        if (target != nullptr) {
            const int32_t d_hill = std::min(target->tile.chebyshev_dist(own.entrance), target->tile.chebyshev_dist(hole_mid));
            const bool on_fire = grid.in_bounds(target->tile) && grid.has_fire_at(target->tile);
            if (!is_enemy(view, *target) || d_hill > kHomeCounterLeash || !attackable(view, *target, on_fire)) {
                target = nullptr;
                counter_target_ = 0;
            }
        }

        // Pick highest-priority intruder in base: Fire Ant dosing/ringing > Thief at hole > Combatant/Bomber > anyone hitting us at home
        if (target == nullptr) {
            int32_t best_prio = -1;
            for (const AntView& e : view.others()) {
                if (!is_enemy(view, e)) continue;
                const int32_t d_hill = std::min(e.tile.chebyshev_dist(own.entrance), e.tile.chebyshev_dist(hole_mid));
                if (d_hill > kHomeCounterRadius) continue;
                const bool on_fire = grid.in_bounds(e.tile) && grid.has_fire_at(e.tile);
                bool have_fire = false;
                for (const AntView& m : view.mine()) {
                    if (m.type == sim::AntType::Fire && m.hp >= 4 && !carries(m)) have_fire = true;
                }
                if (!attackable(view, e, on_fire && have_fire)) continue;
                if (carries(e) && e.type != sim::AntType::Thief) continue;

                int32_t prio = 50 - d_hill * 3 + (10 - static_cast<int32_t>(std::min<uint8_t>(e.hp, 10u))) * 4;
                if (e.type == sim::AntType::Fire) prio += 60;
                else if (e.type == sim::AntType::Thief) prio += 55;
                else if (e.type == sim::AntType::Combat) prio += 45;
                else if (e.type == sim::AntType::Bomber) prio += 40;
                if (e.state == sim::UnitState::ExtinguishingFire || e.state == sim::UnitState::PlacingFire || e.state == sim::UnitState::Attacking) {
                    prio += 35;
                }
                if (prio > best_prio) {
                    best_prio = prio;
                    target = &e;
                }
            }
            if (target != nullptr) counter_target_ = target->id;
        }

        if (target == nullptr) {
            release_task(kCounter);
            return;
        }

        had_combat_ = true;
        const bool target_on_fire = grid.in_bounds(target->tile) && grid.has_fire_at(target->tile);
        // Count local enemy strength to size our counter pack (2 to 4 ants, never feeding into hopeless odds)
        const Strength theirs = enemy_strength(view, target->tile, 5, 0, 5);
        const size_t want_ants = std::min<size_t>(4u, std::max<size_t>(2u, static_cast<size_t>(theirs.n) + 1u));

        // Gather candidates: Combatant first, Fire Ant (especially if target is on fire or Fire Ant intruder), then nearest free ants
        // Keep the wall keeper on sealing an open hole unless the intruder is right at the hole/ring or on fire!
        const bool hole_open_now = !own_hole_sealed(view, map);
        const bool target_at_hole = target->tile.chebyshev_dist(hole_mid) <= 4;
        std::vector<const AntView*> cands;
        for (const AntView& m : view.mine()) {
            if (carries(m) || m.hp < 5 || !m.takes_orders() || m.state == sim::UnitState::Stunned) continue;
            if (target_on_fire && m.type != sim::AntType::Fire) continue;
            if (m.id == keeper_ && hole_open_now && !target_at_hole && !target_on_fire) continue;
            if (view.powerup_at(m.tile) != nullptr) continue;
            const TaskId owner = ledger_.owner(m.id);
            if (owner != kNoTask && owner != kCounter && ledger_.rank(owner) >= ledger_.rank(kCounter)) continue;
            if (m.tile.chebyshev_dist(target->tile) > 12 || !reaches(map, m.tile, target->tile)) continue;
            cands.push_back(&m);
        }
        std::stable_sort(cands.begin(), cands.end(), [&](const AntView* x, const AntView* y) {
            const int rx = (x->type == sim::AntType::Combat ? 3 : (x->type == sim::AntType::Fire && target->type == sim::AntType::Fire ? 2 : 0));
            const int ry = (y->type == sim::AntType::Combat ? 3 : (y->type == sim::AntType::Fire && target->type == sim::AntType::Fire ? 2 : 0));
            if (rx != ry) return rx > ry;
            return x->tile.chebyshev_dist(target->tile) < y->tile.chebyshev_dist(target->tile);
        });
        if (cands.size() > want_ants) cands.resize(want_ants);

        // Preserve units: require at least 65% local strength against non-Thief/non-dosing groups
        Strength ours;
        for (const AntView* a : cands) ours.add(a->hp, blow_damage(a->type));
        if (ours.n == 0 || (ours.value() * 100u < theirs.value() * 65u && target->type != sim::AntType::Thief)) {
            release_task(kCounter);
            counter_target_ = 0;
            return;
        }

        // Release stale members no longer selected
        std::set<uint32_t> keep;
        for (const AntView* a : cands) keep.insert(a->id);
        for (const uint32_t id : ledger_.ants_of(kCounter)) {
            if (keep.count(id) == 0) ledger_.release(id, kCounter);
        }

        std::vector<uint32_t> strikers;
        for (const AntView* a : cands) {
            if (ledger_.owner(a->id) != kCounter && !ledger_.take(a->id, kCounter)) continue;
            const auto last = atk_ordered_.find(a->id);
            const bool idle_due = a->idle() && (last == atk_ordered_.end() || now_ >= last->second + 14u);
            const bool chase_due = a->state == sim::UnitState::Walking && (last == atk_ordered_.end() || now_ >= last->second + params_.attack_cadence + 16u);
            if (idle_due || chase_due) strikers.push_back(a->id);
        }
        if (!strikers.empty()) {
            orders.attack(strikers, target->tile, Priority::Urgent);
            ++counter_orders_;
            for (const uint32_t id : strikers) atk_ordered_[id] = now_;
        }
    }

    // ---- 3. Defensive Home-Hole Walling & Safe Ring Extinguishing ----
    void step_home_walls(const BotView& view, const MapInfo& map, Orders& orders) {
        const HillInfo& own = map.hill(seat_);
        if (!own.present) return;
        const sim::Grid& grid = view.grid();

        // Pick or validate keeper Fire Ant
        const AntView* keeper = keeper_ != 0 ? find_ant(view.mine(), keeper_) : nullptr;
        if (keeper == nullptr || keeper->type != sim::AntType::Fire || keeper->hp < 3) {
            if (keeper_ != 0) ledger_.release(keeper_, kHomeWall);
            keeper_ = 0;
            for (const AntView& a : view.mine()) {
                if (a.type == sim::AntType::Fire && a.hp >= 3) {
                    keeper_ = a.id;
                    keeper = &a;
                    break;
                }
            }
        }
        if (keeper == nullptr) return;
        if (ledger_.owner(keeper_) == kCounter || ledger_.owner(keeper_) == kHeal) return;

        // Never light or extinguish if an enemy stands right next to the tile (avoids passive free hits!)
        const auto enemy_adjacent = [&](sim::TileCoord tile) {
            for (const AntView& e : view.others()) {
                if (is_enemy(view, e) && !carries(e) && e.tile.chebyshev_dist(tile) <= 2) return true;
            }
            return false;
        };

        // Check enemy fire on own gate ring first (if safe to extinguish)
        sim::TileCoord work_tile{-1, -1};
        bool found_work = false;
        for (const sim::TileCoord& r : SabotageTask::ring_of(own)) {
            if (!grid.in_bounds(r) || !grid.has_fire_at(r) || enemy_adjacent(r)) continue;
            if (tile_black_.count(tile_key(r)) != 0 || tile_occupied(view, r)) continue;
            if (!reaches(map, keeper->tile, r)) continue;
            work_tile = r;
            found_work = true;
            break;
        }

        // Next, check open east hole tiles (immediate sealing!)
        const std::array<sim::TileCoord, 3> hole = east_tiles(own);
        if (!found_work) {
            int32_t best_d = 1 << 20;
            for (const sim::TileCoord& t : hole) {
                if (!grid.in_bounds(t) || classify_tile(grid, t) != EastTile::Open) continue;
                if (enemy_adjacent(t) || tile_black_.count(tile_key(t)) != 0 || tile_occupied(view, t)) continue;
                if (!reaches(map, keeper->tile, t)) continue;
                const int32_t d = keeper->tile.chebyshev_dist(t);
                if (d < best_d) {
                    best_d = d;
                    work_tile = t;
                    found_work = true;
                }
            }
        }

        // Next, proactive renewal before burnout when no enemy Thief is near the hole
        if (!found_work && view.ticks_left() > sim::LIFETIME_180S_TICKS) {
            bool thief_close = false;
            for (const AntView& e : view.others()) {
                if (is_enemy(view, e) && e.type == sim::AntType::Thief && e.tile.chebyshev_dist(own.raid) <= 20) thief_close = true;
            }
            if (!thief_close) {
                for (const sim::TileCoord& t : hole) {
                    if (!grid.in_bounds(t) || !grid.has_fire_at(t) || enemy_adjacent(t)) continue;
                    const auto it = wall_lit_at_.find(tile_key(t));
                    if (it == wall_lit_at_.end()) continue;
                    if (now_ + params_.renew_lead >= it->second + sim::LIFETIME_180S_TICKS && !tile_occupied(view, t)) {
                        work_tile = t;
                        found_work = true;
                        break;
                    }
                }
            }
        }

        if (!found_work) {
            if (ledger_.owner(keeper_) == kHomeWall) ledger_.release(keeper_, kHomeWall);
            return;
        }

        if (carries(*keeper) || !keeper->takes_orders() || keeper->state == sim::UnitState::Stunned) return;
        if (ledger_.owner(keeper_) != kHomeWall && !ledger_.take(keeper_, kHomeWall)) return;
        if (!keeper->idle() || now_ < special_ordered_[keeper_] + 30u) return;

        if (keeper->tile == work_tile) {
            sim::TileCoord aside;
            if (free_tile_near(view, work_tile, 2, aside)) {
                orders.move({keeper_}, aside, Priority::Normal);
                special_ordered_[keeper_] = now_;
            }
            return;
        }
        if (!special_ok(view, keeper_, work_tile)) {
            tile_black_[tile_key(work_tile)] = now_ + 60u;
            return;
        }
        orders.special(keeper_, work_tile, Priority::Urgent);
        special_ordered_[keeper_] = now_;
        ++walls_ordered_;
    }

    // ---- 4. Disciplined Opportunistic Thief Raids + Immediate Raid Abort ----
    bool enemy_hole_guarded(const BotView& view, const HillInfo& hill, uint8_t team) const noexcept {
        const std::array<sim::TileCoord, 3> hole = east_tiles(hill);
        for (const AntView& e : view.others()) {
            if (e.team != team || carries(e)) continue;
            if (e.type == sim::AntType::Fire || e.type == sim::AntType::Combat) {
                for (const sim::TileCoord& t : hole) {
                    if (e.tile.chebyshev_dist(t) <= 2) return true;
                }
            }
        }
        return false;
    }

    bool enemy_hole_open(const BotView& view, const HillInfo& hill) const noexcept {
        const sim::Grid& grid = view.grid();
        for (const sim::TileCoord& e : east_tiles(hill)) {
            const EastTile k = classify_tile(grid, e);
            if ((k == EastTile::Open || k == EastTile::Bare) && !tile_occupied(view, e)) return true;
        }
        return false;
    }

    static sim::TileCoord raid_click_tile(const BotView& view, const HillInfo& hill) noexcept {
        for (const sim::TileCoord& t : {hill.entrance, sim::TileCoord{hill.origin.x + 2, hill.origin.y + 1},
                                        sim::TileCoord{hill.origin.x + 1, hill.origin.y + 2}, sim::TileCoord{hill.origin.x + 2, hill.origin.y + 2},
                                        hill.origin, sim::TileCoord{hill.origin.x + 3, hill.origin.y + 3}}) {
            if (!tile_occupied(view, t)) return t;
        }
        return sim::TileCoord{-1, -1};
    }

    void step_raids(const BotView& view, const MapInfo& map, Orders& orders) {
        const HillInfo& own = map.hill(seat_);
        if (view.ticks_left() < 600u) {
            release_task(kRaid);
            return;
        }
        for (const AntView& a : view.mine()) {
            if (a.type != sim::AntType::Thief) continue;
            const TaskId owner = ledger_.owner(a.id);

            // Finished stealing -> release to bank immediately
            if (carries(a)) {
                if (owner == kRaid) ledger_.release(a.id, kRaid);
                raid_target_.erase(a.id);
                continue;
            }
            if (a.state == sim::UnitState::Infiltrating) continue;

            // En-route recheck: abort immediately if target hole closed or keeper/guard arrived!
            if (owner == kRaid && raid_target_.count(a.id) != 0) {
                const uint8_t tgt = raid_target_[a.id];
                const HillInfo& thill = map.hill(tgt);
                const bool committed = thill.present && a.tile.chebyshev_dist(thill.raid) <= 2;
                const bool bad_hole = !thill.present || !enemy_hole_open(view, thill) || enemy_hole_guarded(view, thill, tgt) || view.rows()[tgt].score < 20;
                if (!committed && bad_hole && a.takes_orders()) {
                    // Pull back toward own hill (or nearest safe tile) so we don't feed the Thief!
                    if (own.present && reaches(map, a.tile, own.queue)) {
                        sim::TileCoord back;
                        if (free_tile_near(view, own.queue, 3, back)) orders.move({a.id}, back, Priority::Urgent);
                    }
                    ledger_.release(a.id, kRaid);
                    hill_raid_black_[tgt] = now_ + 180u;
                    raid_target_.erase(a.id);
                    ++raid_aborts_;
                    continue;
                }
            }

            if (!a.idle() || !a.takes_orders() || a.hp < 5) continue;
            if (owner != kNoTask && owner != StandardBot::kHarvest && owner != kRaid) continue;
            const auto last = raid_ordered_.find(a.id);
            if (last != raid_ordered_.end() && now_ < last->second + params_.raid_cooldown) continue;

            // Find best open, unguarded enemy hill
            int best_team = -1;
            int32_t best_score = 24;
            for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
                const TeamRow& row = view.rows()[t];
                if (t == seat_ || !row.present || row.dropped || row.ally == seat_ || row.score <= best_score) continue;
                if (hill_raid_black_.count(t) != 0) continue;
                const HillInfo& hill = map.hill(t);
                if (!hill.present || !enemy_hole_open(view, hill) || enemy_hole_guarded(view, hill, t)) continue;
                if (!reaches(map, a.tile, hill.raid)) continue;
                best_team = static_cast<int>(t);
                best_score = row.score;
            }
            if (best_team < 0) {
                // If our harass Fire Ant is actively dosing the victim's hole, stage our Thief nearby (like real humans!) so we raid the instant a wall drops
                if (harass_fire_ != 0 && victim_ >= 0 && view.rows()[static_cast<size_t>(victim_)].score >= 30) {
                    const HillInfo& foe = map.hill(static_cast<uint8_t>(victim_));
                    const AntView* hf = find_ant(view.mine(), harass_fire_);
                    if (foe.present && hf != nullptr && hf->tile.chebyshev_dist(foe.raid) <= 8) {
                        const sim::TileCoord hole_mid = east_tiles(foe)[1];
                        sim::TileCoord stage;
                        if (free_tile_near(view, sim::TileCoord{hole_mid.x + 5, hole_mid.y}, 2, stage) &&
                            a.tile.chebyshev_dist(stage) > 3 && reaches(map, a.tile, stage)) {
                            if (owner == kRaid || ledger_.take(a.id, kRaid)) {
                                orders.move({a.id}, stage, Priority::Normal);
                                raid_ordered_[a.id] = now_;
                                continue;
                            }
                        }
                    }
                }
                if (owner == kRaid) ledger_.release(a.id, kRaid);
                continue;
            }
            const HillInfo& thill = map.hill(static_cast<uint8_t>(best_team));
            const sim::TileCoord click = raid_click_tile(view, thill);
            if (click.x < 0) continue;
            if (owner != kRaid && !ledger_.take(a.id, kRaid)) continue;
            orders.special(a.id, click, Priority::Urgent);
            raid_ordered_[a.id] = now_;
            raid_target_[a.id] = static_cast<uint8_t>(best_team);
            ++raids_ordered_;
        }
    }

    // ---- 5. Unpredictable Fire-Harass & Bait Pressure at Enemy Base ----
    bool own_hole_sealed_fresh(const BotView& view, const MapInfo& map, uint64_t min_life_ticks) const noexcept {
        const HillInfo& own = map.hill(seat_);
        if (!own.present) return true;
        const sim::Grid& grid = view.grid();
        for (const sim::TileCoord& t : east_tiles(own)) {
            if (classify_tile(grid, t) == EastTile::Open) return false;
            if (grid.has_fire_at(t) && view.ticks_left() > sim::LIFETIME_180S_TICKS) {
                const auto it = wall_lit_at_.find(tile_key(t));
                if (it != wall_lit_at_.end() && now_ + min_life_ticks >= it->second + sim::LIFETIME_180S_TICKS) return false;
            }
        }
        return true;
    }

    bool own_hole_sealed(const BotView& view, const MapInfo& map) const noexcept {
        return own_hole_sealed_fresh(view, map, 0u);
    }

    void step_fire_harass(const BotView& view, const MapInfo& map, Orders& orders) {
        if (victim_ < 0 || !in_harass_wave() || view.ticks_left() < 600u) {
            release_task(kFireHarass);
            harass_fire_ = 0;
            return;
        }
        const HillInfo& own = map.hill(seat_);
        const HillInfo& foe = map.hill(static_cast<uint8_t>(victim_));
        if (!foe.present) return;

        // Validate or pick a harass Fire Ant: prefer a 2nd Fire Ant; allow keeper ONLY when own hole is sealed and no enemy Thief is near home
        const AntView* f = harass_fire_ != 0 ? find_ant(view.mine(), harass_fire_) : nullptr;
        if (f != nullptr && (f->type != sim::AntType::Fire || f->hp <= 5 || carries(*f) || ledger_.owner(f->id) != kFireHarass)) {
            if (ledger_.owner(harass_fire_) == kFireHarass) ledger_.release(harass_fire_, kFireHarass);
            harass_fire_ = 0;
            f = nullptr;
        }
        bool thief_near_home = false;
        if (own.present) {
            for (const AntView& e : view.others()) {
                if (is_enemy(view, e) && e.type == sim::AntType::Thief && e.tile.chebyshev_dist(own.raid) <= 14) thief_near_home = true;
            }
        }
        // Real human players (e.g. dAwGy, SaLtY, Gory) use even their first Fire Ant to dose/fire-ring the enemy once own hole is freshly sealed and safe!
        const bool keeper_free_to_harass = own_hole_sealed_fresh(view, map, 900u) && !thief_near_home &&
                                           (params_.style != Style::WallCounter || now_ >= params_.harass_start + 300u);
        if (f != nullptr && f->id == keeper_ && !keeper_free_to_harass) {
            ledger_.release(f->id, kFireHarass);
            harass_fire_ = 0;
            f = nullptr;
        }
        if (f == nullptr) {
            // Prefer non-keeper Fire Ant first
            for (const AntView& a : view.mine()) {
                if (a.type != sim::AntType::Fire || a.id == keeper_ || a.hp < 7 || carries(a) || !a.takes_orders()) continue;
                const TaskId owner = ledger_.owner(a.id);
                if (owner != kNoTask && ledger_.rank(owner) >= ledger_.rank(kFireHarass)) continue;
                if (ledger_.take(a.id, kFireHarass)) {
                    harass_fire_ = a.id;
                    f = &a;
                    break;
                }
            }
            if (f == nullptr && keeper_free_to_harass && keeper_ != 0) {
                const AntView* k = find_ant(view.mine(), keeper_);
                if (k != nullptr && k->hp >= 7 && !carries(*k) && k->takes_orders()) {
                    const TaskId owner = ledger_.owner(k->id);
                    if (owner == kNoTask || ledger_.rank(owner) < ledger_.rank(kFireHarass)) {
                        if (ledger_.take(k->id, kFireHarass)) {
                            harass_fire_ = k->id;
                            f = k;
                        }
                    }
                }
            }
        }
        if (f == nullptr) return;

        // Bait & preservation: if outnumbered (2+ non-carrying enemies within 4 tiles), kite back toward home!
        size_t threats = 0;
        const AntView* close_foe = nullptr;
        for (const AntView& e : view.others()) {
            if (!is_enemy(view, e) || carries(e)) continue;
            const int32_t d = e.tile.chebyshev_dist(f->tile);
            if (d <= 4) {
                ++threats;
                if (close_foe == nullptr || d < close_foe->tile.chebyshev_dist(f->tile)) close_foe = &e;
            }
        }
        if (threats >= 2u && f->takes_orders() && now_ >= special_ordered_[f->id] + 24u) {
            if (own.present) {
                sim::TileCoord retreat;
                const sim::TileCoord mid{(f->tile.x + own.queue.x) / 2, (f->tile.y + own.queue.y) / 2};
                if (free_tile_near(view, mid, 3, retreat) && reaches(map, f->tile, retreat)) {
                    orders.move({f->id}, retreat, Priority::Urgent);
                    special_ordered_[f->id] = now_;
                    return;
                }
            }
        }
        // 1v1 adjacent enemy striking or blocking us: punch back!
        if (threats == 1u && close_foe != nullptr && close_foe->tile.chebyshev_dist(f->tile) <= 2 &&
            attackable(view, *close_foe, true) && f->idle() && now_ >= atk_ordered_[f->id] + params_.attack_cadence) {
            orders.attack({f->id}, close_foe->tile, Priority::Urgent);
            atk_ordered_[f->id] = now_;
            return;
        }

        if (!f->idle() || now_ < special_ordered_[f->id] + 32u) return;

        const sim::Grid& grid = view.grid();
        // Decide target: alternate between dosing enemy thief-hole walls and firing enemy gate ring!
        const bool have_thief = std::any_of(view.mine().begin(), view.mine().end(), [](const AntView& a) { return a.type == sim::AntType::Thief; });
        const bool prefer_ring = params_.ring_first || !have_thief || (((now_ / 900u) % 2u) == 1u);

        const auto try_dose_hole = [&]() -> bool {
            for (const sim::TileCoord& t : east_tiles(foe)) {
                if (!grid.in_bounds(t) || !grid.has_fire_at(t) || tile_occupied(view, t)) continue;
                if (tile_black_.count(tile_key(t)) != 0 || !reaches(map, f->tile, t)) continue;
                if (!special_ok(view, f->id, t)) continue;
                orders.special(f->id, t, Priority::Normal);
                special_ordered_[f->id] = now_;
                ++harass_fire_orders_;
                return true;
            }
            return false;
        };

        const auto try_fire_ring = [&]() -> bool {
            const auto ring = SabotageTask::ring_of(foe);
            sim::TileCoord best_t{-1, -1};
            int32_t best_d = 1 << 20;
            for (const sim::TileCoord& t : ring) {
                if (!grid.in_bounds(t) || classify_tile(grid, t) != EastTile::Open) continue;
                if (view.powerup_at(t) != nullptr || tile_occupied(view, t) || tile_black_.count(tile_key(t)) != 0) continue;
                if (!reaches(map, f->tile, t)) continue;
                const int32_t d = f->tile.chebyshev_dist(t);
                if (d < best_d) {
                    best_d = d;
                    best_t = t;
                }
            }
            if (best_t.x < 0 || !special_ok(view, f->id, best_t)) return false;
            orders.special(f->id, best_t, Priority::Normal);
            special_ordered_[f->id] = now_;
            ++harass_fire_orders_;
            return true;
        };

        if (prefer_ring) {
            if (try_fire_ring() || try_dose_hole()) return;
        } else {
            if (try_dose_hole() || try_fire_ring()) return;
        }
    }

    // ---- 6. Bomber: Defuse Own-Ground Bombs, Breach Enemy Hole, Plant Defensive Approach Mines ----
    void step_bomber(const BotView& view, const MapInfo& map, Orders& orders) {
        const HillInfo& own = map.hill(seat_);
        if (!own.present) return;
        const sim::Grid& grid = view.grid();

        const AntView* bomber = nullptr;
        for (const AntView& a : view.mine()) {
            if (a.type == sim::AntType::Bomber && a.hp >= 5 && !carries(a) && a.takes_orders()) {
                const TaskId owner = ledger_.owner(a.id);
                if (owner == kNoTask || owner == StandardBot::kHarvest || owner == kMine) {
                    bomber = &a;
                    break;
                }
            }
        }
        if (bomber == nullptr) {
            release_task(kMine);
            return;
        }
        if (!bomber->idle() || now_ < special_ordered_[bomber->id] + 40u) return;

        // 6a. Defuse hostile bombs within 10 tiles of own hill
        for (const BombView& b : view.bombs()) {
            if (b.owner == seat_ || (view.ally() < sim::MAX_PLAYERS && b.owner == view.ally())) continue;
            if (b.tile.chebyshev_dist(own.origin) > 10 || tile_occupied(view, b.tile) || tile_black_.count(tile_key(b.tile)) != 0) continue;
            if (!reaches(map, bomber->tile, b.tile) || !special_ok(view, bomber->id, b.tile)) continue;
            if (ledger_.owner(bomber->id) != kMine && !ledger_.take(bomber->id, kMine)) return;
            orders.special(bomber->id, b.tile, Priority::Normal);
            special_ordered_[bomber->id] = now_;
            return;
        }

        // 6b. Breach enemy bombed thief hole if we have a Thief
        const bool have_thief = std::any_of(view.mine().begin(), view.mine().end(), [](const AntView& a) { return a.type == sim::AntType::Thief; });
        if (have_thief && victim_ >= 0 && view.rows()[static_cast<size_t>(victim_)].score >= 30) {
            const HillInfo& foe = map.hill(static_cast<uint8_t>(victim_));
            if (foe.present) {
                for (const sim::TileCoord& e : east_tiles(foe)) {
                    if (!grid.in_bounds(e) || !grid.has_bomb_at(e) || tile_occupied(view, e)) continue;
                    if (tile_black_.count(tile_key(e)) != 0 || !reaches(map, bomber->tile, e)) continue;
                    if (!special_ok(view, bomber->id, e)) continue;
                    if (ledger_.owner(bomber->id) != kMine && !ledger_.take(bomber->id, kMine)) return;
                    orders.special(bomber->id, e, Priority::Normal);
                    special_ordered_[bomber->id] = now_;
                    return;
                }
            }
        }

        // 6c. Plant defensive approach mines between own hill and map center (up to params_.home_mines)
        uint32_t own_mines = 0;
        for (const BombView& b : view.bombs()) {
            if (b.owner == seat_) ++own_mines;
        }
        if (own_mines >= params_.home_mines || now_ < 280u || view.ticks_left() < 600u) {
            if (ledger_.owner(bomber->id) == kMine) ledger_.release(bomber->id, kMine);
            return;
        }

        const sim::TileCoord center{static_cast<int32_t>(grid.width()) / 2, static_cast<int32_t>(grid.height()) / 2};
        const int32_t dx = center.x - own.queue.x;
        const int32_t dy = center.y - own.queue.y;
        const int32_t dist = std::max(1, std::max(std::abs(dx), std::abs(dy)));
        for (int32_t step = 5; step <= 11; step += 2) {
            for (int32_t lateral : {-2, 2, -4, 4, 0}) {
                const sim::TileCoord t{
                    own.queue.x + dx * step / dist + (std::abs(dy) >= std::abs(dx) ? lateral : 0),
                    own.queue.y + dy * step / dist + (std::abs(dx) > std::abs(dy) ? lateral : 0)};
                if (!grid.in_bounds(t) || !MapInfo::walkable(grid, seat_, t, view.walk_context())) continue;
                if (grid.has_bomb_at(t) || grid.has_fire_at(t) || view.powerup_at(t) != nullptr || tile_occupied(view, t)) continue;
                if (tile_black_.count(tile_key(t)) != 0 || !reaches(map, bomber->tile, t)) continue;
                if (!special_ok(view, bomber->id, t)) continue;
                if (ledger_.owner(bomber->id) != kMine && !ledger_.take(bomber->id, kMine)) return;
                orders.special(bomber->id, t, Priority::Normal);
                special_ordered_[bomber->id] = now_;
                ++mines_ordered_;
                return;
            }
        }
        if (ledger_.owner(bomber->id) == kMine) ledger_.release(bomber->id, kMine);
    }

    // ---- 7. Opportunistic Pack Skirmish (never solo dives into enemy base) ----
    void step_skirmish(const BotView& view, const MapInfo& map, Orders& orders) {
        if (now_ < 500u || view.mine().size() <= 3u) {
            release_task(kSkirmish);
            skirmish_target_ = 0;
            return;
        }
        const auto in_enemy_base = [&](const AntView& e) {
            if (e.team >= sim::MAX_PLAYERS) return false;
            const HillInfo& h = map.hill(e.team);
            return h.present && in_base(h, e.tile);
        };

        const AntView* target = skirmish_target_ != 0 ? find_ant(view.others(), skirmish_target_) : nullptr;
        if (target != nullptr && (!is_enemy(view, *target) || !attackable(view, *target) || in_enemy_base(*target))) {
            target = nullptr;
            skirmish_target_ = 0;
        }

        // Find an overextended or wounded enemy outside enemy base where 2+ of our healthy ants are within 6 tiles
        std::vector<const AntView*> chosen_pack;
        const auto pack_for = [&](const AntView& e) {
            std::vector<const AntView*> pack;
            for (const AntView& m : view.mine()) {
                if (carries(m) || m.hp < 5 || !m.takes_orders() || m.state == sim::UnitState::Stunned) continue;
                if (m.id == keeper_ || view.powerup_at(m.tile) != nullptr) continue;
                const TaskId owner = ledger_.owner(m.id);
                if (owner != kNoTask && owner != StandardBot::kHarvest && owner != kSkirmish) continue;
                if (m.tile.chebyshev_dist(e.tile) > 6 || !reaches(map, m.tile, e.tile)) continue;
                pack.push_back(&m);
            }
            std::stable_sort(pack.begin(), pack.end(), [&](const AntView* x, const AntView* y) {
                const bool cx = x->type == sim::AntType::Combat;
                const bool cy = y->type == sim::AntType::Combat;
                if (cx != cy) return cx;
                return x->tile.chebyshev_dist(e.tile) < y->tile.chebyshev_dist(e.tile);
            });
            if (pack.size() > 3u) pack.resize(3u);
            return pack;
        };

        if (target != nullptr) {
            chosen_pack = pack_for(*target);
            const Strength theirs = enemy_strength(view, target->tile, 5, 0, 4);
            Strength ours;
            for (const AntView* a : chosen_pack) ours.add(a->hp, blow_damage(a->type));
            if (chosen_pack.size() < 2u || ours.value() * 100u < theirs.value() * 105u) {
                target = nullptr;
                skirmish_target_ = 0;
                chosen_pack.clear();
            }
        }

        if (target == nullptr) {
            int32_t best_val = -1;
            for (const AntView& e : view.others()) {
                if (!is_enemy(view, e) || !attackable(view, e) || in_enemy_base(e)) continue;
                std::vector<const AntView*> pack = pack_for(e);
                if (pack.size() < 2u) continue;
                const Strength theirs = enemy_strength(view, e.tile, 5, 0, 4);
                Strength ours;
                for (const AntView* a : pack) ours.add(a->hp, blow_damage(a->type));
                if (ours.value() * 100u < theirs.value() * 115u) continue;
                int32_t val = (10 - static_cast<int32_t>(std::min<uint8_t>(e.hp, 10u))) * 10 +
                              (e.type == sim::AntType::Thief || e.type == sim::AntType::Fire || e.type == sim::AntType::Combat ? 40 : 0) +
                              (carries(e) ? 20 : 0);
                if (val > best_val) {
                    best_val = val;
                    target = &e;
                    chosen_pack = std::move(pack);
                }
            }
            if (target != nullptr) skirmish_target_ = target->id;
        }

        if (target == nullptr || chosen_pack.empty()) {
            release_task(kSkirmish);
            return;
        }

        had_combat_ = true;
        std::set<uint32_t> keep;
        for (const AntView* a : chosen_pack) keep.insert(a->id);
        for (const uint32_t id : ledger_.ants_of(kSkirmish)) {
            if (keep.count(id) == 0) ledger_.release(id, kSkirmish);
        }

        std::vector<uint32_t> strikers;
        for (const AntView* a : chosen_pack) {
            if (ledger_.owner(a->id) != kSkirmish && !ledger_.take(a->id, kSkirmish)) continue;
            const auto last = atk_ordered_.find(a->id);
            const bool idle_due = a->idle() && (last == atk_ordered_.end() || now_ >= last->second + 14u);
            const bool chase_due = a->state == sim::UnitState::Walking && (last == atk_ordered_.end() || now_ >= last->second + params_.attack_cadence + 16u);
            if (idle_due || chase_due) strikers.push_back(a->id);
        }
        if (!strikers.empty()) {
            orders.attack(strikers, target->tile, Priority::Urgent);
            ++skirmish_orders_;
            for (const uint32_t id : strikers) atk_ordered_[id] = now_;
        }
    }

    void release_task(TaskId task) {
        const std::vector<uint32_t> ids = ledger_.ants_of(task);
        for (const uint32_t id : ids) ledger_.release(id, task);
    }

    bool forced_{false};
    Style forced_style_{Style::FireHarass};
    Params params_{};
    BotRng rng_{1};

    Tactics tactics_;
    HarvestTask harvest_;
    GateTask gate_;
    PowerUpTask powerups_;
    AntLedger ledger_;

    uint8_t seat_{0};
    Profile profile_{};
    const MapInfo* map_{nullptr};
    uint64_t now_{0};
    uint64_t deny_after_{0};
    int victim_{-1};
    bool had_combat_{false};

    uint32_t keeper_{0};
    uint32_t harass_fire_{0};
    uint32_t counter_target_{0};
    uint32_t skirmish_target_{0};

    std::map<int64_t, uint64_t> wall_lit_at_;
    std::map<int64_t, uint64_t> tile_black_;
    std::map<uint8_t, uint64_t> hill_raid_black_;
    std::map<uint32_t, uint64_t> healing_;
    std::map<uint32_t, uint64_t> heal_ordered_;
    std::map<uint32_t, uint64_t> recent_hit_;
    std::map<uint32_t, uint64_t> atk_ordered_;
    std::map<uint32_t, uint64_t> special_ordered_;
    std::map<uint32_t, uint64_t> raid_ordered_;
    std::map<uint32_t, uint8_t> raid_target_;

    uint32_t walls_ordered_{0};
    uint32_t harass_fire_orders_{0};
    uint32_t raids_ordered_{0};
    uint32_t raid_aborts_{0};
    uint32_t counter_orders_{0};
    uint32_t heals_ordered_{0};
    uint32_t mines_ordered_{0};
    uint32_t skirmish_orders_{0};
};

}  // namespace ants::ai::bench
