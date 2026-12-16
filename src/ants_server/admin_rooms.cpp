#include "ants_server/admin_rooms.hpp"

#include <algorithm>
#include <vector>

#include "ants_net/protocol.hpp"
#include "ants_server/admin_audit.hpp"
#include "ants_server/room_manager.hpp"
#include "ants_server/upload_common.hpp"

namespace ants::server {

namespace {

using ctl::HttpResponse;
using ctl::JsonValue;

bool over(const RoomStatus& s) { return s.state == RoomState::Finished || s.state == RoomState::Failed; }

const char* phase_of(const RoomStatus& s) {
    if (s.paused) return "paused";
    if (s.state == RoomState::Running) return "playing";
    if (s.state == RoomState::Loading) return "loading";
    return s.starting ? "starting" : "waiting";
}

// 0: a match that is paused, 1: a match that runs or loads, 2: a room that waits
int rank_of(const RoomStatus& s) { return s.paused ? 0 : s.state == RoomState::Waiting ? 2 : 1; }

const RoomStatus::Bot* bot_at(const RoomStatus& s, size_t seat) {
    for (const RoomStatus::Bot& b : s.bots) {
        if (b.seat == seat) return &b;
    }
    return nullptr;
}

JsonValue room_row(const RoomStatus& s) {
    JsonValue row = JsonValue::make_object();
    row.set("slot", JsonValue::make_int(room_slot_of_code(s.code)));          // (0: the code has no slot number)
    row.set("code", JsonValue::make_string(s.code));
    row.set("map", JsonValue::make_string(s.map));
    row.set("title", JsonValue::make_string(s.title));
    row.set("state", JsonValue::make_string(room_state_name(s.state)));
    row.set("phase", JsonValue::make_string(phase_of(s)));
    JsonValue players = JsonValue::make_array();
    for (size_t seat = 0; seat < s.names.size(); ++seat) {
        const RoomStatus::Bot* bot = bot_at(s, seat);
        const bool here = (s.connected & (1u << seat)) != 0;
        if (s.names[seat].empty() && bot == nullptr && !here) continue;       // (an empty seat)
        JsonValue p = JsonValue::make_object();
        p.set("seat", JsonValue::make_int(static_cast<int64_t>(seat)));
        p.set("name", JsonValue::make_string(s.names[seat].empty() && bot != nullptr ? bot->name : s.names[seat]));
        p.set("kind", JsonValue::make_string(bot != nullptr ? "bot" : "person"));
        p.set("bot", JsonValue::make_bool(bot != nullptr));
        p.set("connected", JsonValue::make_bool(bot != nullptr || here));     // (a bot runs in the server: it is always there)
        players.push_back(std::move(p));
    }
    row.set("players", std::move(players));
    row.set("elapsed_seconds", JsonValue::make_int(s.age_ms / 1000u));
    row.set("paused", JsonValue::make_bool(s.paused));
    row.set("paused_seconds", JsonValue::make_int(s.paused_s));
    row.set("max_pause_seconds", JsonValue::make_int(s.max_pause_ms / 1000u));
    row.set("live_id", s.live_id.empty() ? JsonValue::make_null() : JsonValue::make_string(s.live_id));
    return row;
}

void mark_untrusted(JsonValue& o) {
    o.set("untrusted", JsonValue::make_bool(true));
    JsonValue fields = JsonValue::make_array();
    for (const char* f : {"code", "map", "title", "name"}) fields.push_back(JsonValue::make_string(f));
    o.set("untrusted_fields", std::move(fields));
}

HttpResponse list_rooms(RoomManager& rooms, uint32_t now_ms) {
    std::vector<RoomStatus> open = rooms.list(now_ms);
    open.erase(std::remove_if(open.begin(), open.end(), over), open.end());
    std::stable_sort(open.begin(), open.end(), [](const RoomStatus& a, const RoomStatus& b) {
        const int ra = rank_of(a);
        const int rb = rank_of(b);
        return ra != rb ? ra < rb : a.age_ms > b.age_ms;                      // (the longest first within a kind: the stuck one is near the top)
    });
    JsonValue arr = JsonValue::make_array();
    for (size_t i = 0; i < open.size() && i < kAdminRoomsMax; ++i) arr.push_back(room_row(open[i]));
    JsonValue o = JsonValue::make_object();
    o.set("total", JsonValue::make_int(static_cast<int64_t>(open.size())));
    o.set("rooms", std::move(arr));
    mark_untrusted(o);
    return json_reply(200, o);
}

HttpResponse close_one(RoomManager& rooms, AdminAudit& audit, const AdminIdentity& who, const std::string& code, int64_t now_s, uint32_t now_ms) {
    RoomStatus before;
    if (code.empty() || !net::valid_room_code(code) || !rooms.status(code, before, now_ms) || over(before)) return error_reply(404, "no_room", "There is no open room with that code.");
    JsonValue row = room_row(before);                                        // (what it was: the close empties it)
    if (!rooms.close_room(code, now_ms)) return error_reply(404, "no_room", "There is no open room with that code.");
    size_t people = 0;
    size_t bots = 0;
    for (const JsonValue& p : row.get("players").items()) (p.get("bot").as_bool_or(false) ? bots : people) += 1;
    const std::string detail = before.map + ", " + std::to_string(people) + " people, " + std::to_string(bots) + " bots, " + phase_of(before) + ", paused " + std::to_string(before.paused_s) + " s";
    audit.record(Actor{who.ref, who.name}, now_s, "room_closed", code, detail);
    JsonValue o = JsonValue::make_object();
    o.set("closed", std::move(row));
    mark_untrusted(o);
    return json_reply(200, o);
}

}  // namespace

HttpResponse handle_admin_rooms(RoomManager& rooms, AdminAudit& audit, const ctl::HttpRequest& request, const AdminIdentity& who, const std::string& tail, int64_t now_s, uint32_t now_ms) {
    if (request.method == "GET") return tail == "rooms" ? list_rooms(rooms, now_ms) : not_found();
    const size_t prefix = 6;                                                 // "rooms/"
    const size_t suffix = 6;                                                 // "/close"
    if (request.method != "POST" || tail.size() < prefix + suffix || tail.compare(0, prefix, "rooms/") != 0 || tail.compare(tail.size() - suffix, suffix, "/close") != 0) return not_found();
    return close_one(rooms, audit, who, tail.substr(prefix, tail.size() - prefix - suffix), now_s, now_ms);
}

}  // namespace ants::server
