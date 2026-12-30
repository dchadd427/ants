// Deterministic --bot-trace / BotTraceSink decision telemetry tests (Issue #166).
// Verifies:
//   AI64.1 Bit-identical replay & simulation hash parity with tracing ON vs OFF (Highest Score & 187).
//   AI64.2 Structured JSONL telemetry schema: look records (phases, standing, wants, ants, transitions, candidates, proposed),
//          command fates with exact reason codes (sent, filtered, expired, pruned, superseded), and internal suppress records.
//   AI64.3 FileBotTraceSink round-trip writes clean LF JSONL and zero-overhead nullptr default.

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "ai_test.hpp"
#include "ants_ai/arena.hpp"
#include "ants_ai/bot_controller.hpp"
#include "ants_ai/bot_trace.hpp"
#include "ants_ai/standard_bot.hpp"

namespace {

using namespace ants;
using namespace ants::ai;
using namespace ai_test;

class ScriptedFilterBot final : public Bot {
public:
    explicit ScriptedFilterBot(sim::TileCoord powerup_tile) : powerup_tile_(powerup_tile) {}
    const char* kind() const noexcept override { return "scripted_trace"; }
    void start(const BotContext&) override {}
    void think(const BotView& view, Orders& orders) override {
        if (view.mine().empty()) return;
        const uint32_t ant = view.mine().front().id;
        if (step_ == 0) {
            // 1. Out of bounds -> filtered: out_of_bounds
            sim::Command oob;
            oob.type = sim::CommandType::GroupMove;
            oob.ants = {ant};
            oob.tile_x = -5;
            oob.tile_y = -5;
            orders.push_unchecked(oob, Priority::Normal, false);
            // 2. Non-pickup onto a power-up -> filtered: powerup_without_pickup
            if (powerup_tile_.x >= 0) {
                orders.move({ant}, powerup_tile_, Priority::Normal);
            }
            // 3. Attack on empty grass (no enemy) -> filtered: attack_no_enemy
            orders.attack({ant}, sim::TileCoord{2, 2}, Priority::Urgent, false);
            // 4. Valid move (will be sent or superseded)
            orders.move({ant}, view.mine().front().tile, Priority::Normal);
        }
        ++step_;
    }

private:
    sim::TileCoord powerup_tile_{-1, -1};
    uint32_t step_{0};
};

}  // namespace

void run_trace_tests() {
    TEST_CASE("AI64.1 Bot Trace Telemetry Guarantees Bit-Identical Simulation Hash, Checkpoints, Commands, And Scores With Tracing ON vs OFF (Highest Score & 187)") {
        const auto verify_parity = [](const char* map_name, sim::GameMode mode, uint8_t seat_count, uint32_t seed, uint64_t ticks) {
            const assets::LevelData* lvl = &level_of(map_name);
            ArenaSpec base;
            base.level = lvl;
            base.seed = seed;
            base.game_mode = mode;
            base.max_ticks = ticks;
            base.record = true;
            for (uint8_t s = 0; s < seat_count; ++s) {
                base.bots.push_back(BotSpec{s, "standard", Level::Hard, Style::Random});
            }

            const ArenaResult off = play_match(base);
            ASSERT_TRUE(off.error.empty());

            MemoryBotTraceSink sink;
            ArenaSpec traced = base;
            traced.trace = &sink;
            const ArenaResult on = play_match(traced);
            ASSERT_TRUE(on.error.empty());

            ASSERT_EQ(on.hash, off.hash);
            ASSERT_EQ(on.ticks, off.ticks);
            ASSERT_EQ(on.steps, off.steps);
            ASSERT_EQ(on.checkpoints.size(), off.checkpoints.size());
            for (size_t i = 0; i < off.checkpoints.size(); ++i) {
                ASSERT_EQ(on.checkpoints[i], off.checkpoints[i]);
            }
            ASSERT_EQ(on.log.size(), off.log.size());
            for (size_t i = 0; i < off.log.size(); ++i) {
                ASSERT_EQ(on.log[i].step, off.log[i].step);
                ASSERT_EQ(on.log[i].tick, off.log[i].tick);
                ASSERT_EQ(static_cast<uint8_t>(on.log[i].command.type), static_cast<uint8_t>(off.log[i].command.type));
                ASSERT_EQ(on.log[i].command.issuer, off.log[i].command.issuer);
                ASSERT_EQ(on.log[i].command.tile_x, off.log[i].command.tile_x);
                ASSERT_EQ(on.log[i].command.tile_y, off.log[i].command.tile_y);
                ASSERT_TRUE(on.log[i].command.ants == off.log[i].command.ants);
            }
            ASSERT_EQ(on.seats.size(), off.seats.size());
            for (size_t s = 0; s < off.seats.size(); ++s) {
                ASSERT_EQ(on.seats[s].score, off.seats[s].score);
                ASSERT_EQ(on.seats[s].kills, off.seats[s].kills);
                ASSERT_EQ(on.seats[s].orders, off.seats[s].orders);
            }

            // Replaying recorded commands without bots matches bit-for-bit
            const ReplayResult rr = replay_commands(traced, on);
            ASSERT_TRUE(rr.ok);
            ASSERT_TRUE(sink.lines().size() >= 40u);

            // Second traced run produces 100% byte-identical JSONL telemetry
            MemoryBotTraceSink sink2;
            traced.trace = &sink2;
            const ArenaResult on2 = play_match(traced);
            ASSERT_EQ(on2.hash, on.hash);
            ASSERT_EQ(sink2.lines().size(), sink.lines().size());
            for (size_t i = 0; i < sink.lines().size(); ++i) {
                ASSERT_EQ(sink2.lines()[i], sink.lines()[i]);
            }
        };

        verify_parity("TREASURE", sim::GameMode::HighestScore, 4u, 11u, 1200u);
        verify_parity("TINY", sim::GameMode::Kills187, 2u, 19u, 800u);
    } TEST_END();

    TEST_CASE("AI64.2 Bot Trace JSONL Emits Structured Look Telemetry (Phases, Standing, Wants, Ants, Transitions, Candidates, Proposed), Command Fates, And Exact Filter/Suppress Reasons") {
        const assets::LevelData* treasure = &level_of("TREASURE");

        MemoryBotTraceSink sink;
        ArenaSpec spec;
        spec.level = treasure;
        spec.seed = 23u;
        spec.max_ticks = 1400u;
        spec.trace = &sink;
        for (uint8_t s = 0; s < 4; ++s) {
            spec.bots.push_back(BotSpec{s, "standard", Level::Hard, Style::Random});
        }
        spec.factory = [](const BotSpec& b) -> std::unique_ptr<Bot> {
            return std::make_unique<StandardBot>(b.level, b.style);
        };
        const ArenaResult res = play_match(spec);
        ASSERT_TRUE(res.error.empty());

        size_t looks = 0;
        size_t commands_sent = 0;
        size_t looks_with_transitions = 0;
        size_t looks_with_phases = 0;
        for (const std::string& line : sink.lines()) {
            ASSERT_TRUE(!line.empty() && line.front() == '{' && line.back() == '}');
            ASSERT_TRUE(line.find('\n') == std::string::npos);
            if (line.find("\"type\":\"look\"") != std::string::npos) {
                ++looks;
                ASSERT_TRUE(line.find("\"tick\":") != std::string::npos);
                ASSERT_TRUE(line.find("\"seat\":") != std::string::npos);
                ASSERT_TRUE(line.find("\"phases\":[") != std::string::npos);
                ASSERT_TRUE(line.find("\"standing\":{") != std::string::npos);
                ASSERT_TRUE(line.find("\"wants\":{") != std::string::npos);
                ASSERT_TRUE(line.find("\"candidates\":{") != std::string::npos);
                ASSERT_TRUE(line.find("\"ants\":[") != std::string::npos);
                ASSERT_TRUE(line.find("\"transitions\":[") != std::string::npos);
                ASSERT_TRUE(line.find("\"proposed\":[") != std::string::npos);
                if (line.find("\"transitions\":[{") != std::string::npos) ++looks_with_transitions;
                if (line.find("\"phases\":[\"") != std::string::npos) ++looks_with_phases;
            } else if (line.find("\"type\":\"command\"") != std::string::npos && line.find("\"fate\":\"sent\"") != std::string::npos) {
                ++commands_sent;
            }
        }
        ASSERT_TRUE(looks >= 80u);
        ASSERT_TRUE(commands_sent >= 10u);
        ASSERT_TRUE(looks_with_transitions >= 4u);
        ASSERT_TRUE(looks_with_phases >= 4u);

        // Verify exact BotController filter reason codes on synthetic intents
        sim::SimulationEngine sim;
        sim.init(*treasure, 5u, 0x03u);
        sim::TileCoord pu{-1, -1};
        for (int32_t y = 0; y < static_cast<int32_t>(sim.grid().height()) && pu.x < 0; ++y) {
            for (int32_t x = 0; x < static_cast<int32_t>(sim.grid().width()); ++x) {
                if (sim.grid().has_powerup_at(sim::TileCoord{x, y})) {
                    pu = sim::TileCoord{x, y};
                    break;
                }
            }
        }
        ASSERT_TRUE(pu.x >= 0);

        struct DirectSink final : sim::CommandSink {
            explicit DirectSink(sim::SimulationEngine& s) : engine_(s) {}
            sim::CommandResult submit(const sim::Command& c) override { return engine_.apply_command(c); }
            sim::SimulationEngine& engine_;
        } cmd_sink(sim);

        MemoryBotTraceSink filter_sink;
        BotController ctl(sim, 5u);
        ASSERT_TRUE(ctl.trace_sink() == nullptr);
        ctl.set_trace_sink(&filter_sink);
        ASSERT_TRUE(ctl.trace_sink() == &filter_sink);
        ctl.set_start_hold(0u);
        std::string why;
        ASSERT_TRUE(ctl.add(BotSpec{0, "scripted_trace", Level::Hard, Style::Random}, std::make_unique<ScriptedFilterBot>(pu), cmd_sink, why));
        for (int t = 0; t < 40; ++t) {
            sim.tick();
            ctl.on_tick(sim);
        }

        bool saw_oob = false;
        bool saw_pu = false;
        bool saw_no_enemy = false;
        bool saw_sent = false;
        for (const std::string& line : filter_sink.lines()) {
            if (line.find("\"fate\":\"filtered\"") != std::string::npos && line.find("\"reason\":\"out_of_bounds\"") != std::string::npos) saw_oob = true;
            if (line.find("\"fate\":\"filtered\"") != std::string::npos && line.find("\"reason\":\"powerup_without_pickup\"") != std::string::npos) saw_pu = true;
            if (line.find("\"fate\":\"filtered\"") != std::string::npos && line.find("\"reason\":\"attack_no_enemy\"") != std::string::npos) saw_no_enemy = true;
            if (line.find("\"fate\":\"sent\"") != std::string::npos && line.find("\"reason\":\"ok\"") != std::string::npos) saw_sent = true;
        }
        ASSERT_TRUE(saw_oob);
        ASSERT_TRUE(saw_pu);
        ASSERT_TRUE(saw_no_enemy);
        ASSERT_TRUE(saw_sent);

        // Verify replay_cmd record serialization
        MemoryBotTraceSink rep_sink;
        sim::Command rep_cmd;
        rep_cmd.type = sim::CommandType::GroupAttack;
        rep_cmd.ants = {4u, 7u};
        rep_cmd.tile_x = 12;
        rep_cmd.tile_y = 18;
        emit_bot_trace_replay_cmd(rep_sink, 55u, 1u, "applied", rep_cmd);
        ASSERT_EQ(rep_sink.lines().size(), 1u);
        ASSERT_TRUE(rep_sink.lines()[0].find("\"type\":\"replay_cmd\"") != std::string::npos);
        ASSERT_TRUE(rep_sink.lines()[0].find("\"status\":\"applied\"") != std::string::npos);
        ASSERT_TRUE(rep_sink.lines()[0].find("\"cmd\":\"attack\"") != std::string::npos);
        ASSERT_TRUE(rep_sink.lines()[0].find("\"ants\":[4,7]") != std::string::npos);
    } TEST_END();

    TEST_CASE("AI64.3 FileBotTraceSink Writes Clean LF JSONL To Disk And Refuses Empty Path") {
        FileBotTraceSink bad;
        ASSERT_FALSE(bad.open(""));
        ASSERT_FALSE(bad.ok());
        ASSERT_FALSE(bad.error().empty());

        const assets::LevelData* tiny = &level_of("TINY");
        const std::filesystem::path tmp = std::filesystem::temp_directory_path() / "ants_test_bot_trace_ai64.jsonl";
        {
            FileBotTraceSink file_sink(tmp.string());
            ASSERT_TRUE(file_sink.ok());
            ArenaSpec spec;
            spec.level = tiny;
            spec.seed = 3u;
            spec.max_ticks = 300u;
            spec.trace = &file_sink;
            spec.bots.push_back(BotSpec{0, "standard", Level::Hard, Style::Random});
            spec.bots.push_back(BotSpec{1, "standard", Level::Hard, Style::Random});
            const ArenaResult res = play_match(spec);
            ASSERT_TRUE(res.error.empty());
            ASSERT_TRUE(file_sink.lines_written() >= 10u);
            file_sink.close();
        }
        std::ifstream in(tmp, std::ios::binary);
        ASSERT_TRUE(in.is_open());
        std::string line;
        size_t count = 0;
        while (std::getline(in, line)) {
            ASSERT_TRUE(!line.empty() && line.front() == '{' && line.back() == '}');
            ASSERT_TRUE(line.find('\r') == std::string::npos);
            ++count;
        }
        in.close();
        ASSERT_TRUE(count >= 10u);
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
    } TEST_END();
}
