#pragma once

#include <array>
#include <memory>
#include <string>
#include <tuple>

#include "ants_ai/bot.hpp"

namespace ants::ai {

class MudHump;

enum class ColonyGoal : uint8_t { Economy, Defend, Raid, Breach, Island, Endgame };
enum class SquadPhase : uint8_t { Assemble, Move, Engage, Withdraw };
enum class CommanderStyle : uint8_t { Auto, Balanced, Raider, Eco, Powerup, Siege, Thief };
/// Phase 18 tactical playbooks (commander_playbooks.cpp), scored at every strategy look when CommanderParams::playbooks is on.
enum class Playbook : uint8_t { Eco, Raid, FireBurn, Cutoff };

struct CommanderParams {
    // Level timing (for_level). The seat profile supplies reaction time and jitter.
    uint32_t cadence, minimum_hold, noise, apm, focus_ticks;

    // Phase 17 tuning knobs (commander_knobs()). The defaults are Phase 16 exactly.
    // Goal scores: the highest scoring goal wins the plan (commander_strategy.cpp).
    uint32_t goal_economy{100};             // food is on the map
    uint32_t goal_defend{240};              // an enemy is near the hill, or a Thief is close
    uint32_t goal_raid{140};                // the leader has banked raid_min_loot or more
    uint32_t raid_min_loot{50};
    uint32_t goal_breach{160};              // a fire wall or bomb blocks a pile gate
    uint32_t goal_island{135};              // a bridge would reach food
    uint32_t goal_endgame{180};             // food is scarce or gone
    uint32_t goal_decisive{400};            // scarce food and the scores differ
    uint32_t challenger_lead_percent{125};  // a new goal must score this % of the current one
    uint32_t defend_ticks{240};             // how long a threat keeps the Defend score up
    uint32_t contested_ticks{240};          // how long contact keeps the squad contested
    uint32_t contested_fighters{3};         // squad size while contested
    uint32_t eco_bonus{55};                 // Eco style: added to the Economy score
    uint32_t siege_breach_bonus{45};        // Siege style: added to the Breach score
    uint32_t siege_bomber_pickup{3};        // Siege style: Bomber hats rank this many tiles nearer
    // Harvest.
    uint32_t contested_trip_percent{300};   // contested food first while its trip is within this % of the safe one
    // 187 packs (BrawlParams).
    uint32_t pack_per_target{2};
    uint32_t pack_crowd{3};
    uint32_t pack_hp_weight{30};
    uint32_t pack_regap_ticks{8};
    uint32_t chase_timeout_ticks{160};
    uint32_t retaliate_ticks{0};
    // Squad micro.
    uint32_t drown_aim_tiles{1};            // longest step to a water knockback tile
    uint32_t rejoin_reach{8};               // an idle fighter strikes an enemy this close
    // Phase 18 adaptive playbooks (commander_playbooks.cpp). playbooks 0 plays Phase 17 exactly.
    uint32_t playbooks{0};                  // 1: score Eco, Raid, Fire Base-Burn and Food Cut-Off and pivot between them
    uint32_t playbook_eco{100};             // base score of Eco / contested food
    uint32_t playbook_raid{100};            // base score of the Combat raid (Phase 17 recruiting)
    uint32_t playbook_fire{120};            // base score of Fire Base-Burn, 0 never
    uint32_t playbook_cutoff{120};          // base score of Bomber Siege / Food Cut-Off, 0 never
    uint32_t playbook_stall_ticks{1200};    // a playbook without progress for this long has stalled
    uint32_t playbook_pivot_percent{40};    // a stalled playbook keeps this % of its score for a while
    uint32_t fire_base_radius{4};           // burn sites this close to an enemy hill exit count as the base
    uint32_t fire_min_traffic{2};           // enemy traffic (carriers count twice) that makes a corridor worth burning
    uint32_t cutoff_min_food{200};          // the enemy's main pile must still hold this many points
    uint32_t cutoff_min_detour{10};         // a cut must lengthen the enemy's trip by this % (a full cut counts 1000)
    uint32_t cutoff_self_percent{110};      // anti-self-trap: our own trips may grow to this % at most
    uint32_t cutoff_trench_tiles{3};        // a corridor this many tiles wide or narrower is trenched tile by tile
    // Situational Cheerio reserve: safe home Cheerios kept for heals, a short-handed hatch or the final bank.
    uint32_t cheerio_situational{0};        // 1: hold the reserve only under threat or while the score is tight
    uint32_t cheerio_tight_margin{300};     // a score gap this small or smaller is tight
    uint32_t cheerio_threat_radius{10};     // an enemy Thief or Combat Ant this close to our hill is a threat
    // Phase 19 (#681): escorted Fire Base-Burn and safer Bomber Cut-Off. They act only with playbooks 1.
    uint32_t fire_escort_min{1};            // Combat escorts a Fire Ant needs before it walks onto the enemy's half, 0 lone
    uint32_t fire_escort_radius{4};         // an own Combat Ant this close to the Fire Ant escorts it
    uint32_t cutoff_min_tick{900};          // no Bomber Cut-Off before this tick: the opening economy comes first
    uint32_t cutoff_min_gain{50};           // the Cut-Off playbook needs a cut worth this % detour (a full cut counts 1000)
    uint32_t cutoff_threat_radius{5};       // a Bomber on a cut aborts home when an enemy Combat Ant comes this close
    // Phase 20 (#683): 2v2 team coordination (commander_team.cpp). It acts only when the seat has an ally.
    uint32_t team_coord{1};                 // 1: de-conflict food and power-ups, defend the ally's hill, fight beside the ally
    uint32_t team_yield_percent{80};        // leave a pile to the ally working it when its walk is at most this % of ours
    uint32_t team_pile_crowd{3};            // a pile this many allied ants work gets one of ours at most
    uint32_t team_defend_radius{18};        // own Combat and Fire Ants this close to a raid on the ally's hill answer it
    uint32_t team_focus_radius{5};          // allied fighters this close to a fight count toward its odds
    uint32_t team_assist_reach{10};         // a Worker helps an ally's melee from this close at most (10: Phase 19)
    uint32_t team_worker_fights{0};         // 1: Workers still brawl empty enemy Workers at shared piles (Phase 19)
    // Phase 20 (#683): early rush guard. It acts in duels and teams alike.
    uint32_t rush_guard{1};                 // 1: watch for an early Combat or Thief rush on our hill or food line
    uint32_t rush_window_ticks{3600};       // a rush is early until this tick
    uint32_t rush_radius{14};               // an enemy closing in on our hill this close is rushing
    uint32_t rush_line_radius{3};           // or this close to the walk between our hill and our busiest pile
    uint32_t rush_defenders{2};             // fighters the guard keeps home; Workers keep harvesting
    // Phase 21 (#689): the Bomber and Fire Ant meta (commander_bomber.cpp, commander_bomb_sites.cpp, commander_torch.cpp). Score play only.
    uint32_t bomber_meta{1};                // 1: take a near Bomber hat, defuse at home, bomb melees and mine the base perimeter
    uint32_t bomb_hat_reach{24};            // with no Bomber of ours, a Bomber hat this close to our hill is taken (teams)
    uint32_t bomb_duel_hat_reach{10};       // the same in a duel, where a lone colony can spare less of a walk
    uint32_t bomb_perimeter{3};             // own bombs kept on the enemy's walks round our hill, 0 none
    uint32_t bomb_ring{6};                  // how far out from our hill entrance they lie (this or one more)
    uint32_t bomb_lane_gap{2};              // tiles kept clear either side of the walks to our busiest piles
    uint32_t bomb_fight_reach{6};           // a Bomber this close to a melee plants beside the enemy fighters, 0 never
    uint32_t bomb_defuse_radius{10};        // enemy bombs this close to our hill (or on our lanes) are defused, 0 never
    uint32_t torch_lock{1};                 // 1: a Fire Ant fire-locks an enemy hill that has no Fire Ant near it
    uint32_t torch_far{20};                 // an enemy Fire Ant farther than this from the hill does not count
    uint32_t torch_window_ticks{4200};      // lock only this close to the end (a wall lives 3600), 0 any time
    uint32_t torch_hunt_reach{6};           // Combat Ants strike an enemy Fire Ant this close that they outmatch, 0 never
    // Phase 22 (#691): human-playtest fixes (commander_thief_guard.cpp, commander_torch.cpp, commander_bomber.cpp,
    // commander_steps_open.cpp). Each off value plays Phase 21.
    uint32_t thief_guard{1};                // 1: swarm an enemy Thief closing on our hill on every map, before it steals
    uint32_t thief_guard_radius{8};         // an enemy Thief this close to our raid tile (or carrying our loot near it)
    uint32_t thief_guard_reach{9};          // our ants this close to the Thief answer it
    uint32_t thief_guard_workers{2};        // empty Workers pulled in when no Combat Ant is near enough, 0 never
    uint32_t torch_opportunist{1};          // fire-lock a hill mid-game once its team lost its Fire Ant: 1 duels, 2 teams too
    uint32_t torch_open_tick{3600};         // or, from this tick, a banking team that never had one (0: only after a loss)
    uint32_t torch_hat_radius{8};           // no mid-game lock while a Fire hat lies this close to the enemy hill
    uint32_t bomb_duel_near{8};             // duels: an empty Worker this close to a Bomber hat takes it, 0 never
    uint32_t bomb_duel_far{24};             // the same hat at most this far from our hill
    uint32_t bomb_duel_after{600};          // not before this tick: the opening's food comes first
    uint32_t team_supply_flow{1};           // 1: 2v2 water-lane supplies no longer end the look on a harvest click
    uint32_t team_hatch_cap{4};             // 2v2: hatch while the colony is smaller than this (Phase 21: 3)
    // Phase 23 (#699): zero-idle Combat Ants and offensive enemy-base mines (commander_combat_food.cpp,
    // commander_base_bomb.cpp). Each 0 plays Phase 22.1.
    uint32_t combat_harvest{1};             // squad Combat Ants harvest (contested food first) while no enemy is on their leash: 1 2v2, 2 duels too
    uint32_t combat_leash{5};               // an enemy this close pulls a Combat Ant off food (the engine's own reflex is 2)
    uint32_t combat_contest_radius{6};      // enemy ants this close to a pile make it the one a free Combat Ant works
    uint32_t base_bomb{1};                  // a healthy Bomber mines an undefended enemy hill's doorway once our perimeter is laid: 1 2v2, 2 duels too
    uint32_t base_bomb_count{2};            // our live mines kept at one enemy hill at most
    uint32_t base_bomb_guard{6};            // an enemy Combat or Fire Ant this close to the site (or to the walking Bomber) calls it off
    uint32_t base_bomb_reach{40};           // the enemy hill lies at most this far from our Bomber
    // Phase 24 (#703): contested-midfield-first harvesting (commander_midfield.cpp). 0 plays Phase 23.1 / #701.
    uint32_t midfield_first{1};             // once the opening crew is hatched, neutral-zone food goes before the safe home food: 1 2v2, 2 duels too
    uint32_t midfield_rate_percent{50};     // a midfield pile goes first while its points per trip are at least this % of the best home pile's
    // Phase 24.1: a shut enemy-hill lock keeps its Fire Ant. 0 plays Phase 24.
    uint32_t torch_relight_ticks{1200};     // the Fire Ant stands by a shut lock from this long before its first wall goes out, 0 never
    // Phase 25 (#711): hole rings kept alive (commander_ring.cpp). ring_keep=0 with ring_lock=0 and ally_ring=0 plays Phase 24.1.
    uint32_t ring_keep{1};                  // put out and re-light our hole ring's (and a shut lock's) dying walls: 1 2v2, 2 duels too
    uint32_t ring_refresh_ticks{600};       // a kept wall with this little life left is put out and lit again at once, 0 never (max 3000)
    uint32_t ring_clear{4};                 // ... only with no enemy ant this close to that wall
    uint32_t ring_lock{1};                  // refresh a shut enemy-hill lock's dying walls the same way: 1 2v2, 2 duels too
    uint32_t ring_thefts{4};                // our (the ally's) hole ring is kept only after this many thefts at that hole, 0 at once
    uint32_t ally_ring{1};                  // 2v2: our Fire Ant lights and keeps the ally's hole ring while the ally has none near it
    uint32_t ally_ring_far{12};             // an ally Fire Ant this close to its own hill keeps that ring itself
    // Phase 26 (#724): Hard CommanderBot Tier-1 survival & recovery. All 7 off = Phase 25 parity.
    uint32_t cage_breach{1};                // 1: split dynamic fire_caged from static sealed, prevent/breach cages, non-Worker Fire hat grab
    uint32_t smart_clicks{1};               // 1: allow fire-tile GroupAttack, emit BombDetour waypoints, per-member urgent attack filter, fast defuse retry
    uint32_t chase_leash{1};                // 1: per-ant chase memory & smart leash recall with Stop fallback (<=7 enemy hill, anchor leash, 160t stall, 0x0F guard)
    uint32_t peel_defense{1};               // 1: all-type all-game rush watch, carrier emergency combat, symmetric retaliate, m.recovering fixes, Score-mode step_rush_peel
    uint32_t shore_safety{1};               // 1: 4-tile self-drowning knockback awareness for non-Swimmers
    uint32_t island_survival{1};            // 1: ISLANDS survival/hatch prefix in step_connected, 0 ghost bridges, Swimmer-first endraid, 400t SwarmTask cap, all-type cargo_guard
    uint32_t colony_hygiene{1};             // 1: individual hill score for raids/ally_ring, Fire siegers in ally_defense, ally home-pile exclusion, Sole Fire VIP, strategic hatch

    static CommanderParams for_level(Level level) noexcept;
};

/// One tunable field of CommanderParams, by its JSON and `commander+K=V` name.
struct CommanderKnob {
    const char* name;
    uint32_t CommanderParams::*field;
    uint32_t max;
};
/// The tunable fields in a fixed order.
const CommanderKnob* commander_knobs(size_t& count) noexcept;
/// Puts one value over the params. False, with `err`, for an unknown key or an out of range value. The retired
/// switches (commander_retired_knobs) are accepted at 0, their old default, and change nothing.
bool set_commander_param(CommanderParams& p, const std::string& key, int64_t value, std::string& err);
/// Issue #701: switches whose non-default play lost league play and were removed (cheerio_reserve, team_control,
/// team_assist, team_rally). Older --params files and Hall of Fame entries may still name them at 0.
const char* const* commander_retired_knobs(size_t& count) noexcept;
bool parse_commander_style(const std::string& text, CommanderStyle& out) noexcept;
const char* commander_style_name(CommanderStyle style) noexcept;
const char* playbook_name(Playbook playbook) noexcept;
/// Phase 23.1 (#699), base_bomb: whether enemy `team` works the pile at `anchor` now (an ant of it within 3 tiles, a
/// carrier within 6). A carrier elsewhere on the map says nothing about this pile.
bool commander_pile_worked(const BotView& v, uint8_t team, sim::TileCoord anchor);
/// Phase 23.1 (#699), base_bomb: an enemy Combat Ant or Fire Ant within `guard` tiles of `t`, or three other enemy
/// ants there (ants walking into their hill or carrying food home do not count toward the crowd).
bool commander_base_threat(const BotView& v, sim::TileCoord t, int32_t guard);
/// "commander" or a tuned "commander+K=V,..." kind of the Arena.
inline bool is_commander_kind(const std::string& kind) noexcept {
    return kind == "commander" || kind.rfind("commander+", 0) == 0;
}

struct CommanderPlan {
    using Scores = std::array<uint32_t, 6>;
    ColonyGoal goal{ColonyGoal::Economy};
    uint64_t since{0};
    bool initialized{false};
    // A challenger replaces the goal once it scores lead_percent of the current goal (125: 5/4).
    bool select(const Scores& scores, uint64_t tick, uint32_t minimum_hold, uint32_t lead_percent = 125);
};

struct CommanderStats {
    uint64_t peak_releases_1200{}, reflex_releases{}, retaliations{}, tunnel_breaks{}, hill_point_clicks{};
    uint64_t owner_flips{}, goal_switches{}, solo_engagements{}, simultaneous_violations{};
    uint64_t bomber_idle{}, bomber_samples{};
    uint64_t drown_strikes{}, drown_aims{}, idle_rejoins{};
    // Phase 18: playbook pivots, the fires and bombs they placed, and looks that held the Cheerio reserve.
    uint64_t playbook_switches{}, playbook_stalls{}, enemy_fires{}, cutoff_bombs{}, cheerio_holds{};
    // Phase 19: looks a Fire Ant held for its escort, Fire Ants and Bombers pulled back from a threat.
    uint64_t fire_escort_waits{}, fire_retreats{}, cutoff_aborts{};
    // Phase 20: piles and power-ups left to the ally, answers to a raid on the ally's hill, fights the squad
    // left to regroup beside an ally, early rushes seen and the blows that punished them.
    uint64_t team_yields{}, team_hat_yields{}, ally_defenses{}, team_regroups{}, rushes{}, rush_punishes{};
    // Phase 21: Bomber hats taken, perimeter, melee and defusal orders, lock fires and Fire Ant hunts.
    uint64_t bomber_hats{}, perimeter_bombs{}, fight_bombs{}, defusals{}, torch_locks{}, torch_hunts{};
    // Phase 22: Thief swarms at our hill (and Workers pulled into them), Fire Ant losses seen on enemy teams,
    // looks with a mid-game lock planned and Bomber hats a passing duel Worker took.
    uint64_t thief_guards{}, thief_guard_workers{}, torch_kills_seen{}, torch_opportunist_plans{}, duel_bomber_grabs{};
    // Phase 22.1: guards sent at a closing multi-ant raid pack, and Bomber hats skipped because an enemy fighter camps them.
    uint64_t raid_pack_guards{}, camped_hats_skipped{};
    // Phase 23: looks of our living Combat Ants, those carrying food, those empty-handed with no enemy within 3 tiles
    // (zero score, no fight), harvest releases of squad Combat Ants, and offensive mines laid at an enemy hill.
    // combat_stand: of the idle looks, those standing still (no order, no walk).
    uint64_t combat_samples{}, combat_carrying{}, combat_idle{}, combat_stand{}, combat_harvests{}, base_bombs{}, base_bomb_aborts{};
    // Phase 23.1: base-mine walks given up because only the far site became guarded (the Bomber stops and harvests).
    uint64_t base_bomb_redirects{};
    // Phase 24: looks that ordered midfield food first, and guarded midfield piles left to the Combat Ants at them.
    uint64_t midfield_looks{}, midfield_hot_skips{};
    // Phase 24.1: Fire Ant walks to stand by a shut lock, and lock walls lit again after they went out.
    uint64_t torch_standbys{}, torch_relights{};
    // Phase 25: hole-ring walls put out to be lit again fresh, ring walls lit (after a put-out or a burn-out, or
    // built), and strategy looks that sent our Fire Ant to the ally's hole ring.
    uint64_t ring_refreshes{}, ring_lights{}, ally_ring_plans{};
    // Phase 26 (#724): cage preventions/breaches, BombDetour waypoints emitted, chases recalled/stopped,
    // Score-mode rush peels, 4-tile self-drowning dodges, and island/emergency hatches.
    uint64_t cage_breaches{}, bomb_detour_emits{}, chase_leashes{}, rush_peels{}, drown_dodges{}, island_hatches{};
    // Commander R5 order-gate telemetry (read-only counters).
    uint64_t blocked_retry{}, special_commit_rejects{}, unreasoned_interrupts{};
    auto counters() const noexcept {
        return std::tie(peak_releases_1200, reflex_releases, retaliations, tunnel_breaks, hill_point_clicks,
                        owner_flips, goal_switches, solo_engagements, simultaneous_violations, bomber_idle, bomber_samples,
                        drown_strikes, drown_aims, idle_rejoins, playbook_switches, playbook_stalls, enemy_fires,
                        cutoff_bombs, cheerio_holds, fire_escort_waits, fire_retreats, cutoff_aborts,
                        team_yields, team_hat_yields, ally_defenses, team_regroups, rushes, rush_punishes,
                        bomber_hats, perimeter_bombs, fight_bombs, defusals, torch_locks, torch_hunts,
                        thief_guards, thief_guard_workers, torch_kills_seen, torch_opportunist_plans, duel_bomber_grabs,
                        raid_pack_guards, camped_hats_skipped, combat_samples, combat_carrying, combat_idle, combat_stand,
                        combat_harvests, base_bombs, base_bomb_aborts, base_bomb_redirects, midfield_looks, midfield_hot_skips,
                        torch_standbys, torch_relights, ring_refreshes, ring_lights, ally_ring_plans,
                        cage_breaches, bomb_detour_emits, chase_leashes, rush_peels, drown_dodges, island_hatches,
                        blocked_retry, special_commit_rejects, unreasoned_interrupts);
    }
};

// Supplied explicitly by Arena. The shared registry stays closed.
class CommanderBot final : public Bot {
public:
    explicit CommanderBot(Level level, CommanderStyle style = CommanderStyle::Auto);
    /// Arena tuning: level timing from for_level(level), every knob from `tuned`.
    CommanderBot(Level level, CommanderStyle style, const CommanderParams& tuned);
    CommanderStyle style() const;
    ~CommanderBot() override;
    const char* kind() const noexcept override { return "commander"; }
    void start(const BotContext& context) override;
    void think(const BotView& view, Orders& orders) override;
    void on_command(const sim::Command& command, Fate fate, uint64_t tick) override;
    bool resetting(uint32_t id, sim::TileCoord tile, uint64_t tick) const;
    const CommanderStats& stats() const;
    SquadPhase phase() const;
    ColonyGoal goal() const;
    bool contested() const;
    Playbook playbook() const;
    /// The tile the active playbook burns or bombs ({-1, -1}: none).
    sim::TileCoord playbook_site() const;
    const CommanderParams& params() const noexcept { return params_; }
    const MudHump& mud_hump() const noexcept;

private:
    struct State;
    Level level_;
    CommanderStyle requested_;
    CommanderParams params_;
    std::unique_ptr<State> state_;
};

}  // namespace ants::ai
