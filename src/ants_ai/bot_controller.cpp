#include "ants_ai/bot_controller.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <limits>
#include <set>
#include <utility>

#include "ants_ai/bot_view.hpp"

namespace ants::ai {

namespace {

constexpr int64_t kToken = 1000;                // one command, in thousandths of a command
constexpr uint32_t kTicksPerSecond = 20;        // the refill is per second, the controller runs per tick (50 ms)
constexpr uint64_t kNever = std::numeric_limits<uint64_t>::max();     // the release time of a step of a timed chain after the first: it leaves by the rules of its chain

bool is_rejection(sim::CommandResult::Status status) noexcept {
    using S = sim::CommandResult::Status;
    return status == S::RejectedIssuer || status == S::RejectedMalformed || status == S::RejectedNotAllowed;
}

using AntPosList = std::vector<std::pair<uint32_t, sim::TileCoord>>;

bool command_focus(const sim::Command& c, const AntPosList& positions, sim::TileCoord& out) noexcept {
    if (!sim::has_ant_list(c.type) || c.ants.empty()) return false;
    int64_t sx = 0;
    int64_t sy = 0;
    size_t count = 0;
    for (const uint32_t id : c.ants) {
        const auto it = std::lower_bound(positions.begin(), positions.end(), id, [](const std::pair<uint32_t, sim::TileCoord>& e, uint32_t want) { return e.first < want; });
        if (it != positions.end() && it->first == id) {
            sx += static_cast<int64_t>(it->second.x);
            sy += static_cast<int64_t>(it->second.y);
            ++count;
        }
    }
    if (count == 0) return false;
    out = sim::TileCoord{static_cast<int32_t>(sx / static_cast<int64_t>(count)), static_cast<int32_t>(sy / static_cast<int64_t>(count))};
    return true;
}

const char* rejection_reason(sim::CommandResult::Status status) noexcept {
    using S = sim::CommandResult::Status;
    if (status == S::RejectedIssuer) return "rejected_issuer";
    if (status == S::RejectedMalformed) return "rejected_malformed";
    if (status == S::RejectedNotAllowed) return "rejected_not_allowed";
    return "ok";
}

}  // namespace

BotController::BotController(const sim::SimulationEngine& sim, uint64_t match_seed) : sim_(&sim), match_seed_(match_seed), map_(sim) {}

BotController::~BotController() = default;

BotController::Seat* BotController::find(uint8_t seat) noexcept {
    for (auto& s : seats_) {
        if (s->seat == seat) return s.get();
    }
    return nullptr;
}

const BotController::Seat* BotController::find(uint8_t seat) const noexcept {
    for (const auto& s : seats_) {
        if (s->seat == seat) return s.get();
    }
    return nullptr;
}

bool BotController::has_seat(uint8_t seat) const noexcept { return find(seat) != nullptr; }

uint8_t BotController::seat_mask() const noexcept {
    uint8_t mask = 0;
    for (const auto& s : seats_) mask = static_cast<uint8_t>(mask | (1u << s->seat));
    return mask;
}

const BotController::SeatStats& BotController::stats(uint8_t seat) const noexcept {
    static const SeatStats none{};
    const Seat* s = find(seat);
    return s != nullptr ? s->stats : none;
}

size_t BotController::pending(uint8_t seat) const noexcept {
    const Seat* s = find(seat);
    return s != nullptr ? s->queue.size() : 0u;
}

Bot* BotController::bot(uint8_t seat) noexcept {
    Seat* s = find(seat);
    return s != nullptr ? s->bot.get() : nullptr;
}

const Profile* BotController::profile(uint8_t seat) const noexcept {
    const Seat* s = find(seat);
    return s != nullptr ? &s->profile : nullptr;
}

sim::TileCoord BotController::camera(uint8_t seat) const noexcept {
    const Seat* s = find(seat);
    if (s == nullptr || !s->has_camera) return sim::TileCoord{-1, -1};
    return sim::TileCoord{s->cam_x, s->cam_y};
}

bool BotController::add(const BotSpec& spec, sim::CommandSink& sink, std::string& error) {
    std::unique_ptr<Bot> bot = make_bot(spec);
    if (!bot) {
        error = "unknown bot kind '" + spec.kind + "'";
        return false;
    }
    return add(spec, std::move(bot), sink, error);
}

bool BotController::add(const BotSpec& spec, std::unique_ptr<Bot> bot, sim::CommandSink& sink, std::string& error) {
    error.clear();
    if (!bot) {
        error = "there is no bot to seat";
        return false;
    }
    if (spec.seat >= sim::MAX_PLAYERS || ((sim_->roster_mask() >> spec.seat) & 1u) == 0) {
        error = "seat " + std::to_string(static_cast<unsigned>(spec.seat)) + " is not in the match";
        return false;
    }
    if (has_seat(spec.seat)) {
        error = "seat " + std::to_string(static_cast<unsigned>(spec.seat)) + " has a bot already";
        return false;
    }
    auto s = std::make_unique<Seat>();
    s->seat = spec.seat;
    s->spec = spec;
    s->profile = profile_for(spec.level);
    s->sink = &sink;
    s->rng = BotRng(seat_seed(match_seed_, spec.seat, bot->kind()));
    // The opening bucket. With the start hold (the default in every product path) ONE token: the first orders come one by one, where a full bucket was a burst of up to ten commands in one
    // tick. Without the hold (set_start_hold(0), the tests only) the opening of v0.1.0, a full bucket.
    s->tokens_milli = hold_end_ != 0 ? kToken : static_cast<int64_t>(s->profile.burst) * kToken;
    // The first look is on the hold's first tick or the next tick, whichever is later (set_start_hold): a seat that is seated after the hold has no hold. Either way the seats do not all think
    // on the same tick.
    s->next_decision = std::max<uint64_t>(sim_->current_tick() + 1u, hold_end_) + spec.seat;
    const MapInfo* seat_map = &map_;
    if (sim_->is_fog_of_war_enabled()) {
        s->fog = std::make_unique<FogMemory>(spec.seat);
        s->fog->sync(*sim_);
        seat_map = &s->fog->map();
    }
    const HillInfo& hill = seat_map->hill(spec.seat);
    if (hill.present) {
        s->has_camera = true;
        s->cam_x = hill.origin.x + 2;
        s->cam_y = hill.origin.y + 2;
    }
    s->bot = std::move(bot);
    s->bot->start(BotContext{spec.seat, s->profile, s->rng.next(), seat_map, trace_});
    const auto where = std::find_if(seats_.begin(), seats_.end(), [&](const std::unique_ptr<Seat>& o) { return o->seat > spec.seat; });
    seats_.insert(where, std::move(s));
    return true;
}

void BotController::on_tick(const sim::SimulationEngine& sim) {
    if (sim.is_match_over()) return;
    const uint64_t tick = sim.current_tick();
    for (auto& sp : seats_) {
        Seat& s = *sp;
        if (sim.is_player_dropped(s.seat)) {                       // the team is out of the match: its bot has nothing left to say
            s.queue.clear();
            s.chains.clear();
            s.cam_panning = false;
            continue;
        }
        if (tick >= s.next_decision) decide(sim, s, tick);
        refill(s, tick);
        release(sim, s, tick);
    }
}

// Whether a command may be proposed at all: what a person could click
bool BotController::allowed(const sim::SimulationEngine& sim, const Seat& s, const Intent& in) const {
    using sim::CommandType;
    const sim::Command& c = in.command;
    if (!sim::is_client_command(c.type) || c.type == CommandType::Quit) return false;       // None, Drop (the sequencer's own) and Quit are never a bot's
    if (sim::has_ant_list(c.type)) {
        if (c.ants.empty() || c.ants.size() > sim::kMaxCommandAnts) return false;
    } else if (!c.ants.empty()) {
        return false;
    }
    if (c.type == CommandType::GroupSpecial && c.ants.size() != 1) return false;           // the HUD sends a special order for one selected ant only
    if (in.pickup && (c.type != CommandType::GroupMove || c.ants.size() != 1)) return false;   // a planned pick-up is ONE ant's plain click (never a group, never an attack or a special order)
    if (in.volley && (c.type != CommandType::GroupMove || c.ants.size() != 1 || in.pickup || in.chain != 0 || in.follow_up)) return false;   // a volley click is ONE ant's plain move (never a group, a pick-up, a chain's click or an attack)
    if (sim::is_group_order(c.type)) {
        const bool fog_on = sim.is_fog_of_war_enabled();
        const sim::Grid& view_grid = (fog_on && s.fog != nullptr) ? s.fog->grid() : sim.grid();
        if (!view_grid.in_bounds(c.tile_x, c.tile_y)) return false;
        const sim::TileCoord tile{c.tile_x, c.tile_y};
        if (!sim.own_hill_enterable()) {                                                    // 187 now: an ant cannot enter its hill, so no click names it (no task sends an ant home to heal)
            for (const assets::AnthillSpawn& hill : view_grid.anthills()) {
                if (hill.team_id == s.seat && tile.x >= static_cast<int32_t>(hill.x) && tile.x <= static_cast<int32_t>(hill.x) + 3 && tile.y >= static_cast<int32_t>(hill.y) && tile.y <= static_cast<int32_t>(hill.y) + 3) return false;
            }
        }
        const bool powerup = view_grid.has_powerup_at(tile) && (!fog_on || sim.is_tile_visible_for(s.seat, tile.x, tile.y));
        if (in.pickup && !powerup) return false;                                            // there is nothing to take on that tile (any more)
        if (powerup && !in.pickup) return false;                                            // a click on a power-up takes it: only a planned pick-up may name one (and no special order, no attack)
        const uint8_t ally = sim.get_ally_id(s.seat);
        const auto ant_visible_to_seat = [&](const sim::AntSnapshot& a) noexcept -> bool {
            if (!fog_on) return true;
            if (a.player_id == s.seat || (ally < sim::MAX_PLAYERS && a.player_id == ally)) return true;
            return sim.is_tile_visible_for(s.seat, a.tile_x, a.tile_y);
        };
        if (c.type == CommandType::GroupSpecial) {
            // A special order (extinguish, defuse, plant, ignite, bridge, a thief's raid) is a click that shows the target cursor, and the cursor shows it only where NO visible ant is under the pointer.
            for (const sim::AntSnapshot& a : sim.get_world_state().ants) {
                if (a.tile_x == c.tile_x && a.tile_y == c.tile_y && ant_visible_to_seat(a)) return false;
            }
        }
        if (c.type == CommandType::GroupAttack) {
            // who stands on the tile: a visible ant of another team that is still an ant on the screen (an ally's: the attack needs the break of the alliance first)
            bool foreign = false;
            for (const sim::AntSnapshot& a : sim.get_world_state().ants) {
                if (a.tile_x != c.tile_x || a.tile_y != c.tile_y || a.player_id == s.seat) continue;
                if (a.hp == 0 || a.state == sim::UnitState::Dead || a.state == sim::UnitState::Drowning) continue;
                if (!ant_visible_to_seat(a)) continue;
                if (a.player_id == ally && ally < sim::MAX_PLAYERS) return false;
                foreign = true;
            }
            if (!foreign) return false;                                                     // an attack click is made on an enemy ant: with nobody there a person's click is a move
            for (const assets::AnthillSpawn& hill : view_grid.anthills()) {                 // an ant of another color on a hill tile gets the plain move cursor
                if (tile.x >= static_cast<int32_t>(hill.x) && tile.x <= static_cast<int32_t>(hill.x) + 3 && tile.y >= static_cast<int32_t>(hill.y) && tile.y <= static_cast<int32_t>(hill.y) + 3) return false;
            }
        }
        // (A plain move onto the tile of an enemy ant is an attack in the engine, and a person can click it: on a food cell the pointer's cursor is the food cursor, which comes
        // before the attack cursor. The worker's harvest clicks do that to an enemy harvester that stands on the pile's click tile, so this is NOT refused: the economy stays what it was.)
    }
    switch (c.type) {
        case CommandType::AllianceInvite:
        case CommandType::AllianceAccept:
        case CommandType::AllianceDeny:
        case CommandType::AllianceWithdraw: {
            const uint8_t other = c.other_player;
            if (other >= sim::MAX_PLAYERS || other == s.seat || ((sim.roster_mask() >> other) & 1u) == 0 || sim.is_player_dropped(other)) return false;
            const sim::WorldState& ws = sim.get_world_state();
            if (c.type == CommandType::AllianceInvite) return true;
            if (c.type == CommandType::AllianceWithdraw) return ws.pending_invite_from[other] == s.seat;     // only an offer that was made can be taken back
            return ws.pending_invite_from[s.seat] == other;                                                  // only an invitation that came can be answered
        }
        case CommandType::AllianceBreak:
            return sim.get_ally_id(s.seat) < sim::MAX_PLAYERS;                                               // the HUD offers a break to a team that has an ally
        default:
            return true;
    }
}

void BotController::decide(const sim::SimulationEngine& sim, Seat& s, uint64_t tick) {
    const MapInfo* seat_map = &map_;
    const FogMemory* seat_fog = nullptr;
    if (sim.is_fog_of_war_enabled()) {
        if (!s.fog) s.fog = std::make_unique<FogMemory>(s.seat);
        s.fog->sync(sim);
        seat_map = &s.fog->map();
        seat_fog = s.fog.get();
    }
    const BotView view = BotView::build(sim, s.seat, seat_map, seat_fog);
    Orders orders;
    s.bot->think(view, orders);
    ++s.stats.decisions;
    s.next_decision = tick + std::max<uint32_t>(1u, s.profile.decision_interval);
    const uint32_t cap = std::clamp<uint32_t>(s.profile.max_ants_per_command, 1u, kHudAntCap);
    bool release_drawn = false;
    uint64_t release = 0;
    std::set<uint32_t> refused;                                                             // the chains (of this look) of which the filter refused a click: none of their clicks leaves
    for (const Intent& in : orders.intents()) {
        if (in.chain != 0 && !allowed(sim, s, in)) refused.insert(in.chain);
    }
    for (const Intent& in : orders.intents()) {
        const uint32_t chain = in.chain != 0 ? s.chain_base + in.chain : 0;
        const bool later = in.chain != 0 && in.step != 0;
        if ((in.chain != 0 && refused.count(in.chain) != 0) || (later && s.chains.count(chain) == 0) || (in.chain == 0 && !allowed(sim, s, in))) {
            ++s.stats.filtered;
            if (trace_ != nullptr) {
                const char* why = (in.chain != 0 && refused.count(in.chain) != 0) ? "chain_filtered"
                                  : (later && s.chains.count(chain) == 0) ? "chain_missing"
                                  : bot_trace_filter_reason(sim, s.seat, in);
                emit_bot_trace_command(*trace_, tick, s.seat, "filtered", why, in.command);
            }
            s.bot->on_command(in.command, Bot::Fate::Filtered, tick);                       // the bot is told, or a task would propose the same refused click at every look
            continue;
        }
        if (later) {                                                                        // a step after the first: no release time, the chain says when
            Pending p;
            p.command = in.command;
            p.priority = in.priority;
            p.release = kNever;
            p.expires = kNever;
            p.seq = s.next_seq++;
            p.chain = chain;
            p.step = in.step;
            p.gap_lo = in.gap_lo;
            p.gap_hi = in.gap_hi;
            s.queue.push_back(std::move(p));
            ++s.stats.intents;
            continue;
        }
        const bool lane = follow_up_lane(s, in, tick);                                      // the click of an ant that is in a fight: its own, shorter delay, and no draw from the seat's generator
        if (!lane && !release_drawn) {
            // ONE delay for the whole decision: the reaction time, +- jitter_percent, from the seat's own generator. The commands of one look leave in the order they
            // were proposed (a per-command draw could turn "stop, then move" around), and a later look never leaves before an earlier one.
            const uint32_t d = s.profile.reaction_delay;
            const uint32_t spread = d * s.profile.jitter_percent / 100u;
            release = std::max<uint64_t>(tick + (d - spread) + s.rng.below(2u * spread + 1u), s.last_release);
            release = std::max<uint64_t>(release, hold_end_);                              // the start hold: nothing leaves before the hold's first tick (set_start_hold: the product's hold is tick 1, since the simulation does not run behind the dialog), whatever tick the look was on
            s.last_release = release;
            release_drawn = true;
        }
        const uint64_t at = (lane ? follow_up_release(s, in.command.ants, tick) : release) + (in.volley ? std::min<uint32_t>(in.later, kVolleyMaxLater) : 0u);   // (a volley click: later than the look's own time, never sooner)
        const size_t total = in.command.ants.size();
        const size_t step = sim::has_ant_list(in.command.type) ? cap : std::max<size_t>(total, 1u);
        for (size_t from = 0; from < std::max<size_t>(total, 1u); from += step) {
            Pending p;
            p.command = in.command;
            if (sim::has_ant_list(in.command.type)) {
                const size_t to = std::min(total, from + step);
                p.command.ants.assign(in.command.ants.begin() + static_cast<std::ptrdiff_t>(from), in.command.ants.begin() + static_cast<std::ptrdiff_t>(to));
            }
            p.priority = in.priority;
            p.release = at;
            p.expires = at + s.profile.intent_ttl;
            p.seq = s.next_seq++;
            if (chain != 0) {                                                               // the first step of a chain (one ant: allowed() saw to it)
                p.chain = chain;
                Chain c;
                c.ant = p.command.ants.empty() ? 0u : p.command.ants[0];
                s.chains[chain] = c;
            }
            s.queue.push_back(std::move(p));
            ++s.stats.intents;
        }
    }
    s.chain_base += orders.chains();
}

// The follow-up lane: the profile has it, the click is an attack that the bot marked, and every ant of it had an attack click released lately (it is in a fight)
bool BotController::follow_up_lane(const Seat& s, const Intent& in, uint64_t tick) const {
    if (!in.follow_up || s.profile.follow_up_reaction == 0 || in.chain != 0 || in.command.type != sim::CommandType::GroupAttack || in.command.ants.empty()) return false;
    for (const uint32_t id : in.command.ants) {
        const auto it = s.last_attack.find(id);
        if (it == s.last_attack.end() || tick > it->second + kFollowUpWindow) return false;
    }
    return true;
}

// follow_up_reaction ticks after the look, not before the start hold, and not before an older click that names one of the ants (the later click of a person wins: it must also leave later)
uint64_t BotController::follow_up_release(const Seat& s, const std::vector<uint32_t>& ants, uint64_t tick) const {
    uint64_t at = std::max<uint64_t>(tick + s.profile.follow_up_reaction, hold_end_);
    for (const Pending& q : s.queue) {
        if (q.release == kNever || q.release <= at) continue;                                // (a step of a timed chain after the first has no release time)
        for (const uint32_t id : q.command.ants) {
            if (std::find(ants.begin(), ants.end(), id) != ants.end()) {
                at = q.release;
                break;
            }
        }
    }
    return at;
}

// The token bucket: rate_milli_cps thousandths of a command per second = rate / 20 per tick (the remainder is carried, so the rate is exact). It does not fill before the hold's first tick
// (set_start_hold: the seat holds its one token): with the product's hold of 1 it fills from the first tick of the match.
void BotController::refill(Seat& s, uint64_t tick) const {
    if (hold_end_ != 0 && tick < hold_end_) return;
    const uint32_t sum = s.profile.rate_milli_cps + s.refill_carry;
    s.refill_carry = sum % kTicksPerSecond;
    s.tokens_milli = std::min<int64_t>(s.tokens_milli + sum / kTicksPerSecond, static_cast<int64_t>(s.profile.burst) * kToken);
}

void BotController::release(const sim::SimulationEngine& sim, Seat& s, uint64_t tick) {
    for (auto it = s.last_order.begin(); it != s.last_order.end();) {                 // the cool-down of an ant is over after reissue_cooldown ticks
        if (it->second + s.profile.reissue_cooldown <= tick) it = s.last_order.erase(it);
        else ++it;
    }
    for (auto it = s.last_attack.begin(); it != s.last_attack.end();) {               // an ant is in a fight for kFollowUpWindow ticks after its last attack click
        if (it->second + kFollowUpWindow < tick) it = s.last_attack.erase(it);
        else ++it;
    }
    if (s.cam_panning && tick >= s.cam_arrive_tick) {
        s.cam_x = s.cam_target_x;
        s.cam_y = s.cam_target_y;
        s.has_camera = true;
        s.cam_panning = false;
    }
    if (s.queue.empty()) {
        s.chains.clear();                                                               // (a chain with no step in the queue is over)
        return;
    }

    // 1. what could not be paid in time is dropped: the world has moved on, the bot finds out in its next look
    for (size_t i = 0; i < s.queue.size();) {
        if (tick <= s.queue[i].expires) {
            ++i;
            continue;
        }
        sim::Command gone = std::move(s.queue[i].command);
        if (s.queue[i].chain != 0 && s.queue[i].step == 0) s.chains[s.queue[i].chain].state = Chain::State::Broken;           // (the first step never left: the others do not)
        s.queue.erase(s.queue.begin() + static_cast<std::ptrdiff_t>(i));
        ++s.stats.expired;
        if (trace_ != nullptr) emit_bot_trace_command(*trace_, tick, s.seat, "expired", "ttl_expired", gone);
        s.bot->on_command(gone, Bot::Fate::Expired, tick);
    }

    // 2. ants that died (or never were the seat's) leave the commands that are due; a command that is left with none is never sent
    std::vector<uint32_t> alive;
    bool alive_known = false;
    for (size_t i = 0; i < s.queue.size();) {
        Pending& p = s.queue[i];
        if (p.release > tick || !sim::has_ant_list(p.command.type)) {
            ++i;
            continue;
        }
        if (!alive_known) {
            for (const sim::AntSnapshot& a : sim.get_world_state().ants) {
                if (a.player_id == s.seat && a.hp > 0 && a.state != sim::UnitState::Dead && a.state != sim::UnitState::Drowning) alive.push_back(a.id);
            }
            std::sort(alive.begin(), alive.end());
            alive_known = true;
        }
        std::vector<uint32_t> keep;
        for (const uint32_t id : p.command.ants) {
            if (std::binary_search(alive.begin(), alive.end(), id)) keep.push_back(id);
        }
        if (keep.size() != p.command.ants.size() && !p.trimmed) {
            p.trimmed = true;
            ++s.stats.pruned;
        }
        if (keep.empty()) {
            sim::Command gone = std::move(p.command);
            if (p.chain != 0 && p.step == 0) s.chains[p.chain].state = Chain::State::Broken;
            s.queue.erase(s.queue.begin() + static_cast<std::ptrdiff_t>(i));
            if (trace_ != nullptr) emit_bot_trace_command(*trace_, tick, s.seat, "pruned", "ants_dead", gone);
            s.bot->on_command(gone, Bot::Fate::Pruned, tick);
            continue;
        }
        p.command.ants = std::move(keep);
        ++i;
    }

    // 2b. the newest order wins among the orders that are due (the later click of a person wins): an ant that a newer due order names leaves every older due order, and an
    // older order that is left with no ant never leaves (Superseded). An order that is not due yet takes nothing from the ones before it: those leave first, in the order
    // they were proposed, and the anti-thrash cool-down spaces the next one out (a bot that re-issues an order at every look is not starved by its own newer looks).
    {
        std::vector<size_t> due;
        for (size_t i = 0; i < s.queue.size(); ++i) {
            if (s.queue[i].release <= tick && sim::has_ant_list(s.queue[i].command.type)) due.push_back(i);
        }
        if (due.size() > 1) {
            std::sort(due.begin(), due.end(), [&](size_t a, size_t b) { return s.queue[a].seq > s.queue[b].seq; });      // newest first
            std::vector<uint32_t> claimed;                                                                              // sorted
            std::vector<size_t> emptied;
            for (const size_t i : due) {
                std::vector<uint32_t>& ants = s.queue[i].command.ants;
                ants.erase(std::remove_if(ants.begin(), ants.end(), [&](uint32_t id) { return std::binary_search(claimed.begin(), claimed.end(), id); }), ants.end());
                if (ants.empty()) {
                    emptied.push_back(i);
                    continue;
                }
                for (const uint32_t id : ants) claimed.insert(std::upper_bound(claimed.begin(), claimed.end(), id), id);
            }
            std::sort(emptied.begin(), emptied.end(), std::greater<size_t>());                                           // erase from the back
            std::vector<sim::Command> gone;
            for (const size_t i : emptied) {
                gone.push_back(std::move(s.queue[i].command));
                if (s.queue[i].chain != 0 && s.queue[i].step == 0) s.chains[s.queue[i].chain].state = Chain::State::Broken;
                s.queue.erase(s.queue.begin() + static_cast<std::ptrdiff_t>(i));
                ++s.stats.superseded;
            }
            for (sim::Command& c : gone) {
                if (trace_ != nullptr) emit_bot_trace_command(*trace_, tick, s.seat, "superseded", "newer_order", c);
                s.bot->on_command(c, Bot::Fate::Superseded, tick);
            }
        }
    }

    // 2c. the steps of the timed chains that are under way, before the other orders of this tick: the sink keeps the order in which they come, and an order that was submitted first
    // is the first that the engine finds a path for
    release_timed(sim, s, tick);

    // 3. release what is due and paid for: the highest priority first, first come first served inside a class, except that the first click of a timed chain goes before the others of its class
    // (the engine finds paths in the order in which the orders reach it, one a tick: an order that was sent first would start the walk of the chain's ant a tick late and the second click would
    // come too early); inside a class, orders within the seat's virtual viewport (camera_radius tiles of (cam_x, cam_y)) go before orders that require a cross-map camera jump; an ant that was
    // ordered a moment ago is left alone unless the order is urgent. Switching attention to ants outside the current viewport incurs Profile::camera_pan_cooldown ticks before orders there release.
    const bool camera_enabled = camera_enabled_ && s.profile.camera_radius > 0 && s.profile.camera_pan_cooldown > 0;
    AntPosList ant_positions;
    bool positions_known = false;
    const auto ensure_positions = [&]() {
        if (positions_known) return;
        for (const sim::AntSnapshot& a : sim.get_world_state().ants) {
            if (a.player_id == s.seat && a.hp > 0 && a.state != sim::UnitState::Dead && a.state != sim::UnitState::Drowning) {
                ant_positions.emplace_back(a.id, sim::TileCoord{a.tile_x, a.tile_y});
            }
        }
        std::sort(ant_positions.begin(), ant_positions.end(), [](const std::pair<uint32_t, sim::TileCoord>& a, const std::pair<uint32_t, sim::TileCoord>& b) { return a.first < b.first; });
        positions_known = true;
    };
    const auto focus_in_view = [&](const sim::Command& cmd, bool& has_focus, sim::TileCoord& focus) -> bool {
        has_focus = false;
        if (!camera_enabled || !sim::has_ant_list(cmd.type)) return true;
        ensure_positions();
        has_focus = command_focus(cmd, ant_positions, focus);
        if (!has_focus || !s.has_camera) return true;
        const int32_t dist = std::max(std::abs(focus.x - s.cam_x), std::abs(focus.y - s.cam_y));
        return dist <= s.profile.camera_radius;
    };
    if (s.cam_panning && camera_enabled) {
        // If every pending spatial order in the pan target's viewport was pruned, superseded, or expired mid-pan, abort the empty pan.
        bool target_wanted = false;
        for (const Pending& q : s.queue) {
            if (q.release == kNever || !sim::has_ant_list(q.command.type)) continue;
            ensure_positions();
            sim::TileCoord qf{};
            if (!command_focus(q.command, ant_positions, qf)) continue;
            if (std::max(std::abs(qf.x - s.cam_target_x), std::abs(qf.y - s.cam_target_y)) <= s.profile.camera_radius) {
                target_wanted = true;
                break;
            }
        }
        if (!target_wanted) s.cam_panning = false;
    }
    bool live_chain_in_view = false;
    if (camera_enabled && s.has_camera && !s.chains.empty()) {
        for (const auto& entry : s.chains) {
            if (entry.second.state != Chain::State::Live) continue;
            ensure_positions();
            const auto it = std::lower_bound(ant_positions.begin(), ant_positions.end(), entry.second.ant,
                                             [](const std::pair<uint32_t, sim::TileCoord>& e, uint32_t want) { return e.first < want; });
            if (it != ant_positions.end() && it->first == entry.second.ant &&
                std::max(std::abs(it->second.x - s.cam_x), std::abs(it->second.y - s.cam_y)) <= s.profile.camera_radius) {
                live_chain_in_view = true;
                break;
            }
        }
    }
    const auto higher_priority_in_view_soon = [&](Priority cand_prio) -> bool {
        if (!camera_enabled || !s.has_camera) return false;
        const uint64_t horizon = tick + static_cast<uint64_t>(s.profile.camera_pan_cooldown);
        for (const Pending& q : s.queue) {
            if (q.release == kNever || q.release > horizon || q.priority <= cand_prio) continue;
            bool q_has_focus = false;
            sim::TileCoord qf{};
            if (focus_in_view(q.command, q_has_focus, qf) && q_has_focus) return true;
        }
        return false;
    };
    while (s.tokens_milli >= kToken) {
        size_t best = s.queue.size();
        bool best_in_view = false;
        bool best_has_focus = false;
        sim::TileCoord best_focus{};
        for (size_t i = 0; i < s.queue.size(); ++i) {
            const Pending& p = s.queue[i];
            if (p.release > tick) continue;
            if (p.chain != 0 && s.sink->applied_at(tick) <= s.last_spatial_applied) continue;   // timed chain heads must be the first path-requesting order applied on their turn boundary
            if (p.priority != Priority::Urgent) {
                bool held = false;
                for (const uint32_t id : p.command.ants) held = held || s.last_order.count(id) != 0;
                if (held) continue;
            }
            bool has_focus = false;
            sim::TileCoord focus{};
            const bool in_view = focus_in_view(p.command, has_focus, focus);
            if (s.cam_panning && has_focus) continue;                                   // mid-pan to another front: spatial orders wait until the camera arrives (HUD clicks still go through)
            if (has_focus && !in_view) {
                if (live_chain_in_view && p.priority != Priority::Urgent) continue;     // finish an active timed chain in the current viewport before panning away for routine work
                if (higher_priority_in_view_soon(p.priority)) continue;                 // don't pan away for a lower-priority chore right before an in-view Urgent order releases
            }
            if (best != s.queue.size()) {
                const Pending& b = s.queue[best];
                const bool head = p.chain != 0, best_head = b.chain != 0;      // (only the first step of a chain is in the queue with a release time: the others have kNever)
                const bool better = p.priority > b.priority ||
                                    (p.priority == b.priority &&
                                     ((head && !best_head) ||
                                      (head == best_head && ((in_view && !best_in_view) || (in_view == best_in_view && p.seq < b.seq)))));
                if (!better) continue;
            }
            best = i;
            best_in_view = in_view;
            best_has_focus = has_focus;
            best_focus = focus;
        }
        if (best == s.queue.size()) break;
        if (best_has_focus) {
            if (!s.has_camera) {
                s.cam_x = best_focus.x;
                s.cam_y = best_focus.y;
                s.has_camera = true;
            } else if (!best_in_view) {
                s.cam_panning = true;
                s.cam_target_x = best_focus.x;
                s.cam_target_y = best_focus.y;
                s.cam_arrive_tick = tick + static_cast<uint64_t>(s.profile.camera_pan_cooldown);
                ++s.stats.camera_jumps;
                break;
            }
        }
        const uint32_t chain = s.queue[best].chain;
        sim::Command c = std::move(s.queue[best].command);
        s.queue.erase(s.queue.begin() + static_cast<std::ptrdiff_t>(best));
        c.issuer = s.seat;                                                              // whatever the bot wrote: the seat speaks
        s.tokens_milli -= kToken;
        for (const uint32_t id : c.ants) s.last_order[id] = tick;
        if (c.type == sim::CommandType::GroupAttack) {
            for (const uint32_t id : c.ants) s.last_attack[id] = tick;
        }
        break_chains_of(s, c.ants, chain, tick);                                        // (the later click of a person wins: a chain that is under way for the ant is over)
        const uint64_t applies = s.sink->applied_at(tick);
        const sim::CommandResult result = s.sink->submit(c);
        if (sim::has_ant_list(c.type) && applies > s.last_spatial_applied) s.last_spatial_applied = applies;
        ++s.stats.released;
        if (is_rejection(result.status)) ++s.stats.rejected;
        if (trace_ != nullptr) {
            const bool rej = is_rejection(result.status);
            emit_bot_trace_command(*trace_, tick, s.seat, rej ? "rejected" : "sent", rejection_reason(result.status), c);
        }
        if (chain != 0) {                                                               // the first step of a chain: the others are counted from the moment it is applied
            Chain& ch = s.chains[chain];
            ch.state = result.accepted() ? Chain::State::Live : Chain::State::Broken;           // (a sink that refuses, a room that is paused, an order with no ant to take it: nothing to time)
            ch.applied = applies;
        }
        s.bot->on_command(c, Bot::Fate::Sent, tick);
    }
}

// A newer order that names an ant ends the timed chain that is under way for it (its steps are dropped by release_timed)
void BotController::break_chains_of(Seat& s, const std::vector<uint32_t>& ants, uint32_t except, uint64_t) {
    for (auto& entry : s.chains) {
        if (entry.first == except || entry.second.state == Chain::State::Broken) continue;
        if (std::find(ants.begin(), ants.end(), entry.second.ant) != ants.end()) entry.second.state = Chain::State::Broken;
    }
}

// The steps after the first of the timed chains (Intent::chain). A chain that is Live waits for the tick at which the sink would apply its next step inside the window that is counted from the
// tick at which the step before is applied; at that tick the step is paid for (the bucket may go into debt, which holds back the ordinary orders afterwards) and leaves at once. A step that
// would be applied after its window is dropped with the rest of the chain (Fate::Expired): the ant is not where the bot wanted it, and a late click would do harm (the bot sees it in its next look).
void BotController::release_timed(const sim::SimulationEngine& sim, Seat& s, uint64_t tick) {
    if (s.chains.empty()) return;
    std::vector<uint32_t> finished;
    for (auto& entry : s.chains) {
        const uint32_t id = entry.first;
        Chain& ch = entry.second;
        if (ch.state == Chain::State::Waiting) continue;                                 // (its first step is in the queue)
        bool open = true;
        while (open) {
            size_t at = s.queue.size();
            bool any = false;
            for (size_t i = 0; i < s.queue.size(); ++i) {
                if (s.queue[i].chain != id || s.queue[i].step == 0) continue;
                any = true;
                if (s.queue[i].step == ch.next_step) at = i;
            }
            if (!any) {                                                                  // nothing is left of it
                finished.push_back(id);
                break;
            }
            if (ch.state == Chain::State::Broken || at == s.queue.size()) {
                drop_chain(s, id, Bot::Fate::Expired, tick);
                finished.push_back(id);
                break;
            }
            const Pending& p = s.queue[at];
            const uint64_t applies = s.sink->applied_at(tick);
            if (applies < ch.applied + p.gap_lo) break;                                  // not yet
            if (applies > ch.applied + p.gap_hi) {                                       // too late: the click would do what the chain was made to avoid
                drop_chain(s, id, Bot::Fate::Expired, tick);
                finished.push_back(id);
                break;
            }
            bool alive = false;
            for (const sim::AntSnapshot& a : sim.get_world_state().ants) {
                if (a.id == ch.ant && a.player_id == s.seat && a.hp > 0 && a.state != sim::UnitState::Dead && a.state != sim::UnitState::Drowning) alive = true;
            }
            if (!alive) {
                drop_chain(s, id, Bot::Fate::Pruned, tick);
                finished.push_back(id);
                break;
            }
            sim::Command c = std::move(s.queue[at].command);
            s.queue.erase(s.queue.begin() + static_cast<std::ptrdiff_t>(at));
            c.issuer = s.seat;
            s.tokens_milli -= kToken;
            s.last_order[ch.ant] = tick;
            const sim::CommandResult result = s.sink->submit(c);
            if (sim::has_ant_list(c.type) && applies > s.last_spatial_applied) s.last_spatial_applied = applies;
            ++s.stats.released;
            if (is_rejection(result.status)) ++s.stats.rejected;
            if (trace_ != nullptr) {
                const bool rej = is_rejection(result.status);
                emit_bot_trace_command(*trace_, tick, s.seat, rej ? "rejected" : "sent", rej ? rejection_reason(result.status) : "chain_step", c);
            }
            if (!result.accepted()) ch.state = Chain::State::Broken;
            ch.applied = applies;
            ++ch.next_step;
            s.bot->on_command(c, Bot::Fate::Sent, tick);
        }
    }
    for (const uint32_t id : finished) s.chains.erase(id);
}

// Drops every step of a chain that is still in the queue and tells the bot
void BotController::drop_chain(Seat& s, uint32_t chain, Bot::Fate fate, uint64_t tick) {
    for (size_t i = 0; i < s.queue.size();) {
        if (s.queue[i].chain != chain) {
            ++i;
            continue;
        }
        sim::Command gone = std::move(s.queue[i].command);
        s.queue.erase(s.queue.begin() + static_cast<std::ptrdiff_t>(i));
        if (fate == Bot::Fate::Pruned) ++s.stats.pruned;
        else ++s.stats.expired;
        if (trace_ != nullptr) {
            emit_bot_trace_command(*trace_, tick, s.seat, fate == Bot::Fate::Pruned ? "pruned" : "expired", fate == Bot::Fate::Pruned ? "chain_ant_dead" : "chain_expired", gone);
        }
        s.bot->on_command(gone, fate, tick);
    }
}

}  // namespace ants::ai
