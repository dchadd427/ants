// Mid-match bot takeover (room.hpp "Mid-match bot takeover", docs/BOT_TAKEOVER.md): a person's seat that is gone for good is played on by a server bot instead of being dropped.
//
// Why nothing has to catch up: the room's referee runs the match on its own engine, and every machine runs exactly the turns that the referee's session seals. The bot that takes a seat over looks at the
// referee's engine, which IS the match at this turn, and its commands go into the same sequencer as every bot's and every person's (Room::BotSink -> HostSession::submit_bot). What the clients, the
// recording and a replay of it run is the turn stream and nothing else, so a takeover changes no turn, no replay field and no rule: the seat simply is not dropped (no Drop is sealed) and from this turn
// on its orders are the bot's.
#include "ants_server/room.hpp"

#include "ants_net/name_rules.hpp"

#include <string>

namespace ants::server {

namespace {

// "Bot (Medium) took over Ann (Green)": the room's notice to the people at the table (a Chat from the room itself, protocol 11). The name is cut, at a whole letter, when the line would be longer than a chat line.
// A seat whose person gave no name is called by its color alone.
std::string takeover_line(const std::string& name, uint8_t seat, net::FillLevel level) {
    const std::string kBefore = net::fill_bot_name(level) + " took over ";
    const std::string color = net::seat_color_word(seat);
    if (name.empty()) return kBefore + color;
    const std::string after = " (" + color + ")";
    const size_t fixed = kBefore.size() + after.size();               // (ASCII: a byte is a character)
    std::string shown = name;
    if (fixed < net::kMaxChatChars && net::utf8_length(shown) > net::kMaxChatChars - fixed) shown = net::clip_wire_name(shown, net::kMaxChatChars - fixed);
    return kBefore + shown + after;
}

}  // namespace

// The session's question, at the moment it would seal the Drop of a person's seat that is gone for good. Yes when the room lets bots take seats over and a bot can play this one: the match runs (the
// countdown before the first turn included), it has no Fog of War (bots and fog never mix), it is not over, the seat is a person's of the match and nobody took it over before, and another person is still
// at the table (present, or held for a lost link that may come back). The last person who goes is dropped as before, so a room that everybody left ends "everybody left" and no match of bots alone is left
// running. The answer only marks the seat: its bot sits down after the session's pass (seat_takeovers), never inside it.
bool Room::want_take_over(uint8_t seat) {
    if (!spec_.bot_takeover || spec_.bots_only || state_ != RoomState::Running || session_ == nullptr || sim_ == nullptr) return false;
    if (seat >= sim::MAX_PLAYERS || (roster_ & (1u << seat)) == 0 || (taken_over_ & (1u << seat)) != 0) return false;
    if (sim_->is_fog_of_war_enabled() || sim_->is_match_over() || sim_->is_player_dropped(seat)) return false;
    for (const ai::BotSpec& b : bot_specs_) {
        if (b.seat == seat) return false;                                 // (a bot's seat is never a person's)
    }
    bool others = false;
    for (uint8_t s = 0; s < sim::MAX_PLAYERS; ++s) {
        if (s == seat || session_->is_bot_seat(s)) continue;
        others = others || session_->client_present(s) || session_->seat_held(s);
    }
    if (!others) return false;
    taken_over_ = static_cast<uint8_t>(taken_over_ | (1u << seat));
    takeover_due_ = static_cast<uint8_t>(takeover_due_ | (1u << seat));
    return true;
}

// After the session's pass: every seat that was taken over in it gets its bot (a standard bot of the chosen level), the people at the table are told, and the server's log says which seat at which
// turn (never a name or a key). The restart record ends here: it holds the turns and the room's bots from the start, and a room brought back from it would hold this seat for its person again.
void Room::seat_takeovers() {
    const uint8_t due = takeover_due_;
    takeover_due_ = 0;
    if (state_ != RoomState::Running || session_ == nullptr || sim_ == nullptr) return;
    bool any = false;
    for (uint8_t seat = 0; seat < sim::MAX_PLAYERS; ++seat) {
        if ((due & (1u << seat)) == 0) continue;
        const auto level = session_->takeover_level(seat);
        const auto difficulty = level == net::FillLevel::Easy ? ai::Level::Easy
                              : level == net::FillLevel::Hard ? ai::Level::Hard : ai::Level::Medium;
        const ai::BotSpec bot{seat, "standard", difficulty};
        std::string why;
        const std::string where = "room " + spec_.code + ": seat " + std::to_string(static_cast<unsigned>(seat));
        if (!seat_match_bot(bot, why)) {                                  // (cannot happen: the question checked the seat, the fog and the roster; the seat then stays in the match with no orders)
            notes_.push_back(where + " was to be taken over by a bot at turn " + std::to_string(session_->turns_sealed()) + " and the bot could not sit down: " + why);
            continue;
        }
        any = true;
        session_->notice(takeover_line(names_[seat], seat, level));
        notes_.push_back(where + " was taken over by a bot (" + std::string(ai::level_name(difficulty)) + ") at turn " + std::to_string(session_->turns_sealed()) + ": its person went for good");
    }
    if (any) record_stop("a bot took over a seat: a restart record cannot say that the seat is a bot's now, so a restart would end this match");
}

}  // namespace ants::server
