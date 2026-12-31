#pragma once

// The shared, bot-agnostic observer of the arena (Issue #794, Stage 1A): what every seat's ants do with the orders the engine applies, measured from the simulation alone, the
// same way for every kind of bot (CommanderBot, StandardBot, WorkerBot, the bench bots) and for a recorded replay (bot_arena --observe-replay). No bot reads it: it is a yardstick.
//
// It only reads the engine (SimulationEngine::get_unit, has_pending_path, get_ant_snapshots, which never refreshes the cached world state the bots read), so a match with the
// observer is the same match, bit for bit, as one without it (ArenaSpec::observe; tests/test_ai/test_ai_observer.cpp holds the hashes of both against each other).
//
// 1. WALK RESETS. A GroupMove or GroupAttack that reaches an ant that walks (loco action Walk, no path asked) and leaves it asking for a fresh path (its walk clip cut, a path
//    pending) RESETS the walk: the ant snaps back to its tile's centre and starts over. A person does that now and then; a click loop that does it every few ticks keeps the ant
//    on one tile. The observer counts, per ant, the resets that come without progress: the ant stands on the tile it stood on at the first reset of the streak and did no work
//    in between (an attack, a bite, a deposit, a plant, a fire, a bridge, a pick-up). A rolling window of kWindowTicks holds the streak: kWarnResets resets in it are a
//    WARNING, kBurstResets a BURST (each counted once per streak). `walk_resets` counts the rapid ones (at most kRapidTicks after the ant's previous order and on the same
//    tile as at that order) whether or not they make a streak.
//    Not counted (and counted apart as `exempt`): a timed mud/bridge chain click (a GroupMove that reaches an ant that entered its mud tile in the last kChainEntryTicks ticks),
//    a melee continuation (a GroupAttack at most 2 tiles away by an ant that attacked, or was hit, in the last kMeleeRecentTicks ticks), a knockback landing (an order at most
//    1 tile away within kKnockRecentTicks ticks of a flinch, knockback or stun), a carrier's doorway (an ant that holds food or loot ordered next to its own hill), and a
//    survival escape (an ant of at most kSurvivalHp hp ordered closer to its hill, or one that stands in water or beside a fire). A Stop is never a reset. The priority of an
//    order is not known here, so it exempts nothing.
// 2. STALLS OF 40 TICKS. A living ant that tries to go somewhere (it walks, it shows the can't-go clip, or a path is pending) and stays on one tile for kStallTicks ticks
//    without doing any work is a stall (one per ant and span; the ticks are the ant-ticks of the span from its start). An ant that queues for its hill is not trying to go.
// 3. THE BANK SPLIT. A seat's banked points (ScoreLedger) are its deposits at the hill; BankSplit tells the food from the loot: an ant that held something at one sample and
//    holds nothing (and lives) at the next deposited it, and the engine's own steal flag (AntUnit::is_thief_steal) says which it was. A thief's debt (a negative loot) is
//    counted apart: it lowers the score. ScoreLedger sees only the change of a score between two samples, so a deposit and a raid on the same seat in the same tick net out
//    there; `netted` counts the deposits it missed that way, so that food + steal == banked + netted holds exactly in a Highest Score match (in 187 a kill is a point and no food).

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "ants_sim/command.hpp"
#include "ants_sim/sim_engine.hpp"

namespace ants::ai {

struct BotTraceDecision;

class MovementObserver {
public:
    static constexpr uint64_t kWindowTicks = 40;
    static constexpr uint64_t kRapidTicks = 10;
    static constexpr size_t kWarnResets = 3;
    static constexpr size_t kBurstResets = 4;
    static constexpr uint64_t kStallTicks = 40;
    static constexpr uint64_t kChainEntryTicks = 2;
    static constexpr uint64_t kMeleeRecentTicks = 20;
    static constexpr uint64_t kKnockRecentTicks = 10;
    static constexpr uint16_t kSurvivalHp = 5;
    static constexpr size_t kMaxEpisodes = 256;
    static constexpr uint64_t kFlipWindowTicks = 120;
    static constexpr uint64_t kSpecialWindowTicks = 120;
    static constexpr uint64_t kSpecialRepeatTicks = 40;
    static constexpr uint64_t kReaimTicks = 24;
    static constexpr uint64_t kBackoffWindowTicks = 24;

    enum class Exempt : uint8_t { None = 0, Chain, Melee, Knockback, Doorway, Survival, Count };

    struct Seat {
        uint32_t walk_resets{0};               // the rapid zero-tile resets (see the top of the file)
        uint32_t walk_reset_events{0};         // every reset that counts (rapid or not)
        uint32_t walk_reset_warnings{0};       // streaks that reached kWarnResets resets in kWindowTicks
        uint32_t walk_reset_bursts{0};         // ... and kBurstResets
        uint32_t walk_reset_exempt{0};         // resets that an exemption took out
        std::array<uint32_t, static_cast<size_t>(Exempt::Count)> exempt_by{};
        uint32_t stalls_40t{0};
        uint64_t stalls_40t_ticks{0};
        // Extended Commander R5 order-arbitration counters (separate from historical walk_reset / stalls_40t fields)
        uint32_t order_flips{0};               // A->B->A within kFlipWindowTicks without meaningful progress
        uint32_t special_pingpong{0};          // 3+ unfinished GroupSpecial orders across >=2 tiles within kSpecialWindowTicks
        uint32_t special_repeats{0};           // same unchanged GroupSpecial objective repeated within kSpecialRepeatTicks
        uint32_t reaim_same_victim{0};         // same-victim walking GroupAttack reset within kReaimTicks without valid continuation
        uint32_t blocked_retry{0};             // repeated unchanged static rejection inside kBackoffWindowTicks
        uint32_t special_commit_rejects{0};    // GroupSpecial commit-hold rejections (counted apart from blocked_retry)
        uint32_t unreasoned_interrupts{0};     // live commitment replaced with InterruptReason::None
    };
    /// A streak that reached a warning: the ant, its tile, the ticks of its first and last reset and how many resets it held
    struct Episode {
        uint8_t seat{0};
        uint32_t ant{0};
        int32_t x{0}, y{0};
        uint64_t first{0};
        uint64_t last{0};
        uint32_t resets{0};
        bool burst{false};
    };

    /// Just before the engine applies `c` (the arena's sinks and the replay loop call it)
    void before_command(sim::SimulationEngine& sim, const sim::Command& c);
    /// Just after the engine applied `c`
    void after_command(sim::SimulationEngine& sim, const sim::Command& c);
    /// After every tick (the arena: once the bots looked; a replay: after the tick)
    void after_tick(const sim::SimulationEngine& sim);
    /// Optional read-only decision telemetry hook (populates blocked_retry, special_commit_rejects, unreasoned_interrupts)
    void observe_decision(const BotTraceDecision& d);

    const Seat& seat(uint8_t s) const noexcept { return seats_[s < sim::MAX_PLAYERS ? s : 0]; }
    const std::vector<Episode>& episodes() const noexcept { return episodes_; }

private:
    struct Before {
        uint32_t id{0};
        bool walking{false};
        sim::TileCoord tile{};
    };
    struct BeforeExt {
        uint32_t id{0};
        bool walking{false};
        sim::TileCoord tile{};
        uint32_t victim_id{0};
        sim::UnitState victim_state{sim::UnitState::Idle};
        uint8_t world_mask{0};
    };
    struct OrderKey {
        sim::CommandType type{sim::CommandType::None};
        int32_t x{0};
        int32_t y{0};
        uint32_t victim{0};
        bool operator==(const OrderKey& o) const noexcept { return type == o.type && x == o.x && y == o.y && victim == o.victim; }
        bool operator!=(const OrderKey& o) const noexcept { return !(*this == o); }
    };
    struct OrderRec {
        uint64_t tick{0};
        OrderKey key{};
        sim::TileCoord ant_tile{};
        uint32_t work_seq{0};
    };
    struct SpecialRec {
        uint64_t tick{0};
        sim::TileCoord tile{};
        uint8_t world_mask{0};
        uint32_t special_work_seq{0};
    };
    struct StaticRejectRec {
        bool valid{false};
        uint64_t tick{0};
        sim::CommandType type{sim::CommandType::None};
        int32_t x{0};
        int32_t y{0};
        const char* reason{nullptr};
    };
    struct Track {
        bool seen{false};
        uint64_t last_order{0};
        bool has_order{false};
        sim::TileCoord order_tile{};
        std::vector<uint64_t> streak;
        sim::TileCoord streak_tile{};
        bool work{false};                      // work since the streak began
        bool warned{false};
        bool bursted{false};
        size_t episode{0};                     // 1 + index into episodes_ (0: none)
        uint64_t last_attack{0};
        bool attacked{false};
        uint64_t last_knock{0};
        bool knocked{false};
        sim::TileCoord tile{};
        uint64_t tile_since{0};
        sim::TileCoord stall_tile{};
        uint64_t stall_since{0};
        bool stalling{false};
        bool stall_counted{false};
        // Extended tracking (never read by historical walk_reset / stalls_40t counters)
        uint32_t work_seq{0};
        uint32_t special_work_seq{0};
        uint32_t attack_work_seq{0};
        bool has_last_attack_cmd{false};
        uint64_t last_attack_cmd{0};
        uint32_t last_attack_victim{0};
        uint32_t last_attack_work_seq{0};
        std::vector<OrderRec> order_hist;
        std::vector<SpecialRec> specials;
        StaticRejectRec last_static_reject;
    };
    Track& track(uint32_t id);
    Exempt exemption(sim::SimulationEngine& sim, const sim::AntUnit& u, sim::TileCoord at, const Track& t, const sim::Command& c, uint64_t now) const;
    std::array<Seat, sim::MAX_PLAYERS> seats_{};
    std::vector<Track> tracks_;                // by ant id
    std::vector<Before> before_;
    std::vector<BeforeExt> before_ext_;
    std::vector<Episode> episodes_;
};

/// The split of the banked points (see the top of the file); sampled where ScoreLedger is
class BankSplit {
public:
    /// Before the first tick (the scores and hatch counts it starts from)
    void start(const sim::SimulationEngine& sim);
    void sample(sim::SimulationEngine& sim);
    uint32_t food(uint8_t team) const noexcept { return team < sim::MAX_PLAYERS ? food_[team] : 0u; }
    uint32_t steal(uint8_t team) const noexcept { return team < sim::MAX_PLAYERS ? steal_[team] : 0u; }
    uint32_t debt(uint8_t team) const noexcept { return team < sim::MAX_PLAYERS ? debt_[team] : 0u; }
    uint32_t netted(uint8_t team) const noexcept { return team < sim::MAX_PLAYERS ? netted_[team] : 0u; }

private:
    struct Held {
        uint8_t team{0};
        bool held{false};
        bool steal{false};
        int32_t amount{0};
    };
    std::vector<Held> held_;                   // by ant id
    std::array<uint32_t, sim::MAX_PLAYERS> food_{};
    std::array<uint32_t, sim::MAX_PLAYERS> steal_{};
    std::array<uint32_t, sim::MAX_PLAYERS> debt_{};
    std::array<uint32_t, sim::MAX_PLAYERS> netted_{};
    std::array<int32_t, sim::MAX_PLAYERS> last_score_{};
    std::array<uint32_t, sim::MAX_PLAYERS> last_hatched_{};
};

/// A command and the engine tick at which it is applied (a replay's turn)
struct TimedCommand {
    uint64_t tick{0};
    sim::Command command;
};

/// Plays `commands` into `sim` (initialised, at tick 0) the way a replay does, with the observer and the bank split (started here) watching: for every tick t from 0 to `ticks` - 1 the
/// commands of tick t are applied, then the engine ticks. `after_tick` (optional) is called after every tick and may stop the run by returning false (a replay's hash check).
/// Commands must be in tick order. Returns the number of ticks played.
uint64_t observe_commands(sim::SimulationEngine& sim, const std::vector<TimedCommand>& commands, uint64_t ticks, MovementObserver& observer, BankSplit& bank,
                          const std::function<bool(const sim::SimulationEngine&)>& after_tick = {});

}  // namespace ants::ai
