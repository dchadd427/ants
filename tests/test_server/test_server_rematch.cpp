// Tests of the dedicated game server: the rematch of a lobby room (docs/SERVER.md "Lobby rooms"). When the rules end the match that a lobby room began, the server opens a lobby room with the same code at once,
// with the match's plan and a seat reserved for the key of each of its people; the room of the match is retired (it answers its last connections and keeps its status for its keep time).
#include "big_map_fixtures.hpp"
#include "server_fixtures.hpp"

#include <regex>

namespace {

// The options of a server that offers the front page's lobbies (as test_server_lobby.cpp's)
ServerLimits rematch_limits() {
    ServerLimits l;
    l.demo_rooms = 4;
    l.demo_lobbies = 3;
    l.demo_map = "TINY.LVL";
    l.demo_maps = {"TINY.LVL", "SMALL.LVL"};
    return l;
}

net::PlanMsg plan_of(const std::array<net::PlanKind, 4>& kinds, uint8_t team_a = net::kNoTeam, uint8_t team_b = net::kNoTeam, const std::string& map = std::string()) {
    net::PlanMsg m;
    m.map_name = map;
    m.plan = kinds;
    if (team_a != net::kNoTeam || team_b != net::kNoTeam) m.seat_teams = sim::pack_pair_2v2(team_a, team_b);
    return m;
}

// The status of the waiting lobby of a code: none when there is no lobby
std::optional<RoomStatus> lobby_of(World& w, const std::string& code) {
    RoomStatus s;
    if (w.mgr.status(code, s, w.now) && s.lobby && s.state == RoomState::Waiting) return s;
    return std::nullopt;
}

bool until_running(World& w, const std::string& code, uint32_t ms) {
    for (uint32_t t = 0; t < ms && w.status(code).state != RoomState::Running; t += 10) w.run(10);
    return w.status(code).state == RoomState::Running;
}

net::RejectReason refusal_of(World& w, Client& c) {
    w.run(300);
    return c.lobby->phase() == net::ClientLobby::Phase::Rejected ? c.lobby->reject_reason() : static_cast<net::RejectReason>(0);
}

// Which colors hold a game in a Room message ("1100"): the reserved seats of a rematch count as games
std::string games_of(const net::RoomMsg& r) {
    std::string out;
    for (uint8_t seat = 0; seat < sim::MAX_PLAYERS; ++seat) out += r.seat_in_game(seat) ? '1' : '0';
    return out;
}

// Pia's and Bob's pages make the lobby room `code` (Pia leads), Pia's plan, START, the pages go and their games take the seats over, the match runs a little, and Bob's game quits: with one other side left the
// quit ends the match by its rules (every machine shows the results). The keys of the two seats, and the two games. Bob's game tells the room that it runs on `bob_platform` (protocol 15; 0: it does not say).
struct Played {
    net::SeatKey pia{};
    net::SeatKey bob{};
    Client* pia_game{nullptr};
    Client* bob_game{nullptr};
};
void play_and_quit(World& w, const std::string& code, const net::PlanMsg& plan, Played& out, bool quit = true, uint8_t bob_platform = 0, const std::string& map_folder = std::string(), bool make_public = false) {
    Client& pia = w.connect_page("Pia", code, lobby_block_of());
    Client& bob = w.connect_page("Bob", code, lobby_block_of());
    w.run(300);
    ASSERT_TRUE(pia.lobby->is_leader() && bob.lobby->my_seat() == 1);
    ASSERT_TRUE(pia.lobby->request_plan(plan));
    w.run(300);
    if (make_public) {                                                               // (protocol 22: the leader opens the room to everybody before the START)
        ASSERT_TRUE(pia.lobby->request_visibility(true));
        w.run(300);
    }
    w.pages_ready();                                                             // (protocol 27: the START waits for the other pages' Ready)
    ASSERT_TRUE(pia.lobby->request_start());
    w.run(300);
    ASSERT_TRUE(w.status(code).starting);
    out.pia = pia.lobby->key();
    out.bob = bob.lobby->key();
    pia.end->close();                                                                // (the pages go to the game page)
    bob.end->close();
    out.pia_game = &w.connect_game("Pia", code, out.pia, false, map_folder);
    w.next_platform = bob_platform;
    out.bob_game = &w.connect_game("Bob", code, out.bob, false, map_folder);
    w.next_platform = 0;
    ASSERT_TRUE(until_running(w, code, 8000));
    w.run(kPre + 3000);
    ASSERT_TRUE(out.pia_game->session != nullptr && out.bob_game->session != nullptr && w.status(code).ticks > 20);
    if (!quit) return;
    sim::Command q;
    q.type = sim::CommandType::Quit;
    q.issuer = out.bob_game->lobby->my_seat();
    ASSERT_TRUE(out.bob_game->session->submit(q));
    for (int i = 0; i < 400 && w.status(code).state == RoomState::Running; ++i) w.run(10);
    ASSERT_TRUE(w.ended(code).state == RoomState::Finished && w.ended(code).reason == "the match ended");
}

// The answer a Hello got at the door after 300 ms: the reason of its Reject, 0 when it was seated
net::RejectReason door_answer_of(World& w, Client& c) {
    w.run(300);
    return c.lobby->phase() == net::ClientLobby::Phase::Rejected ? c.lobby->reject_reason() : static_cast<net::RejectReason>(0);
}

}  // namespace

void run_rematch_tests() {
    using K = net::PlanKind;

    TEST_CASE("S3.194 The Rematch, Open Immediately: The Rules End A Lobby Room's Match And The Server Opens A Lobby With The Same Code At Once (The Match's Map, Colors, Bots, Teams; Zero Locked/Reserved Seats); The Code's Status Is The Lobby's And The Match Is Listed Beside It For Its Keep Time; Newcomers Can Join Any Open Slot Immediately, Returning Host Reclaims Preferred Color & Lead, And START Never Deadlocks On Absent Players") {
        World w(rematch_limits());
        const std::string code = "rmt00001";
        Played p;
        play_and_quit(w, code, plan_of({K::Open, K::Open, K::Medium, K::Nobody}, 0, 2, "SMALL.LVL"), p);
        RoomStatus end = w.ended(code);
        ASSERT_TRUE(end.state == RoomState::Finished && !end.rows.empty() && end.map == "SMALL.LVL");
        ASSERT_TRUE(w.mgr.rooms_reopened() == 1u && w.mgr.retired_count() == 1u && w.mgr.room_count() == 1u);
        std::optional<RoomStatus> lobby = lobby_of(w, code);
        ASSERT_TRUE(lobby.has_value());
        ASSERT_TRUE(lobby->reopened && lobby->reserved == 0 && lobby->games == 0 && lobby->leader == 255);
        ASSERT_EQ(lobby->map, std::string("SMALL.LVL"));
        ASSERT_EQ(lobby->plan, std::string("oomn 0+2"));
        ASSERT_TRUE(lobby->names[0].empty() && lobby->names[1].empty() && lobby->names[2].empty() && lobby->names[3].empty());
        std::vector<RoomStatus> ended = w.mgr.take_ended(w.now);
        ASSERT_TRUE(ended.size() == 1 && ended[0].code == code && ended[0].state == RoomState::Finished);
        ASSERT_TRUE(w.mgr.take_ended(w.now).empty());
        ASSERT_EQ(w.mgr.busy(w.now).players, 0u);

        // Pia returns first: gets her color 0, leads, and can START immediately with the planned Medium bot even though Bob never returned!
        w.next_key = p.pia;
        Client& pia_back = w.connect_page("Pia", code, lobby_block_of());
        w.next_key = net::SeatKey{};
        w.run(300);
        ASSERT_TRUE(pia_back.lobby->phase() == net::ClientLobby::Phase::InRoom && pia_back.lobby->my_seat() == 0 && pia_back.lobby->is_leader());
        ASSERT_EQ(pia_back.lobby->room().slots[2].name, bn(code, 2, "Medium"));
        ASSERT_EQ(games_of(pia_back.lobby->room()), std::string("0000"));

        // A newcomer joins immediately into Bob's open slot (seat 1) — zero MatchRunning rejection!
        Client& stranger = w.connect_page("Sid", code, lobby_block_of());
        w.run(300);
        ASSERT_TRUE(stranger.lobby->phase() == net::ClientLobby::Phase::InRoom && stranger.lobby->my_seat() == 1);
        w.pages_ready();
        ASSERT_TRUE(pia_back.lobby->request_start());
        w.run(300);
        lobby = lobby_of(w, code);
        ASSERT_TRUE(lobby.has_value() && lobby->starting && lobby->reserved == 0);

        // the match's retired room is forgotten when its keep time is over
        w.run(30000);
        ASSERT_TRUE(w.mgr.retired_count() == 0u && w.ended(code).code.empty());
        ASSERT_TRUE(w.status(code).lobby && w.status(code).reopened);
        ASSERT_TRUE(w.mgr.take_ended(w.now).empty());
    } TEST_END();

    TEST_CASE("S3.195 Back-To-Back Multi-Game Lifecycle On Server: Game 1 Ends -> Reopens Open Lobby -> Newcomer Or Returning Players Join -> Game 2 Runs On Preserved Settings -> Game 2 Ends -> Reopens Open Lobby -> Game 3 Runs Cleanly") {
        World w(rematch_limits());
        const std::string code = "rmt00002";
        Played p;
        play_and_quit(w, code, plan_of({K::Open, K::Open, K::Easy, K::Nobody}, 0, 2, "SMALL.LVL"), p, true, 0, std::string(), true);
        // a game of the match that comes back with turns finds no match: the code is the reopened lobby's
        {
            net::HelloMsg hello;
            hello.name = "Bob";
            hello.room = code;
            hello.key = p.bob;
            hello.have_turns = 50;
            auto ends = w.net.connect({20, 0});
            w.mgr.add_connection(std::make_unique<Borrowed>(ends.first), "127.0.0.1", w.now);
            ends.second->send(net::encode(hello));
            w.run(300);
            bool told = false;
            std::vector<uint8_t> m;
            while (ends.second->poll(m)) {
                net::RejectMsg r;
                if (net::peek_type(m) == net::MsgType::Reject && net::decode(m, r)) told = r.reason == net::RejectReason::NoSuchRoom;
            }
            ASSERT_TRUE(told);
            ASSERT_TRUE(lobby_of(w, code).has_value() && lobby_of(w, code)->reserved == 0);
        }

        // Game 2 setup: Bob returns first (leads temporarily), then Pia returns (reclaims seat 0 & host lead), newcomer Sid cannot squeeze in once Bob+Pia fill both Open slots, Game 2 starts & runs!
        w.next_key = p.bob;
        Client& bob_back = w.connect_page("Bob", code, lobby_block_of());
        w.next_key = net::SeatKey{};
        w.run(300);
        ASSERT_TRUE(bob_back.lobby->is_leader() && bob_back.lobby->my_seat() == 1 && bob_back.lobby->room_is_public());
        w.next_key = p.pia;
        Client& pia_back = w.connect_page("Pia", code, lobby_block_of());
        w.next_key = net::SeatKey{};
        w.run(300);
        ASSERT_TRUE(pia_back.lobby->is_leader() && pia_back.lobby->my_seat() == 0 && !bob_back.lobby->is_leader() && pia_back.lobby->room_is_public());
        ASSERT_EQ(games_of(pia_back.lobby->room()), std::string("0000"));
        w.pages_ready();
        ASSERT_TRUE(pia_back.lobby->request_start());
        w.run(300);
        ASSERT_TRUE(lobby_of(w, code).has_value() && lobby_of(w, code)->starting);
        const net::SeatKey kp2 = pia_back.lobby->key();
        const net::SeatKey kb2 = bob_back.lobby->key();
        pia_back.end->close();
        bob_back.end->close();
        Client& pia_game2 = w.connect_game("Pia", code, kp2);
        Client& bob_game2 = w.connect_game("Bob", code, kb2);
        ASSERT_TRUE(until_running(w, code, 8000));
        w.run(kPre + 2000);
        const RoomStatus again = w.status(code);
        ASSERT_TRUE(again.state == RoomState::Running && again.map == "SMALL.LVL" && again.teams == "0+2" && again.bots.size() == 1u && again.bots[0].seat == 2);
        ASSERT_TRUE(pia_game2.lobby->my_seat() == 0 && bob_game2.lobby->my_seat() == 1 && pia_game2.session != nullptr && bob_game2.session != nullptr);
        ASSERT_FALSE(pia_game2.session->desynced() || bob_game2.session->desynced());

        // Game 2 finishes -> Bob never comes back -> Pia returns + Newcomer Ned joins open slot 1 -> Game 3 starts and runs!
        sim::Command q2;
        q2.type = sim::CommandType::Quit;
        q2.issuer = bob_game2.lobby->my_seat();
        ASSERT_TRUE(bob_game2.session->submit(q2));
        for (int i = 0; i < 400 && w.status(code).state == RoomState::Running; ++i) w.run(10);
        ASSERT_TRUE(lobby_of(w, code).has_value() && lobby_of(w, code)->reopened && lobby_of(w, code)->lobby_public && lobby_of(w, code)->reserved == 0);

        w.next_key = kp2;
        Client& pia_back3 = w.connect_page("Pia", code, lobby_block_of());
        w.next_key = net::SeatKey{};
        Client& ned_new3 = w.connect_page("Ned", code, lobby_block_of());
        w.run(300);
        ASSERT_TRUE(pia_back3.lobby->is_leader() && pia_back3.lobby->my_seat() == 0 && ned_new3.lobby->my_seat() == 1);
        w.pages_ready();
        ASSERT_TRUE(pia_back3.lobby->request_start());
        w.run(300);
        ASSERT_TRUE(lobby_of(w, code).has_value() && lobby_of(w, code)->starting);
        const net::SeatKey kp3 = pia_back3.lobby->key();
        const net::SeatKey kn3 = ned_new3.lobby->key();
        pia_back3.end->close();
        ned_new3.end->close();
        Client& pia_game3 = w.connect_game("Pia", code, kp3);
        Client& ned_game3 = w.connect_game("Ned", code, kn3);
        ASSERT_TRUE(until_running(w, code, 8000));
        w.run(kPre + 1000);
        ASSERT_TRUE(w.status(code).state == RoomState::Running && !pia_game3.session->desynced() && !ned_game3.session->desynced());
    } TEST_END();

    TEST_CASE("S3.196 No Rematch Without The Rules' End Or Without A Lobby: Everybody Leaving The Match, The Owner Closing It, A Room Of The Control Interface And A Public Room Of A Game's Block Are Over As Before (The Code Keeps The Ended Room, A Key Is Told NoSuchRoom); And None When The Pool Has No Place (Every Lobby In Use)") {
        {   // everybody leaves: the match ends "everybody left", no lobby is opened
            World w(rematch_limits());
            Played p;
            play_and_quit(w, "rmt00003", plan_of({K::Open, K::Open, K::Nobody, K::Nobody}), p, false);
            p.pia_game->session->leave();                                                           // (both leave the match on purpose: their seats go at once)
            p.bob_game->session->leave();
            for (int i = 0; i < 400 && w.status("rmt00003").state == RoomState::Running; ++i) w.run(10);
            ASSERT_TRUE(w.status("rmt00003").state == RoomState::Finished && w.status("rmt00003").reason == "everybody left");
            w.run(300);
            ASSERT_TRUE(w.mgr.rooms_reopened() == 0u && w.mgr.retired_count() == 0u && !lobby_of(w, "rmt00003").has_value());
            Client& back = w.connect_game("Pia", "rmt00003", p.pia);
            ASSERT_EQ(refusal_of(w, back), net::RejectReason::NoSuchRoom);
        }
        {   // the owner closes the match: failed, no lobby
            World w(rematch_limits());
            Played p;
            play_and_quit(w, "rmt00004", plan_of({K::Open, K::Open, K::Nobody, K::Nobody}), p, false);
            ASSERT_TRUE(w.mgr.close_room("rmt00004", w.now));
            w.run(300);
            ASSERT_TRUE(w.status("rmt00004").state == RoomState::Failed && w.mgr.rooms_reopened() == 0u && !lobby_of(w, "rmt00004").has_value());
        }
        {   // a room of the control interface, and a public room that a game's block made, whose matches end by the rules: no lobby
            World w(rematch_limits());
            ASSERT_TRUE(w.mgr.create_room(spec_of("RMT-CTL", 2), w.now).ok);
            Client& ann = w.connect("Ann", "RMT-CTL");
            Client& bob = w.connect("Bob", "RMT-CTL");
            Client& gus = w.connect_creating("Gus", "rmt00005", block_of("TINY.LVL", 2));
            Client& gil = w.connect("Gil", "rmt00005");
            w.run(kPre + 4000);
            for (Client* quitter : {&bob, &gil}) {
                ASSERT_TRUE(quitter->session != nullptr);
                sim::Command q;
                q.type = sim::CommandType::Quit;
                q.issuer = quitter->lobby->my_seat();
                ASSERT_TRUE(quitter->session->submit(q));
            }
            w.run(3000);
            ASSERT_TRUE(w.status("RMT-CTL").state == RoomState::Finished && w.status("rmt00005").state == RoomState::Finished);
            ASSERT_TRUE(w.mgr.rooms_reopened() == 0u && w.mgr.retired_count() == 0u);
            ASSERT_TRUE(ann.sim.is_match_over() && gus.sim.is_match_over());
        }
        {   // the pool has no place: three lobbies with a person in each, and nothing idle long enough to give up: the match's room keeps its code as before
            ServerLimits l = rematch_limits();
            l.demo_lobbies = 3;
            l.lobby_idle_evict_ms = 0;
            World w(l);
            Played p;
            play_and_quit(w, "rmt00006", plan_of({K::Open, K::Open, K::Nobody, K::Nobody}), p, false);
            for (const char* other : {"busy0001", "busy0002", "busy0003"}) w.connect_page("Lou", other, lobby_block_of());
            w.run(300);
            sim::Command q;
            q.type = sim::CommandType::Quit;
            q.issuer = p.bob_game->lobby->my_seat();
            ASSERT_TRUE(p.bob_game->session->submit(q));
            for (int i = 0; i < 400 && w.status("rmt00006").state == RoomState::Running; ++i) w.run(10);
            w.run(300);
            ASSERT_TRUE(w.status("rmt00006").state == RoomState::Finished && w.mgr.rooms_reopened() == 0u && !lobby_of(w, "rmt00006").has_value());
            Client& back = w.connect_game("Pia", "rmt00006", p.pia);
            ASSERT_EQ(refusal_of(w, back), net::RejectReason::NoSuchRoom);
        }
    } TEST_END();

    TEST_CASE("S3.197 The Life Of A Reopened Lobby: It Goes A Minute After Nobody Is In It; Any Returning Player Or Newcomer Keeps It Alive; An Empty One Gives Its Place Up To A New Page's Lobby When The Pool Is Full") {
        {   // nobody comes: forgotten a minute after the match ended, without a word (no result file for a lobby)
            World w(rematch_limits());
            Played p;
            play_and_quit(w, "rmt00007", plan_of({K::Open, K::Open, K::Nobody, K::Nobody}), p);
            p.pia_game->end->close();
            p.bob_game->end->close();
            w.run(31000);
            ASSERT_TRUE(lobby_of(w, "rmt00007").has_value() && w.mgr.retired_count() == 0u);
            w.mgr.take_ended(w.now);
            w.run(31000);
            ASSERT_FALSE(lobby_of(w, "rmt00007").has_value());
            ASSERT_TRUE(w.mgr.room_count() == 0u && w.mgr.take_ended(w.now).empty());
            Client& late = w.connect_game("Pia", "rmt00007", p.pia);
            ASSERT_EQ(refusal_of(w, late), net::RejectReason::NoSuchRoom);
            Client& fresh = w.connect_page("Pia", "rmt00007", lobby_block_of());
            w.run(300);
            ASSERT_TRUE(fresh.lobby->created() && fresh.lobby->is_leader() && lobby_of(w, "rmt00007")->reserved == 0 && !lobby_of(w, "rmt00007")->reopened);
        }
        {   // a returning player keeps it alive; when they leave, the room closes a minute after becoming empty
            World w(rematch_limits());
            Played p;
            play_and_quit(w, "rmt00008", plan_of({K::Open, K::Open, K::Nobody, K::Nobody}), p);
            w.next_key = p.pia;
            Client& pia_back = w.connect_page("Pia", "rmt00008", lobby_block_of());
            w.next_key = net::SeatKey{};
            w.run(120000);
            ASSERT_TRUE(lobby_of(w, "rmt00008").has_value() && lobby_of(w, "rmt00008")->reserved == 0 && pia_back.lobby->phase() == net::ClientLobby::Phase::InRoom);
            pia_back.lobby->leave();
            w.run(300);
            ASSERT_TRUE(lobby_of(w, "rmt00008").has_value());
            w.run(61000);
            ASSERT_FALSE(lobby_of(w, "rmt00008").has_value());
        }
        {   // an empty rematch lobby gives its place up when the pool is full and a new page needs one
            ServerLimits l = rematch_limits();
            l.demo_lobbies = 2;
            World w(l);
            Played p;
            play_and_quit(w, "rmt00009", plan_of({K::Open, K::Open, K::Nobody, K::Nobody}), p);
            ASSERT_TRUE(lobby_of(w, "rmt00009").has_value());
            w.connect_page("Lou", "full0001", lobby_block_of());
            w.run(300);
            Client& newcomer = w.connect_page("Ned", "full0002", lobby_block_of());
            w.run(300);
            ASSERT_TRUE(newcomer.lobby->phase() == net::ClientLobby::Phase::InRoom && newcomer.lobby->created());
            ASSERT_FALSE(lobby_of(w, "rmt00009").has_value());
        }
    } TEST_END();

    TEST_CASE("S3.198 Open Slots & Return Affinity On Server: Native Phone Apps And Strangers Can Join Any Open Slot Immediately Without Waiting; Keys From Another Room Act As Newcomers; Duplicate Tab Keys Supersede; max_rooms Limit Respected; Default lobby_reserve_ms Is Zero") {
        {   // Bob played on Android: Bob can join immediately into open color 0 or 1 even BEFORE Pia returns!
            ASSERT_EQ(ServerLimits{}.lobby_reserve_ms, 0u);
            ASSERT_EQ(net::kLobbyReserveMs, 0u);
            World w(rematch_limits());
            const std::string code = "rmt00011";
            Played p;
            play_and_quit(w, code, plan_of({K::Open, K::Open, K::Nobody, K::Nobody}), p, true, net::kOsAndroid);
            std::optional<RoomStatus> lobby = lobby_of(w, code);
            ASSERT_TRUE(lobby.has_value() && lobby->reopened && lobby->reserved == 0);
            w.next_key = p.pia;
            Client& pia_back = w.connect_page("Pia", code, lobby_block_of());
            w.next_key = net::SeatKey{};
            w.run(300);
            ASSERT_TRUE(pia_back.lobby->is_leader() && pia_back.lobby->my_seat() == 0);
            w.next_platform = net::kOsAndroid;
            Client& bob = w.connect("Bob", code);
            w.next_platform = 0;
            w.run(300);
            ASSERT_TRUE(bob.lobby->phase() == net::ClientLobby::Phase::InRoom && bob.lobby->my_seat() == 1 && !net::key_matches(bob.lobby->key(), p.bob));
            w.pages_ready();
            ASSERT_TRUE(pia_back.lobby->request_start());
            w.run(300);
            ASSERT_TRUE(lobby_of(w, code).has_value() && lobby_of(w, code)->starting);
        }
        {   // a key of another room's match joins immediately as a newcomer (even before anybody of the second match returns); duplicate tab key supersedes
            World w(rematch_limits());
            Played a;
            Played b;
            play_and_quit(w, "rmt00012", plan_of({K::Open, K::Open, K::Open, K::Nobody}), a);
            play_and_quit(w, "rmt00013", plan_of({K::Open, K::Open, K::Open, K::Nobody}), b);
            ASSERT_TRUE(lobby_of(w, "rmt00012")->reserved == 0 && lobby_of(w, "rmt00013")->reserved == 0);
            w.next_key = a.pia;                                                                         // Pia of match 1 joins match 2's open room immediately as a newcomer!
            Client& stranger = w.connect_page("Pia", "rmt00013", lobby_block_of());
            w.next_key = net::SeatKey{};
            w.run(300);
            ASSERT_TRUE(stranger.lobby->phase() == net::ClientLobby::Phase::InRoom && stranger.lobby->my_seat() == 2 && !net::key_matches(stranger.lobby->key(), a.pia));
            w.next_key = b.bob;                                                                         // Bob of match 2 returns: gets his color 1 and leads ahead of newcomer!
            Client& bob_back = w.connect_page("Bob", "rmt00013", lobby_block_of());
            w.next_key = net::SeatKey{};
            w.run(300);
            ASSERT_TRUE(bob_back.lobby->is_leader() && bob_back.lobby->my_seat() == 1);
            w.next_key = b.bob;                                                                         // Bob's second tab supersedes his first
            Client& bob_tab2 = w.connect_page("Bob", "rmt00013", lobby_block_of());
            w.next_key = net::SeatKey{};
            w.run(300);
            ASSERT_TRUE(bob_back.lobby->phase() == net::ClientLobby::Phase::Rejected && bob_back.lobby->reject_reason() == net::RejectReason::Superseded);
            ASSERT_TRUE(bob_tab2.lobby->my_seat() == 1 && bob_tab2.lobby->is_leader());
        }
        {   // the server has no room for another room: no lobby, the code keeps the match that is over
            ServerLimits l = rematch_limits();
            l.max_rooms = 2;
            World w(l);
            ASSERT_TRUE(w.mgr.create_room(spec_of("RMT-FULL", 2), w.now).ok);
            Played p;
            play_and_quit(w, "rmt00014", plan_of({K::Open, K::Open, K::Nobody, K::Nobody}), p);
            w.run(300);
            ASSERT_TRUE(w.status("rmt00014").state == RoomState::Finished && w.mgr.rooms_reopened() == 0u && w.mgr.retired_count() == 0u && !lobby_of(w, "rmt00014").has_value());
            Client& back = w.connect_game("Pia", "rmt00014", p.pia);
            ASSERT_EQ(refusal_of(w, back), net::RejectReason::NoSuchRoom);
        }
    } TEST_END();

    TEST_CASE("S3.200 Dropped Mid-Match Leaver Gets No Return Affinity: Cid Leaves Mid-Match And Rejoins Only As A Newcomer (New Key); Pia Rejoins Directly As A Game And Starts With Present Players Without Waiting On Absent Bob") {
        World w(rematch_limits());
        const std::string code = "rmt00016";
        Client& pia = w.connect_page("Pia", code, lobby_block_of());
        Client& bob = w.connect_page("Bob", code, lobby_block_of());
        Client& cid = w.connect_page("Cid", code, lobby_block_of());
        w.run(300);
        ASSERT_TRUE(pia.lobby->is_leader() && bob.lobby->my_seat() == 1 && cid.lobby->my_seat() == 2);
        ASSERT_TRUE(pia.lobby->request_plan(plan_of({K::Open, K::Open, K::Open, K::Nobody})));
        w.run(300);
        w.pages_ready();
        ASSERT_TRUE(pia.lobby->request_start());
        w.run(300);
        const net::SeatKey kp = pia.lobby->key(), kb = bob.lobby->key(), kc = cid.lobby->key();
        for (Client* page : {&pia, &bob, &cid}) page->end->close();
        Client& pia_game = w.connect_game("Pia", code, kp);
        Client& bob_game = w.connect_game("Bob", code, kb);
        Client& cid_game = w.connect_game("Cid", code, kc);
        ASSERT_TRUE(until_running(w, code, 8000));
        w.run(kPre + 3000);
        ASSERT_TRUE(cid_game.session != nullptr);
        cid_game.session->leave();                                                                  // Cid leaves mid-match: dropped!
        w.run(1000);
        ASSERT_TRUE(pia_game.sim.is_player_dropped(2) && !pia_game.sim.is_player_dropped(1));
        sim::Command q;
        q.type = sim::CommandType::Quit;
        q.issuer = 1;
        ASSERT_TRUE(bob_game.session->submit(q));
        for (int i = 0; i < 400 && w.status(code).state == RoomState::Running; ++i) w.run(10);
        ASSERT_TRUE(w.ended(code).state == RoomState::Finished && w.ended(code).reason == "the match ended" && !pia_game.sim.is_player_dropped(1));
        std::optional<RoomStatus> lobby = lobby_of(w, code);
        ASSERT_TRUE(lobby.has_value() && lobby->reopened && lobby->reserved == 0 && lobby->plan == "ooon -");
        // Cid's key was dropped from r.people: connecting with kc gets a brand-new newcomer key (and newcomer join order)!
        w.next_key = kc;
        Client& cid_back = w.connect_page("Cid", code, lobby_block_of());
        w.next_key = net::SeatKey{};
        w.run(300);
        ASSERT_TRUE(cid_back.lobby->phase() == net::ClientLobby::Phase::InRoom && !net::key_matches(cid_back.lobby->key(), kc));
        // Pia returns as a game asking for seat 1 (since Cid took 0) or Bob returns with kb (keeps kb and leads ahead of newcomer Cid!):
        w.next_key = kb;
        Client& bob_back = w.connect_page("Bob", code, lobby_block_of());
        w.next_key = net::SeatKey{};
        w.run(300);
        ASSERT_TRUE(bob_back.lobby->phase() == net::ClientLobby::Phase::InRoom && net::key_matches(bob_back.lobby->key(), kb) && bob_back.lobby->is_leader());
        w.next_key = kp;
        Client& pia_rejoin = w.connect("Pia", code, 2);
        w.next_key = net::SeatKey{};
        w.run(300);
        ASSERT_TRUE(pia_rejoin.lobby->phase() == net::ClientLobby::Phase::InRoom && net::key_matches(pia_rejoin.lobby->key(), kp) && pia_rejoin.lobby->is_leader());
        // Pia can start with Bob + Cid once pages ready, without anyone blocked on reserved seats!
        w.pages_ready();
        ASSERT_TRUE(pia_rejoin.lobby->request_start());
        w.run(300);
        ASSERT_TRUE(lobby_of(w, code)->starting);
    } TEST_END();

    TEST_CASE("S3.201 The Room Of The Match That Gave Its Code To Its Rematch (Retired): It Counts Against --max-rooms (The Control Interface Makes No Room Until Its Keep Time Is Over) And In The Control Interface's GET /stats; It Keeps Its Public Place (The Rematch's START Finds None While It Holds The Only One); It Is Still Served (Its Games' Links Close After The Grace Period, Before Its Keep Time Is Over); A Stop Of The Server Closes Its Links") {
        const auto call = [](World& w, const char* method, const std::string& path, const std::string& body = std::string()) {
            ctl::HttpRequest rq;
            rq.method = method;
            rq.path = path;
            rq.body = body;
            return handle_control(w.mgr, rq, w.now);
        };
        const auto json_of = [](const ctl::HttpResponse& r) {
            ctl::JsonValue v;
            std::string why;
            ctl::parse_json(r.body, v, &why);
            return v;
        };
        {   // --max-rooms counts it, and so does GET /stats
            ServerLimits l = rematch_limits();
            l.max_rooms = 2;
            World w(l);
            Played p;
            play_and_quit(w, "rmt00017", plan_of({K::Open, K::Open, K::Nobody, K::Nobody}), p);
            ASSERT_TRUE(w.mgr.rooms_reopened() == 1u && w.mgr.room_count() == 1u && w.mgr.retired_count() == 1u);
            ASSERT_EQ(json_of(call(w, "GET", "/stats")).get("rooms").as_int_or(-1), 2);
            ASSERT_EQ(call(w, "POST", "/rooms", R"({"map":"TINY.LVL","code":"RMT-CTL2"})").status, 503);
            w.run(31000);                                                                               // the match's keep time is over: it is forgotten
            ASSERT_EQ(w.mgr.retired_count(), 0u);
            ASSERT_EQ(json_of(call(w, "GET", "/stats")).get("rooms").as_int_or(-1), 1);
            ASSERT_EQ(call(w, "POST", "/rooms", R"({"map":"TINY.LVL","code":"RMT-CTL2"})").status, 201);
        }
        {   // the only public place: the rematch's START waits for it (the leader is told), and is taken once the match is forgotten
            ServerLimits l = rematch_limits();
            l.demo_rooms = 1;
            World w(l);
            const std::string code = "rmt00018";
            Played p;
            play_and_quit(w, code, plan_of({K::Open, K::Open, K::Nobody, K::Nobody}), p);
            ASSERT_EQ(w.mgr.retired_count(), 1u);
            w.next_key = p.pia;
            Client& pia = w.connect_page("Pia", code, lobby_block_of());
            w.next_key = p.bob;
            Client& bob = w.connect_page("Bob", code, lobby_block_of());
            w.next_key = net::SeatKey{};
            w.run(300);
            ASSERT_TRUE(pia.lobby->is_leader() && lobby_of(w, code)->reserved == 0);
            w.pages_ready();                                                             // (protocol 27: the START waits for the other pages' Ready)
            ASSERT_TRUE(pia.lobby->request_start());
            w.run(300);
            pia.end->close();
            bob.end->close();
            Client& pia_game = w.connect_game("Pia", code, p.pia);
            w.connect_game("Bob", code, p.bob);
            w.run(1000);
            ASSERT_TRUE(lobby_of(w, code).has_value() && !lobby_of(w, code)->starting);               // no place: the START ends, the lobby waits
            ASSERT_EQ(said(pia_game.room_chat), (std::vector<std::string>{std::string("255||") + net::kNoticeNoPlace}));
            w.run(30000);                                                                                // the match is forgotten: its place is free
            ASSERT_EQ(w.mgr.retired_count(), 0u);
            ASSERT_TRUE(pia_game.lobby->request_start());
            ASSERT_TRUE(until_running(w, code, 8000));
        }
        {   // it is served: its games' links close at the end of the grace period (everybody is level), while it is still listed
            World w(rematch_limits());
            Played p;
            play_and_quit(w, "rmt00019", plan_of({K::Open, K::Open, K::Nobody, K::Nobody}), p);
            const uint32_t ended = w.now;
            ASSERT_TRUE(p.pia_game->server_end->is_open() && p.bob_game->server_end->is_open() && w.mgr.retired_count() == 1u);
            w.run(Room::kGraceMs - 1500 - (w.now - ended));
            ASSERT_TRUE(p.pia_game->server_end->is_open());
            w.run(3000);
            ASSERT_TRUE(!p.pia_game->server_end->is_open() && !p.bob_game->server_end->is_open() && w.mgr.retired_count() == 1u);
        }
        {   // a stop of the server closes its links at once
            World w(rematch_limits());
            Played p;
            play_and_quit(w, "rmt00020", plan_of({K::Open, K::Open, K::Nobody, K::Nobody}), p);
            ASSERT_TRUE(p.pia_game->server_end->is_open() && w.mgr.retired_count() == 1u);
            w.mgr.shutdown(w.now);
            ASSERT_TRUE(!p.pia_game->server_end->is_open() && !p.bob_game->server_end->is_open());
        }
    } TEST_END();

    TEST_CASE("S3.202 The Link To The Match's Stats: A Lobby Room's Match That Runs 30 Seconds Is Recorded, And The Public List Of Replays Names Its Players As tests/data/replay_players.txt Says (The Color, And The Name In Brackets; The Front Page Finds The Match By Them: web_rematch_check.js); Every Line Of That File Is What The Server's Own Functions Make Of Its Names; The File's Name Is An Id That The Page Takes") {
        std::vector<std::pair<std::array<std::string, 4>, std::string>> golden;                    // (the four names, the labels joined by '|')
        {
            std::ifstream in(std::string(TEST_DATA_DIR) + "/replay_players.txt");
            std::string line;
            while (std::getline(in, line)) {
                if (line.empty() || line[0] == '#') continue;
                const size_t arrow = line.find(" => ");
                ASSERT_TRUE(arrow != std::string::npos);
                std::array<std::string, 4> names;
                std::string rest = line.substr(0, arrow);
                for (size_t s = 0; s < 4; ++s) {
                    const size_t bar = rest.find('|');
                    names[s] = s < 3 ? rest.substr(0, bar) : rest;
                    ASSERT_TRUE(s == 3 || bar != std::string::npos);
                    if (s < 3) rest = rest.substr(bar + 1);
                }
                golden.emplace_back(names, line.substr(arrow + 4));
            }
        }
        ASSERT_TRUE(golden.size() >= 3u);
        // every line: the labels that a recording of these names gets (a person's name as replay_person_name keeps it, a seat with none is its color; a seat that did not play has none)
        for (const auto& g : golden) {
            replay::Header head;
            for (uint8_t s = 0; s < 4; ++s) {
                if (g.first[s].empty()) continue;
                head.roster = static_cast<uint8_t>(head.roster | (1u << s));
                head.names[s] = replay_person_name(g.first[s]);
            }
            std::string labels;
            for (uint8_t s = 0; s < 4; ++s) {
                if ((head.roster & (1u << s)) != 0) labels += (labels.empty() ? "" : "|") + replay::seat_label(head, s);
            }
            ASSERT_EQ(labels, g.second);
        }
        // the first line is a real match: Pia, Bob and the Medium bot of the plan, in a lobby room of the code rmt00021, recorded and listed by the server
        World w(rematch_limits());
        const std::string code = "rmt00021";
        ASSERT_TRUE(golden[0].first[0] == "Pia" && golden[0].first[1] == "Bob" && golden[0].first[3].empty());
        ASSERT_EQ(golden[0].first[2], bn(code, 2, "Medium"));                                             // (the bot's name in this room)
        int64_t clock_s = 1760600000;
        ReplayConfig rc;
        rc.dir = (fs::path(temp_dir_for("rematch-replays")) / "replays").string();
        rc.game_version = "v0.0.0-test";
        rc.build_id = "abc123";
        rc.min_free_bytes = 0;
        rc.clock_s = [&clock_s]() { return clock_s; };
        std::string why;
        ASSERT_MSG(w.mgr.enable_replays(rc, true, why), why);
        Played p;
        play_and_quit(w, code, plan_of({K::Open, K::Open, K::Medium, K::Nobody}, 0, 2), p, false);    // (Pia and the bot against Bob: his quit ends the match)
        w.run(28000);                                                                                  // (a match is kept when it ran 30 seconds)
        sim::Command q;
        q.type = sim::CommandType::Quit;
        q.issuer = 1;
        ASSERT_TRUE(p.bob_game->session->submit(q));
        for (int i = 0; i < 400 && w.status(code).state == RoomState::Running; ++i) w.run(10);
        ASSERT_TRUE(w.ended(code).state == RoomState::Finished && w.ended(code).replay_kept && lobby_of(w, code).has_value());
        ctl::HttpRequest rq;
        rq.method = "GET";
        rq.path = "/replays";
        const ctl::HttpResponse r = handle_public_replays(w.mgr, rq, w.now);
        ctl::JsonValue j;
        ASSERT_TRUE(r.status == 200 && ctl::parse_json(r.body, j, &why));
        ASSERT_EQ(j.get("replays").size(), size_t{1});
        const ctl::JsonValue& e = j.get("replays").at(0);
        std::string players;
        for (size_t i = 0; i < e.get("players").size(); ++i) players += (i == 0 ? "" : "|") + e.get("players").at(i).str();
        ASSERT_EQ(players, golden[0].second);
        ASSERT_TRUE(e.get("finished").as_bool_or(false) && e.get("map").str() == "TINY.LVL" && e.get("ended").as_int_or(0) == clock_s);
        const std::string file = e.get("file").str();
        ASSERT_TRUE(file.size() > 8 && file.compare(file.size() - 8, 8, ".antsrep") == 0);
        ASSERT_TRUE(std::regex_match(file.substr(0, file.size() - 8), std::regex("ants-[A-Za-z0-9_]{1,24}-[0-9]{8}-[0-9]{6}Z(-[0-9]{1,4})?")));      // (web/front/rematch.js ID_RE)
    } TEST_END();

    TEST_CASE("S3.203 A Restart Record Of A Code Whose Earlier Record Could Not Be Deleted (The Rematch's Match Has The Code Of The Match Before It, And The Record's Name Is Made Of The Code): The New Record Replaces The Old File And Is Taken Off The List Of Files To Delete Again, So The Retry Every 10 s Does Not Delete It; A File That Nothing Replaced Is Still Deleted When It Can Be") {
#ifndef _WIN32
        RestartConfig cfg = test_restart_config("rematch-stale");
        std::string why;
        RestartStore store(cfg);
        ASSERT_MSG(store.prepare(why), why);
        const auto make_undeletable = [](const std::string& path) {                                   // (a folder that is not empty takes the file's name: the delete fails)
            fs::rename(path, path + ".aside");
            fs::create_directory(path);
            write_all_bytes(fs::path(path) / "x", {1});
        };
        const std::string path = store.path_for("rmt00022");
        auto first = store.create(sample_head("rmt00022"), why);
        ASSERT_TRUE(first != nullptr && first->append_turn(sample_turn(0)));
        make_undeletable(path);
        first->discard();                                                                              // the match is over: its record is to go, and cannot
        ASSERT_EQ(store.stale_count(), size_t{1});
        fs::remove_all(path);                                                                          // the obstacle goes before the next try
        auto second = store.create(sample_head("rmt00022"), why);                                     // the rematch's match: a record under the same name
        ASSERT_TRUE(second != nullptr && second->append_turn(sample_turn(0)) && second->sync());
        ASSERT_EQ(store.stale_count(), size_t{0});
        ASSERT_EQ(store.retry_stale(), size_t{0});
        ASSERT_TRUE(fs::is_regular_file(path));                                                        // the record of the match that runs is there
        // a file that nothing replaced: deleted at the next try once it can be
        const std::string other = store.path_for("rmt00023");
        auto third = store.create(sample_head("rmt00023"), why);
        ASSERT_TRUE(third != nullptr);
        make_undeletable(other);
        third->discard();
        ASSERT_EQ(store.stale_count(), size_t{1});
        fs::remove(fs::path(other) / "x");
        ASSERT_EQ(store.retry_stale(), size_t{0});
        ASSERT_FALSE(fs::exists(other));
        ASSERT_TRUE(fs::is_regular_file(path));
        // a record that cannot be made (the old one's obstacle is still there, so the new file cannot take its name): the old file stays on the list, so that the retry deletes it once it can be (a restart would
        // bring a file back that the server had forgotten); only a record that really replaced it takes it off
        const std::string held = store.path_for("rmt00024");
        auto fourth = store.create(sample_head("rmt00024"), why);
        ASSERT_TRUE(fourth != nullptr);
        make_undeletable(held);
        fourth->discard();
        ASSERT_EQ(store.stale_count(), size_t{1});
        why.clear();
        auto fifth = store.create(sample_head("rmt00024"), why);                                       // (the name is a folder that is not empty: the rename fails)
        ASSERT_TRUE(fifth == nullptr && !why.empty());
        ASSERT_EQ(store.stale_count(), size_t{1});
        ASSERT_EQ(store.retry_stale(), size_t{1});                                                     // (the obstacle is still there: the file is still to be deleted)
        fs::remove_all(held);
        ASSERT_EQ(store.retry_stale(), size_t{0});
        ASSERT_FALSE(fs::exists(held));
#endif
    } TEST_END();
    TEST_CASE("S3.230 The Match That Gave Its Code To Its Rematch (Retired) Keeps The Places Of Its Ants As Well As Of Its Cells Until It Is Forgotten: A 1,000-Ant Match Holds Three Of Four Places, So One Small Public Room Fits Beside It And A Second Does Not; When It Is Forgotten They Are Free") {
        const fs::path dir = fs::temp_directory_path() / (std::string("ants_rematch_ants_") + std::to_string(static_cast<long long>(std::hash<std::string>()(maps_dir()) % 100000)));
        fs::remove_all(dir);
        fs::create_directories(dir);
        fs::copy_file(maps_dir() + "/TINY.LVL", dir / "TINY.LVL", fs::copy_options::overwrite_existing);
        { std::ofstream out(dir / "MANY.LVL", std::ios::binary); out << tiny_with_ants({250, 250, 250, 250}); }       // (1,000 ants on TINY's 31 x 31 cells: one place by its cells, three by its ants)
        ServerLimits l = rematch_limits();
        l.demo_rooms = 4;
        l.demo_maps = {"TINY.LVL", "MANY.LVL"};
        World w(l, dir.string());
        Played p;
        play_and_quit(w, "rmt00030", plan_of({K::Open, K::Open, K::Nobody, K::Nobody}, net::kNoTeam, net::kNoTeam, "MANY.LVL"), p, true, 0, dir.string());
        ASSERT_EQ(w.mgr.retired_count(), 1u);
        Client& ann = w.connect_creating("Ann", "pub00031", block_of("TINY.LVL", 2));
        ASSERT_EQ(door_answer_of(w, ann), static_cast<net::RejectReason>(0));                          // (3 + 1 = 4)
        Client& bob = w.connect_creating("Bob", "pub00032", block_of("TINY.LVL", 2));
        ASSERT_EQ(door_answer_of(w, bob), net::RejectReason::NoSuchRoom);                              // (3 + 1 + 1 = 5; weighed by its cells alone the match would hold one and Bob would be in)
        w.run(31000);                                                                                  // the match's keep time is over: it is forgotten
        ASSERT_EQ(w.mgr.retired_count(), 0u);
        Client& cat = w.connect_creating("Cat", "pub00033", block_of("TINY.LVL", 2));
        ASSERT_EQ(door_answer_of(w, cat), static_cast<net::RejectReason>(0));                          // (1 + 1: the three are free again)
        std::error_code ignore;
        fs::remove_all(dir, ignore);
    } TEST_END();

    const auto get_lobbies = [](World& w) {
        ctl::HttpRequest rq;
        rq.method = "GET";
        rq.path = "/lobbies";
        ctl::JsonValue j;
        ctl::parse_json(handle_public_replays(w.mgr, rq, w.now).body, j, nullptr);
        return j;
    };
    const auto listed = [&](World& w) {
        const ctl::JsonValue j = get_lobbies(w);
        std::string out;
        for (size_t i = 0; i < j.get("lobbies").size(); ++i) {
            if (j.get("lobbies").at(i).has("code")) out += (out.empty() ? "" : ",") + j.get("lobbies").at(i).get("code").str();
        }
        return out;
    };
    const auto row_of = [&](World& w, const std::string& code) {
        const ctl::JsonValue j = get_lobbies(w);
        for (size_t i = 0; i < j.get("lobbies").size(); ++i) {
            if (j.get("lobbies").at(i).get("code").str() == code) return j.get("lobbies").at(i);
        }
        return ctl::JsonValue();
    };
    const auto locked_rows = [&](World& w) {
        const ctl::JsonValue j = get_lobbies(w);
        std::vector<ctl::JsonValue> out;
        for (size_t i = 0; i < j.get("lobbies").size(); ++i) {
            if (j.get("lobbies").at(i).get("private").as_bool_or(false)) out.push_back(j.get("lobbies").at(i));
        }
        return out;
    };

    TEST_CASE("S3.241 A Public Lobby And Its Rematch (Protocol 22+): The Match Of A Public Room Keeps \"public\" In Its Status; The Reopened Lobby Is Omitted While Nobody Is Connected, And Immediately Listed As Joinable (Zero \"reserved\" Lock!) As Soon As Any Player Connects, Even While Prior Players Have Not Returned; A Private Room's Rematch Uses Locked Private Rows Without Leaking Code Or Non-Host Names") {
        {
            World w(rematch_limits());
            const std::string code = "rmt00040";
            Played p;
            play_and_quit(w, code, plan_of({K::Open, K::Open, K::Open, K::Nobody}), p, true, 0, std::string(), true);
            const RoomStatus end = w.ended(code);
            ASSERT_TRUE(end.state == RoomState::Finished && end.lobby && end.lobby_public);
            ASSERT_TRUE(ctl::to_json(status_to_json(end)).find("\"public\":true") != std::string::npos);
            std::optional<RoomStatus> lobby = lobby_of(w, code);
            ASSERT_TRUE(lobby.has_value() && lobby->reopened && lobby->lobby_public && lobby->reserved == 0);
            // Immediately after match end (post-match grace): room stays visibly listed with post_match:true & host:"Pia" (zero flicker!)
            ASSERT_EQ(listed(w), code);
            const ctl::JsonValue grace_row = row_of(w, code);
            ASSERT_TRUE(grace_row.get("post_match").as_bool_or(false));
            ASSERT_EQ(grace_row.get("host").str(), "Pia");
            ASSERT_EQ(grace_row.get("people").as_int_or(-1), 2);
            ASSERT_EQ(grace_row.get("free").as_int_or(-1), 1);

            // Create a newer open public room while rmt00040 is in post_match grace: joinable opn00001 sorts ahead of non-joinable post_match rmt00040!
            Client& open_host = w.connect_page("Open", "opn00001", lobby_block_of());
            w.run(300);
            open_host.lobby->request_visibility(true);
            w.run(300);
            ASSERT_EQ(listed(w), "opn00001," + code);

            // After 15s grace elapses with nobody connected (no scorecard socket), rmt00040 is omitted (zero #476 zombie!)
            w.run(net::kLobbyPostMatchGraceMs + 500);
            ASSERT_EQ(listed(w), "opn00001");

            // Pia returns alone (Bob never returns): room is IMMEDIATELY joinable (`free: 2`, NO `reserved` or `post_match` key!) and sorts ahead of newer 1-person `opn00001`!
            w.next_key = p.pia;
            Client& pia_back = w.connect_page("Pia", code, lobby_block_of());
            w.next_key = net::SeatKey{};
            w.run(300);
            ASSERT_TRUE(pia_back.lobby->is_leader() && pia_back.lobby->room_is_public());
            ASSERT_EQ(listed(w), code + ",opn00001");
            const ctl::JsonValue row = row_of(w, code);
            ASSERT_FALSE(row.has("reserved"));
            ASSERT_FALSE(row.has("post_match"));
            ASSERT_FALSE(row.has("starting"));
            ASSERT_EQ(row.get("host").str(), "Pia");
            ASSERT_EQ(row.get("people").as_int_or(-1), 1);
            ASSERT_EQ(row.get("free").as_int_or(-1), 2);
            ASSERT_EQ(row.get("size").as_int_or(-1), 3);

            // A newcomer takes the spare color, leaving Bob's former seat available.
            Client& newcomer = w.connect_page("Ned", code, lobby_block_of());
            w.run(300);
            ASSERT_TRUE(newcomer.lobby->phase() == net::ClientLobby::Phase::InRoom && newcomer.lobby->my_seat() == 2);
            ASSERT_EQ(row_of(w, code).get("people").as_int_or(-1), 2);
            ASSERT_EQ(row_of(w, code).get("free").as_int_or(-1), 1);
            ASSERT_FALSE(row_of(w, code).has("reserved"));
            w.next_key = p.bob;
            Client& bob_back = w.connect_page("Bob", code, lobby_block_of());
            w.run(300);
            ASSERT_TRUE(bob_back.lobby->my_seat() == 1 && net::key_matches(bob_back.lobby->key(), p.bob));
        }
        {   // private room rematch: omitted while empty, listed as locked private row without code/players/reserved once someone returns
            World w(rematch_limits());
            const std::string code = "rmt00042";
            Played p;
            play_and_quit(w, code, plan_of({K::Open, K::Open, K::Open, K::Nobody}), p, true, 0, std::string(), false);
            const RoomStatus end = w.ended(code);
            ASSERT_TRUE(end.state == RoomState::Finished && end.lobby && !end.lobby_public);
            std::optional<RoomStatus> lobby = lobby_of(w, code);
            ASSERT_TRUE(lobby.has_value() && lobby->reopened && !lobby->lobby_public && lobby->reserved == 0);
            ASSERT_EQ(listed(w), "");
            // During post-match grace, private room stays listed as a locked private row with post_match:true and ZERO code/non-host leak!
            const auto grace_locked = locked_rows(w);
            ASSERT_EQ(grace_locked.size(), size_t{1});
            ASSERT_TRUE(grace_locked[0].get("private").as_bool_or(false) && grace_locked[0].get("post_match").as_bool_or(false) && grace_locked[0].get("host").str() == "Pia");
            ASSERT_FALSE(grace_locked[0].has("code") || grace_locked[0].has("players") || grace_locked[0].has("title") || grace_locked[0].has("age"));
            {
                ctl::HttpRequest grq;
                grq.method = "GET";
                grq.path = "/lobbies";
                const std::string gbody = handle_public_replays(w.mgr, grq, w.now).body;
                ASSERT_TRUE(gbody.find(code) == std::string::npos && gbody.find("Bob") == std::string::npos);
            }
            // After post-match grace expires with nobody connected, private room is omitted
            w.run(net::kLobbyPostMatchGraceMs + 500);
            ASSERT_EQ(locked_rows(w).size(), size_t{0});

            w.next_key = p.pia;
            Client& pia_back = w.connect_page("Pia", code, lobby_block_of());
            w.next_key = net::SeatKey{};
            w.run(300);
            ASSERT_TRUE(pia_back.lobby->is_leader() && !pia_back.lobby->room_is_public() && !lobby_of(w, code)->lobby_public);
            ASSERT_EQ(listed(w), "");
            ctl::HttpRequest rq;
            rq.method = "GET";
            rq.path = "/lobbies";
            const std::string body = handle_public_replays(w.mgr, rq, w.now).body;
            ASSERT_TRUE(body.find(code) == std::string::npos && body.find("Bob") == std::string::npos);
            const auto locked = locked_rows(w);
            ASSERT_EQ(locked.size(), size_t{1});
            ASSERT_TRUE(locked[0].get("private").as_bool_or(false) && !locked[0].has("reserved") && !locked[0].has("post_match") && locked[0].get("host").str() == "Pia");
            ASSERT_FALSE(locked[0].has("code") || locked[0].has("players") || locked[0].has("title") || locked[0].has("age"));
        }
    } TEST_END();

    TEST_CASE("S3.204 Aborting a public start frees missing seats and lets the returning leader act") {
        const auto hex_key = [](const net::SeatKey& key) {
            static const char kHex[] = "0123456789abcdef";
            std::string s;
            s.reserve(32);
            for (const uint8_t byte : key) {
                s.push_back(kHex[(byte >> 4u) & 0x0Fu]);
                s.push_back(kHex[byte & 0x0Fu]);
            }
            return s;
        };
        const auto post_rejoin_check = [&hex_key](World& w, const std::string& code, const net::SeatKey& key) {
            ctl::HttpRequest rq;
            rq.method = "POST";
            rq.path = "/rejoin-check";
            rq.body = std::string(R"({"room":")") + code + R"(","key":")" + hex_key(key) + R"("})";
            const ctl::HttpResponse resp = handle_public_replays(w.mgr, rq, w.now);
            ctl::JsonValue j;
            std::string why;
            ctl::parse_json(resp.body, j, &why);
            return j;
        };

        // 1. Two players start in public room-1, Web Guest never connects game, Electron Host closes game and returns -> room-1 is IMMEDIATELY public, unlocked, 0 private rows, ghost evicted
        {
            World w(rematch_limits());
            const std::string code = "room-1";
            Client& alice = w.connect_page("DevAlice", code, lobby_block_of());
            Client& guest = w.connect_page("Guest 651643", code, lobby_block_of());
            w.run(300);
            const net::SeatKey alice_key = alice.lobby->key();
            const net::SeatKey guest_key = guest.lobby->key();
            ASSERT_TRUE(alice.lobby->request_visibility(true));
            w.pages_ready();
            w.run(300);
            ASSERT_EQ(listed(w), code);
            ASSERT_TRUE(alice.lobby->request_start());
            w.run(300);
            alice.end->close();
            guest.end->close();
            w.run(200);
            Client& alice_game = w.connect_game("DevAlice", code, alice_key);
            w.run(200);

            // While starting, Guest's browser Back button probe sees starting:true
            const ctl::JsonValue probe_starting = post_rejoin_check(w, code, guest_key);
            ASSERT_TRUE(probe_starting.get("rejoinable").as_bool_or(false));
            ASSERT_TRUE(probe_starting.get("starting").as_bool_or(false));
            ASSERT_EQ(probe_starting.get("seat").as_int_or(-1), 1);

            // DevAlice closes ants.exe and returns to Electron lobby
            alice_game.end->close();
            w.run(200);
            w.next_key = alice_key;
            Client& alice_back = w.connect_page("DevAlice", code, lobby_block_of());
            w.next_key = net::SeatKey{};
            w.run(300);

            ASSERT_TRUE(alice_back.lobby->is_leader());
            ASSERT_TRUE(alice_back.lobby->room_is_public());
            ASSERT_FALSE(alice_back.lobby->room().starting());
            ASSERT_EQ(listed(w), code);
            ASSERT_EQ(locked_rows(w).size(), size_t{0});
            const ctl::JsonValue row = row_of(w, code);
            ASSERT_EQ(row.get("host").str(), "DevAlice");
            ASSERT_EQ(row.get("people").as_int_or(-1), 1);
            ASSERT_EQ(row.get("free").as_int_or(-1), 3);
            ASSERT_FALSE(post_rejoin_check(w, code, guest_key).get("rejoinable").as_bool_or(true));
        }

        // 2. Held waiting lobby seat (Web player hit Back while seat is held in Waiting && !starting) reports rejoinable:true, lobby:true until reclaimed
        {
            World w(rematch_limits());
            const std::string code = "room-2";
            Client& web_player = w.connect_page("WebScout", code, lobby_block_of());
            w.run(300);
            const net::SeatKey web_key = web_player.lobby->key();
            ASSERT_TRUE(web_player.lobby->request_visibility(true));
            w.run(200);
            // Connected page is NOT a disconnected rejoin offer
            ASSERT_FALSE(post_rejoin_check(w, code, web_key).get("rejoinable").as_bool_or(true));

            // Navigating away puts seat into held state -> POST /rejoin-check reports rejoinable:true, lobby:true
            web_player.end->close();
            w.run(200);
            const ctl::JsonValue held_probe = post_rejoin_check(w, code, web_key);
            ASSERT_TRUE(held_probe.get("rejoinable").as_bool_or(false));
            ASSERT_TRUE(held_probe.get("lobby").as_bool_or(false));
            ASSERT_FALSE(held_probe.get("starting").as_bool_or(false));
            ASSERT_EQ(held_probe.get("seat").as_int_or(-1), 0);

            // Reclaiming the held seat clears the disconnected offer
            w.next_key = web_key;
            Client& reclaimed = w.connect_page("WebScout", code, lobby_block_of());
            w.next_key = net::SeatKey{};
            w.run(200);
            ASSERT_TRUE(reclaimed.lobby->is_leader());
            ASSERT_FALSE(post_rejoin_check(w, code, web_key).get("rejoinable").as_bool_or(true));
        }

        // 3. 0-turn aborted pre-match countdown (Guest drops during 10s countdown, Host leaves game) finishes immediately without 60s countdown_hold_ms lock
        {
            ServerLimits base = rematch_limits();
            base.countdown_s = 10;
            base.countdown_hold_ms = 60000;
            World w(base);

            const std::string code = "room-3";
            Client& alice = w.connect_page("DevAlice", code, lobby_block_of());
            Client& guest = w.connect_page("Guest 651643", code, lobby_block_of());
            w.run(300);
            const net::SeatKey alice_key = alice.lobby->key();
            const net::SeatKey guest_key = guest.lobby->key();
            ASSERT_TRUE(alice.lobby->request_visibility(true));
            w.pages_ready();
            w.run(200);
            ASSERT_TRUE(alice.lobby->request_start());
            w.run(200);
            alice.end->close();
            guest.end->close();
            Client& alice_game = w.connect_game("DevAlice", code, alice_key);
            Client& guest_game = w.connect_game("Guest 651643", code, guest_key);
            ASSERT_TRUE(until_running(w, code, 8000));
            ASSERT_EQ(w.status(code).turns, uint32_t{0});

            // Guest drops during turn-0 countdown (held), then DevAlice closes game (Leave -> dropped)
            guest_game.end->close();
            w.run(200);
            ASSERT_EQ(w.status(code).state, RoomState::Running);
            alice_game.session->leave();
            alice_game.end->close();
            w.run(300);

            // Room finishes immediately (< 1s, not 60s countdown_hold_ms!) so DevAlice can reopen room-3 right away
            ASSERT_EQ(w.ended(code).state, RoomState::Finished);
            ASSERT_EQ(w.ended(code).reason, std::string("everybody left"));
            Client& alice_reopen = w.connect_page("DevAlice", code, lobby_block_of());
            w.run(300);
            ASSERT_TRUE(alice_reopen.lobby->is_leader());
            ASSERT_TRUE(alice_reopen.lobby->request_visibility(true));
            w.run(200);
            ASSERT_EQ(listed(w), code);
        }
    } TEST_END();

    TEST_CASE("S3.242 Issue #781 True 1-Player Solo Online Lobby & Live Scorecard Hold Lifecycle: 1 Human (0 Bots) Starts And Appears On /live With Zero Delay; Finished Match Stays Visible & Reserved On /lobbies Throughout POTG/Scorecard (>2 Min) Until Back To Lobby Or Explicit Leave") {
        // 1. True 1-player solo (1 human, 0 bots) starts on ants_server, stays on GET /live with slot & 0s delay, and cleans up on explicit leave
        {
            World w(rematch_limits());
            int64_t clock_s = 1760700000;
            ReplayConfig rc;
            rc.dir = (fs::path(temp_dir_for("solo-online-781")) / "replays").string();
            rc.game_version = "v0.0.0-test";
            rc.build_id = "solo781";
            rc.min_free_bytes = 0;
            rc.clock_s = [&clock_s]() { return clock_s; };
            std::string why;
            ASSERT_MSG(w.mgr.enable_replays(rc, true, why), why);

            const std::string code = "room-3";
            Client& pia = w.connect_page("Pia", code, lobby_block_of());
            w.run(300);
            ASSERT_TRUE(pia.lobby->is_leader());
            ASSERT_TRUE(pia.lobby->request_visibility(true));
            w.run(200);
            ASSERT_EQ(listed(w), code);
            const net::SeatKey pia_key = pia.lobby->key();

            ASSERT_TRUE(pia.lobby->request_start());
            w.run(200);
            ASSERT_TRUE(w.status(code).starting);
            ASSERT_EQ(listed(w), code);
            ASSERT_TRUE(row_of(w, code).get("starting").as_bool_or(false));

            // Page drops WS to navigate to /play -> 0 connected sockets, room MUST remain continuously listed as starting!
            pia.end->close();
            w.run(1200);
            ASSERT_EQ(listed(w), code);
            ASSERT_TRUE(row_of(w, code).get("starting").as_bool_or(false));
            ASSERT_EQ(row_of(w, code).get("host").str(), "Pia");

            Client& pia_game = w.connect_game("Pia", code, pia_key);
            ASSERT_TRUE(until_running(w, code, 8000));
            // Atomically transitions off /lobbies and onto /live at t=0 (matches S3.494)
            ASSERT_EQ(listed(w), "");
            w.run(kPre + 2000);
            const RoomStatus running = w.status(code);
            ASSERT_EQ(running.state, RoomState::Running);
            ASSERT_FALSE(running.paused);
            ASSERT_EQ(static_cast<int>(running.joined), 1);
            ASSERT_EQ(pia_game.lobby->start_info().roster, uint8_t{0x01});
            ASSERT_FALSE(pia_game.session->desynced());

            // Live board lists the solo room immediately with slot=3 and 0s spectate delay
            ctl::HttpRequest lrq;
            lrq.method = "GET";
            lrq.path = "/live";
            ctl::JsonValue lj;
            ASSERT_TRUE(ctl::parse_json(handle_public_replays(w.mgr, lrq, w.now).body, lj, &why));
            ASSERT_EQ(lj.get("count").as_int_or(-1), 1);
            const ctl::JsonValue& live_row = lj.get("live").at(0);
            ASSERT_EQ(live_row.get("slot").as_int_or(-1), 3);
            ASSERT_EQ(live_row.get("live_delay_remaining_s").as_int_or(-1), 0);
            ASSERT_FALSE(live_row.get("paused").as_bool_or(true));

            // Explicit mid-match leave ends cleanly with "everybody left" (never stuck PAUSED on /live!)
            pia_game.session->leave();
            for (int i = 0; i < 400 && w.status(code).state == RoomState::Running; ++i) w.run(10);
            ASSERT_EQ(w.ended(code).state, RoomState::Finished);
            ASSERT_EQ(w.ended(code).reason, std::string("everybody left"));
            ASSERT_EQ(listed(w), "");
            ctl::JsonValue lj_after;
            ASSERT_TRUE(ctl::parse_json(handle_public_replays(w.mgr, lrq, w.now).body, lj_after, &why));
            ASSERT_EQ(lj_after.get("count").as_int_or(-1), 0);
        }

        // 2. Live scorecard hold keeps finished public room visible & protected for > 2 min, survives Back-to-Lobby navigation, and releases immediately on Leave
        {
            World w(rematch_limits());
            const std::string code = "room-4";
            Played p;
            play_and_quit(w, code, plan_of({K::Open, K::Open, K::Open, K::Nobody}), p, true, 0, std::string(), true);

            // Immediately listed with post_match:true & slot=4 (non-joinable on /lobbies during post-match grace)
            ASSERT_EQ(listed(w), code);
            ASSERT_TRUE(row_of(w, code).get("post_match").as_bool_or(false));
            ASSERT_EQ(row_of(w, code).get("slot").as_int_or(-1), 4);
            ASSERT_EQ(row_of(w, code).get("host").str(), "Pia");

            // Pia connects scorecard-hold socket (kClientGame, want_seat==255, matching key) -> strangers actively rejected!
            Client& pia_sc = w.connect_game("Pia", code, p.pia);
            w.run(200);
            ASSERT_EQ(pia_sc.lobby->phase(), net::ClientLobby::Phase::InRoom);
            ASSERT_EQ(pia_sc.lobby->my_seat(), uint8_t{0});
            Client& early_stranger = w.connect_page("Sid", code, lobby_block_of());
            ASSERT_EQ(refusal_of(w, early_stranger), net::RejectReason::MatchRunning);

            // Even 120 seconds later (past 15s grace AND 60s empty_close_ms), room stays listed & protected!
            w.run(120000);
            ASSERT_EQ(listed(w), code);
            ASSERT_TRUE(row_of(w, code).get("post_match").as_bool_or(false));
            ASSERT_EQ(row_of(w, code).get("host").str(), "Pia");
            Client& mid_stranger = w.connect_page("Ned", code, lobby_block_of());
            ASSERT_EQ(refusal_of(w, mid_stranger), net::RejectReason::MatchRunning);

            // Pia drops scorecard socket to navigate Back to Lobby -> STILL visible & protected during navigation!
            pia_sc.end->close();
            w.run(300);
            ASSERT_EQ(listed(w), code);
            ASSERT_TRUE(row_of(w, code).get("post_match").as_bool_or(false));
            Client& nav_stranger = w.connect_page("Hal", code, lobby_block_of());
            ASSERT_EQ(refusal_of(w, nav_stranger), net::RejectReason::MatchRunning);

            // Pia's lobby page connects with p.pia -> post_match clears IMMEDIATELY, room flips to OPEN & joinable!
            w.next_key = p.pia;
            Client& pia_back = w.connect_page("Pia", code, lobby_block_of());
            w.next_key = net::SeatKey{};
            w.run(300);
            ASSERT_TRUE(pia_back.lobby->is_leader() && pia_back.lobby->room_is_public());
            ASSERT_EQ(listed(w), code);
            ASSERT_FALSE(row_of(w, code).has("post_match"));
            ASSERT_EQ(row_of(w, code).get("free").as_int_or(-1), 2);
            Client& ok_stranger = w.connect_page("Eve", code, lobby_block_of());
            w.run(300);
            ASSERT_EQ(ok_stranger.lobby->phase(), net::ClientLobby::Phase::InRoom);
        }

        // 3. Explicit Leave from scorecard releases the room immediately (once no other rematch player holds it)
        {
            World w(rematch_limits());
            const std::string code = "room-6";
            Played p;
            play_and_quit(w, code, plan_of({K::Open, K::Open, K::Nobody, K::Nobody}), p, true, 0, std::string(), true);
            Client& pia_sc = w.connect_game("Pia", code, p.pia);
            Client& bob_sc = w.connect_game("Bob", code, p.bob);
            w.run(200);
            ASSERT_TRUE(row_of(w, code).get("post_match").as_bool_or(false));
            pia_sc.lobby->leave();
            bob_sc.lobby->leave();
            w.run(300);
            ASSERT_EQ(listed(w), "");
        }
    } TEST_END();
}
