// Tests of the room before a match: the rematch of a lobby room (docs/NETWORK_PORT.md "Protocol 16", net::HostLobby (7)): what a lobby room's match gives for the lobby that follows it, the reserved seats of
// that lobby and the way back into them (N4.41 - N4.49b)
#include "lobby_fixtures.hpp"

namespace {

// A guest that is a page (the front page) and shows a key: a person whose page comes back to the room
ClientLobby::Config page_with_key(const std::string& name, const SeatKey& key) {
    ClientLobby::Config cc = page_config(name);
    cc.key = key;
    return cc;
}

// A lobby room goes as far as its match: Ann's and Bob's pages join (Ann leads), Ann's plan and START, both pages go and their games take their seats over with the keys, the owner starts, the games
// load and the match begins. The keys of Ann and Bob (zero when a step did not happen: the test looks at the phase).
std::pair<SeatKey, SeatKey> play_to_begun(Room& room, const PlanMsg& plan, bool make_public = false) {
    const size_t ann = join_with(room, page_config("Ann"));
    room.run(100);
    const size_t bob = join_with(room, page_config("Bob"));
    room.run(100);
    room.guests[ann].lobby->request_plan(plan);
    room.run(100);
    if (make_public) {                                     // (Ann, who leads, makes the room public before START)
        room.guests[ann].lobby->request_visibility(true);
        room.run(100);
    }
    room.guests[ann].lobby->request_start();
    room.run(100);
    const SeatKey a = room.guests[ann].lobby->key();
    const SeatKey b = room.guests[bob].lobby->key();
    room.guests[ann].client_end->close();
    room.guests[bob].client_end->close();
    room.run(100);
    const size_t ga = join_keyed(room, "Ann", a);
    const size_t gb = join_keyed(room, "Bob", b);
    room.run(200);
    room.host.take_events();
    room.host.start(5, 6, room.now);                       // (the owner starts: a server's room seats the plan's bots first, which is no business of these tests)
    room.run(100);
    room.guests[ga].lobby->report_loaded(true);
    room.guests[gb].lobby->report_loaded(true);
    room.host.host_loaded(true);
    room.run(100);
    return {a, b};
}

// The same with three persons, Ann, Bob and Cat (seats 0, 1 and 2), whose games tell what they run on (`platforms`, in that order: protocol 15): the keys of the three
std::array<SeatKey, 3> play_three_to_begun(Room& room, const PlanMsg& plan, const std::array<uint8_t, 3>& platforms) {
    static const char* const kNames[3] = {"Ann", "Bob", "Cat"};
    std::array<size_t, 3> pages{};
    for (size_t i = 0; i < 3; ++i) {
        pages[i] = join_with(room, page_config(kNames[i]));
        room.run(100);
    }
    room.guests[pages[0]].lobby->request_plan(plan);
    room.run(100);
    room.guests[pages[0]].lobby->request_start();
    room.run(100);
    std::array<SeatKey, 3> keys{};
    for (size_t i = 0; i < 3; ++i) keys[i] = room.guests[pages[i]].lobby->key();
    for (size_t i = 0; i < 3; ++i) room.guests[pages[i]].client_end->close();
    room.run(100);
    std::array<size_t, 3> games{};
    for (size_t i = 0; i < 3; ++i) {
        ClientLobby::Config cc;
        cc.name = kNames[i];
        cc.key = keys[i];
        cc.platform = platforms[i];
        games[i] = join_with(room, cc);
    }
    room.run(200);
    room.host.take_events();
    room.host.start(5, 6, room.now);
    room.run(100);
    for (size_t i = 0; i < 3; ++i) room.guests[games[i]].lobby->report_loaded(true);
    room.host.host_loaded(true);
    room.run(100);
    return keys;
}

// A lobby room that is opened again from `r` (what the server does when the match is over), at the time `now`
bool reopened(Room& room, const Rematch& r) { return room.host.reopen(r, room.now); }

// A rematch of Ann (seat 0, first in the order) and Bob (seat 1, second) on TINY.LVL, with the plan `plan`
Rematch rematch_of(const std::array<PlanKind, sim::MAX_PLAYERS>& plan, uint8_t team_a = kNoTeam, uint8_t team_b = kNoTeam) {
    Rematch r;
    r.map_name = "TINY.LVL";
    r.plan = plan;
    if (team_a != kNoTeam || team_b != kNoTeam) r.seat_teams = sim::pack_pair_2v2(team_a, team_b);
    r.people.push_back(Rematch::Person{0, "Ann", key_with(1), 1, static_cast<uint8_t>(kPlatformBrowser | kOsMacos)});
    r.people.push_back(Rematch::Person{1, "Bob", key_with(2), 2, static_cast<uint8_t>(kPlatformBrowser | kOsWindows)});
    return r;
}

}  // namespace

void run_lobby_rematch_tests() {
    using K = PlanKind;

    TEST_CASE("N4.41 The Rematch (A Lobby Room Opened Again After Its Match): A Lobby Room Whose Match Has Begun Gives Its Plan (The Map, What Each Color Is, The Teams, The Mode) And Every Person Of Its Start (Seat, Name, Key, Place In The Order, Platform); A Fresh Lobby Room Takes It With Zero Locked Seat Reservations (All Human Slots Open Immediately); What Does Not Fit Changes Nothing") {
        {   // what a match gives (including normalizing human-occupied slots to PlanKind::Open on reopen)
            Room room(lobby_room_config(140));
            ASSERT_TRUE(room.host.rematch().people.empty());                                         // (no match yet)
            const auto keys = play_to_begun(room, plan_of({K::Open, K::Open, K::Easy, K::Nobody}, 0, 2));
            ASSERT_EQ(room.host.phase(), HostLobby::Phase::Begun);
            const Rematch r = room.host.rematch();
            ASSERT_EQ(r.map_name, std::string("TINY.LVL"));
            ASSERT_TRUE(r.plan == (std::array<K, 4>{K::Open, K::Open, K::Easy, K::Nobody}) && r.seat_teams == sim::pack_pair_2v2(0, 2) && r.mode == 0);
            ASSERT_EQ(r.people.size(), size_t{2});
            ASSERT_TRUE(r.people[0].seat == 0 && r.people[0].name == "Ann" && key_matches(r.people[0].key, keys.first) && r.people[0].order == 1u);
            ASSERT_TRUE(r.people[1].seat == 1 && r.people[1].name == "Bob" && key_matches(r.people[1].key, keys.second) && r.people[1].order == 2u);
            Room plain(keyed_server_config(141));                                                     // a room that is no lobby room gives nothing
            plain.join_seat("Ann");
            plain.join_seat("Bob");
            ASSERT_TRUE(plain.host.start(5, 6, plain.now));
            plain.run(100);
            ASSERT_TRUE(plain.host.rematch().people.empty());
        }
        {   // a fresh lobby room takes it: zero locked/reserved seats, open colors immediately joinable
            ASSERT_EQ(kLobbyReserveMs, 0u);
            Room room(lobby_room_config(142), false);
            Rematch r = rematch_of({K::Open, K::Open, K::Easy, K::Nobody}, 0, 2);
            r.map_name = "SMALL.LVL";
            r.mode = 1;
            ASSERT_TRUE(reopened(room, r));
            const RoomMsg& m = room.host.room();
            ASSERT_TRUE(layout(m).empty());                                                             // no ghost players pre-occupying seats
            ASSERT_EQ(plan_text(m), std::string("ooen 0+2"));
            ASSERT_TRUE(m.map_name == "SMALL.LVL" && m.mode == 1 && m.lobby() && !m.starting());
            ASSERT_EQ(m.leader, kNoLeader);                                                             // nobody leads before somebody joins
            ASSERT_EQ(games_text(m), std::string("0000"));
            ASSERT_TRUE(!room.host.reserved(0) && !room.host.reserved(1) && !room.host.reserved(2) && !room.host.any_reserved());
            ASSERT_EQ(room.host.open_colors(), size_t{2});
            ASSERT_EQ(room.host.present(), size_t{0});
            ASSERT_EQ(room.host.humans(), size_t{0});
            ASSERT_FALSE(reopened(room, r));                                                            // once
        }
        {   // what does not fit changes nothing
            const auto refused = [](const Rematch& r, HostLobby::Config hc) {
                Room room(hc, false);
                return !room.host.reopen(r, room.now) && layout(room.host.room()).empty() && !room.host.any_reserved();
            };
            Rematch twice = rematch_of({K::Open, K::Open, K::Open, K::Open});
            twice.people[1].seat = 0;
            ASSERT_TRUE(refused(twice, lobby_room_config(143)));                                        // a seat twice
            Rematch same_key = rematch_of({K::Open, K::Open, K::Open, K::Open});
            same_key.people[1].key = same_key.people[0].key;
            ASSERT_TRUE(refused(same_key, lobby_room_config(144)));                                     // a key twice
            Rematch no_key = rematch_of({K::Open, K::Open, K::Open, K::Open});
            no_key.people[1].key = SeatKey{};
            ASSERT_TRUE(refused(no_key, lobby_room_config(145)));                                       // a person without a key
            Rematch bad_teams = rematch_of({K::Open, K::Open, K::Open, K::Open});
            bad_teams.seat_teams = 0x55;                                                                // 4 seats on Team 1 (4v0 invalid)
            ASSERT_TRUE(refused(bad_teams, lobby_room_config(146)));
            bad_teams.seat_teams = 0x03;                                                                // illegal 2-bit role 3
            ASSERT_TRUE(refused(bad_teams, lobby_room_config(146)));
            Rematch bad_title = rematch_of({K::Open, K::Open, K::Open, K::Open});
            bad_title.room_title = "Bad <script> Title";
            ASSERT_TRUE(refused(bad_title, lobby_room_config(146)));
            Rematch nobody = rematch_of({K::Open, K::Open, K::Open, K::Open});
            nobody.people.clear();
            ASSERT_TRUE(refused(nobody, lobby_room_config(147)));
            ASSERT_TRUE(refused(rematch_of({K::Open, K::Open, K::Open, K::Open}), keyed_server_config(148)));        // a room that is no lobby room
            Room busy(lobby_room_config(149));                                                          // a room that somebody is in
            busy.join_seat("Cat");
            ASSERT_FALSE(busy.host.reopen(rematch_of({K::Open, K::Open, K::Open, K::Open}), busy.now));
            ASSERT_EQ(layout(busy.host.room()), std::string("Cat@0"));
        }
    } TEST_END();

    TEST_CASE("N4.42 Open Immediately Post-Match: Newcomers Join Any Open Slot Immediately Even Before Prior Players Return; Returning Players Reclaim Their Preferred Color When Open (Or Next Open Color If Taken) And Restore Host Order") {
        {   // newcomers join immediately before any prior player returns; returning players still get remaining open colors & host order
            Room room(lobby_room_config(150), false);
            ASSERT_TRUE(reopened(room, rematch_of({K::Open, K::Open, K::Easy, K::Open})));
            const size_t stranger = join_with(room, page_config("Sid"));
            room.run(200);
            ClientLobby& sid = *room.guests[stranger].lobby;
            ASSERT_TRUE(sid.phase() == ClientLobby::Phase::InRoom && sid.my_seat() == 3 && sid.is_leader());
            ASSERT_FALSE(room.host.any_reserved());

            // Bob returns with his key: his color (1) is still Open, so he reclaims color 1 and leads ahead of newcomer Sid (order 2 < 3)
            const size_t bob_page = join_with(room, page_with_key("Bob", key_with(2)));
            room.run(200);
            ClientLobby& bp = *room.guests[bob_page].lobby;
            ASSERT_TRUE(bp.phase() == ClientLobby::Phase::InRoom && bp.my_seat() == 1 && key_matches(bp.key(), key_with(2)));
            ASSERT_TRUE(bp.is_leader() && !sid.is_leader() && room.host.returns() == 1u);

            // Ann returns with her key: Sid took the unclaimed color, so Ann returns to color 0 and reclaims host lead (order 1 < 2 < 3)!
            const size_t ann_page = join_with(room, page_with_key("Ann", key_with(1)));
            room.run(200);
            ClientLobby& ap = *room.guests[ann_page].lobby;
            ASSERT_TRUE(ap.phase() == ClientLobby::Phase::InRoom && ap.my_seat() == 0 && key_matches(ap.key(), key_with(1)));
            ASSERT_TRUE(ap.is_leader() && !bp.is_leader() && !sid.is_leader() && room.host.returns() == 2u);
            ASSERT_EQ(layout(room.host.room()), std::string("Ann@0 Bob@1 Sid@3"));
            ap.leave();                                                                                 // Ann leaves: Bob leads (before newcomer Sid)
            room.run(200);
            ASSERT_EQ(room.host.leader(), 1);
        }
        {   // when nobody took their color first, both returning players get their exact previous colors back regardless of arrival order
            Room room(lobby_room_config(1501), false);
            ASSERT_TRUE(reopened(room, rematch_of({K::Open, K::Open, K::Easy, K::Open})));
            const size_t bob_page = join_with(room, page_with_key("Bob", key_with(2)));
            room.run(200);
            ASSERT_TRUE(room.guests[bob_page].lobby->my_seat() == 1 && room.guests[bob_page].lobby->is_leader());
            const size_t ann_page = join_with(room, page_with_key("Ann", key_with(1)));
            room.run(200);
            ASSERT_TRUE(room.guests[ann_page].lobby->my_seat() == 0 && room.guests[ann_page].lobby->is_leader() && !room.guests[bob_page].lobby->is_leader());
            ASSERT_EQ(layout(room.host.room()), std::string("Ann@0 Bob@1"));
        }
    } TEST_END();

    TEST_CASE("N4.43 Post-Match START Never Deadlocks On Absent Players: Leader Can Start Game 2 Immediately With Bots Or Whoever Joined; Returning Leader Clears Previous Temporary Leader's Ready Mark") {
        {   // Bob never returns: Ann returns alone to a room with a planned Easy bot and starts Game 2 immediately without waiting on Bob!
            Room room(lobby_room_config(151), false);
            ASSERT_TRUE(reopened(room, rematch_of({K::Open, K::Open, K::Easy, K::Nobody})));
            const size_t ann = join_with(room, page_with_key("Ann", key_with(1)));
            room.run(200);
            ClientLobby& ap = *room.guests[ann].lobby;
            ASSERT_TRUE(ap.is_leader() && !room.host.any_reserved());
            ASSERT_TRUE(ap.request_start());
            room.run(200);
            ASSERT_TRUE(room.host.starting() && ap.room().starting());
            ASSERT_TRUE(notices_of(ap).empty());
        }
        {   // Cat never returns; Ann returns and newcomer Sid joins Bob's open slot: START waits only for present guest Sid's Ready, then starts!
            Room room(lobby_room_config(152), false);
            Rematch r = rematch_of({K::Open, K::Open, K::Open, K::Open});
            r.people.push_back(Rematch::Person{2, "Cat", key_with(3), 3, 0});
            ASSERT_TRUE(reopened(room, r));
            const size_t ann = join_with(room, page_with_key("Ann", key_with(1)));
            const size_t sid = join_with(room, page_config("Sid"));
            room.run(200);
            ClientLobby& ap = *room.guests[ann].lobby;
            ASSERT_TRUE(ap.request_start());
            room.run(200);
            ASSERT_FALSE(room.host.starting());
            ASSERT_EQ(notices_of(ap), (std::vector<std::string>{"Sid is not ready yet."}));
            pages_ready(room, {sid});
            ASSERT_TRUE(ap.request_start());
            room.run(200);
            ASSERT_TRUE(room.host.starting() && ap.room().starting());
        }
        {   // a person who is ready and comes to lead starts with no mark, and still has none when the match's host returns and leads again
            Room room(lobby_room_config(153), false);
            Rematch r = rematch_of({K::Open, K::Open, K::Open, K::Nobody});
            r.people.push_back(Rematch::Person{2, "Cat", key_with(3), 3, 0});
            ASSERT_TRUE(reopened(room, r));
            const size_t bob = join_with(room, page_with_key("Bob", key_with(2)));
            room.run(200);
            const size_t cat = join_with(room, page_with_key("Cat", key_with(3)));
            room.run(200);
            ASSERT_TRUE(room.guests[bob].lobby->is_leader() && !room.guests[cat].lobby->is_leader());
            pages_ready(room, {cat});
            ASSERT_TRUE(room.host.ready(2));
            room.guests[bob].lobby->leave();
            room.run(200);
            ASSERT_TRUE(room.guests[cat].lobby->is_leader() && !room.host.ready(2));
            const size_t ann = join_with(room, page_with_key("Ann", key_with(1)));
            room.run(200);
            ASSERT_TRUE(room.guests[ann].lobby->is_leader() && !room.guests[cat].lobby->is_leader());
            ASSERT_TRUE(!room.host.ready(2) && !room.host.everyone_ready());
        }
    } TEST_END();

    TEST_CASE("N4.44 Returned Guests Are Normal Lobby Guests: Held For hold_ms On Disconnect, Silenced On Dead Links, And Movable Across Colors") {
        HostLobby::Config hc = lobby_room_config(153);
        hc.hold_ms = 5000;
        hc.silence_ms = 3000;
        Room room(hc, false);
        ASSERT_TRUE(reopened(room, rematch_of({K::Open, K::Open, K::Open, K::Open})));
        const size_t ann = join_with(room, page_with_key("Ann", key_with(1)));
        const size_t bob = join_with(room, page_with_key("Bob", key_with(2)));
        room.run(200);
        ASSERT_TRUE(room.host.present() == 2u && !room.host.any_reserved());
        ASSERT_TRUE(room.guests[ann].lobby->request_seat_move(1, 3));
        room.run(200);
        ASSERT_TRUE(room.host.occupied(3) && !room.host.occupied(1));
        room.guests[bob].frozen = true;
        room.run(4000);
        ASSERT_FALSE(room.guests[bob].host_end->is_open());
        ASSERT_TRUE(room.host.held(3) && room.host.silences() >= 1u);
        room.run(6000);
        ASSERT_TRUE(!room.host.occupied(3) && room.host.hold_expiries() == 1u);
    } TEST_END();

    TEST_CASE("N4.45 Platform Return Affinity & Key Takeover: Browser And Desktop Electron Get Return Affinity, Native Phone Apps Have None And Join Open Slots Immediately; Full Rooms Reject Extra Joiners; Duplicate Tab Keys Supersede Cleanly") {
        {   // Ann (browser), Bob (Android native), Cat (desktop Windows)
            Room room(lobby_room_config(154));
            const auto keys = play_three_to_begun(room, plan_of({K::Open, K::Open, K::Open, K::Hard}), {static_cast<uint8_t>(kPlatformBrowser | kOsOther), kOsAndroid, kOsWindows});
            ASSERT_EQ(room.host.phase(), HostLobby::Phase::Begun);
            const Rematch r = room.host.rematch();
            ASSERT_EQ(r.people.size(), size_t{2});
            ASSERT_TRUE(r.people[0].seat == 0 && key_matches(r.people[0].key, keys[0]) && r.people[1].seat == 2 && key_matches(r.people[1].key, keys[2]));
            ASSERT_TRUE(r.plan == (std::array<K, 4>{K::Open, K::Open, K::Open, K::Hard}));

            // In the reopened lobby, ALL 3 Open slots are immediately open — Bob's phone app can join BEFORE anyone returns!
            Room next(lobby_room_config(155), false);
            ASSERT_TRUE(reopened(next, r));
            ASSERT_TRUE(layout(next.host.room()).empty() && !next.host.any_reserved());
            ClientLobby::Config phone;
            phone.name = "Bob";
            phone.platform = kOsAndroid;
            phone.want_seat = 1;
            const size_t bob = join_with(next, phone);
            next.run(200);
            ASSERT_TRUE(next.guests[bob].lobby->phase() == ClientLobby::Phase::InRoom && next.guests[bob].lobby->my_seat() == 1);
            const size_t ann = join_with(next, page_with_key("Ann", keys[0]));
            next.run(200);
            ASSERT_TRUE(next.guests[ann].lobby->my_seat() == 0 && next.guests[ann].lobby->is_leader());
            // Ann can start immediately with Bob + Hard bot without waiting on Cat!
            ASSERT_TRUE(next.guests[ann].lobby->request_start());
            next.run(200);
            ASSERT_TRUE(next.host.starting());
        }
        {   // all native phone apps: empty r.people
            Room room(lobby_room_config(156));
            play_three_to_begun(room, plan_of({K::Open, K::Open, K::Open, K::Nobody}), {kOsAndroid, kOsIos, kOsAndroid});
            ASSERT_EQ(room.host.phase(), HostLobby::Phase::Begun);
            ASSERT_TRUE(room.host.rematch().people.empty());
        }
        {   // newcomers can take any open seat including unreturned players' seats; once all open seats fill, extra joiners get Full; duplicate tab with Ann's key supersedes
            Room room(lobby_room_config(157), false);
            ASSERT_TRUE(reopened(room, rematch_of({K::Open, K::Open, K::Open, K::Nobody})));
            const size_t ann = join_with(room, page_with_key("Ann", key_with(1)));
            room.run(200);
            ClientLobby::Config sid = page_config("Sid");
            sid.want_seat = 1;                                                                          // Bob hasn't returned: Sid takes open seat 1 immediately!
            const size_t s1 = join_with(room, sid);
            const size_t ola = join_with(room, page_with_key("Ola", key_with(77)));                     // Ola takes open seat 2
            room.run(200);
            ASSERT_TRUE(room.guests[s1].lobby->my_seat() == 1 && room.guests[ola].lobby->my_seat() == 2);
            const size_t full_bob = join_with(room, page_with_key("Bob", key_with(2)));                 // all 3 open seats are now full!
            room.run(200);
            ASSERT_TRUE(room.guests[full_bob].lobby->phase() == ClientLobby::Phase::Rejected && room.guests[full_bob].lobby->reject_reason() == RejectReason::Full);
            // second tab with Ann's key takes over Ann's seat (Superseded)
            const size_t ann_tab2 = join_with(room, page_with_key("Ann", key_with(1)));
            room.run(200);
            ASSERT_TRUE(room.guests[ann].lobby->phase() == ClientLobby::Phase::Rejected && room.guests[ann].lobby->reject_reason() == RejectReason::Superseded);
            ASSERT_TRUE(room.guests[ann_tab2].lobby->my_seat() == 0 && room.guests[ann_tab2].lobby->is_leader());
        }
    } TEST_END();

    TEST_CASE("N4.46 A Game Client Asking For A Color With Its Match Key Returns Directly As A Game And Can Start Immediately With Present Players") {
        Room room(lobby_room_config(160), false);
        ASSERT_TRUE(reopened(room, rematch_of({K::Open, K::Open, K::Nobody, K::Nobody})));
        const size_t ann_game = join_keyed(room, "Ann", key_with(1), 0);
        const size_t bob_game = join_keyed(room, "Bob", key_with(2), 1);
        room.run(200);
        ClientLobby& ag = *room.guests[ann_game].lobby;
        ASSERT_TRUE(ag.phase() == ClientLobby::Phase::InRoom && ag.my_seat() == 0 && ag.is_leader());
        ASSERT_TRUE(room.guests[bob_game].lobby->my_seat() == 1 && room.host.returns() == 2u && !room.host.any_reserved());
        room.host.take_events();
        ASSERT_TRUE(ag.request_start());
        room.run(200);
        const std::vector<uint8_t> asked = leader_starts(room.host);
        ASSERT_TRUE(room.host.starting() && !asked.empty() && std::all_of(asked.begin(), asked.end(), [](uint8_t s) { return s == 0; }));
    } TEST_END();

    TEST_CASE("N4.47 Newcomers Can Lead Immediately When Alone In Reopened Room, Yield To Returning Match Players While Open, And Resume Lead When Match Players Leave") {
        Room room(lobby_room_config(161), false);
        ASSERT_TRUE(reopened(room, rematch_of({K::Open, K::Open, K::Open, K::Open})));
        const size_t eve = join_with(room, page_config("Eve"));                                         // newcomer joins first: leads immediately!
        room.run(200);
        ClientLobby& e = *room.guests[eve].lobby;
        ASSERT_TRUE(e.phase() == ClientLobby::Phase::InRoom && e.is_leader());
        const size_t bob = join_with(room, page_with_key("Bob", key_with(2)));                          // Bob returns: takes lead (order 2 < 3)
        room.run(200);
        ClientLobby& b = *room.guests[bob].lobby;
        ASSERT_TRUE(b.is_leader() && !e.is_leader());
        b.leave();                                                                                      // Bob leaves: Eve leads immediately (zero wait!)
        room.run(200);
        ASSERT_TRUE(e.is_leader());
    } TEST_END();

    TEST_CASE("N4.49a Returning Player Respects Leader Plan Changes: If Leader Changed Old Color To Closed Or Bot, Returning Player Takes Next Open Color") {
        Room room(lobby_room_config(163), false);
        ASSERT_TRUE(reopened(room, rematch_of({K::Open, K::Open, K::Open, K::Open})));
        const size_t ann = join_with(room, page_with_key("Ann", key_with(1)));
        room.run(200);
        ASSERT_TRUE(room.guests[ann].lobby->request_plan(plan_of({K::Open, K::Hard, K::Nobody, K::Open})));   // leader sets color 1 to Hard bot, color 2 to Nobody
        room.run(200);
        const size_t bob = join_with(room, page_with_key("Bob", key_with(2)));
        room.run(200);
        ASSERT_TRUE(room.guests[bob].lobby->phase() == ClientLobby::Phase::InRoom && room.guests[bob].lobby->my_seat() == 3);
        ASSERT_EQ(layout(room.host.room()), std::string("Ann@0 Bob@3"));
    } TEST_END();

    TEST_CASE("N4.49b Back-To-Back Multi-Game Restart In Same Lobby: Game 1 -> Reopen -> Newcomer Joins While Bob Never Returns -> Start Game 2 -> Reopen -> Start Game 3 Preserving Public Choice") {
        // Game 1: Ann (host, public) + Bob
        Room g1(lobby_room_config(164));
        const auto k1 = play_to_begun(g1, plan_of({K::Open, K::Open, K::Easy, K::Open}), true);
        ASSERT_EQ(g1.host.phase(), HostLobby::Phase::Begun);
        const Rematch r1 = g1.host.rematch();
        ASSERT_EQ(r1.public_by, 1u);

        // Game 2 Lobby: Ann leaves for good! Bob returns, newcomer Eve joins open slot, room stays public, Bob starts Game 2!
        Room g2(lobby_room_config(165), false);
        ASSERT_TRUE(reopened(g2, r1));
        ASSERT_TRUE(g2.host.is_public() && !g2.host.any_reserved());
        const size_t bob2 = join_with(g2, page_with_key("Bob", k1.second));
        const size_t eve2 = join_with(g2, page_config("Eve"));
        g2.run(200);
        ASSERT_TRUE(g2.guests[bob2].lobby->is_leader() && g2.host.is_public());
        pages_ready(g2, {eve2});
        ASSERT_TRUE(g2.guests[bob2].lobby->request_start());
        g2.run(200);
        ASSERT_TRUE(g2.host.starting());
        const SeatKey kb2 = g2.guests[bob2].lobby->key();
        const SeatKey ke2 = g2.guests[eve2].lobby->key();
        g2.guests[bob2].client_end->close();
        g2.guests[eve2].client_end->close();
        g2.run(100);
        const size_t gb2 = join_keyed(g2, "Bob", kb2);
        const size_t ge2 = join_keyed(g2, "Eve", ke2);
        g2.run(200);
        ASSERT_TRUE(g2.host.add_bot(2, fill_bot_name(FillLevel::Easy)));
        ASSERT_TRUE(g2.host.start(7, 8, g2.now));
        g2.run(100);
        g2.guests[gb2].lobby->report_loaded(true);
        g2.guests[ge2].lobby->report_loaded(true);
        g2.host.host_loaded(true);
        g2.run(100);
        ASSERT_EQ(g2.host.phase(), HostLobby::Phase::Begun);

        // Game 3 Lobby: Reopened from Game 2 -> still public (bound to Bob who led Game 2!), Bob & Eve return and start Game 3!
        const Rematch r2 = g2.host.rematch();
        ASSERT_NE(r2.public_by, 0u);
        Room g3(lobby_room_config(166), false);
        ASSERT_TRUE(reopened(g3, r2));
        ASSERT_TRUE(g3.host.is_public() && !g3.host.any_reserved());
        const size_t bob3 = join_with(g3, page_with_key("Bob", kb2));
        const size_t eve3 = join_with(g3, page_with_key("Eve", ke2));
        g3.run(200);
        ASSERT_TRUE(g3.guests[bob3].lobby->is_leader() && g3.host.is_public());
        pages_ready(g3, {eve3});
        ASSERT_TRUE(g3.guests[bob3].lobby->request_start());
        g3.run(200);
        ASSERT_TRUE(g3.host.starting());
    } TEST_END();

    TEST_CASE("N4.49c Returning leader inherits the public rematch listing and can change visibility") {
        Room room(lobby_room_config(169), false);
        ASSERT_TRUE(reopened(room, rematch_of({K::Open, K::Open, K::Open, K::Open})));
        const size_t bob = join_with(room, page_with_key("Bob", key_with(2)));                          // Bob is the second of the match, back first: he leads
        room.run(300);
        ASSERT_TRUE(room.guests[bob].lobby->is_leader());
        ASSERT_TRUE(room.guests[bob].lobby->request_visibility(true));
        room.run(300);
        ASSERT_TRUE(room.host.is_public() && room.guests[bob].lobby->room_is_public());
        const size_t cat = join_with(room, page_config("Cat"));                                         // a newcomer: she does not lead, the choice stays Bob's
        room.run(300);
        ASSERT_TRUE(!room.guests[cat].lobby->is_leader() && room.host.is_public() && room.guests[cat].lobby->room_is_public());
        const size_t ann = join_with(room, page_with_key("Ann", key_with(1)));                          // Ann, the first of the match, is back: the match's order makes her lead again
        room.run(300);
        ASSERT_TRUE(room.guests[ann].lobby->is_leader() && !room.guests[bob].lobby->is_leader());
        ASSERT_TRUE(room.host.is_public() && room.host.room().is_public());
        for (const size_t who : {bob, ann, cat}) ASSERT_TRUE(room.guests[who].lobby->room_is_public());
        ASSERT_TRUE(room.host.listed_age_ms(room.now) > 0 && room.host.unlist_count() == 0);
        ASSERT_TRUE(room.guests[ann].lobby->request_visibility(false));
        room.run(300);
        for (const size_t who : {bob, ann, cat}) ASSERT_FALSE(room.guests[who].lobby->room_is_public());
        ASSERT_TRUE(room.guests[ann].lobby->request_visibility(true));
        room.run(300);
        ASSERT_TRUE(room.host.is_public() && room.guests[cat].lobby->room_is_public() && room.guests[bob].lobby->room_is_public());
        // the person who leads, back by the key after the link ended, is the same person: the room stays public
        room.guests[ann].client_end->close();
        room.run(300);
        const size_t ann_again = join_with(room, page_with_key("Ann", key_with(1)));
        room.run(300);
        ASSERT_TRUE(room.guests[ann_again].lobby->is_leader() && room.host.is_public() && room.guests[ann_again].lobby->room_is_public());
    } TEST_END();

    TEST_CASE("N4.49d A Public Room Is Still Public After Its Match (Protocol 22): The Rematch Gives The Place In The Order Of The Leader Who Made The Room Public; The Lobby That Follows Is Public Immediately When Any Returning Player Or Newcomer Joins, A Private Room Stays Private, And Leadership Transfers Preserve Visibility") {
        Room match(lobby_room_config(172));                                                             // a public room: its match gives the choice
        const auto keys = play_to_begun(match, plan_of({K::Open, K::Open, K::Open, K::Open}), true);
        ASSERT_EQ(match.host.phase(), HostLobby::Phase::Begun);
        const Rematch r = match.host.rematch();
        ASSERT_EQ(r.public_by, 1u);
        Room priv(lobby_room_config(173));                                                              // a private room: nothing to give
        const auto priv_keys = play_to_begun(priv, plan_of({K::Open, K::Open, K::Open, K::Open}));
        const Rematch priv_r = priv.host.rematch();
        ASSERT_EQ(priv_r.public_by, 0u);
        {   // nobody back yet: public, and Ann leads it again on return
            Room room(lobby_room_config(174), false);
            room.run(7000);
            ASSERT_TRUE(reopened(room, r));
            ASSERT_TRUE(room.host.is_public() && room.host.room().is_public() && room.host.leader() == kNoLeader && room.host.listed_age_ms(room.now) == 0u);
            room.run(300);
            ASSERT_TRUE(room.host.is_public() && room.host.unlist_count() == 0u);
            const size_t ann = join_with(room, page_with_key("Ann", keys.first));
            room.run(300);
            ASSERT_TRUE(room.guests[ann].lobby->is_leader() && room.host.is_public() && room.guests[ann].lobby->room_is_public());
            const size_t bob = join_with(room, page_with_key("Bob", keys.second));
            room.run(300);
            ASSERT_TRUE(room.guests[ann].lobby->is_leader() && room.host.is_public() && room.guests[bob].lobby->room_is_public() && !room.host.any_reserved());
            ASSERT_TRUE(room.host.unlist_count() == 0u);
        }
        {   // Bob (or a newcomer) joins first while Ann is on the way: room stays public, and Ann leads again on return; when Ann later leaves, Bob inherits leadership and room stays public
            Room room(lobby_room_config(175), false);
            ASSERT_TRUE(reopened(room, r));
            const size_t bob = join_with(room, page_with_key("Bob", keys.second));
            room.run(300);
            ASSERT_TRUE(room.guests[bob].lobby->is_leader() && room.host.is_public() && room.guests[bob].lobby->room_is_public());
            const size_t ann = join_with(room, page_with_key("Ann", keys.first));
            room.run(300);
            ASSERT_TRUE(room.guests[ann].lobby->is_leader() && !room.guests[bob].lobby->is_leader() && room.host.is_public() && room.guests[bob].lobby->room_is_public());
            room.guests[ann].lobby->leave();
            room.run(300);
            ASSERT_TRUE(room.host.is_public() && room.guests[bob].lobby->room_is_public() && room.guests[bob].lobby->is_leader());
        }
        {   // a room that was private stays private, and one whose leader of the match is not among the persons of the lobby (dropped by the match) is private
            Room room(lobby_room_config(177), false);
            ASSERT_TRUE(reopened(room, priv_r));
            const size_t ann = join_with(room, page_with_key("Ann", priv_keys.first));
            room.run(300);
            ASSERT_TRUE(room.guests[ann].lobby->is_leader() && !room.host.is_public());
            Rematch without_ann = r;
            without_ann.people.erase(without_ann.people.begin());
            Room other(lobby_room_config(178), false);
            ASSERT_TRUE(reopened(other, without_ann) && !other.host.is_public() && !other.host.room().is_public());
        }
    } TEST_END();

    TEST_CASE("N4.48 The Notice Of Who Is Not Ready Fits A Line Of Chat With Three Max-Length Names Within kMaxChatChars") {
        const std::string n1 = "Bartholomew Montgomery-Fairweath";
        const std::string n2 = "Constance Wilhelmina Featherston";
        const std::string n3 = "Dmitri Alexandrovich Vasilyevski";
        ASSERT_TRUE(n1.size() == kMaxNameChars && n2.size() == kMaxNameChars && n3.size() == kMaxNameChars);
        Room room(lobby_room_config(162), false);
        Rematch r = rematch_of({K::Open, K::Open, K::Open, K::Open});
        ASSERT_TRUE(reopened(room, r));
        const size_t ann = join_with(room, page_with_key("Ann", key_with(1)));
        const size_t b1 = join_with(room, page_with_key(n1, key_with(2)));
        const size_t b2 = join_with(room, page_config(n2));
        const size_t b3 = join_with(room, page_config(n3));
        room.run(200);
        ClientLobby& ap = *room.guests[ann].lobby;
        ASSERT_TRUE(ap.request_start());
        room.run(200);
        const std::string three = std::string(kNoticeNotReadyMany) + n1 + ", " + n2 + " and " + n3 + ".";
        ASSERT_TRUE(three.size() <= kMaxChatChars);
        ASSERT_EQ(notices_of(ap), (std::vector<std::string>{three}));
        pages_ready(room, {b1, b2, b3});
        ASSERT_TRUE(ap.request_start());
        room.run(200);
        ASSERT_TRUE(room.host.starting());
    } TEST_END();
    TEST_CASE("N4.68 The Rematch Keeps Fog Of War (Protocol 28): A Match That Was Played With Fog Gives It To The Lobby That Follows (The Start Had It, The Rematch Has It, The Reopened Room Shows It To Its Leader), And A Match Without Fog Gives None") {
        {   // a match with fog
            Room room(lobby_room_config(160));
            PlanMsg plan = plan_of({K::Open, K::Open, K::Nobody, K::Nobody});
            plan.fog = true;
            plan.explored_start = true;
            play_to_begun(room, plan);
            ASSERT_EQ(room.host.phase(), HostLobby::Phase::Begun);
            StartMsg start;
            ASSERT_TRUE(decode(encode(room.host.start_info()), start) && start.explored_start);
            ASSERT_TRUE(room.host.start_info().fog);                                                   // (the Start that every engine of the match gets)
            const Rematch r = room.host.rematch();
            ASSERT_TRUE(r.fog && r.plan == (std::array<K, 4>{K::Open, K::Open, K::Nobody, K::Nobody}));
            Room next(lobby_room_config(161), false);
            ASSERT_TRUE(reopened(next, r));
            ASSERT_TRUE(next.host.fog() && next.host.room().fog);
            ASSERT_TRUE(next.host.room().explored_start);
        }
        {   // a match without
            Room room(lobby_room_config(162));
            play_to_begun(room, plan_of({K::Open, K::Open, K::Easy, K::Nobody}));
            ASSERT_FALSE(room.host.start_info().fog);
            const Rematch r = room.host.rematch();
            ASSERT_FALSE(r.fog);
            Room next(lobby_room_config(163), false);
            ASSERT_TRUE(reopened(next, r) && !next.host.fog());
        }
    } TEST_END();
    TEST_CASE("N4.69 Protocol 32: Custom Room Title And Explicit 2v1v1 Seat Teams Survive Plan, LeaderStart, StartMsg, SeatMove Swap, And Rematch/Reopen") {
        HostLobby::Config hc = lobby_room_config(164);
        hc.room_title = "Friday Night 2v1v1!";
        Room room(hc);
        const size_t p_ann = join_with(room, page_config("Ann"));
        room.run(100);
        const size_t p_bob = join_with(room, page_config("Bob"));
        room.run(100);
        ASSERT_EQ(room.guests[p_bob].lobby->room().room_title, std::string("Friday Night 2v1v1!"));

        PlanMsg plan = plan_of({K::Open, K::Open, K::Easy, K::Medium});
        plan.seat_teams = sim::pack_single_pair(0, 1);                                                   // 2v1v1: Green+Red vs Blue vs Black
        plan.room_title = "Updated 2v1v1 Room";
        ASSERT_TRUE(room.guests[p_ann].lobby->request_plan(plan));
        room.run(100);
        ASSERT_EQ(room.guests[p_bob].lobby->room().room_title, std::string("Updated 2v1v1 Room"));
        ASSERT_EQ(room.guests[p_bob].lobby->room().seat_teams, sim::pack_single_pair(0, 1));
        ASSERT_TRUE(room.guests[p_bob].lobby->request_ready(true));
        room.run(100);
        ASSERT_TRUE(room.guests[p_ann].lobby->request_start());
        room.run(100);
        const SeatKey key_ann = room.guests[p_ann].lobby->key();
        const SeatKey key_bob = room.guests[p_bob].lobby->key();
        ASSERT_FALSE(key_is_zero(key_ann) || key_is_zero(key_bob));
        room.guests[p_ann].client_end->close();
        room.guests[p_bob].client_end->close();
        room.run(100);
        room.host.take_events();
        const size_t ga = join_keyed(room, "Ann", key_ann);
        const size_t gb = join_keyed(room, "Bob", key_bob);
        room.run(200);
        bool saw_leader_start = false;
        sim::StartTeams asked_teams{};
        for (const HostLobby::Event& ev : room.host.take_events()) {
            if (ev.type == HostLobby::Event::Type::LeaderStart) {
                saw_leader_start = true;
                asked_teams = ev.teams;
            }
        }
        ASSERT_TRUE(saw_leader_start && asked_teams.explicit_teams && asked_teams.packed() == sim::pack_single_pair(0, 1));
        ASSERT_TRUE(room.host.add_bot(2, fill_bot_name(FillLevel::Easy)));
        ASSERT_TRUE(room.host.add_bot(3, fill_bot_name(FillLevel::Medium)));
        ASSERT_TRUE(room.host.start(5, 6, room.now, asked_teams));
        room.run(100);
        room.guests[ga].lobby->report_loaded(true);
        room.guests[gb].lobby->report_loaded(true);
        room.host.host_loaded(true);
        room.run(100);
        ASSERT_EQ(room.host.phase(), HostLobby::Phase::Begun);
        ASSERT_EQ(room.host.room().room_title, std::string("Updated 2v1v1 Room"));
        ASSERT_EQ(room.host.room().seat_teams, sim::pack_single_pair(0, 1));
        ASSERT_EQ(room.host.start_info().seat_teams, sim::pack_single_pair(0, 1));
        ASSERT_EQ(room.guests[ga].lobby->start_info().seat_teams, sim::pack_single_pair(0, 1));
        ASSERT_EQ(room.guests[gb].lobby->start_info().seat_teams, sim::pack_single_pair(0, 1));

        const Rematch r = room.host.rematch();
        ASSERT_EQ(r.room_title, std::string("Updated 2v1v1 Room"));
        ASSERT_EQ(r.seat_teams, sim::pack_single_pair(0, 1));
        Room next(lobby_room_config(165), false);
        ASSERT_TRUE(reopened(next, r));
        ASSERT_EQ(next.host.room().room_title, std::string("Updated 2v1v1 Room"));
        ASSERT_EQ(next.host.room().seat_teams, sim::pack_single_pair(0, 1));
        // SeatMove swaps 2-bit seat_teams slots so a player's team assignment follows them
        const size_t ann = join_with(next, page_with_key("Ann", key_ann));
        const size_t bob = join_with(next, page_with_key("Bob", key_bob));
        next.run(200);
        ASSERT_TRUE(next.guests[ann].lobby->request_seat_move(0, 3));
        next.run(200);
        ASSERT_EQ(next.host.room().seat_teams, sim::pack_single_pair(1, 3));
        ASSERT_EQ(next.guests[bob].lobby->room().seat_teams, sim::pack_single_pair(1, 3));
        ASSERT_EQ(next.guests[bob].lobby->room().room_title, std::string("Updated 2v1v1 Room"));
        // HostLobby::set_teams updates seat_teams directly
        next.host.set_teams(sim::StartTeams::from_seat_teams(sim::pack_two_pairs(0, 2, 1, 3)));
        next.run(200);
        ASSERT_EQ(next.guests[bob].lobby->room().seat_teams, sim::pack_two_pairs(0, 2, 1, 3));
    } TEST_END();

    TEST_CASE("N4.49e Aborted Start Handoff: When One Player's Game Never Connects And Another Aborts Back To The Lobby (Socket Close, Leave, Or Page Takeover), Starting Cancels Immediately, Unconnected Ghosts Are Evicted Without A 60s Lock, And Public Visibility Plus Leadership Stay Unlocked") {
        // Case A1 & A2: Host (Seat 0, public) launches game, Guest (Seat 1) never connects game, Host closes/leaves game -> returns as leader of public room with Seat 1 immediately free
        for (int abort_how = 0; abort_how < 3; ++abort_how) {
            auto cfg = lobby_room_config(static_cast<uint8_t>(170 + abort_how));
            if (abort_how == 2) cfg.start_wait_ms = 1000;
            Room room(cfg);
            const size_t alice_page = join_with(room, page_config("DevAlice"));
            const size_t guest_page = join_with(room, page_config("Guest 651643"));
            room.run(200);
            const SeatKey key_alice = room.guests[alice_page].lobby->key();
            const SeatKey key_guest = room.guests[guest_page].lobby->key();
            ASSERT_FALSE(key_is_zero(key_alice) || key_is_zero(key_guest));
            ASSERT_TRUE(room.guests[alice_page].lobby->request_visibility(true));
            pages_ready(room, {guest_page});
            room.run(200);
            ASSERT_TRUE(room.host.is_public() && room.host.leader() == 0);
            ASSERT_TRUE(room.guests[alice_page].lobby->request_start());
            room.run(100);
            ASSERT_TRUE(room.host.starting());

            // Both lobby pages drop for game launch; DevAlice's game connects, Guest 651643's game never connects
            room.guests[alice_page].client_end->close();
            room.guests[guest_page].client_end->close();
            room.run(100);
            ASSERT_TRUE(room.host.held(0) && room.host.held(1));
            const size_t alice_game = join_keyed(room, "DevAlice", key_alice);
            room.run(100);
            ASSERT_TRUE(room.host.in_game(0) && room.host.held(1) && room.host.starting());

            // Also cover a close after the start deadline, during the renewed seat hold.
            if (abort_how == 2) {
                room.run(1100);
                ASSERT_FALSE(room.host.starting());
                ASSERT_TRUE(room.host.held(1));
            }
            if (abort_how == 0) room.guests[alice_game].client_end->close();
            else room.guests[alice_game].lobby->leave();
            room.run(100);

            ASSERT_FALSE(room.host.starting());
            ASSERT_TRUE(room.host.is_public());
            ASSERT_EQ(room.host.leader(), uint8_t{0});
            ASSERT_TRUE(room.host.held(0));
            ASSERT_FALSE(room.host.occupied(1)); // unconnected ghost evicted immediately (no 60s lock)

            // DevAlice's Electron lobby reconnects 20ms later with key_alice -> unlocked public leader, can edit & start Game 2 immediately
            const size_t alice_back = join_with(room, page_with_key("DevAlice", key_alice));
            room.run(200);
            ASSERT_TRUE(room.guests[alice_back].lobby->is_leader());
            ASSERT_TRUE(room.guests[alice_back].lobby->room_is_public());
            ASSERT_FALSE(room.guests[alice_back].lobby->room().starting());
            ASSERT_EQ(room.host.open_colors(), size_t{3});
            ASSERT_TRUE(room.guests[alice_back].lobby->request_plan(plan_of({PlanKind::Open, PlanKind::Medium, PlanKind::Open, PlanKind::Nobody})));
            room.run(200);
            ASSERT_TRUE(room.guests[alice_back].lobby->request_start());
            room.run(100);
            ASSERT_TRUE(room.host.starting());
        }

        // Case B: Flipped roles — Web host (Seat 0, public) never connects game; Electron guest (Seat 1) aborts ants.exe and returns -> Seat 0 ghost evicted, Seat 1 leads, room stays Public!
        {
            Room room(lobby_room_config(175));
            const size_t web_host = join_with(room, page_config("Guest 651643"));
            const size_t alice_page = join_with(room, page_config("DevAlice"));
            room.run(200);
            const SeatKey key_alice = room.guests[alice_page].lobby->key();
            ASSERT_TRUE(room.guests[web_host].lobby->request_visibility(true));
            pages_ready(room, {alice_page});
            room.run(200);
            ASSERT_TRUE(room.host.is_public() && room.host.leader() == 0);
            ASSERT_TRUE(room.guests[web_host].lobby->request_start());
            room.run(100);

            room.guests[web_host].client_end->close();
            room.guests[alice_page].client_end->close();
            room.run(100);
            const size_t alice_game = join_keyed(room, "DevAlice", key_alice);
            room.run(100);
            ASSERT_TRUE(room.host.held(0) && room.host.in_game(1) && room.host.starting());

            room.guests[alice_game].lobby->leave();
            room.run(100);
            ASSERT_FALSE(room.host.starting());
            ASSERT_FALSE(room.host.occupied(0)); // Web host ghost evicted immediately
            ASSERT_EQ(room.host.leader(), uint8_t{1});
            ASSERT_TRUE(room.host.is_public());  // Room stays public for returning player!

            const size_t alice_back = join_with(room, page_with_key("DevAlice", key_alice));
            room.run(200);
            ASSERT_TRUE(room.guests[alice_back].lobby->is_leader());
            ASSERT_TRUE(room.guests[alice_back].lobby->room_is_public());
        }

        // Case C: Web guest hits browser Back and clicks "Return to Room" (kClientPage takeover while starting) -> cancels starting cleanly while keeping connected host
        {
            Room room(lobby_room_config(176));
            const size_t alice_page = join_with(room, page_config("DevAlice"));
            const size_t guest_page = join_with(room, page_config("Guest 651643"));
            room.run(200);
            const SeatKey key_alice = room.guests[alice_page].lobby->key();
            const SeatKey key_guest = room.guests[guest_page].lobby->key();
            ASSERT_TRUE(room.guests[alice_page].lobby->request_visibility(true));
            pages_ready(room, {guest_page});
            room.run(200);
            ASSERT_TRUE(room.guests[alice_page].lobby->request_start());
            room.run(100);
            room.guests[alice_page].client_end->close();
            room.guests[guest_page].client_end->close();
            room.run(100);
            const size_t alice_game = join_keyed(room, "DevAlice", key_alice);
            room.run(100);
            ASSERT_TRUE(room.host.starting() && room.host.in_game(0) && room.host.held(1));

            const size_t guest_back = join_with(room, page_with_key("Guest 651643", key_guest));
            room.run(200);
            ASSERT_FALSE(room.host.starting());
            ASSERT_TRUE(room.host.is_public());
            ASSERT_EQ(room.host.leader(), uint8_t{0});
            ASSERT_FALSE(room.guests[alice_game].lobby->room().starting());
            ASSERT_FALSE(room.guests[guest_back].lobby->room().starting());
        }
    } TEST_END();

    TEST_CASE("N4.49f Issue #781 Post-Match Scorecard Hold & Grace: Keeps Reopened Room Protected While Players Are On POTG/Scorecard, Releases Immediately On Back To Lobby Or Leave, Never Deadlocks Offline Ghosts") {
        // Case A: Grace window protects room immediately after reopen() and releases cleanly after post_match_grace_ms if nobody connects
        {
            HostLobby::Config hc = lobby_room_config(180);
            hc.post_match_grace_ms = kLobbyPostMatchGraceMs;
            Room room(hc, false);
            Rematch r = rematch_of({K::Open, K::Open, K::Open, K::Nobody});
            r.public_by = 1u;
            ASSERT_TRUE(reopened(room, r));
            ASSERT_TRUE(room.host.scorecard_holding());
            ASSERT_EQ(room.host.listed_host_seat(), uint8_t{0});
            ASSERT_EQ(room.host.listed_host_name(), std::string("Ann"));
            ASSERT_TRUE(room.host.is_public());
            ASSERT_EQ(room.host.leader(), kNoLeader);

            // Grace keeps room visibly listed (scorecard_holding) for post_match_grace_ms, then expires cleanly if nobody connects (zero #476 deadlock)
            room.run(kLobbyPostMatchGraceMs - 200);
            ASSERT_TRUE(room.host.scorecard_holding());
            room.run(400);
            ASSERT_FALSE(room.host.scorecard_holding());
            const size_t later_stranger = join_with(room, page_config("Ned"));
            room.run(200);
            ASSERT_EQ(room.guests[later_stranger].lobby->phase(), ClientLobby::Phase::InRoom);
            ASSERT_TRUE(room.guests[later_stranger].lobby->is_leader());
        }

        // Case B: Live scorecard-hold sockets keep room held well past grace (90s), protect across Back-to-Lobby navigation drop, clear on Back-to-Lobby takeover, and release on explicit Leave
        {
            HostLobby::Config hc = lobby_room_config(181);
            hc.post_match_grace_ms = kLobbyPostMatchGraceMs;
            Room room(hc, false);
            Rematch r = rematch_of({K::Open, K::Open, K::Open, K::Nobody});
            r.public_by = 1u;
            ASSERT_TRUE(reopened(room, r));

            // Ann & Bob connect scorecard-hold sockets (kClientGame, want_seat == 255, matching keys)
            const size_t ann_sc = join_keyed(room, "Ann", key_with(1));
            const size_t bob_sc = join_keyed(room, "Bob", key_with(2));
            room.run(200);
            ASSERT_EQ(room.guests[ann_sc].lobby->phase(), ClientLobby::Phase::InRoom);
            ASSERT_EQ(room.guests[bob_sc].lobby->phase(), ClientLobby::Phase::InRoom);
            ASSERT_TRUE(room.host.scorecard_holding());
            ASSERT_TRUE(room.host.any_on_scorecard());
            ASSERT_EQ(room.host.leader(), kNoLeader);
            ASSERT_TRUE(room.host.is_public());
            ASSERT_EQ(room.host.present(), size_t{2});
            ASSERT_EQ(room.host.returns(), 0u);
            ASSERT_EQ(room.host.listed_host_name(), std::string("Ann"));

            // Advance 90s (past 15s grace AND past 60s empty_close_ms): still held and strangers still rejected!
            room.run(90000);
            ASSERT_TRUE(room.host.scorecard_holding());
            const size_t blocked = join_with(room, page_config("Eve"));
            room.run(200);
            ASSERT_EQ(room.guests[blocked].lobby->phase(), ClientLobby::Phase::Rejected);
            ASSERT_EQ(room.guests[blocked].lobby->reject_reason(), RejectReason::MatchRunning);

            // Ann drops scorecard socket to navigate Back to Lobby -> held & still scorecard_holding!
            room.guests[ann_sc].client_end->close();
            room.run(200);
            ASSERT_TRUE(room.host.held(0) && room.host.scorecard_holding());
            const size_t nav_blocked = join_with(room, page_config("Hal"));
            room.run(200);
            ASSERT_EQ(room.guests[nav_blocked].lobby->phase(), ClientLobby::Phase::Rejected);
            ASSERT_EQ(room.guests[nav_blocked].lobby->reject_reason(), RejectReason::MatchRunning);

            // Ann's lobby page takes over seat 0 -> scorecard_holding clears immediately, Ann leads, room stays public!
            const size_t ann_page = join_with(room, page_with_key("Ann", key_with(1)));
            room.run(200);
            ASSERT_FALSE(room.host.scorecard_holding());
            ASSERT_TRUE(room.guests[ann_page].lobby->is_leader());
            ASSERT_TRUE(room.host.is_public());
            ASSERT_EQ(room.host.returns(), 1u);

            // While Bob is still live on scorecard, Ann's START notifies Ann instead of launching into a scorecard socket
            room.guests[ann_page].lobby->take_chat();
            ASSERT_TRUE(room.guests[ann_page].lobby->request_start());
            room.run(200);
            ASSERT_FALSE(room.host.starting());
            ASSERT_EQ(notices_of(*room.guests[ann_page].lobby), (std::vector<std::string>{std::string("Bob") + kNoticeNotBack}));

            // Bob explicitly leaves from scorecard -> seat 1 freed immediately at 0ms!
            room.guests[bob_sc].lobby->leave();
            room.run(200);
            ASSERT_FALSE(room.host.any_on_scorecard());
            ASSERT_FALSE(room.host.occupied(1));

            // Now stranger joins open seat 1 freely
            const size_t sid = join_with(room, page_config("Sid"));
            room.run(200);
            ASSERT_EQ(room.guests[sid].lobby->phase(), ClientLobby::Phase::InRoom);
            ASSERT_EQ(room.guests[sid].lobby->my_seat(), uint8_t{1});
        }

        // Case C: Dead/crashed scorecard socket (no Leave) expires after kScorecardDropHoldMs (20s), not 60s/3h
        {
            HostLobby::Config hc = lobby_room_config(182);
            hc.post_match_grace_ms = kLobbyPostMatchGraceMs;
            Room room(hc, false);
            Rematch r = rematch_of({K::Open, K::Nobody, K::Nobody, K::Nobody});
            r.people.resize(1);
            r.public_by = 1u;
            ASSERT_TRUE(reopened(room, r));
            const size_t ann_sc = join_keyed(room, "Ann", key_with(1));
            room.run(200);
            ASSERT_TRUE(room.host.scorecard_holding());
            room.guests[ann_sc].client_end->close();
            room.run(kScorecardDropHoldMs + 200);
            ASSERT_FALSE(room.host.occupied(0));
            ASSERT_FALSE(room.host.scorecard_holding());
        }
    } TEST_END();

    TEST_CASE("N4.49g Issue #781 True 1-Player Solo Online Lobby Start: 1 Human With 0 Bots Starts Cleanly And Reaches Begun With 1-Bit Roster") {
        HostLobby::Config hc = lobby_room_config(183);
        hc.min_players = 1;
        Room room(hc);
        const size_t ann_page = join_with(room, page_config("Ann"));
        room.run(200);
        ASSERT_TRUE(room.guests[ann_page].lobby->is_leader());
        ASSERT_TRUE(room.host.can_start());
        const SeatKey ka = room.guests[ann_page].lobby->key();
        ASSERT_TRUE(room.guests[ann_page].lobby->request_start());
        room.run(200);
        ASSERT_TRUE(room.host.starting());

        room.guests[ann_page].client_end->close();
        room.run(100);
        const size_t ann_game = join_keyed(room, "Ann", ka);
        room.run(200);
        const auto starts = leader_starts(room.host);
        ASSERT_FALSE(starts.empty());
        ASSERT_TRUE(std::all_of(starts.begin(), starts.end(), [](uint8_t s) { return s == 0; }));
        ASSERT_TRUE(room.host.start(77, 99, room.now));
        room.run(100);
        ASSERT_EQ(room.guests[ann_game].lobby->phase(), ClientLobby::Phase::Loading);
        ASSERT_EQ(room.guests[ann_game].lobby->start_info().roster, uint8_t{0x01});
        room.guests[ann_game].lobby->report_loaded(true);
        room.host.host_loaded(true);
        room.run(100);
        ASSERT_EQ(room.host.phase(), HostLobby::Phase::Begun);
        ASSERT_EQ(room.guests[ann_game].lobby->phase(), ClientLobby::Phase::Begun);
    } TEST_END();
}
