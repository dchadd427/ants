#pragma once
#include <deque>
#include <map>
#include <set>

#include "ants_ai/commander_bot.hpp"
#include "ants_ai/bomb_detour.hpp"
#include "ants_ai/brawl_task.hpp"
#include "ants_ai/explore_task.hpp"
#include "ants_ai/fight_plan.hpp"
#include "ants_ai/gate_task.hpp"
#include "ants_ai/field_task.hpp"
#include "ants_ai/bridge_headon.hpp"
#include "ants_ai/strip_task.hpp"
#include "ants_ai/standard_tasks.hpp"
#include "ants_ai/island_info.hpp"
#include "ants_ai/island_expedition.hpp"
#include "ants_ai/island_ferry.hpp"
#include "ants_ai/island_link.hpp"
#include "ants_ai/miner_flight_task.hpp"
#include "ants_ai/mud_hump.hpp"
#include "ants_ai/island_swarm.hpp"
#include "ants_ai/plug_task.hpp"
#include "ants_ai/refusal_memory.hpp"
#include "ants_ai/rng.hpp"

namespace ants::ai {

struct CommanderOrderGate;

// Commander-local compile-time order sink (Commander R5): non-copyable read-only wrapper around Orders&.
// Producers only observe empty()/size()/intents() and construct transient local Orders proposals for State::issue().
// Only CommanderOrderGate (defined solely in commander_bot.cpp) can publish intents into the underlying Orders&.
class GatedOrders {
public:
    explicit GatedOrders(Orders& raw) noexcept : raw_(raw) {}
    GatedOrders(const GatedOrders&) = delete;
    GatedOrders& operator=(const GatedOrders&) = delete;
    GatedOrders(GatedOrders&&) = delete;
    GatedOrders& operator=(GatedOrders&&) = delete;

    bool empty() const noexcept { return raw_.intents().empty(); }
    size_t size() const noexcept { return raw_.intents().size(); }
    const std::vector<Intent>& intents() const noexcept { return raw_.intents(); }

private:
    friend struct CommanderOrderGate;
    Orders& raw_;
};

struct CommanderBot::State {
    using Tile = sim::TileCoord;
    using Type = sim::AntType;
    enum class Role { Economy, Assault, Thief, Fire, Bomber, Swimmer, Expedition, Ferry, Link, Recruit, Vault, Escort };
    enum class Action { Harvest, GoToSite, Plant, Return, Raid, Bridge, Extinguish, Ignite, Heal, Guard };
    // Commander R5: unified per-ant order commitment and closed 9-value interrupt policy (commander_policy.cpp).
    enum class CommitKind : uint8_t { None, Move, Attack, Special, Chain, Stop };
    enum class SpecialKind : uint8_t { None, Ignite, Extinguish, Plant, Defuse, Bridge, Raid };
    enum class InterruptReason : uint8_t {
        None,
        Survival,
        SelfDefense,
        DoorstepRaid,
        LethalFinish,
        TargetInvalid,
        LeashRecall,
        TimedStep,
        Stalled,
    };
    static const char* interrupt_reason_name(InterruptReason r) noexcept;
    struct Commit {
        CommitKind kind{CommitKind::None};
        SpecialKind special{SpecialKind::None};
        Tile goal{-1, -1};
        Tile last_tile{-1, -1};
        uint32_t victim_id{0};
        uint8_t world_mask{0};
        uint32_t chain_id{0};
        bool pickup{false};
        bool heal{false};
        bool landing_stage{false};
        bool holding{false};
        uint64_t issued_tick{0};
        uint64_t last_progress{0};
    };
    struct BlockBackoff {
        bool active{false};
        sim::CommandType type{sim::CommandType::None};
        Tile goal{-1, -1};
        Tile ant_tile{-1, -1};
        const char* reason{nullptr};
        uint64_t until{0};
        uint64_t world_sig{0};
    };
    struct AdmitResult {
        bool allowed{false};
        const char* reject_reason{nullptr};
        InterruptReason interrupt{InterruptReason::None};
        bool is_continuation{false};
        bool unreasoned{false};
    };
    // Issue #701: who commands an ant at the harvest step of a look (economy()). Exactly one owner per ant: Harvest
    // lets HarvestTask click it; every other owner reserves it from the harvest (the first matching reason wins).
    enum class Owner : uint8_t {
        Harvest,    // HarvestTask may click it
        Task,       // a ledger task (raid, vault, island crew...) owns it: its role differs from its assignment
        Carrier,    // carrying food: the doorway and HarvestTask bank it
        Repair,     // a Fire Ant keeping our wall
        Recovery,   // a hurt fighter walking home to heal
        Contest,    // an idle food fighter waiting for contest_harvest's click
        MineSafe,   // too weak to walk a minefield
        Lockout,    // a decisive endgame while we lead: fighters, Fire Ants and Swimmers hold the enemy out
        Pursuit,    // a decisive endgame while we trail: Swimmers are held for the chase
        Squad,      // the squad keeps it (contested map or Defend) and the leash has not freed it
        Escort,     // a Fire Ant's escort
        Standby,    // a Fire Ant at a lock that already burns: it re-lights the walls that go out (Phase 24.1)
        Ring,       // a Fire Ant keeping our (or the ally's) hole ring alive (Phase 25)
        Order,      // busy with its own order (plant, ignite, raid, heal, guard...)
        Fetch,      // walking to a token for a long haul or a crossing
    };
    struct Member {
        Role role{Role::Economy};
        Action action{Action::Harvest};
        Owner owner{Owner::Harvest};   // set at each harvest step
        Tile site{-1, -1};
        uint64_t retry{}, idle_since{}, role_since{};
        bool waiting{}, heal_bite{}, recovering{};
        bool playbook{};   // the cast serves the Phase 18 burn or cut site
        int retreat_hp{};
        // Issue #701: per-ant memory that lived in State-level maps keyed by ant id. It dies with the Member and,
        // like those maps, survives a role change (allocate() keeps it across `m = Member{}`).
        struct Memory {
            Tile snack{-1, -1};            // the Cheerio pile a heal bite walked to (keep_reserve stops the loop back)
            uint64_t peel_until{};         // Phase 23: the leash just sent this Combat Ant at an enemy, until
            uint64_t contest_skip_until{}; // Phase 23.1: contest_harvest could not click it, until
            bool foraging{};               // Phase 23: contest_harvest sent it to forage_pile
            uint32_t forage_pile{};
            uint64_t forage_until{};       // ... and it may be sent elsewhere from then on
            Tile ring_stand{-1, -1};       // Phase 25: the tile beside a hole ring this Fire Ant was sent to
            bool ring_sync{};              // Phase 25: it began refreshing a hole ring: it refreshes every tired wall
            // Phase 26 (#724): persistent per-ant chase, retreat, and dribble-break memory.
            uint32_t chase_target{};       // enemy ant id currently being chased (0 = none)
            Tile chase_anchor{-1, -1};     // anchor tile when chase began
            int32_t chase_leash{};         // max distance from anchor (8 Workers, 12 guards, 14 Combat)
            uint64_t chase_started{};      // tick when chase began
            uint64_t chase_last_hit{};     // tick target last took damage (or chase_started)
            uint8_t chase_target_hp{};     // last observed HP of chase_target
            uint64_t retreat_until{};      // protected retreat lock (40 ticks) against pursue()/combat()/harvest
            uint64_t last_hit_tick{};      // last tick this ant took a melee hit
            uint8_t recent_hits{};         // adjacent hits taken within 60 ticks (dribble-break)
            uint32_t shun_enemy{};         // per-ant recently leashed enemy id (anti ping-pong)
            uint64_t shun_until{};         // per-ant shun expiry tick
            uint64_t leash_until{};        // cooldown after a leash recall so Part 2 never re-clicks retreating ants
            uint64_t ordered_move_until{}; // tick until which Walking is an explicit GroupMove, not an engine 0x0F auto-engage
            uint32_t combo_target{};       // Phase 26.3: victim being combo-chased across knockback/stun
            uint64_t combo_until{};        // expiry tick for holding combo_target off economy()
            uint64_t attacking_since{};    // first look tick this ant was seen in UnitState::Attacking (0 = not attacking)
            uint64_t cage_hold_since{};    // Phase 26.5: bounded d<=1 fire-cager surround hold start tick
            bool winning_engagement{};     // Phase 26.5: update_defense() winning 1v1 / finishing exemption
            Type last_type{Type::Worker};  // Phase 26.5b: ant type on last look (detect Bomber/Combat deaths)
            // Commander R5: unified live commitment, pending replacement (promoted only on matching Fate::Sent),
            // and 24-tick bounded backoff for static route/destination rejections.
            Commit commit;
            Commit pending_commit;
            bool has_pending_commit{};
            std::array<BlockBackoff, 6> backoffs{};
            uint32_t backoff_next{};
            uint64_t guard_until{};        // Stage 1C-R3: the HillGuard lease at guard_post (survives a role change)
            Tile guard_post{-1, -1};
        } memory;
    };
    struct Budget {
        size_t fighters{}, thieves{}, fire{}, bombers{}, swimmers{}, escorts{};
    };

    static bool ready_after_blast(const AntView& a) {
        return a.idle() || a.state == sim::UnitState::Stunned;
    }
    State(Level level, CommanderStyle requested, const CommanderParams& tuned, const BotContext& context);
    CommanderStyle style;
    uint64_t preference;
    CommanderParams params;
    Profile profile;
    BotTraceSink* trace;
    // Issue #794 provenance (read only, written only while `trace` is set): the step-table row that runs, the pick-up path that wraps a power-up producer, and why the last
    // click was refused (resolve_click is const: the reason is a note for the trace, never read by a decision)
    const char* trace_step{"none"};
    const char* trace_pickup_path{nullptr};
    mutable const char* trace_reject{nullptr};
    mutable const char* trace_interrupt_reason{"none"};
    // Read-only static rejection telemetry (used by CommanderStats::blocked_retry; never read by decisions in C1/C2)
    struct StaticRejectTel {
        uint64_t tick{0};
        sim::CommandType type{sim::CommandType::None};
        Tile goal{-1, -1};
        Tile ant_tile{-1, -1};
        const char* reason{nullptr};
    };
    std::map<uint32_t, StaticRejectTel> static_reject_tel;
    void trace_decision(const BotView& v, const Intent& intent, const std::vector<uint32_t>& proposed, const char* reason, bool detoured) const;
    BotRng rng;
    struct Zone {
        Tile anchor{}, enemy{};
        uint64_t loss_until{}, conceded_until{};
        int power{}, opposition{}, allies{}, ratio{};
        bool neutral{}, frontier{}, open{}, enemy_closer{};
    };
    std::map<uint32_t, Zone> zones;
    std::map<uint32_t, Tile> last_seen;
    std::map<uint32_t, uint32_t> limits;
    bool race_reserves{};
    Tile escort{-1, -1}, fallback{-1, -1};
    uint64_t assist_after{};
    bool water{};
    bool joint_opening(const BotView& v, GatedOrders& out);
    bool assist(const BotView& v, GatedOrders& out);
    uint64_t next_contact{};
    std::map<std::pair<int, int>, uint64_t> claims;
    static bool on_mound(const sim::Grid& grid, Tile t);
    struct Strike { uint32_t enemy{}; uint64_t until{}; };
    std::map<uint32_t, Strike> struck;
    std::map<uint32_t, Strike> rescue_crises;  // Phase 26.5: persists across victim retaliate/retreat for 2v1 rescue
    std::map<uint32_t, Tile> previous_tiles;
    std::map<uint32_t, Tile> previous_enemy_tiles;
    struct FlightTrack { Tile land{-1, -1}; uint64_t seen{}; };
    std::map<uint32_t, FlightTrack> enemy_flights;
    std::deque<uint64_t> releases;
    uint64_t total{}, contested_until{}, next_queue{20}, next_rally{120};
    bool reflex{}, response{}, brawling{}, battle_started{};
    Tile shore_rally{-1, -1};
    static Tile queue_of(const BotView& v) { return v.hill_orders().queue; }
    bool hill_points(const BotView& v, GatedOrders& out);
    void observe_hits(const BotView& v);
    bool retaliate(const BotView& v, GatedOrders& out);
    bool attacking_squad(uint32_t enemy, const std::vector<const AntView*>& fighters) const;
    bool contact(const BotView& v, GatedOrders& out);
    bool claim_adjacent(const BotView& v, GatedOrders& out);
    bool team_supplies(const BotView& v, GatedOrders& out);
    bool utility(const BotView& v, GatedOrders& out);
    bool scarce{}, lockout{}, pursuit{};
    uint8_t leader{sim::MAX_PLAYERS};
    void assess_food(const BotView& v);
    bool finish(const BotView& v, GatedOrders& out);
    CommanderPlan plan;
    CommanderStats stats;
    std::map<uint32_t, Role> observed;
    uint64_t defend_until{};
    uint64_t next_plan{}, next_click{}, next_focus{}, last_release{};
    bool pending{}, released{};
    size_t chain_left{};
    std::vector<uint32_t> focus;
    RefusalMemory refusals;
    BombDetour live_detour;
    MudHump mud_hump;
    bool bypass_detour_check{};
    bool allow_cage_fire{};
    bool pending_heal_move{};
    uint32_t pending_landing_victim{};
    uint64_t cur_world_sig{};
    std::vector<uint32_t> last_issued_ants;   // the ants of the last admitted click (empty when issue() refused it)
    mutable std::vector<uint32_t> last_static_reject_ants;
    mutable const char* last_static_reject_reason{nullptr};
    // Commander R5 (commander_policy.cpp): single central per-ant admission & commitment policy.
    static constexpr uint64_t kWalkCommitTicks = 24;   // minimum commitment window for walks and chases
    static constexpr uint64_t kWalkRetryTicks = 40;    // stall retry window with no physical tile advance or work
    static constexpr uint64_t kGuardPostTicks = 40;    // a mound-exit HillGuard post holds this long without a new threat
    static constexpr uint64_t kBlockBackoffTicks = 24; // bounded per-ant backoff for static rejections
    bool doorstep_raid(const BotView& v, const AntView& e) const;   // a Thief at our raid tile (<= 3) or leaving with loot
    static uint8_t special_world_mask(const BotView& v, Tile t);
    static uint64_t compute_world_sig(const BotView& v);
    SpecialKind classify_special(const BotView& v, const AntView& a, Tile t) const;
    Commit build_commit(const BotView& v, const AntView& a, const Intent& intent, const AntView* foe) const;
    void reconcile_commits(const BotView& v);
    AdmitResult admit_ant(const BotView& v, const AntView& a, const Intent& intent, const AntView* foe,
                          bool from_mud_hump = false) const;
    bool is_committed(const BotView& v, uint32_t id) const;
    bool is_committed_to(const BotView& v, uint32_t id, CommitKind kind, uint32_t victim_id = 0,
                         Tile goal = Tile{-1, -1}) const;
    bool can_admit(const BotView& v, const AntView& a, const Intent& intent, const AntView* foe = nullptr) const;
    bool continues_victim(const BotView& v, uint32_t id, uint32_t victim_id) const;
    bool leash_bars(const BotView& v, const AntView& a, const AntView& e) const;   // shun/leash cooldown (doorstep excepted)
    bool chase(const BotView& v, GatedOrders& out, const std::vector<uint32_t>& ids, const AntView& victim,
               int32_t need = 0);
    int32_t chase_need{};
    bool guard_posted(const BotView& v, const AntView& a) const;       // a HillGuard post holding while a Thief is at the door
    bool bomber_reserved(const BotView& v, const AntView& a, const AntView& foe) const;   // no melee poaching of a Bomber
    void admit_mud_hump(const BotView& v, GatedOrders& out, Level level);
    static constexpr TaskId reserved = 2;
    HarvestTask harvest;
    AntLedger ledger;
    Tactics tactics{};
    FightTask support{27, tactics};
    BrawlTask team_brawl{28, {}};
    IslandTask crossing{14, tactics};
    ExpeditionTask crew{15, tactics};
    FerryTask ferry{16};
    FlowerLinkTask link{17, tactics};
    SwarmTask recruits{18, tactics};
    MinerFlightTask miners{21, tactics};
    MineTask traps{22, tactics};
    PowerUpTask tokens{20, tactics};
    RaidTask raiders{12, tactics};
    GateGoalTask breach{19, tactics};
    FieldTask field_work{26, tactics};
    GateTask doorway;
    BridgeHeadOnTask headon{24, tactics};
    StripTask strip{25, tactics};
    static constexpr TaskId kExploreId = 29;
    ExploreTask explore{kExploreId};
    static constexpr TaskId kPlugsId = 30;
    PlugTask plugs{kPlugsId, tactics};
    uint64_t next_unplug_scan{};
    bool step_unplug_powerup(const BotView& v, GatedOrders& out);
    uint64_t deny_after{};
    bool contested{}, connected{}, escort_opening{}, can_escort{};
    bool maintain_wall{}, repairing{};
    int32_t last_score{};
    unsigned thefts{};
    void update_defense(const BotView& v);
    bool repair(const BotView& v, GatedOrders& out);
    bool guide{}, staffed{}, ferrying{};
    std::vector<Tile> home_span;
    uint64_t next_repair{};
    bool extend_crossing(const BotView& v, GatedOrders& out);
    bool haul(const BotView& v, GatedOrders& out);
    bool reinforce(const BotView& v, GatedOrders& out);
    bool serving(const BotView& v, int32_t side) const;
    bool pocket(const BotView& v, GatedOrders& out);
    bool hunt(const BotView& v, GatedOrders& out);
    Tile choke(const BotView& v) const;
    bool raid_open(const BotView& v, const AntView& a) const;
    std::vector<uint8_t> terrain;
    std::vector<Tile> hazards;
    GateInfo gates;
    bool sealed{}, minefield{}, long_haul{}, island_token_map{};
    std::map<uint32_t, Flight> flights;
    Tile heal_food(const BotView& v, const AntView& a) const;
    bool heal_route(const BotView& v, const AntView& a, Tile& destination) const;
    bool route_food(const BotView& v, GatedOrders& out);
    bool reset_trapped(const BotView& v, GatedOrders& out);
    uint32_t reset_ant{}, last_reset{};
    Tile last_bomb{-1, -1};
    uint64_t last_reset_until{};
    Tile reset_bomb{-1, -1};
    uint64_t reset_until{};
    bool reset_sent{}, replace{};
    size_t opening_crew{};
    struct Breakout {
        uint32_t pilot{};
        Tile bomber{-1, -1}, swimmer{-1, -1};
        Flight hop;
        std::vector<Tile> span, row;
        uint64_t deadline{};
    } relief;
    std::vector<Breakout> breakouts;
    uint32_t active_pilot{};
    bool pilot(uint32_t id) const;
    bool advance(Breakout& job, const BotView& v, GatedOrders& out);
    bool clear_bridge(const BotView& v, GatedOrders& out);
    std::vector<Tile> second_lane;
    bool long_entry() const {
        return home_span.size() > 1 && home_span.back().chebyshev_dist(home_span[home_span.size() - 2]) == 1;
    }
    bool wide(const BotView& v) const;
    bool widen(const BotView& v, GatedOrders& out);
    bool return_lane{};
    size_t outbound{};
    uint64_t next_widen{};
    void plan_breakout(const BotView& v);
    bool breakout(const BotView& v, GatedOrders& out);
    bool vault_orders(const BotView& v, GatedOrders& out);
    bool vault(const BotView& v, GatedOrders& out, const AntView& a);
    bool relay(const BotView& v, GatedOrders& out, const AntView& carrier);
    bool regroup(const BotView& v, const AntView& a);
    bool safe_launch(const BotView& v, const AntView& a, Tile bomb) const;
    IslandInfo islands;
    std::map<uint32_t, Member> members;
    SquadPhase phase{SquadPhase::Assemble};
    uint64_t march_again{};
    uint32_t target{};
    uint32_t solo_actor{}, solo_target{};
    uint64_t solo_tick{};
    std::map<Type, uint64_t> pickup_after;
    Tile rally{-1, -1};
    Tile raid{-1, -1};
    Tile bridge{-1, -1};
    Tile mine{-1, -1};
    Tile fire{-1, -1};

    void command(const BotView& v);
    Budget demand{};
    void allocate(const BotView& v, Budget budget);
    bool valid_click(const BotView& v, const Intent& intent) const;
    bool resolve_click(const BotView& v, Intent& intent, bool* detoured = nullptr) const;
    bool issue(const BotView& v, GatedOrders& out, Intent intent, const Orders* batch = nullptr);
    void run(const BotView& v, GatedOrders& out);
    Role assignment(uint32_t id) const;
    bool island_orders(const BotView& v, GatedOrders& out);
    bool deposit(const BotView& v, GatedOrders& out);
    bool pursue(const BotView& v, GatedOrders& out, const std::vector<const AntView*>& fighters);
    bool combat(const BotView& v, GatedOrders& out);
    bool release_thief(const BotView& v, GatedOrders& out, const AntView& a, Member& m);
    bool thief(const BotView& v, GatedOrders& out, const AntView& a, Member& m);
    bool bomber(const BotView& v, GatedOrders& out, const AntView& a, Member& m);
    bool swimmer(const BotView& v, GatedOrders& out, const AntView& a, Member& m);
    bool firefighter(const BotView& v, GatedOrders& out, const AntView& a, Member& m);
    bool cast(const BotView& v, GatedOrders& out, const AntView& a, Member& m, Tile site, Action action);
    bool pickup(const BotView& v, GatedOrders& out);
    bool dispatch_task(Task& task, const BotView& v, GatedOrders& out);
    bool dispatch_explore(const BotView& v, GatedOrders& out);
    void economy(const BotView& v, GatedOrders& out);
    static HarvestTask::Params harvesting();   // HarvestTask's CommanderBot settings
    Owner harvest_owner(const BotView& v, const AntView& a, const Member& m) const;   // economy()'s one owner per ant

    // ---- Issue #701: the look's shared enemy snapshot (commander_threats.cpp) ----
    // The enemy ants (not ours, not the ally's) in v.others() order, filtered once per look at the top of run().
    // The snapshot checks that it belongs to this very view and tick, and refreshes itself if not.
    enum ThreatFilter : uint8_t {
        kAnyEnemy = 0,
        kFighters = 1,       // Combat Ants only
        kSkipHats = 2,       // not one standing on a power-up hat (it cannot be hurt there)
        kSkipEntering = 4,   // not one walking into its hill
        kSkipMound = 8,      // not one on a hill mound (a mound cannot be attacked)
        kTargetable = kSkipHats | kSkipEntering | kSkipMound,
    };
    struct Threats {
        std::vector<const AntView*> enemies;
        const BotView* view{};
        const AntView* data{};
        size_t count{};
        uint64_t tick{};
    };
    mutable Threats threats;
    void look_threats(const BotView& v) const;
    const std::vector<const AntView*>& enemies(const BotView& v) const;
    bool threat_ok(const BotView& v, const AntView& e, uint8_t filter) const;
    bool enemy_near(const BotView& v, Tile t, int32_t radius, uint8_t filter = kAnyEnemy) const;
    template <class Pred> bool any_enemy(const BotView& v, Pred pred) const {
        for (const AntView* e : enemies(v)) if (pred(*e)) return true;
        return false;
    }

    // ---- Issue #701: State::run()'s explicit priority table (commander_steps.cpp) ----
    // Each step either ends the look (true: it issued the look's click, or it owns the rest of the look) or passes
    // to the next step (false). The tables list the steps in priority order.
    using Step = bool (State::*)(const BotView&, GatedOrders&);
    struct StepRow { const char* name; Step step; };
    bool run_steps(const StepRow* rows, size_t count, const BotView& v, GatedOrders& out);
    bool step_heal(const BotView& v, GatedOrders& out);
    bool step_lost_target(const BotView& v, GatedOrders& out);
    bool step_brawl(const BotView& v, GatedOrders& out);
    bool step_hop(const BotView& v, GatedOrders& out);
    bool step_repair_first(const BotView& v, GatedOrders& out);
    bool step_escort_pickup(const BotView& v, GatedOrders& out);
    bool step_repair(const BotView& v, GatedOrders& out);
    bool step_reflexes(const BotView& v, GatedOrders& out);
    bool step_punish_rush(const BotView& v, GatedOrders& out);
    bool step_guard_hill(const BotView& v, GatedOrders& out);
    bool step_claim_adjacent(const BotView& v, GatedOrders& out);
    bool step_team_support(const BotView& v, GatedOrders& out);
    bool step_ally_defense(const BotView& v, GatedOrders& out);
    bool step_assist(const BotView& v, GatedOrders& out);
    bool step_breakout(const BotView& v, GatedOrders& out);
    bool step_pilot_hold(const BotView& v, GatedOrders& out);
    bool step_clear_bridge(const BotView& v, GatedOrders& out);
    bool step_connected(const BotView& v, GatedOrders& out);
    bool step_headon(const BotView& v, GatedOrders& out);
    bool step_bank_connected(const BotView& v, GatedOrders& out);
    bool step_swimmer_reinforce(const BotView& v, GatedOrders& out);
    bool step_widen(const BotView& v, GatedOrders& out);
    bool step_extend_crossing(const BotView& v, GatedOrders& out);
    bool step_cargo_guard(const BotView& v, GatedOrders& out);
    bool step_ferry(const BotView& v, GatedOrders& out);
    bool step_economy(const BotView& v, GatedOrders& out);
    bool step_team_supplies(const BotView& v, GatedOrders& out);
    bool step_utility(const BotView& v, GatedOrders& out);
    bool step_reset_trapped(const BotView& v, GatedOrders& out);
    bool step_pocket(const BotView& v, GatedOrders& out);
    bool step_drown(const BotView& v, GatedOrders& out);
    bool step_hunt_torch(const BotView& v, GatedOrders& out);
    bool step_hunt(const BotView& v, GatedOrders& out);
    bool step_free_thieves(const BotView& v, GatedOrders& out);
    bool step_finish(const BotView& v, GatedOrders& out);
    bool step_lockout_hold(const BotView& v, GatedOrders& out);
    bool step_route_food(const BotView& v, GatedOrders& out);
    bool step_loaded_pilot(const BotView& v, GatedOrders& out);
    bool step_sealed(const BotView& v, GatedOrders& out);
    bool step_deposit(const BotView& v, GatedOrders& out);
    bool step_island_orders(const BotView& v, GatedOrders& out);
    bool step_long_haul(const BotView& v, GatedOrders& out);
    bool step_combat(const BotView& v, GatedOrders& out);
    bool step_contest_harvest(const BotView& v, GatedOrders& out);
    bool step_playbook_guard(const BotView& v, GatedOrders& out);
    bool step_bomber_meta(const BotView& v, GatedOrders& out);
    bool step_specialists(const BotView& v, GatedOrders& out);
    bool step_hatch(const BotView& v, GatedOrders& out);
    bool step_pickup(const BotView& v, GatedOrders& out);
    // Phase 16: the Cheerio reserve, water knockback and a squad that never waits.
    static constexpr uint16_t kReserveValue = 30;
    bool reserve_pile(const BotView& v, const PileInfo& info) const;
    bool reserve_released(const BotView& v) const;
    bool keep_reserve(const BotView& v, GatedOrders& out);
    struct Aim {
        uint32_t ant{}, enemy{};
        Tile stand{-1, -1};
        uint64_t until{};
    } aim;
    Tile drown_stand(const BotView& v, const AntView& a, const AntView& e) const;
    bool drown(const BotView& v, GatedOrders& out, const std::vector<const AntView*>& fighters);
    std::vector<const AntView*> drown_fighters(const BotView& v);

    // Phase 18: adaptive playbooks (commander_playbooks.cpp) and their sites (commander_routes.cpp).
    Playbook book{Playbook::Raid};
    std::array<uint64_t, 4> stalled_until{};
    uint64_t book_since{}, book_progress{}, next_scan{};
    Tile burn{-1, -1}, cut{-1, -1};      // the active playbook's site, cleared at every strategy look
    struct Sites {
        Tile burn{-1, -1}, cut{-1, -1};
        std::vector<Tile> burns;          // the best burn sites, best first
        int32_t burn_score{}, cut_gain{}, traffic{};
        uint8_t enemy{sim::MAX_PLAYERS};
    } sites;
    struct Tally {
        int32_t score{}, enemies{}, combat{}, fire{}, bombers{};
        uint64_t fires{}, bombs{};
    } tally;
    int32_t book_kills{}, book_losses{};
    bool booked{};
    bool playbooks_on(const BotView& v) const;
    void scan_sites(const BotView& v);
    bool site_ok(const BotView& v, Tile t) const;
    void choose_playbook(const BotView& v);
    void apply_playbook(const BotView& v, Budget& budget);
    bool hold_cheerios(const BotView& v) const;

    // Phase 19 (#681): escorted Fire Base-Burn and safer Bomber Cut-Off (commander_playbooks.cpp).
    uint64_t cut_hold_until{};            // no Cut-Off until then after a Bomber aborted from a threat
    bool enemy_fighter_near(const BotView& v, Tile t, int32_t radius) const;
    bool deep(const BotView& v, Tile t) const;   // on the enemy's half: nearer its hill than ours
    size_t escorts_near(const BotView& v, const AntView& a) const;
    bool fire_covered(const BotView& v, const AntView& a, Tile site) const;
    Tile fire_fallback(const BotView& v, const AntView& a) const;
    bool fire_hold(const BotView& v, GatedOrders& out, const AntView& a, Member& m);
    bool guard_fire(const BotView& v, GatedOrders& out, const AntView& a, Member& m);
    bool playbook_guard(const BotView& v, GatedOrders& out);

    // Phase 20 (#683): 2v2 team coordination and the early rush guard (commander_team.cpp).
    bool team_on(const BotView& v) const;
    bool ally_claims(const BotView& v, Tile t, int32_t own) const;
    void yield_hat(Tile t);
    void team_food(const BotView& v);
    bool ally_defense(const BotView& v, GatedOrders& out);
    int32_t ally_strength(const BotView& v, Tile t, int32_t radius) const;
    int32_t enemy_strength(const BotView& v, Tile t, int32_t radius) const;
    bool team_focus(const BotView& v, GatedOrders& out, const std::vector<const AntView*>& fighters, const AntView& victim);
    bool rushing(const BotView& v) const { return v.tick() < rush_until; }
    void watch_rush(const BotView& v);
    bool punish_rush(const BotView& v, GatedOrders& out);
    struct Gap { int32_t distance{}; uint64_t at{}; };
    std::map<uint32_t, Gap> rush_gaps;    // enemy fighter -> its distance to our hill, sampled every 40 ticks
    std::set<uint32_t> rushers;
    std::set<uint32_t> yielded_piles;
    std::set<std::pair<int32_t, int32_t>> yielded_hats;
    uint64_t rush_until{}, ally_defend_after{}, punish_after{};

    // Phase 21 (#689): Bomber meta (commander_bomber.cpp) and Fire Ant lock (commander_torch.cpp).
    bool meta_bombs(const BotView& v) const;
    bool bomber_free(const BotView& v) const;
    bool bomber_hat(const BotView& v, const PowerUpView& p) const;
    bool on_lane(Tile t) const;
    void plan_perimeter(const BotView& v);
    Tile fight_site(const BotView& v, const AntView& a) const;
    bool bomber_meta(const BotView& v, GatedOrders& out);
    bool torch_absent(const BotView& v, uint8_t enemy) const;
    std::vector<Tile> lock_ring(const BotView& v, uint8_t enemy) const;
    void plan_lock(const BotView& v, Budget& budget);
    bool torch(const BotView& v, GatedOrders& out, const AntView& a, Member& m);
    bool relight_due(const BotView& v, const std::vector<Tile>& ring) const;
    bool torch_standby(const BotView& v, GatedOrders& out, const AntView& a, Member& m);
    bool torch_at_ring(const AntView& a) const;
    bool hunt_torch(const BotView& v, GatedOrders& out);
    std::vector<Tile> perimeter, lock;    // the perimeter sites; the open tiles of the active lock
    // Phase 24.1: the ring of a shut lock whose Fire Ant stands by (relight_due), and the lock walls we have lit.
    std::vector<Tile> lock_hold, lock_lit;
    bool lock_burning{};                  // the active lock's ring already has a wall burning: its Fire Ant stays
    static constexpr int32_t kStandbyTiles = 3;   // how far off the ring the Fire Ant stands by
    std::vector<uint8_t> lane_mask;       // tiles within bomb_lane_gap of our busiest walks
    size_t lane_width{}, perimeter_piles{};
    bool locking{};
    bool enemy_hill_locked{};             // Phase 26.3: at least one enemy hill's lock ring is currently shut
    Tile lock_guard{-1, -1};              // where an enemy Combat Ant would guard the active lock
    uint64_t next_perimeter{}, fight_bomb_after{}, torch_hunt_after{};

    // Phase 22 (#691): human-playtest fixes (commander_thief_guard.cpp, commander_torch.cpp, commander_bomber.cpp).
    bool guard_hill(const BotView& v, GatedOrders& out);
    void watch_torches(const BotView& v);
    bool torch_opening(const BotView& v, uint8_t enemy) const;
    bool grab_bomber(const BotView& v, GatedOrders& out);
    std::array<uint8_t, sim::MAX_PLAYERS> enemy_torches{};   // the enemy team's living Fire Ants at the last look
    std::array<bool, sim::MAX_PLAYERS> torch_lost{};         // we saw that team lose a Fire Ant
    uint64_t guard_after{};
    // Phase 22.1: the minimap approach radar. Every visible enemy ant's Chebyshev distance to our raid tile at the last
    // look, keyed by ant id (an ordered map: the iteration order never depends on a hash). `closing` holds while the
    // ant's last move took it nearer; an ant that has not moved for kStillTicks counts as hovering.
    struct Closing { int32_t d{}; Tile tile{-1, -1}; bool closing{}; uint64_t moved{}; };
    std::map<uint32_t, Closing> radar;
    void track_approach(const BotView& v, Tile raid_tile);

    // Phase 23 (#699): zero-idle Combat Ants (commander_combat_food.cpp) and enemy-base mines (commander_base_bomb.cpp).
    bool leash_on(const BotView& v) const;                        // combat_harvest acts: Score play on open ground
    bool leashed(const BotView& v, const AntView& a) const;      // an enemy within combat_leash of this Combat Ant
    bool squad_free(const BotView& v, const AntView& a) const;   // a squad Combat Ant with no fight near goes to food
    bool food_fighter(const BotView& v, const AntView& a) const; // a free Combat Ant that harvests where the enemy does
    int32_t contest_pile(const BotView& v, const AntView& a) const;   // the pile it works (-1: HarvestTask decides)
    bool contest_harvest(const BotView& v, GatedOrders& out);
    Tile base_site(const BotView& v, const AntView& a, uint8_t& enemy) const;
    bool base_abort(const BotView& v, GatedOrders& out);
    bool base_threat(const BotView& v, Tile t) const;            // Phase 23.1: an enemy Combat/Fire Ant or a crowd of 3 near t
    bool contest_held(const BotView& v, uint32_t ant) const;     // contest_harvest backs off this ant for now
    Tile base_target{-1, -1};                                    // the site the Bomber walks to
    uint64_t base_hold_until{};                                  // no base mine until then after an abort

    // Phase 24 (#703): contested-midfield-first harvesting (commander_midfield.cpp).
    struct PileForces { int64_t prey{}, guards{}, ours{}; };     // enemy non-fighters (carriers twice), enemy and own+ally Combat Ants
    PileForces pile_forces(const BotView& v, Tile anchor, int32_t radius, uint32_t skip) const;   // shared with contest_pile
    bool midfield_on(const BotView& v) const;                    // the knob's seats, Score play on open land, the crew hatched
    bool midfield_hot(const BotView& v, const PileView& p) const;   // more enemy Combat Ants than our escorts at the pile
    void midfield(const BotView& v);                             // HarvestTask's priority piles and hot-pile limits
    bool midfield_applied{};                                     // the last look set them (an off look restores assess_food's)

    // Phase 25 (#711): hole rings kept alive (commander_ring.cpp).
    enum class RingSide : uint8_t { None, Home, Ally };
    RingSide ring_side{RingSide::None};                          // the hole ring our Fire Ant keeps (set at each strategy look)
    bool ally_wall{};                                            // ring_thefts 0: the ally's hole ring burned once (the ally wants it)
    int32_t ally_last_score{};                                   // the ally's score at the last look
    unsigned ally_thefts{};                                      // thefts seen at the ally's hole
    void watch_ally_hole(const BotView& v);                      // every look: count them
    bool ring_on(const BotView& v) const;                        // ring_keep acts for this seat and mode
    bool ally_ring_on(const BotView& v) const;                   // ally_ring acts (2v2 Score play on open land)
    bool lock_refresh_on(const BotView& v) const;                // ring_lock acts for this seat
    bool ring_due(const BotView& v, const std::vector<Tile>& ring, uint32_t lead) const;   // a wall dies within refresh + lead
    void plan_ring(const BotView& v, Budget& budget);
    RingSide pick_ring(const BotView& v, Budget& budget);
    // Light the ring's out walls, put out a dying one the Fire Ant stands beside, else walk it beside the next to die.
    bool ring_work(const BotView& v, GatedOrders& out, const AntView& a, Member& m, const std::vector<Tile>& ring, Tile centre);
    bool keep_ring(const BotView& v, GatedOrders& out);
    bool step_ring(const BotView& v, GatedOrders& out);

    // Phase 26 (#724): Tier-1 Survival & Recovery (commander_survival.cpp).
    bool static_map_open{};                                      // tick-0 map has >=1 statically reachable pile
    bool fire_caged{};                                           // live fire walls cut off home.starts (distinct from static sealed)
    bool cage_alert{};                                           // enemy Fire Ant actively lighting walls near home.entrance
    uint32_t cage_caster{};                                      // enemy Fire Ant building a cage near home
    Tile cage_breach_tile{-1, -1};                               // best blocking fire tile to extinguish to open home
    std::set<std::pair<int32_t, int32_t>> known_home_fires;      // non-east fire walls seen within 6 tiles of home
    std::vector<std::pair<uint64_t, Tile>> recent_home_fires;    // newly lit non-east fire walls near home in last 300 ticks
    bool last_issue_detoured{};                                  // true when issue() substituted a BombDetour waypoint
    uint32_t pending_attack_target{};                            // enemy id targeted by the in-flight GroupAttack
    uint8_t pending_attack_hp{};                                 // its HP at issue() time
    Tile pending_attack_anchor{-1, -1};                          // optional caller-supplied chase anchor
    int32_t pending_attack_leash{};                              // optional caller-supplied chase leash
    uint64_t rush_peel_after{};                                  // brief anti-spam throttle on rally moves
    uint64_t rush_peel_chain_after{};                            // Phase 26.3: fast chain-hit anti-spam guard
    uint64_t rescue_after{};                                     // Phase 26.4: anti-spam throttle on friendly-ant rescue clicks
    uint64_t home_invasion_until{};                              // Phase 26.3: suppress economy stealing home rush defenders
    uint64_t shore_dodge_after{};                                // brief anti-spam throttle on shoreline dodges
    uint64_t cage_attack_after{};                                // brief anti-spam throttle on cage-alert focus-fire
    std::deque<uint64_t> recent_losses;                          // Phase 26.5b: own deaths in last 1800t (90s)
    uint64_t last_hatch_tick{};                                  // Phase 26.5b: last issued Hatch tick (anti-spiral)
    std::array<std::deque<uint64_t>, sim::MAX_PLAYERS> enemy_base_losses;     // deaths near enemy seat's hill
    std::array<uint64_t, sim::MAX_PLAYERS> enemy_base_backoff_until{};        // situational food-pivot backoff
    bool hat_camped(const BotView& v, Tile t) const;
    bool base_backoff_active(const BotView& v, uint8_t enemy_team, Tile target_tile, size_t attacking_count) const;
    bool trapped_in_fire_cage(const BotView& v, const AntView& a) const;
    bool has_walkable_neighbor(const BotView& v, Tile t) const;
    // Aligned to decision_interval=4: Worker clip 480ms (~10t) -> T_obs+4 (+4 follow_up + latency >= 9-11t);
    // Combat clip 620ms (~12.4t) -> T_obs+8 (+4 follow_up + latency >= 13-15t > 620ms, zero silent drops).
    static uint64_t prequeue_min_ticks(Type t) noexcept { return t == Type::Combat ? 8u : 4u; }
    bool fire_tile_blocked(const BotView& v, const AntView& a, Tile t) const {
        return a.type != Type::Fire && v.has_grid() && v.grid().in_bounds(t) && v.grid().has_fire_at(t);
    }
    bool approach_safe(const BotView& v, const AntView& a, const AntView& foe) const;
    Tile predicted_knock_land(const BotView& v, const AntView& e) const;
    bool can_reach_home(const BotView& v, const AntView& a) const;
    bool has_tight_home_fire_cage(const BotView& v) const;
    void update_fire_cage(const BotView& v);
    bool step_cage_breach(const BotView& v, GatedOrders& out);
    bool step_leash_chases(const BotView& v, GatedOrders& out);
    bool step_rescue_ally(const BotView& v, GatedOrders& out);
    bool step_rush_peel(const BotView& v, GatedOrders& out);
    bool rescue_ally(const BotView& v, GatedOrders& out);
    bool self_drown_exposed(const BotView& v, const AntView& a, Tile pos, int32_t enemy_radius = 4) const;
    Tile safe_shore_tile(const BotView& v, const AntView& a) const;
    bool near_enemy_hill_danger(const BotView& v, const AntView& a, const AntView* foe) const;
    bool sole_fire_vip(const BotView& v, const AntView& a) const;
    bool strategic_hatch(const BotView& v) const;
    bool ally_cage_rescue(const BotView& v, GatedOrders& out);
    bool issue_recall_or_stop(const BotView& v, GatedOrders& out, const AntView& a, Tile preferred);
};

}  // namespace ants::ai
