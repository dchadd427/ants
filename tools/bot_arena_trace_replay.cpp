// Post-match / replay diagnostic mode for bot_arena (--trace-replay FILE).
//
// Plays a recorded .antsrep match on the real SimulationEngine (checking every periodic & final state hash) while running a
// strictly read-only shadow BotController on the selected seat(s) with a no-op CommandSink. Emits deterministic JSONL decision
// telemetry ("look", "suppress", "command", plus "replay_cmd" for the actual recorded commands issued by traced seats) to
// --bot-trace FILE or stdout without ever mutating the replayed simulation state.
//
// --observe-replay FILE plays a recorded .antsrep the same way (every hash checked) with the shared arena observer watching (include/ants_ai/arena_observer.hpp: walk resets,
// 40-tick stalls, the bank split) and no bot at all, and prints one JSON object: per seat the observer's counters, the banked points (ScoreLedger) and the final score, and the
// walk-reset streaks that reached a warning.

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "ants_ai/arena.hpp"
#include "ants_ai/arena_observer.hpp"
#include "ants_ai/bot_controller.hpp"
#include "ants_ai/bot_trace.hpp"
#include "ants_assets/lvl_parser.hpp"
#include "ants_replay/player.hpp"
#include "ants_replay/replay.hpp"
#include "ants_sim/sim_engine.hpp"
#include "ants_test_paths.hpp"
#include "bot_arena_internal.hpp"
#include "library_guard.hpp"

namespace ants::arena {

namespace {

class FileStreamTraceSink final : public ants::ai::BotTraceSink {
public:
    explicit FileStreamTraceSink(FILE* stream) : stream_(stream) {}
    void write_line(std::string_view json_line) override {
        if (stream_ == nullptr) return;
        std::fwrite(json_line.data(), 1u, json_line.size(), stream_);
        std::fputc('\n', stream_);
        ++lines_written_;
    }
    uint64_t lines_written() const noexcept { return lines_written_; }

private:
    FILE* stream_{nullptr};
    uint64_t lines_written_{0};
};

class NullCommandSink final : public ants::sim::CommandSink {
public:
    ants::sim::CommandResult submit(const ants::sim::Command&) override {
        ants::sim::CommandResult r;
        r.status = ants::sim::CommandResult::Status::Applied;
        return r;
    }
};

const char* cmd_status_name(ants::sim::CommandResult::Status s) noexcept {
    using S = ants::sim::CommandResult::Status;
    switch (s) {
        case S::Applied: return "applied";
        case S::Ignored: return "ignored";
        case S::RejectedIssuer: return "rejected_issuer";
        case S::RejectedMalformed: return "rejected_malformed";
        case S::RejectedNotAllowed: return "rejected_not_allowed";
    }
    return "unknown";
}

bool read_replay_file(const std::string& path, std::vector<uint8_t>& bytes, std::string& why) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        why = "cannot open '" + path + "'";
        return false;
    }
    const std::streamoff size = in.tellg();
    if (size < 0 || static_cast<uint64_t>(size) > ants::replay::kMaxFileBytesWithMap) {
        why = "'" + path + "' is larger than a replay file can be";
        return false;
    }
    bytes.resize(static_cast<size_t>(size));
    in.seekg(0);
    if (size > 0) in.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!in) {
        why = "cannot read '" + path + "'";
        return false;
    }
    return true;
}

}  // namespace

int run_trace_replay(const Options& o, const std::function<std::unique_ptr<ants::ai::Bot>(const ants::ai::BotSpec&)>& factory, FILE* out, FILE* err) {
    using namespace ants;
    if (!o.bot_trace.empty() && library_guard::refused("bot_arena", "--bot-trace", o.bot_trace, {}, err)) return 2;

    std::vector<uint8_t> bytes;
    std::string why;
    if (!read_replay_file(o.trace_replay, bytes, why)) {
        std::fprintf(err, "bot_arena --trace-replay: %s\n", why.c_str());
        return 2;
    }
    replay::Replay rep;
    if (!replay::decode(bytes.data(), bytes.size(), rep, why)) {
        std::fprintf(err, "bot_arena --trace-replay: %s\n", why.c_str());
        return 1;
    }
    if (!replay::plays_here(rep.head)) {
        std::fprintf(err, "bot_arena --trace-replay: %s\n", replay::rules_refusal(rep.head).c_str());
        return 1;
    }
    if (rep.head.hash_period == 0 || rep.total_turns > replay::kMaxTurns) {
        std::fprintf(err, "bot_arena --trace-replay: replay hash period or length is out of range\n");
        return 1;
    }

    const std::string maps_dir = o.maps_dir.empty() ? (std::string(ORIGINAL_ASSETS_DIR) + "/Maps") : o.maps_dir;
    assets::LevelData level;
    if (!replay::load_map_or_embedded(rep, {maps_dir}, level, why)) {
        std::fprintf(err, "bot_arena --trace-replay: %s\n", why.c_str());
        return 1;
    }

    std::vector<ai::BotSpec> traced;
    if (o.seats_given) {
        for (const ai::BotSpec& spec : o.seats) {
            if (((static_cast<unsigned>(rep.head.roster) >> spec.seat) & 1u) == 0) {
                std::fprintf(err, "bot_arena --trace-replay: seat %u is not in replay roster\n", static_cast<unsigned>(spec.seat));
                return 2;
            }
            traced.push_back(spec);
        }
    } else {
        std::vector<uint8_t> all_active;
        std::vector<uint8_t> non_recorder;
        for (uint8_t s = 0; s < sim::MAX_PLAYERS; ++s) {
            if (((static_cast<unsigned>(rep.head.roster) >> s) & 1u) == 0) continue;
            all_active.push_back(s);
            if (s != rep.head.recorder_seat) non_recorder.push_back(s);
        }
        const std::vector<uint8_t>& chosen = non_recorder.empty() ? all_active : non_recorder;
        for (uint8_t s : chosen) {
            traced.push_back(ai::BotSpec{s, "standard", ai::Level::Hard, ai::Style::Random});
        }
    }
    if (traced.empty()) {
        std::fprintf(err, "bot_arena --trace-replay: no active seats to trace\n");
        return 2;
    }

    ai::FileBotTraceSink file_sink;
    FileStreamTraceSink stdout_sink(out);
    ai::BotTraceSink* sink = &stdout_sink;
    if (!o.bot_trace.empty()) {
        if (!file_sink.open(o.bot_trace)) {
            std::fprintf(err, "bot_arena --trace-replay: %s\n", file_sink.error().c_str());
            return 2;
        }
        sink = &file_sink;
    }

    sim::SimulationEngine engine;
    replay::begin_match(engine, rep, level, false);

    NullCommandSink null_sink;
    ai::BotController ctl(engine, rep.head.seed);
    ctl.set_trace_sink(sink);
    unsigned seat_mask = 0u;
    for (const ai::BotSpec& spec : traced) {
        std::unique_ptr<ai::Bot> bot = factory ? factory(spec) : ai::make_bot(spec);
        if (!bot) {
            std::fprintf(err, "bot_arena --trace-replay: cannot create bot for seat %u (%s)\n", static_cast<unsigned>(spec.seat), spec.kind.c_str());
            return 2;
        }
        if (!ctl.add(spec, std::move(bot), null_sink, why)) {
            std::fprintf(err, "bot_arena --trace-replay: seat %u: %s\n", static_cast<unsigned>(spec.seat), why.c_str());
            return 2;
        }
        seat_mask |= (1u << spec.seat);
    }

    const uint32_t max_turns = (o.ticks > 0 && o.ticks < rep.total_turns) ? static_cast<uint32_t>(o.ticks) : rep.total_turns;
    const uint32_t period = rep.head.hash_period;
    size_t next_cmd = 0;
    uint32_t hashes_checked = 0;
    for (uint32_t turn = 0; turn < max_turns; ++turn) {
        for (; next_cmd < rep.commands.size() && rep.commands[next_cmd].turn == turn; ++next_cmd) {
            const sim::Command& c = rep.commands[next_cmd].command;
            const sim::CommandResult res = engine.apply_command(c);
            if (c.issuer < sim::MAX_PLAYERS && ((seat_mask >> c.issuer) & 1u) != 0) {
                ai::emit_bot_trace_replay_cmd(*sink, turn, c.issuer, cmd_status_name(res.status), c);
            }
        }
        engine.tick();
        ctl.on_tick(engine);
        engine.clear_news_events();
        engine.clear_audio_events();
        const uint32_t turns_done = turn + 1u;
        if (turns_done % period == 0 && turns_done / period <= rep.hashes.size()) {
            ++hashes_checked;
            if (static_cast<uint32_t>(engine.state_hash().total & 0xFFFFFFFFu) != rep.hashes[turns_done / period - 1u]) {
                std::fprintf(err, "bot_arena --trace-replay: hash mismatch at turn %u\n", turns_done);
                return 1;
            }
        }
    }
    if (max_turns == rep.total_turns) {
        for (; next_cmd < rep.commands.size(); ++next_cmd) {
            const sim::Command& c = rep.commands[next_cmd].command;
            const sim::CommandResult res = engine.apply_command(c);
            if (c.issuer < sim::MAX_PLAYERS && ((seat_mask >> c.issuer) & 1u) != 0) {
                ai::emit_bot_trace_replay_cmd(*sink, rep.commands[next_cmd].turn, c.issuer, cmd_status_name(res.status), c);
            }
        }
        if (rep.complete && engine.state_hash().total != rep.final_hash) {
            std::fprintf(err, "bot_arena --trace-replay: final state hash mismatch\n");
            return 1;
        }
    }

    const uint64_t written = !o.bot_trace.empty() ? file_sink.lines_written() : stdout_sink.lines_written();
    if (!o.bot_trace.empty()) file_sink.close();
    FILE* msg = o.bot_trace.empty() ? err : out;
    if (!o.quiet) {
        std::fprintf(msg, "bot_arena --trace-replay: %s, turns %u/%u, %u hashes ok, %zu seat(s), %llu trace lines\n",
                     rep.head.map_name.c_str(), max_turns, rep.total_turns, hashes_checked, traced.size(),
                     static_cast<unsigned long long>(written));
    }
    return 0;
}

int run_observe_replay(const Options& o, FILE* out, FILE* err) {
    using namespace ants;
    std::vector<uint8_t> bytes;
    std::string why;
    if (!read_replay_file(o.observe_replay, bytes, why)) {
        std::fprintf(err, "bot_arena --observe-replay: %s\n", why.c_str());
        return 2;
    }
    replay::Replay rep;
    if (!replay::decode(bytes.data(), bytes.size(), rep, why) || !replay::plays_here(rep.head)) {
        std::fprintf(err, "bot_arena --observe-replay: %s\n", why.empty() ? replay::rules_refusal(rep.head).c_str() : why.c_str());
        return 1;
    }
    if (rep.head.hash_period == 0 || rep.total_turns > replay::kMaxTurns) {
        std::fprintf(err, "bot_arena --observe-replay: replay hash period or length is out of range\n");
        return 1;
    }
    const std::string maps_dir = o.maps_dir.empty() ? (std::string(ORIGINAL_ASSETS_DIR) + "/Maps") : o.maps_dir;
    assets::LevelData level;
    if (!replay::load_map_or_embedded(rep, {maps_dir}, level, why)) {
        std::fprintf(err, "bot_arena --observe-replay: %s\n", why.c_str());
        return 1;
    }
    sim::SimulationEngine engine;
    replay::begin_match(engine, rep, level, false);
    std::vector<ai::TimedCommand> commands;
    commands.reserve(rep.commands.size());
    for (const auto& rc : rep.commands) commands.push_back(ai::TimedCommand{rc.turn, rc.command});
    const uint32_t turns = (o.ticks > 0 && o.ticks < rep.total_turns) ? static_cast<uint32_t>(o.ticks) : rep.total_turns;
    ai::MovementObserver observer;
    ai::BankSplit bank;
    ai::ScoreLedger ledger;
    ledger.start(engine);
    const uint32_t period = rep.head.hash_period;
    uint32_t done = 0;
    uint32_t hashes_checked = 0;
    bool hash_ok = true;
    ai::observe_commands(engine, commands, turns, observer, bank, [&](const sim::SimulationEngine& sim) {
        ledger.sample(sim);
        ++done;
        if (done % period == 0 && done / period <= rep.hashes.size()) {
            ++hashes_checked;
            if (static_cast<uint32_t>(sim.state_hash().total & 0xFFFFFFFFu) != rep.hashes[done / period - 1u]) {
                std::fprintf(err, "bot_arena --observe-replay: hash mismatch at turn %u\n", done);
                hash_ok = false;
                return false;
            }
        }
        return true;
    });
    if (!hash_ok) return 1;
    if (turns == rep.total_turns && rep.complete && engine.state_hash().total != rep.final_hash) {
        std::fprintf(err, "bot_arena --observe-replay: final state hash mismatch\n");
        return 1;
    }
    std::fprintf(out, "{\"tool\": \"bot_arena\", \"mode\": \"observe_replay\", \"map\": \"%s\", \"turns\": %u, \"total_turns\": %u, \"hashes_ok\": %u, \"seats\": [", rep.head.map_name.c_str(), turns,
                 rep.total_turns, hashes_checked);
    bool first = true;
    for (uint8_t s = 0; s < sim::MAX_PLAYERS; ++s) {
        if (((static_cast<unsigned>(rep.head.roster) >> s) & 1u) == 0) continue;
        const ai::MovementObserver::Seat& seen = observer.seat(s);
        std::fprintf(out,
                     "%s{\"seat\": %u, \"score\": %d, \"banked\": %u, \"raided\": %u, \"walk_resets\": %u, \"walk_reset_events\": %u, \"walk_reset_warnings\": %u, \"walk_reset_bursts\": %u, "
                     "\"walk_reset_exempt\": %u, \"exempt\": {\"chain\": %u, \"melee\": %u, \"knockback\": %u, \"doorway\": %u, \"survival\": %u}, \"stalls_40t\": %u, \"stalls_40t_ticks\": %llu, "
                     "\"order_flips\": %u, \"special_pingpong\": %u, \"special_repeats\": %u, \"reaim_same_victim\": %u, \"blocked_retry\": %u, \"special_commit_rejects\": %u, \"unreasoned_interrupts\": %u, "
                     "\"food_banked\": %u, \"steal_banked\": %u, \"steal_debt\": %u, \"bank_netted\": %u}",
                     first ? "" : ", ", static_cast<unsigned>(s), engine.get_player_score(s), ledger.banked(s), ledger.raided(s), seen.walk_resets, seen.walk_reset_events, seen.walk_reset_warnings,
                     seen.walk_reset_bursts, seen.walk_reset_exempt, seen.exempt_by[1], seen.exempt_by[2], seen.exempt_by[3], seen.exempt_by[4], seen.exempt_by[5], seen.stalls_40t,
                     static_cast<unsigned long long>(seen.stalls_40t_ticks), seen.order_flips, seen.special_pingpong, seen.special_repeats, seen.reaim_same_victim, seen.blocked_retry,
                     seen.special_commit_rejects, seen.unreasoned_interrupts, bank.food(s), bank.steal(s), bank.debt(s), bank.netted(s));
        first = false;
    }
    std::fprintf(out, "], \"walk_reset_episodes\": [");
    first = true;
    for (const ai::MovementObserver::Episode& e : observer.episodes()) {
        std::fprintf(out, "%s{\"seat\": %u, \"ant\": %u, \"x\": %d, \"y\": %d, \"first\": %llu, \"last\": %llu, \"resets\": %u, \"burst\": %s}", first ? "" : ", ",
                     static_cast<unsigned>(e.seat), e.ant, e.x, e.y, static_cast<unsigned long long>(e.first), static_cast<unsigned long long>(e.last), e.resets, e.burst ? "true" : "false");
        first = false;
    }
    std::fprintf(out, "]}\n");
    return 0;
}

}  // namespace ants::arena
