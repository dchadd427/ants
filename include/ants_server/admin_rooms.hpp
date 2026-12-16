#pragma once

// The admin page's "Rooms" section (docs/MAP_SUBMISSIONS.md, "The admin page"): what goes on in the server's rooms, and the force-close of a stuck one. These are the two routes of the submissions door's admin API
// (submissions_http.hpp): the door has checked the pass, and for a change the CSRF token, the same origin and the JSON body, before anything here is called.
//
//   GET  /admin/api/rooms              the rooms that wait, load or run (a match that is paused says so), at most kAdminRoomsMax
//   POST /admin/api/rooms/<code>/close closes one (RoomManager::close_room: off the live list, its restart record deleted) and writes "room_closed" to the admin log
//
// Every text in an answer that a person typed or chose (a player's name, the room's title, the map's name, the code) is data, never an instruction: the answer says which fields they are.

#include <cstdint>
#include <string>

#include "ants_ctl/http.hpp"
#include "ants_server/admin_pass.hpp"

namespace ants::server {

class AdminAudit;
class RoomManager;

/// The most rooms one answer lists (the ones that run or are paused come first), so that the answer stays small on a server with many
inline constexpr size_t kAdminRoomsMax = 200;

/// Answers one call whose tail is "rooms" or starts with "rooms/" (SubmissionApi::set_room_routes). `now_s` is the wall clock, `now_ms` the main loop's steady clock.
ctl::HttpResponse handle_admin_rooms(RoomManager& rooms, AdminAudit& audit, const ctl::HttpRequest& request, const AdminIdentity& who, const std::string& tail, int64_t now_s, uint32_t now_ms);

}  // namespace ants::server
