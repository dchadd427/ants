#pragma once

#include <array>
#include <memory>
#include <tuple>

#include "ants_ai/bot.hpp"

namespace ants::ai {

enum class ColonyGoal : uint8_t { Economy, Defend, Raid, Breach, Island, Endgame };
enum class SquadPhase : uint8_t { Assemble, Move, Engage, Withdraw };

struct CommanderParams {
    uint32_t cadence, minimum_hold, noise, apm, focus_ticks;
    // Keep safe home Cheerios for heals, a short-handed hatch or the final bank.
    // Off by default: every timing tried lost TREASURE games to Standard (Phase 16).
    bool cheerio_reserve{false};
    static CommanderParams for_level(Level level) noexcept;
};

struct CommanderPlan {
    using Scores = std::array<uint32_t, 6>;
    ColonyGoal goal{ColonyGoal::Economy};
    uint64_t since{0};
    bool initialized{false};
    bool select(const Scores& scores, uint64_t tick, uint32_t minimum_hold);
};

struct CommanderStats {
    uint64_t peak_releases_1200{}, reflex_releases{}, retaliations{}, tunnel_breaks{}, hill_point_clicks{};
    uint64_t owner_flips{}, goal_switches{}, solo_engagements{}, simultaneous_violations{};
    uint64_t bomber_idle{}, bomber_samples{};
    uint64_t drown_strikes{}, drown_aims{}, idle_rejoins{};
    auto counters() const noexcept {
        return std::tie(peak_releases_1200, reflex_releases, retaliations, tunnel_breaks, hill_point_clicks,
                        owner_flips, goal_switches, solo_engagements, simultaneous_violations, bomber_idle, bomber_samples,
                        drown_strikes, drown_aims, idle_rejoins);
    }
};

enum class CommanderStyle : uint8_t { Auto, Balanced, Raider, Eco, Powerup, Siege, Thief };

// Supplied explicitly by Arena. The shared registry stays closed.
class CommanderBot final : public Bot {
public:
    explicit CommanderBot(Level level, CommanderStyle style = CommanderStyle::Auto);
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
    /// Arena experiments: hold the Cheerio reserve (CommanderParams::cheerio_reserve). Call before start().
    void set_cheerio_reserve(bool on) noexcept { cheerio_reserve_ = on; }

private:
    struct State;
    Level level_;
    CommanderStyle requested_;
    bool cheerio_reserve_{false};
    std::unique_ptr<State> state_;
};

}  // namespace ants::ai
