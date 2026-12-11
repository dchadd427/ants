#pragma once

// The RIVAL of the bench (arena-only kind "rival"; a TEST-ONLY bot, never in the registry): a stand-in for a person who varies the game from match to match, to tune the standard bot of Hard
// against (the intruder audit, docs/BOT_FIGHT.md). The bench bots before it are scripts that never harvest or never fight back; a person does both and picks a plan. The rival is the
// standard bot of Hard (it harvests, walls its hole, raids, answers blows, hunts) with one style on top, chosen by the match's seed:
//
//   plain    the standard bot of Hard and nothing else (a person who out-eats the others)
//   doser    one Fire Ant puts out every fire wall on the three tiles in front of the victim's thief hole and waits two tiles east of them for the next one to be lit
//   fire_in  one Fire Ant lights the open tiles of the ring round the victim's gate (SabotageTask::ring_of)
//   bunker   one Bomber plants a bomb on each open tile in front of its own thief hole (a person who shuts the own hole with bombs: nobody raids it)
//
// The ant of the style (the script's) is held in the standard bot's own ledger by a task of the highest rank, so no task of the bot orders it; the bot wants one more Fire Ant (doser, fire_in)
// or a Bomber (bunker) than its plan says, and the script takes one of those that is not the keeper of its walls (a Fire Ant only when the team has two). The script's ant strikes back at the ant that struck it (a person does).
// The victim is the enemy team (not an ally) with the highest score box. BOT_DIAG=1 in the environment prints the style and what the script did when the bot is destroyed. It is a client like every bot: the BotView, Orders and the controller's door, the profile of its level.

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>

#include "ants_ai/bot.hpp"
#include "ants_ai/standard_bot.hpp"
#include "ants_ai/standard_tasks.hpp"
#include "ants_ai/tactics.hpp"

namespace ants::ai::bench {

class RivalBot final : public Bot {
public:
    enum class Style : uint8_t { Plain = 0, Doser = 1, FireIn = 2, Bunker = 3 };
    static constexpr uint8_t kStyles = 4;
    /// The task of the script's ant in the standard bot's ledger: above every task of the bot, so none takes it
    static constexpr TaskId kScript = 250;
    static constexpr uint8_t kScriptRank = 250;

    RivalBot() = default;
    /// (the tests) a rival of one style, whatever the seed
    explicit RivalBot(Style style) : forced_(true), style_(style) {}
    ~RivalBot() override {
        if (std::getenv("BOT_DIAG") != nullptr) std::fprintf(stderr, "rival: style %s, script ant %u, specials %u, strikes back %u\n", style_name(style_), ant_, specials_, strikes_back_);
    }
    const char* kind() const noexcept override { return "rival"; }
    static const char* style_name(Style s) noexcept {
        switch (s) {
            case Style::Doser: return "doser";
            case Style::FireIn: return "fire_in";
            case Style::Bunker: return "bunker";
            case Style::Plain: break;
        }
        return "plain";
    }
    void start(const BotContext& context) override {
        seat_ = context.seat;
        map_ = context.map;
        if (!forced_) style_ = static_cast<Style>(context.rng_seed % kStyles);
        const Style style = style_;
        inner_ = std::make_unique<StandardBot>(Level::Hard, ai::Style::Random, [style](LevelPlan& p) {
            if (style == Style::Doser || style == Style::FireIn) p.war_fires = std::max<uint32_t>(p.war_fires, 1u);
            if (style == Style::Bunker) p.war_bombers = std::max<uint32_t>(p.war_bombers, 1u);
        });
        inner_->start(context);
        inner_->ledger_for_labs().set_rank(kScript, kScriptRank);
    }

    void think(const BotView& view, Orders& orders) override {
        const MapInfo* map = view.map() != nullptr ? view.map() : map_;
        AntLedger& ledger = inner_->ledger_for_labs();
        if (style_ != Style::Plain && map != nullptr && view.has_grid()) pick_ant(view, ledger);
        inner_->think(view, orders);
        if (ant_ != 0 && map != nullptr && view.has_grid()) script(view, *map, orders);
    }

    void on_command(const sim::Command& command, Fate fate, uint64_t tick) override { inner_->on_command(command, fate, tick); }

    Style style() const noexcept { return style_; }
    /// The script's ant (0: none yet)
    uint32_t script_ant() const noexcept { return ant_; }
    /// The special orders and the strikes back that the script gave
    uint32_t specials() const noexcept { return specials_; }
    uint32_t strikes_back() const noexcept { return strikes_back_; }
    const StandardBot& inner() const noexcept { return *inner_; }

private:
    static const AntView* find(const std::vector<AntView>& ants, uint32_t id) {
        const auto it = std::lower_bound(ants.begin(), ants.end(), id, [](const AntView& a, uint32_t want) { return a.id < want; });
        return it != ants.end() && it->id == id ? &*it : nullptr;
    }
    static bool special_ok(const BotView& view, uint32_t ant, sim::TileCoord t) {
        sim::Command probe;
        probe.type = sim::CommandType::GroupSpecial;
        probe.tile_x = static_cast<int16_t>(t.x);
        probe.tile_y = static_cast<int16_t>(t.y);
        probe.ants = {ant};
        return view.predict_ack(probe) != 0;
    }
    sim::AntType wanted_type() const noexcept { return style_ == Style::Bunker ? sim::AntType::Bomber : sim::AntType::Fire; }

    // The script's ant: the one it has while it lives and keeps its type; else an own ant of the style's type that is not the keeper of the walls and carries nothing, held in the ledger
    void pick_ant(const BotView& view, AntLedger& ledger) {
        const AntView* a = ant_ != 0 ? find(view.mine(), ant_) : nullptr;
        if (a != nullptr && a->type == wanted_type() && a->id != inner_->tactics().wall_keeper) {
            ledger.claim(ant_, kScript);
            return;
        }
        if (ant_ != 0) ledger.release(ant_, kScript);
        ant_ = 0;
        // (a Fire Ant only when the team has two: the first is the keeper of the own walls, and a team whose hole stands open is raided of nearly all it banks)
        const uint32_t keeper = inner_->tactics().wall_keeper;
        size_t of_type = 0;
        for (const AntView& m : view.mine()) of_type += m.type == wanted_type() ? 1u : 0u;
        if (wanted_type() == sim::AntType::Fire && (of_type < 2 || keeper == 0)) return;     // (the wall task names its keeper first: it takes the first Fire Ant it sees, the script's too)
        for (const AntView& m : view.mine()) {
            if (m.type != wanted_type() || m.id == keeper || m.holding || m.carried_points > 0) continue;
            if (ledger.take(m.id, kScript)) {
                ant_ = m.id;
                last_hp_ = m.hp;
                return;
            }
        }
    }

    void script(const BotView& view, const MapInfo& map, Orders& orders) {
        const AntView* a = find(view.mine(), ant_);
        if (a == nullptr) return;
        const uint64_t now = view.tick();
        const sim::Grid& grid = view.grid();
        // struck: it strikes back at the nearest enemy ant within two tiles that can be attacked (a person answers a blow on the ant at work)
        const bool struck = a->hp < last_hp_;
        last_hp_ = a->hp;
        if (struck || now < answer_until_) {
            if (struck) answer_until_ = now + 60;
            const AntView* foe = nullptr;
            for (const AntView& e : view.others()) {
                if ((view.ally() < sim::MAX_PLAYERS && e.team == view.ally()) || e.tile.chebyshev_dist(a->tile) > 2 || !attackable(view, e, a->type == sim::AntType::Fire)) continue;
                if (foe == nullptr || e.tile.chebyshev_dist(a->tile) < foe->tile.chebyshev_dist(a->tile)) foe = &e;
            }
            if (foe != nullptr && a->takes_orders() && now >= ordered_ + 10) {
                orders.attack({ant_}, foe->tile);
                ordered_ = now;
                ++strikes_back_;
                return;
            }
        }
        if (!a->idle() || now < ordered_ + 30) return;
        // the victim: the enemy team with the highest score box
        int victim = -1;
        int32_t best = -1;
        for (uint8_t t = 0; t < sim::MAX_PLAYERS; ++t) {
            const TeamRow& row = view.rows()[t];
            if (t == seat_ || !row.present || row.dropped || row.ally == seat_ || !map.hill(t).present) continue;
            if (row.score > best) {
                best = row.score;
                victim = t;
            }
        }
        const auto order_special = [&](sim::TileCoord t) {
            if (!special_ok(view, ant_, t)) return false;
            orders.special(ant_, t);
            ordered_ = now;
            ++specials_;
            return true;
        };
        switch (style_) {
            case Style::Doser: {
                if (victim < 0) return;
                const std::array<sim::TileCoord, 3> hole = east_tiles(map.hill(static_cast<uint8_t>(victim)));
                for (const sim::TileCoord& t : hole) {
                    if (grid.in_bounds(t) && grid.has_fire_at(t) && order_special(t)) return;
                }
                const sim::TileCoord post{hole[1].x + 2, hole[1].y};
                if (grid.in_bounds(post) && a->tile.chebyshev_dist(post) > 1) {
                    orders.move({ant_}, post);
                    ordered_ = now;
                }
                return;
            }
            case Style::FireIn: {
                if (victim < 0) return;
                for (const sim::TileCoord& t : SabotageTask::ring_of(map.hill(static_cast<uint8_t>(victim)))) {
                    if (grid.in_bounds(t) && !grid.has_fire_at(t) && !grid.has_bomb_at(t) && view.powerup_at(t) == nullptr && classify_tile(grid, t) == EastTile::Open && order_special(t)) return;
                }
                return;
            }
            case Style::Bunker: {
                for (const sim::TileCoord& t : east_tiles(map.hill(seat_))) {
                    if (grid.in_bounds(t) && !grid.has_bomb_at(t) && !grid.has_fire_at(t) && view.powerup_at(t) == nullptr && order_special(t)) return;
                }
                return;
            }
            case Style::Plain:
                return;
        }
    }

    uint8_t seat_{0};
    const MapInfo* map_{nullptr};
    bool forced_{false};
    Style style_{Style::Plain};
    std::unique_ptr<StandardBot> inner_;
    uint32_t ant_{0};
    uint8_t last_hp_{0};
    uint64_t ordered_{0};
    uint64_t answer_until_{0};
    uint32_t specials_{0};
    uint32_t strikes_back_{0};
};

}  // namespace ants::ai::bench
