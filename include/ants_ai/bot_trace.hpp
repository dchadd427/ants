#pragma once

// Deterministic, read-only decision telemetry for computer players (docs/BOT_TACTICS.md, "Decision telemetry (--bot-trace)").
//
// Zero-overhead-when-off contract:
//   - BotContext::trace, BotController::set_trace_sink(), and ArenaSpec::trace default to nullptr.
//   - When nullptr, bots and the controller run zero trace formatting, zero trace allocations, and zero extra branches on the hot path.
//   - When non-null, tracing is strictly read-only: it never consumes RNG, never mutates simulation or bot task state, and never alters
//     any command, ordering, timing, or state hash.
//
// Output format: one deterministic JSON object per line (JSONL) with record types:
//   "look"     per-look tactical snapshot (phases, standing, wants, per-ant tasks/HP/retreat state, task transitions, candidate signals, proposed intents)
//   "suppress" an intent dropped internally inside StandardBot (reach_guard, refusal_memory, score_discipline_*) with exact reason code
//   "command"  command fate emitted by BotController (sent, filtered, expired, pruned, superseded, rejected) with exact reason code
//   "decision" CommanderBot click provenance (Issue #794): the step of the look that proposed the click, the ants it proposed and the ants it admitted, the outcome and
//              its reason, the target, the urgency and follow-up flags, the defend_until clock, and for a power-up click the path that authorised it

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "ants_sim/ant_unit.hpp"
#include "ants_sim/command.hpp"
#include "ants_sim/game_mode.hpp"

namespace ants::sim {
class SimulationEngine;
}  // namespace ants::sim

namespace ants::ai {

struct Intent;

/// Abstract JSONL destination for bot decision telemetry.
class BotTraceSink {
public:
    virtual ~BotTraceSink() = default;
    /// Receives one complete, newline-free JSON object string.
    virtual void write_line(std::string_view json_line) = 0;
};

/// In-memory sink collecting JSONL lines (for unit tests and programmatic inspection).
class MemoryBotTraceSink final : public BotTraceSink {
public:
    void write_line(std::string_view json_line) override { lines_.emplace_back(json_line); }
    const std::vector<std::string>& lines() const noexcept { return lines_; }
    void clear() noexcept { lines_.clear(); }

private:
    std::vector<std::string> lines_;
};

/// File-backed JSONL sink writing one JSON record per line (LF line endings, deterministic ASCII).
class FileBotTraceSink final : public BotTraceSink {
public:
    FileBotTraceSink();
    explicit FileBotTraceSink(const std::string& path);
    ~FileBotTraceSink() override;
    FileBotTraceSink(const FileBotTraceSink&) = delete;
    FileBotTraceSink& operator=(const FileBotTraceSink&) = delete;

    bool open(const std::string& path);
    void close();
    bool ok() const noexcept;
    const std::string& error() const noexcept { return error_; }
    uint64_t lines_written() const noexcept { return lines_written_; }

    void write_line(std::string_view json_line) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::string error_;
    uint64_t lines_written_{0};
};

struct BotTraceAnt {
    uint32_t id{0};
    sim::AntType type{sim::AntType::Worker};
    int32_t x{0};
    int32_t y{0};
    uint8_t hp{0};
    bool holding{false};
    uint32_t task_id{0};
    const char* task_name{"none"};
    const char* prev_task_name{"none"};
    bool retreat{false};
};

struct BotTraceTransition {
    uint32_t ant_id{0};
    const char* from_task{"none"};
    const char* to_task{"none"};
    uint8_t hp{0};
    int32_t x{0};
    int32_t y{0};
};

struct BotTraceIntent {
    sim::CommandType type{sim::CommandType::None};
    uint8_t priority{1};
    std::vector<uint32_t> ants;
    int32_t x{0};
    int32_t y{0};
    bool pickup{false};
    bool follow_up{false};
    bool volley{false};
    uint32_t chain{0};
    const char* owner_task{"none"};
};

struct BotTraceStanding {
    int32_t leader{-1};
    int32_t leader_score{0};
    bool behind{false};
    bool ahead{false};
    int32_t deficit{0};
    uint32_t pressure{0};
    uint8_t tier{0};
    uint8_t war{0};
    bool guard{false};
};

struct BotTraceCandidates {
    uint32_t wall_keeper{0};
    bool raids_launching{false};
    uint32_t active_raids{0};
    uint32_t active_fights{0};
    uint32_t active_heals{0};
    uint32_t active_thief_guards{0};
    uint32_t active_opportunities{0};
    uint32_t fight_plan_engagements{0};
    uint32_t fight_plan_skipped{0};
    uint32_t fight_plan_pulls{0};
    uint32_t low_hp_ants{0};
    uint32_t retreating_ants{0};
};

struct BotTraceLook {
    uint64_t tick{0};
    uint8_t seat{0};
    const char* kind{"standard"};
    const char* level{"medium"};
    const char* style{"random"};
    sim::GameMode game_mode{sim::GameMode::HighestScore};
    int32_t score{0};
    uint32_t eggs{0};
    uint64_t ticks_left{0};
    uint32_t surplus{0};
    std::vector<const char*> phases;
    BotTraceStanding standing;
    std::array<uint8_t, 6> wants{};
    std::vector<BotTraceAnt> ants;
    std::vector<BotTraceTransition> transitions;
    BotTraceCandidates candidates;
    std::vector<BotTraceIntent> proposed;
};

/// One click that a CommanderBot step proposed (State::issue), admitted or not
struct BotTraceDecision {
    uint64_t tick{0};
    uint8_t seat{0};
    const char* step{"none"};                  // the row of the look's step table that proposed it
    const char* outcome{"admitted"};           // "admitted" or "rejected"
    const char* reason{"ok"};                  // why it was rejected (the resolve_click reasons, "look_busy", "chain"), "ok" when admitted
    sim::CommandType type{sim::CommandType::None};
    int32_t x{0};
    int32_t y{0};
    std::vector<uint32_t> proposed;
    std::vector<uint32_t> admitted;            // empty when rejected
    uint8_t priority{1};
    bool follow_up{false};
    bool volley{false};
    uint32_t chain{0};
    bool pickup{false};
    const char* pickup_path{""};               // for a power-up click: "pickup", "claim_adjacent", "utility", "team_supplies", "grab_bomber", or the step that proposed it
    const char* interrupt_reason{"none"};      // closed InterruptReason name when replacing an active commitment ("none" otherwise)
    bool detoured{false};
    uint64_t defend_until{0};
    bool defending{false};                     // tick < defend_until
};

const char* bot_trace_task_name(uint32_t task_id) noexcept;
const char* bot_trace_cmd_name(sim::CommandType type) noexcept;
const char* bot_trace_ant_type_name(sim::AntType type) noexcept;
const char* bot_trace_priority_name(uint8_t priority) noexcept;
const char* bot_trace_filter_reason(const sim::SimulationEngine& sim, uint8_t seat, const Intent& in);

void emit_bot_trace_look(BotTraceSink& sink, const BotTraceLook& look);
void emit_bot_trace_suppress(BotTraceSink& sink, uint64_t tick, uint8_t seat, const char* reason, const sim::Command& cmd);
void emit_bot_trace_command(BotTraceSink& sink, uint64_t tick, uint8_t seat, const char* fate, const char* reason, const sim::Command& cmd);
void emit_bot_trace_replay_cmd(BotTraceSink& sink, uint64_t tick, uint8_t seat, const char* status, const sim::Command& cmd);
void emit_bot_trace_decision(BotTraceSink& sink, const BotTraceDecision& d);

}  // namespace ants::ai
